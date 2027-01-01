/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Dirk Best.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Register sequences and pixel formats of the Brooktree Bt481. Sources are in
 *   bt481.hpp.
 */

#include "bt481.hpp"
#include <algorithm>
#include <iterator>

namespace {
constexpr unsigned bit(uint32_t value, unsigned n) {
    return (value >> n) & 1;
}
} // namespace

void Bt481::reset() {
    cra = 0;
    crb = 0x1e;
    hidden_reads = 0;
    recovery_end = 0;
}

void Bt481::command_w(uint8_t data) {
    cra = data;
}

void Bt481::command_b_w(uint8_t data) {
    bool was_sleeping = pin_6_8 && (crb & 1);
    crb = data;
    // Waking from sleep takes about one second, depending on a capacitor
    // (L481A_C p. 20). A new sleep ends the recovery.
    if (pin_6_8 && (crb & 1))
        recovery_end = 0;
    else if (was_sleeping)
        recovery_end = now + 1.0;
}

uint8_t Bt481::vga_r(uint32_t rs) {
    rs &= 3;
    if (rs == 2 && !bit(cra, 2))
        hidden_reads = std::min<unsigned>(4, hidden_reads + 1);
    else if (hidden_reads < 4)
        hidden_reads = 0;
    if (bit(cra, 2))
        rs |= 4;
    switch (rs) {
        case 0:
        case 3:
            return address_r();
        case 1:
            return palette_r();
        case 2:
            return mask_r();
        case 4:
        case 7:
            return overlay_address_r();
        case 5:
            return overlay_r();
        case 6:
            return command_r();
    }
    return 0xff;
}

void Bt481::vga_w(uint32_t rs, uint8_t data) {
    rs &= 3;
    // Hidden access: after four reads of the pixel mask port, the next write to
    // that port goes to Command A. A write to any port ends this (L481A_C pp.
    // 15-18).
    bool const hidden = rs == 2 && hidden_reads == 4;
    hidden_reads = 0;
    if (hidden || bit(cra, 2))
        rs |= 4;
    switch (rs) {
        case 0:
            address_w(data);
            break;
        case 1:
            palette_w(data);
            break;
        case 2:
            mask_w(data);
            break;
        case 3:
            address_read_w(data);
            break;
        case 4:
            overlay_address_w(data & 15);
            break;
        case 5:
            overlay_w(data);
            break;
        case 6:
            command_w(data);
            break;
        case 7:
            overlay_address_read_w(data & 15);
            break;
    }
}

unsigned Bt481::bytes_per_pixel() const {
    return !bit(cra, 7) ? 1 : !bit(cra, 4) ? 2 : bit(cra, 5) ? 3 : 4;
}

unsigned Bt481::pixels_per_clock_divisor() const {
    return !bit(cra, 7) ? 1 : bytes_per_pixel() / (bit(cra, 5) ? 1 : 2);
}

// 7 clocks for 8-bit pixels and for 15- and 16-bit pixels on both clock edges;
// 8 for 15- and 16-bit pixels on one edge and for 32-bit pixels; 9 for 24-bit
// pixels.
unsigned Bt481::pipeline_clocks() const {
    if (!bit(cra, 7))
        return 7;
    return bit(cra, 5) ? 6 + bytes_per_pixel() : bytes_per_pixel() == 4 ? 8 : 7;
}

VideoColor Bt481::pixel_select(uint8_t index, uint8_t overlay) const {
    if (asleep())
        return VideoColor(0, 0, 0);
    if (overlay & overlay_mask)
        return overlay_select(overlay);
    VideoColor const color = get_color(index & read_mask);
    return eight_bit() ? color : VideoColor(color.r() & 0xfc, color.g() & 0xfc, color.b() & 0xfc);
}

VideoColor Bt481::overlay_select(uint8_t index) const {
    if (asleep())
        return VideoColor(0, 0, 0);
    VideoColor const color = get_color(256 + (index & overlay_mask));
    return eight_bit() ? color : VideoColor(color.r() & 0xfc, color.g() & 0xfc, color.b() & 0xfc);
}

