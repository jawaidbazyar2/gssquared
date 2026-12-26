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

#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "util/MonitorControls.hpp"

struct RecentConfigEntry {
    std::string path;
    double score = 0.0;
    int64_t last_used = 0;  // unix seconds
};

enum class HostOS { GSOS, ProDOS8 };
enum class HostAccess { Off, ReadOnly, ReadWrite };

/** Kind of file dialog whose last path is tracked in SystemSettings. */
enum class FileDialogKind { Config, Disk };

/**
 * App-level settings (PrefPath/system_settings.toml). Distinct from SystemConfig
 * machine profiles. Tracks recently/frequently opened config files and HUD /
 * game-controller preferences.
 */
class SystemSettings {
    std::vector<RecentConfigEntry> recent_;

    bool hud_stats_ = false;
    bool hud_drives_ = true;
    bool disconnected_when_no_gamepad_ = false;
    /** Sirius Joyport Controller Select: 0=left, 1=center (default), 2=right. */
    int joyport_select_ = 1;
    /** When true and Apple II is in full-screen TEXT, Second Sight renders A2 text via VGA text. */
    bool ss_text_mode_ = false;
    /** Card picture (Videx, later SS/VOC) on its own window instead of the Apple window. */
    std::string voc_input_;
    bool card_monitor_separate_ = false;
    /** GPU monochrome phosphor persistence. */
    bool mono_persistence_ = true;
    /** Display scaling: false = smooth (linear), true = sharp (pixel art). */
    bool scaling_sharp_ = false;
    /** Freeze the guest while the main window is minimized. */
    bool pause_when_minimized_ = false;
    /** Record CPU instruction trace into the ring buffer (default: true). */
    bool cpu_trace_ = true;
    /** Write gssquared-trace.bin to Documents when exiting emulation/app (default: false). */
    bool save_trace_on_exit_ = false;

    /** Last .gs2 open/save selection (full file path when known). */
    std::string last_config_path_;
    /** Last disk-image open selection (full file path when known). */
    std::string last_disk_path_;

    std::optional<int> bazfast_units_override_;
    HostAccess gsos_access_ = HostAccess::ReadWrite;
    HostAccess p8_access_ = HostAccess::ReadWrite;
    /** Empty selects the dedicated GS2HostFiles directory. */
    std::string host_fst_dir_;

    /**
     * Open Apple / Closed Apple host layout. Empty until load(); readers treat
     * an empty or unknown value as the platform default. Stored values:
     * command_open_apple, alt_open_apple, left_option_open_apple.
     */
    std::string apple_keys_;
    bool delete_as_backspace_ = false;

    MonitorControls monitor_;

    /** Preferences that devices keep, one table per device name. */
    std::map<std::string, std::map<std::string, std::string>> device_settings_;

    SystemSettings() = default;

    static std::string settings_path();
    static std::string normalize_path(const std::string& path);
    void trim_to_max();
    void prune_missing();

public:
    static constexpr int kMaxStored = 20;
    static constexpr int kMaxDisplay = 5;
    static constexpr double kDecay = 0.9;

    static SystemSettings& instance();

    /** Load from PrefPath/system_settings.toml (missing file is OK). */
    bool load();

    /** Write PrefPath/system_settings.toml. */
    bool save() const;

    /**
     * Decay all scores, bump this path, update last_used, trim to kMaxStored, save.
     */
    void record_use(const std::string& path);

    /**
     * On a fresh install (empty recent history), seed recent_configs from the given
     * paths (typically bundled .gs2 files under Documents/GSSquared) and save.
     * No-op if recent_ is already non-empty. Paths that are missing are skipped.
     * First path becomes MRU; remaining keep input order via last_used.
     */
    void seed_recent_if_empty(const std::vector<std::string>& paths);

    /**
     * All stored entries whose files still exist, ranked for the selector:
     * [0] = MRU by last_used; [1..] = highest score excluding the MRU.
     * Callers take up to kMaxDisplay after their own load/filter.
     */
    std::vector<RecentConfigEntry> display_entries() const;

    const std::vector<RecentConfigEntry>& recent() const { return recent_; }

