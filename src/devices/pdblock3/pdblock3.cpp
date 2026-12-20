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

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>
#include "gs2.hpp"
#include "cpu.hpp"
#include "mmus/mmu_ii.hpp"
#include "debug.hpp"
#include "devices/pdblock3/pdblock3.hpp"
#include "util/media.hpp"
#include "util/ResourceFile.hpp"
#include "util/mount.hpp"
#include "util/SystemSettings.hpp"


#ifdef __APPLE__
#include "devices/hostfst/p8/p8host.hpp"
#endif

class PDBlock3; // forward declaration

struct pdblock3_data: public SlotData {
    ResourceFile *rom;
    MMU *mmu;
    MMU_II *megaii;
    PDBlock3 *pdb;
};

class PDBlock3 : public StorageDevice {

    struct key_info_t {
        std::vector<std::string> tooltip;
        int last_active_unit;
    };

private:
    MMU *mmu;
    pdblock_cmd_buffer cmd_buffer{};
    bool overflow = false;
    bool executing = false;
    uint8_t transfer_buffer[64 * 1024];
    bool disk_switched[PDB3_MAX_UNITS];
    media_t drives[PDB3_MAX_UNITS];
    uint8_t _slot;
    const bool iigs_;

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
    PDBlock3(uint8_t slot, MMU *mmu, bool iigs) : mmu(mmu), _slot(slot), iigs_(iigs) {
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
        }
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


    // One seek per request. APM units can share an open stream, but each has
    // its own byte offset and bound. Keep MMU mapping and video shadowing.
    uint8_t transfer(uint8_t drive, uint32_t block, uint32_t addr, uint32_t count,
                     bool writing, bool native, uint16_t& completed) {
        if (!check_valid_unit(drive)) return cmd_buffer.error;
        if (native && disk_switched[drive]) return 0x2e;
        if (!check_online(drive)) return cmd_buffer.error;
        auto& unit = drives[drive];
        const auto& media = *unit.media;
        if (media.block_size != 512) return PD_ERROR_IO;
        if (writing && media.write_protected) return PD_ERROR_WRITE_PROTECTED;
        if (count % 512) return 0x2c;
        if (native && (addr >= 0x1000000 || count > 0x1000000 - addr)) return 0x22;
        if (!count) return 0;
        const uint32_t capacity = native ? visible_blocks(media) : media.block_count;
        if (block >= capacity || count / 512 > capacity - block)
            return native ? PD_ERROR_BADBLOCK : PD_ERROR_IO;

        FILE *fp = unit.file;
        const uint64_t offset = media.data_offset + uint64_t(block) * 512;
#ifdef _WIN32
        if (_fseeki64(fp, offset, SEEK_SET) != 0) return PD_ERROR_IO;
#else
        if (fseeko(fp, offset, SEEK_SET) != 0) return PD_ERROR_IO;
#endif
        key_info[unit.key].last_active_unit = drive;
        while (count) {
            const uint32_t bytes = std::min<uint32_t>(count, sizeof(transfer_buffer));
            size_t blocks;
            if (writing) {
                for (uint32_t i = 0; i < bytes; ++i)
                    transfer_buffer[i] = mmu->read(addr + i);
                blocks = fwrite(transfer_buffer, 512, bytes / 512, fp);
                if (native && fflush(fp) != 0) return PD_ERROR_IO;
            } else {
                blocks = fread(transfer_buffer, 512, bytes / 512, fp);
                for (uint32_t i = 0; i < blocks * 512; ++i)
                    mmu->write(addr + i, transfer_buffer[i]);
            }
            completed += blocks;
            if (blocks) {
                unit.last_block_accessed = block + completed - 1;
                unit.last_block_access_time = SDL_GetTicksNS();
            }
            if (blocks != bytes / 512) return PD_ERROR_IO;
            addr += bytes;
            count -= bytes;
        }
        return 0;
    }

    void read_block(uint8_t drive, uint32_t block, uint32_t addr) {
        uint16_t completed = 0;
        cmd_buffer.error = transfer(drive, block, addr, 512, false, false, completed);
    }

    void write_block(uint8_t drive, uint32_t block, uint32_t addr) {
        uint16_t completed = 0;
        cmd_buffer.error = transfer(drive, block, addr, 512, true, false, completed);
    }

