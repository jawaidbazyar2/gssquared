/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Nathan Woods, Peter Trauner, Angelo Salese.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Makes the picture from the video RAM of the Oak OTI-087X: text, planar, VGA
 *   256-color, CGA and Oak packed modes, and the hardware cursor. Output is
 *   opaque ARGB8888.
 *
 *   Sources: Oak OTI-087 February 1993 databook pp. 21, 39-46 and OTI-087X
 *   addendum; IBM VGA/XGA Technical Reference May 1992 pp. 2-72 to 2-95
 *   (address generation and palettes); Brooktree Bt481A L481A_C pp. 7-8
 *   (direct-color bit positions). Video analysis:
 *   https://github.com/Webifi/second-sight-reference, docs/06-video.md,
 *   docs/15-oak-drawing.md and docs/reference/oti087-registers.md. Oak's
 *   Windows driver in the comments is STD8_HC.DRV, SHA-256
 *   523f60c849db7f865fce075e80a890aa1f5dbc3fb243d5b0c7e950525f6d5fa9.
 */

#include "oti087.hpp"
#include "vga_render_text_9x16.hpp"
#include <cstring>
#if defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace {
constexpr unsigned bit(uint32_t value, unsigned n) {
    return (value >> n) & 1;
}
// What the two cursor bits of a pixel do: show color 0, show color 1, leave the
// screen as it is, or invert the palette index of the screen. Oak's Windows
// cursor driver uses the two cursor planes in this way, for its AND and XOR
// masks (second-sight-reference docs/06-video.md, "Hardware cursor").
enum class CursorOp { color0, color1, transparent, invert };
constexpr CursorOp cursor_codes[] = {CursorOp::color0, CursorOp::color1, CursorOp::transparent, CursorOp::invert};

// Copy count bytes of packed pixels into display order. Each block of 256 KiB
// in the VRAM is stored as four planes of 64 KiB. Lane is the plane of the
// first byte: as a template argument it makes the four plane offsets constants,
// so a row that starts at any plane uses the same vector loop. Callers make
// sure that all the bytes are in the VRAM.
template<unsigned Lane>
void packed_bytes_lanes(uint8_t *dest, uint8_t const *memory, uint32_t address, unsigned count) {
    auto byte = [&](uint32_t a) { return memory[(a & 0xc0000) | ((a & 3) << 16) | ((a >> 2) & 0xffff)]; };
    constexpr unsigned a0 = (Lane & 3) * 0x10000;
    constexpr unsigned a1 = ((Lane + 1) & 3) * 0x10000 + ((Lane + 1) >> 2);
    constexpr unsigned a2 = ((Lane + 2) & 3) * 0x10000 + ((Lane + 2) >> 2);
    constexpr unsigned a3 = ((Lane + 3) & 3) * 0x10000 + ((Lane + 3) >> 2);
    // p is correct only inside one block of 256 KiB.
    while (count >= 4) {
        unsigned groups = std::min(count / 4, (0x40000 - (address & 0x3ffff)) / 4);
        if constexpr (Lane != 0) {
            if (!groups) {
                // All other bytes are in the next block, which starts at plane
                // 0.
                unsigned const tail = 0x40000 - (address & 0x3ffff);
                for (unsigned i = 0; i < tail; ++i) *dest++ = byte(address++);
                packed_bytes_lanes<0>(dest, memory, address, count - tail);
                return;
            }
        }
        uint8_t const *p = memory + (address & 0xc0000) + ((address >> 2) & 0xffff);
        unsigned n = groups;
#if defined(__wasm_simd128__)
        while (n >= 16) {
            auto a = wasm_v128_load(p + a0), b = wasm_v128_load(p + a1);
            auto c = wasm_v128_load(p + a2), d = wasm_v128_load(p + a3);
            auto ab0 = wasm_i8x16_shuffle(a,b,0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23);
            auto ab1 = wasm_i8x16_shuffle(a,b,8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31);
            auto cd0 = wasm_i8x16_shuffle(c,d,0,16,1,17,2,18,3,19,4,20,5,21,6,22,7,23);
            auto cd1 = wasm_i8x16_shuffle(c,d,8,24,9,25,10,26,11,27,12,28,13,29,14,30,15,31);
            wasm_v128_store(dest, wasm_i16x8_shuffle(ab0,cd0,0,8,1,9,2,10,3,11));
            wasm_v128_store(dest+16, wasm_i16x8_shuffle(ab0,cd0,4,12,5,13,6,14,7,15));
            wasm_v128_store(dest+32, wasm_i16x8_shuffle(ab1,cd1,0,8,1,9,2,10,3,11));
            wasm_v128_store(dest+48, wasm_i16x8_shuffle(ab1,cd1,4,12,5,13,6,14,7,15));
            p += 16; dest += 64; n -= 16;
        }
#elif defined(__ARM_NEON)
        while (n >= 16) {
            uint8x16x4_t lanes = {{vld1q_u8(p + a0), vld1q_u8(p + a1), vld1q_u8(p + a2), vld1q_u8(p + a3)}};
            vst4q_u8(dest, lanes);
            p += 16;
            dest += 64;
            n -= 16;
        }
#endif
        while (n--) {
            dest[0] = p[a0];
            dest[1] = p[a1];
            dest[2] = p[a2];
            dest[3] = p[a3];
            ++p;
            dest += 4;
        }
        count -= groups * 4;
        address += groups * 4;
    }
    while (count--)
        *dest++ = byte(address++);
}

