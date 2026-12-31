#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include <string>
#include <optional>

#include "mmus/mmu_ii.hpp"
#include "Module_ID.hpp"
#include "Device_ID.hpp"
#include "SlotData.hpp"
#include "util/EventDispatcher.hpp"
#include "util/EventQueue.hpp"
#include "util/DeviceFrameDispatcher.hpp"
#include "util/DeviceMenu.hpp"
#include "platforms.hpp"
#include "mbus/MessageBus.hpp"
#include "util/DebugFormatter.hpp"
#include "debugger/DebugMemory.hpp"
#include "util/Metrics.hpp"
#include "devices/displaypp/VideoScanner.hpp"
#include "util/InterruptController.hpp"
//#include "util/ResetController.hpp"
#include "util/AudioSystem.hpp"
#include "util/SoundEffect.hpp"
#include "util/StorageDevice.hpp"
#include "systemconfig.hpp"
#include "device_reset_id.hpp"

class SlotManager_t; // forward declare.

struct cpu_state;
struct debug_window_t; // don't bring in debugwindow.hpp, it would create a depedence on SDL.
struct video_system_t; // same.
class Mounts;
class Connections;
class SerialPortManager;
struct VocInput;
class VideoScannerII;
class ResetController;
class BreakpointTable;
class DebugProtocolServer;

// Comment this out to restore the original one-frame guess probe in gs2.cpp.
#define LUDICROUS_BINARY_SEARCH_PROBE

enum execution_modes_t {
    EXEC_NORMAL = 0,
    EXEC_STEP_INTO,
    EXEC_PAUSED,
    //EXEC_STEP_OVER // no longer used?
};

/** Ludicrous-speed (CLOCK_FREE_RUN) auto-calibration of cpu_per_14m. */
enum ludicrous_cal_state_t {
    LS_CAL_IDLE = 0,
    LS_CAL_PROBE,
    LS_CAL_DROPPING,
    LS_CAL_LOCKED
};

/** Ops for register_device_debug / call_device_debug (protocol STATE_GET / STATE_SET, …). */
enum : uint32_t {
    DEVOP_STATE_GET = 1,
    DEVOP_STATE_SET = 2,
};

/** Headless constructor. Defined only by the unbuilt tests/harnesses/iiemmutest. */
struct computer_bare_t {};

struct computer_t {

    using ResetHandler = std::function<bool (bool cold_start)>;
    using ShutdownHandler = std::function<bool ()>;
    using DebugDisplayHandler = std::function<DebugFormatter *()>;
    using DeviceDebugHandler = std::function<bool(
        uint32_t op,
        const std::vector<uint8_t> &req,
        std::vector<uint8_t> &reply,
        std::string &err)>;

    struct DebugDisplayHandlerInfo {
        std::string name;
        uint64_t id;
        DebugDisplayHandler handler;
    };

    computer_t(NClockII *clock);
    explicit computer_t(computer_bare_t);
    ~computer_t();

    cpu_state *cpu = nullptr;
    MMU_II *mmu = nullptr;
    //VideoScannerII *video_scanner = nullptr;
    platform_info *platform = nullptr;
    MessageBus *mbus = nullptr;

    SlotManager_t *slot_manager = nullptr;
    InterruptController *irq_control = nullptr;
    ResetController *reset_control = nullptr;

    // handle speed shift requests (between frames)
    bool speed_shift = false;
    clock_mode_t speed_new = CLOCK_1_024MHZ;

    EventDispatcher *sys_event = nullptr;
    EventDispatcher *dispatch = nullptr;

    video_system_t *video_system = nullptr;
    debug_window_t *debug_window = nullptr;
    BreakpointTable *breakpoints = nullptr;
    DebugProtocolServer *debug_protocol = nullptr;

    AudioSystem *audio_system = nullptr;
    SoundEffect *sound_effect = nullptr;

    EventQueue *event_queue = nullptr;

    DeviceFrameDispatcher *device_frame_dispatcher = nullptr;

    Mounts *mounts = nullptr;
    Connections *connections = nullptr;
    SerialPortManager *serial_ports = nullptr;
    VocInput *voc_input = nullptr; // owned by the Video Overlay Card

    /** UI drive key used by File > Mount Drivers (BazFast 3 + drivers.hdv). */
    std::optional<storage_key_t> drivers_mount_key;

    // For use by OSD.
    int system_id = -1;
    const SystemConfig_t *system_config_override = nullptr;
    std::string machine_id;   // UUID from .gs2 / builtin
    std::string config_path;  // loaded .gs2 path; BRAM is stored in that file
    std::optional<std::array<uint8_t, 256>> initial_bram;
    std::function<void(const uint8_t *data, size_t len)> bram_persist;
    std::function<void()> bram_flush;
    std::function<bool(uint8_t *out)> bram_copy;
    std::function<void(int slot, const std::string& key, const std::string& value)> card_property_persist;

    std::vector<ResetHandler> reset_handlers;
    std::vector<ShutdownHandler> shutdown_handlers;
    std::vector<DebugDisplayHandlerInfo> debug_display_handlers;
    std::vector<device_menu_entry_t> device_menus[NUM_DEVICE_MENU_PLACES];
    DeviceDebugHandler device_debug_handlers[NUM_DEVICE_IDS]{};
    DebugMemory debug_memory;

    void *module_store[MODULE_NUM_MODULES];

    // Status, Statistics, etc.
    Metrics event_times, audio_times, app_event_times, display_times, device_times;
    uint64_t frame_count = 0, status_count = 0;
    uint64_t last_5sec_cycles = 0;
    uint64_t last_frame_end_time = 0, last_5sec_update = 0;
    uint64_t frame_start_cycle = 0;

