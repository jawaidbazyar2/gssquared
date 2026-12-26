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

#include "util/SystemSettings.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "paths.hpp"
#include "util/applekeys.hpp"
#include "util/toml.hpp"

namespace {

int64_t now_unix_seconds() {
    using clock = std::chrono::system_clock;
    return std::chrono::duration_cast<std::chrono::seconds>(clock::now().time_since_epoch()).count();
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path(path), ec);
}

/** Slash- and (on Windows) case-insensitive path identity. */
std::string path_compare_key(const std::string& path) {
    std::string key = std::filesystem::path(path).lexically_normal().generic_string();
#if defined(_WIN32)
    for (char& c : key) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
#endif
    return key;
}

bool paths_are_same(const std::string& a, const std::string& b) {
    if (a == b) {
        return true;
    }
    if (a.empty() || b.empty()) {
        return false;
    }
    if (path_compare_key(a) == path_compare_key(b)) {
        return true;
    }
    std::error_code ec;
    const std::filesystem::path pa(a);
    const std::filesystem::path pb(b);
    if (!std::filesystem::exists(pa, ec) || !std::filesystem::exists(pb, ec)) {
        return false;
    }
    return std::filesystem::equivalent(pa, pb, ec);
}

}  // namespace

SystemSettings& SystemSettings::instance() {
    static SystemSettings settings;
    return settings;
}

std::string SystemSettings::settings_path() {
    std::string path;
    Paths::calc_pref(path, "system_settings.toml");
    return path;
}

std::string SystemSettings::normalize_path(const std::string& path) {
    if (path.empty()) {
        return path;
    }
    std::error_code ec;
    std::filesystem::path p = std::filesystem::absolute(path, ec);
    if (ec) {
        return path;
    }
    p = std::filesystem::weakly_canonical(p, ec);
    if (ec) {
        return std::filesystem::absolute(path).lexically_normal().string();
    }
    return p.string();
}

void SystemSettings::trim_to_max() {
    if (static_cast<int>(recent_.size()) <= kMaxStored) {
        return;
    }
    std::sort(recent_.begin(), recent_.end(),
              [](const RecentConfigEntry& a, const RecentConfigEntry& b) {
                  return a.score > b.score;
              });
    recent_.resize(static_cast<size_t>(kMaxStored));
}

void SystemSettings::prune_missing() {
    recent_.erase(std::remove_if(recent_.begin(), recent_.end(),
                                 [](const RecentConfigEntry& e) {
                                     return e.path.empty() || !file_exists(e.path);
                                 }),
                  recent_.end());
}

