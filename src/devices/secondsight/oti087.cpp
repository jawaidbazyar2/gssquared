/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Nathan Woods, Peter Trauner, Angelo Salese.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Ports, extended registers and raster timing of the Oak OTI-087X. oti087.hpp
 *   explains the model and lists the sources. OTI-087X revision and
 *   software-derived details: https://github.com/Webifi/second-sight-reference,
 *   docs/06-video.md and docs/reference/oti087-registers.md.
 */

#include "oti087.hpp"
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
constexpr unsigned bit(uint32_t value, unsigned n) {
    return (value >> n) & 1;
}
} // namespace

// True if the Oak answers a read of port. VGA ports: $3C0/$3C1 attribute
// index/data, $3C2 input status, $3C4/$3C5 sequencer index/data, $3C6-$3C9
// color converter, $3CA feature control, $3CC miscellaneous output, $3CE/$3CF
// graphics index/data, $3B4/$3B5 or $3D4/$3D5 CRTC index/data, $3BA/$3DA beam
// status. Oak ports: $3DE/$3DF extended register index/data, and $0102, which
// enables the chip and answers only in the setup state ($46E8 bit 4) (Oak
// databook pp. 29-31).
bool OTI087::io_read_selected(uint16_t port) const {
    if (port == 0x102)
        return setup & 0x10;
    if (!enabled())
        return false;
    if (port == 0x3de || port == 0x3df || (port >= 0x3c6 && port <= 0x3c9))
        return true;
    if (ext[0x19] != 15 && (port & 0xfff0) == (0x300 | (ext[0x19] << 4)))
        return true;
    switch (port) {
        case 0x3c0:
        case 0x3c1:
        case 0x3c2:
        case 0x3c4:
        case 0x3c5:
        case 0x3ca:
        case 0x3cc:
        case 0x3ce:
        case 0x3cf:
            return true;
    }
    return (port & 0xfff0) == get_crtc_port() && ((port & 15) == 4 || (port & 15) == 5 || (port & 15) == 10);
}

void OTI087::set_beam(uint64_t tick) {
    if (bus_time)
        advance(bus_time());
    if (!beam_spans_valid)
        update_beam_spans();
    auto const &spans = beam_spans;
    int const width = timing.total_width, total = width * timing.total_height;
    double const at = (now - blank_origin) / pixel_time + 0.5;
    int const count = int(at), position = (count + spans.end_position) % total;
    beam.y = position / width;
    int const x = position - beam.y * width;
    beam.tick = tick;
    beam.x = int64_t((x + (at - count)) * 0x1p32);
    tick_pixels = int64_t(tick_seconds / pixel_time * 0x1p32);
    double const line_end = (width - x - 1) * pixel_time;
    beam.end = tick + uint64_t(std::min(line_end, std::max(0.0, next_event() - now)) / tick_seconds);
    beam.odd = beam.y >= spans.field_lines;
    int const line = beam.y % spans.field_lines;
    beam.position = line * width;
    beam.dark = spans.blank_y.contains(line);
    auto const &retrace = spans.retrace[beam.odd];
    bool const in_retrace = retrace.contains(beam.position);
    // A retrace is never shorter than a line.
    beam.retrace_edge = in_retrace != retrace.contains(beam.position + width - 1);
    beam.status = (line >= spans.shown_lines || beam.dark) | (in_retrace && !beam.retrace_edge) << 3;
    beam.number = beam.y * timing.width;
    beam.simple = sequencer_shows() && (attribute.index & 0x20) && !timing.interlaced && beam.y < timing.height &&
                  simple_pixels();
    if (beam.simple) {
        update_rows();
        beam.pan = horizontal_pan(rows[beam.y]);
    }
}

uint8_t OTI087::input_status(uint64_t tick) {
    // Reading this port also makes the next write to $3C0 an index.
    attribute.state = 0;
    if (tick >= beam.end)
        set_beam(tick);
    auto const &spans = beam_spans;
    int const x = int((beam.x + int64_t(tick - beam.tick) * tick_pixels) >> 32), out = x - spans.output_delay;
    unsigned const column = beam_columns[x];
    uint8_t status = beam.status | (column & HIDDEN);
    if (beam.retrace_edge)
        status |= spans.retrace[beam.odd].contains(beam.position + x) << 3;
    if (column & BLANK)
        return status;
    uint8_t pixel = 0;
    if (column & PREVIOUS_LINE)
        pixel = output_pixel(out, beam.y);
    else if (!beam.dark) {
        if (!beam.simple || (column & BORDER) || (!finished && beam.number + out < drawn))
            pixel = output_pixel(out, beam.y);
        else
            pixel = pixel_index(rows[beam.y], out - spans.skew + beam.pan);
    }
    // Bits 5 and 4 show two of the eight bits that go to the Bt481. Attribute
    // register $12 selects which ones. Oak's OTI-087 databook doesn't describe
    // this register, so the pairs come from its OTI-64107 specification.
    static constexpr uint8_t pairs[4][2] = {{0, 2}, {4, 5}, {1, 3}, {6, 7}};
    auto const &pair = pairs[(attribute.data[0x12] >> 4) & 3];
    return status | bit(pixel, pair[0]) << 4 | bit(pixel, pair[1]) << 5;
}

