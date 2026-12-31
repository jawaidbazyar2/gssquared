/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "util/SystemConfig.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "device_info.hpp"
#include "devices/displaypp/VideoScanner.hpp"
#include "paths.hpp"
#include "util/Connections.hpp"
#include "util/SystemSettings.hpp"
#include "util/toml.hpp"
#include "util/uuid.hpp"

namespace {

std::string to_lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string join_path(const std::string& dir, const std::string& file) {
    if (dir.empty()) {
        return file;
    }
    std::filesystem::path p(dir);
    p /= file;
    return p.lexically_normal().string();
}

std::string resolve_path(const std::string& base_dir, const std::string& path) {
    if (path.empty() || Paths::is_absolute(path)) {
        return path;
    }
    return join_path(base_dir, path);
}

bool decode_bram_hex(const std::string& hex, std::array<uint8_t, 256>& out) {
    std::string digits;
    digits.reserve(hex.size());
    for (unsigned char c : hex) {
        if (std::isspace(c)) {
            continue;
        }
        if (!std::isxdigit(c)) {
            return false;
        }
        digits.push_back(static_cast<char>(c));
    }
    if (digits.size() != 512) {
        return false;
    }
    for (int i = 0; i < 256; ++i) {
        const int hi = std::isdigit(static_cast<unsigned char>(digits[i * 2]))
                           ? digits[i * 2] - '0'
                           : 10 + std::tolower(static_cast<unsigned char>(digits[i * 2])) - 'a';
        const int lo = std::isdigit(static_cast<unsigned char>(digits[i * 2 + 1]))
                           ? digits[i * 2 + 1] - '0'
                           : 10 + std::tolower(static_cast<unsigned char>(digits[i * 2 + 1])) - 'a';
        out[static_cast<size_t>(i)] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

std::string encode_bram_hex(const std::array<uint8_t, 256>& bytes) {
    static const char kHex[] = "0123456789abcdef";
    std::string out(512, '0');
    for (int i = 0; i < 256; ++i) {
        out[static_cast<size_t>(i * 2)] = kHex[bytes[static_cast<size_t>(i)] >> 4];
        out[static_cast<size_t>(i * 2 + 1)] = kHex[bytes[static_cast<size_t>(i)] & 0x0F];
    }
    return out;
}

bool read_bram_bin(const std::string& path, std::array<uint8_t, 256>& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    in.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return in && in.gcount() == static_cast<std::streamsize>(out.size());
}

PlatformFlags_t platform_flag(PlatformId_t platform) {
    switch (platform) {
        case PLATFORM_APPLE_II: return PLATFLAG_APPLE_II;
        case PLATFORM_APPLE_II_PLUS: return PLATFLAG_APPLE_II_PLUS;
        case PLATFORM_APPLE_IIE: return PLATFLAG_APPLE_IIE;
        case PLATFORM_APPLE_IIE_ENHANCED: return PLATFLAG_APPLE_IIE_ENHANCED;
        case PLATFORM_APPLE_IIE_65816: return PLATFLAG_APPLE_IIE_65816;
        case PLATFORM_APPLE_IIGS: return PLATFLAG_APPLE_IIGS;
        case PLATFORM_APPLE_IIGS_ROM3: return PLATFLAG_APPLE_IIGS_ROM3;
        case PLATFORM_APPLE_IIX: return PLATFLAG_APPLE_IIX;
        default: return PLATFLAG_NONE;
    }
}

std::optional<PlatformId_t> parse_platform(const std::string& value, std::string& error_out) {
    static const std::unordered_map<std::string, PlatformId_t> map = {
        {"apple2", PLATFORM_APPLE_II},
        {"apple2plus", PLATFORM_APPLE_II_PLUS},
        {"apple2e", PLATFORM_APPLE_IIE},
        {"apple2e_enhanced", PLATFORM_APPLE_IIE_ENHANCED},
        {"apple2e_65816", PLATFORM_APPLE_IIE_65816},
        {"apple2gs", PLATFORM_APPLE_IIGS},
        {"apple2gs_rom3", PLATFORM_APPLE_IIGS_ROM3},
#ifdef GS2_ENABLE_IIX
        {"apple2x", PLATFORM_APPLE_IIX},
#endif
    };
    const auto it = map.find(value);
    if (it == map.end()) {
        error_out = "Unknown platform: " + value;
        return std::nullopt;
    }
    return it->second;
}

std::optional<clock_set_t> parse_clock(const std::string& value, std::string& error_out) {
    if (value == "ntsc") return CLOCK_SET_US;
    if (value == "pal") return CLOCK_SET_PAL;
    error_out = "Unknown clock: " + value;
    return std::nullopt;
}

video_scanner_t derive_scanner(PlatformId_t platform, clock_set_t clock_set) {
    switch (platform) {
        case PLATFORM_APPLE_II:
        case PLATFORM_APPLE_II_PLUS:
            return Scanner_AppleII;
        case PLATFORM_APPLE_IIGS:
        case PLATFORM_APPLE_IIGS_ROM3:
        case PLATFORM_APPLE_IIX:
            return Scanner_AppleIIgs;
        case PLATFORM_APPLE_IIE:
        case PLATFORM_APPLE_IIE_ENHANCED:
        case PLATFORM_APPLE_IIE_65816:
            if (clock_set == CLOCK_SET_PAL) {
                return Scanner_AppleIIePAL;
            }
            return Scanner_AppleIIe;
        default:
            return Scanner_AppleII;
    }
}

std::optional<video_scanner_t> parse_scanner(const std::string& value, std::string& error_out) {
    static const std::unordered_map<std::string, video_scanner_t> map = {
        {"apple2", Scanner_AppleII},
        {"apple2e", Scanner_AppleIIe},
        {"apple2e_pal", Scanner_AppleIIePAL},
        {"apple2gs", Scanner_AppleIIgs},
    };
    const auto it = map.find(value);
    if (it == map.end()) {
        error_out = "Unknown scanner: " + value;
        return std::nullopt;
    }
    return it->second;
}

// TODO: I'm not sure this is really necessary.
std::string canonical_card_name(const std::string& value) {
    static const std::unordered_map<std::string, std::string> aliases = {
        {"pdblock3", "bazfast3"},
        {"smartport", "bazfast3"},
        {"pdblock2", "prodos_block2"},
    };
    const auto it = aliases.find(value);
    if (it != aliases.end()) {
        return it->second;
    }
    return value;
}

std::optional<device_id> parse_card_type(const std::string& value, std::string& error_out) {
    static const std::unordered_map<std::string, device_id> map = {
        {"language_card", DEVICE_ID_LANGUAGE_CARD},
        {"prodos_block", DEVICE_ID_PRODOS_BLOCK},
        {"prodos_clock", DEVICE_ID_PRODOS_CLOCK},
        {"disk_ii", DEVICE_ID_DISK_II},
        {"mem_expansion", DEVICE_ID_MEM_EXPANSION},
        {"thunder_clock", DEVICE_ID_THUNDER_CLOCK},
        {"prodos_block2", DEVICE_ID_PD_BLOCK2},
        {"parallel", DEVICE_ID_PARALLEL},
        {"videx", DEVICE_ID_VIDEX},
        {"mockingboard", DEVICE_ID_MOCKINGBOARD},
        {"phasor", DEVICE_ID_PHASOR},
        {"mouse", DEVICE_ID_MOUSE},
        {"vidhd", DEVICE_ID_VIDHD},
        {"bazfast3", DEVICE_ID_PD_BLOCK3},
        {"second_sight", DEVICE_ID_SECOND_SIGHT},
        {"uthernet2", DEVICE_ID_UTHERNET2},
        {"super_serial", DEVICE_ID_SUPER_SERIAL},
        {"voc", DEVICE_ID_VOC},
        {"ramworks", DEVICE_ID_RAMWORKS},
        {"softcard", DEVICE_ID_SOFTCARD},
    };
    const std::string canonical = canonical_card_name(value);
    const auto it = map.find(canonical);
    if (it == map.end()) {
        error_out = "Unknown card type: " + value;
        return std::nullopt;
    }
    return it->second;
}

bool slot_allows_device(int slot, const DeviceInfo_t* device) {
    if (slot < 0 || slot >= NUM_SLOTS) {
        return false;
    }
    // slots_allowed == 0 means motherboard / non-slot device, not "any slot".
    if (device->slots_allowed == 0) {
        return false;
    }
    return (device->slots_allowed & (1u << slot)) != 0;
}

struct PhasorLevel {
    const char* key;
    int PhasorConfig::*member;
    int minimum, maximum;
};

constexpr PhasorLevel phasor_levels[] = {
    {"ssi_volume_db", &PhasorConfig::ssi_volume_db, -5, 5},
    {"bass", &PhasorConfig::bass, -8, 8},
    {"mid", &PhasorConfig::mid, -8, 8},
    {"treble", &PhasorConfig::treble, -8, 8},
    {"volume", &PhasorConfig::volume, -8, 8},
    {"warmth", &PhasorConfig::warmth, 0, 8},
};

template<size_t N>
bool read_phasor_pan(const toml::node& value, const std::string& key,
                     std::array<uint8_t, N>& pan, std::string& error) {
    const auto* array = value.as_array();
    if (!array || array->size() != N) {
        error = "Phasor " + key + " requires " + std::to_string(N) + " pan values";
        return false;
    }
    for (size_t i = 0; i < N; ++i) {
        const auto* position = (*array)[i].as_integer();
        if (!position || position->get() < 0 || position->get() > 15) {
            error = "Phasor " + key + " pan values must be integers from 0 to 15";
            return false;
        }
        pan[i] = static_cast<uint8_t>(position->get());
    }
    return true;
}

template<size_t N>
void write_phasor_pan(std::ostream& out, const char* key, const std::array<uint8_t, N>& pan) {
    out << key << " = [";
    for (size_t i = 0; i < N; ++i) {
        if (i) out << ", ";
        out << static_cast<unsigned>(pan[i]);
    }
    out << "]\n";
}

// Same ID for all models of a card (DeviceInfo_t::model_of).
device_id card_of(device_id id) {
    const DeviceInfo_t* device = get_device_info(id);
    return device != nullptr && device->model_of != DEVICE_ID_NONE ? device->model_of : id;
}

bool validate_cards(const SystemConfig_t& config, PlatformId_t platform,
                    const std::vector<card_extra_t>* card_extras,
                    std::vector<std::string>* warnings, std::string& error_out) {
    // First installed model of each card, keyed by card_of().
    std::unordered_map<device_id, device_id> cards_used;
    const PlatformFlags_t flag = platform_flag(platform);

    for (int slot = 0; slot < NUM_SLOTS; ++slot) {
        const device_id id = config.slot_devices[slot];
        if (id == DEVICE_ID_NONE) {
            continue;
        }

        const DeviceInfo_t* device = get_device_info(id);
        if (device == nullptr) {
            error_out = "Invalid device id in slot " + std::to_string(slot);
            return false;
        }

        if (device->slots_allowed == 0) {
            error_out = "Device " + std::string(device->name) + " is not a slot card (slot "
                        + std::to_string(slot) + ")";
            return false;
        }

        if ((device->platform_flags & flag) == 0) {
            error_out = "Card " + std::string(card_type_name(id)) + " is not allowed on platform "
                        + std::string(platform_name(platform));
            return false;
        }

        if (!slot_allows_device(slot, device)) {
            error_out = "Card " + std::string(card_type_name(id)) + " is not allowed in slot "
                        + std::to_string(slot);
            return false;
        }

        const auto [used, first] = cards_used.emplace(card_of(id), id);
        if (!device->multipleInstances && !first) {
            error_out = used->second == id
                ? "Multiple instances of card " + std::string(card_type_name(id)) + " are not allowed"
                : "Cards " + std::string(card_type_name(used->second)) + " and "
                    + card_type_name(id) + " are models of one card; choose one";
            return false;
        }
    }

    if (card_extras != nullptr && warnings != nullptr) {
        for (const auto& extra : *card_extras) {
            if (extra.slot < 0 || extra.slot >= NUM_SLOTS) {
                continue;
            }
            if (config.slot_devices[extra.slot] != DEVICE_ID_PARALLEL) {
                warnings->push_back("parallel output on slot " + std::to_string(extra.slot)
                                    + " ignored: card is not parallel");
            }
        }
    }

    return true;
}

bool validate_storage(const std::vector<disk_mount_t>& mounts, std::string& error_out) {
    std::unordered_set<uint32_t> seen;
    for (const auto& mount : mounts) {
        if (mount.slot >= NUM_SLOTS) {
            error_out = "Storage slot out of range: " + std::to_string(mount.slot);
            return false;
        }
        const int drive_1based = static_cast<int>(mount.drive) + 1;
        if (drive_1based < 1 || drive_1based > 6) {
            error_out = "Storage drive out of range (1-6): " + std::to_string(drive_1based);
            return false;
        }
        const uint32_t key = (static_cast<uint32_t>(mount.slot) << 16)
                           | static_cast<uint32_t>(mount.drive);
        if (seen.count(key)) {
            error_out = "Duplicate storage entry for slot " + std::to_string(mount.slot)
                        + " drive " + std::to_string(drive_1based);
            return false;
        }
        seen.insert(key);
        if (mount.filename.empty()) {
            error_out = "Storage image path is empty for slot " + std::to_string(mount.slot)
                        + " drive " + std::to_string(drive_1based);
            return false;
        }
    }
    return true;
}

// TODO: none of this has been tested yet.
bool validate_connections(PlatformId_t platform,
                          const std::vector<connection_config_t>& connections,
                          std::string& error_out) {
    struct conn_key {
        int slot;
        std::string port;
        bool operator==(const conn_key& other) const {
            return slot == other.slot && port == other.port;
        }
    };
    struct conn_hash {
        size_t operator()(const conn_key& key) const {
            return std::hash<int>()(key.slot) ^ (std::hash<std::string>()(key.port) << 1);
        }
    };

    std::unordered_set<conn_key, conn_hash> seen;

    for (const auto& conn : connections) {
        if (!conn.slot.has_value() && !platform_is_iigs(platform)) {
            error_out = "Built-in serial port connections require an Apple IIgs platform";
            return false;
        }

        std::string port = conn.port.empty() ? "a" : to_lower(conn.port);
        if (port != "a" && port != "b") {
            error_out = "Invalid connection port: " + conn.port;
            return false;
        }

        // Normalize so legacy port=a/b and slot=1/2 collide correctly.
        const connection_key_t nk = normalize_connection_key(conn.slot, port);
        const conn_key key{nk.slot, nk.port};
        if (seen.count(key)) {
            error_out = "Duplicate connection for slot " + std::to_string(nk.slot);
            return false;
        }
        seen.insert(key);

        const std::string device = to_lower(conn.device);
        if (device != "none" && device != "file" && device != "echo" &&
            device != "modem" && device != "clipboard" && device != "serial" &&
            device != "printer" && device != "netprinter") {
            error_out = "Unknown connection device: " + conn.device;
            return false;
        }
        if (device == "serial" && conn.path.empty()) {
            error_out = "[[connections]] serial device requires path";
            return false;
        }
        if (device == "netprinter") {
            if (conn.host.empty()) {
                error_out = "[[connections]] netprinter device requires host";
                return false;
            }
            if (conn.tcp_port < 1 || conn.tcp_port > 65535) {
                error_out = "[[connections]] netprinter device requires port in 1-65535";
                return false;
            }
        }
        // path is optional for device=file (runtime may auto-generate capture names).
    }
    return true;
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.erase(s.begin());
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.pop_back();
    }
    return s;
}

bool is_valid_settings_key(const std::string& key) {
    if (key.empty()) {
        return false;
    }
    for (char c : key) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.') {
            return false;
        }
    }
    return true;
}