bool SystemSettings::load() {
    recent_.clear();
    hud_stats_ = false;
    hud_drives_ = true;
    disconnected_when_no_gamepad_ = false;
    joyport_select_ = 1; // center
    ss_text_mode_ = false;
    voc_input_.clear();
    card_monitor_separate_ = false;
    mono_persistence_ = true;
    scaling_sharp_ = false;
    pause_when_minimized_ = false;
    cpu_trace_ = true;
    save_trace_on_exit_ = false;
    last_config_path_.clear();
    last_disk_path_.clear();
    host_fst_dir_.clear();
    bazfast_units_override_.reset();
    gsos_access_ = p8_access_ = HostAccess::ReadWrite;
    apple_keys_ = apple_key_layout_id(default_apple_key_layout());
    delete_as_backspace_ = false;
    monitor_ = MonitorControls{};
    device_settings_.clear();

    const std::string path = settings_path();
    if (!file_exists(path)) {
        return true;
    }

    try {
        const toml::table table = toml::parse_file(path);
        const auto version = table["gs2_settings_version"].value_or(0);
        if (version != 1) {
            std::cerr << "system_settings.toml: unsupported gs2_settings_version "
                      << version << std::endl;
            return false;
        }

        if (const auto* arr = table["recent_configs"].as_array()) {
            for (const auto& node : *arr) {
                const auto* entry = node.as_table();
                if (entry == nullptr) {
                    continue;
                }
                RecentConfigEntry e;
                if (const auto p = (*entry)["path"].value<std::string>()) {
                    e.path = *p;
                }
                e.score = (*entry)["score"].value_or(0.0);
                e.last_used = (*entry)["last_used"].value_or(static_cast<int64_t>(0));
                if (!e.path.empty()) {
                    e.path = normalize_path(e.path);
                    recent_.push_back(std::move(e));
                }
            }
        }

        if (const auto* hud = table["hud"].as_table()) {
            hud_stats_ = (*hud)["stats"].value_or(false);
            hud_drives_ = (*hud)["drives"].value_or(true);
        }
        if (const auto* gc = table["game_controller"].as_table()) {
            disconnected_when_no_gamepad_ =
                (*gc)["disconnected_when_no_gamepad"].value_or(false);
            if (const auto sel = (*gc)["joyport_select"].value<std::string>()) {
                if (*sel == "left") {
                    joyport_select_ = 0;
                } else if (*sel == "right") {
                    joyport_select_ = 2;
                } else {
                    joyport_select_ = 1;
                }
            }
        }
        if (const auto* display = table["display"].as_table()) {
            ss_text_mode_ = (*display)["ss_text_mode"].value_or(false);
            voc_input_ = (*display)["voc_input"].value_or("");
            card_monitor_separate_ = (*display)["card_monitor_separate"].value_or(false);
            mono_persistence_ = (*display)["mono_persistence"].value_or(true);
            if (const auto s = (*display)["scaling"].value<std::string>()) {
                scaling_sharp_ = (*s == "sharp");
            }
        }
        if (const auto* fd = table["file_dialogs"].as_table()) {
            if (const auto p = (*fd)["last_config_path"].value<std::string>()) {
                last_config_path_ = *p;
            }
            if (const auto p = (*fd)["last_disk_path"].value<std::string>()) {
                last_disk_path_ = *p;
            }
        }
        const auto units = table["bazfast"]["units_override"].value<int>();
        if (units == 8 || units == 32) bazfast_units_override_ = units;
        if (const auto* hf = table["host_fst"].as_table()) {
            auto access = [&](const char *key) {
                if (!hf->contains(key)) return HostAccess::ReadWrite;
                const auto mode = (*hf)[key].value_or(std::string("off"));
                if (mode == "rw") return HostAccess::ReadWrite;
                if (mode == "ro") return HostAccess::ReadOnly;
                return HostAccess::Off;
            };
            gsos_access_ = access("gsos");
            p8_access_ = access("prodos8");
            if (const auto p = (*hf)["dir"].value<std::string>()) {
                host_fst_dir_ = *p;
            }
        }
        if (const auto* emulation = table["emulation"].as_table()) {
            pause_when_minimized_ = (*emulation)["pause_when_minimized"].value_or(false);
        }
        if (const auto* debug = table["debug"].as_table()) {
            cpu_trace_ = (*debug)["cpu_trace"].value_or(true);
            save_trace_on_exit_ = (*debug)["save_trace_on_exit"].value_or(false);
        }
        if (const auto* kb = table["keyboard"].as_table()) {
            delete_as_backspace_ = (*kb)["delete_as_backspace"].value_or(false);
            if (const auto id = (*kb)["apple_keys"].value<std::string>()) {
                apple_keys_ = apple_key_layout_id(apple_key_layout_from_id(*id));
            }
        }
        if (const auto* mon = table["monitor"].as_table()) {
            monitor_.hue = static_cast<float>((*mon)["hue"].value_or(static_cast<double>(MonitorControls::kHueReset)));
            monitor_.saturation = static_cast<float>((*mon)["saturation"].value_or(static_cast<double>(MonitorControls::kSatReset)));
            monitor_.hpos = (*mon)["hpos"].value_or(0);
            monitor_.vpos = (*mon)["vpos"].value_or(0);
            monitor_.hsize = (*mon)["hsize"].value_or(0);
            monitor_.vsize = (*mon)["vsize"].value_or(0);
        }
        if (const auto* devices = table["devices"].as_table()) {
            for (const auto& [device, node] : *devices) {
                const auto* settings = node.as_table();
                if (!settings) {
                    continue;
                }
                for (const auto& [key, value] : *settings) {
                    if (const auto text = value.value<std::string>()) {
                        device_settings_[std::string(device.str())][std::string(key.str())] = *text;
                    }
                }
            }
        }
    } catch (const toml::parse_error& err) {
        std::cerr << "Failed to parse system_settings.toml: " << err.what() << std::endl;
        recent_.clear();
        return false;
    }

    prune_missing();
    return true;
}

