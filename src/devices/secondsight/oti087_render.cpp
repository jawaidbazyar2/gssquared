/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Nathan Woods, Peter Trauner, Angelo Salese.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Makes the picture from the video RAM of the Oak OTI-087X: text, planar, VGA
 *   256-color, CGA and Oak packed modes, and the hardware cursor. Output is
 *   opaque ARGB8888.
 *
 *   If a program changes registers during the frame, the renderer draws each
 *   part of the picture with the registers that it had.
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

OTI087::display_registers_t OTI087::display_registers() const {
    display_registers_t state{sequencer, crtc, gc, attribute, {}, ramdac, setup, enable,
                              uint8_t(scan_test() && system_data ? *system_data : 0xff)};
    std::copy(std::begin(ext), std::end(ext), state.ext.begin());
    return state;
}

// Use saved registers to draw a part of the picture. Callers must put the
// chip's own registers back.
void OTI087::display_registers(const display_registers_t &state) {
    sequencer = state.sequencer;
    crtc = state.crtc;
    gc = state.gc;
    attribute = state.attribute;
    std::copy(state.ext.begin(), state.ext.end(), std::begin(ext));
    ramdac = state.dac;
    setup = state.setup;
    enable = state.enable;
    test_data = state.test_data;
    rendering_snapshot = true;
    packed_scanout = packed() && !scan_test();
    // A saved palette can be a different one.
    render_colors_valid = false;
}

// A palette write comes here only with its last component, which changes the
// color (Bt481::display_write()).
void OTI087::record_display_change() {
    int const position = vpos() * timing.total_width + hpos();
    // At the start of the frame there is no picture before the beam. Of more
    // than one write at the same position, only the registers before the first
    // one drew anything.
    if (position <= 0 || (!display_changes.empty() && position <= display_changes.back().position))
        return;
    display_changes.push_back({position, display_registers()});
}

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

unsigned OTI087::serializer_load_shift() const {
    // How many characters the serializer shows from one load: 1, 2 or 4. SH4
    // has priority (IBM Type 1, pp. 2-11, 2-49, 2-50). No Oak source says which
    // IBM type the chip follows, or what it shows for the characters without a
    // load. Its planar and word modes agree better with Type 1 than with the
    // XGA's exception (Type 2, Extended Graphics). This model loads 1, 2 or 4
    // bytes that follow each other in each plane and shows them one after the
    // other. Packed modes don't use this.
    return bit(sequencer.data[1], 4) ? 2 : bit(sequencer.data[1], 2) ? 1 : 0;
}

// Address of the byte for a character: the address of its load, and the place
// of the character in that load. count_shift: the address counter goes on only
// every 1, 2 or 4 characters.
uint32_t OTI087::serializer_address(const scan_row_t &row, unsigned character,
                                  unsigned count_shift, unsigned load_shift) const {
    unsigned const lane_mask = (1U << load_shift) - 1;
    uint32_t const counter = row.address + crtc.byte_panning + ((character & ~lane_mask) >> count_shift);
    // Apply the mask two times: the place in the load can carry into the bits
    // that sequencer_write() switches off.
    return (display_address(counter, row.scan) + (character & lane_mask)) & sequencer.address_mask;
}

void OTI087::prepare_render_colors() {
    if (render_colors_valid)
        return;
    for (unsigned i = 0; i < render_dac_colors.size(); ++i)
        render_dac_colors[i] = ramdac.pixel_select(i);
    for (unsigned i = 0; i < render_attribute_colors.size(); ++i)
        render_attribute_colors[i] = attribute_color(i);
    render_colors_valid = true;
}

// One panning step is a different distance in nine-dot text and in 256-color
// modes (IBM p. 2-95).
unsigned OTI087::horizontal_pan(const scan_row_t &row) const {
    if (row.split && bit(attribute.data[0x10], 5))
        return 0;
    // Packed modes use IBM's rule for eight dots: one pixel for each step. No
    // Oak document states it, and the Oak's BIOS programs zero there
    // (second-sight-reference docs/15-oak-drawing.md, "Horizontal pixel
    // panning").
    if (packed())
        return row.pan & 7;
    if (!gc.alpha_dis && !bit(sequencer.data[1], 0))
        return row.pan == 8 ? 0 : (row.pan & 7) + 1;
    if (gc.shift256 && bit(attribute.data[0x10], 6))
        return (row.pan & 6) >> 1;
    return row.pan & 7;
}