void packed_bytes(uint8_t *dest, uint8_t const *memory, uint32_t address, unsigned count) {
    switch (address & 3) {
        case 0: packed_bytes_lanes<0>(dest, memory, address, count); break;
        case 1: packed_bytes_lanes<1>(dest, memory, address, count); break;
        case 2: packed_bytes_lanes<2>(dest, memory, address, count); break;
        case 3: packed_bytes_lanes<3>(dest, memory, address, count); break;
    }
}

// packed_bytes() for a range that can go past the end of the VRAM. Bytes after
// the end are $FF, as in linear_byte().
void packed_bytes_bounded(uint8_t *dest, uint8_t const *memory, uint32_t address, unsigned count) {
    unsigned const valid = address < OTI087::VRAM_SIZE ? std::min(count, OTI087::VRAM_SIZE - address) : 0;
    packed_bytes(dest, memory, address, valid);
    std::fill(dest + valid, dest + count, 0xff);
}

// Make colors from the bytes of packed pixels, in the color format of the
// Bt481. palette has the color of each 8-bit pixel. Unused low bits of a color
// are zero (L481A_C pp. 7-8).
void packed_colors(uint32_t *dest, uint8_t const *source, unsigned count, Bt481 const &dac, uint32_t const *palette) {
    unsigned const bytes = dac.bytes_per_pixel();
    uint8_t const command = dac.command_r();
    if (dac.asleep()) {
        std::fill_n(dest, count, 0xff000000);
        return;
    }
    if (bytes == 1) {
        while (count >= 4) {
            dest[0] = palette[source[0]];
            dest[1] = palette[source[1]];
            dest[2] = palette[source[2]];
            dest[3] = palette[source[3]];
            source += 4;
            dest += 4;
            count -= 4;
        }
        while (count--)
            *dest++ = palette[*source++];
        return;
    }
#if defined(__wasm_simd128__)
    if (bytes == 2) {
        auto colors = [command](v128_t pixels) {
            auto blue = wasm_v128_and(wasm_i32x4_shl(pixels,3), wasm_i32x4_splat(0xf8));
            auto green = wasm_v128_and(wasm_i32x4_shl(pixels, command & 0x40 ? 5 : 6),
                                      wasm_i32x4_splat(command & 0x40 ? 0xfc00 : 0xf800));
            auto red = wasm_v128_and(wasm_i32x4_shl(pixels, command & 0x40 ? 8 : 9), wasm_i32x4_splat(0xf80000));
            return wasm_v128_or(wasm_i32x4_splat(0xff000000), wasm_v128_or(red,wasm_v128_or(green,blue)));
        };
        while (count >= 8) {
            auto pixels = wasm_v128_load(source);
            wasm_v128_store(dest, colors(wasm_u32x4_extend_low_u16x8(pixels)));
            wasm_v128_store(dest+4, colors(wasm_u32x4_extend_high_u16x8(pixels)));
            source += 16; dest += 8; count -= 8;
        }
    } else if (bytes == 3) {
        // A load reads 16 bytes and uses 12. While eight pixels are left, the
        // 16 bytes are inside the source row.
        const auto order = command & 2 ? wasm_i8x16_make(0,1,2,16,3,4,5,16,6,7,8,16,9,10,11,16)
                                      : wasm_i8x16_make(2,1,0,16,5,4,3,16,8,7,6,16,11,10,9,16);
        while (count >= 8) {
            auto pixels = wasm_i8x16_swizzle(wasm_v128_load(source),order);
            wasm_v128_store(dest, wasm_v128_or(pixels,wasm_i32x4_splat(0xff000000)));
            source += 12; dest += 4; count -= 4;
        }
    }
#elif defined(__ARM_NEON) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if (bytes == 2) {
        while (count >= 8) {
            uint16x8_t pixels = vreinterpretq_u16_u8(vld1q_u8(source));
            uint8x8_t red = command & 0x40 ? vshrn_n_u16(pixels, 8) : vshrn_n_u16(pixels, 7);
            uint8x8_t green = command & 0x40 ? vshrn_n_u16(pixels, 3) : vshrn_n_u16(pixels, 2);
            uint8x8x4_t rgb = {{vand_u8(vshl_n_u8(vmovn_u16(pixels), 3), vdup_n_u8(0xf8)),
                                vand_u8(green, vdup_n_u8(command & 0x40 ? 0xfc : 0xf8)), vand_u8(red, vdup_n_u8(0xf8)),
                                vdup_n_u8(0xff)}};
            vst4_u8(reinterpret_cast<uint8_t *>(dest), rgb);
            source += 16;
            dest += 8;
            count -= 8;
        }
    } else if (bytes == 3) {
        while (count >= 16) {
            uint8x16x3_t pixels = vld3q_u8(source);
            uint8x16x4_t rgb = {
                {pixels.val[command & 2 ? 0 : 2], pixels.val[1], pixels.val[command & 2 ? 2 : 0], vdupq_n_u8(0xff)}};
            vst4q_u8(reinterpret_cast<uint8_t *>(dest), rgb);
            source += 48;
            dest += 16;
            count -= 16;
        }
    }