uint8_t OTI087::io_r(uint32_t port) {
    port &= 0xffff;
    if (port == 0x102)
        return bit(setup, 4) ? enable : 0xff;
    if (!enabled())
        return 0xff;
    if (port == 0x3de)
        return index;
    if (port == 0x3df)
        return extended_r();
    if (port >= 0x3c6 && port <= 0x3c9)
        return dac_r(port & 3);
    // Extended register $19 gives the color converter's ports a second address
    // (Oak p. 41).
    if (ext[0x19] != 15 && (port & 0xfff0) == (0x300 | (ext[0x19] << 4)))
        return dac_r(port & 3);
    switch (port) {
        case 0x3c0:
            return attribute.index;
        case 0x3c1:
            return attribute_read(attribute.index);
        case 0x3c2:
            return 0x60 | (vga_cable << 4) | (crtc.irq_latch << 7);
        case 0x3c4:
            return sequencer.index;
        case 0x3c5:
            return sequencer_read(sequencer.index);
        case 0x3ca:
            return feature_control;
        case 0x3cc:
            return miscellaneous_output;
        case 0x3ce:
            return gc.index;
        case 0x3cf:
            return gc_read(gc.index);
    }
    if ((port & 0xfff0) == get_crtc_port()) {
        switch (port & 15) {
            case 4:
                return crtc.index;
            case 5:
                return crtc_read(crtc.index);
            case 10:
                // SSCard calls input_status() with its tick. No tick is known
                // here, so find the beam again.
                beam.end = 0;
                return input_status(0);
        }
    }
    return 0xff;
}

void OTI087::io_w(uint32_t port, uint8_t data) {
    port &= 0xffff;
    beam.end = 0;
    // $0102 answers only in the setup state, and $46E8 is write-only (Oak pp.
    // 29-30).
    if (port == 0x46e8) {
        before_picture_change();
        setup = data & 0x18;
        update_memory_mapping();
        return;
    }
    if (port == 0x102) {
        before_picture_change();
        if (bit(setup, 4))
            enable = data & 1;
        update_memory_mapping();
        return;
    }
    if (!enabled())
        return;
    if (port == 0x3de) {
        index = data;
        return;
    }
    if (port == 0x3df) {
        extended_w(data);
        return;
    }
    if (port >= 0x3c6 && port <= 0x3c9) {
        dac_w(port & 3, data);
        return;
    }
    if (ext[0x19] != 15 && (port & 0xfff0) == (0x300 | (ext[0x19] << 4))) {
        dac_w(port & 3, data);
        return;
    }
    switch (port) {
        case 0x3c0: {
            unsigned const addr = attribute.index & 31;
            bool const mode = attribute.state && addr == 0x10, panning = attribute.state && addr == 0x13;
            // Bit 5 of the index (Palette Address Source) switches the picture
            // on. All other index bits only select a register.
            if ((!attribute.state && ((data ^ attribute.index) & 0x20)) ||
                (attribute.state && addr <= 0x14 && data != attribute_read(attribute.index))) {
                // Panning moves the picture. All others change colors.
                if (mode || panning)
                    before_picture_change();
                else
                    before_color_change();
            }
            attribute_write(data);
            if (mode)
                recompute_params();
            if (panning)
                panning_changed();
            return;
        }
        case 0x3c2:
            before_picture_change();
            ext[6] = (ext[6] & 12) | ((data >> 2) & 3);
            eeprom_update();
            miscellaneous_output = data;
            update_memory_mapping();
            recompute_params();
            return;
        case 0x3c4:
            sequencer.index = data;
            return;
        case 0x3c5:
            if ((sequencer.index <= 1 || sequencer.index == 3 || sequencer.index == 4) &&
                sequencer.data[sequencer.index] != data)
                before_picture_change();
            sequencer_write(data);
            if (sequencer.index == 1)
                recompute_params();
            return;
        case 0x3ce:
            gc.index = data;
            return;
        case 0x3cf: {
            bool const display = (gc.index == 5 && ((data ^ gc_read(gc.index)) & 0x60)) ||
                                 (gc.index == 6 && ((data ^ gc_read(gc.index)) & 1));
            if (display)
                before_picture_change();
            gc_write(data);
            if (gc.index == 6)
                update_memory_mapping();
            if (display)
                recompute_params();
            return;
        }
    }
    if ((port & 0xfff0) == get_crtc_port()) {
        switch (port & 15) {
            case 4:
                crtc.index = data;
                break;
            case 5:
                // A new start address ($0C and $0D) waits for the next retrace,
                // so the current picture stays the same.
                if (crtc.index <= 0x18 && crtc.index != 0x0c && crtc.index != 0x0d &&
                    crtc.data[crtc.index] != data)
                    before_picture_change();
                crtc_write(data);
                if (crtc.index <= 7 || crtc.index == 0x10 || crtc.index == 0x11 ||
                    crtc.index == 0x12 || crtc.index == 0x17)
                    recompute_params();
                break;
            case 10:
                feature_control = data;
                break;
        }
    }
}