VideoColor Bt481::direct_color(uint32_t pixel, uint8_t overlay) const {
    if (!bit(cra, 7))
        return pixel_select(pixel, overlay);
    if (asleep())
        return VideoColor(0, 0, 0);
    // With Command B bit 6, the overlay inputs also replace direct colors
    // (L481A_C p. 20).
    if (pin_6_8 && bit(crb, 6) && (overlay & overlay_mask))
        return overlay_select(overlay);
    // Unused low bits of a component are zero (L481A_C pp. 7-8).
    if (!bit(cra, 4))
        return bit(cra, 6) ? VideoColor((pixel >> 8) & 0xf8, (pixel >> 3) & 0xfc, (pixel << 3) & 0xf8)
                           : VideoColor((pixel >> 7) & 0xf8, (pixel >> 2) & 0xf8, (pixel << 3) & 0xf8);
    // In a 32-bit pixel, the fourth byte is an overlay: if it is not zero, it
    // selects a palette color in place of the pixel's own.
    if (!bit(cra, 5) && ((pixel >> 24) & read_mask))
        return pixel_select(pixel >> 24);
    return bit(cra, 1) ? VideoColor(pixel >> 16, pixel >> 8, pixel) : VideoColor(pixel, pixel >> 8, pixel >> 16);
}

uint8_t Bt481::address_r() {
    return addr;
}

void Bt481::address_w(uint8_t data) {
    if (bit(cra, 0))
        indirect_index = data & 0x07;

    addr = data;
    addr_rgb = 0;
}

uint8_t Bt481::palette_r() {
    uint8_t const result = eight_bit() ? color[addr_rgb] : (color[addr_rgb] >> 2);
    addr_rgb = (addr_rgb + 1) % 3;
    if (!addr_rgb)
        palette_read_load(0);
    return result;
}

void Bt481::palette_w(uint8_t data) {
    color[addr_rgb] = eight_bit() ? data : (data << 2);

    if (addr_rgb == 2)
        set_color(addr++, VideoColor(color[0], color[1], color[2]));

    addr_rgb = (addr_rgb + 1) % 3;
}

uint8_t Bt481::mask_r() {
    return indirect_read(bit(cra, 0) ? indirect_index : READ_MASK_REGISTER);
}

void Bt481::mask_w(uint8_t data) {
    if (bit(cra, 0)) {
        switch (indirect_index) {
            case READ_MASK_REGISTER:
                read_mask = data;
                overlay_mask = overlay_mask_pending;
                break;

            case OVERLAY_MASK_REGISTER:
                // Takes effect at the next write of the pixel mask (L481A_C p.
                // 14).
                overlay_mask_pending = data & 0x0f;
                break;

            case COMMAND_REGISTER_B:
                command_b_w(data);
                break;

            case CURSOR_REGISTER:
                cursor = data;
                break;

            default:
                break;
        }
    } else {
        read_mask = data;
        overlay_mask = overlay_mask_pending;
    }
}

void Bt481::address_read_w(uint8_t data) {
    addr = data;
    addr_rgb = 0;
    palette_read_load(0);
}

void Bt481::palette_read_load(unsigned base) {
    // Writing a read address loads its color at once and moves on to the next
    // address (L481A_C p. 6).
    if (base && addr >= 20) {
        // No color comes after the last cursor color.
        std::fill(std::begin(color), std::end(color), 0);
        return;
    }
    VideoColor const pixel = get_color(base + addr);
    color[0] = pixel.r();
    color[1] = pixel.g();
    color[2] = pixel.b();
    addr = (base && addr < 16) ? ((addr + 1) & 15) : uint8_t(addr + 1);
}

uint8_t Bt481::overlay_address_r() {
    return addr;
}

void Bt481::overlay_address_w(uint8_t data) {
    addr = data;
    addr_rgb = 0;
}

uint8_t Bt481::overlay_r() {
    uint8_t const result = eight_bit() ? color[addr_rgb] : (color[addr_rgb] >> 2);
    addr_rgb = (addr_rgb + 1) % 3;
    if (!addr_rgb)
        palette_read_load(256);
    return result;
}

void Bt481::overlay_w(uint8_t data) {
    if (addr >= 20) {
        return;
    }

    color[addr_rgb] = eight_bit() ? data : (data << 2);

    if (addr_rgb == 2) {
        set_color(256 + addr, VideoColor(color[0], color[1], color[2]));

        if (addr < 16)
            // An overlay color address has four bits.
            addr = (addr + 1) & 0x0f;
        else
            // Cursor color.
            addr++;
    }

    addr_rgb = (addr_rgb + 1) % 3;
}

void Bt481::overlay_address_read_w(uint8_t data) {
    addr = data;
    addr_rgb = 0;
    // With cursor register bit 3 set, the address is that of a byte in the
    // Bt482's cursor RAM, not of a color.
    if (!bit(cursor, 3))
        palette_read_load(256);
}
