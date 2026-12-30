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
 *   SSCard calls advance() before each access of the Z180. Times are in
 *   emulated seconds. Each period is a whole number of attoseconds (10^-18
 *   seconds), so that all video times round in the same way.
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
    int hpos() const;
    int vpos() const;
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
    // Byte at an address in display order, for the debugger. Banks and latches
    // have no part in this.
    uint8_t mem_linear_r(uint32_t address) const { return linear_byte(address); }
    void mem_linear_w(uint32_t address, uint8_t data) { linear_byte_w(address, data); }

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
    // True if the write cache is on, which makes VRAM writes shorter (extended
    // $22 bit 3, databook p. 42).
    bool write_cache_enabled() const { return ext[0x22] & 8; }
    // True if the chip requests an interrupt at the end of the picture (CINT).
    bool cint_r() const { return crtc.irq_latch && !crtc.irq_disable; }
    // Levels of the sync pins.
    int vsync_r();
    int hsync_r() const;
    // True if a sync pulse is low at its pin. vsync_r() explains extended $03
    // bit 5.
    bool hsync_negative() const { return miscellaneous_output & 0x40; }
    bool vsync_negative() const { return ((miscellaneous_output >> 7) ^ (ext[3] >> 5)) & 1; }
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
    Bt481 &dac() { return ramdac; }
    const Bt481 &dac() const { return ramdac; }
    // Overscan (border) color.
    VideoColor border_color() const { return ramdac.pixel_select(attribute.data[0x11]); }
    SerialEEPROM93C46 &serial_eeprom() { return eeprom; }

    // Draw the part clip of the picture from the current registers and VRAM.
    void render(ss_video_buffer_t surface, ss_video_rect_t clip);
    // Draw the picture of this frame. If registers or the start address changed
    // during the frame, each part of the picture gets the values that it had.
    void render_frame(ss_video_buffer_t surface);
    // Picture of this frame, timing.width x timing.height opaque pixels, for
    // the monitor. top and bottom are the first and last row that changed since
    // frame_taken(); bottom < top means none. border_changes has the border
    // colors of the frame, or is null if there was only one. All pointers are
    // good until the next call.
    struct frame_t {
        const uint32_t *pixels;
        int top, bottom;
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
    uint8_t test_data = 0xff;
    bool packed_scanout = false;
    bool rendering_snapshot = false;
    bool output_divider = false, vga_cable = true;
    Bt481 ramdac;
    SerialEEPROM93C46 eeprom;
    ss_video_timing_t timing;
    // Kept, because their calculation needs two 64-bit divisions each.
    double line_time = timing.line_period(), pixel_time = timing.pixel_period();
    double now = 0, blank_origin = 0, next_frame = 0, next_blank = 0, next_line_zero = 0, next_latch = 0;
    double next_interrupt = 0, next_raster = 0;
    uint64_t frames = 0;
    // From raster line line on, the picture starts at this address.
    struct start_change_t {
        int line;
        uint32_t address;
    };
    std::vector<start_change_t> starts;
    // Display registers from before a write that changed the picture during the
    // frame. At the end of the frame each part of the picture is drawn with its
    // own registers. There is no such copy of the VRAM, so the picture shows
    // what the VRAM has at the end.
    struct display_registers_t {
        sequencer_t sequencer;
        crtc_t crtc;
        graphics_t gc;
        attribute_t attribute;
        std::array<uint8_t, 128> ext;
        Bt481 dac;
        uint8_t setup, enable, test_data;
    };
    // position: end of the part of the frame with these registers, in output
    // pixels in the order of the beam, with the blanking and both fields.
    struct display_change_t {
        int position;
        display_registers_t registers;
    };
    std::vector<display_change_t> display_changes;
    // Colors for the part that is drawn now.
    std::array<uint32_t, 256> render_dac_colors{};
    std::array<uint32_t, 16> render_attribute_colors{};
    bool render_colors_valid = false;
    // Where the picture gets the bytes of a displayed row. address is the
    // CRTC's address count, scan the row in the character, and repeat how many
    // times the line has been shown before. Below the line compare value
    // (split), the address starts again at zero. pan is attribute register $13
    // from the start of the row: it has no retrace latch, so a write shows from
    // the next row (IBM VGA/XGA TRM p. 2-95).
    struct scan_row_t {
        uint32_t address;
        unsigned scan, repeat;
        bool split;
        uint8_t pan;
    };
    // Row for the draw functions while render_changes() runs. If it is null,
    // they calculate the row from its number.
    const scan_row_t *render_row = nullptr;
    display_registers_t display_registers() const;
    void display_registers(const display_registers_t &state);
    // Call this before a write that changes the picture: it keeps the current
    // registers for the part that the beam has drawn.
    void record_display_change();
    // Draw each part of the picture with its own registers.
    void render_changes(ss_video_buffer_t surface);
    // State for row y of the picture. In an interlaced mode, even rows are from
    // one field and odd rows from the other.
    scan_row_t scan_row(unsigned y) const;
    // Go from line field_line of a field to its next line: count the repeats,
    // the rows of the character and the split.
    void next_scan_row(scan_row_t &row, unsigned field_line) const;
    // Address in a plane for a value of the CRTC's address count and a row in
    // the character.
    uint32_t display_address(uint32_t counter, unsigned row_scan) const;
    // Address in a plane for a character of the row. Shifts are powers of two:
    // how many characters pass for each address count, and how many bytes are
    // loaded together (IBM VGA/XGA TRM pp. 2-49, 2-50, 2-75).
    uint32_t serializer_address(const scan_row_t &row, unsigned character, unsigned count_shift,
                                unsigned load_shift) const;
    unsigned serializer_load_shift() const;
    unsigned serializer_count_shift() const { return crtc.div4 ? 2 : crtc.div2 ? 1 : 0; }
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
    // Last picture of a packed mode and the bytes that it came from. A row is
    // drawn again only if its bytes or the colors are different.
    std::vector<uint8_t> packed_source, packed_row;
    // Address of each row. They are good while the registers in
    // packed_address_state (pitch, split, preset row, interlace) stay the same.
    std::vector<uint32_t> packed_addresses;
    std::array<uint32_t, 10> packed_address_state{};
    bool packed_addresses_valid = false;
    bool packed_rows_in_memory = true;
    std::array<uint32_t, 256> packed_palette{};
    int packed_width = 0, packed_height = 0;
    uint8_t packed_command = 0;
    bool packed_valid = false, packed_asleep = false;
    int present_top = 0, present_bottom = -1;
    std::vector<CardMonitorRaster::BorderChange> border_changes;

    // True if the chip is enabled and answers at its ports and its memory
    // (databook pp. 29-30).
    bool enabled() const;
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
    // True if the beam is in the vertical retrace pulse, which can continue
    // past the end of the frame.
    bool vertical_retrace();
    // Base of the CRTC ports: $3Bx for monochrome or $3Dx for color
    // (Miscellaneous Output bit 0).
    uint16_t get_crtc_port() const { return miscellaneous_output & 1 ? 0x3d0 : 0x3b0; }
    // Read or write the extended register that index selects (pp. 31-46).
    // Reading $36 also moves to the next byte of the latch.
    uint8_t extended_r();
    void extended_w(uint8_t data);
    void dac_w(uint8_t rs, uint8_t data) {
        if (ramdac.display_write(rs))
            record_display_change();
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
    // Byte that a VGA write stores in a plane: from the write mode, the plane's
    // read latch and the masks (IBM VGA graphics registers).
    uint8_t vga_latch_write(int plane, uint8_t data);
    uint8_t rotate_right(uint8_t value) const { return (value >> gc.rotate_count) | (value << (8 - gc.rotate_count)); }
    // Oak $21 bits 3:2 = 01 selects a packed mode (databook p. 42).
    bool packed() const { return (ext[0x21] & 12) == 4; }
    bool scan_test() const { return (ext[3] & 0x87) == 0x85; }
    // True if the chip's memory window has this address. offset is then the
    // address in the VRAM, from the read bank or the write bank (Oak pp.
    // 42-46).
    bool decode_memory(uint32_t address, bool write, uint32_t &offset) const;
    void update_memory_mapping();
    // Place in memory for an address in display order.
    uint32_t storage_address(uint32_t address) const;
    uint8_t linear_byte(uint32_t address) const;
    void linear_byte_w(uint32_t address, uint8_t data);
    // With chain-4 on, the low two address bits select the plane.
    uint32_t chain4_address(uint32_t address) const;
    // Read in a VGA mode. It loads all four latches; read mode 1 returns the
    // result of the color compare (IBM VGA graphics controller read modes).
    uint8_t planar_r(uint32_t address);
    void planar_w(uint32_t address, uint8_t data);
    // Write in a packed mode, with the Oak's latch, pixel mask and color
    // expansion (Oak pp. 42-46).
    void packed_w(uint32_t address, uint8_t data);
    // What a VGA write makes of one byte: data is the Z180's byte and saved the
    // byte in the latch. For the Oak's wide latch the same rules are used,
    // which no document states (second-sight-reference docs/15-oak-drawing.md,
    // "The latch: copying 4 pixels per access").
    uint8_t vga_write_byte(unsigned plane, uint8_t data, uint8_t saved) const {
        auto bit = [](unsigned value, unsigned n) { return (value >> n) & 1; };
        if (gc.plain_write)
            return data;
        uint8_t mask = gc.bit_mask;
        switch (gc.write_mode) {
            case 0:
                data = bit(gc.enable_set_reset, plane) ? (bit(gc.set_reset, plane) ? 0xff : 0) : rotate_right(data);
                break;
            case 1:
                return saved;
            case 2:
                data = bit(data, plane) ? 0xff : 0;
                break;
            case 3:
                mask &= rotate_right(data);
                data = bit(gc.set_reset, plane) ? 0xff : 0;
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
    // Faster way to draw a picture of a packed mode: it draws only the rows
    // that changed. Returns false if it can't draw this picture, and the caller
    // must use render().
    bool render_packed_frame(ss_video_buffer_t surface);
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
    bool blanked(int x, int y) const;
    VideoColor attribute_color(uint8_t index) const;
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
