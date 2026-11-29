/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <deque>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "devices/appletini/appletini.hpp"
#include "devices/appletini/AppletiniMemoryApi.hpp"
#include "devices/appletini/AppletiniRamWorksConfig.hpp"
#include "computer.hpp"
#include "cpu.hpp"
#include "debug.hpp"
#include "display/display.hpp"
#include "mmus/mmu_iie2.hpp"
#include "util/ResourceFile.hpp"
#include "util/StorageDevice.hpp"
#include "util/mount.hpp"

namespace {

constexpr int kMountDevices = 6;
constexpr int kStorageUnits = 32;

class AppletiniCard : public StorageDevice {
    struct key_info_t {
        std::vector<std::string> tooltip;
        int last_active_unit;
    };

    struct Drive {
        FILE *file = nullptr;
        media_descriptor *media = nullptr;
        storage_key_t key;
        int last_block_accessed = 0;
        uint64_t last_block_access_time = 0;
    };
    Drive drives[kStorageUnits];
    uint8_t _slot;

    /* The Appletini SmartPort ROM talks to byte FIFOs at $CFF0-$CFF2.
       DATA reads do not consume bytes; the ROM pops them with a write to
       DPOP. The real card completes requests on the Zynq PS. GSSquared can
       complete them at the CTRL write and expose the same READY contract. */
    std::vector<uint8_t> appletini_command;
    std::deque<uint8_t> appletini_response;
    bool appletini_ready = false;

    /* The ROM's block writes first send a preflight (family | $80) with the
       command's prefix, so that vTW may fetch the payload from shadow RAM.
       GSSquared never offers that direct source: it saves the prefix, and
       the ROM then streams the 512 bytes and repeats the family without
       the preflight bit, as smartport_service.c handles it. */
    uint8_t appletini_preflight_family = 0;
    std::vector<uint8_t> appletini_preflight_prefix;

    // Physical memory accessible to Appletini SmartPort unit 0, selector $80.
    AppletiniMemoryApi appletini_amem;
    AppletiniMemoryApi::Memory appletini_memory;

    std::unordered_map<storage_key_t, key_info_t> key_info;

    struct open_file_t {
        FILE *fp = nullptr;
        int refs = 0;
    };
    std::unordered_map<std::string, open_file_t> open_files;

    FILE *acquire_file(const std::string& filename, bool write_protected) {
        auto it = open_files.find(filename);
        if (it != open_files.end() && it->second.fp) {
            it->second.refs++;
            return it->second.fp;
        }
        const char *mode = write_protected ? "rb" : "r+b";
        FILE *fp = fopen(filename.c_str(), mode);
        if (fp == nullptr) return nullptr;
        open_files[filename] = {fp, 1};
        return fp;
    }

    void release_file(FILE *fp) {
        if (fp == nullptr) return;
        for (auto it = open_files.begin(); it != open_files.end(); ++it) {
            if (it->second.fp == fp) {
                it->second.refs--;
                if (it->second.refs <= 0) {
                    fclose(fp);
                    open_files.erase(it);
                }
                return;
            }
        }
        fclose(fp);
    }

public:
    explicit AppletiniCard(uint8_t slot) : _slot(slot) {
        for (int drive = 0; drive < kMountDevices; ++drive) {
            storage_key_t key;
            key.slot = _slot;
            key.drive = drive;
            key_info[key] = {{}, -1};
        }
    }

    void appletini_data_write(uint8_t data) {
        appletini_command.push_back(data);
    }

    uint8_t appletini_data_read() const {
        return appletini_response.empty() ? 0x00 : appletini_response.front();
    }

    void appletini_data_pop() {
        if (!appletini_response.empty()) appletini_response.pop_front();
    }

    /* {ready, direct, fast, 0}: GSSquared's CPU is Appletini's vTW core,
       so the fast-port marker (bit 5) is always set, as the card shows it
       to vTW reads. Direct (bit 6) is never set: payloads always pass
       through the FIFO. */
    uint8_t appletini_ctrl_read() const {
        return (appletini_ready ? 0x80 : 0x00) | 0x20;
    }