bool SystemSettings::save() const {
    toml::table table;
    table.insert("gs2_settings_version", 1);

    toml::array arr;
    for (const auto& e : recent_) {
        toml::table entry;
        entry.insert("path", e.path);
        entry.insert("score", e.score);
        entry.insert("last_used", e.last_used);
        arr.push_back(std::move(entry));
    }
    table.insert("recent_configs", std::move(arr));

    toml::table hud;
    hud.insert("stats", hud_stats_);
    hud.insert("drives", hud_drives_);
    table.insert("hud", std::move(hud));

    toml::table game_controller;
    game_controller.insert("disconnected_when_no_gamepad", disconnected_when_no_gamepad_);
    const char *joyport_select_name = "center";
    if (joyport_select_ == 0) {
        joyport_select_name = "left";
    } else if (joyport_select_ == 2) {
        joyport_select_name = "right";
    }
    game_controller.insert("joyport_select", joyport_select_name);
    table.insert("game_controller", std::move(game_controller));

    toml::table display;
    display.insert("ss_text_mode", ss_text_mode_);
    display.insert("voc_input", voc_input_);
    display.insert("card_monitor_separate", card_monitor_separate_);
    display.insert("mono_persistence", mono_persistence_);
    display.insert("scaling", scaling_sharp_ ? "sharp" : "smooth");
    table.insert("display", std::move(display));

    toml::table file_dialogs;
    file_dialogs.insert("last_config_path", last_config_path_);
    file_dialogs.insert("last_disk_path", last_disk_path_);
    table.insert("file_dialogs", std::move(file_dialogs));

    // Saving unrelated preferences must leave platform defaults in effect.
    if (bazfast_units_override_) {
        table.insert("bazfast", toml::table{{"units_override", *bazfast_units_override_}});
    }

    toml::table host_fst;
    host_fst.insert("dir", host_fst_dir_);
    auto mode = [](HostAccess access) {
        return access == HostAccess::ReadWrite ? "rw" : access == HostAccess::ReadOnly ? "ro" : "off";
    };
    host_fst.insert("gsos", mode(gsos_access_));
    host_fst.insert("prodos8", mode(p8_access_));
    table.insert("host_fst", std::move(host_fst));

    toml::table emulation;
    emulation.insert("pause_when_minimized", pause_when_minimized_);
    table.insert("emulation", std::move(emulation));

    toml::table debug;
    debug.insert("cpu_trace", cpu_trace_);
    debug.insert("save_trace_on_exit", save_trace_on_exit_);
    table.insert("debug", std::move(debug));

    toml::table monitor;
    monitor.insert("hue", static_cast<double>(monitor_.hue));
    monitor.insert("saturation", static_cast<double>(monitor_.saturation));
    monitor.insert("hpos", monitor_.hpos);
    monitor.insert("vpos", monitor_.vpos);
    monitor.insert("hsize", monitor_.hsize);
    monitor.insert("vsize", monitor_.vsize);
    table.insert("monitor", std::move(monitor));

    toml::table keyboard;
    keyboard.insert("apple_keys", apple_keys_.empty()
                                      ? apple_key_layout_id(default_apple_key_layout())
                                      : apple_keys_);
    keyboard.insert("delete_as_backspace", delete_as_backspace_);
    table.insert("keyboard", std::move(keyboard));

    toml::table devices;
    for (const auto& [device, settings] : device_settings_) {
        toml::table entry;
        for (const auto& [key, value] : settings) {
            entry.insert(key, value);
        }
        devices.insert(device, std::move(entry));
    }
    if (!devices.empty()) {
        table.insert("devices", std::move(devices));
    }

    const std::string path = settings_path();
    try {
        const std::filesystem::path out_path(path);
        std::ofstream out(out_path);
        if (!out) {
            std::cerr << "Failed to open system_settings.toml for writing: " << path << std::endl;
            return false;
        }
        out << table;
        out.flush();
        return static_cast<bool>(out);
    } catch (const std::exception& ex) {
        std::cerr << "Failed to write system_settings.toml: " << ex.what() << std::endl;
        return false;
    }
}