// Oak extended registers (hex; databook pp. 31-46): 00 and 01 identification;
// 02 memory size; 03 test and VSYNC control; 04 local bus; 05 linear window; 06
// clock select; 07/08 configuration straps; 09-0B scratch bytes; 0D bits of 20,
// 21 and 06; 10 status; 11 low bits of both banks; 13 bus waits; 14 vertical
// overflow and interlace; 15 sync position of the odd field; 17 high bits of
// the start address; 18 EEPROM pins; 19 second address of the color converter;
// 20 FIFO threshold; 21 display format; 22 memory and latch mode; 23 read bank;
// 24 write bank; 25 both banks; 30 color expansion and pixel mask control; 31
// foreground; 32 background; 33 expansion pattern; 34 pixel mask; 35 latch byte
// index; 36 latch data, which moves the index on; 40/41 cursor X; 42/43 cursor
// Y; 44/45 cursor crop X/Y; 47-49 cursor address; 4A/4B cursor colors; 4C
// cursor enable, order and blink. Other registers read as $FF.
uint8_t OTI087::extended_r() {
    // This card has an OTI-087X, revision E (second-sight-reference
    // docs/06-video.md, "Which Oak chip"). Oak's INSTALL.EXE knows it by 1 in
    // register 00 and 2 in the high four bits of register 01.
    //
    // Guess: the low four bits of register 01 are zero. INSTALL.EXE doesn't use
    // them.
    switch (index) {
        case 0:
        case 1:
            return ext[index];
        case 2:
            return ext[2] & 6;
        case 0x0d:
            return (ext[0x20] & 7) | ((ext[0x21] & 12) << 1) | ((ext[6] & 4) << 3);
        case 0x11:
            return (ext[0x23] & 15) | ((ext[0x24] & 15) << 4);
        case 0x14:
            return (ext[0x14] & 0x87) | ((ext[0x17] & 1) << 3);
        case 0x18:
            // Data output of the EEPROM is a clock select pin, and it changes
            // when a write ends.
            recompute_params();
            return (ext[0x18] & 14) | bit(csel_pins(), 0);
        case 0x25:
            return ext[0x24];
        case 0x36: {
            uint8_t const data = latch[ext[0x35]];
            ext[0x35] = (ext[0x35] + 1) & 7;
            return data;
        }
        case 0x0c:
        case 0x0e:
        case 0x0f:
        case 0x12:
        case 0x16:
        case 0x46:
            return 0xff;
        case 3:
        case 4:
        case 5:
        case 6:
        case 7:
        case 8:
        case 9:
        case 10:
        case 11:
        case 0x10:
        case 0x13:
        case 0x15:
        case 0x17:
        case 0x19:
        case 0x20:
        case 0x21:
        case 0x22:
        case 0x23:
        case 0x24:
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:
        case 0x35:
        case 0x40:
        case 0x41:
        case 0x42:
        case 0x43:
        case 0x44:
        case 0x45:
        case 0x47:
        case 0x48:
        case 0x49:
        case 0x4a:
        case 0x4b:
        case 0x4c:
            return ext[index];
        default:
            return 0xff;
    }
}