    void set_appletini_memory(const AppletiniMemoryApi::Memory &memory) {
        appletini_memory = memory;
    }

    void appletini_reset_transport() {
        appletini_command.clear();
        appletini_response.clear();
        appletini_ready = false;
        appletini_preflight_prefix.clear();
    }

private:
    static constexpr uint8_t APPLETINI_MAX_UNITS = 8;
    static constexpr uint8_t APPLETINI_OK = 0x00;
    static constexpr uint8_t APPLETINI_BADCTL = 0x21;
    static constexpr uint8_t APPLETINI_IO_ERROR = 0x27;
    static constexpr uint8_t APPLETINI_NO_DEVICE = 0x28;
    static constexpr uint8_t APPLETINI_NOWRITE = 0x2B;

    void appletini_response_push(uint8_t value) {
        appletini_response.push_back(value);
    }

    void appletini_response_push(const uint8_t *data, size_t size) {
        for (size_t i = 0; i < size; i++) appletini_response.push_back(data[i]);
    }

    uint8_t appletini_present_count() const {
        uint8_t count = 0;
        for (uint8_t unit = 0; unit < APPLETINI_MAX_UNITS; unit++) {
            if (drives[unit].file != nullptr && drives[unit].media != nullptr) count++;
        }
        return count;
    }

    uint8_t appletini_read_block(uint8_t unit, uint32_t block) {
        if (unit >= APPLETINI_MAX_UNITS || drives[unit].file == nullptr ||
            drives[unit].media == nullptr) {
            return APPLETINI_NO_DEVICE;
        }

        Drive &drive = drives[unit];
        if (drive.media->block_size != 512 || block >= drive.media->block_count) {
            return APPLETINI_IO_ERROR;
        }
        if (fseek(drive.file, drive.media->data_offset + (block * 512), SEEK_SET) != 0) {
            return APPLETINI_IO_ERROR;
        }

        uint8_t block_data[512];
        if (fread(block_data, 1, sizeof(block_data), drive.file) != sizeof(block_data)) {
            return APPLETINI_IO_ERROR;
        }
        appletini_response_push(block_data, sizeof(block_data));
        drive.last_block_accessed = block;
        drive.last_block_access_time = SDL_GetTicksNS();
        key_info[drive.key].last_active_unit = unit;
        return APPLETINI_OK;
    }

    uint8_t appletini_write_block(uint8_t unit, uint32_t block,
                                  const uint8_t *data, size_t size) {
        if (unit >= APPLETINI_MAX_UNITS || drives[unit].file == nullptr ||
            drives[unit].media == nullptr) {
            return APPLETINI_NO_DEVICE;
        }

        Drive &drive = drives[unit];
        if (drive.media->write_protected) return APPLETINI_NOWRITE;
        if (drive.media->block_size != 512 || block >= drive.media->block_count ||
            data == nullptr || size < 512) {
            return APPLETINI_IO_ERROR;
        }
        if (fseek(drive.file, drive.media->data_offset + (block * 512), SEEK_SET) != 0 ||
            fwrite(data, 1, 512, drive.file) != 512 || fflush(drive.file) != 0) {
            return APPLETINI_IO_ERROR;
        }
        drive.last_block_accessed = block;
        drive.last_block_access_time = SDL_GetTicksNS();
        key_info[drive.key].last_active_unit = unit;
        return APPLETINI_OK;
    }