void SystemSettings::set_hud_stats(bool enabled) {
    if (hud_stats_ == enabled) {
        return;
    }
    hud_stats_ = enabled;
    save();
}

void SystemSettings::set_hud_drives(bool enabled) {
    if (hud_drives_ == enabled) {
        return;
    }
    hud_drives_ = enabled;
    save();
}

void SystemSettings::set_disconnected_when_no_gamepad(bool enabled) {
    if (disconnected_when_no_gamepad_ == enabled) {
        return;
    }
    disconnected_when_no_gamepad_ = enabled;
    save();
}

void SystemSettings::set_joyport_select(int select) {
    if (select < 0 || select > 2) {
        select = 1;
    }
    if (joyport_select_ == select) {
        return;
    }
    joyport_select_ = select;
    save();
}

void SystemSettings::toggle_hud_stats() {
    hud_stats_ = !hud_stats_;
    save();
}

void SystemSettings::toggle_hud_drives() {
    hud_drives_ = !hud_drives_;
    save();
}

void SystemSettings::toggle_disconnected_when_no_gamepad() {
    disconnected_when_no_gamepad_ = !disconnected_when_no_gamepad_;
    save();
}

void SystemSettings::set_ss_text_mode(bool enabled) {
    if (ss_text_mode_ == enabled) {
        return;
    }
    ss_text_mode_ = enabled;
    save();
}

void SystemSettings::set_voc_input(const std::string &source) {
    if (voc_input_ == source) return;
    voc_input_ = source;
    save();
}

void SystemSettings::set_card_monitor_separate(bool separate) {
    if (card_monitor_separate_ == separate) {
        return;
    }
    card_monitor_separate_ = separate;
    save();
}

void SystemSettings::set_mono_persistence(bool enabled) {
    if (mono_persistence_ == enabled) {
        return;
    }
    mono_persistence_ = enabled;
    save();
}

void SystemSettings::set_scaling_sharp(bool sharp) {
    if (scaling_sharp_ == sharp) {
        return;
    }
    scaling_sharp_ = sharp;
    save();
}

void SystemSettings::set_pause_when_minimized(bool enabled) {
    if (pause_when_minimized_ == enabled) {
        return;
    }
    pause_when_minimized_ = enabled;
    save();
}

void SystemSettings::toggle_ss_text_mode() {
    ss_text_mode_ = !ss_text_mode_;
    save();
}

void SystemSettings::toggle_pause_when_minimized() {
    pause_when_minimized_ = !pause_when_minimized_;
    save();
}

void SystemSettings::set_cpu_trace(bool enabled) {
    if (cpu_trace_ == enabled) {
        return;
    }
    cpu_trace_ = enabled;
    save();
}

void SystemSettings::set_save_trace_on_exit(bool enabled) {
    if (save_trace_on_exit_ == enabled) {
        return;
    }
    save_trace_on_exit_ = enabled;
    save();
}

void SystemSettings::toggle_cpu_trace() {
    cpu_trace_ = !cpu_trace_;
    save();
}

void SystemSettings::toggle_save_trace_on_exit() {
    save_trace_on_exit_ = !save_trace_on_exit_;
    save();
}

void SystemSettings::set_last_config_path(const std::string& path) {
    const std::string normalized = normalize_path(path);
    if (normalized.empty() || last_config_path_ == normalized) {
        return;
    }
    last_config_path_ = normalized;
    save();
}

void SystemSettings::set_last_disk_path(const std::string& path) {
    const std::string normalized = normalize_path(path);
    if (normalized.empty() || last_disk_path_ == normalized) {
        return;
    }
    last_disk_path_ = normalized;
    save();
}

void SystemSettings::toggle_delete_as_backspace() {
    delete_as_backspace_ = !delete_as_backspace_;
    save();
}

