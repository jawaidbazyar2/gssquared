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

#include <unordered_map>
#include <iostream>
#include <filesystem>
#include <memory>
#include <SDL3/SDL_stdinc.h>
#include <algorithm>
#include <vector>
#include <cstring>

#include "media.hpp"
#include "mount.hpp"
#include "paths.hpp"
#include "util/PMap.hpp"
#include "util/apm.hpp"
#include "util/printf_helper.hpp"

// this and umount should work on the basis of a disk device registering callbacks for mount, unmount, status, whatever else.

bool Mounts::mount_media(disk_mount_t disk_mount, bool force_write_protected) {
    storage_key_t key;
    key.slot = disk_mount.slot;
    key.drive = disk_mount.drive;
    return mount_selection(key, {disk_mount.filename}, force_write_protected);
}

bool Mounts::mount_selection(storage_key_t key, std::vector<std::string> paths,
                             bool force_write_protected) {
    auto it = storage_devices.find(key);
    if (it == storage_devices.end()) {
        std::cerr << "No drive registered at " << key << std::endl;
        return false;
    }
    if (paths.size() > 1) {
        if (it->second.drive_type != DRIVE_TYPE_PRODOS_BLOCK) return false;
        // Native pickers can return files in click order. Keep map entries and
        // partitions in their original order within each selected file.
        std::sort(paths.begin(), paths.end(), [](const std::string &a, const std::string &b) {
            const auto left = std::filesystem::path(a).filename().string();
            const auto right = std::filesystem::path(b).filename().string();
            int order = SDL_strcasecmp(left.c_str(), right.c_str());
            return order ? order < 0 : a < b;
        });
    }

    std::vector<std::unique_ptr<media_descriptor>> pending;
    auto append_image = [&](const std::string &filename) {
        std::error_code ec;
        if (!std::filesystem::is_regular_file(filename, ec)) return false;
        auto media = std::make_unique<media_descriptor>();
        media->filename = filename;
        if (identify_media(*media) != 0) return false;
        if (force_write_protected) media->write_protected = true;

        std::vector<media_descriptor> parts;
        if (media->media_type == MEDIA_BLK && media->block_size == 512 &&
            probe_apm(*media, parts)) {
            if (parts.empty()) {
                std::cerr << "APM image has no mountable ProDOS/HFS partitions: "
                          << filename << std::endl;
                return false;
            }
            for (const auto &part : parts) {
                pending.push_back(std::make_unique<media_descriptor>(part));
            }
        } else {
            pending.push_back(std::move(media));
        }
        return true;
    };

    for (const auto &path : paths) {
        if (Paths::ends_with_icase(path, ".pmap")) {
            // Preserve the existing .pmap behavior of skipping unusable entries.
            const auto before = pending.size();
            for (const auto &entry : PMap(path).get_filenames()) append_image(entry);
            if (pending.size() == before) return false;
        } else if (!append_image(path)) {
            return false;
        }
    }
    if (pending.empty()) return false;

    // BazFast validates and assigns the entire group in a single mount call.
    std::vector<media_descriptor *> media_list;
    for (const auto &media : pending) media_list.push_back(media.get());
    if (!it->second.device->mount(key, media_list)) return false;
    for (auto &media : pending) media.release();
    return true;
}

bool Mounts::writeback_media(storage_key_t key) {
    auto it = storage_devices.find(key);
    if (it == storage_devices.end()) {
        return false;
    }
    return it->second.device->writeback(key);
}

bool Mounts::save_floppy(storage_key_t key) {
    auto it = storage_devices.find(key);
    if (it == storage_devices.end() || it->second.drive_type == DRIVE_TYPE_PRODOS_BLOCK)
        return false;
    const auto status = media_status(key);
    if (!status.is_mounted || status.is_write_protected) return false;
    // Avoid re-encoding an untouched disk, especially a copy-protected image.
    return !status.is_modified || writeback_media(key);
}

bool Mounts::unmount_media(storage_key_t key, unmount_action_t action) {
    auto it = storage_devices.find(key);
    if (it == storage_devices.end()) {
        return false;
    }
    
    if (action == SAVE_AND_UNMOUNT) {
        it->second.device->writeback(key);
    }
    
    it->second.device->unmount(key);
    
    // Clean up media descriptor
    auto media_it = mounted_media.find(key);
    if (media_it != mounted_media.end()) {
        delete media_it->second;
        mounted_media.erase(media_it);
    }
    
    return true;
}

drive_status_t Mounts::media_status(storage_key_t key) {
    auto it = storage_devices.find(key);
    if (it == storage_devices.end()) {
        return {false, nullptr, false, 0, false, false};
    }
    return it->second.device->status(key);
}

bool Mounts::has_drive(storage_key_t key) const {
    return storage_devices.find(key) != storage_devices.end();
}


void Mounts::dump() {
    for (auto it = mounted_media.begin(); it != mounted_media.end(); it++) {
        drive_status_t status = media_status(it->first);
        //fprintf(stdout, "Mounted media: %llu typ: %d mnt: %d mot:%d pos: %d\n", u64_t(it->first), it->second.drive_type, status.is_mounted, status.motor_on, status.position);
        fprintf(stdout, "Mounted media: %llu typ: %d mnt: %d mot:%d pos: %d\n", u64_t(it->first), 0xEE, /* it->second.drive_type, */ status.is_mounted, status.motor_on, status.position);
    }
}

int Mounts::register_storage_device(storage_key_t key, StorageDevice *storage_device, drive_type_t drive_type) {
    storage_devices[key] = {storage_device, drive_type};
    return 0;
}

const std::vector<drive_info_t>& Mounts::get_all_drives() {
    cached_drive_info.clear();  // doesn't deallocate capacity
    cached_drive_info.reserve(storage_devices.size());
    
    for (const auto& [key, registration] : storage_devices) {
        drive_info_t info;
        info.key = key;
        info.drive_type = registration.drive_type;
        info.status = registration.device->status(key);
        
        cached_drive_info.push_back(info);
    }
    
    // Sort by key: primary sort by slot (high byte) descending, secondary by drive (low byte) ascending
    std::sort(cached_drive_info.begin(), cached_drive_info.end(),
              [](const drive_info_t& a, const drive_info_t& b) {
                  uint8_t slot_a = a.key.slot;
                  uint8_t slot_b = b.key.slot;
                  uint8_t drive_a = a.key.drive;
                  uint8_t drive_b = b.key.drive;
                  
                  if (slot_a != slot_b) {
                      return slot_a > slot_b;  // Higher slots first
                  }
                  return drive_a < drive_b;  // Lower drive numbers first within slot
              });
    
    return cached_drive_info;
}