    void appletini_push_smartport_status(uint8_t unit, uint8_t status_code) {
        uint8_t payload[AppletiniMemoryApi::STATUS_SIZE] = {};
        size_t payload_size = 0;

        if (unit == 0) {
            if (status_code == AppletiniMemoryApi::SELECTOR) {
                appletini_amem.status(payload, appletini_memory);
                payload_size = AppletiniMemoryApi::STATUS_SIZE;
            } else if (status_code == 0x00) {
                payload[0] = appletini_present_count();
                payload_size = 8;
            } else if (status_code == 0x03) {
                static constexpr uint8_t controller_id[] = {
                    12, 'A', 'p', 'p', 'l', 'e', 't', 'i', 'n', 'i', ' ', 'S', 'P'
                };
                payload[0] = appletini_present_count();
                memcpy(payload + 8, controller_id, sizeof(controller_id));
                memset(payload + 21, ' ', 4);
                payload[27] = 1;
                payload[28] = 0;
                payload_size = 29;
            } else {
                appletini_response_push(APPLETINI_BADCTL);
                return;
            }
        } else {
            const uint8_t drive_index = unit - 1;
            if (drive_index >= APPLETINI_MAX_UNITS || drives[drive_index].file == nullptr ||
                drives[drive_index].media == nullptr) {
                appletini_response_push(APPLETINI_NO_DEVICE);
                return;
            }

            const media_descriptor *media = drives[drive_index].media;
            const uint32_t blocks = media->block_count;
            const uint8_t general = media->write_protected ? 0xFC : 0xF8;
            payload[0] = general;
            payload[1] = blocks & 0xFF;
            payload[2] = (blocks >> 8) & 0xFF;
            payload[3] = (blocks >> 16) & 0xFF;
            if (status_code == 0x00) {
                payload_size = 4;
            } else if (status_code == 0x03) {
                static constexpr uint8_t device_id[] = {
                    12, 'A', 'p', 'p', 'l', 'e', 't', 'i', 'n', 'i', ' ', 'H', 'D'
                };
                memcpy(payload + 4, device_id, sizeof(device_id));
                memset(payload + 17, ' ', 4);
                payload[21] = 0x02;
                payload[22] = 0x20;
                payload[23] = 1;
                payload[24] = 0;
                payload_size = 25;
            } else {
                appletini_response_push(APPLETINI_BADCTL);
                return;
            }
        }

        appletini_response_push(APPLETINI_OK);
        appletini_response_push(payload_size & 0xFF);
        appletini_response_push((payload_size >> 8) & 0xFF);
        appletini_response_push(payload, payload_size);
    }

    void appletini_execute_prodos() {
        if (appletini_command.size() < 6) {
            appletini_response_push(APPLETINI_BADCTL);
            return;
        }

        const uint8_t command = appletini_command[0];
        const uint8_t unit_byte = appletini_command[1];
        const uint8_t slot = (unit_byte >> 4) & 0x07;
        const uint8_t drive = unit_byte >> 7;
        const uint32_t block = appletini_command[4] |
                               (static_cast<uint32_t>(appletini_command[5]) << 8);

        if (slot != static_cast<uint8_t>(_slot)) {
            appletini_response_push(APPLETINI_IO_ERROR);
            return;
        }

        if (command == 0x00) {
            uint8_t result = APPLETINI_OK;
            uint32_t blocks = 0;
            if (drives[drive].file == nullptr || drives[drive].media == nullptr) {
                result = APPLETINI_NO_DEVICE;
            } else {
                blocks = drives[drive].media->block_count;
                if (blocks > 0xFFFF) blocks = 0xFFFF;
            }
            appletini_response_push(result);
            appletini_response_push(blocks & 0xFF);
            appletini_response_push((blocks >> 8) & 0xFF);
        } else if (command == 0x01) {
            const size_t result_index = appletini_response.size();
            appletini_response_push(APPLETINI_OK);
            appletini_response[result_index] = appletini_read_block(drive, block);
        } else if (command == 0x02) {
            appletini_response_push(appletini_write_block(
                drive, block,
                appletini_command.size() >= 518 ? appletini_command.data() + 6 : nullptr,
                appletini_command.size() >= 6 ? appletini_command.size() - 6 : 0));
        } else {
            appletini_response_push(APPLETINI_BADCTL);
        }
    }