void SystemSettings::set_apple_keys(const std::string& id) {
    const std::string canonical = apple_key_layout_id(apple_key_layout_from_id(id));
    if (apple_keys_ == canonical) {
        return;
    }
    apple_keys_ = canonical;
    save();
}

void SystemSettings::set_bazfast_units(int units) {
    if ((units != 8 && units != 32) || bazfast_units_override_ == units) return;
    bazfast_units_override_ = units;
    save();
}

void SystemSettings::set_host_access(HostOS os, HostAccess access) {
    auto &current = os == HostOS::GSOS ? gsos_access_ : p8_access_;
    if (current == access) return;
    current = access;
    save();
}

void SystemSettings::set_host_fst_dir(const std::string& path) {
    if (path.empty()) {
        if (host_fst_dir_.empty()) {
            return;
        }
        host_fst_dir_.clear();
        save();
        return;
    }
    const std::string normalized = normalize_path(path);
    if (normalized.empty() || host_fst_dir_ == normalized) {
        return;
    }
    host_fst_dir_ = normalized;
    save();
}

std::string SystemSettings::device_setting(const std::string& device, const std::string& key,
                                           const std::string& fallback) const {
    const auto settings = device_settings_.find(device);
    if (settings == device_settings_.end()) {
        return fallback;
    }
    const auto value = settings->second.find(key);
    return value == settings->second.end() ? fallback : value->second;
}

void SystemSettings::set_device_setting(const std::string& device, const std::string& key,
                                        const std::string& value) {
    std::string& stored = device_settings_[device][key];
    if (stored == value) {
        return;
    }
    stored = value;
    save();
}

std::string SystemSettings::get_file_dialog_default_location(FileDialogKind kind) const {
    std::string stored =
        kind == FileDialogKind::Config ? last_config_path_ : last_disk_path_;
    if (stored.empty()) {
        if (kind == FileDialogKind::Config) {
            stored = Paths::user_systems_dir();
        }
#if defined(__linux__)
        else if (kind == FileDialogKind::Disk) {
            stored = Paths::documents_folder();
        }
#endif
        if (stored.empty()) {
            return {};
        }
    }
    return Paths::adapt_open_dialog_location(stored);
}

std::string SystemSettings::get_file_dialog_save_default_location(
    const std::string& suggested_filename) const {
    return get_file_dialog_save_default_location(FileDialogKind::Config, suggested_filename);
}

std::string SystemSettings::get_file_dialog_save_default_location(
    FileDialogKind kind, const std::string& suggested_filename) const {
    std::string stored =
        kind == FileDialogKind::Config ? last_config_path_ : last_disk_path_;
    if (stored.empty()) {
        if (kind == FileDialogKind::Config) {
            stored = Paths::user_systems_dir();
        } else if (kind == FileDialogKind::Disk) {
            stored = Paths::documents_folder();
        }
    }
    return Paths::make_save_dialog_location(stored, suggested_filename);
}

void SystemSettings::remember_file_dialog_selection(FileDialogKind kind,
                                                   const std::string& selected_path) {
    if (selected_path.empty()) {
        return;
    }
    if (kind == FileDialogKind::Config) {
        set_last_config_path(selected_path);
    } else {
        set_last_disk_path(selected_path);
    }
}

void SystemSettings::set_file_dialog_dir_if_unset(FileDialogKind kind, const std::string& dir) {
    if (dir.empty()) {
        return;
    }
    const std::string& current =
        kind == FileDialogKind::Config ? last_config_path_ : last_disk_path_;
    if (!current.empty()) {
        return;
    }
    const std::string normalized = std::filesystem::path(dir).lexically_normal().string();
    if (kind == FileDialogKind::Config) {
        set_last_config_path(normalized);
    } else {
        set_last_disk_path(normalized);
    }
}

void SystemSettings::remap_config_path(const std::string& from, const std::string& to) {
    const std::string from_n = normalize_path(from);
    const std::string to_n = normalize_path(to);
    if (from_n.empty() || to_n.empty() || paths_are_same(from_n, to_n)) {
        return;
    }

    bool changed = false;
    for (auto& e : recent_) {
        if (paths_are_same(e.path, from_n)) {
            e.path = to_n;
            changed = true;
        }
    }
    if (paths_are_same(last_config_path_, from_n)) {
        last_config_path_ = to_n;
        changed = true;
    }
    if (changed) {
        save();
    }
}

