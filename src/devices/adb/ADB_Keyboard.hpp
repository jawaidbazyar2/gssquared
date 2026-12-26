#pragma once
#include <deque>
#include <initializer_list>
#include "mbus/KeyboardState.hpp"
#include "util/KeyboardEvents.hpp"
#include "ADB_ASCII.hpp"

#include "ADB_Device.hpp"
#include "util/applekeys.hpp"
#include "ADB_Keycodes.hpp"

enum key_status_t {
    KEY_STATUS_UP = 0,
    KEY_STATUS_DOWN = 1,
};

struct key_code_t {
    uint8_t keycode;
    adb_mod_key_t keymods;
};

struct key_event_t {
    uint8_t keycode;
    key_status_t status;
    bool onscreen;
};

class ADB_Keyboard : public ADB_Device
{
    private:
    std::deque<key_event_t> keyqueue;
    std::array<uint8_t, SDL_SCANCODE_COUNT> pressed;
    std::array<unsigned, 128> owners{};
    KeyboardState state;
    std::bitset<128> reported;
    const bool locking_caps;
    std::bitset<128> rescan;

    bool pending_input() const override { return !keyqueue.empty(); }
    void discard_input() override { keyqueue.clear(); }
    ADB_Register report(uint8_t reg) override {
        if (reg == 0) {
            // Sync clears the MCU modifier state, resets the bus, then
            // flushes the keyboard. Re-sample switches still closed on
            // the first poll, ahead of any new key presses.
            if (rescan.any()) {
                for (auto code : {ADB_CONTROL, ADB_LEFT_SHIFT, ADB_COMMAND, ADB_OPTION, ADB_CAPS_LOCK})
                    if (rescan[code])
                        keyqueue.push_front({uint8_t(code), KEY_STATUS_DOWN, state.onscreen[code]});
                rescan.reset();
            }
            return talk(3, 0);
        }
        if (reg == 2) {
            const auto held = state.physical | state.onscreen;
            // Active-low Command and Option at power-up, sampled by the IIgs.
            uint8_t modifiers = 0xFF;
            if (held[ADB_COMMAND]) modifiers &= ~1;
            if (held[ADB_OPTION]) modifiers &= ~2;
            return {2, {modifiers, 0xFF}};
        }
        return {};
    }

    bool transition(uint8_t code, bool down, bool onscreen) {
        auto &held = onscreen ? state.onscreen : state.physical;
        if (held[code] == down) return false;
        held[code] = down;
        if (!onscreen && !down) state.translated[code] = {};
        if ((onscreen ? state.physical : state.onscreen)[code]) return false;
        // The ROM expects a mechanically locking key. SDL and the OSK
        // supply momentary presses, so alternate make and break on release.
        if (locking_caps && code == ADB_CAPS_LOCK) {
            if (down) return true;
            down = !reported[code];
        }
        // A guest can disable auto-poll indefinitely. Reserve room for releases
        // so an unread queue cannot grow forever or strand a reported down.
        if (down) {
            if (keyqueue.size() + reported.count() + 2 > 256) return false;
            reported.set(code);
        } else {
            if (!reported[code]) return false;
            reported.reset(code);
        }
        rescan.reset(code);
        keyqueue.push_back({code, down ? KEY_STATUS_DOWN : KEY_STATUS_UP, onscreen});
        return true;
    }

