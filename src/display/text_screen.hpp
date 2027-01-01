#pragma once

#include <string>
#include "devices/displaypp/VideoSoftSwitches.hpp"
#include "text_page_layout.hpp"

namespace text_page {

// Strip inverse/flash attributes. MouseText and the DEL glyph have no
// printable ASCII equivalent, so preserve their column with a space.
inline char screen_ascii(uint8_t code, bool alt, bool uppercase_only) {
    if (uppercase_only || (!alt && code < 0x80)) code &= 0x3f;
    if (code >= 0x40 && code < 0x60) return ' ';
    code &= 0x7f;
    if (code < 0x20) code += 0x40;
    return code == 0x7f ? ' ' : static_cast<char>(code);
}

inline std::string visible_text(const uint8_t *ram, uint32_t size, const VideoSoftSwitches &ss,
                                bool uppercase_only) {
    if (!ram || (ss.new_video & 0x80)) return {}; // IIgs Super Hi-Res
    if (ss.mode == GRAPHICS_MODE && ss.split != SPLIT_SCREEN) return {};

    // With 80STORE, PAGE2 selects the CPU bank while video stays on page 1.
    const uint32_t page = !ss.store80 && ss.page == DISPLAY_PAGE_2 ? 2 : 1;
    if (size < page_base(page) + 0x400u + (ss.col80 ? kAuxBankOffset : 0)) return {};
    uint8_t cells[kRows * kCols80];
    if (ss.col80) linearize_text80(ram, page, cells);
    else linearize_text40(ram, page, cells);

    const uint32_t cols = ss.col80 ? kCols80 : kCols40;
    const uint32_t first = ss.mode == TEXT_MODE ? 0 : kRows - 4;
    std::string result;
    for (uint32_t row = first; row < kRows; ++row) {
        if (row != first) result += '\n';
        for (uint32_t col = 0; col < cols; ++col) {
            result += screen_ascii(cells[row * cols + col], ss.altcharset, uppercase_only);
        }
        while (!result.empty() && result.back() == ' ') result.pop_back();
    }
    while (!result.empty() && result.back() == '\n') result.pop_back();
    return result;
}

} // namespace text_page
