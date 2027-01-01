/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Nathan Woods, Peter Trauner, Angelo Salese.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Oak OTI-087X, Second Sight's VGA controller, with 1 MiB of video RAM
 *   (VRAM). This model does the Z180's memory and I/O accesses and draws the
 *   picture. Its CRTC counts the characters and lines of the raster. Colors
 *   come from the Bt481 RAMDAC (bt481.hpp).
 *
 *   Nothing here runs by itself. advance() brings the chip to the current time,
 *   and SSCard calls it before each I/O access of the Z180. Two kinds of access
 *   are too frequent for that and have a faster way: reads of input status 1
 *   (input_status()), and accesses to the VRAM (follow_beam()).
 *
 *   Times are in emulated seconds. Each period is a whole number of attoseconds
 *   (10^-18 seconds), so that all video times round in the same way.
 *
 *   Sources: Oak OTI-087 February 1993 databook pp. 29-46 and OTI-087X addendum
 *   (https://bitsavers.org/components/oakTechnology/OTI-087_Feb1993.pdf); IBM
 *   VGA/XGA Technical Reference May 1992, VGA registers; Brooktree Bt481A
 *   L481A_C pp. 6-8, 14-20 for palette and color formats. Wide-latch analysis:
 *   https://github.com/Webifi/second-sight-reference, docs/15-oak-drawing.md
 *   and docs/reference/oti087-registers.md.
 */

#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <vector>
#include "display/CardMonitorRaster.hpp"
#include "bt481.hpp"
#include "oti087_dram.hpp"
#include "ss_eeprom.hpp"

// Edges are inclusive, as in the CRTC registers: right < left or bottom < top
// is an empty rectangle.
struct ss_video_rect_t {
    int left, right, top, bottom;
    int width() const { return right - left + 1; }
    int height() const { return bottom - top + 1; }
    bool empty() const { return right < left || bottom < top; }
    bool contains(int x, int y) const { return x >= left && x <= right && y >= top && y <= bottom; }
    ss_video_rect_t intersect(ss_video_rect_t b) const {
        return {std::max(left, b.left), std::min(right, b.right), std::max(top, b.top), std::min(bottom, b.bottom)};
    }
};

struct ss_video_buffer_t {
    uint32_t *pixels;
    int width, height, pitch; // pitch in uint32_t pixels
    ss_video_rect_t bounds() const { return {0, width - 1, 0, height - 1}; }
    // Callers clip x and y.
    uint32_t &pixel(int y, int x) { return pixels[y * pitch + x]; }
    void fill(uint32_t color, ss_video_rect_t area) {
        area = area.intersect(bounds());
        if (area.empty())
            return;
        for (int y = area.top; y <= area.bottom; y++)
            std::fill(pixels + y * pitch + area.left, pixels + y * pitch + area.right + 1, color);
    }
};

// Raster of a mode. Totals include the blanking and, in an interlaced mode,
// both fields.
struct ss_video_timing_t {
    int width = 640, height = 480, total_width = 800, total_height = 525;
    uint32_t pixel_clock = 25175000;
    unsigned pixel_divisor = 1;
    // How many characters the CRTC counts in a line. If a pixel takes three
    // clocks, total_width is a rounded number; this one is exact.
    unsigned line_characters = 100;
    // Clock of this raster. While the firmware programs the next mode, the
    // clock registers can already have its value.
    uint32_t oscillator_clock = 25175000;
    bool interlaced = false, board_half_clock = false;
    // A pixel's period in attoseconds is rounded first and multiplied then, as
    // for all video times.
    uint64_t frame_units() const {
        uint64_t ticks = uint64_t(total_width) * total_height * pixel_divisor;
        return (1000000000000000000ULL / pixel_clock) * ticks;
    }
    double frame_period() const { return double(frame_units()) * 1e-18; }
    double line_period() const { return double(frame_units() / total_height) * 1e-18; }
    double pixel_period() const { return double(frame_units() / (total_height * total_width)) * 1e-18; }
    ss_video_rect_t visible() const { return {0, width - 1, 0, height - 1}; }
};

enum class ss_video_mode_t { Text, Planar, VGA256, Packed, CGA };
// Mode that the chip displays, for the debugger.
struct ss_video_frame_t {
    ss_video_mode_t mode;
    int width, height;
    // depth is in bits per pixel. pitch and start are in bytes in a packed
    // mode, else in the address units of the VGA mode.
    unsigned pitch, start, depth;
    uint8_t palette[256][3];
};

class OTI087 {
public:
    static constexpr uint32_t VRAM_SIZE = 0x100000;
    OTI087();
    // Reset of the chip. VRAM and EEPROM keep their contents.
    void reset();
    // Run the chip up to this time, in absolute emulated seconds.
    void advance(double seconds);
    double time() const { return now; }
    // Time of the chip's next event in absolute seconds, or infinity.
    double next_event() const;
    // Current position of the beam, in output pixels and raster lines. It
    // counts from the first displayed pixel and line, through the blanking and,
    // in an interlaced mode, through both fields.
    int hpos() const { return beam_position() % timing.total_width; }
    int vpos() const { return beam_position() / timing.total_width; }
    // hpos() and vpos() as one number: output pixels since the start of the
    // frame.
    int beam_position() const {
        int const position = int((now - blank_origin) / pixel_time + 0.5) + active_end_line() * timing.total_width;
        int const total = timing.total_width * timing.total_height;
        return position < total ? position : position % total;
    }
    uint64_t frame_number() const { return frames; }
    // Seconds until the beam comes to (x,y) again, always more than zero.
    double time_until_pos(int y, int x = 0) const;
    const ss_video_timing_t &display_timing() const { return timing; }
    unsigned odd_field_sync_phase() const;
    ss_video_frame_t display_state() const;

    // Z180 accesses, with all their effects on the chip. A memory address is
    // the one after the board's latches (SSCard::oak_address()). If the chip
    // doesn't answer at the address, a read returns $FF and a write does
    // nothing.
    uint8_t io_r(uint32_t port);
    // True if the chip answers a read of this port or address.
    bool io_read_selected(uint16_t port) const;
    bool memory_read_selected(uint32_t address) const {
        uint32_t offset;
        return decode_memory(address, false, offset);
    }
    void io_w(uint32_t port, uint8_t data);
    uint8_t memory_r(uint32_t address);
    void memory_w(uint32_t address, uint8_t data);
    // Byte that memory_r() would return, for the debugger, without a change of
    // the chip's latches.
    uint8_t peek_memory(uint32_t address);
    // Byte at an address in display order, for the debugger and for tests.
    // Banks and latches have no part in this, and it takes no time of the DRAM.
    uint8_t mem_linear_r(uint32_t address) const { return linear_byte(address); }
    void mem_linear_w(uint32_t address, uint8_t data);

    // For an AppleColor RGB, the U12 RGB timing logic halves the clock (board
    // ports $A8 and $A9).
    void output_divider_w(int state) {
        output_divider = bool(state);
        recompute_params();
    }
    // Monitor cable that the firmware senses. applecolor: an AppleColor RGB,
    // else a VGA monitor.
    void monitor_type_w(int applecolor) { vga_cable = !applecolor; }
    // Frequency of the selected clock in Hz (Oak OTI-068 frequency table p. 7).
    uint32_t vclk_hz() const;
    // Wait states for a bus cycle of the Z180 to the VRAM. It starts at tick,
    // which counts half clocks of the Z180 (half PHI). Call this once for each
    // of these cycles, before memory_r() or memory_w().
    unsigned memory_wait(uint32_t address, bool write, uint64_t tick) {
        if (address - memory_base >= memory_size || (write && dram.post(address, tick)))
            return 0;
        return timed_wait(address, write, tick);
    }
    // Call this at each change of the Z180's clock rate. board_waits is the
    // number of wait states that the board adds to each access of the VRAM.
    void set_cpu_clock(double hz, unsigned board_waits);
    // Input status 1 ($3BA or $3DA) at tick: where the beam is, and two bits of
    // the pixel that it shows. Programs read it in a loop to wait for the beam,
    // so this is faster than advance() and io_r().
    uint8_t input_status(uint64_t tick);
    bool is_input_status(uint16_t port) const {
        return port == get_crtc_port() + 10 && enabled() && ext[0x19] != (port >> 4 & 15);
    }
    // True if the chip requests an interrupt at the end of the picture (CINT).
    bool cint_r() const { return crtc.irq_latch && !crtc.irq_disable; }
    // Levels of the sync pins.
    int vsync_r();
    int hsync_r() const;
    // True if a sync pulse is low at its pin. vsync_r() explains extended $03
    // bit 5.
    bool hsync_negative() const { return miscellaneous_output & 0x40; }
    bool vsync_negative() const { return ((miscellaneous_output >> 7) ^ (ext[3] >> 5)) & 1; }
    // True if count is one of the length counts from start on. After total - 1,
    // the count goes on with zero.
    static bool in_range(int count, int start, int length, int total) {
        int n = count - start;
        if (n < 0)
            n += total;
        // While the firmware programs a mode, a register can be larger than
        // total.
        if (unsigned(n) >= unsigned(total))
            n = (n % total + total) % total;
        return n < length;
    }
    // Length of a CRTC retrace pulse in characters or lines, or 0 for a pulse
    // that never ends. A pulse starts when the counter is at start. It ends
    // when the counter's low bits (mask) are equal to end; the counter goes
    // back to zero at total (IBM VGA/XGA TRM pp. 2-60, 2-71).
    static int retrace_length(int start, int end, int mask, int total) {
        for (int n = 1; n < total; ++n)
            if ((((start + n) % total) & mask) == end) return n;
        return 0;
    }
    // Byte on the card's data bus, which the scan test shows
    // (draw_scan_test()).
    void bind_system_data(const uint8_t &data) { system_data = &data; }
    // Called with the current state of the interrupt request.
    std::function<void(bool)> cint_callback;
    // Pixels are drawn later than the beam shows them (see beam_pixels). So a
    // write to a byte that the beam has already shown must first draw the old
    // pixels. To find these writes, each one would need advance(), which is
    // slow. follow_beam() instead notes which bytes the beam shows up to now
    // and in the next rows. memory_w() then calls advance() only for a write to
    // one of them, with the time from bus_time().
    //
    // Returns for how many seconds that is enough. After this time, call
    // advance() and follow_beam() again before the next write.
    double follow_beam();
    // Current time of the Z180 in absolute emulated seconds. memory_wait()
    // calls it at the start of a bus cycle, and memory_w() at the end.
    std::function<double()> bus_time;
    Bt481 &dac() { return ramdac; }
    const Bt481 &dac() const { return ramdac; }
    // Overscan (border) color.
    VideoColor border_color() const { return ramdac.pixel_select(attribute.data[0x11]); }
    SerialEEPROM93C46 &serial_eeprom() { return eeprom; }

    // How many characters after its turn in the CRTC a character reaches the
    // video connector, with IBM's DAC. Text needs one more character, to read
    // the font.
    //
    // Guess: the Oak has the delays of IBM's VGA, whose HSYNC starts one border
    // and one front porch after the display (VGA/XGA TRM pp. 4-4, 4-5, timing
    // set 1). Oak's BIOS writes IBM's horizontal values into the CRTC, and with
    // another delay the picture would not be at IBM's place on the monitor. One
    // character more or less would move a color change in the middle of a line
    // by eight pixels.
    unsigned output_delay_characters() const { return gc.alpha_dis ? 2 : 3; }

    // Draw the part clip of the picture from the current registers and VRAM.
    void render(ss_video_buffer_t surface, ss_video_rect_t clip);
    // Draw the picture of this frame. Pixels that the beam has passed show the
    // registers and the VRAM from that time, all others the current ones.
    void render_frame(ss_video_buffer_t surface);
    // Last complete picture, timing.width x timing.height opaque pixels, for
    // the monitor. pixels is null if this mode has no complete picture yet. top
    // and bottom are the first and last row that changed since frame_taken();
    // bottom < top means none. border is the border color. If the border had
    // more than one color, border_changes has the color of each part, else it
    // is null. All pointers are good until the chip runs again. Without calls,
    // as with a hidden monitor, the chip draws nothing.
    struct frame_t {
        const uint32_t *pixels;
        int top, bottom;
        uint32_t border;
        const std::vector<CardMonitorRaster::BorderChange> *border_changes;
    };
    frame_t completed_frame();
    // Call this when the monitor has the changed rows. Until then,
    // completed_frame() gives them again.
    void frame_taken() { present_top = 0; present_bottom = -1; }
    bool display_interlaced() const { return get_interlace_mode(); }

private:
    uint8_t miscellaneous_output;
    uint8_t feature_control;

    struct sequencer_t {
        uint8_t index;
        uint8_t data[0x100];
        uint8_t map_mask;
        uint32_t address_mask;
        // Font for characters with attribute bit 3 set (A) and clear (B).
        struct {
            uint8_t A, B;
        } char_sel;
    } sequencer;

    struct crtc_t {
        uint8_t index;
        uint8_t data[0x100];
        uint16_t horz_total;
        uint16_t horz_disp_end;
        uint8_t horz_blank_start;
        uint8_t horz_blank_end;
        uint8_t horz_retrace_start;
        uint8_t horz_retrace_skew;
        uint8_t horz_retrace_end;
        uint8_t disp_enable_skew;
        uint8_t evra;
        uint16_t vert_total;
        uint16_t vert_disp_end;
        uint16_t vert_retrace_start;
        uint8_t vert_retrace_end;
        uint16_t vert_blank_start;
        uint16_t line_compare;
        uint32_t cursor_addr;
        uint8_t byte_panning;
        uint8_t preset_row_scan;
        uint8_t scan_doubling;
        uint8_t maximum_scan_line;
        uint8_t cursor_enable;
        uint8_t cursor_scan_start;
        uint8_t cursor_skew;
        uint8_t cursor_scan_end;
        uint32_t start_addr;
        uint32_t start_addr_latch;
        uint8_t protect_enable;
        uint8_t bandwidth;
        uint16_t offset;
        uint8_t word_mode;
        uint8_t dw;
        uint8_t div4;
        uint8_t underline_loc;
        uint16_t vert_blank_end;
        uint8_t sync_en;
        uint8_t aw;
        uint8_t div2;
        uint8_t sldiv;
        uint8_t map14;
        uint8_t map13;
        uint8_t irq_clear;
        uint8_t irq_disable;
        uint8_t irq_latch;
    } crtc;

    struct graphics_t {
        uint8_t index;
        uint8_t latch[4];
        uint8_t set_reset;
        uint8_t enable_set_reset;
        uint8_t color_compare;
        uint8_t logical_op;
        uint8_t rotate_count;
        uint8_t shift256;
        uint8_t shift_reg;
        uint8_t read_map_sel;
        uint8_t read_mode;
        uint8_t write_mode;
        uint8_t color_dont_care;
        uint8_t bit_mask;
        uint8_t alpha_dis;
        uint8_t memory_map_sel;
        uint8_t host_oe;
        uint8_t chain_oe;
        bool plain_write;
    } gc;

    // state: whether the next write to port $3C0 is an index (0) or data (1).
    struct attribute_t {
        uint8_t index, data[0x15];
        int state;
        uint8_t pel_shift;
    } attribute;

    std::vector<uint8_t> memory;
    // Where the VRAM is in the address space, and its bank. Only register
    // writes change this.
    uint32_t memory_base = 0, memory_size = 0, bank_window = 0;
    uint32_t memory_bank[2] = {};
    uint8_t ext[0x80] = {}, latch[8] = {};
    uint8_t index = 0, setup = 0, enable = 0;
    const uint8_t *system_data = nullptr;
    bool output_divider = false, vga_cable = true;
    Bt481 ramdac;
    SerialEEPROM93C46 eeprom;
    ss_video_timing_t timing;
    // Kept, because their calculation needs two 64-bit divisions each.
    double line_time = timing.line_period(), pixel_time = timing.pixel_period();
    double now = 0, blank_origin = 0, next_blank = 0, next_picture = 0, next_latch = 0;
    double next_interrupt = 0, next_raster = 0;
    uint64_t frames = 0;
    // Colors of the current registers: for a pixel of eight bits, and for one
    // of four bits that goes through the attribute controller's palette.
    std::array<uint32_t, 256> render_dac_colors{};
    std::array<uint32_t, 16> render_attribute_colors{};
    bool render_colors_valid = false;
    // Tables that the draw functions use: the two above, or with draw_indexes
    // set, tables that give an index for final_color() in place of a color. An
    // index has zero in its high eight bits, and a color $FF.
    uint32_t const *dac_colors = nullptr, *attribute_colors = nullptr;
    bool draw_indexes = false;
    enum : uint32_t { ATTRIBUTE_INDEX = 0x100, DAC_INDEX = 0x200, OVERSCAN_INDEX = 0x300 };
    uint32_t final_color(uint32_t pixel);
    // Color of an index that goes to the Bt481 without the attribute
    // controller's plane enable register.
    uint32_t dac_color(uint8_t index) const {
        return draw_indexes ? DAC_INDEX | index : ramdac.pixel_select(index).value;
    }

    // A program can change registers and VRAM while the beam draws the picture.
    // Before each change that shows, the pixels that the beam has passed are
    // drawn into beam_pixels, from the old contents. All other pixels are drawn
    // at the end of the picture. So a program that changes nothing during the
    // picture needs only one drawing for each frame.
    //
    // A pixel gets its color some time after the chip has read its VRAM. So
    // after a VRAM write, the last pixels in beam_pixels can still be indexes
    // for final_color().
    //
    // drawn counts the pixels in beam_pixels, and colored those of them that
    // have their color. Both count in the order of the beam, without the
    // blanking. An interlaced frame has its even rows first.
    std::vector<uint32_t> beam_pixels;
    int drawn = 0, colored = 0;
    // True from the end of the picture to the end of the frame: frame_pixels
    // then has the picture of this frame.
    bool finished = false;
    // True if registers or shown bytes changed since the start of this frame,
    // and during the frame before. Without changes in both, this picture is the
    // same as the last one, and nothing is drawn.
    bool changed = true, changed_before = true;
    // Nothing is drawn if no one has asked for a picture for three frames, as
    // with a hidden monitor, or in the rest of a frame after a mode change.
    // last_request is the time of the last call of completed_frame().
    bool drawing = true;
    double last_request = 0;
    // Row of the picture for a number in the order of the beam.
    int picture_row(int number) const {
        int const field_rows = timing.height / 2;
        return !timing.interlaced ? number : number < field_rows ? number * 2 : (number - field_rows) * 2 + 1;
    }
    // Position in the frame, in output pixels with the blanking and both
    // fields: of the CRTC's count, and of the pixel that goes into the Bt481.
    // Both can be negative: the display FIFO reads the first line before the
    // frame starts, and the output comes after the count.
    int crtc_position() const;
    int output_position() const { return crtc_position() - output_delay(); }
    int output_delay() const;
    // How many pixels of the picture come before a position in the frame.
    int pixels_before(int position) const;
    void begin_picture();
    void finish_picture();
    // Draw the pixels from to end (as in drawn) of the picture.
    void draw_pixels(ss_video_buffer_t surface, int from, int end);
    // Draw all pixels before read into beam_pixels. Those before output get
    // their color too.
    void draw_to(int read, int output);
    // Call before_color_change() before a write that changes only colors, and
    // before_picture_change() before any other write that changes the picture.
    void before_color_change();
    void before_picture_change();
    // Call this after a change of the panning. It applies to the rows that the
    // CRTC has not started.
    void panning_changed();
    // While the Bt481 moves a color between its registers and its palette, its
    // outputs keep their color (L481A_C p. 8).
    //
    // Guess: for one pixel. The palette gives a color in each pixel clock, so
    // one clock is enough to store or read one. Its data sheet gives only a
    // limit: less than six pixel clocks, the time from one access to the next
    // (p. 36).
    static constexpr int HELD_PIXELS = 1;
    void hold_output();
    // Eight bits of the pixel that goes into the Bt481 when the output is at
    // pixel x of raster line y. A negative x is a pixel of the line before,
    // because the output is some pixels behind the CRTC's count.
    uint8_t output_pixel(int x, int y);
    // Eight bits of a pixel, from the current registers and VRAM. Most modes
    // need render_part() for this. But if simple_pixels() is true, the pixel is
    // just a byte or four bits of the VRAM, and pixel_index() is faster.
    // pixel_index(y, x) also works in all modes with a hardware cursor, which
    // inverts these bits.
    bool simple_pixels() const {
        return packed() || (gc.alpha_dis && char_dots() == 8 && !(attribute.data[0x10] & 2) &&
                            (gc.shift256 ? bool(attribute.data[0x10] & 0x40) : !gc.shift_reg));
    }
    uint8_t pixel_index(int y, int x) const;
    struct scan_row_t;
    uint8_t pixel_index(scan_row_t const &row, unsigned dot) const;

    // Where the picture gets the bytes of a displayed row. address is the
    // CRTC's address count, scan the row in the character, and repeat how many
    // times the line has been shown before. Below the line compare value, the
    // address starts again at zero. splits counts how many times that happened
    // in the frame: a program that changes the value can have more than one.
    // pan is attribute register $13 from the start of the row: it has no
    // retrace latch, so a write shows from the next row (IBM VGA/XGA TRM p.
    // 2-95).
    struct scan_row_t {
        uint32_t address;
        unsigned scan, repeat, splits;
        uint8_t pan;
    };
    // Rows of this frame. Rows after the first rows_valid ones, in the order of
    // the beam, must be calculated again, because a register has changed.
    std::vector<scan_row_t> rows;
    int rows_valid = 0;
    void update_rows();
    // Go from line field_line of a field to its next line: count the repeats,
    // the rows of the character and the split.
    void next_scan_row(scan_row_t &row, unsigned field_line) const;

    // Part of the VRAM, in display order.
    struct range_t {
        uint32_t first, size;
        bool contains(uint32_t address) const { return address - first < size; }
    };
    // A change of a byte in this range can change the picture of this frame.
    range_t watched{0, 0};
    // Part of the VRAM that the rows with these address counts show.
    range_t shown_range(uint32_t low, uint32_t high) const;
    // Bytes that the rows show from the first one that isn't drawn yet to
    // near_row, in the order of the beam. Until the time that follow_beam()
    // returned, the beam doesn't go past near_row.
    range_t near{0, 0};
    int near_row = 0;
    // In text, a byte in plane 2 can be in a font, which all rows show.
    bool near_font = false;
    bool font_byte(uint32_t address) const { return near_font & ((address & 3) == 2); }
    range_t shown_rows(int first, int last) const;
    // Until the next follow_beam(), any write can change the picture.
    void watch_all_vram();
    // Call this before a byte in near changes. If the chip has already read
    // this byte for the picture, it draws the pixels that it has read.
    void before_vram_change(uint32_t address);
    // How many pixels of the picture show the byte at this address as it was
    // when the DRAM had read this many words of its line. Only text needs the
    // address: the chip reads a character first and its font one word later, so
    // a new byte in the font can still change a pixel that a new character
    // can't.
    int pixels_read(int words, uint32_t address) const;
    // Bytes that changed in the blanking before a row, after the FIFO had read
    // a part of it. panning_changed() needs the old ones to draw this part
    // again.
    struct early_write_t {
        uint32_t address;
        uint8_t old;
        int words; // that the DRAM had read of this row
    };
    std::vector<early_write_t> early_writes;
    int early_row = 0;
    // Timing of the DRAM. Its 40 MHz clock and the Z180's come from two
    // crystals, so a real card has another distance between them after each
    // power-on. Here it is always DRAM_PHASE seconds, from the reset to
    // dram_epoch, so that a program runs the same way each time.
    static constexpr double DRAM_PHASE = 7e-9;
    OTI087DRAM dram;
    double dram_epoch = DRAM_PHASE;
    // Converts a time to clocks of the DRAM.
    double dram_clock(double seconds) const { return (seconds - dram_epoch) * OTI087DRAM::CLOCK_HZ; }
    void set_up_dram(uint64_t tick);
    unsigned timed_wait(uint32_t address, bool write, uint64_t tick);
    OTI087DRAM::Place dram_place(uint32_t address, bool write) const;
    // Call dram_changed() with each change of a value that set_up_dram() uses.
    // The next access to the VRAM then calls set_up_dram() first.
    bool dram_valid = false;
    void dram_changed() {
        dram.finish_write();
        dram_valid = false;
    }
    double tick_seconds = 1; // half a PHI
    unsigned board_waits = 0;
    // How many output pixels later than the display enable of the CRTC the
    // picture starts (display enable skew).
    int display_skew() const {
        return crtc.disp_enable_skew * char_dots() * horizontal_multiplier() / pixel_divisor();
    }
    // Start of the horizontal blanking in a line, in output pixels.
    int blank_position() const {
        return crtc.horz_blank_start * char_dots() * horizontal_multiplier() / pixel_divisor() % timing.total_width;
    }
    // Position in the frame where the line starts that the FIFO reads now. In
    // the horizontal blanking, this is already the next line.
    int fifo_line() const;
    // Seconds until the FIFO starts to read the next frame.
    double time_until_picture() const { return time_until_pos(timing.total_height - 1, blank_position()); }
    // Address in a plane for a value of the CRTC's address count and a row in
    // the character.
    uint32_t display_address(uint32_t counter, unsigned row_scan) const;
    // How many characters show one address of the CRTC, as a power of two
    unsigned count_shift() const { return crtc.div4 ? 2 : crtc.div2 ? 1 : 0; }
    uint32_t character_address(const scan_row_t &row, unsigned character) const;
    // What a character of a graphics mode shows: a byte of each plane, and how
    // many characters have passed since the chip loaded these bytes. Its shift
    // registers are connected in a chain. So after each character, register 0
    // has the bits of register 1, 1 those of 2, and 2 those of 3 (Chips and
    // Technologies 82C450 data book, p. 55), which shifts a color index right
    // by one.
    //
    // Guess: register 3 gets zeros. No mode of the firmware uses this.
    struct load_t {
        uint8_t bytes[4];
        unsigned later;
    };
    load_t load(const scan_row_t &row, unsigned character) const;
    unsigned characters_since_load(unsigned character) const;
    void prepare_render_colors();
    // How many pixels the row moves to the left. A program can switch this off
    // below the split.
    unsigned horizontal_pan(const scan_row_t &row) const;
    // A CRTC can count each line two times (mode control bit 2, sldiv). Its
    // vertical total register has the total minus two (IBM VGA/XGA TRM, CRTC
    // vertical total and mode control registers).
    unsigned vertical_divisor() const { return crtc.sldiv ? 2 : 1; }
    unsigned field_total() const { return (crtc.vert_total + 2) * vertical_divisor(); }
    // Dots of a character, eight or nine (sequencer register 1 bit 0). IBM
    // recommends eight in graphics (p. 2-50). But with nine, a graphics mode
    // can show 360 pixels in a shorter line, as in Sequential Systems'
    // SECOND/MISC/XXX disk mode file.
    unsigned char_dots() const { return (sequencer.data[1] & 1) ? 8 : 9; }
    // Raster line after the end of the picture. In an interlaced mode, the beam
    // does the complete even field first, with its blanking, and then the odd
    // one, so this is the end of the odd field's picture.
    unsigned active_end_line() const {
        return timing.interlaced ? (timing.total_height + timing.height) / 2 : timing.height;
    }
    void vertical_interrupt();
    // Set the time of the next raster event. An access then has to compare only
    // this time and the EEPROM's.
    void update_raster_deadline();
    std::vector<uint32_t> frame_pixels;
    int present_top = 0, present_bottom = -1;
    void present_rows(int top, int bottom);
    // For a packed mode, the bytes and the colors that the rows of frame_pixels
    // came from. A row is drawn again only if one of them is different.
    // packed_valid is false for a row that has no bytes here.
    std::vector<uint8_t> packed_source, packed_row, packed_valid;
    std::array<uint32_t, 256> packed_palette{};
    uint8_t packed_command = 0;
    bool packed_asleep = false;
    // Border colors that the monitor shows. Each part goes to the position end
    // in the frame, and the last one to its end.
    using BorderChange = CardMonitorRaster::BorderChange;
    std::vector<BorderChange> border;
    // Parts that the beam has drawn since the position border_start, in the
    // order of the beam. A monitor gets them with the picture.
    std::vector<BorderChange> new_border;
    int border_start = 0;
    void border_to(int position);
    void present_border();

    // True if the chip is enabled and answers at its ports and its memory
    // (databook pp. 29-30).
    bool enabled() const { return (enable & 1) && (setup & 0x18) == 8; }
    // False while the sequencer is in reset or its Screen Off bit is set. Then
    // the Z180 has all the time of the VRAM (IBM pp. 2-48, 2-49).
    bool sequencer_shows() const { return (sequencer.data[0] & 3) == 3 && !(sequencer.data[1] & 0x20); }
    // Calculate the raster and the times of its events from the registers (Oak
    // pp. 39-40; IBM VGA/XGA TRM, CRTC registers).
    void recompute_params();
    // Set an event's next time, delay seconds from now.
    void reschedule(double &event, double delay) const;
    // Set the time at which the chip takes a new start address (Oak pp. 39-40).
    void schedule_display_latch();
    void display_latch();
    // Drive the EEPROM's pins from extended $18 or $06 (Oak p. 41).
    void eeprom_update();
    // Levels of the clock select pins CSEL3-0 (Oak pp. 40-41).
    uint8_t csel_pins() const;
    // Output pixels for each dot of a character, before pixel_divisor().
    unsigned horizontal_multiplier() const;
    // Clocks per output pixel.
    unsigned pixel_divisor() const;
    // Start address from the VGA registers and the Oak's higher bits (Oak pp.
    // 39-40).
    uint32_t latch_start_addr();
    // Extended $14 bit 7: a frame has two fields, with the even and the odd
    // lines (databook pp. 39-40).
    bool get_interlace_mode() const { return ext[0x14] & 0x80; }
    // True if output pixel x of raster line y is in the vertical retrace pulse,
    // which can continue past the end of the frame.
    bool vertical_retrace(int x, int y);
    // Positions of the beam at which a signal is on: size positions from first
    // on. If the signal is still on at the end of the line or the field, it
    // continues at the start, for the positions below wrapped.
    struct span_t {
        unsigned first = 0, size = 0, wrapped = 0;
        bool contains(unsigned n) const { return (n - first < size) | (n < wrapped); }
    };
    // input_status() must be fast, so it uses three steps, and each one is
    // calculated again only when it can have changed:
    // 1. update_beam_spans() converts the registers to positions of the beam,
    //    after a register change.
    // 2. set_beam() finds the line of the beam and what is the same on all of
    //    it, at the start of a line and after each event of the chip.
    // 3. Each read then only calculates the pixel in this line.
    struct {
        span_t blank_x;    // output pixels
        span_t blank_y;    // raster lines of a field
        span_t retrace[2]; // even and odd field, in pixels from its start
        int shown_lines = 0, field_lines = 1; // lines of a field with a picture, all lines
        int end_position = 0; // of the last picture line's end in the frame
        int output_delay = 0; // output_delay()
        int skew = 0;         // display_skew()
        bool interlaced = false;
    } beam_spans;
    bool beam_spans_valid = false;
    struct {
        // These values are good from tick up to end. With end = 0, the next
        // read calls set_beam() again.
        uint64_t tick = 0, end = 0;
        int64_t x = 0;    // pixel in the line at tick, with 32 bits after the point
        int y = 0;        // raster line in the frame
        int position = 0; // pixels from the start of the field to this line
        int number = 0;   // pixels of the picture before this line
        // Status bits that are the same on the whole line. If the retrace
        // starts or ends in this line (retrace_edge), its bit is not here.
        uint8_t status = 0;
        bool retrace_edge = false;
        bool odd = false;    // field
        bool dark = false;   // line in the vertical blanking
        bool simple = false; // pixel_index() can give its pixels, moved by pan
        unsigned pan = 0;
    } beam;
    // What is different for each pixel of a line. HIDDEN: the CRTC's count is
    // outside the picture (status bit 0). The others are about the output,
    // which is some pixels behind the count: it is in the blanking (BLANK),
    // still in the line before (PREVIOUS_LINE), or beside the picture (BORDER).
    enum : uint8_t { HIDDEN = 1, BLANK = 2, PREVIOUS_LINE = 4, BORDER = 8 };
    std::vector<uint8_t> beam_columns;
    int64_t tick_pixels = 0; // pixels in a tick, with 32 bits after the point
    void set_beam(uint64_t tick);
    void update_beam_spans();
    // Base of the CRTC ports: $3Bx for monochrome or $3Dx for color
    // (Miscellaneous Output bit 0).
    uint16_t get_crtc_port() const { return miscellaneous_output & 1 ? 0x3d0 : 0x3b0; }
    // Read or write the extended register that index selects (pp. 31-46).
    // Reading $36 also moves to the next byte of the latch.
    uint8_t extended_r();
    void extended_w(uint8_t data);
    uint8_t dac_r(uint8_t rs) {
        if (ramdac.moves_color(rs, false))
            hold_output();
        return ramdac.vga_r(rs);
    }
    void dac_w(uint8_t rs, uint8_t data) {
        if (ramdac.display_write(rs)) {
            if ((rs & 3) == 1)
                before_color_change();
            else
                before_picture_change();
        }
        if (ramdac.moves_color(rs, true))
            hold_output();
        uint8_t command = ramdac.command_r();
        ramdac.vga_w(rs, data);
        if (command != ramdac.command_r())
            recompute_params();
    }
    void crtc_write(uint8_t data);
    void gc_write(uint8_t data);
    void attribute_write(uint8_t data);
    void sequencer_write(uint8_t data);
    // Pitch of the rows, in the address units of the mode.
    uint16_t offset() const;
    uint8_t rotate_right(uint8_t value) const { return (value >> gc.rotate_count) | (value << (8 - gc.rotate_count)); }
    // Oak $21 bits 3:2 = 01 selects a packed mode (databook p. 42).
    bool packed() const { return (ext[0x21] & 12) == 4; }
    // A write in a packed mode stores the wide latch or an expanded pattern.
    bool half_store() const { return packed() && ((ext[0x30] & 8) || (ext[0x30] & 3) == 1); }
    // Byte of a latch that a write uses for byte pos of an eight-byte group.
    // Extended register $22 selects the latch (Oak p. 42):
    // - Bit 4 set: the Oak's eight-byte latch, whose halves bit 5 swaps, so that
    //   a copy also works if its source and its destination are in different
    //   halves.
    // - Bit 4 clear and bit 0 set, in write mode 1: one byte of this latch,
    //   which bits 2:0 of the address select.
    // - Both clear: the VGA's four latches.
    uint8_t latch_byte(unsigned pos, uint32_t address) const;
    bool scan_test() const { return (ext[3] & 0x87) == 0x85; }
    // True if the chip's memory window has this address. offset is then the
    // address in the VRAM, from the read bank or the write bank (Oak pp.
    // 42-46).
    bool decode_memory(uint32_t address, bool write, uint32_t &offset) const;
    void update_memory_mapping();
    // Place in memory for an address in display order. Each block of 256 KiB is
    // stored as four planes of 64 KiB, the layout of the VGA modes.
    static uint32_t storage_address(uint32_t linear) {
        return (linear & 0xc0000) | ((linear & 3) << 16) | ((linear >> 2) & 0xffff);
    }
    // Addresses above $FFFFF select a second bank of DRAM (RASHn), which this
    // card doesn't have (Oak p. 22; second-sight-reference
    // docs/15-oak-drawing.md, "Hardware scrolling"). They don't mirror the
    // first bank.
    //
    // Guess: a read there gives $FF. No chip drives the data lines then, so a
    // real card can give any value.
    uint8_t linear_byte(uint32_t address) const {
        return address < VRAM_SIZE ? memory[storage_address(address)] : 0xff;
    }
    void linear_byte_w(uint32_t address, uint8_t data);
    // With chain-4 on, the low two address bits select the plane.
    uint32_t chain4_address(uint32_t address) const;
    // In odd/even mode with the chain bit set, another address bit takes the
    // place of bit 0 (IBM pp. 2-84, 2-86).
    // Guess: bit 16, as in the address counter of the CRTC with its 64 KiB
    // setting. IBM doesn't name it.
    uint32_t odd_even_address(uint32_t address) const;
    // Read in a VGA mode. It loads all four latches; read mode 1 returns the
    // result of the color compare (IBM VGA graphics controller read modes).
    uint8_t planar_r(uint32_t address);
    void planar_w(uint32_t address, uint8_t data);
    // Write in a packed mode, with the Oak's latch, pixel mask and color
    // expansion (Oak pp. 42-46).
    void packed_w(uint32_t address, uint8_t data);
    // What a VGA write makes of one byte: data is the Z180's byte and saved the
    // byte in the latch. Writes with the Oak's wide latch follow the same
    // rules: Oak's own Windows driver draws XOR with it (second-sight-reference
    // docs/15-oak-drawing.md, "The standard VGA graphics controller").
    uint8_t vga_write_byte(unsigned plane, uint8_t data, uint8_t saved) const {
        return uint8_t(vga_write_word(data, saved * 0x01010101U) >> (8 * plane));
    }
    // vga_write_byte() for the four planes together, plane 0 in the low byte
    uint32_t vga_write_word(uint8_t value, uint32_t saved) const {
        // $FF in the byte of each plane whose bit is set
        static constexpr auto planes = [] {
            std::array<uint32_t, 16> words{};
            for (unsigned n = 0; n != 16; ++n)
                for (unsigned p = 0; p != 4; ++p)
                    words[n] |= (n >> p & 1) * (0xffU << (8 * p));
            return words;
        }();
        uint32_t data = value * 0x01010101U, mask = gc.bit_mask * 0x01010101U;
        if (gc.plain_write)
            return data;
        switch (gc.write_mode) {
            case 0: {
                uint32_t const set = planes[gc.enable_set_reset & 15];
                data = (rotate_right(value) * 0x01010101U & ~set) | (planes[gc.set_reset & 15] & set);
                break;
            }
            case 1:
                return saved;
            case 2:
                data = planes[value & 15];
                break;
            case 3:
                mask &= rotate_right(value) * 0x01010101U;
                data = planes[gc.set_reset & 15];
                break;
        }
        switch (gc.logical_op) {
            case 1: data &= saved; break;
            case 2: data |= saved; break;
            case 3: data ^= saved; break;
        }
        return (data & mask) | (saved & ~mask);
    }
    void draw_packed(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    // Faster way to finish the picture of a packed mode in frame_pixels: it
    // draws only the rows that changed. Returns false if it can't draw this
    // picture, and the caller must use draw_pixels().
    bool finish_packed();
    void render_part(ss_video_buffer_t surface, ss_video_rect_t clip);
    template<bool Test> void draw_text(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    void draw_scan_test(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    // Nine: characters have nine dots.
    template<bool Nine> void draw_planar(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    template<bool Nine> void draw_vga256(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    template<bool Nine> void draw_cga(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    // Oak hardware cursor, 64 x 64 pixels with two bits for each (Oak pp.
    // 44-46).
    void draw_cursor(ss_video_buffer_t &surface, const ss_video_rect_t &clip);
    // True if the output pixel x,y is in the blanking.
    bool blanked(int x, int y) {
        if (!beam_spans_valid)
            update_beam_spans();
        return beam_spans.blank_x.contains(x) || beam_spans.blank_y.contains(unsigned(y) >> beam_spans.interlaced);
    }
    // True if the blanking covers a part of the picture, which no normal mode
    // does.
    bool blank_in_picture = false;
    // Eight bits that the attribute controller makes of a pixel of four bits,
    // and their color.
    uint8_t attribute_index(uint8_t index) const;
    VideoColor attribute_color(uint8_t index) const { return ramdac.pixel_select(attribute_index(index)); }
public:
    // Registers for the port reads and the debugger. These functions change
    // nothing in the chip (IBM VGA/XGA TRM pp. 2-64 to 2-95).
    uint8_t crtc_read(unsigned offset) const;
    uint8_t sequencer_read(uint8_t offset) const { return sequencer.data[offset]; }
    uint8_t gc_read(unsigned offset) const;
    uint8_t attribute_read(unsigned offset) const;
    const auto &crtc_state() const { return crtc; }
    // Blanking at the output, in characters and lines. It starts one later than
    // the blank start registers say (IBM VGA/XGA TRM p. 2-73 for the lines),
    // and it ends where the low bits of the count are equal to the end
    // registers. With the registers of IBM's 640 x 480 mode this gives IBM's
    // timing: 8 border dots and 8 border lines at each side, 18 characters and
    // 29 lines of blanking (IBM PS/2 Video Subsystem, Oct 1990, Figs. 106, 108
    // and 109).
    unsigned horizontal_blank_first() const { return crtc.horz_blank_start + 1u; }
    unsigned horizontal_blank_length() const {
        unsigned const n = (crtc.horz_blank_end - crtc.horz_blank_start) & 63;
        return n ? n : 64;
    }
    unsigned vertical_blank_first() const { return crtc.vert_blank_start + 1u; }
    unsigned vertical_blank_length() const {
        unsigned const n = (crtc.vert_blank_end - crtc.vert_blank_start) & 255;
        return n ? n : 256;
    }
    bool vga_monitor() const { return vga_cable; }
};