bool looks_like_settings_file(const std::string& path) {
    const std::string basename = std::filesystem::path(path).filename().string();
    if (Paths::ends_with_icase(basename, "Settings.txt")) {
        return true;
    }

    std::ifstream in(path);
    if (!in) {
        return false;
    }

    std::string line;
    while (std::getline(in, line)) {
        const size_t comment = line.find('#');
        if (comment != std::string::npos) {
            line = line.substr(0, comment);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        if (line.rfind("gs2_version", 0) == 0) {
            return false;
        }
        const size_t split = line.find_first_of(" \t");
        if (split == std::string::npos) {
            return false;
        }
        const std::string key = trim(line.substr(0, split));
        const std::string value = trim(line.substr(split + 1));
        return is_valid_settings_key(key) && !value.empty();
    }
    return false;
}

} // namespace

const char* platform_name(PlatformId_t platform) {
    switch (platform) {
        case PLATFORM_APPLE_II: return "apple2";
        case PLATFORM_APPLE_II_PLUS: return "apple2plus";
        case PLATFORM_APPLE_IIE: return "apple2e";
        case PLATFORM_APPLE_IIE_ENHANCED: return "apple2e_enhanced";
        case PLATFORM_APPLE_IIE_65816: return "apple2e_65816";
        case PLATFORM_APPLE_IIGS: return "apple2gs";
        case PLATFORM_APPLE_IIGS_ROM3: return "apple2gs_rom3";
        case PLATFORM_APPLE_IIX: return "apple2x";
        default: return "unknown";
    }
}

