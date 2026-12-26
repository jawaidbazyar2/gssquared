#pragma once
#include "Message.hpp"
#include "devices/adb/ADB_Keycodes.hpp"
#include <array>
#include <bitset>
#include <functional>

struct KeyboardState {
    uint8_t language = 0;
    adb_mod_key_t modifiers{};
    std::bitset<128> physical, onscreen;
    struct Translation {
        uint8_t byte = 0xff; // No character translated (e.g. direct Talk).
        adb_mod_key_t modifiers{};
    };
    std::array<Translation,128> translated{};
};

struct KeyboardStateMessage : Message {
    explicit KeyboardStateMessage(std::function<KeyboardState()> read)
        : Message(MESSAGE_TYPE_KEYBOARD_STATE, 0), snapshot(read) {}
    const std::function<KeyboardState()> snapshot;
};