#endif
    while (count--) {
        if (bytes == 2) {
            uint16_t pixel = source[0] | (uint16_t(source[1]) << 8);
            *dest++ = command & 0x40 ? VideoColor((pixel >> 8) & 0xf8, (pixel >> 3) & 0xfc, (pixel << 3) & 0xf8)
                                     : VideoColor((pixel >> 7) & 0xf8, (pixel >> 2) & 0xf8, (pixel << 3) & 0xf8);
        } else if (bytes == 3) {
            *dest++ =
                command & 2 ? VideoColor(source[2], source[1], source[0]) : VideoColor(source[0], source[1], source[2]);
        } else {
            uint32_t pixel =
                source[0] | (uint32_t(source[1]) << 8) | (uint32_t(source[2]) << 16) | (uint32_t(source[3]) << 24);
            *dest++ = dac.direct_color(pixel);
        }
        source += bytes;
    }
}
} // namespace

// CRTC address bits (IBM p. 2-75, Figure 2-65), for text and all VGA graphics
// modes. Oak packed modes don't use them: draw_packed() has its own address.
uint32_t OTI087::display_address(uint32_t counter, unsigned row_scan) const {
    uint32_t address = counter;
    if (crtc.dw)
        address = (counter & ~0xffffU) | ((counter << 2) & 0xfffc) | ((counter >> 12) & 3);
    else if (!crtc.word_mode)
        address = (counter & ~0xffffU) | ((counter << 1) & 0xfffe) | bit(counter, crtc.aw ? 15 : 13);
    if (!crtc.map13)
        address = (address & ~0x2000U) | (bit(row_scan, 0) << 13);
    if (!crtc.map14)
        address = (address & ~0x4000U) | (bit(row_scan, 1) << 14);
    return address & sequencer.address_mask;
}

// Address in a plane for a character of the row. The address counter can go on
// only every 1, 2 or 4 characters.
uint32_t OTI087::character_address(const scan_row_t &row, unsigned character) const {
    return display_address(row.address + crtc.byte_panning + (character >> count_shift()), row.scan);
}

// Four shift registers, one for each bit of a color index, get new bytes only
// every 1, 2 or 4 characters (IBM pp. 2-49, 2-50).
unsigned OTI087::characters_since_load(unsigned character) const {
    return character & (bit(sequencer.data[1], 4) ? 3 : bit(sequencer.data[1], 2) ? 1 : 0);
}

OTI087::load_t OTI087::load(const scan_row_t &row, unsigned character) const {
    unsigned const later = characters_since_load(character);
    uint32_t const address = character_address(row, character - later) * 4;
    return {{linear_byte(address), linear_byte(address + 1), linear_byte(address + 2), linear_byte(address + 3)}, later};
}

void OTI087::prepare_render_colors() {
    static auto const indexes = [] {
        std::array<uint32_t, ATTRIBUTE_INDEX + 16> table{};
        for (unsigned i = 0; i < table.size(); ++i)
            table[i] = i;
        return table;
    }();
    dac_colors = draw_indexes ? indexes.data() : render_dac_colors.data();
    attribute_colors = draw_indexes ? &indexes[ATTRIBUTE_INDEX] : render_attribute_colors.data();
    if (draw_indexes || render_colors_valid)
        return;
    // VGA modes have a register that switches off planes, which are the bits 0
    // and 4, 1 and 5, 2 and 6, and 3 and 7 of a pixel of eight bits.
    unsigned const plane_mask = packed() ? 255 : (attribute.data[0x12] & 15) * 17;
    for (unsigned i = 0; i < render_dac_colors.size(); ++i)
        render_dac_colors[i] = ramdac.pixel_select(i & plane_mask);
    for (unsigned i = 0; i < render_attribute_colors.size(); ++i)
        render_attribute_colors[i] = attribute_color(i);
    render_colors_valid = true;
}