void OTI087::extended_w(uint8_t data) {
    if (index == 3) {
        // Bits 7 and 2:0 select a test mode, and bit 5 toggles VSYNC (Oak p.
        // 33; second-sight-reference docs/reference/oti087-registers.md,
        // extended register $03). Bit 4 (flush the write cache at once) and bit
        // 6 (I/O write test) need no action here, because each write is
        // complete at once. All bits read back as written.
        if ((data & 0x87) != (ext[3] & 0x87))
            before_picture_change();
        if ((data & 0x80) && (data & 7) != 5)
            std::fprintf(stderr, "Second Sight OTI-087X test register $03 = $%02X: mode %u has no defined output; retaining normal operation\n",
                         unsigned(data), unsigned(data & 7));
        // Guess: a test mode without a defined output shows the normal picture.
        // Only a test of the chip itself would use it.
        ext[3] = data;
        dram_changed();
        return;
    }
    if ((index == 0x0d || index == 6 || index == 0x14 || index == 0x15 ||
         index == 0x21 || (index >= 0x40 && index <= 0x4c)) && data != extended_r())
        before_picture_change();
    // Bits of each register that can be written. Page numbers are those of the
    // Oak databook.
    uint8_t mask = 0;
    switch (index) {
        case 2:
            mask = 6;
            break; // Memory size. This model doesn't let a program write bit 0.
        case 4:
            // p. 34; revision E has bit 4 too. These settings are for a local
            // bus, and this card uses the AT bus.
            mask = 0x1f;
            break;
        case 5:
            mask = 0xff;
            break; // pp. 34-35
        case 6:
            mask = 15;
            break; // p. 35
        case 9:
        case 10:
        case 11:
            mask = 0xff;
            break; // p. 37
        case 0x0d: // p. 38: other places for bits of $20, $21 and $06
            ext[0x20] = (ext[0x20] & 8) | (data & 7);
            ext[0x21] = (ext[0x21] & ~12) | ((data >> 1) & 12);
            ext[6] = (ext[6] & ~4) | ((data >> 3) & 4);
            eeprom_update();
            recompute_params();
            return;
        case 0x11:
            ext[0x23] = (ext[0x23] & 16) | (data & 15);
            ext[0x24] = (ext[0x24] & 16) | (data >> 4);
            update_memory_mapping();
            return;
        case 0x13:
            mask = 0xf8;
            break; // p. 39
        case 0x14:
            ext[0x17] = (ext[0x17] & 6) | bit(data, 3);
            mask = 0x87;
            break; // pp. 39-40. Bit 3 is another place for $17 bit 0.
        case 0x15:
            mask = 0xff;
            break; // p. 40
        case 0x17:
            mask = 7;
            break;
        case 0x18:
            mask = 15;
            break;
        case 0x19:
        case 0x20:
            mask = 15;
            break; // p. 41
        case 0x21:
            mask = 0x8f;
            break;
        case 0x22:
            mask = 0x3d;
            break; // p. 42
        case 0x23:
        case 0x24:
            mask = 31;
            break;
        case 0x25:
            ext[0x23] = ext[0x24] = data & 31;
            update_memory_mapping();
            return;
        case 0x30:
            mask = 31;
            break; // p. 43
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:
            mask = 0xff;
            break;
        case 0x35:
            mask = 7;
            break; // p. 44
        case 0x36:
            latch[ext[0x35]] = data;
            ext[0x35] = (ext[0x35] + 1) & 7;
            return;
        case 0x40:
        case 0x41:
        case 0x42:
        case 0x43:
        case 0x44:
        case 0x45:
        case 0x47:
        case 0x48:
        case 0x49:
        case 0x4a:
        case 0x4b:
            mask = 0xff;
            break;
        case 0x4c:
            mask = 0x3f;
            break; // pp. 44-46
        default:
            return; // Straps are read-only; the others are unused or not documented.
    }
    ext[index] = data & mask;
    dram_changed();
    if (index == 5 || index == 0x23 || index == 0x24)
        update_memory_mapping();
    if (index == 6)
        miscellaneous_output = (miscellaneous_output & ~12) | ((data & 3) << 2);
    if (index == 0x18 || index == 6)
        eeprom_update();
    if (index == 6 || index == 0x14 || index == 0x15 || index == 0x17 || index == 0x18 || index == 0x21)
        recompute_params();
}

uint8_t OTI087::csel_pins() const {
    // Pins that select the clock at the OTI-068 clock generator. With $18 bit 2
    // set, three of them come from $18 and not from $06, and go to the EEPROM
    // too: CSEL2 is its clock, CSEL1 its data input and CSEL0 its data output
    // (Oak p. 40).
    return bit(ext[0x18], 2) ? (ext[6] & 8) | (bit(ext[0x18], 3) << 2) | (bit(ext[0x18], 0) << 1) | eeprom.output(now)
                             : ext[6] & 15;
}

unsigned OTI087::horizontal_multiplier() const {
    // Guess: 3 if both bits are set. Oak doesn't define this (p. 41), and no
    // known program does it.
    return bit(ext[0x21], 1) ? 3 : bit(ext[0x21], 0) ? 2 : 1;
}

// Two things can make a pixel longer than one clock: the color format of the
// Bt481, and 256-color pixels in the attribute controller (mode bit 6).
unsigned OTI087::pixel_divisor() const {
    unsigned const dac = ramdac.pixels_per_clock_divisor();
    return dac * (bit(attribute.data[0x10], 6) ? 2 : 1);
}

uint32_t OTI087::latch_start_addr() {
    return (crtc.start_addr_latch & 0xffff) | ((ext[0x17] & 7) << 16);
}

// Where the odd field's vertical retrace starts in its line, in output pixels
// (Oak p. 40).
unsigned OTI087::odd_field_sync_phase() const {
    return (ext[0x15] & 0x7f) * char_dots() * horizontal_multiplier() / pixel_divisor();
}