void SystemSettings::remap_config_paths_under(const std::string& from_dir,
                                              const std::string& to_dir) {
    if (from_dir.empty() || to_dir.empty()) {
        return;
    }
    const std::filesystem::path from_p =
        std::filesystem::path(from_dir).lexically_normal();
    const std::filesystem::path to_p = std::filesystem::path(to_dir).lexically_normal();
    if (from_p.empty() || to_p.empty() || from_p == to_p) {
        return;
    }

    auto relocate = [&](std::string& path) {
        if (path.empty()) {
            return false;
        }
        const std::filesystem::path p = std::filesystem::path(path).lexically_normal();
        const std::filesystem::path rel = p.lexically_relative(from_p);
        if (rel.empty() || rel.is_absolute()) {
            return false;
        }
        auto it = rel.begin();
        if (it != rel.end() && *it == "..") {
            return false;
        }
        path = normalize_path((to_p / rel).string());
        return true;
    };

    bool changed = false;
    for (auto& e : recent_) {
        if (relocate(e.path)) {
            changed = true;
        }
    }
    if (relocate(last_config_path_)) {
        changed = true;
    }
    if (changed) {
        save();
    }
}

void SystemSettings::record_use(const std::string& path) {
    const std::string normalized = normalize_path(path);
    if (normalized.empty()) {
        return;
    }

    for (auto& e : recent_) {
        e.score *= kDecay;
    }

    const int64_t now = now_unix_seconds();
    auto it = std::find_if(recent_.begin(), recent_.end(),
                           [&](const RecentConfigEntry& e) {
                               return paths_are_same(e.path, normalized);
                           });
    if (it != recent_.end()) {
        it->score += 1.0;
        it->last_used = now;
        it->path = normalized;
    } else {
        RecentConfigEntry e;
        e.path = normalized;
        e.score = 1.0;
        e.last_used = now;
        recent_.push_back(std::move(e));
    }

    trim_to_max();
    save();
}

void SystemSettings::seed_recent_if_empty(const std::vector<std::string>& paths) {
    if (!recent_.empty() || paths.empty()) {
        return;
    }

    const int64_t now = now_unix_seconds();
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::string normalized = normalize_path(paths[i]);
        if (normalized.empty() || !file_exists(normalized)) {
            continue;
        }
        RecentConfigEntry e;
        e.path = normalized;
        e.score = 1.0;
        // Descending last_used preserves input order in display_entries().
        e.last_used = now - static_cast<int64_t>(i);
        recent_.push_back(std::move(e));
    }

    if (recent_.empty()) {
        return;
    }
    trim_to_max();
    save();
}

std::vector<RecentConfigEntry> SystemSettings::display_entries() const {
    std::vector<RecentConfigEntry> candidates;
    candidates.reserve(recent_.size());
    for (const auto& e : recent_) {
        if (!e.path.empty() && file_exists(e.path)) {
            candidates.push_back(e);
        }
    }
    if (candidates.empty()) {
        return {};
    }

    auto mru_it = std::max_element(
        candidates.begin(), candidates.end(),
        [](const RecentConfigEntry& a, const RecentConfigEntry& b) {
            return a.last_used < b.last_used;
        });

    std::vector<RecentConfigEntry> out;
    out.reserve(candidates.size());
    out.push_back(*mru_it);

    std::vector<RecentConfigEntry> others;
    others.reserve(candidates.size());
    for (const auto& e : candidates) {
        if (!paths_are_same(e.path, mru_it->path)) {
            others.push_back(e);
        }
    }
    std::sort(others.begin(), others.end(),
              [](const RecentConfigEntry& a, const RecentConfigEntry& b) {
                  if (a.score != b.score) {
                      return a.score > b.score;
                  }
                  return a.last_used > b.last_used;
              });

    for (const auto& e : others) {
        out.push_back(e);
    }
    return out;
}