const char* clock_name(clock_set_t clock_set) {
    switch (clock_set) {
        case CLOCK_SET_US: return "ntsc";
        case CLOCK_SET_PAL: return "pal";
        default: return "unknown";
    }
}

const char* speed_name(clock_mode_t mode) {
    switch (mode) {
        case CLOCK_1_024MHZ: return "1.024mhz";
        case CLOCK_2_8MHZ: return "2.8mhz";
        case CLOCK_7_159MHZ: return "7.159mhz";
        case CLOCK_14_3MHZ: return "14.3mhz";
        case CLOCK_FREE_RUN: return "ludicrous";
        default: return "unknown";
    }
}

const char* display_name(int display_monitor) {
    switch (display_monitor) {
        case DISPLAY_MONITOR_COMPOSITE: return "composite";
        case DISPLAY_MONITOR_RGB: return "rgb";
        case DISPLAY_MONITOR_GREEN: return "green";
        case DISPLAY_MONITOR_AMBER: return "amber";
        case DISPLAY_MONITOR_WHITE: return "white";
        default: return "unknown";
    }
}

std::optional<clock_mode_t> parse_speed(const std::string& value, std::string& error_out) {
    std::string lower = value;
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (lower == "1.024mhz") return CLOCK_1_024MHZ;
    if (lower == "2.8mhz") return CLOCK_2_8MHZ;
    if (lower == "7.159mhz") return CLOCK_7_159MHZ;
    if (lower == "14.3mhz") return CLOCK_14_3MHZ;
    if (lower == "ludicrous") return CLOCK_FREE_RUN;
    error_out = "Unknown speed: " + value;
    return std::nullopt;
}

std::optional<int> parse_display(const std::string& value, std::string& error_out) {
    std::string lower = value;
    for (char& c : lower) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (lower == "composite" || lower == "color" || lower == "ntsc") {
        return DISPLAY_MONITOR_COMPOSITE;
    }
    if (lower == "rgb") {
        return DISPLAY_MONITOR_RGB;
    }
    if (lower == "green" || lower == "mono") {
        return DISPLAY_MONITOR_GREEN;
    }
    if (lower == "amber") {
        return DISPLAY_MONITOR_AMBER;
    }
    if (lower == "white") {
        return DISPLAY_MONITOR_WHITE;
    }
    error_out = "Unknown display: " + value;
    return std::nullopt;
}

const char* scanner_name(video_scanner_t scanner) {
    switch (scanner) {
        case Scanner_AppleII: return "apple2";
        case Scanner_AppleIIe: return "apple2e";
        case Scanner_AppleIIePAL: return "apple2e_pal";
        case Scanner_AppleIIgs: return "apple2gs";
        default: return "unknown";
    }
}

const char* card_type_name(device_id id) {
    switch (id) {
        case DEVICE_ID_LANGUAGE_CARD: return "language_card";
        case DEVICE_ID_PRODOS_BLOCK: return "prodos_block";
        case DEVICE_ID_PRODOS_CLOCK: return "prodos_clock";
        case DEVICE_ID_DISK_II: return "disk_ii";
        case DEVICE_ID_MEM_EXPANSION: return "mem_expansion";
        case DEVICE_ID_THUNDER_CLOCK: return "thunder_clock";
        case DEVICE_ID_PD_BLOCK2: return "prodos_block2";
        case DEVICE_ID_PARALLEL: return "parallel";
        case DEVICE_ID_VIDEX: return "videx";
        case DEVICE_ID_MOCKINGBOARD: return "mockingboard";
        case DEVICE_ID_PHASOR: return "phasor";
        case DEVICE_ID_MOUSE: return "mouse";
        case DEVICE_ID_VIDHD: return "vidhd";
        case DEVICE_ID_PD_BLOCK3: return "bazfast3";
        case DEVICE_ID_SECOND_SIGHT: return "second_sight";
        case DEVICE_ID_UTHERNET2: return "uthernet2";
        case DEVICE_ID_SUPER_SERIAL: return "super_serial";
        case DEVICE_ID_VOC: return "voc";
        case DEVICE_ID_RAMWORKS: return "ramworks";
        case DEVICE_ID_SOFTCARD: return "softcard";
        default: return "none";
    }
}