// One panning step is a different distance in nine-dot text and in 256-color
// modes (IBM p. 2-95).
unsigned OTI087::horizontal_pan(const scan_row_t &row) const {
    if (row.splits && bit(attribute.data[0x10], 5))
        return 0;
    // Guess: packed modes use IBM's rule for eight dots, one pixel for each
    // step. Oak's BIOS writes zero in these modes, so zero moves nothing. But
    // Oak's VESA program writes the values of the nine-dot modes, so 1 to 7
    // could also be different (second-sight-reference docs/15-oak-drawing.md,
    // "Horizontal pixel panning").
    if (packed())
        return row.pan & 7;
    if (!gc.alpha_dis && !bit(sequencer.data[1], 0))
        return row.pan == 8 ? 0 : (row.pan & 7) + 1;
    if (gc.shift256 && bit(attribute.data[0x10], 6))
        return (row.pan & 6) >> 1;
    return row.pan & 7;
}

// At the end of a character row the CRTC adds the pitch, with the value that
// the pitch register has then (IBM pp. 2-71, 2-103). A change during the frame
// thus moves only the rows below it.
void OTI087::next_scan_row(scan_row_t &row, unsigned field_line) const {
    if ((field_line + 1) % vertical_divisor() == 0 && field_line / vertical_divisor() == crtc.line_compare) {
        row = {0, 0, 0, row.splits + 1, row.pan};
        return;
    }
    if (++row.repeat <= crtc.scan_doubling)
        return;
    row.repeat = 0;
    if (++row.scan < crtc.maximum_scan_line)
        return;
    row.scan = 0;
    row.address += crtc.offset * (timing.interlaced ? 4 : 2);
}

void OTI087::draw_packed(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    unsigned const bytes = ramdac.bytes_per_pixel();
    // A packed mode counts the start address in units of 8 bytes and the pitch
    // in units of 16 bytes, without the VGA's word and doubleword modes. The
    // settings of the Oak's BIOS and XFree86's OAKAdjust show this
    // (second-sight-reference docs/06-video.md, "Packed-pixel mode and the
    // CRTC", and docs/15-oak-drawing.md, "Display features that cost no
    // drawing").
    packed_row.resize(clip.width() * bytes);
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const &row = rows[y];
        uint32_t const address = row.address * 8 + horizontal_pan(row) * bytes;
        packed_bytes_bounded(packed_row.data(), memory.data(), address + clip.left * bytes, packed_row.size());
        packed_colors(&surface.pixel(y, clip.left), packed_row.data(), clip.width(), ramdac, dac_colors);
    }
}

uint8_t OTI087::attribute_index(uint8_t index) const {
    index &= attribute.data[0x12] & 15;
    uint8_t palette = attribute.data[index];
    if (bit(attribute.data[0x10], 7))
        palette = (palette & 15) | ((attribute.data[0x14] & 3) << 4);
    return palette | (attribute.data[0x14] & 12) << 4;
}

template<bool Test>
void OTI087::draw_text(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    // Characters are in plane 0, attributes in plane 1 and the font in plane 2.
    unsigned const dots = char_dots();
    bool const fonts = bit(sequencer.data[4], 1);
    bool const font_select = fonts && sequencer.char_sel.A != sequencer.char_sel.B;
    bool const blink = bit(attribute.data[0x10], 3);
    bool const blink_off = bit(frames, 5);
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const &row = rows[y];
        unsigned const glyph_row = row.scan;
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned dx = x + pan;
            unsigned const character = dx / dots;
            uint32_t counter = row.address + crtc.byte_panning + (character >> count_shift());
            uint32_t cell = character_address(row, character);
            uint8_t ch = linear_byte(cell * 4);
            uint8_t attr = !Test ? linear_byte(cell * 4 + 1) : system_data ? *system_data : 0xff;
            unsigned bank = fonts ? (bit(attr, 3) ? sequencer.char_sel.A : sequencer.char_sel.B) : 0;
            uint32_t font = bank * 0x2000 + ch * 32 + (glyph_row & 31);
            uint8_t glyph = Test ? 0xff : linear_byte(font * 4 + 2);
            // An underline replaces the font's byte for one row of the
            // character. So blink and the ninth dot of line graphics apply to
            // it too (IBM pp. 2-72, 2-99). glyph_row is the line number minus
            // one, as is the value in the Underline Location register.
            if ((attr & 0x77) == 1 && glyph_row == crtc.underline_loc)
                glyph = 0xff;
            // Guess: without a new load, the font's shift register is empty. No
            // text mode of the firmware does this.
            if (characters_since_load(character))
                glyph = 0;
            bool cursor = crtc.cursor_enable && bit(frames, 4) && counter == crtc.cursor_addr + crtc.cursor_skew &&
                          glyph_row >= crtc.cursor_scan_start && glyph_row <= crtc.cursor_scan_end;
            uint32_t row_pixels[9];
            vga_raster_text_glyph_row(row_pixels, dots, glyph, ch, bit(attribute.data[0x10], 2),
                                      blink && blink_off && bit(attr, 7), cursor,
                                      attribute_colors[attr & (font_select ? 7 : 15)],
                                      attribute_colors[(attr >> 4) & (blink ? 7 : 15)]);
            for (unsigned column = dx % dots; column < dots && x <= clip.right; column++, x++)
                surface.pixel(y, x) = row_pixels[column];
        }
    }
}