void OTI087::update_beam_spans() {
    beam_spans_valid = true;
    auto &spans = beam_spans;
    int const ht = crtc.horz_total + 5, vt = crtc.vert_total + 2, lines = vertical_divisor();
    int const dots = char_dots() * horizontal_multiplier(), divisor = pixel_divisor();
    auto const first_pixel = [&](int character) { return (character * dots + divisor - 1) / divisor; };
    auto const first_line = [&](int count) { return count * lines; };
    auto const span = [](int start, int length, int total, auto const &position) -> span_t {
        if (length >= total)
            return {0, ~0U, 0};
        // While the firmware programs a mode, start can be larger than total.
        start %= total;
        int const end = start + length, first = position(start);
        return {unsigned(first), unsigned(position(std::min(end, total)) - first),
                unsigned(end > total ? position(end - total) : 0)};
    };
    spans.interlaced = get_interlace_mode();
    spans.field_lines = field_total();
    spans.shown_lines = (crtc.vert_disp_end + 1) * lines;
    spans.end_position = active_end_line() * timing.total_width;
    spans.output_delay = output_delay();
    spans.skew = display_skew();
    int const shown = first_pixel(crtc.disp_enable_skew);
    int const shown_end = first_pixel(crtc.horz_disp_end + crtc.disp_enable_skew + 1);
    // Blanking in the status follows the character count (IBM VGA/XGA TRM p.
    // 2-57). At the output, it comes one character later
    // (horizontal_blank_first()).
    span_t const status_blank_x = span(crtc.horz_blank_start, horizontal_blank_length(), ht, first_pixel);
    spans.blank_x = span(horizontal_blank_first(), horizontal_blank_length(), ht, first_pixel);
    spans.blank_y = span(vertical_blank_first(), vertical_blank_length(), vt, first_line);
    int const total_width = timing.total_width;
    beam_columns.resize(total_width);
    for (int x = 0; x < total_width; ++x) {
        int const out = x - spans.output_delay, drawn_x = out - spans.skew;
        beam_columns[x] = (x < shown || x >= shown_end || status_blank_x.contains(x) ? HIDDEN : 0) |
                          (spans.blank_x.contains(out < 0 ? out + total_width : out) ? BLANK : 0) |
                          (out < 0 ? PREVIOUS_LINE : 0) |
                          (drawn_x < 0 || drawn_x >= timing.width || out >= timing.width ? BORDER : 0);
    }
    spans.retrace[0] = spans.retrace[1] = {};
    if (!crtc.sync_en || int(crtc.vert_retrace_start) >= vt)
        return;
    int const length = retrace_length(crtc.vert_retrace_start, crtc.vert_retrace_end & 15, 15, vt);
    int const width = timing.total_width * lines;
    for (int odd = 0; odd < 2; ++odd) {
        // In the odd field, vertical retrace starts at the character position
        // in $15, which a program can set to another place than half a line
        // (Oak p. 40).
        int const phase = odd && get_interlace_mode() ? odd_field_sync_phase() : 0;
        spans.retrace[odd] = span(crtc.vert_retrace_start * width + phase, (length ? length : vt) * width, vt * width,
                                  [](int n) { return n; });
    }
}

bool OTI087::vertical_retrace(int x, int y) {
    if (!beam_spans_valid)
        update_beam_spans();
    int const lines = beam_spans.field_lines;
    return beam_spans.retrace[y >= lines].contains(y % lines * timing.total_width + x);
}

// Retrace delay moves the start and the end of the pulse (IBM VGA/XGA TRM p.
// 2-60).
int OTI087::hsync_r() const {
    int const h = hpos() * pixel_divisor() / (char_dots() * horizontal_multiplier());
    int const total = crtc.horz_total + 5;
    int const start = (crtc.horz_retrace_start + crtc.horz_retrace_skew) % total;
    int const width = retrace_length(crtc.horz_retrace_start, crtc.horz_retrace_end & 31, 31, total);
    bool const active = crtc.sync_en && crtc.horz_retrace_start < total &&
                        (!width || in_range(h, start, width, total));
    return active ^ hsync_negative();
}

int OTI087::vsync_r() {
    // Each change of extended $03 bit 5 toggles the VSYNC pin; bit 7 of $03 is
    // only for the test modes (Oak p. 33). Whether the chip's other uses of the
    // retrace toggle too is not in the databook. In this model only the pin
    // does, and not the counters, Input Status 1 or CINT
    // (second-sight-reference docs/reference/oti087-registers.md, extended
    // register $03).
    return vertical_retrace(hpos(), vpos()) ^ vsync_negative();
}

OTI087::OTI087() : memory(VRAM_SIZE) {
    next_blank = timing.frame_period();
    next_picture = timing.line_period() * (timing.total_height - timing.height);
    reset();
}