static const char* card_display_name(device_id id) {
    switch (id) {
        case DEVICE_ID_LANGUAGE_CARD: return "Language Card";
        case DEVICE_ID_PRODOS_BLOCK: return "ProDOS Block";
        case DEVICE_ID_PRODOS_CLOCK: return "ProDOS Clock";
        case DEVICE_ID_DISK_II: return "Disk II Controller";
        case DEVICE_ID_MEM_EXPANSION: return "Memory Expansion";
        case DEVICE_ID_THUNDER_CLOCK: return "Thunder Clock";
        case DEVICE_ID_PD_BLOCK2: return "ProDOS Block 2";
        case DEVICE_ID_PARALLEL: return "Parallel Interface";
        case DEVICE_ID_VIDEX: return "Videx VideoTerm";
        case DEVICE_ID_MOCKINGBOARD: return "Mockingboard C";
        case DEVICE_ID_PHASOR: return "Phasor";
        case DEVICE_ID_MOUSE: return "Apple Mouse II";
        case DEVICE_ID_VIDHD: return "VIDHD";
        case DEVICE_ID_PD_BLOCK3: return "BazFast 3";
        case DEVICE_ID_SECOND_SIGHT: return "Second Sight";
        case DEVICE_ID_UTHERNET2: return "Uthernet II";
        case DEVICE_ID_SUPER_SERIAL: return "Super Serial Card";
        case DEVICE_ID_VOC: return "Video Overlay Card";
        case DEVICE_ID_RAMWORKS: return "RamWorks";
        case DEVICE_ID_SOFTCARD: return "Z-80 SoftCard";
        default: return "None";
    }
}

std::vector<slot_card_choice_t> cards_allowed_for_slot(
    PlatformId_t platform, int slot, const device_id occupied_slots[NUM_SLOTS]) {
    std::vector<slot_card_choice_t> out;
    if (slot < 0 || slot >= NUM_SLOTS) {
        return out;
    }

    const PlatformFlags_t flag = platform_flag(platform);
    for (int i = 1; i < NUM_DEVICE_IDS; ++i) {
        const device_id id = static_cast<device_id>(i);
        const DeviceInfo_t* device = get_device_info(id);
        if (device == nullptr || device->slots_allowed == 0) {
            continue; // motherboard / non-slot device
        }
        if ((device->platform_flags & flag) == 0) {
            continue;
        }
        if ((device->slots_allowed & (1u << slot)) == 0) {
            continue;
        }
        if (occupied_slots != nullptr && !device->multipleInstances) {
            bool used_elsewhere = false;
            for (int s = 0; s < NUM_SLOTS; ++s) {
                if (s != slot && card_of(occupied_slots[s]) == card_of(id)) {
                    used_elsewhere = true;
                    break;
                }
            }
            if (used_elsewhere) {
                continue;
            }
        }
        out.push_back({id, card_type_name(id), card_display_name(id)});
    }
    return out;
}

bool validate_slot_devices(const SystemConfig_t& config, std::string& error_out) {
    return validate_cards(config, config.platform_id, nullptr, nullptr, error_out);
}

static std::string toml_escape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\' || c == '"') {
            out.push_back('\\');
            out.push_back(c);
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\t') {
            out += "\\t";
        } else {
            out.push_back(c);
        }
    }
    return out;
}

void SystemConfig::set_from_parts(const SystemConfig_t& config,
                                  const std::vector<disk_mount_t>& mounts,
                                  const std::vector<connection_config_t>& connections) {
    clear();
    name_ = config.name ? config.name : "";
    description_ = config.description ? config.description : "";
    id_ = config.id ? config.id : "";
    if (id_.empty()) {
        id_ = generate_uuid_v4();
    }
    config_data_ = config;
    config_data_.builtin = false;
    mounts_ = mounts;
    connections_ = connections;
    gs2_version_ = 1;
    sync_config_pointers();
}

void SystemConfig::set_bram(const uint8_t* data, size_t len) {
    if (!data || len != 256) {
        bram_.reset();
        return;
    }
    std::array<uint8_t, 256> bytes{};
    std::copy(data, data + 256, bytes.begin());
    bram_ = bytes;
}

bool SystemConfig::import_legacy_bram() {
    if (bram_) {
        return false;
    }

    std::vector<std::string> candidates;
    if (!path_.empty()) {
        candidates.push_back(Paths::bram_sidecar_path(path_));
    }
    if (!id_.empty()) {
        candidates.push_back(Paths::legacy_pref_bram_path(id_));
        std::string docs_id;
        Paths::calc_user_systems(docs_id, id_ + ".bram");
        candidates.push_back(docs_id);
    }

    std::array<uint8_t, 256> bytes{};
    for (const auto& candidate : candidates) {
        if (read_bram_bin(candidate, bytes)) {
            bram_ = bytes;
            std::cout << "Imported legacy BRAM from " << candidate << std::endl;
            return true;
        }
    }
    return false;
}

