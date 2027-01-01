#pragma once

#include "ADBFirmware.hpp"
#include "ADB_Keyboard.hpp"
#include "ADB_Mouse.hpp"
#include <string>

// Host input for the firmware controller. Synthetic keys use ordinary ADB
// reports so the ROM owns translation, SRQ, repeat and KeyGLU strobes.
class ADBFirmwareInput {
    ADBFirmware &firmware;
    std::string paste;
    size_t next = 0;
    uint64_t paste_countdown = 1;
    uint32_t key_writes_at_tap = 0;
    uint64_t pending_lines = 0;

    uint8_t language() const {
        // Both ROMs store the configuration byte at MCU RAM $00.
        return firmware.controller().read(0) & 15;
    }

    bool type(uint8_t byte) {
        switch (byte) {
            case '\r': return keyboard.tap(ADB_RETURN);
            case '\t': return keyboard.tap(ADB_TAB);
            case ' ': return keyboard.tap(ADB_SPACE);
            case 0x1b: return keyboard.tap(ADB_ESCAPE);
            case 0x7f: return keyboard.tap(ADB_DELETE);
        }
        if (byte >= 1 && byte <= 26) {
            for (auto code : adb_ascii::positions)
                if (adb_ascii::original_key(language(), code, {}) == 'a' + byte - 1)
                    return keyboard.tap(code, {ADB_CONTROL});
        }
        if (byte < 32 || byte > 126) return false;
        for (bool shift : {false, true}) {
            adb_mod_key_t mods{};
            mods.shift = shift;
            for (auto code : adb_ascii::positions) {
                if (adb_ascii::original_key(language(), code, mods) != byte) continue;
                return shift ? keyboard.tap(code, {ADB_LEFT_SHIFT}) : keyboard.tap(code);
            }
        }
        return false;
    }

public:
    ADB_Keyboard keyboard{0x02, true};
    ADB_Mouse mouse;
    KeyboardStateMessage keyboard_state{[this] {
        auto state = keyboard.snapshot();
        state.language = language();
        state.modifiers.value = firmware.registers().modifiers();
        return state;
    }};

    explicit ADBFirmwareInput(ADBFirmware &controller) : firmware(controller) {
        firmware.attach(ADBBus::Driver::Keyboard, keyboard);
        firmware.attach(ADBBus::Driver::Mouse, mouse);
    }

    ADBFirmwareInput(const ADBFirmwareInput &) = delete;
    ADBFirmwareInput &operator=(const ADBFirmwareInput &) = delete;

    void key_event(SDL_Event &event) {
        keyboard.language = language();
        keyboard.process_event(event);
    }
    void control_panel() { keyboard.tap(ADB_ESCAPE, {ADB_CONTROL, ADB_COMMAND}); }
    void start_paste(const std::string &text) {
        paste = text;
        next = 0;
        pending_lines = 0;
        paste_countdown = 1;
    }
    // Space taps at least half a frame apart. Once due, retry each scanline
    // so a busy ROM doesn't cost another half frame of latency.
    void paste_scanline(uint64_t ticks_per_frame, uint64_t ticks_per_line) {
        if (paste.empty() || --paste_countdown != 0) return;
        paste_countdown = 1;
        if ((firmware.registers().status() & 8) || !keyboard.ready_for_paste()) return;
        // The ADB queue drains before the ROM writes KeyGLU. A fast guest
        // may also clear the latch between polls. Wait for a new write,
        // bounded in case the ROM filters a key without producing a byte.
        const auto writes = firmware.registers().key_write_count();
        if (writes == key_writes_at_tap && pending_lines > 0) {
            --pending_lines;
            return;
        }
        while (next < paste.size()) {
            const uint8_t byte = paste[next++];
            if (type(byte)) {
                key_writes_at_tap = writes;
                paste_countdown = ticks_per_frame / (2 * ticks_per_line);
                pending_lines = 8 * paste_countdown; // up to four frames after the cooldown
                break;
            }
        }
        if (next == paste.size()) paste.clear();
    }
};