    uint8_t sdl_to_adb_key_map[SDL_SCANCODE_COUNT] = {
        0xFF,
        0xFF,
        0xFF,
        0xFF,
        ADB_A, // SDL_SCANCODE_A = 4,
        ADB_B, // SDL_SCANCODE_B = 5,
        ADB_C, // SDL_SCANCODE_C = 6,
        ADB_D, // SDL_SCANCODE_D = 7,
        ADB_E, // SDL_SCANCODE_E = 8,
        ADB_F, // SDL_SCANCODE_F = 9,
        ADB_G, // SDL_SCANCODE_G = 10,
        ADB_H, // SDL_SCANCODE_H = 11,
        ADB_I, // SDL_SCANCODE_I = 12,
        ADB_J, // SDL_SCANCODE_J = 13,
        ADB_K, // SDL_SCANCODE_K = 14,
        ADB_L, // SDL_SCANCODE_L = 15,
        ADB_M, // SDL_SCANCODE_M = 16,
        ADB_N, // SDL_SCANCODE_N = 17,
        ADB_O, // SDL_SCANCODE_O = 18,
        ADB_P, // SDL_SCANCODE_P = 19,
        ADB_Q, // SDL_SCANCODE_Q = 20,
        ADB_R, // SDL_SCANCODE_R = 21,
        ADB_S, // SDL_SCANCODE_S = 22,
        ADB_T, // SDL_SCANCODE_T = 23,
        ADB_U, // SDL_SCANCODE_U = 24,
        ADB_V, // SDL_SCANCODE_V = 25,
        ADB_W, // SDL_SCANCODE_W = 26,
        ADB_X, // SDL_SCANCODE_X = 27,
        ADB_Y, // SDL_SCANCODE_Y = 28,
        ADB_Z, // SDL_SCANCODE_Z = 29,
        ADB_1, // SDL_SCANCODE_1 = 30,
        ADB_2, // SDL_SCANCODE_2 = 31,
        ADB_3, // SDL_SCANCODE_3 = 32,
        ADB_4, // SDL_SCANCODE_4 = 33,
        ADB_5, // SDL_SCANCODE_5 = 34,
        ADB_6, // SDL_SCANCODE_6 = 35,
        ADB_7, // SDL_SCANCODE_7 = 36,
        ADB_8, // SDL_SCANCODE_8 = 37,
        ADB_9, // SDL_SCANCODE_9 = 38,
        ADB_0, // SDL_SCANCODE_0 = 39,
        ADB_RETURN, // SDL_SCANCODE_RETURN = 40,
        ADB_ESCAPE, // SDL_SCANCODE_ESCAPE = 41,
        ADB_DELETE, // SDL_SCANCODE_BACKSPACE = 42,
        ADB_TAB, // SDL_SCANCODE_TAB = 43,
        ADB_SPACE, // SDL_SCANCODE_SPACE = 44,
        ADB_MINUS, // SDL_SCANCODE_MINUS = 45,
        ADB_EQUAL, // SDL_SCANCODE_EQUALS = 46,
        ADB_LEFT_BRACKET,  // SDL_SCANCODE_LEFTBRACKET = 47,
        ADB_RIGHT_BRACKET, // SDL_SCANCODE_RIGHTBRACKET = 48,
        ADB_BACKSLASH, // SDL_SCANCODE_BACKSLASH = 49,
        0x7F,
        ADB_SEMICOLON,
        ADB_QUOTE,
        ADB_GRAVE, // SDL_SCANCODE_GRAVE = 53
        ADB_COMMA, // SDL_SCANCODE_COMMA = 50,
        ADB_PERIOD, // SDL_SCANCODE_PERIOD = 51,
        ADB_SLASH, // SDL_SCANCODE_SLASH = 52,
        ADB_CAPS_LOCK, // SDL_SCANCODE_CAPSLOCK, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        ADB_RIGHT_ARROW, 
        ADB_LEFT_ARROW, 
        ADB_DOWN_ARROW, 
        ADB_UP_ARROW, 
        0xFF, 
        ADB_KEYPAD_DIVIDE, 
        ADB_KEYPAD_MULTIPLY, 
        ADB_KEYPAD_MINUS, 
        ADB_KEYPAD_PLUS, 
        ADB_KEYPAD_ENTER, 
        ADB_KEYPAD_1, 
        ADB_KEYPAD_2, 
        ADB_KEYPAD_3, 
        ADB_KEYPAD_4, 
        ADB_KEYPAD_5, 
        ADB_KEYPAD_6, 
        ADB_KEYPAD_7, 
        ADB_KEYPAD_8, 
        ADB_KEYPAD_9, 
        ADB_KEYPAD_0, 
        ADB_KEYPAD_PERIOD, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF, 
        0xFF,
        ADB_CONTROL, // SDL_SCANCODE_LCTRL = 224,
        ADB_LEFT_SHIFT, // SDL_SCANCODE_LSHIFT = 225,
        0xFF, // SDL_SCANCODE_LGUI — Open/Closed Apple comes from the Apple Keys setting
        0xFF, // SDL_SCANCODE_LALT
        ADB_CONTROL, // SDL_SCANCODE_RCTRL = 228,
        ADB_LEFT_SHIFT, // SDL_SCANCODE_RSHIFT = 229,
        0xFF, // SDL_SCANCODE_RGUI
        0xFF, // SDL_SCANCODE_RALT
    };

    public:
    uint8_t language = 0;

    void wire_reset() override {
        ADBEndpoint::wire_reset();
        rescan = reported;
    }

    // Queue a complete synthetic gesture without changing physical or OSK
    // ownership. Reserve the entire gesture plus outstanding key releases.
    bool tap(uint8_t code, std::initializer_list<uint8_t> modifiers = {}) {
        const auto held = state.physical | state.onscreen;
        if (held[code] || keyqueue.size() + reported.count() + 2 * (1 + modifiers.size()) > 256)
            return false;
        for (auto mod : modifiers)
            if (!held[mod]) keyqueue.push_back({mod, KEY_STATUS_DOWN, false});
        keyqueue.push_back({code, KEY_STATUS_DOWN, false});
        keyqueue.push_back({code, KEY_STATUS_UP, false});
        for (auto it = modifiers.end(); it != modifiers.begin();) {
            auto mod = *--it;
            if (!held[mod]) keyqueue.push_back({mod, KEY_STATUS_UP, false});
        }
        return true;
    }

    bool ready_for_paste() const {
        return keyqueue.empty() && state.physical.none() && state.onscreen.none();
    }

