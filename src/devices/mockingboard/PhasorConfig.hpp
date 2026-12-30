#pragma once

#include <array>
#include <cstdint>

struct PhasorConfig {
    int ssi_volume_db = 0;
    // SSI0 (secondary socket), SSI1 (primary socket).
    std::array<uint8_t, 2> ssi_pan = {0, 15};
    // A, B, C for each chip in AY0 through AY3 order.
    // Match Mockingboard by VIA address. Low VIA goes right, high goes left.
    std::array<uint8_t, 12> ay_pan = {15, 15, 15, 0, 0, 0, 15, 15, 15, 0, 0, 0};
    int bass = 0;
    int mid = 0;
    int treble = 0;
    int volume = 0;
    int warmth = 0;
    bool soft_limiter = false;
};