// In a scan test, the Oak shows its data pins in place of the VRAM (OTI-087
// databook p. 33). SD15:8 supply the font or the pixels. They are open on this
// card. SD7:0 supply the text attributes: the last byte on the Z180's data bus
// (second-sight-reference docs/reference/oti087-registers.md, extended register
// $03).
//
// Guess: the open pins read as $FF. Only a test of the chip shows them.
void OTI087::draw_scan_test(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    if (!packed() && !gc.alpha_dis) {
        draw_text<true>(surface, clip);
        return;
    }
    uint32_t color;
    if (packed()) {
        const uint8_t pixels[4] = {0xff, 0xff, 0xff, 0xff};
        packed_colors(&color, pixels, 1, ramdac, dac_colors);
    } else if (gc.shift256 && bit(attribute.data[0x10], 6))
        color = dac_colors[255];
    else
        color = attribute_colors[15];
    surface.fill(color, clip);
}

// A character of nine dots still has only eight bits in each plane, and IBM
// defines the ninth dot only for text (p. 2-93).
//
// Guess: in graphics it has color index zero, because a shift register without
// more bits gives zeros. No mode of the firmware has nine dots in graphics.
template<bool Nine>
void OTI087::draw_planar(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    constexpr unsigned dots = Nine ? 9 : 8;
    std::array<uint32_t, 16> colors;
    std::copy_n(attribute_colors, colors.size(), colors.begin());
    // With monochrome attributes, other rules select the color. Apply them to
    // the 16 colors here, so that the loop below needs no test for each pixel.
    if (bit(attribute.data[0x10], 1))
        for (unsigned i = 0; i < colors.size(); ++i) {
            unsigned color = i & attribute.data[0x12] & 5;
            if (color == 4 && bit(attribute.data[0x10], 3) && bit(frames, 5))
                color = 0;
            colors[i] = attribute_colors[color];
        }
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const &row = rows[y];
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dx = x + pan;
            auto const [planes, later] = load(row, dx / dots);
            unsigned column = dx % dots;
            for (; column < 8 && x <= clip.right; ++column, ++x) {
                unsigned const shift = 7 - column;
                unsigned const color = bit(planes[0], shift) | (bit(planes[1], shift) << 1) |
                                       (bit(planes[2], shift) << 2) | (bit(planes[3], shift) << 3);
                surface.pixel(y, x) = colors[color >> later];
            }
            if (Nine && column == 8 && x <= clip.right)
                surface.pixel(y, x++) = colors[0];
        }
    }
}

// VGA 256-color modes. Their addresses come from the CRTC as in the other VGA
// modes, not as in the Oak's packed modes.
template<bool Nine>
void OTI087::draw_vga256(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    // Four planes give the four bytes of one address, with chain-4 on or off.
    // With attribute mode bit 6 set, each byte is one pixel of two dots, and
    // timing.width already counts these pixels.
    bool const eight_bit = bit(attribute.data[0x10], 6);
    unsigned const pixel_shift = eight_bit ? 0 : 1;
    unsigned const group_width = eight_bit ? 4 : 8;
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const &row = rows[y];
        unsigned const pan = horizontal_pan(row);
        if (Nine && eight_bit) {
            // A pixel is two dots that follow each other, so some pixels
            // contain the ninth dot of a character, which is zero.
            unsigned const dot = (clip.left + pan) * 2;
            unsigned character = dot / 9, column = dot % 9;
            uint8_t samples[9] = {};
            auto load_samples = [&] {
                auto const [pixels, later] = load(row, character);
                for (unsigned p = 0; p < 4; ++p) {
                    samples[p * 2] = pixels[p] >> 4 >> later;
                    samples[p * 2 + 1] = (pixels[p] & 15) >> later;
                }
            };
            auto next = [&] {
                unsigned const sample = samples[column];
                if (++column == 9) {
                    column = 0;
                    ++character;
                    load_samples();
                }
                return sample;
            };
            load_samples();
            for (int x = clip.left; x <= clip.right; ++x) {
                unsigned const high = next();
                surface.pixel(y, x) = dac_colors[(high << 4) | next()];
            }
            continue;
        }
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dot = x + pan;
            unsigned const character = Nine ? dot / 9 : dot >> (2 + pixel_shift);
            auto [pixels, later] = load(row, character);
            // A byte has two color indexes, so the shift applies to each half.
            for (uint8_t &pixel : pixels)
                pixel = (pixel >> later) & (15 >> later) * 17;
            // With attribute mode bit 6 clear, each dot shows four bits of a
            // byte (IBM p. 2-22), the high four bits first (82C450 p. 55).
            unsigned column = Nine ? dot % 9 : dot & (group_width - 1);
            if (eight_bit)
                for (; column < 4 && x <= clip.right; ++column, ++x)
                    surface.pixel(y, x) = dac_colors[pixels[column]];
            else {
                for (; column < 8 && x <= clip.right; ++column, ++x)
                    surface.pixel(y, x) = attribute_colors[(pixels[column >> 1] >> (column & 1 ? 0 : 4)) & 15];
                if (Nine && column == 8 && x <= clip.right)
                    surface.pixel(y, x++) = attribute_colors[0];
            }
        }
    }
}