    void native_execute() {
        // Wire format in Docs/BazFastDriver.md. Packed fields decode little endian.
        struct Request {
            uint8_t version, command;
            packed16 unit;
            packed32 addr, block, count;
        } request;
        static_assert(sizeof(request) == MAX_PD_BUFFER_SIZE);
        cmd_buffer.status1 = cmd_buffer.status2 = 0;
        if (overflow || cmd_buffer.index != sizeof(request)) {
            cmd_buffer.error = 0x22;
            return;
        }
        std::memcpy(&request, cmd_buffer.cmd, sizeof(request));
        if (request.command != PD_READ && request.command != PD_WRITE) {
            cmd_buffer.error = 0x20;
            return;
        }
        if (!request.unit || request.unit > PDB3_MAX_UNITS) {
            cmd_buffer.error = PD_ERROR_NO_DEVICE;
            return;
        }
        uint16_t completed = 0;
        cmd_buffer.error = transfer(request.unit - 1, request.block, request.addr,
                                    request.count, request.command == PD_WRITE, true, completed);
        cmd_buffer.status1 = completed & 0xff;
        cmd_buffer.status2 = completed >> 8;
        if (DEBUG(DEBUG_PD_BLOCK))
            printf("BazFast v3 cmd=%u unit=%u block=%u count=%u done=%u error=%02x\n",
                   request.command, unsigned(request.unit), unsigned(request.block),
                   unsigned(request.count), completed, cmd_buffer.error);
    }

    static uint32_t visible_blocks(const media_descriptor& media) {
        return media.block_count == 0x10000 ? 0xffff : media.block_count;
    }

    struct DriveInfo { uint8_t status; uint32_t blk_count; };