    KeyboardState snapshot() const { return state; }
    void record(uint8_t code, uint8_t byte, adb_mod_key_t mods) {
        if (state.physical[code]) state.translated[code] = {byte, mods};
    }

    ADB_Keyboard(uint8_t id = 0x02, bool locking_caps = false) : ADB_Device(id), locking_caps(locking_caps) {
        pressed.fill(0xff);
        // Unspecified aggregate entries default to zero, which means A on ADB.
        for (int scan = SDL_SCANCODE_RGUI + 1; scan < SDL_SCANCODE_COUNT; ++scan)
            sdl_to_adb_key_map[scan] = 0xff;
        registers[0].size = 2;
        registers[0].data[0] = 0xFF; // hi byte
        registers[0].data[1] = 0xFF; // lo byte
        
        registers[1].size = 2;
        registers[1].data[0] = 0x00;
        registers[1].data[1] = 0x00;
        
        registers[2].size = 2;
        registers[2].data[0] = 0x00;
        registers[2].data[1] = 0x00;

        /** Register 3
            * Bit 15: reserved, must be 0.
            * Bit 14: exceptional event.
            * Bit 13: SR enable
            * Bit 12: Reserved, must be 0.
            * Bit 11-8: Device address.
            * Bit 7-0: Device handler. */
        sdl_to_adb_key_map[SDL_SCANCODE_NUMLOCKCLEAR] = ADB_KEYPAD_CLEAR;
        sdl_to_adb_key_map[SDL_SCANCODE_KP_CLEAR] = ADB_KEYPAD_CLEAR;
        sdl_to_adb_key_map[SDL_SCANCODE_CLEAR] = ADB_KEYPAD_CLEAR;
        sdl_to_adb_key_map[KEY_RESET&(SDL_SCANCODE_COUNT-1)] = ADB_POWER;
        // ISO <> key (HID 0x64). Distinct from GRAVE (pos 1,1 → @/# on French).
        sdl_to_adb_key_map[SDL_SCANCODE_NONUSBACKSLASH] = ADB_ISO_102;
    }

    void reset(uint8_t cmd, uint8_t reg) override { }

    void flush(uint8_t cmd, uint8_t reg) override { }

    void listen(uint8_t command, uint8_t reg, ADB_Register &msg) override { 
        //printf("KB> Listen: command: %02X, reg: %02X, msg: %02X %02X\n", command, reg, msg.data[0], msg.data[1]);
        if (reg == 3) {
            registers[3] = msg;
            id = msg.data[1] & 0x0F; // change device address
        }
    }

    ADB_Register talk(uint8_t command, uint8_t reg) override {
        if (reg != 0) return registers[reg];
        ADB_Register result{};
        result.data[0] = result.data[1] = 0xff;
        if (keyqueue.empty()) return result;
        result.size = 2;
        for (int i = 0; i < 2 && !keyqueue.empty(); ++i) {
            auto key = keyqueue.front();
            if (i && key.keycode == ADB_POWER) break; // Needs a whole report.
            keyqueue.pop_front();
            result.data[i] = key.keycode | (key.status == KEY_STATUS_UP ? 0x80 : 0);
            if (key.onscreen) result.onscreen_mask |= 1 << i;
            if (key.keycode == ADB_POWER) {
                result.data[1] = result.data[0];
                break;
            }
        }
        return result;
    }

    bool process_event(SDL_Event &event) override {
        if (keyboard_events::accepts(event))
            return transition(event.user.code, event.type == keyboard_events::down, true);
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) return false;
        return map_sdl_to_adb_key_enqueue(event);
    }

    bool map_sdl_to_adb_key_enqueue(SDL_Event &event) {
        auto scan = event.key.scancode;
        if (unsigned(scan) >= pressed.size()) return false;
        auto &original = pressed[scan];
        if (event.type == SDL_EVENT_KEY_UP) {
            if (original == 0xff) return false;
            auto code = original;
            original = 0xff;
            return --owners[code] == 0 && transition(code, false, false);
        }
        if (original != 0xff || event.key.repeat) return false;
        auto scancode = adb_ascii::host_scancode(language, scan);
        uint8_t scancode_mapped = 0xFF;
        bool is_open = false;
        if (apple_modifier_scancode(static_cast<SDL_Scancode>(scancode), &is_open)) {
            scancode_mapped = is_open ? ADB_COMMAND : ADB_OPTION;
        } else if (scancode == SDL_SCANCODE_LALT || scancode == SDL_SCANCODE_RALT
                   || scancode == SDL_SCANCODE_LGUI || scancode == SDL_SCANCODE_RGUI) {
            return false; // the other modifier in this layout is not an Apple key
        } else {
            scancode_mapped = sdl_to_adb_key_map[scancode];
        }
        if (scancode_mapped == 0xff) return false;
        original = scancode_mapped;
        return ++owners[original] == 1 && transition(original, true, false);
    }
};
