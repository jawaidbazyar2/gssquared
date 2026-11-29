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

//#include <stdio.h>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_map>
#include <vector>
#include <deque>
#include "gs2.hpp"
#include "cpu.hpp"
#include "mmus/mmu_ii.hpp"
#include "debug.hpp"
#include "display/display.hpp"
#include "mmus/mmu_iie2.hpp"
#include "devices/pdblock3/AppletiniMemoryApi.hpp"
#include "devices/pdblock3/AppletiniRamWorksConfig.hpp"
#include "devices/pdblock3/pdblock3.hpp"
#include "util/media.hpp"
#include "util/ResourceFile.hpp"
#include "util/mount.hpp"


class PDBlock3; // forward declaration

struct pdblock3_data: public SlotData {
    ResourceFile *slot_rom;
    ResourceFile *c8_rom;
    MMU *mmu;
    MMU_II *megaii;
    PDBlock3 *pdb;
    computer_t *computer = nullptr;
};

class PDBlock3 : public StorageDevice {

    struct key_info_t {
        std::vector<std::string> tooltip;
        int last_active_unit;
    };

private:
    MMU *mmu;
    pdblock_cmd_buffer cmd_buffer;
    bool disk_switched[PDB3_MAX_UNITS];
    media_t drives[PDB3_MAX_UNITS];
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
    PDBlock3(uint8_t slot, MMU *mmu) : _slot(slot), mmu(mmu) {
        for (int j = 0; j < PDB3_MAX_UNITS; j++) {
            drives[j].file = nullptr;
            drives[j].media = nullptr;
            disk_switched[j] = false;
        }
        // initialize key_info for all 6 devices
        for (int j = 0; j < 6; j++) {
            storage_key_t key;
            key.drive = j;
            key.slot = _slot;
            key_info[key] = {std::vector<std::string>(), -1};
            // TODO: key_info[key].last_active_unit = XXXX in read and write below.
        }
        cmd_buffer.index = 0;
        cmd_buffer.error = 0x00;
        cmd_buffer.status1 = 0x00;
        cmd_buffer.status2 = 0x00;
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

        media_t &drive = drives[unit];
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

        media_t &drive = drives[unit];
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

    ~PDBlock3() {
        for (int j = 0; j < PDB3_MAX_UNITS; j++) {
            if (drives[j].file) {
                release_file(drives[j].file);
                drives[j].file = nullptr;
            }
        }
    }

    void read_from_memory(uint32_t addr, uint8_t *cb, uint8_t size) {
        for (int i = 0; i < size; i++) {
            cb[i] = mmu->read(addr + i);
        }
    }

    void write_to_memory(uint32_t addr, uint8_t *data, uint8_t size) {
        for (int i = 0; i < size; i++) {
            mmu->write(addr + i, data[i]);
        }
    }

    uint8_t internal_status(uint8_t drive) {
        if (drive >= PDB3_MAX_UNITS) return 0x01;
        if (drives[drive].file == nullptr) {
            return 0x01; // device not ready
        }
        return 0x00; // device ready
    }


    /**
    * These two routines read and write a block to the media.
    * They take into account the media descriptor and the data offset.
    * They read and write memory to the MMU using the MMU functions
    * that take into account the memory map, so, we can write data into
    * any bank selected as the CPU (or a 'DMA' device like us) would see it.
    * slot and drive here might be virtual as one physical slot can map drives
    * to a different virtual slot.
    */
    // drive is unit 0-based
    void read_block(uint8_t drive, uint32_t block, uint32_t addr) {
        uint8_t block_buffer[512];
        if (!check_valid_unit(drive)) return;
        if (!check_online(drive)) return;

        key_info[drives[drive].key].last_active_unit = drive; // mark this as the last active unit for this key

        FILE *fp = drives[drive].file;
        media_descriptor *media = drives[drive].media;

        if (media->block_size == 0 || media->block_size > 512) {
            cmd_buffer.error = PD_ERROR_IO;
            return;
        }
        if (block >= media->block_count) {
            cmd_buffer.error = PD_ERROR_IO;
            return;
        }
        if (fseek(fp, media->data_offset + (block * media->block_size), SEEK_SET) < 0) {
            cmd_buffer.error = PD_ERROR_IO;
        }
        size_t bytes_read = fread(block_buffer, 1, media->block_size, fp);
        if (bytes_read != media->block_size) {
            cmd_buffer.error = PD_ERROR_IO;
        }
        for (int i = 0; i < media->block_size; i++) {
            mmu->write(addr + i, block_buffer[i]); 
        }
        drives[drive].last_block_accessed = block;
        drives[drive].last_block_access_time = SDL_GetTicksNS();
    }

    void write_block(uint8_t drive, uint32_t block, uint32_t addr) {

        uint8_t block_buffer[512];
        if (!check_valid_unit(drive)) return;
        if (!check_online(drive)) return;

        key_info[drives[drive].key].last_active_unit = drive; // mark this as the last active unit for this key

        FILE *fp = drives[drive].file;
        media_descriptor *media = drives[drive].media;

        if (media->block_size == 0 || media->block_size > 512) {
            cmd_buffer.error = PD_ERROR_IO;
            return;
        }

        if (block >= media->block_count) {
            cmd_buffer.error = PD_ERROR_IO;
            return;
        }
        if (media->write_protected) {
            cmd_buffer.error = PD_ERROR_WRITE_PROTECTED;
            return;
        }

        for (int i = 0; i < media->block_size; i++) {
            block_buffer[i] = mmu->read(addr + i); 
        }
        fseek(fp, media->data_offset + (block * media->block_size), SEEK_SET);
        fwrite(block_buffer, 1, media->block_size, fp);
        drives[drive].last_block_accessed = block;
        drives[drive].last_block_access_time = SDL_GetTicksNS();
    }

    struct DriveInfo { uint8_t status; uint32_t blk_count; };

    DriveInfo get_drive_info(uint8_t unit_index) {
        uint32_t blkcount = drives[unit_index].media->block_count;
        if (blkcount == 0x1'0000) blkcount = 0xFFFF; // 32 MB quirk
        bool wp = drives[unit_index].media->write_protected;
        uint8_t st = wp ? 0b1011'0100 : 0b1111'0000;
        if (disk_switched[unit_index]) {
            st |= 0b0000'0001;
            disk_switched[unit_index] = false;
        }
        return {st, blkcount};
    }

    // 0-based unit (already had 1 subtracted)
    bool check_valid_unit(uint8_t unit) {
        if (unit >= PDB3_MAX_UNITS) {
            cmd_buffer.error = PD_ERROR_NO_DEVICE; // invalid unit
            return false;
        }
        return true;
    }
    bool check_unit_nonzero(uint8_t unit) {
        if (unit == 0) {
            cmd_buffer.error = PD_ERROR_NO_DEVICE; // invalid unit
            return false;
        }
        return true;
    }

    bool check_online(uint8_t unit) {
        if (drives[unit].file == nullptr || drives[unit].media == nullptr) {
            cmd_buffer.error = PD_ERROR_DEVICE_OFFLINE;
            return false;
        }
        return true;
    }

    // Single implementation for both standard and extended SmartPort commands.
    // CmdStatus / CmdRW / CmdControl select the right command-list struct;
    // Stat00 / Stat03 select the right response struct (3-byte vs 4-byte blk_count).
    template<typename CmdStatus, typename CmdRW, typename CmdControl,
             typename Stat00,    typename Stat03>
    void sp_execute_impl(uint8_t cmdnum, uint32_t clist_addr) {
        switch (cmdnum) {
            case 0x00: { // Status (pg 122)
                CmdStatus cmdlist;
                read_from_memory(clist_addr, (uint8_t *)&cmdlist, sizeof(cmdlist));
                uint32_t slptr = cmdlist.status_p;
                switch (cmdlist.status_code) {
                    case 0x00: { // device status (pg 122)
                        if (cmdlist.unit == 0) { // SmartPort Driver Status (pg 125)
                            sp_cmd0_statcode_00_driver s;
                            s.num_devices = PDB3_MAX_UNITS;
                            memset(s.reserved, 0x00, sizeof(s.reserved));
                            write_to_memory(slptr, (uint8_t *)&s, sizeof(s));
                            cmd_buffer.status1 = sizeof(s);
                        } else if (cmdlist.unit > PDB3_MAX_UNITS) {
                            cmd_buffer.error = 0x21; // invalid unit
                            break;
                        } else if (drives[cmdlist.unit-1].media == nullptr) { // drive offline
                            /* GS/OS wants the full response back, not just an error */
                            Stat00 s;
                            s.status    = 0b1110'0000; // device offline
                            s.blk_count = 0;
                            write_to_memory(slptr, (uint8_t *)&s, sizeof(s));
                            cmd_buffer.status1 = sizeof(s);
                        } else { // drive online
                            Stat00 s;
                            auto [st, blkcount] = get_drive_info(cmdlist.unit - 1);
                            s.status    = st;
                            s.blk_count = blkcount;
                            write_to_memory(slptr, (uint8_t *)&s, sizeof(s));
                            cmd_buffer.status1 = sizeof(s);
                        }
                        break;
                    }
                    case 0x01: cmd_buffer.error = 0x21; break; // return device control block
                    case 0x02: cmd_buffer.error = 0x21; break; // return newline status
                    case 0x03: { // device information block (DIB)
                        uint8_t effunit = cmdlist.unit - 1;
                        if (!check_valid_unit(effunit)) break;

                        /* GS/OS copies this status byte into the device characteristics
                           once, and does not refresh write-allowed when media is mounted
                           later. An empty unit must still return a full DIB. Leaving the
                           caller's buffer untouched makes the unit inherit the previous
                           unit's write-protect bit (an APM CD, then every later volume). */
                        Stat03 s{};
                        if (drives[effunit].media == nullptr) {
                            s.status    = 0b1110'0000; // offline, write allowed
                            s.blk_count = 0;
                        } else {
                            auto [st, blkcount] = get_drive_info(effunit);
                            s.status    = st;
                            s.blk_count = blkcount;
                        }
                        s.id_str_length = 9;
                        memcpy(s.id_str, "BAZFAST3        ", 16);
                        s.id_str[8]      = 'A' + effunit;
                        s.device_type    = 0x02;        // hard disk — GS/OS treats $05 as SCSI and demands a SCSI driver
                        s.device_subtype = 0b1100'0000; // extended smartport + disk-switch errors
                        s.version_1      = 0x03;        // version 3
                        s.version_0      = 0x00;        // .0
                        write_to_memory(slptr, (uint8_t *)&s, sizeof(s));
                        cmd_buffer.status1 = sizeof(s);
                        break;
                    }
                    default: cmd_buffer.error = 0x21; break; // BADCTL
                }
                break;
            }
            case 0x01: { // ReadBlock
                CmdRW cmdlist;
                read_from_memory(clist_addr, (uint8_t *)&cmdlist, sizeof(cmdlist));
                if (!check_unit_nonzero(cmdlist.unit)) break;
                read_block(cmdlist.unit - 1, cmdlist.block, cmdlist.addr);
                break;
            }
            case 0x02: { // WriteBlock
                CmdRW cmdlist;
                read_from_memory(clist_addr, (uint8_t *)&cmdlist, sizeof(cmdlist));
                if (!check_unit_nonzero(cmdlist.unit)) break;
                write_block(cmdlist.unit - 1, cmdlist.block, cmdlist.addr);
                break;
            }
            case 0x03: // Format
                assert(false); // not implemented
                break;
            case 0x04: { // Control / Eject
                /* SmartPort TN #2: Before May 1988, control code $04 was device-specific.
                   It is now defined as EJECT. Devices without removable media return success. */
                CmdControl cmdlist;
                read_from_memory(clist_addr, (uint8_t *)&cmdlist, sizeof(cmdlist));
                if (!check_unit_nonzero(cmdlist.unit)) break;
                if (!check_valid_unit(cmdlist.unit)) break;
                if (cmdlist.code == 0x04) {
                    storage_key_t key;
                    key.drive = cmdlist.unit - 1;
                    key.slot  = _slot;
                    unmount(key);
                }
                break;
            }
            default:
                cmd_buffer.error = 0x21;
                break;
        }
    }

    void sp_execute(uint8_t version, pdblock_cmd_v2 *c, uint8_t cmdnum, uint32_t cb_addr) {
        cmd_buffer.error = cmd_buffer.status1 = cmd_buffer.status2 = 0x00;
        uint32_t clist_addr = mmu->read(cb_addr + 1) | (mmu->read(cb_addr + 2) << 8);
        sp_execute_impl<sp_cmd_status_st, sp_cmd_rw_st, sp_cmd_control_st,
                        sp_cmd0_statcode_00, sp_cmd0_statcode_03>(cmdnum, clist_addr);
    }

    void sp_execute_extended(uint8_t version, pdblock_cmd_v2 *c, uint8_t cmdnum, uint32_t cb_addr) {
        cmd_buffer.error = cmd_buffer.status1 = cmd_buffer.status2 = 0x00;
        uint32_t clist_addr = mmu->read(cb_addr + 1) | (mmu->read(cb_addr + 2) << 8) | (mmu->read(cb_addr + 3) << 16);
        sp_execute_impl<sp_cmd_status_ex, sp_cmd_rw_ex, sp_cmd_control_ex,
                        sp_cmd0_statcode_00_ex, sp_cmd0_statcode_03_ex>(cmdnum & 0x3F, clist_addr);
    }

    /* Version 1 command - ProDOS Block Device */
    void pd_execute() {
        uint8_t cmd, dev, unit, slot, drive;
        uint16_t block, addr;
    
        if (DEBUG(DEBUG_PD_BLOCK)) print_cmdbuffer();
    
        uint8_t cksum = 0;
        for (int i = 0; i < cmd_buffer.index; i++) {
            cksum ^= cmd_buffer.cmd[i];
        }
        if (cksum != 0x00) {
            if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "pd_execute: Checksum error" << std::endl;
            cmd_buffer.error = 0x01;
            return;
        }
    
        // Version 1 command
        pdblock_cmd_v1 *cmdbuf = (pdblock_cmd_v1 *)cmd_buffer.cmd;
        cmd = cmdbuf->cmd;
        dev = cmdbuf->dev;
        block = cmdbuf->block;
        addr = cmdbuf->addr;
        slot = (dev >> 4) & 0b0111;
        drive = (dev >> 7) & 0b1;
    
        if (slot != (uint8_t)_slot) {
            cmd_buffer.error = PD_ERROR_IO;
            return;
        }
    
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "pdblock2_execute: Unit: " << std::hex << (int)unit 
            << ", Block: " << std::hex << (int)block << ", Addr: " << std::hex << (int)addr << ", CMD: " 
            << std::hex << (int)cmd << std::endl;
    
        uint8_t st = internal_status(drive);
        if (st) {
            cmd_buffer.error = PD_ERROR_DEVICE_OFFLINE;
            return;
        }
        cmd_buffer.error = 0x00;
        cmd_buffer.status1 = 0x00;
        cmd_buffer.status2 = 0x00;
        if (cmd == 0x00) {
            media_descriptor *media = drives[drive].media;
            if (media == nullptr) {
                cmd_buffer.error = PD_ERROR_DEVICE_OFFLINE;
                return;
            }
            // TODO: check and handle disk switched? 
            cmd_buffer.status1 = media->block_count & 0xFF;
            cmd_buffer.status2 = (media->block_count >> 8) & 0xFF;
        } else if (cmd == 0x01) {
            read_block(drive, block, addr);
        } else if (cmd == 0x02) {
            write_block(drive, block, addr);
        } else if (cmd == 0x03) { // not implemented
            cmd_buffer.error = PD_ERROR_NO_DEVICE;
        }
    }
        
    /* Implementations of the StorageDevice interface */

    bool mounto(storage_key_t key, std::vector<media_descriptor *> media_list) {
        if (media_list.size() > 1) return false;
        media_descriptor *media = media_list[0];

        if (key.drive >= PDB3_MAX_UNITS) return false;
        //if (DEBUG(DEBUG_PD_BLOCK)) printf("Mounting ProDOS block device %s slot %d drive %d\n", media->filename, slot, drive);
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Mounting PDB3 device " << media->filename << " slot: " << _slot << " drive " << key.drive << std::endl;
        
        FILE *fp = acquire_file(media->filename, media->write_protected);
        if (fp == nullptr) {
            std::cerr << "Could not open PDB3 device file: " << media->filename << std::endl;
            return false;
        }
        drives[key.drive].file = fp;
        drives[key.drive].media = media;
        disk_switched[key.drive] = true;
        return true;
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
        for (int j = 0; j < PDB3_MAX_UNITS; j++) {
            if (drives[j].media && same_host_file(drives[j].media->filename, filename)) {
                return true;
            }
        }
        return false;
    }

    bool mount(storage_key_t key, std::vector<media_descriptor *> media_list) {
        if (media_list.empty()) return false;
        if (key.drive >= PDB3_MAX_DEVICES) return false;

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
            while (unused_unit < PDB3_MAX_UNITS) {
                if (drives[unused_unit].file == nullptr) break;
                unused_unit++;
            }
            if (unused_unit == PDB3_MAX_UNITS) {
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
            if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Mounting PDB3 device " << media->filename << " slot: " << _slot << " drive " << key.drive << std::endl;
            
            FILE *fp = acquire_file(media->filename, media->write_protected);
            if (fp == nullptr) {
                std::cerr << "Could not open PDB3 device file: " << media->filename << std::endl;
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
            disk_switched[unused_unit] = true;
            assigned.push_back(unused_unit);

            if (first_mounted_unit == -1) first_mounted_unit = unused_unit;
        }
        if (key_info[key].last_active_unit == -1)
            key_info[key].last_active_unit = first_mounted_unit;

        return true;
    }

    bool unmounto(storage_key_t key) {
        if (key.drive >= PDB3_MAX_UNITS) return true;
        if (drives[key.drive].file) {
            release_file(drives[key.drive].file);
            drives[key.drive].file = nullptr;
            drives[key.drive].media = nullptr;
            disk_switched[key.drive] = true;
        }
        return true;
    }

    // unmount all units that have a matching key
    // clear the tooltip vector for this key
    bool unmount(storage_key_t key) {
        if (key.drive >= PDB3_MAX_DEVICES) return true;

        for (int i = 0; i < PDB3_MAX_UNITS; i++) {
            if (drives[i].key == key) {
                if (drives[i].file) {
                    release_file(drives[i].file);
                    drives[i].file = nullptr;
                }
                drives[i].media = nullptr;
                drives[i].key = storage_key_t();
                disk_switched[i] = true;
            }
        }
        key_info[key].tooltip.clear();
        key_info[key].last_active_unit = -1;

        /* if (drives[key.drive].file) {
            fclose(drives[key.drive].file);
            drives[key.drive].file = nullptr;
            drives[key.drive].media = nullptr;
            disk_switched[key.drive] = true;
        } */
        return true;
    }

    bool writeback(storage_key_t key) {
        return true;
    }

    drive_status_t statuso(storage_key_t key) {
        if (key.drive >= PDB3_MAX_UNITS || drives[key.drive].media == nullptr) return {false, "", false, 0, false, false};
        
        media_t seldrive = drives[key.drive];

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

    drive_status_t status(storage_key_t key) {
        if (key.drive >= PDB3_MAX_UNITS) {  
            return {false, "", false, 0, false, false};
        }

        int last_active_unit = key_info[key].last_active_unit;
        if (last_active_unit == -1) {
            // TODO: should return status on the first unit that is mounted on this key.
            return {false, "", false, 0, false, false};
        }
        media_t seldrive = drives[last_active_unit];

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


    void print_cmdbuffer() {
        std::cout << "PD3_CMD_BUFFER: ";
        for (int i = 0; i < cmd_buffer.index; i++) {
            std::cout << std::hex << (int)cmd_buffer.cmd[i] << " ";
        }
        std::cout << std::endl;
    }
    
    void reset() {
        cmd_buffer.index = 0;
    }
    void put(uint8_t data) {
        if (cmd_buffer.index < MAX_PD_BUFFER_SIZE) {
            cmd_buffer.cmd[cmd_buffer.index] = data;
            cmd_buffer.index++;
        }
    }

    /* Execute command - inspect command buffer version and dispatch to appropriate handler */

    void execute() {
        uint8_t version = cmd_buffer.cmd[0];
        if (version == 0x01) {
            pd_execute();
        } else if (version == 0x02) {
            pdblock_cmd_v2 *c = (pdblock_cmd_v2 *)cmd_buffer.cmd;
            uint32_t cb_addr = c->cmd_blk;
            uint8_t cmdnum = mmu->read(cb_addr);
            if (cmdnum & 0x40) sp_execute_extended(version, c, cmdnum, cb_addr);
            else sp_execute(version, c, cmdnum, cb_addr);
        } else {
            // TODO: return some kind of error
            if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "pdblock3_execute: Version not supported" << std::endl;
            cmd_buffer.error = 0x01;
        }
        reset();
    }

    /* Getters for command status */
    uint8_t get_error() {
        return cmd_buffer.error;
    }
    uint8_t get_status1() {
        return cmd_buffer.status1;
    }
    uint8_t get_status2() {
        return cmd_buffer.status2;
    }

};

void pdblock3_write_C0x0(void *context, uint32_t addr, uint8_t data) {
    pdblock3_data * pdblock_d = (pdblock3_data *)context;
    uint16_t adr = addr & 0xF;

    if (adr == 0x00) {
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_CMD_RESET: " << std::hex << (int)data << std::endl;
        pdblock_d->pdb->reset();
    } else if (adr == 0x01) {
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_CMD_PUT: " << std::hex << (int)data << std::endl;
        pdblock_d->pdb->put(data);
    } else if (adr == 0x02) {
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_CMD_EXECUTE: " << std::hex << (int)data << std::endl;
        pdblock_d->pdb->execute();
    } 
}

uint8_t pdblock3_read_C0x0(void *context, uint32_t addr) {
    pdblock3_data * pdblock_d = (pdblock3_data *)context;
    uint8_t val;

    if ((addr & 0xF) == 0x03) {
        val = pdblock_d->pdb->get_error();
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_ERROR_GET: " << std::hex << (int)val << std::endl;
        return val;
    } else if ((addr & 0xF) == 0x04) {
        val = pdblock_d->pdb->get_status1();
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_STATUS1_GET: " << std::hex << (int)val << std::endl;
        return val;
    } else if ((addr & 0xF) == 0x05) {
        val = pdblock_d->pdb->get_status2();
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_STATUS2_GET: " << std::hex << (int)val << std::endl;
        return val;
    } else return 0xE0;
}

uint8_t appletini_read_CFxx(void *context, uint32_t addr) {
    pdblock3_data *pdblock_d = (pdblock3_data *)context;
    const uint8_t reg = addr & 0xFF;

    if (reg == 0xF0) return pdblock_d->pdb->appletini_data_read();
    if (reg == 0xF1) return pdblock_d->pdb->appletini_ctrl_read();
    if (reg == 0xF2) return pdblock_d->mmu->floating_bus_read();
    return pdblock_d->c8_rom->get_data()[addr - 0xC800];
}

void appletini_write_CFxx(void *context, uint32_t addr, uint8_t data) {
    pdblock3_data *pdblock_d = (pdblock3_data *)context;
    const uint8_t reg = addr & 0xFF;

    if (reg == 0xF0) {
        pdblock_d->pdb->appletini_data_write(data);
    } else if (reg == 0xF1) {
        pdblock_d->pdb->appletini_ctrl_write(data);
    } else if (reg == 0xF2) {
        pdblock_d->pdb->appletini_data_pop();
    }
}

static void appletini_select_aux_bank(void *context, uint32_t, uint8_t bank) {
    static_cast<MMU_IIe2 *>(context)->set_aux_bank(bank);
}

void appletini_write_C074(void *context, uint32_t addr, uint8_t data) {
    (void)addr;
    pdblock3_data *pdblock_d = (pdblock3_data *)context;
    computer_t *computer = pdblock_d->computer;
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


void map_rom_pdblock3(void *context, SlotType_t slot) {
    pdblock3_data * pdblock_d = (pdblock3_data *)context;

    uint8_t *dp = pdblock_d->c8_rom->get_data();
    for (uint8_t page = 0; page < 8; page++) {
        pdblock_d->megaii->map_c1cf_page_read_only(
            page + 0xC8, dp + (page * 0x100), "PDB3_ROM");
    }
    if (DEBUG(DEBUG_PD_BLOCK)) {
        printf("mapped in PDB3 $C800-$CFFF\n");
    }
}

void map_rom_appletini(void *context, SlotType_t slot) {
    pdblock3_data * pdblock_d = (pdblock3_data *)context;

    uint8_t *dp = pdblock_d->c8_rom->get_data();
    for (uint8_t page = 0; page < 7; page++) {
        pdblock_d->megaii->map_c1cf_page_read_only(
            page + 0xC8, dp + (page * 0x100), "APPLETINI_C8_ROM");
    }
    /* $CF00-$CFEF remains ROM, while $CFF0-$CFF2 is the Appletini FIFO.
       A page handler lets the two ranges share the final expansion page. */
    pdblock_d->megaii->map_c1cf_page_both(0xCF, nullptr, "APPLETINI_C8_IO");
    pdblock_d->megaii->map_c1cf_page_read_h(
        0xCF, { appletini_read_CFxx, pdblock_d }, "APPLETINI_C8_IO");
    pdblock_d->megaii->map_c1cf_page_write_h(
        0xCF, { appletini_write_CFxx, pdblock_d }, "APPLETINI_C8_IO");
    if (DEBUG(DEBUG_PD_BLOCK)) {
        printf("mapped in Appletini $C800-$CFFE\n");
    }
}

static void register_smartport_drives(computer_t *computer, SlotType_t slot,
                                      pdblock3_data *pdblock_d) {
    PDBlock3 *pd3 = new PDBlock3(slot, pdblock_d->mmu);
    pdblock_d->pdb = pd3;

    storage_key_t key;
    key.slot = (uint16_t)slot;
    key.drive = 0;
    key.partition = 0;
    key.subunit = 0;
    for (key.drive = 0; key.drive < 6; key.drive++) {
        computer->mounts->register_storage_device(key, pd3, DRIVE_TYPE_PRODOS_BLOCK);
    }
}

void init_pdblock3(computer_t *computer, SlotType_t slot)
{
    if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Initializing PDB3 slot " << slot << std::endl;
    pdblock3_data * pdblock_d = new pdblock3_data;
    pdblock_d->id = DEVICE_ID_PD_BLOCK3;
    
    pdblock_d->mmu = computer->cpu->mmu;
    pdblock_d->megaii = computer->mmu; // these could be the same (iie) or different (iigs)
    pdblock_d->_slot = slot;

    pdblock_d->slot_rom = new ResourceFile(
        "roms/cards/pdblock3/pdblock3.rom", READ_ONLY);
    pdblock_d->c8_rom = pdblock_d->slot_rom;
    pdblock_d->slot_rom->load();
    if (pdblock_d->slot_rom->size() != 0x800) {
        throw std::runtime_error("BazFast 3 ROM has the wrong size");
    }

    uint8_t *rom_data = (uint8_t *)(pdblock_d->slot_rom->get_data());
    computer->mmu->set_slot_rom(slot, rom_data, "PDBLK_ROM");

    register_smartport_drives(computer, slot, pdblock_d);

    computer->mmu->set_C0XX_write_handler(
        (slot * 0x10) + PD_CMD_RESET, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler(
        (slot * 0x10) + PD_CMD_PUT, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler(
        (slot * 0x10) + PD_CMD_EXECUTE, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler(
        (slot * 0x10) + PD_ERROR_GET, { pdblock3_read_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler(
        (slot * 0x10) + PD_STATUS1_GET, { pdblock3_read_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler(
        (slot * 0x10) + PD_STATUS2_GET, { pdblock3_read_C0x0, pdblock_d });

    computer->mmu->set_C8xx_handler(slot, map_rom_pdblock3, pdblock_d);
}

void init_appletini(computer_t *computer, SlotType_t slot)
{
    computer->clock->enable_appletini_turbo();
    if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Initializing Appletini slot " << slot << std::endl;
    pdblock3_data * pdblock_d = new pdblock3_data;
    pdblock_d->id = DEVICE_ID_APPLETINI;

    pdblock_d->mmu = computer->cpu->mmu;
    pdblock_d->megaii = computer->mmu;
    pdblock_d->computer = computer;
    pdblock_d->_slot = slot;

    pdblock_d->slot_rom = new ResourceFile(
        "roms/cards/pdblock3/appletini_c700.rom", READ_ONLY);
    pdblock_d->c8_rom = new ResourceFile(
        "roms/cards/pdblock3/appletini_c800.rom", READ_ONLY);
    pdblock_d->slot_rom->load();
    pdblock_d->c8_rom->load();
    if (pdblock_d->slot_rom->size() != 0x100 ||
        pdblock_d->c8_rom->size() != 0x800) {
        throw std::runtime_error("Appletini SmartPort ROM has the wrong size");
    }

    // memory-map the page. Refactor to have a method to get and set memory map.
    uint8_t *rom_data = (uint8_t *)(pdblock_d->slot_rom->get_data());

    // register slot ROM
    computer->mmu->set_slot_rom(slot, rom_data, "APPLETINI_SLOT_ROM");

    register_smartport_drives(computer, slot, pdblock_d);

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
        pdblock_d->pdb->set_appletini_memory(memory);
    }
    computer->register_reset_handler([pdblock_d](bool) {
        pdblock_d->pdb->appletini_reset_transport();
        return true;
    });

    computer->mmu->set_C0XX_write_handler(
        0xC074, { appletini_write_C074, pdblock_d });
    computer->mmu->set_C8xx_handler(slot, map_rom_appletini, pdblock_d);

    display_enable_appletini_video(computer);
    auto *display = static_cast<display_state_t *>(
        computer->get_module_state(MODULE_DISPLAY));
    if (display != nullptr) display_update_video_scanner(display);
}