void OTI087::reset() {
    // Guess: registers without a reset value in the databook are zero. The
    // Oak's BIOS and the firmware set each register that they use.
    sequencer = {};
    sequencer.address_mask = ~0xc000U;
    crtc = {};
    gc = {};
    attribute = {};
    miscellaneous_output = feature_control = 0;
    crtc.maximum_scan_line = 1;
    crtc.line_compare = 0x3ff;
    std::fill(std::begin(ext), std::end(ext), 0);
    std::fill(std::begin(latch), std::end(latch), 0);
    ext[0] = 1;
    ext[1] = 0x20;
    ext[4] = 15;
    // Registers $07, $08 and $10 give the levels of the strap lines at reset.
    // On this card the straps select the AT bus (second-sight-reference
    // docs/reference/oti087-registers.md).
    //
    // Guess: $10 reads as ones, because its lines have no strap and float. The
    // firmware never reads it.
    ext[7] = 0x56;
    ext[8] = 1;
    ext[0x10] = 0xff;
    ext[0x19] = 4;
    ext[0x20] = 1;
    ext[0x4c] = 0x10;
    index = setup = enable = 0;
    update_memory_mapping();
    next_latch = std::numeric_limits<double>::infinity();
    next_interrupt = std::numeric_limits<double>::infinity();
    update_raster_deadline();
    dram = {};
    dram.place = [this](uint32_t address, bool write) { return dram_place(address, write); };
    dram_epoch = now + DRAM_PHASE;
    dram_changed();
    beam_spans_valid = false;
    drawn = colored = rows_valid = 0;
    watch_all_vram();
    changed = true;
    ramdac.reset();
    if (cint_callback)
        cint_callback(false);
    eeprom_update();
}

uint8_t OTI087::attribute_read(unsigned offset) const {
    unsigned addr = offset & 0x3f;
    if (addr < 16)
        return attribute.data[addr];
    if ((addr & 31) >= 16 && (addr & 31) <= 20)
        return attribute.data[addr & 31];
    return 0xff;
}

// A new pixel panning value ($13) shows from the next line, without a wait for
// the retrace (IBM VGA/XGA TRM p. 2-95).
void OTI087::attribute_write(uint8_t data) {
    if (!attribute.state)
        attribute.index = data;
    else {
        unsigned addr = attribute.index & 0x3f;
        if (addr < 16)
            attribute.data[addr] = data & 0x3f;
        else {
            addr &= 31;
            // An overscan color has eight bits, unlike the palette registers
            // (IBM VGA/XGA TRM p. 2-94).
            if (addr == 0x10 || addr == 0x11)
                attribute.data[addr] = data;
            if (addr == 0x12)
                attribute.data[addr] = data & 0x3f;
            if (addr == 0x13)
                attribute.pel_shift = attribute.data[addr] = data & 15;
            if (addr == 0x14)
                attribute.data[addr] = data & 15;
        }
    }
    attribute.state = !attribute.state;
}

void OTI087::sequencer_write(uint8_t data) {
    sequencer.data[sequencer.index] = data;
    if (sequencer.index <= 1 || sequencer.index == 4)
        dram_changed();
    // With the extended memory bit (bit 1) clear, the VGA has 64 KiB of memory
    // (IBM p. 2-54), so 16 KiB in each of the four planes.
    // Guess: bits 14 and 15 of the address in a plane then have no effect, and
    // the higher bits of the Oak's bank stay. No mode of the firmware clears
    // this bit, and packed modes don't use this mask.
    if (sequencer.index == 4)
        sequencer.address_mask = bit(data, 1) ? ~0U : ~0xc000U;
    if (sequencer.index == 2)
        sequencer.map_mask = data & 15;
    if (sequencer.index == 3) {
        sequencer.char_sel.A = ((data & 12) >> 1) | ((data & 0x20) >> 5);
        sequencer.char_sel.B = ((data & 3) << 1) | ((data & 0x10) >> 4);
    }
}

void OTI087::eeprom_update() {
    // DI is the EEPROM's data input, CS its chip select and SK its clock. DI
    // and SK are on the clock select pins: with $18 bit 2 set, bits of $18
    // drive them, otherwise bits of $06 (Oak databook pp. 23, 41).
    bool enabled = ext[0x18] & 4;
    bool cs = ext[0x18] & 2;
    bool di = enabled ? bit(ext[0x18], 0) : bit(ext[6], 1);
    bool sk = enabled ? bit(ext[0x18], 3) : bit(ext[6], 2);
    eeprom.drive(di, cs, sk, now);
}

uint32_t OTI087::vclk_hz() const {
    // Frequency in Hz for each value of the CSEL3-0 pins (frequency table of
    // the OTI-068 clock generator, printed p. 7).
    static constexpr uint32_t clocks[] = {25175000, 28322000, 65000000, 44900000, 28322000, 36000000,
                                          40000000, 36000000, 25175000, 28322000, 78000000, 65000000,
                                          63000000, 72000000, 40000000, 50000000};
    return clocks[csel_pins()];
}