    video_scanner_t video_scanner = Scanner_AppleII;
    NClockII *clock = nullptr;

    // controls for single-step
    execution_modes_t execution_mode = EXEC_NORMAL;
    uint64_t instructions_left = 0;
    
    // Statistics
    float idle_percent = 0.0f;
    double fps = 0;
    double e_mhz = 0;
    uint64_t clock_slip = 0;
    bool frame_slipped = false;  // set by frame_sleep for this frame only

    // Ludicrous (N×14M) adaptive multiplier controller.
    ludicrous_cal_state_t ludicrous_cal_state = LS_CAL_IDLE;
    uint32_t ludicrous_slip_streak = 0;
    uint32_t ludicrous_stable_frames = 0;
    uint32_t ludicrous_idle_samples = 0;
    float ludicrous_idle_sum = 0.0f;
    uint32_t ludicrous_saved_n = 1; // preserved across temporary 14.3 boost (INSERT / RMB)

    // Frame-timing state used by the emulation loop (run_cpus / SDL_AppIterate).
    // Moved here from run_cpus() locals so iterations can be driven externally.
    uint64_t last_cycle_time = 0;
    uint64_t last_start_frame_c14m = 0;
    void *cached_speaker_state = nullptr;
    void *cached_display_state = nullptr;

    int powerup_reset_cycles = 2;
    uint64_t last_reset = 0;

    clock_mode_t old_speed = CLOCK_1_024MHZ;
    /** True only after RMB / Insert captured old_speed. An unpaired release must not restore it. */
    bool temp_speed_saved = false;

    void begin_temp_speed_boost();
    /** Restore the captured speed. Returns false when no boost is active. */
    bool end_temp_speed_boost();

    void set_clock(NClockII *clock); 
    inline void set_idle_percent(float idle_percent) { this->idle_percent = idle_percent; }
    inline float get_idle_percent() { return this->idle_percent; }

    /** Start probe/drop/lock for ∞. Call only on explicit user select of FREE_RUN. */
    void begin_ludicrous_calibration();
    /** Per-frame update after frame_sleep; ignores slips while modal_tracking. */
    void update_ludicrous_calibration(bool modal_tracking,
                                      uint64_t cpu_cycles_this_frame);
    inline bool is_ludicrous_calibrating() const {
        return ludicrous_cal_state == LS_CAL_PROBE || ludicrous_cal_state == LS_CAL_DROPPING;
    }
    inline bool is_ludicrous_locked() const { return ludicrous_cal_state == LS_CAL_LOCKED; }

    void set_mmu(MMU_II *mmu) { this->mmu = mmu; }
    void set_cpu(cpu_state *cpu) { this->cpu = cpu; }
    void set_platform(platform_info *platform) { this->platform = platform; }
    void set_system_id(int system_id) { this->system_id = system_id; }
    void set_system_config(const SystemConfig_t *system_config) { this->system_config_override = system_config; }
    void set_machine_id(const std::string& id) { machine_id = id; }
    const std::string& get_machine_id() const { return machine_id; }
    void set_config_path(const std::string& path) { config_path = path; }
    const std::string& get_config_path() const { return config_path; }
    void set_initial_bram(const uint8_t *data, size_t len);
    bool get_initial_bram(uint8_t out[256]) const;
    void set_bram_persist_handler(std::function<void(const uint8_t *data, size_t len)> handler);
    void persist_bram(const uint8_t *data, size_t len) const;
    /** Copy live IIgs battery RAM into the config file without tearing the machine down. */
    void set_bram_flush_handler(std::function<void()> handler);
    void flush_bram() const;
    /** Copy live IIgs battery RAM. False when this machine has no RTC. */
    void set_bram_copy_handler(std::function<bool(uint8_t *out)> handler);
    bool copy_live_bram(uint8_t out[256]) const;
    void set_card_property_persist_handler(
        std::function<void(int slot, const std::string& key, const std::string& value)> handler);
    /** Save a card property for a slot to the config file. */
    void persist_card_property(int slot, const std::string& key, const std::string& value) const;
    inline SystemConfig_t *get_system() {
        return system_config_override
            ? const_cast<SystemConfig_t *>(system_config_override)
            : get_system_config(system_id);
    }
    void set_video_scanner(video_scanner_t video_scanner) { this->video_scanner = video_scanner; }
    video_scanner_t get_video_scanner() { return video_scanner; }
    void reset(bool cold_start);
    void assert_reset(device_reset_id reset, bool assert);
    void set_frame_start_cycle();
    uint64_t get_frame_start_cycle() { return frame_start_cycle; }

    void register_reset_handler(ResetHandler handler);
    void register_shutdown_handler(ShutdownHandler handler);
    void register_debug_display_handler(std::string name, uint64_t id, DebugDisplayHandler handler);
    // Add a device menu to the end of the Settings or Display menu, for as long
    // as this machine exists.
    void register_device_menu(device_menu_place place, device_menu_entry_t menu);
    DebugFormatter *call_debug_display_handler(std::string name);

    void register_device_debug(device_id id, DeviceDebugHandler handler);
    bool call_device_debug(device_id id, uint32_t op,
                          const std::vector<uint8_t> &req,
                          std::vector<uint8_t> &reply,
                          std::string &err);

    void *get_module_state( module_id_t module_id);
    void set_module_state( module_id_t module_id, void *state);

    void paste_clipboard();
    /** Normalize host line endings and fill II/IIe or IIgs paste buffer. Returns false if neither keyboard module is present. */
    bool start_keyboard_paste(std::string text);

    void send_clock_mode_message(clock_mode_t clock_mode);
    void frame_status_update();

    void send_full_screen_message();

    bool has_bazfast();
    bool has_second_sight();
    bool is_drivers_mounted();
    void toggle_mount_drivers();
};