// If the registers stay the same in the whole frame, the row follows from y. If
// they change, render_changes() counts the rows and supplies the current one.
OTI087::scan_row_t OTI087::scan_row(unsigned y) const {
    if (render_row)
        return *render_row;
    unsigned const fields = get_interlace_mode() ? 2 : 1;
    unsigned const line = y / fields;
    unsigned const split_line = (crtc.line_compare + 1) * vertical_divisor();
    bool const split = line >= split_line;
    unsigned const scan_repeat = crtc.scan_doubling + 1;
    unsigned const scan = (split ? line - split_line : line) / scan_repeat +
                          (split ? 0 : crtc.preset_row_scan);
    unsigned const rows = scan / crtc.maximum_scan_line;
    // In both fields the address starts at zero at the split. Only above it
    // does the odd field start one row later.
    return {(split ? 0 : crtc.start_addr) + (rows * fields + (split ? 0 : y % fields)) * crtc.offset * 2,
            scan % crtc.maximum_scan_line, (split ? line - split_line : line) % scan_repeat, split,
            attribute.pel_shift};
}

// At the end of a character row the CRTC adds the pitch, with the value that
// the pitch register has then (IBM pp. 2-71, 2-103). A change during the frame
// thus moves only the rows below it.
void OTI087::next_scan_row(scan_row_t &row, unsigned field_line) const {
    if ((field_line + 1) % vertical_divisor() == 0 && field_line / vertical_divisor() == crtc.line_compare) {
        row = {0, 0, 0, true, row.pan};
        return;
    }
    if (++row.repeat <= crtc.scan_doubling)
        return;
    row.repeat = 0;
    if (++row.scan < crtc.maximum_scan_line)
        return;
    row.scan = 0;
    row.address += crtc.offset * (get_interlace_mode() ? 4 : 2);
}

// Row state goes on from one part to the next, so a new pitch and a new palette
// in the same row both show at the right place.
void OTI087::render_changes(ss_video_buffer_t surface) {
    auto live = display_registers();
    unsigned change = 0;
    display_registers(display_changes.front().registers);
    unsigned const fields = get_interlace_mode() ? 2 : 1;
    unsigned const total = timing.total_height / fields;
    scan_row_t row = scan_row(0);
    for (unsigned beam_y = 0; beam_y < unsigned(timing.total_height); ++beam_y) {
        unsigned const field_line = beam_y % total;
        unsigned const y = field_line * fields + beam_y / total;
        int x = 0;
        // Apply the changes up to the first pixel of this row. Its address was
        // calculated when the row above it ended, so a new pitch doesn't move
        // this row.
        while (change < display_changes.size() &&
               display_changes[change].position <= int(beam_y) * timing.total_width) {
            ++change;
            display_registers(change < display_changes.size() ? display_changes[change].registers : live);
        }
        if (!field_line)
            row = {crtc.start_addr + (beam_y / total) * crtc.offset * 2, crtc.preset_row_scan, 0, false, 0};
        row.pan = attribute.pel_shift;
        render_row = &row;
        while (x < timing.total_width) {
            int end = timing.total_width;
            if (change < display_changes.size())
                end = std::min(end, display_changes[change].position - int(beam_y) * timing.total_width);
            if (end > x && y < unsigned(surface.height) && x < surface.width)
                render(surface, {x, std::min(end, surface.width) - 1, int(y), int(y)});
            x = std::max(x, end);
            if (x == timing.total_width)
                break;
            if (change < display_changes.size() &&
                display_changes[change].position <= int(beam_y) * timing.total_width + x) {
                ++change;
                display_registers(change < display_changes.size() ? display_changes[change].registers : live);
            }
        }
        next_scan_row(row, field_line);
    }
    render_row = nullptr;
    display_registers(live);
    rendering_snapshot = false;
}