void OTI087::recompute_params() {
    crtc.vert_total = (crtc.vert_total & 0x3ff) | (bit(ext[0x14], 0) << 10);
    crtc.vert_blank_start = (crtc.vert_blank_start & 0x3ff) | (bit(ext[0x14], 1) << 10);
    crtc.vert_retrace_start = (crtc.vert_retrace_start & 0x3ff) | (bit(ext[0x14], 2) << 10);
    if (cint_callback)
        cint_callback(cint_r());
    beam_spans_valid = false;
    dram_changed();
    blank_in_picture = horizontal_blank_first() <= crtc.horz_disp_end || vertical_blank_first() <= crtc.vert_disp_end ||
                       horizontal_blank_first() + horizontal_blank_length() > crtc.horz_total + 5u ||
                       vertical_blank_first() + vertical_blank_length() > crtc.vert_total + 2u;
    // For a new mode, the firmware writes one register after the other. Keep
    // the last raster until the registers give a picture again.
    if (!crtc.horz_total || !crtc.horz_disp_end || !crtc.vert_disp_end)
        return;
    unsigned dots = char_dots();
    unsigned mult = horizontal_multiplier(), div = pixel_divisor();
    unsigned interlace = get_interlace_mode() ? 2 : 1;
    // Registers hold the horizontal total minus five characters, the display
    // ends minus one and the vertical total minus two. Interlace adds a second
    // field (IBM VGA/XGA CRTC registers; Oak databook pp. 39-40).
    int ht = (crtc.horz_total + 5) * dots * mult / div;
    int hd = (crtc.horz_disp_end + 1) * dots * mult / div;
    int vt = field_total() * interlace;
    int vd = (crtc.vert_disp_end + 1) * vertical_divisor() * interlace;
    if (!hd || hd >= ht || !vd || vd >= vt)
        return;
    uint32_t clock = vclk_hz() / (bit(sequencer.data[1], 3) ? 2 : 1) / (output_divider ? 2 : 1);
    if (timing.width != hd || timing.height != vd || timing.total_width != ht || timing.total_height != vt) {
        // Pixels of the old mode don't fit the new one, so the next picture is
        // that of the next frame.
        drawing = false;
        frame_pixels.clear();
        packed_valid.clear();
        border.clear();
        new_border.clear();
        border_start = 0;
        drawn = colored = rows_valid = 0;
    }
    timing = {hd, vd, ht, vt, clock, div, unsigned(crtc.horz_total + 5), vclk_hz(), interlace == 2, output_divider};
    watch_all_vram();
    line_time = timing.line_period();
    pixel_time = timing.pixel_period();
    dram_changed();
    // When the firmware changes the timing, the time of the last blank start
    // stays, so the beam goes on from there.
    // Guess: if the new frame is so short that it has already ended, a new
    // blank starts now. This happens only for a mode that is programmed in
    // part.
    if (now - blank_origin >= timing.frame_period())
        blank_origin = now;
    reschedule(next_blank, time_until_pos(active_end_line()));
    reschedule(next_picture, time_until_picture());
    schedule_display_latch();
    double irq_delay = time_until_pos((crtc.vert_disp_end + 1) * vertical_divisor());
    if (get_interlace_mode())
        irq_delay = std::min(irq_delay, time_until_pos((crtc.vert_disp_end + 1) * vertical_divisor() + field_total()));
    reschedule(next_interrupt, irq_delay);
    update_raster_deadline();
}

double OTI087::time_until_pos(int y, int x) const {
    int line = (y + timing.total_height - active_end_line()) % timing.total_height;
    double at = blank_origin + line_time * line + x * pixel_time;
    // If the beam is at this position now, give the time of the next frame. An
    // event after zero seconds would repeat for ever.
    while (at <= now + pixel_time / 2)
        at += timing.frame_period();
    return at - now;
}

// time_until_pos() gives the next frame for a position less than half a pixel
// ahead. An event less than one pixel ahead therefore keeps its time, or a
// register write just before it would delay it by a frame.
void OTI087::reschedule(double &event, double delay) const {
    if (event <= now || event > now + pixel_time)
        event = now + delay;
}