bool SystemConfig::save(const std::string& path, std::string& error_out) {
    if (name_.empty() && !(config_data_.name && config_data_.name[0])) {
        error_out = "name must not be empty";
        return false;
    }
    if (id_.empty()) {
        id_ = generate_uuid_v4();
        sync_config_pointers();
    }
    const std::string& name_to_write = !name_.empty() ? name_ : std::string(config_data_.name);

    std::ofstream out(path);
    if (!out) {
        error_out = "Failed to open file for writing: " + path;
        return false;
    }

    out << "gs2_version = 1\n";
    out << "id = \"" << toml_escape(id_) << "\"\n";
    out << "name = \"" << toml_escape(name_to_write) << "\"\n";
    if (!description_.empty()) {
        out << "description = \"" << toml_escape(description_) << "\"\n";
    }
    out << "platform = \"" << platform_name(config_data_.platform_id) << "\"\n";
    out << "clock = \"" << clock_name(config_data_.clock_set) << "\"\n";
    out << "scanner = \"" << scanner_name(config_data_.scanner_type) << "\"\n";
    if (config_data_.clock_mode != INVALID_CLOCK_MODE) {
        out << "speed = \"" << speed_name(config_data_.clock_mode) << "\"\n";
    }
    if (config_data_.display_monitor != DISPLAY_MONITOR_UNSET) {
        out << "display = \"" << display_name(config_data_.display_monitor) << "\"\n";
    }
    out << "builtin = false\n";
    if (bram_) {
        out << "bram = \"" << encode_bram_hex(*bram_) << "\"\n";
    }

    for (int slot = 0; slot < NUM_SLOTS; ++slot) {
        const device_id id = config_data_.slot_devices[slot];
        if (id == DEVICE_ID_NONE) continue;
        out << "\n[[cards]]\n";
        out << "slot = " << slot << "\n";
        out << "card = \"" << card_type_name(id) << "\"\n";
        if (id == DEVICE_ID_PHASOR) {
            const PhasorConfig& mixer = config_data_.phasor[slot];
            constexpr PhasorConfig defaults{};
            for (const auto& level : phasor_levels) {
                if (mixer.*level.member != defaults.*level.member)
                    out << level.key << " = " << mixer.*level.member << "\n";
            }
            if (mixer.soft_limiter) out << "soft_limiter = true\n";
            if (mixer.ssi_pan != defaults.ssi_pan) write_phasor_pan(out, "ssi_pan", mixer.ssi_pan);
            if (mixer.ay_pan != defaults.ay_pan) write_phasor_pan(out, "ay_pan", mixer.ay_pan);
        }
        for (const auto& [key, value] : config_data_.card_properties[slot]) {
            out << key << " = \"" << toml_escape(value) << "\"\n";
        }
    }

    const std::string base_dir = Paths::get_directory(path);
    for (const auto& mount : mounts_) {
        out << "\n[[storage]]\n";
        out << "slot = " << mount.slot << "\n";
        out << "drive = " << (mount.drive + 1) << "\n";
        const std::string image = Paths::make_config_relative(base_dir, mount.filename);
        out << "image = \"" << toml_escape(image) << "\"\n";
    }

    for (const auto& conn : connections_) {
        out << "\n[[connections]]\n";
        const connection_key_t nk = normalize_connection_key(conn.slot, conn.port);
        out << "slot = " << nk.slot << "\n";
        out << "device = \"" << toml_escape(to_lower(conn.device)) << "\"\n";
        if (!conn.path.empty()) {
            std::string cpath = conn.path;
            if (to_lower(conn.device) != "serial") {
                cpath = Paths::make_config_relative(base_dir, cpath);
            }
            out << "path = \"" << toml_escape(cpath) << "\"\n";
        }
        if (!conn.remote_url.empty()) {
            out << "remote_url = \"" << toml_escape(conn.remote_url) << "\"\n";
        }
        if (to_lower(conn.device) == "netprinter") {
            if (!conn.host.empty()) {
                out << "host = \"" << toml_escape(conn.host) << "\"\n";
            }
            if (conn.tcp_port > 0) {
                out << "port = " << conn.tcp_port << "\n";
            }
        }
    }

    if (!out) {
        error_out = "Write failed: " + path;
        return false;
    }
    path_ = path;
    return true;
}

bool SystemConfig::fallback_to_settings(const std::string& path, std::string& error_out) {
    if (!looks_like_settings_file(path)) {
        return false;
    }
    clear();
    path_ = path;
    settings_source_ = true;
    return load_settings(path, error_out);
}

void SystemConfig::sync_config_pointers() {
    config_data_.name = name_.c_str();
    config_data_.description = description_.c_str();
    config_data_.id = id_.c_str();
}

void SystemConfig::clear() {
    path_.clear();
    name_.clear();
    description_.clear();
    id_.clear();
    gs2_version_ = 0;
    settings_source_ = false;
    config_data_ = {};
    mounts_.clear();
    connections_.clear();
    card_extras_.clear();
    warnings_.clear();
    extensions_.clear();
    bram_.reset();
    for (int i = 0; i < NUM_SLOTS; ++i) {
        config_data_.slot_devices[i] = DEVICE_ID_NONE;
    }
    config_data_.builtin = false;
    sync_config_pointers();
}

ConfigFileKind detect_config_file_kind(const std::string& path) {
    const std::string basename = std::filesystem::path(path).filename().string();
    if (Paths::ends_with_icase(basename, "Profiles.txt")) {
        return ConfigFileKind::Profiles;
    }
    if (Paths::ends_with_icase(basename, "Settings.txt")) {
        return ConfigFileKind::Settings;
    }
    if (Paths::ends_with_icase(basename, ".gs2pack")) {
        return ConfigFileKind::Pack;
    }
    if (Paths::ends_with_icase(basename, ".gs2")) {
        return ConfigFileKind::Gs2;
    }
    return ConfigFileKind::Unknown;
}

bool SystemConfig::load(const std::string& path, std::string& error_out) {
    clear();
    path_ = path;

    switch (detect_config_file_kind(path)) {
        case ConfigFileKind::Gs2:
            return load_gs2(path, error_out);
        case ConfigFileKind::Settings:
            settings_source_ = true;
            return load_settings(path, error_out);
        case ConfigFileKind::Profiles:
            error_out = "Profiles.txt is a catalog file, not a system configuration";
            return false;
        case ConfigFileKind::Pack:
            error_out = "A .gs2pack must be extracted before it can be loaded";
            return false;
        case ConfigFileKind::Unknown:
            error_out = "Not a .gs2 or Settings.txt file";
            return false;
    }
    error_out = "Unknown config file type";
    return false;
}

bool SystemConfig::finalize_load(std::string& error_out) {
    if (!validate_cards(config_data_, config_data_.platform_id, &card_extras_, &warnings_, error_out)) {
        return false;
    }
    if (!validate_storage(mounts_, error_out)) {
        return false;
    }
    if (!validate_connections(config_data_.platform_id, connections_, error_out)) {
        return false;
    }
    return true;
}