uint8_t OTI087::pixel_index(int y, int x) const {
    int const skew = display_skew();
    if (x < skew || x >= skew + timing.width || y >= timing.height)
        return attribute.data[0x11];
    scan_row_t const &row = rows[y];
    unsigned const dot = x - skew + horizontal_pan(row);
    if (packed() || scan_test() || char_dots() == 8)
        return pixel_index(row, dot);
    // A 256-color mode with nine dots for a character, as in draw_vga256(): a
    // pixel is two dots, and the ninth dot is zero.
    auto const sample = [&](unsigned n) -> uint8_t {
        unsigned const column = n % 9;
        if (column == 8)
            return 0;
        auto const [pixels, later] = load(row, n / 9);
        uint8_t const pixel = pixels[column / 2];
        return (column & 1 ? pixel & 15 : pixel >> 4) >> later;
    };
    return (sample(dot * 2) << 4 | sample(dot * 2 + 1)) & (attribute.data[0x12] & 15) * 17;
}

// dot counts from the address of the row, so it includes the panning.
uint8_t OTI087::pixel_index(scan_row_t const &row, unsigned dot) const {
    unsigned const planes = attribute.data[0x12] & 15;
    if (scan_test())
        return packed() ? 255 : planes * 17;
    if (packed())
        return linear_byte(row.address * 8 + dot * ramdac.bytes_per_pixel());
    auto const [bytes, later] = load(row, dot / (gc.shift256 ? 4 : 8));
    if (gc.shift256)
        return (bytes[dot % 4] >> later) & (15 >> later & planes) * 17;
    unsigned color = 0;
    for (unsigned p = 0; p != 4; ++p)
        color |= bit(bytes[p], 7 - dot % 8) << p;
    return attribute_index(color >> later);
}

void OTI087::draw_cursor(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    uint8_t const control = ext[0x4c];
    if (!bit(control, 0) || ramdac.asleep())
        return;
    // Show the cursor only in 256-color modes, because the test program WHATVGA
    // tested it only there (second-sight-reference docs/06-video.md, "Hardware
    // cursor"). Its colors go through the palette and the pixel mask of the
    // Bt481.
    if (ramdac.bytes_per_pixel() != 1 ||
        !(packed() || (gc.alpha_dis && gc.shift256 && bit(attribute.data[0x10], 6))))
        return;
    if (bit(control, 3) && bit(frames, 2 + ((control >> 4) & 3)))
        return;
    unsigned const px = ext[0x44], py = ext[0x45];
    if (px > 63 || py > 63)
        return; // p45: presets end at 63, never wrap
    int const skew = display_skew();
    // Cursor positions count from the start of the display area (Oak p. 44).
    // Oak's Windows driver uses signed positions, and its Y is the row above
    // the cursor (STD8_HC.DRV file offsets $56AD-$56C6 and $5537-$557A), so
    // each Y gets one more here.
    //
    // Guess: each X is correct. Oak's driver never uses X = -14, and WHATVGA
    // uses only multiples of four, so the real chip probably draws the cursor
    // wrong at some X, but nobody tells where (second-sight-reference
    // docs/06-video.md, "Probably: some X positions draw wrongly").
    int const x0 = int(int16_t((ext[0x40] << 8) | ext[0x41])) + skew;
    int const yreg = int16_t((ext[0x42] << 8) | ext[0x43]);
    // Guess: in an interlaced mode, each row of the cursor shows in both
    // fields, so position and height are two times as large. Another chip of
    // that time with such a cursor does this, because its CRTC counts the lines
    // of a field (second-sight-reference docs/06-video.md, "Probably: twice as
    // tall in interlace").
    unsigned const field_shift = get_interlace_mode() ? 1 : 0;
    unsigned const fields = 1U << field_shift;
    int const y0 = (yreg + 1) * int(fields);
    // Cursor address registers count units of eight bytes. A row of 64 pixels
    // has eight bytes in each of the two planes (Oak databook pp. 44-46).
    uint32_t const address = ((ext[0x47] << 16) | (ext[0x48] << 8) | ext[0x49]) << 3;
    ss_video_rect_t area{x0, x0 + 63 - int(px), y0, y0 + (64 - int(py)) * int(fields) - 1};
    area = area.intersect(clip);
    area = area.intersect(surface.bounds());
    // Bit 1 lets the cursor go into the border, but never into the blanking
    // (Oak p. 46).
    if (!bit(control, 1))
        area = area.intersect({skew, skew + timing.width - 1, 0, timing.height - 1});
    uint32_t const color0 = dac_color(ext[0x4a]);
    uint32_t const color1 = dac_color(ext[0x4b]);
    for (int y = area.top; y <= area.bottom; ++y) {
        for (int x = area.left; x <= area.right; ++x) {
            if (blanked(x, y))
                continue;
            unsigned const sx = x - x0 + px, sy = (unsigned(y - y0) >> field_shift) + py;
            // In each row, the first eight bytes are plane A and the next eight
            // plane B, as Oak's Windows driver writes them (STD8_HC.DRV offsets
            // $53D2-$541B and $87A9-$87E7; second-sight-reference
            // docs/06-video.md, "Hardware cursor"). Bit 2 of the control
            // register selects which bit of a byte is the first pixel (Oak
            // databook p. 46).
            uint8_t const a = linear_byte(address + sy * 16 + sx / 8);
            uint8_t const b = linear_byte(address + sy * 16 + 8 + sx / 8);
            unsigned const lane = bit(control, 2) ? 7 - (sx & 7) : (sx & 7);
            switch (cursor_codes[(bit(a, lane) << 1) | bit(b, lane)]) {
                case CursorOp::color0:
                    surface.pixel(y, x) = color0;
                    break;
                case CursorOp::color1:
                    surface.pixel(y, x) = color1;
                    break;
                case CursorOp::transparent:
                    break;
                case CursorOp::invert: {
                    // Palette indexes go from the Oak to the Bt481 (Oak p. 21),
                    // so the Oak inverts the index before the Bt481 applies its
                    // pixel mask and its palette (second-sight-reference
                    // docs/06-video.md, "Hardware cursor"). Read the index from
                    // the VRAM: the drawn color doesn't give it, because two
                    // indexes can have the same color.
                    surface.pixel(y, x) = dac_color(pixel_index(y, x) ^ 255);
                    break;
                }
            }
        }
    }
}