    void appletini_execute_smartport() {
        if (appletini_command.size() < 10) {
            appletini_response_push(APPLETINI_BADCTL);
            return;
        }

        const uint8_t command = appletini_command[0];
        const uint8_t unit = appletini_command[2];
        const uint32_t block = appletini_command[5] |
                               (static_cast<uint32_t>(appletini_command[6]) << 8) |
                               (static_cast<uint32_t>(appletini_command[7]) << 16);

        if (command == 0x00) {
            appletini_push_smartport_status(unit, appletini_command[5]);
        } else if (command == 0x01) {
            const size_t result_index = appletini_response.size();
            appletini_response_push(APPLETINI_OK);
            appletini_response[result_index] =
                unit == 0 ? APPLETINI_NO_DEVICE : appletini_read_block(unit - 1, block);
        } else if (command == 0x02) {
            appletini_response_push(unit == 0 ? APPLETINI_NO_DEVICE :
                appletini_write_block(
                    unit - 1, block,
                    appletini_command.size() >= 522 ? appletini_command.data() + 10 : nullptr,
                    appletini_command.size() >= 10 ? appletini_command.size() - 10 : 0));
        } else if (command == 0x03) {
            appletini_response_push(APPLETINI_NOWRITE);
        } else if (command == 0x04 && unit == 0 &&
                   appletini_command[5] == AppletiniMemoryApi::SELECTOR) {
            appletini_response_push(appletini_amem.control_frame(
                appletini_command.data(), appletini_command.size(),
                appletini_memory));
        } else {
            appletini_response_push(APPLETINI_BADCTL);
        }
    }

    void appletini_execute_preflight(uint8_t family) {
        size_t prefix_size = 0;
        bool write_command = false;
        if (family == 0x01 && appletini_command.size() >= 6) {
            prefix_size = 6;
            write_command = appletini_command[0] == 0x02;
        } else if (family == 0x02 && appletini_command.size() >= 10) {
            prefix_size = 10;
            write_command = appletini_command[0] == 0x02;
        }

        appletini_preflight_prefix.clear();
        if (!write_command) {
            appletini_response_push(APPLETINI_BADCTL);
            return;
        }
        appletini_preflight_family = family;
        appletini_preflight_prefix.assign(
            appletini_command.begin(), appletini_command.begin() + prefix_size);
        appletini_response_push(APPLETINI_OK);
    }

public:
    void appletini_ctrl_write(uint8_t raw_family) {
        appletini_ready = false;
        appletini_response.clear();

        const uint8_t family = raw_family & 0x7F;
        if (raw_family & 0x80) {
            appletini_execute_preflight(family);
            appletini_command.clear();
            appletini_ready = true;
            return;
        }
        if (!appletini_preflight_prefix.empty()) {
            if (appletini_preflight_family == family) {
                appletini_command.insert(appletini_command.begin(),
                                         appletini_preflight_prefix.begin(),
                                         appletini_preflight_prefix.end());
            }
            appletini_preflight_prefix.clear();
        }

        if (family == 0x01) {
            appletini_execute_prodos();
        } else if (family == 0x02) {
            appletini_execute_smartport();
        } else {
            /* The reference ROM uses family $40 for an optional config UI.
               Appletini has no such service, so a normal boot falls through
               to its first ProDOS block read. */
            appletini_response_push(APPLETINI_BADCTL);
        }

        appletini_command.clear();
        appletini_ready = true;
    }

    ~AppletiniCard() override {
        for (int j = 0; j < kStorageUnits; j++) {
            if (drives[j].file) {
                release_file(drives[j].file);
                drives[j].file = nullptr;
            }
        }
    }

    /* These SmartPort block devices only speak 512-byte blocks.
       140K is additionally rejected even when it is block-structured (a 140K
       .hdv is 280 blocks of 512): ProDOS assumes anything that size is a Disk II
       on a 5.25 controller, and misdrives it. Those belong in a 5.25 drive. */
    static const char *media_reject_reason(const media_descriptor *media) {
        if (media->media_type != MEDIA_BLK || media->block_size != 512) {
            return "not a 512-byte block image";
        }
        if (media->data_size == 140 * 1024) {
            return "140K images must be mounted on a 5.25\" drive";
        }
        return nullptr;
    }