void OTI087::set_up_dram(uint64_t tick) {
    constexpr double HZ = OTI087DRAM::CLOCK_HZ, NS = HZ * 1e-9;
    OTI087DRAM::Setup next;
    next.line = line_time * HZ;
    next.blank = (timing.total_width - blank_position()) * pixel_time * HZ;
    next.start = dram_clock(blank_origin) - next.blank - active_end_line() * next.line;
    // In graphics, a word has a byte of each plane, and the words of a line
    // follow each other in a DRAM page.
    //
    // In text, a word has the code and attribute of a character from planes 0
    // and 1, and from plane 2 the font byte of the character before it. These
    // pairs of planes have their own address pins (Oak p. 15), so one DRAM
    // cycle can read from both places. A font byte can be anywhere, so each
    // word opens a new page. No other order is fast enough for the chip's
    // modes with 132 columns: a character has 200 ns there (p. 2), and a whole
    // cycle needs 175 ns. At the end of a line, one more word reads the last
    // font byte.
    bool const text = !packed() && !gc.alpha_dis;
    int const bytes = packed() ? timing.width * ramdac.bytes_per_pixel() : (crtc.horz_disp_end + 1) * 4;
    int const words = sequencer_shows() ? (bytes + 3) / 4 : 0;
    if (words) {
        next.words = words + text;
        next.word = timing.width * pixel_time * HZ / words;
    }
    next.paged = !text;
    // Guess: reads for the hardware cursor are not counted, because Oak doesn't
    // tell when they come. They are only four words in each line with a cursor.
    next.refresh = bit(ext[0x21], 7) ? 1 : bit(crtc.data[0x11], 6) ? 5 : 3;
    next.shown = (crtc.vert_disp_end + 1) * vertical_divisor();
    next.field = field_total();
    next.lines = timing.total_height;
    next.read_cache = bit(ext[0x22], 2);
    next.write_cache = bit(ext[0x22], 3);
    next.flush = bit(ext[3], 4);
    next.minimum = ext[0x20] & 15;
    next.board_waits = board_waits;
    // Without chain-4, a read for the wide latch gets eight bytes, two words.
    next.read_words = bit(ext[0x22], 4) && !bit(sequencer.data[4], 3) ? 2 : 1;
    // When the chip sees the command of a read: it leaves the Z180 at the
    // falling edge of T1, one tick after the start of the bus cycle. A write's
    // command comes one tick later, at the start of T2 (UM0050 p. 20). Both
    // need up to 35 ns through the Z180 and the U29 gate.
    //
    // Guess: inside the chip, the command waits for the second clock of the
    // DRAM. A signal from another clock usually goes through two flip-flops, so
    // that it is stable. With a third one, an average read would need 0.4 wait
    // states more.
    next.tick = tick_seconds * HZ;
    next.command = dram_clock(bus_time ? bus_time() : now) - double(tick) * next.tick + next.tick + 35 * NS + 2;
    // When the chip must be ready after a read's command: its IOCHRDY output
    // needs 14 ns to go high, then 10 ns through the U15 Z180 memory decoder,
    // and the Z180 needs it 15 ns before the falling edge of T2 (UM0050 pp.
    // 27-28). This edge comes one PHI, two ticks, after the command. If the
    // chip is later, the Z180 looks again one PHI later.
    //
    // Guess: 14 ns. Resistor R32 pulls IOCHRDY high. It has 2 kohm on some
    // cards, as here, and 10 kohm on others, where an average read needs one
    // wait state more (second-sight-reference docs/05-z180.md, "How long
    // IOCHRDY holds an access"). Tracks on the board add some time that is not
    // counted here.
    next.ready = 2 * next.tick - (35 + 14 + 10 + 15) * NS - 2;
    dram.set_up(next);
    dram_valid = true;
}

// A new start address applies when the vertical retrace starts, not at the
// blanking or the interrupt (IBM VGA/XGA TRM p. 2-67).
//
// Guess: in an interlaced mode, the odd field takes it at the start of its own
// retrace (Oak p. 40). If not, a page flip shows one field later or earlier.
void OTI087::schedule_display_latch() {
    unsigned total = field_total();
    unsigned retrace = (crtc.vert_retrace_start * vertical_divisor()) % total;
    double delay = time_until_pos(retrace);
    if (get_interlace_mode()) {
        delay = std::min(delay, time_until_pos(retrace + total, odd_field_sync_phase()));
    }
    reschedule(next_latch, delay);
}

void OTI087::display_latch() {
    uint32_t address = latch_start_addr();
    if (address != crtc.start_addr) {
        before_picture_change();
        crtc.start_addr = address;
    }
    // Give the monitor the border below the picture now. finish_picture() did
    // this for the border above and beside it, but the beam was not here yet.
    present_border();
    schedule_display_latch();
}

// This latch is set at the end of the picture, also while the interrupt is
// disabled: the enable bit controls only the pin. An active clear bit holds the
// latch at zero (IBM VGA/XGA TRM p. 2-70).
void OTI087::vertical_interrupt() {
    if (!crtc.irq_latch && crtc.irq_clear) {
        crtc.irq_latch = 1;
        if (cint_callback)
            cint_callback(cint_r());
    }
    next_interrupt = now + timing.line_period() * field_total();
}

void OTI087::update_raster_deadline() {
    next_raster = std::min({next_blank, next_picture, next_latch, next_interrupt});
}

double OTI087::next_event() const {
    return std::min(next_raster, eeprom.deadline(now));
}

void OTI087::advance(double seconds) {
    if (seconds < now)
        return;
    // More than one event can be due at the same time, so test for each one.
    // Each event must set its next time or switch itself off, or this loop
    // never ends.
    while (next_event() <= seconds) {
        double event = next_event();
        bool ee = event == eeprom.deadline(now);
        now = event;
        beam.end = 0;
        ramdac.advance(now);
        if (event == next_raster) {
            if (event == next_picture) {
                begin_picture();
                next_picture = now + timing.frame_period();
            }
            if (event == next_blank) {
                finish_picture();
                blank_origin = now;
                next_blank = now + timing.frame_period();
            }
            if (event == next_latch)
                display_latch();
            if (event == next_interrupt)
                vertical_interrupt();
            update_raster_deadline();
        }
        if (ee && (ext[0x18] & 4))
            recompute_params();
    }
    now = seconds;
    ramdac.advance(now);
}