void OTI087::render(ss_video_buffer_t surface, ss_video_rect_t clip) {
    render_colors_valid = false;
    update_rows();
    render_part(surface, clip);
}

void OTI087::render_part(ss_video_buffer_t surface, ss_video_rect_t clip) {
    auto bounds = clip.intersect(surface.bounds());
    if (bounds.empty())
        return;
    // While the attribute controller is off, the FIFO still reads the VRAM, so
    // indexes are needed.
    if (!enabled() || !sequencer_shows() || !(draw_indexes || (attribute.index & 0x20))) {
        surface.fill(0xff000000, bounds);
        return;
    }
    prepare_render_colors();
    unsigned const dots = char_dots();
    int const skew = display_skew();
    auto active = bounds.intersect({skew, timing.width + skew - 1, 0, timing.height - 1});
    bool const overscan = active.width() != bounds.width() || active.height() != bounds.height();
    if (overscan)
        surface.fill(0xff000000, bounds);
    if (!active.empty()) {
        ss_video_buffer_t target{surface.pixels + skew, surface.width - skew, surface.height, surface.pitch};
        ss_video_rect_t area{active.left - skew, active.right - skew, active.top, active.bottom};
        if (scan_test())
            draw_scan_test(target, area);
        else if (packed())
            draw_packed(target, area);
        else if (!gc.alpha_dis)
            draw_text<false>(target, area);
        else if (gc.shift256)
            dots == 9 ? draw_vga256<true>(target, area) : draw_vga256<false>(target, area);
        else if (!gc.shift_reg)
            dots == 9 ? draw_planar<true>(target, area) : draw_planar<false>(target, area);
        else
            dots == 9 ? draw_cga<true>(target, area) : draw_cga<false>(target, area);
    }
    if (overscan)
        for (int y = bounds.top; y <= bounds.bottom; y++)
            for (int x = bounds.left; x <= bounds.right; x++)
                if (!active.contains(x, y) && !blanked(x, y))
                    surface.pixel(y, x) = draw_indexes ? uint32_t(OVERSCAN_INDEX) : border_color().value;
    // Blanking can start inside the picture. Fill it as a range, which needs no
    // test for each pixel.
    int const hb_start = horizontal_blank_first() * dots * horizontal_multiplier() / pixel_divisor();
    int const hb_end = hb_start + horizontal_blank_length() * dots * horizontal_multiplier() / pixel_divisor();
    for (int y = bounds.top; y <= bounds.bottom; ++y) {
        // blanked(0, y) would also be true when only column 0 is in the
        // horizontal blanking.
        unsigned const line = y / ((get_interlace_mode() ? 2 : 1) * vertical_divisor());
        unsigned const vt = crtc.vert_total + 2;
        if ((line + vt - vertical_blank_first() % vt) % vt < vertical_blank_length())
            surface.fill(0xff000000, {bounds.left, bounds.right, y, y});
        else {
            surface.fill(0xff000000, ss_video_rect_t{hb_start, hb_end - 1, y, y}.intersect(bounds));
            if (hb_end > timing.total_width)
                surface.fill(0xff000000, ss_video_rect_t{0, hb_end - timing.total_width - 1, y, y}.intersect(bounds));
        }
    }
    draw_cursor(surface, bounds);
}