void OTI087::draw_packed(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    unsigned const bytes = ramdac.bytes_per_pixel();
    // A packed mode counts the start address in units of 8 bytes and the pitch
    // in units of 16 bytes, without the VGA's word and doubleword modes. These
    // units are inferred from the settings of the Oak's BIOS and from XFree86
    // OAKAdjust (second-sight-reference docs/06-video.md, "Packed-pixel mode
    // and the CRTC", and docs/15-oak-drawing.md, "Display features that cost no
    // drawing").
    packed_row.resize(clip.width() * bytes);
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const row = scan_row(y);
        uint32_t const address = row.address * 8 + horizontal_pan(row) * bytes;
        packed_bytes_bounded(packed_row.data(), memory.data(), address + clip.left * bytes, packed_row.size());
        packed_colors(&surface.pixel(y, clip.left), packed_row.data(), clip.width(), ramdac, render_dac_colors.data());
    }
}

VideoColor OTI087::attribute_color(uint8_t index) const {
    index &= attribute.data[0x12] & 15;
    uint8_t palette = attribute.data[index];
    if (bit(attribute.data[0x10], 7))
        palette = (palette & 15) | ((attribute.data[0x14] & 3) << 4);
    palette |= (attribute.data[0x14] & 12) << 4;
    return ramdac.pixel_select(palette);
}

template<bool Test>
void OTI087::draw_text(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    // Characters are in plane 0, attributes in plane 1 and the font in plane 2.
    unsigned const dots = char_dots();
    unsigned const count_shift = serializer_count_shift();
    unsigned const load_shift = serializer_load_shift();
    bool const fonts = bit(sequencer.data[4], 1);
    bool const font_select = fonts && sequencer.char_sel.A != sequencer.char_sel.B;
    bool const blink = bit(attribute.data[0x10], 3);
    bool const blink_off = bit(frames, 5);
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const row = scan_row(y);
        unsigned const glyph_row = row.scan;
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned dx = x + pan;
            unsigned const character = dx / dots;
            uint32_t counter = row.address + crtc.byte_panning + (character >> count_shift);
            uint32_t cell = serializer_address(row, character, count_shift, load_shift);
            uint8_t ch = linear_byte(cell * 4), attr = Test ? test_data : linear_byte(cell * 4 + 1);
            unsigned bank = fonts ? (bit(attr, 3) ? sequencer.char_sel.A : sequencer.char_sel.B) : 0;
            uint32_t font = bank * 0x2000 + ch * 32 + (glyph_row & 31);
            uint8_t glyph = Test ? 0xff : linear_byte(font * 4 + 2);
            // An underline replaces the font's byte for one row of the
            // character. So blink and the ninth dot of line graphics apply to
            // it too (IBM pp. 2-72, 2-99). glyph_row is the line number minus
            // one, as is the value in the Underline Location register.
            if ((attr & 0x77) == 1 && glyph_row == crtc.underline_loc)
                glyph = 0xff;
            bool cursor = crtc.cursor_enable && bit(frames, 4) && counter == crtc.cursor_addr + crtc.cursor_skew &&
                          glyph_row >= crtc.cursor_scan_start && glyph_row <= crtc.cursor_scan_end;
            uint32_t row_pixels[9];
            vga_raster_text_glyph_row(row_pixels, dots, glyph, ch, bit(attribute.data[0x10], 2),
                                      blink && blink_off && bit(attr, 7), cursor, render_attribute_colors[attr & (font_select ? 7 : 15)],
                                      render_attribute_colors[(attr >> 4) & (blink ? 7 : 15)]);
            for (unsigned column = dx % dots; column < dots && x <= clip.right; column++, x++)
                surface.pixel(y, x) = row_pixels[column];
        }
    }
}

