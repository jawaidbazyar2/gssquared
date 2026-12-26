#pragma once

#include <cstdint>

struct adb_mod_key_t {
    union {
        uint8_t value;
        struct {
            uint8_t shift: 1;
            uint8_t ctrl: 1;
            uint8_t caps: 1;
            uint8_t repeat: 1;
            uint8_t keypad: 1;
            uint8_t updated: 1;
            uint8_t closed: 1;
            uint8_t open: 1;
        };
    };
};

enum adb_keycode_t {
    // Letters (home row order roughly)
    ADB_A = 0x00,
    ADB_S = 0x01,
    ADB_D = 0x02,
    ADB_F = 0x03,
    ADB_H = 0x04,
    ADB_G = 0x05,
    ADB_Z = 0x06,
    ADB_X = 0x07,
    ADB_C = 0x08,
    ADB_V = 0x09,
    // ISO 105 key right of Left Shift (HID 0x64 / SDL_SCANCODE_NONUSBACKSLASH).
    // Not a classic ADB code; used so host <> is distinct from top-left grave (@/#).
    ADB_ISO_102 = 0x0A,
    ADB_B = 0x0B,
    ADB_Q = 0x0C,
    ADB_W = 0x0D,
    ADB_E = 0x0E,
    ADB_R = 0x0F,
    ADB_Y = 0x10,
    ADB_T = 0x11,
    // Numbers
    ADB_1 = 0x12,
    ADB_2 = 0x13,
    ADB_3 = 0x14,
    ADB_4 = 0x15,
    ADB_6 = 0x16,
    ADB_5 = 0x17,
    ADB_EQUAL = 0x18,
    ADB_9 = 0x19,
    ADB_7 = 0x1A,
    ADB_MINUS = 0x1B,
    ADB_8 = 0x1C,
    ADB_0 = 0x1D,
    // More punctuation and letters
    ADB_RIGHT_BRACKET = 0x1E,
    ADB_O = 0x1F,
    ADB_U = 0x20,
    ADB_LEFT_BRACKET = 0x21,
    ADB_I = 0x22,
    ADB_P = 0x23,
    ADB_RETURN = 0x24,
    ADB_L = 0x25,
    ADB_J = 0x26,
    ADB_QUOTE = 0x27,
    ADB_K = 0x28,
    ADB_SEMICOLON = 0x29,
    ADB_BACKSLASH = 0x2A, // no
    ADB_COMMA = 0x2B,
    ADB_SLASH = 0x2C,
    ADB_N = 0x2D,
    ADB_M = 0x2E,
    ADB_PERIOD = 0x2F,
    // Special keys
    ADB_TAB = 0x30,
    ADB_SPACE = 0x31,
    ADB_GRAVE = 0x32,  // ` / ~
    ADB_DELETE = 0x33,
    // 0x34 unused
    ADB_ESCAPE = 0x35,
    ADB_CONTROL = 0x36,
    ADB_COMMAND = 0x37,
    ADB_LEFT_SHIFT = 0x38,
    ADB_CAPS_LOCK = 0x39,
    ADB_OPTION = 0x3A,
    ADB_LEFT_ARROW = 0x3B,
    ADB_RIGHT_ARROW = 0x3C,
    ADB_DOWN_ARROW = 0x3D,
    ADB_UP_ARROW = 0x3E,
    // 0x3F - 0x40 unused
    // Keypad
    ADB_KEYPAD_PERIOD = 0x41,
    // 0x42 unused
    ADB_KEYPAD_MULTIPLY = 0x43,
    // 0x44 unused
    ADB_KEYPAD_PLUS = 0x45,
    // 0x46 unused
    ADB_KEYPAD_CLEAR = 0x47,
    // 0x48 - 0x4A unused
    ADB_KEYPAD_DIVIDE = 0x4B,
    ADB_KEYPAD_ENTER = 0x4C,
    // 0x4D unused
    ADB_KEYPAD_MINUS = 0x4E,
    // 0x4F - 0x50 unused
    ADB_KEYPAD_EQUAL = 0x51,
    ADB_KEYPAD_0 = 0x52,
    ADB_KEYPAD_1 = 0x53,
    ADB_KEYPAD_2 = 0x54,
    ADB_KEYPAD_3 = 0x55,
    ADB_KEYPAD_4 = 0x56,
    ADB_KEYPAD_5 = 0x57,
    ADB_KEYPAD_6 = 0x58,
    ADB_KEYPAD_7 = 0x59,
    // 0x5A unused
    ADB_KEYPAD_8 = 0x5B,
    ADB_KEYPAD_9 = 0x5C,
    // 0x5D - 0x7A unused
    ADB_RIGHT_SHIFT = 0x7B,
    // Power key is special: 0x7F7F (two-byte code)
    ADB_POWER = 0x7F,
};