    /* Same host path, or two paths that resolve to the same inode. */
    static bool same_host_file(const std::string& a, const std::string& b) {
        if (a.empty() || b.empty()) return false;
        if (a == b) return true;
        std::error_code ec;
        const std::filesystem::path pa(a);
        const std::filesystem::path pb(b);
        if (!std::filesystem::exists(pa, ec) || !std::filesystem::exists(pb, ec)) {
            return false;
        }
        return std::filesystem::equivalent(pa, pb, ec);
    }

    bool host_file_already_mounted(const std::string& filename) const {
        for (int j = 0; j < kStorageUnits; j++) {
            if (drives[j].media && same_host_file(drives[j].media->filename, filename)) {
                return true;
            }
        }
        return false;
    }

    bool mount(storage_key_t key, std::vector<media_descriptor *> media_list) override {
        if (media_list.empty()) return false;
        if (key.drive >= kMountDevices) return false;

        // Vet every volume before opening any of them, so a bad entry in a
        // .pmap can't leave us with a half-populated set of units.
        // Sharing one host file across units is allowed only for APM partitions
        // in this same mount (same file, different data_offset). Remounting that
        // file onto another drive, or listing it twice at the same offset,
        // would give two writers the same bytes.
        for (size_t i = 0; i < media_list.size(); i++) {
            const media_descriptor *media = media_list[i];
            if (const char *why = media_reject_reason(media)) {
                std::cerr << "SmartPort: refusing '" << media->filename << "': " << why << std::endl;
                return false;
            }
            if (host_file_already_mounted(media->filename)) {
                std::cerr << "SmartPort: refusing '" << media->filename << "': already mounted" << std::endl;
                return false;
            }
            for (size_t k = 0; k < i; k++) {
                if (same_host_file(media_list[k]->filename, media->filename) &&
                    media_list[k]->data_offset == media->data_offset) {
                    std::cerr << "SmartPort: refusing '" << media->filename << "': already mounted" << std::endl;
                    return false;
                }
            }
        }

        int unused_unit = 0;
        int first_mounted_unit = -1;
        std::vector<int> assigned;
        const size_t tooltip_before = key_info[key].tooltip.size();
        for (media_descriptor *media : media_list) {
            // find unused unit
            while (unused_unit < kStorageUnits) {
                if (drives[unused_unit].file == nullptr) break;
                unused_unit++;
            }
            if (unused_unit == kStorageUnits) {
                for (int u : assigned) {
                    release_file(drives[u].file);
                    drives[u].file = nullptr;
                    drives[u].media = nullptr;
                    drives[u].key = storage_key_t();
                }
                key_info[key].tooltip.resize(tooltip_before);
                return false; // no units free
            }

            key_info[key].tooltip.push_back(media->filestub.empty() ? media->filename : media->filestub);

            //if (DEBUG(DEBUG_PD_BLOCK)) printf("Mounting ProDOS block device %s slot %d drive %d\n", media->filename, slot, drive);
            if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Mounting Appletini device " << media->filename << " slot: " << _slot << " drive " << key.drive << std::endl;

            FILE *fp = acquire_file(media->filename, media->write_protected);
            if (fp == nullptr) {
                std::cerr << "Could not open Appletini device file: " << media->filename << std::endl;
                for (int u : assigned) {
                    release_file(drives[u].file);
                    drives[u].file = nullptr;
                    drives[u].media = nullptr;
                    drives[u].key = storage_key_t();
                }
                key_info[key].tooltip.resize(tooltip_before);
                return false;
            }
            drives[unused_unit].file = fp;
            drives[unused_unit].media = media;
            drives[unused_unit].key = key;  // mark this as being mounted on this key
            assigned.push_back(unused_unit);

            if (first_mounted_unit == -1) first_mounted_unit = unused_unit;
        }
        if (key_info[key].last_active_unit == -1)
            key_info[key].last_active_unit = first_mounted_unit;

        return true;
    }

