#pragma once

#include "PlatformIDs.hpp"

enum video_scanner_t {
    Scanner_AppleII = 0,
    Scanner_AppleIIe,
    Scanner_AppleIIePAL,
    Scanner_AppleIIgs,
};

// The IIe 65816 uses GS alignment even with a custom IIe scanner configuration.
inline bool has_80col_shift(video_scanner_t scanner, PlatformId_t platform) {
    return (scanner == Scanner_AppleIIe || scanner == Scanner_AppleIIePAL) &&
           platform != PLATFORM_APPLE_IIE_65816 && !platform_is_iigs(platform);
}
