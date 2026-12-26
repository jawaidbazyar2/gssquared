#pragma once

#include <cstdint>
#include <string_view>

namespace osk {

// Coordinates are in key widths. A key can have a second region (Return).
struct Rect {
    float x, y, width, height;

    constexpr bool contains(float px, float py) const {
        return px >= x && px < x + width && py >= y && py < y + height;
    }
};

struct Key {
    uint8_t id;             // Unique cap, even when two caps share a code.
    uint8_t code;           // Native position sent to the emulated device.
    Rect body;
    Rect extension{};
    std::string_view label; // Empty for keys with translated legends.

    constexpr bool contains(float x, float y) const {
        return body.contains(x, y) || extension.contains(x, y);
    }
};

} // namespace osk