    DriveInfo get_drive_info(uint8_t unit_index) {
        uint32_t blkcount = visible_blocks(*drives[unit_index].media);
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
                            // Change discovery only. Keep existing mappings and I/O intact
                            // until the guest rebuilds its own device table.
                            s.num_devices = SystemSettings::instance().bazfast_units(iigs_);
                            memset(s.reserved, 0x00, sizeof(s.reserved));
                            write_to_memory(slptr, (uint8_t *)&s, sizeof(s));
                            cmd_buffer.status1 = sizeof(s);
                        } else if (cmdlist.unit > PDB3_MAX_UNITS) {
                            cmd_buffer.error = 0x21; // invalid unit
                            break;
                        } else if (drives[cmdlist.unit-1].media == nullptr) { // drive offline
                            /* GS/OS wants the full response back, not just an error */
                            Stat00 s;
                            s.status = 0xe0 | disk_switched[cmdlist.unit - 1];
                            disk_switched[cmdlist.unit - 1] = false;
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
                        s.version_0      = 0x01;        // 3.1: word FIFO and counted transfers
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
                const uint8_t drive = cmdlist.unit - 1;
                if (!check_valid_unit(drive)) break;
                if (cmdlist.code == 0x04 && check_online(drive)) {
                    // One icon may own multiple SmartPort units.
                    unmount(drives[drive].key);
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

    /* BazFast is a SmartPort block device, so it only speaks 512-byte blocks.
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
                std::cerr << "BazFast: refusing '" << media->filename << "': " << why << std::endl;
                return false;
            }
            if (host_file_already_mounted(media->filename)) {
                std::cerr << "BazFast: refusing '" << media->filename << "': already mounted" << std::endl;
                return false;
            }
            for (size_t k = 0; k < i; k++) {
                if (same_host_file(media_list[k]->filename, media->filename) &&
                    media_list[k]->data_offset == media->data_offset) {
                    std::cerr << "BazFast: refusing '" << media->filename << "': already mounted" << std::endl;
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
        overflow = false;
        cmd_buffer.index = 0;
    }
    void put(uint8_t data) {
        if (cmd_buffer.index < MAX_PD_BUFFER_SIZE) {
            cmd_buffer.cmd[cmd_buffer.index] = data;
            cmd_buffer.index++;
        } else {
            overflow = true;
        }
    }

    /* Execute command - inspect command buffer version and dispatch to appropriate handler */

    void execute() {
        executing = true;
        uint8_t version = cmd_buffer.index ? cmd_buffer.cmd[0] : 0;
        if (version == 0x01) {
            pd_execute();
        } else if (version == 0x02) {
            pdblock_cmd_v2 *c = (pdblock_cmd_v2 *)cmd_buffer.cmd;
            uint32_t cb_addr = c->cmd_blk;
            uint8_t cmdnum = mmu->read(cb_addr);
            if (cmdnum & 0x40) sp_execute_extended(version, c, cmdnum, cb_addr);
            else sp_execute(version, c, cmdnum, cb_addr);
        } else if (version == 0x03) {
            native_execute();
        } else {
            if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "pdblock3_execute: Version not supported" << std::endl;
            cmd_buffer.error = 0x01;
        }
        reset();
        executing = false;
    }

    bool busy() const { return executing; }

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

    // A mapped DMA destination can overlap this card's I/O page.
    if (pdblock_d->pdb->busy()) return;
    if (adr == 0x00) {
        if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "PD3_CMD_RESET: " << std::hex << (int)data << std::endl;
        pdblock_d->pdb->reset();
    } else if (adr == 0x01 || adr == 0x06 || adr == 0x07) {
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


void map_rom_pdblock3(void *context, SlotType_t slot) {
    pdblock3_data * pdblock_d = (pdblock3_data *)context;

    uint8_t *dp = pdblock_d->rom->get_data();
    for (uint8_t page = 0; page < 8; page++) {
        pdblock_d->megaii->map_c1cf_page_read_only(page + 0xC8, dp + (page * 0x100), "PDB3_ROM");
    }
    if (DEBUG(DEBUG_PD_BLOCK)) {
        printf("mapped in PDB3 $C800-$CFFF\n");
    }
}

void init_pdblock3(computer_t *computer, SlotType_t slot)
{
    if (DEBUG(DEBUG_PD_BLOCK)) std::cout << "Initializing PDB3 slot " << slot << std::endl;
    pdblock3_data * pdblock_d = new pdblock3_data;
    pdblock_d->id = DEVICE_ID_PD_BLOCK2;
    
    pdblock_d->mmu = computer->cpu->mmu;
    pdblock_d->megaii = computer->mmu; // these could be the same (iie) or different (iigs)
    pdblock_d->_slot = slot;

    pdblock_d->rom = new ResourceFile("roms/cards/pdblock3/pdblock3.rom", READ_ONLY);
    if (pdblock_d->rom == nullptr) {
        std::cerr << "Failed to load pdblock3.rom" << std::endl;
        return;
    }
    uint8_t *rom_data = pdblock_d->rom->load();
    if (pdblock_d->rom->size() != 2048) {
        throw std::runtime_error("Expected a 2 KiB pdblock3.rom");
    }

    // register slot ROM
    computer->mmu->set_slot_rom(slot, rom_data, "PDBLK_ROM");

    // register drives with mounts for status reporting
    PDBlock3 *pd3 = new PDBlock3(slot, pdblock_d->mmu, platform_is_iigs(computer->platform->id));
    pdblock_d->pdb = pd3;

    storage_key_t key;
    key.slot = (uint16_t)slot;
    key.drive = 0;
    key.partition = 0;
    key.subunit = 0;
    for (key.drive = 0; key.drive < 6; key.drive++) {
        computer->mounts->register_storage_device(key, pd3, DRIVE_TYPE_PRODOS_BLOCK);
    }

    // register.. uh, registers.
    computer->mmu->set_C0XX_write_handler((slot * 0x10) + PD_CMD_RESET, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler((slot * 0x10) + PD_CMD_PUT, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler((slot * 0x10) + PD_SP_CMD_LO, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler((slot * 0x10) + PD_SP_CMD_HI, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_write_handler((slot * 0x10) + PD_CMD_EXECUTE, { pdblock3_write_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler((slot * 0x10) + PD_ERROR_GET, { pdblock3_read_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler((slot * 0x10) + PD_STATUS1_GET, { pdblock3_read_C0x0, pdblock_d });
    computer->mmu->set_C0XX_read_handler((slot * 0x10) + PD_STATUS2_GET, { pdblock3_read_C0x0, pdblock_d });
    
    computer->mmu->set_C8xx_handler(slot, map_rom_pdblock3, pdblock_d);
#ifdef __APPLE__
    init_p8_host(computer, slot, rom_data);
#endif

}