bool SystemConfig::load_gs2(const std::string& path, std::string& error_out) {
    const auto filename = std::filesystem::u8path(path);
    std::ifstream input;
    errno = 0;
    input.open(filename, std::ios::binary);
    if (!input.is_open()) {
        const int code = errno;
        error_out = "Cannot open file for reading";
        if (code != 0) {
            error_out += ": " + std::generic_category().message(code)
                       + " (errno " + std::to_string(code) + ")";
        }
        return false;
    }

    toml::table table;
    try {
        table = toml::parse(input, path);
    } catch (const toml::parse_error& err) {
        if (fallback_to_settings(path, error_out)) {
            return true;
        }
        error_out = std::string("TOML parse error: ") + err.what();
        return false;
    }

    const auto version_node = table["gs2_version"];
    if (!version_node.is_integer()) {
        if (fallback_to_settings(path, error_out)) {
            return true;
        }
        error_out = "Missing or invalid gs2_version";
        return false;
    }
    gs2_version_ = static_cast<int>(*version_node.value<int64_t>());
    if (gs2_version_ != 1) {
        error_out = "Unsupported gs2_version: " + std::to_string(gs2_version_);
        return false;
    }

    const auto name_node = table["name"];
    if (!name_node.is_string()) {
        error_out = "Missing or invalid name";
        return false;
    }
    name_ = std::string(*name_node.value<std::string>());
    if (name_.empty()) {
        error_out = "name must not be empty";
        return false;
    }

    if (const auto desc_node = table["description"]; desc_node.is_string()) {
        description_ = std::string(*desc_node.value<std::string>());
    }

    if (const auto id_node = table["id"]; id_node.is_string()) {
        id_ = std::string(*id_node.value<std::string>());
    }

    const auto platform_node = table["platform"];
    if (!platform_node.is_string()) {
        error_out = "Missing or invalid platform";
        return false;
    }
    const auto platform = parse_platform(std::string(*platform_node.value<std::string>()), error_out);
    if (!platform.has_value()) {
        return false;
    }
    config_data_.platform_id = *platform;

    clock_set_t clock_set = CLOCK_SET_US;
    if (const auto clock_node = table["clock"]; clock_node.is_string()) {
        const auto parsed = parse_clock(std::string(*clock_node.value<std::string>()), error_out);
        if (!parsed.has_value()) {
            return false;
        }
        clock_set = *parsed;
    }
    config_data_.clock_set = clock_set;

    if (platform_is_iigs(config_data_.platform_id) && clock_set == CLOCK_SET_PAL) {
        error_out = "clock=pal is not valid for Apple IIgs platforms";
        return false;
    }

    if (const auto scanner_node = table["scanner"]; scanner_node.is_string()) {
        const auto parsed = parse_scanner(std::string(*scanner_node.value<std::string>()), error_out);
        if (!parsed.has_value()) {
            return false;
        }
        config_data_.scanner_type = *parsed;
    } else {
        config_data_.scanner_type = derive_scanner(config_data_.platform_id, clock_set);
    }

    if (const auto speed_node = table["speed"]; speed_node.is_string()) {
        const auto parsed = parse_speed(std::string(*speed_node.value<std::string>()), error_out);
        if (!parsed.has_value()) {
            return false;
        }
        config_data_.clock_mode = *parsed;
    } else {
        config_data_.clock_mode = INVALID_CLOCK_MODE;
    }

    if (const auto display_node = table["display"]; display_node.is_string()) {
        const auto parsed = parse_display(std::string(*display_node.value<std::string>()), error_out);
        if (!parsed.has_value()) {
            return false;
        }
        config_data_.display_monitor = *parsed;
    } else {
        config_data_.display_monitor = DISPLAY_MONITOR_UNSET;
    }

    if (const auto builtin_node = table["builtin"]; builtin_node.is_boolean()) {
        config_data_.builtin = *builtin_node.value<bool>();
    } else {
        config_data_.builtin = false;
    }

    sync_config_pointers();

    const std::string base_dir = Paths::get_directory(path);

    if (const auto cards = table["cards"].as_array()) {
        for (const auto& entry : *cards) {
            const auto* card_table = entry.as_table();
            if (card_table == nullptr) {
                error_out = "Invalid [[cards]] entry";
                return false;
            }

            const auto slot_node = (*card_table)["slot"];
            if (!slot_node.is_integer()) {
                error_out = "[[cards]] entry missing slot";
                return false;
            }
            const int slot = static_cast<int>(*slot_node.value<int64_t>());
            if (slot < 0 || slot >= NUM_SLOTS) {
                error_out = "[[cards]] slot out of range: " + std::to_string(slot);
                return false;
            }
            if (config_data_.slot_devices[slot] != DEVICE_ID_NONE) {
                error_out = "Duplicate [[cards]] slot: " + std::to_string(slot);
                return false;
            }

            const auto card_node = (*card_table)["card"];
            if (!card_node.is_string()) {
                error_out = "[[cards]] entry missing card";
                return false;
            }
            const auto card_id = parse_card_type(std::string(*card_node.value<std::string>()), error_out);
            if (!card_id.has_value()) {
                return false;
            }
            config_data_.slot_devices[slot] = *card_id;

            static const std::unordered_set<std::string> common_keys = {"slot", "card"};
            for (const auto& [key, value] : *card_table) {
                const std::string key_str(key);
                if (common_keys.count(key_str)) {
                    continue;
                }
                if (*card_id == DEVICE_ID_PHASOR) {
                    PhasorConfig& mixer = config_data_.phasor[slot];
                    if (key_str == "ssi_pan") {
                        if (!read_phasor_pan(value, key_str, mixer.ssi_pan, error_out)) return false;
                        continue;
                    }
                    if (key_str == "ay_pan") {
                        if (!read_phasor_pan(value, key_str, mixer.ay_pan, error_out)) return false;
                        continue;
                    }
                    if (key_str == "soft_limiter") {
                        if (!value.is_boolean()) {
                            error_out = "Phasor soft_limiter must be a boolean";
                            return false;
                        }
                        mixer.soft_limiter = value.as_boolean()->get();
                        continue;
                    }
                    const auto level = std::find_if(std::begin(phasor_levels), std::end(phasor_levels),
                        [&](const PhasorLevel& candidate) { return key_str == candidate.key; });
                    if (level != std::end(phasor_levels)) {
                        const auto* number = value.as_integer();
                        if (!number || number->get() < level->minimum || number->get() > level->maximum) {
                            error_out = "Phasor " + key_str + " must be an integer from "
                                + std::to_string(level->minimum) + " to " + std::to_string(level->maximum);
                            return false;
                        }
                        mixer.*level->member = static_cast<int>(number->get());
                        continue;
                    }
                }
                if (*card_id == DEVICE_ID_PARALLEL && key_str == "output") {
                    if (!value.is_string()) {
                        error_out = "parallel output must be a string";
                        return false;
                    }
                    card_extra_t extra;
                    extra.slot = slot;
                    extra.parallel_output = std::string(*value.value<std::string>());
                    card_extras_.push_back(extra);
                    continue;
                }
                if (const CardProperty_t* property = get_card_property(*card_id, key_str)) {
                    const auto text = value.value<std::string>();
                    if (!text || (property->values[0] != nullptr && property->index_of(*text) < 0)) {
                        error_out = "Invalid " + key_str + " on card " + card_type_name(*card_id);
                        return false;
                    }
                    set_card_property(slot, key_str, *text);
                    continue;
                }
                warnings_.push_back("Unknown key on [[cards]] entry: " + key_str);
            }
        }
    }

    if (const auto storage = table["storage"].as_array()) {
        for (const auto& entry : *storage) {
            const auto* storage_table = entry.as_table();
            if (storage_table == nullptr) {
                error_out = "Invalid [[storage]] entry";
                return false;
            }

            const auto slot_node = (*storage_table)["slot"];
            const auto drive_node = (*storage_table)["drive"];
            const auto image_node = (*storage_table)["image"];
            if (!slot_node.is_integer() || !drive_node.is_integer() || !image_node.is_string()) {
                error_out = "[[storage]] entry requires slot, drive, and image";
                return false;
            }

            disk_mount_t mount;
            mount.slot = static_cast<uint16_t>(*slot_node.value<int64_t>());
            const int drive_1based = static_cast<int>(*drive_node.value<int64_t>());
            mount.drive = static_cast<uint16_t>(drive_1based - 1);
            mount.filename = resolve_path(base_dir, std::string(*image_node.value<std::string>()));
            mounts_.push_back(mount);
        }
    }

    if (const auto connections = table["connections"].as_array()) {
        for (const auto& entry : *connections) {
            const auto* conn_table = entry.as_table();
            if (conn_table == nullptr) {
                error_out = "Invalid [[connections]] entry";
                return false;
            }

            connection_config_t conn;
            if (const auto device_node = (*conn_table)["device"]; device_node.is_string()) {
                conn.device = std::string(*device_node.value<std::string>());
            } else {
                error_out = "[[connections]] entry missing device";
                return false;
            }

            const auto port_node = (*conn_table)["port"];
            if (port_node.is_integer()) {
                conn.port = "a";
                conn.tcp_port = static_cast<int>(*port_node.value<int64_t>());
            } else if (port_node.is_string()) {
                conn.port = to_lower(std::string(*port_node.value<std::string>()));
            } else {
                conn.port = "a";
            }

            if (const auto slot_node = (*conn_table)["slot"]; slot_node.is_integer()) {
                conn.slot = static_cast<int>(*slot_node.value<int64_t>());
            }

            if (const auto path_node = (*conn_table)["path"]; path_node.is_string()) {
                const std::string raw = std::string(*path_node.value<std::string>());
                if (to_lower(conn.device) == "serial") {
                    conn.path = raw;
                } else {
                    conn.path = resolve_path(base_dir, raw);
                }
            }
            if (const auto url_node = (*conn_table)["remote_url"]; url_node.is_string()) {
                conn.remote_url = std::string(*url_node.value<std::string>());
            }
            if (const auto host_node = (*conn_table)["host"]; host_node.is_string()) {
                conn.host = std::string(*host_node.value<std::string>());
            }

            // Canonicalize to firmware slot form (IIgs A→1, B→2; cards keep their slot).
            const connection_key_t nk = normalize_connection_key(conn.slot, conn.port);
            conn.slot = nk.slot;
            conn.port = nk.port;
            connections_.push_back(conn);
        }
    }

    if (const auto bram_node = table["bram"]; bram_node.is_string()) {
        std::array<uint8_t, 256> bytes{};
        if (decode_bram_hex(std::string(*bram_node.value<std::string>()), bytes)) {
            bram_ = bytes;
        } else {
            warnings_.push_back("Invalid bram value (expected 256 hex-encoded bytes)");
        }
    }

    bool minted_id = false;
    if (id_.empty()) {
        id_ = generate_uuid_v4();
        minted_id = true;
    }
    sync_config_pointers();

    if (!finalize_load(error_out)) {
        return false;
    }

    if (minted_id) {
        std::string save_err;
        if (!save(path, save_err)) {
            std::cerr << "Failed to persist machine id to '" << path << "': " << save_err << std::endl;
        }
    }
    return true;
}