// In a scan test, the Oak shows its data pins in place of the VRAM (OTI-087
// databook p. 33). SD15:8 supply the font or the pixels. They are open on this
// card, and this model reads them as $FF. SD7:0 supply the text attributes: the
// last byte on the Z180's data bus (second-sight-reference
// docs/reference/oti087-registers.md, extended register $03).
void OTI087::draw_scan_test(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    // For a part of the picture with saved registers, test_data already has the
    // byte that was saved with them.
    if (!rendering_snapshot)
        test_data = system_data ? *system_data : 0xff;
    if (!packed() && !gc.alpha_dis) {
        draw_text<true>(surface, clip);
        return;
    }
    uint32_t color;
    if (packed()) {
        const uint8_t pixels[4] = {0xff, 0xff, 0xff, 0xff};
        packed_colors(&color, pixels, 1, ramdac, render_dac_colors.data());
    } else if (gc.shift256 && bit(attribute.data[0x10], 6))
        color = render_dac_colors[(attribute.data[0x12] & 15) * 17];
    else
        color = render_attribute_colors[15];
    surface.fill(color, clip);
}

// A character of nine dots still has only eight bits in each plane. IBM defines
// the ninth dot only for text (p. 2-93); here it gets color index zero, which
// is this model's choice.
template<bool Nine>
void OTI087::draw_planar(ss_video_buffer_t &surface, ss_video_rect_t const &clip) {
    constexpr unsigned dots = Nine ? 9 : 8;
    unsigned const count_shift = serializer_count_shift();
    unsigned const load_shift = serializer_load_shift();
    auto colors = render_attribute_colors;
    // With monochrome attributes, other rules select the color. Apply them to
    // the 16 colors here, so that the loop below needs no test for each pixel.
    if (bit(attribute.data[0x10], 1))
        for (unsigned i = 0; i < colors.size(); ++i) {
            unsigned color = i & attribute.data[0x12] & 5;
            if (color == 4 && bit(attribute.data[0x10], 3) && bit(frames, 5))
                color = 0;
            colors[i] = render_attribute_colors[color];
        }
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const row = scan_row(y);
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dx = x + pan;
            uint32_t const address = serializer_address(row, dx / dots, count_shift, load_shift) * 4;
            uint8_t planes[4];
            for (unsigned p = 0; p != 4; ++p)
                planes[p] = linear_byte(address + p);
            unsigned column = dx % dots;
            for (; column < 8 && x <= clip.right; ++column, ++x) {
                unsigned const shift = 7 - column;
                unsigned const color = bit(planes[0], shift) | (bit(planes[1], shift) << 1) |
                                       (bit(planes[2], shift) << 2) | (bit(planes[3], shift) << 3);
                surface.pixel(y, x) = colors[color];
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
    unsigned const count_shift = serializer_count_shift();
    unsigned const load_shift = serializer_load_shift();
    unsigned const pixel_shift = eight_bit ? 0 : 1;
    unsigned const group_width = eight_bit ? 4 : 8;
    unsigned const plane_mask = (attribute.data[0x12] & 15) * 17;
    for (int y = clip.top; y <= clip.bottom; ++y) {
        auto const row = scan_row(y);
        unsigned const pan = horizontal_pan(row);
        if (Nine && eight_bit) {
            // A pixel is two dots that follow each other, so some pixels
            // contain the ninth dot of a character, which is zero.
            unsigned const dot = (clip.left + pan) * 2;
            unsigned character = dot / 9, column = dot % 9;
            uint8_t samples[9] = {};
            auto load = [&] {
                uint32_t const address = serializer_address(row, character, count_shift, load_shift) * 4;
                for (unsigned p = 0; p < 4; ++p) {
                    uint8_t const pixel = linear_byte(address + p);
                    samples[p * 2] = pixel >> 4;
                    samples[p * 2 + 1] = pixel & 15;
                }
            };
            auto next = [&] {
                unsigned const sample = samples[column];
                if (++column == 9) {
                    column = 0;
                    ++character;
                    load();
                }
                return sample;
            };
            load();
            for (int x = clip.left; x <= clip.right; ++x) {
                unsigned const high = next();
                surface.pixel(y, x) = render_dac_colors[((high << 4) | next()) & plane_mask];
            }
            continue;
        }
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dot = x + pan;
            unsigned const character = Nine ? dot / 9 : dot >> (2 + pixel_shift);
            uint32_t const address = serializer_address(row, character, count_shift, load_shift) * 4;
            uint8_t pixels[4];
            for (unsigned p = 0; p < 4; ++p)
                pixels[p] = linear_byte(address + p) & plane_mask;
            // With attribute mode bit 6 clear, each dot shows four bits of a
            // byte (IBM p. 2-22). Low four bits first is this model's choice:
            // IBM's own 256-color mode always sets attribute mode bit 6 (p.
            // 2-92).
            unsigned column = Nine ? dot % 9 : dot & (group_width - 1);
            if (eight_bit)
                for (; column < 4 && x <= clip.right; ++column, ++x)
                    surface.pixel(y, x) = render_dac_colors[pixels[column]];
            else {
                for (; column < 8 && x <= clip.right; ++column, ++x)
                    surface.pixel(y, x) = render_attribute_colors[(pixels[column >> 1] >> ((column & 1) * 4)) & 15];
                if (Nine && column == 8 && x <= clip.right)
                    surface.pixel(y, x++) = render_attribute_colors[0];
            }
        }
    }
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
    unsigned const skew = crtc.disp_enable_skew * char_dots() * horizontal_multiplier() / pixel_divisor();
    // Cursor positions count from the start of the display area (Oak p. 44).
    // Oak's Windows driver uses signed positions, and its Y is the row above
    // the cursor (STD8_HC.DRV file offsets $56AD-$56C6 and $5537-$557A), so
    // this model adds one to each Y. WHATVGA rounds X to a multiple of four and
    // reports wrong positions, and the driver avoids X = -14, but no document
    // lists the wrong positions. This model draws the cursor at each X as it is
    // programmed (second-sight-reference docs/06-video.md, "How Oak's driver
    // positions it").
    int const x0 = int(int16_t((ext[0x40] << 8) | ext[0x41])) + int(skew);
    int const yreg = int16_t((ext[0x42] << 8) | ext[0x43]);
    // In an interlaced mode the chip probably counts the lines of a field, so
    // each row of the cursor shows in both fields (second-sight-reference
    // docs/06-video.md, "Probably: twice as tall in interlace"). Position and
    // height are then two times as large.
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
        area = area.intersect({int(skew), int(skew) + timing.width - 1, 0, timing.height - 1});
    uint32_t const color0 = render_dac_colors[ext[0x4a]];
    uint32_t const color1 = render_dac_colors[ext[0x4b]];
    scan_row_t row;
    unsigned pan = 0;
    int inverted_row = -1;
    for (int y = area.top; y <= area.bottom; ++y) {
        for (int x = area.left; x <= area.right; ++x) {
            if (blanked(x, y))
                continue;
            unsigned const sx = x - x0 + px, sy = (unsigned(y - y0) >> field_shift) + py;
            // In each row, the first eight bytes are plane A and the next eight
            // plane B, as Oak's Windows driver writes them (STD8_HC.DRV offsets
            // $53D2-$541B and $87A9-$87E7; second-sight-reference
            // docs/06-video.md, "Hardware cursor"). Bit 2 of the control
            // register probably changes only the order of the pixels in each
            // byte (Oak databook p. 46).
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
                    unsigned index = attribute.data[0x11];
                    if (x >= int(skew) && x < int(skew) + timing.width && y < timing.height) {
                        // Find the row and its pan only here, because few lines
                        // have an inverted pixel.
                        if (inverted_row != y) {
                            row = scan_row(y);
                            pan = horizontal_pan(row);
                            inverted_row = y;
                        }
                        unsigned const dot = x - skew + pan;
                        if (scan_test())
                            index = packed() ? 255 : (attribute.data[0x12] & 15) * 17;
                        else if (packed())
                            index = linear_byte(row.address * 8 + dot);
                        else {
                            unsigned const count_shift = serializer_count_shift();
                            unsigned const load_shift = serializer_load_shift();
                            unsigned const plane_mask = (attribute.data[0x12] & 15) * 17;
                            index = linear_byte(serializer_address(row, dot >> 2, count_shift, load_shift) * 4 +
                                                (dot & 3)) & plane_mask;
                        }
                    }
                    surface.pixel(y, x) = render_dac_colors[index ^ 255];
                    break;
                }
            }
        }
    }
}