bool OTI087::finish_packed() {
    unsigned const bytes = ramdac.bytes_per_pixel();
    if (!packed() || scan_test() || bytes == 4 || !enabled() || !sequencer_shows() || !(attribute.index & 0x20) ||
        crtc.disp_enable_skew || (ext[0x4c] & 1) || blank_in_picture)
        return false;
    int const width = timing.width, height = timing.height;
    unsigned const row_bytes = width * bytes;
    packed_source.resize(size_t(row_bytes) * height);
    packed_valid.resize(height);
    // After a change of the color format, the palette or the sleep state, a row
    // with the same bytes looks different.
    prepare_render_colors();
    if (packed_command != ramdac.command_r() || packed_asleep != ramdac.asleep() ||
        packed_palette != render_dac_colors)
        std::fill(packed_valid.begin(), packed_valid.end(), 0);
    packed_command = ramdac.command_r();
    packed_asleep = ramdac.asleep();
    packed_palette = render_dac_colors;
    if (int const part = drawn % width)
        draw_to(drawn - part + width, drawn - part + width);
    update_rows();
    packed_row.resize(row_bytes);
    for (int number = 0; number < height; ++number) {
        int const y = picture_row(number);
        uint32_t *const pixels = frame_pixels.data() + y * width;
        if (number < drawn / width) {
            uint32_t const *const source = beam_pixels.data() + y * width;
            if (!std::memcmp(pixels, source, width * sizeof(uint32_t)))
                continue;
            std::memcpy(pixels, source, width * sizeof(uint32_t));
            packed_valid[y] = 0;
        } else {
            // Comparing the shown bytes also finds a page flip or a new pitch.
            uint32_t const address = rows[y].address * 8 + horizontal_pan(rows[y]) * bytes;
            packed_bytes_bounded(packed_row.data(), memory.data(), address, row_bytes);
            uint8_t *const source = packed_source.data() + y * row_bytes;
            if (packed_valid[y] && !std::memcmp(source, packed_row.data(), row_bytes))
                continue;
            std::memcpy(source, packed_row.data(), row_bytes);
            packed_colors(pixels, packed_row.data(), width, ramdac, render_dac_colors.data());
            packed_valid[y] = 1;
        }
        present_rows(y, y);
    }
    return true;
}

ss_video_frame_t OTI087::display_state() const {
    ss_video_frame_t state{};
    state.mode = packed()        ? ss_video_mode_t::Packed
                 : !gc.alpha_dis ? ss_video_mode_t::Text
                 : gc.shift256   ? ss_video_mode_t::VGA256
                 : gc.shift_reg  ? ss_video_mode_t::CGA
                                 : ss_video_mode_t::Planar;
    state.width = timing.width;
    state.height = timing.height;
    state.pitch = packed() ? crtc.offset * 16 : offset();
    state.start = crtc.start_addr * (packed() ? 8 : 1);
    state.depth = packed() ? ramdac.bytes_per_pixel() * 8 : gc.shift256 ? 8 : 4;
    if (packed() && (ramdac.command_r() & 0xd0) == 0x80)
        state.depth = 15;
    for (unsigned i = 0; i < 256; i++) {
        VideoColor color = ramdac.pixel_select(i);
        state.palette[i][0] = color.r();
        state.palette[i][1] = color.g();
        state.palette[i][2] = color.b();
    }
    return state;
}

template<bool Nine>
void OTI087::draw_cga(ss_video_buffer_t &surface, const ss_video_rect_t &clip) {
    constexpr unsigned dots = Nine ? 9 : 8;
    // Planes 0 and 1 have the low two bits of the colors, and planes 2 and 3
    // the high two: planes 0 and 2 for the first four pixels, planes 1 and 3
    // for the next four (IBM p. 2-84).
    for (int y = clip.top; y <= clip.bottom; y++) {
        auto const &row = rows[y];
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dx = x + pan;
            auto const [planes, later] = load(row, dx / dots);
            unsigned column = dx % dots;
            for (; column < 8 && x <= clip.right; ++column, ++x) {
                unsigned const plane = column >> 2;
                unsigned const shift = 6 - (column & 3) * 2;
                unsigned const color = ((planes[plane] >> shift) & 3) | (((planes[plane + 2] >> shift) & 3) << 2);
                surface.pixel(y, x) = attribute_colors[color >> later];
            }
            if (Nine && column == 8 && x <= clip.right)
                surface.pixel(y, x++) = attribute_colors[0];
        }
    }
}