    // unmount all units that have a matching key
    // clear the tooltip vector for this key
    bool unmount(storage_key_t key) override {
        if (key.drive >= kMountDevices) return true;

        for (int i = 0; i < kStorageUnits; i++) {
            if (drives[i].key == key) {
                if (drives[i].file) {
                    release_file(drives[i].file);
                    drives[i].file = nullptr;
                }
                drives[i].media = nullptr;
                drives[i].key = storage_key_t();
            }
        }
        key_info[key].tooltip.clear();
        key_info[key].last_active_unit = -1;

        return true;
    }

    bool writeback(storage_key_t) override {
        return true;
    }

    drive_status_t status(storage_key_t key) override {
        if (key.drive >= kStorageUnits) {
            return {false, "", false, 0, false, false};
        }

        int last_active_unit = key_info[key].last_active_unit;
        if (last_active_unit == -1) {
            // TODO: should return status on the first unit that is mounted on this key.
            return {false, "", false, 0, false, false};
        }
        Drive seldrive = drives[last_active_unit];

        if (seldrive.media == nullptr) return {false, "", false, 0, false, false};

        bool motor = false;

        uint64_t curtime = SDL_GetTicksNS();
        if (curtime - seldrive.last_block_access_time < 1000000000) {
            motor = true;
        }
        // 3.5 drives turn off immediately.
        std::string fname;
        bool mounted = false;
        if (seldrive.media) {
            fname = seldrive.media->filestub;
            mounted = true;
        }

        return {mounted, fname, motor, seldrive.last_block_accessed, false,
                seldrive.media->write_protected};
    }


};

struct AppletiniSlotData : SlotData {
    ResourceFile *slot_rom;
    ResourceFile *c8_rom;
    MMU *mmu;
    MMU_II *megaii;
    AppletiniCard *storage;
    computer_t *computer;
};

uint8_t appletini_read_CFxx(void *context, uint32_t addr) {
    AppletiniSlotData *card = (AppletiniSlotData *)context;
    const uint8_t reg = addr & 0xFF;

    if (reg == 0xF0) return card->storage->appletini_data_read();
    if (reg == 0xF1) return card->storage->appletini_ctrl_read();
    if (reg == 0xF2) return card->mmu->floating_bus_read();
    return card->c8_rom->get_data()[addr - 0xC800];
}

void appletini_write_CFxx(void *context, uint32_t addr, uint8_t data) {
    AppletiniSlotData *card = (AppletiniSlotData *)context;
    const uint8_t reg = addr & 0xFF;

    if (reg == 0xF0) {
        card->storage->appletini_data_write(data);
    } else if (reg == 0xF1) {
        card->storage->appletini_ctrl_write(data);
    } else if (reg == 0xF2) {
        card->storage->appletini_data_pop();
    }
}

static void appletini_select_aux_bank(void *context, uint32_t, uint8_t bank) {
    static_cast<MMU_IIe2 *>(context)->set_aux_bank(bank);
}

void appletini_write_C074(void *context, uint32_t addr, uint8_t data) {
    (void)addr;
    AppletiniSlotData *card = (AppletiniSlotData *)context;
    computer_t *computer = card->computer;
    NClockII *clock = computer->clock;

    if (data == 0x01 && computer->temp_speed_saved) computer->end_temp_speed_boost();
    const AppletiniSpeedTransition transition = computer->appletini_speed.write(
        data, clock->get_clock_mode(), clock->get_cpu_per_14m());
    if (!transition.apply) return;

    clock->set_clock_mode(transition.mode);
    if (transition.restore_cpu_per_14m) {
        clock->set_cpu_per_14m(transition.cpu_per_14m);
    } else if (transition.mode == CLOCK_FREE_RUN) {
        computer->begin_ludicrous_calibration();
    }

    display_state_t *display = (display_state_t *)computer->get_module_state(MODULE_DISPLAY);
    if (display != nullptr) display_update_video_scanner(display);
}


void map_rom_appletini(void *context, SlotType_t) {
    AppletiniSlotData * card = (AppletiniSlotData *)context;

    uint8_t *dp = card->c8_rom->get_data();
    for (uint8_t page = 0; page < 7; page++) {
        card->megaii->map_c1cf_page_read_only(
            page + 0xC8, dp + (page * 0x100), "APPLETINI_C8_ROM");
    }
    /* $CF00-$CFEF remains ROM, while $CFF0-$CFF2 is the Appletini FIFO.
       A page handler lets the two ranges share the final expansion page. */
    card->megaii->map_c1cf_page_both(0xCF, nullptr, "APPLETINI_C8_IO");
    card->megaii->map_c1cf_page_read_h(
        0xCF, { appletini_read_CFxx, card }, "APPLETINI_C8_IO");
    card->megaii->map_c1cf_page_write_h(
        0xCF, { appletini_write_CFxx, card }, "APPLETINI_C8_IO");
    if (DEBUG(DEBUG_PD_BLOCK)) {
        printf("mapped in Appletini $C800-$CFFE\n");
    }
}

} // namespace