void SystemConfig::dump(std::ostream& out) const {
    out << "SystemConfig: " << path_ << "\n";
    out << "  source: " << (settings_source_ ? "settings.txt" : "gs2") << "\n";
    out << "  gs2_version: " << gs2_version_ << "\n";
    out << "  id: " << id_ << "\n";
    out << "  name: " << name_ << "\n";
    out << "  description: " << description_ << "\n";
    out << "  platform: " << platform_name(config_data_.platform_id)
        << " (" << static_cast<int>(config_data_.platform_id) << ")\n";
    out << "  clock: " << clock_name(config_data_.clock_set)
        << " (" << static_cast<int>(config_data_.clock_set) << ")\n";
    out << "  scanner: " << scanner_name(config_data_.scanner_type)
        << " (" << static_cast<int>(config_data_.scanner_type) << ")\n";
    out << "  speed: " << speed_name(config_data_.clock_mode)
        << " (" << static_cast<int>(config_data_.clock_mode) << ")\n";
    out << "  display: " << display_name(config_data_.display_monitor)
        << " (" << config_data_.display_monitor << ")\n";
    out << "  builtin: " << (config_data_.builtin ? "true" : "false") << "\n";
    out << "  bram: " << (bram_ ? "present" : "none") << "\n";

    out << "  slot_devices:\n";
    for (int slot = 0; slot < NUM_SLOTS; ++slot) {
        const device_id id = config_data_.slot_devices[slot];
        out << "    slot " << slot << ": " << card_type_name(id)
            << " (" << static_cast<int>(id) << ")\n";
        for (const auto& [key, value] : config_data_.card_properties[slot]) {
            out << "      " << key << ": " << value << "\n";
        }
    }

    out << "  storage (" << mounts_.size() << "):\n";
    for (const auto& mount : mounts_) {
        out << "    slot " << mount.slot << " drive " << (mount.drive + 1)
            << " image: " << mount.filename << "\n";
    }

    out << "  connections (" << connections_.size() << "):\n";
    for (const auto& conn : connections_) {
        out << "    ";
        if (conn.slot.has_value()) {
            out << "slot " << *conn.slot << " ";
        } else {
            out << "builtin ";
        }
        out << "port " << conn.port << " device " << conn.device;
        if (!conn.path.empty()) {
            out << " path " << conn.path;
        }
        if (!conn.remote_url.empty()) {
            out << " remote_url " << conn.remote_url;
        }
        if (!conn.host.empty()) {
            out << " host " << conn.host;
        }
        if (conn.tcp_port > 0) {
            out << " tcp_port " << conn.tcp_port;
        }
        out << "\n";
    }

    out << "  card extras (" << card_extras_.size() << ", not applied at runtime):\n";
    for (const auto& extra : card_extras_) {
        out << "    slot " << extra.slot << " parallel output: " << extra.parallel_output << "\n";
    }

    if (!warnings_.empty()) {
        out << "  warnings:\n";
        for (const auto& warning : warnings_) {
            out << "    " << warning << "\n";
        }
    }

    if (!extensions_.empty()) {
        out << "  extensions (" << extensions_.size() << "):\n";
        for (const auto& [key, value] : extensions_) {
            out << "    " << key << " = " << value << "\n";
        }
    }
}