    bool hud_stats() const { return hud_stats_; }
    bool hud_drives() const { return hud_drives_; }
    bool disconnected_when_no_gamepad() const { return disconnected_when_no_gamepad_; }
    int joyport_select() const { return joyport_select_; }
    bool ss_text_mode() const { return ss_text_mode_; }
    const std::string &voc_input() const { return voc_input_; }
    void set_voc_input(const std::string &source);
    bool card_monitor_separate() const { return card_monitor_separate_; }
    bool mono_persistence() const { return mono_persistence_; }
    bool scaling_sharp() const { return scaling_sharp_; }
    bool pause_when_minimized() const { return pause_when_minimized_; }
    bool cpu_trace() const { return cpu_trace_; }
    bool save_trace_on_exit() const { return save_trace_on_exit_; }

    void set_hud_stats(bool enabled);
    void set_hud_drives(bool enabled);
    void set_disconnected_when_no_gamepad(bool enabled);
    void set_joyport_select(int select);
    void set_ss_text_mode(bool enabled);
    void set_card_monitor_separate(bool separate);
    void set_mono_persistence(bool enabled);
    void set_scaling_sharp(bool sharp);
    void set_pause_when_minimized(bool enabled);
    void set_cpu_trace(bool enabled);
    void set_save_trace_on_exit(bool enabled);

    void toggle_hud_stats();
    void toggle_hud_drives();
    void toggle_disconnected_when_no_gamepad();
    void toggle_ss_text_mode();
    void toggle_pause_when_minimized();
    void toggle_cpu_trace();
    void toggle_save_trace_on_exit();

    const MonitorControls &monitor_controls() const { return monitor_; }
    /** RAM only. Caller persists with save() when Adjust Picture closes. */
    void set_monitor_controls(const MonitorControls &c) { monitor_ = c; }

    const std::string& last_config_path() const { return last_config_path_; }
    const std::string& last_disk_path() const { return last_disk_path_; }
    const std::string& host_fst_dir() const { return host_fst_dir_; }
    const std::string& apple_keys() const { return apple_keys_; }

    void set_last_config_path(const std::string& path);
    void set_last_disk_path(const std::string& path);
    HostAccess host_access(HostOS os) const {
        return os == HostOS::GSOS ? gsos_access_ : p8_access_;
    }
    void set_host_access(HostOS os, HostAccess access);
    void set_host_fst_dir(const std::string& path);

    int bazfast_units(bool iigs) const {
        return bazfast_units_override_.value_or(iigs ? 32 : 8);
    }
    void set_bazfast_units(int units);

    bool delete_as_backspace() const { return delete_as_backspace_; }
    void toggle_delete_as_backspace();
    void set_apple_keys(const std::string& id);

    /** A device's own preference, or fallback when none is stored. */
    std::string device_setting(const std::string& device, const std::string& key,
                               const std::string& fallback) const;
    void set_device_setting(const std::string& device, const std::string& key,
                            const std::string& value);

    /**
     * Platform-adjusted default_location for SDL open dialogs.
     * Falls back to Documents on Linux for Disk when unset.
     */
    std::string get_file_dialog_default_location(FileDialogKind kind) const;

    /** Save-dialog default: last config directory + suggested_filename. */
    std::string get_file_dialog_save_default_location(const std::string& suggested_filename) const;

    /** Save-dialog default for Config or Disk last-path + suggested_filename. */
    std::string get_file_dialog_save_default_location(FileDialogKind kind,
                                                     const std::string& suggested_filename) const;

    /** Persist full selected/saved path for the given dialog kind. */
    void remember_file_dialog_selection(FileDialogKind kind, const std::string& selected_path);

    /** Seed a dialog kind with a directory only if that kind has no path yet. */
    void set_file_dialog_dir_if_unset(FileDialogKind kind, const std::string& dir);

    /** Rewrite an exact recent / last-config path (used when migrating .gs2 files). */
    void remap_config_path(const std::string& from, const std::string& to);

    /**
     * Rewrite recent / last-config paths that live under from_dir so they point
     * at the same relative path under to_dir.
     */
    void remap_config_paths_under(const std::string& from_dir, const std::string& to_dir);
};