void OTI087::render(ss_video_buffer_t surface, ss_video_rect_t clip) {
    auto bounds = clip.intersect(surface.bounds());
    if (bounds.empty())
        return;
    if (!enabled() || (sequencer.data[0] & 3) != 3 || (sequencer.data[1] & 0x20) || !(attribute.index & 0x20)) {
        surface.fill(0xff000000, bounds);
        return;
    }
    if (!render_row)
        render_colors_valid = false;
    prepare_render_colors();
    unsigned const dots = char_dots();
    int const skew = crtc.disp_enable_skew * dots * horizontal_multiplier() / pixel_divisor();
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
                    surface.pixel(y, x) = ramdac.pixel_select(attribute.data[0x11]);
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

bool OTI087::render_packed_frame(ss_video_buffer_t surface) {
    unsigned const bytes = ramdac.bytes_per_pixel();
    bool const active_changes = !display_changes.empty() &&
        (get_interlace_mode() || display_changes.front().position < timing.height * timing.total_width);
    if (active_changes || !packed_scanout || bytes == 4 || !enabled() || (sequencer.data[0] & 3) != 3 || (sequencer.data[1] & 0x20) ||
        !(attribute.index & 0x20) || crtc.disp_enable_skew || (ext[0x4c] & 1) || surface.width != timing.width ||
        surface.height != timing.height || surface.width <= 0 || surface.height <= 0)
        return false;
    // This path draws no blanking, so there must be none inside the picture.
    if (horizontal_blank_first() <= crtc.horz_disp_end || vertical_blank_first() <= crtc.vert_disp_end ||
        horizontal_blank_first() + horizontal_blank_length() > crtc.horz_total + 5u ||
        vertical_blank_first() + vertical_blank_length() > crtc.vert_total + 2u)
        return false;
    // This path needs the start addresses in the order of their lines, the
    // first one at line zero.
    if (!starts.empty()) {
        if (starts.front().line != 0)
            return false;
        for (unsigned i = 1; i < starts.size(); ++i)
            if (starts[i].line <= starts[i - 1].line)
                return false;
    }
    std::array<uint32_t, 256> palette{};
    if (bytes == 1)
        for (unsigned i = 0; i < palette.size(); ++i)
            palette[i] = ramdac.pixel_select(i);
    // After a change of the size, the color format, the palette or the sleep
    // state, a row with the same bytes looks different.
    bool const width_changed = packed_width != surface.width;
    bool const redraw = !packed_valid || width_changed || packed_height != surface.height ||
                        packed_command != ramdac.command_r() || packed_asleep != ramdac.asleep() ||
                        packed_palette != palette;
    packed_width = surface.width;
    packed_height = surface.height;
    packed_command = ramdac.command_r();
    packed_asleep = ramdac.asleep();
    packed_palette = palette;
    unsigned const row_bytes = surface.width * bytes;
    packed_row.resize(row_bytes);
    packed_source.resize(row_bytes * surface.height);
    frame_pixels.resize(surface.width * surface.height);
    std::array<uint32_t, 10> const address_state = {
        unsigned(surface.height), starts.empty() ? crtc.start_addr : starts.front().address,
        crtc.offset, crtc.maximum_scan_line, crtc.scan_doubling, crtc.preset_row_scan,
        crtc.line_compare, unsigned(get_interlace_mode()), vertical_divisor(),
        attribute.pel_shift | (unsigned(attribute.data[0x10] & 0x20) << 8) | (bytes << 16)};
    bool const address_changes = starts.size() > 1 && starts[1].line < surface.height;
    // A new width can put the end of a row outside the VRAM, also when the row
    // addresses stay the same.
    if (!packed_addresses_valid || width_changed || address_changes || packed_address_state != address_state) {
        packed_addresses.resize(surface.height);
        packed_rows_in_memory = true;
        unsigned const fields = get_interlace_mode() ? 2 : 1;
        for (unsigned field = 0; field < fields; ++field) {
            unsigned change = 0, field_line = 0;
            auto row = scan_row(field);
            for (unsigned y = field; y < unsigned(surface.height); y += fields) {
                while (change + 1 < starts.size() && unsigned(starts[change + 1].line) <= y)
                    ++change;
                uint32_t address = row.address;
                if (!row.split && !starts.empty())
                    address += starts[change].address - crtc.start_addr;
                packed_addresses[y] = address * 8 + horizontal_pan(row) * bytes;
                if (packed_addresses[y] >= VRAM_SIZE || row_bytes > VRAM_SIZE - packed_addresses[y])
                    packed_rows_in_memory = false;
                next_scan_row(row, field_line++);
            }
        }
        packed_address_state = address_state;
        // Addresses with a change of the start address in them are correct for
        // this frame only.
        packed_addresses_valid = !address_changes;
    }
    // Part of a row is outside the VRAM, which only the general renderer can
    // draw.
    if (!packed_rows_in_memory)
        return false;
    for (int y = 0; y < surface.height; ++y) {
        packed_bytes(packed_row.data(), memory.data(), packed_addresses[y], row_bytes);
        uint8_t *previous = packed_source.data() + y * row_bytes;
        uint32_t *pixels = frame_pixels.data() + y * surface.width;
        // Comparing the shown bytes also finds a page flip or a new pitch, and
        // a VRAM write doesn't have to set a flag.
        if (redraw || std::memcmp(previous, packed_row.data(), row_bytes)) {
            std::memcpy(previous, packed_row.data(), row_bytes);
            packed_colors(pixels, packed_row.data(), surface.width, ramdac, palette.data());
            if (present_bottom < present_top)
                present_top = y;
            else
                present_top = std::min(present_top, y);
            present_bottom = std::max(present_bottom, y);
        }
        if (&surface.pixel(y, 0) != pixels)
            std::memcpy(&surface.pixel(y, 0), pixels, surface.width * sizeof(uint32_t));
    }
    packed_valid = true;
    return true;
}

// Drawing must not change what the Z180 reads from the chip, so each path puts
// the chip's own registers back.
void OTI087::render_frame(ss_video_buffer_t surface) {
    // A program usually changes the start address after the last displayed
    // line. In that case the complete picture has the registers from before the
    // change, and the fast path for packed modes can draw it.
    if (!display_changes.empty() && !get_interlace_mode() && surface.width == timing.width &&
        surface.height == timing.height && display_changes.front().position >= timing.height * timing.total_width) {
        auto live = display_registers();
        display_registers(display_changes.front().registers);
        if (!render_packed_frame(surface)) {
            packed_valid = false;
            present_top = 0;
            present_bottom = surface.height - 1;
            render(surface, surface.bounds());
        }
        display_registers(live);
        rendering_snapshot = false;
        return;
    }
    if (render_packed_frame(surface))
        return;
    packed_valid = false;
    present_top = 0;
    present_bottom = surface.height - 1;
    if (!display_changes.empty()) {
        render_changes(surface);
        return;
    }
    uint32_t address = crtc.start_addr;
    if (starts.empty())
        render(surface, surface.bounds());
    for (unsigned i = 0; i < starts.size(); i++) {
        int end = i + 1 < starts.size() ? starts[i + 1].line - 1 : surface.height - 1;
        crtc.start_addr = starts[i].address;
        if (end >= starts[i].line)
            render(surface, {0, surface.width - 1, starts[i].line, end});
    }
    crtc.start_addr = address;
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
    unsigned const count_shift = serializer_count_shift();
    unsigned const load_shift = serializer_load_shift();
    for (int y = clip.top; y <= clip.bottom; y++) {
        auto const row = scan_row(y);
        unsigned const pan = horizontal_pan(row);
        for (int x = clip.left; x <= clip.right;) {
            unsigned const dx = x + pan;
            uint32_t const address = serializer_address(row, dx / dots, count_shift, load_shift) * 4;
            uint8_t planes[4];
            for (unsigned p = 0; p < 4; ++p)
                planes[p] = linear_byte(address + p);
            unsigned column = dx % dots;
            for (; column < 8 && x <= clip.right; ++column, ++x) {
                unsigned const plane = column >> 2;
                unsigned const shift = 6 - (column & 3) * 2;
                unsigned const color = ((planes[plane] >> shift) & 3) | (((planes[plane + 2] >> shift) & 3) << 2);
                surface.pixel(y, x) = render_attribute_colors[color];
            }
            if (Nine && column == 8 && x <= clip.right)
                surface.pixel(y, x++) = render_attribute_colors[0];
        }
    }
}