namespace {

std::string peek_gs2_id(const std::string& path) {
    try {
        const toml::table table = toml::parse_file(path);
        if (const auto id = table["id"].value<std::string>()) {
            return *id;
        }
    } catch (const toml::parse_error&) {
    }
    return {};
}

bool is_gs2_file(const std::filesystem::path& path) {
    return Paths::ends_with_icase(path.filename().string(), ".gs2");
}

bool embed_legacy_bram(SystemConfig& cfg) {
    if (!cfg.import_legacy_bram()) {
        return false;
    }
    std::string err;
    if (!cfg.save(cfg.path(), err)) {
        std::cerr << "Failed to embed imported BRAM in '" << cfg.path() << "': " << err
                  << std::endl;
        return false;
    }
    return true;
}

/** Copy PrefPath/bram/<id>.bin into an existing Documents .gs2 with that id. */
void migrate_legacy_pref_bram_files() {
    namespace fs = std::filesystem;
    std::string bram_dir;
    Paths::calc_pref(bram_dir, "bram");
    std::error_code ec;
    if (!fs::is_directory(bram_dir, ec)) {
        return;
    }

    for (const auto& entry : fs::directory_iterator(bram_dir, ec)) {
        if (ec || !entry.is_regular_file()) {
            continue;
        }
        if (!Paths::ends_with_icase(entry.path().filename().string(), ".bin")) {
            continue;
        }
        const std::string id = entry.path().stem().string();
        if (id.empty() || id == "default") {
            continue;
        }

        std::string dest_path = SystemConfig::find_user_config_path_for_id(id);
        SystemConfig cfg;
        std::string err;
        if (!dest_path.empty() && cfg.load(dest_path, err)) {
            embed_legacy_bram(cfg);
            continue;
        }

        Paths::calc_user_systems(dest_path, id + ".gs2");
        if (fs::exists(dest_path) && cfg.load(dest_path, err)) {
            embed_legacy_bram(cfg);
        }
    }
}

void migrate_legacy_system_configs(const std::filesystem::path& dest_dir) {
    std::string old_str;
    Paths::calc_pref(old_str, "SystemConfigs");
    const std::filesystem::path old_dir(old_str);
    std::error_code ec;
    if (!std::filesystem::is_directory(old_dir, ec)) {
        return;
    }

    for (const auto& entry : std::filesystem::directory_iterator(old_dir, ec)) {
        if (ec) {
            std::cerr << "Failed to read legacy SystemConfigs in '" << old_dir.string()
                      << "': " << ec.message() << std::endl;
            return;
        }
        if (!entry.is_regular_file() || !is_gs2_file(entry.path())) {
            continue;
        }

        const std::filesystem::path src = entry.path();
        const std::filesystem::path dest = dest_dir / src.filename();
        std::error_code dest_ec;
        if (!std::filesystem::exists(dest, dest_ec)) {
            SystemConfig cfg;
            std::string err;
            if (!cfg.load(src.string(), err)) {
                std::cerr << "Skipping migrate of '" << src.string() << "': " << err
                          << std::endl;
                continue;
            }
            cfg.import_legacy_bram();
            if (!cfg.save(dest.string(), err)) {
                std::cerr << "Failed to migrate '" << src.string() << "' to '"
                          << dest.string() << "': " << err << std::endl;
                continue;
            }
            std::cout << "Migrated system config: " << dest.string() << std::endl;
        } else {
            SystemConfig dest_cfg;
            std::string dest_err;
            if (dest_cfg.load(dest.string(), dest_err)) {
                embed_legacy_bram(dest_cfg);
            }
        }
        SystemSettings::instance().remap_config_path(src.string(), dest.string());
    }

    SystemSettings::instance().remap_config_paths_under(old_dir.string(), dest_dir.string());
}

}  // namespace

std::string SystemConfig::user_config_path_for_id(const std::string& id) {
    std::string path;
    if (!id.empty()) {
        Paths::calc_user_systems(path, id + ".gs2");
    }
    return path;
}

std::string SystemConfig::find_user_config_path_for_id(const std::string& id) {
    if (id.empty()) {
        return {};
    }
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::string canonical = user_config_path_for_id(id);
    if (!canonical.empty() && fs::is_regular_file(canonical, ec)) {
        return fs::path(canonical).lexically_normal().string();
    }
    const fs::path dest_dir(Paths::user_systems_dir());
    if (!fs::is_directory(dest_dir, ec)) {
        return {};
    }
    for (const auto& entry : fs::directory_iterator(dest_dir, ec)) {
        if (ec || !entry.is_regular_file() || !is_gs2_file(entry.path())) {
            continue;
        }
        if (peek_gs2_id(entry.path().string()) == id) {
            return entry.path().lexically_normal().string();
        }
    }
    return {};
}

bool SystemConfig::try_import_bram_from_gs2(const std::string& path) {
    if (path.empty() || bram_) {
        return false;
    }
    try {
        const toml::table table = toml::parse_file(path);
        const auto bram_node = table["bram"];
        if (!bram_node.is_string()) {
            return false;
        }
        std::array<uint8_t, 256> bytes{};
        if (!decode_bram_hex(std::string(*bram_node.value<std::string>()), bytes)) {
            return false;
        }
        bram_ = bytes;
        return true;
    } catch (const toml::parse_error&) {
        return false;
    }
}

void SystemConfig::migrate_builtin_bram(const SystemConfig_t& builtin) {
    if (!builtin.id || !builtin.id[0]) {
        return;
    }
    const std::string id(builtin.id);

    std::string dest_path = user_config_path_for_id(id);
    SystemConfig cfg;
    std::string err;
    namespace fs = std::filesystem;
    if (fs::exists(dest_path) && cfg.load(dest_path, err)) {
        embed_legacy_bram(cfg);
        return;
    }

    const std::string found = find_user_config_path_for_id(id);
    if (!found.empty() && cfg.load(found, err)) {
        embed_legacy_bram(cfg);
        return;
    }

    cfg.set_from_parts(builtin, {}, {});
    cfg.set_path(dest_path);
    if (!cfg.import_legacy_bram()) {
        return;
    }
    if (!cfg.save(dest_path, err)) {
        std::cerr << "Failed to write builtin BRAM config '" << dest_path
                  << "': " << err << std::endl;
    } else {
        std::cout << "Migrated builtin BRAM into " << dest_path << std::endl;
    }
}

void SystemConfig::ensure_default_system_configs() {
    namespace fs = std::filesystem;

    const fs::path dest_dir(Paths::user_systems_dir());

    std::error_code ec;
    fs::create_directories(dest_dir, ec);
    if (ec) {
        std::cerr << "Failed to create user systems directory '" << dest_dir.string()
                  << "': " << ec.message() << std::endl;
        return;
    }

    migrate_legacy_system_configs(dest_dir);

    SystemSettings::instance().set_file_dialog_dir_if_unset(FileDialogKind::Config,
                                                            dest_dir.string());

    std::string src_str;
    Paths::calc_base(src_str, "gs2");
    const fs::path src_dir(src_str);
    if (!fs::is_directory(src_dir)) {
        migrate_legacy_pref_bram_files();
        return;
    }

    std::vector<std::string> bundled_dest_paths;

    for (const auto& entry : fs::directory_iterator(src_dir, ec)) {
        if (ec) {
            std::cerr << "Failed to read shipped configs in '" << src_dir.string()
                      << "': " << ec.message() << std::endl;
            return;
        }
        if (!entry.is_regular_file() || !is_gs2_file(entry.path())) {
            continue;
        }

        const fs::path dest = dest_dir / entry.path().filename();
        if (!fs::exists(dest)) {
            ec.clear();
            fs::copy_file(entry.path(), dest, ec);
            if (ec) {
                std::cerr << "Failed to copy default system config '"
                          << entry.path().filename().string() << "' to '" << dest.string()
                          << "': " << ec.message() << std::endl;
                continue;
            }
            std::cout << "Installed default system config: " << dest.string() << std::endl;
        }

        if (fs::exists(dest)) {
            bundled_dest_paths.push_back(dest.string());
            SystemConfig dest_cfg;
            std::string dest_err;
            if (dest_cfg.load(dest.string(), dest_err)) {
                embed_legacy_bram(dest_cfg);
            }
        }
    }

    std::sort(bundled_dest_paths.begin(), bundled_dest_paths.end());
    SystemSettings::instance().seed_recent_if_empty(bundled_dest_paths);

    migrate_legacy_pref_bram_files();
}