void init_appletini(computer_t *computer, SlotType_t slot)
{
    computer->clock->enable_appletini_turbo();
    if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Initializing Appletini slot " << slot << std::endl;
    AppletiniSlotData * card = new AppletiniSlotData;
    card->id = DEVICE_ID_APPLETINI;

    card->mmu = computer->cpu->mmu;
    card->megaii = computer->mmu;
    card->computer = computer;
    card->_slot = slot;

    card->slot_rom = new ResourceFile(
        "roms/cards/appletini/appletini_c700.rom", READ_ONLY);
    card->c8_rom = new ResourceFile(
        "roms/cards/appletini/appletini_c800.rom", READ_ONLY);
    card->slot_rom->load();
    card->c8_rom->load();
    if (card->slot_rom->size() != 0x100 ||
        card->c8_rom->size() != 0x800) {
        throw std::runtime_error("Appletini SmartPort ROM has the wrong size");
    }

    // memory-map the page. Refactor to have a method to get and set memory map.
    uint8_t *rom_data = (uint8_t *)(card->slot_rom->get_data());

    // register slot ROM
    computer->mmu->set_slot_rom(slot, rom_data, "APPLETINI_SLOT_ROM");

    card->storage = new AppletiniCard(slot);
    storage_key_t key;
    key.slot = static_cast<uint16_t>(slot);
    for (key.drive = 0; key.drive < kMountDevices; ++key.drive) {
        computer->mounts->register_storage_device(
            key, card->storage, DRIVE_TYPE_PRODOS_BLOCK);
    }

    const SystemConfig_t *config = computer->get_system();
    if (computer->platform->mmu_type == MMU_MMU_IIE) {
        auto *mmu = static_cast<MMU_IIe2 *>(computer->mmu);
        AppletiniMemoryApi::Memory memory;
        memory.main = mmu->get_memory_base();
        memory.aux = memory.main + MMU_IIe2::kAuxBankBytes;
        if (config != nullptr && should_enable_appletini_ramworks(*config)) {
            mmu->install_ramworks(MMU_IIe2::RamWorksSize::Appletini16MB);
            mmu->set_C0XX_write_handler(0xC071, { appletini_select_aux_bank, mmu });
            mmu->set_C0XX_write_handler(0xC073, { appletini_select_aux_bank, mmu });
            memory.ramworks = mmu->aux_extra;
            memory.ramworks_size = mmu->extra_aux_bytes();
        }
        card->storage->set_appletini_memory(memory);
    }
    computer->register_reset_handler([card](bool) {
        card->storage->appletini_reset_transport();
        return true;
    });

    computer->mmu->set_C0XX_write_handler(
        0xC074, { appletini_write_C074, card });
    computer->mmu->set_C8xx_handler(slot, map_rom_appletini, card);

    display_enable_appletini_video(computer);
    auto *display = static_cast<display_state_t *>(
        computer->get_module_state(MODULE_DISPLAY));
    if (display != nullptr) display_update_video_scanner(display);
}
