/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Dirk Best.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Brooktree Bt481, Second Sight's RAMDAC: it makes colors from the Oak's
 *   pixels, with a palette or directly from pixels of 15 to 32 bits. Its four
 *   overlay inputs, which can replace the color of a pixel, are zero on this
 *   card.
 *
 *   Sources: Brooktree Bt481A datasheet L481A_C pp. 6-8 (palette and pixel
 *   formats), 14-20 (masks and command registers):
 *   https://imrad.com.ua/userdata/modules/productFiles/JgfPJxY2_BT481AKPJ110.pdf
 */

#pragma once
#include <cstdint>
#include <array>

// Opaque ARGB8888 host color.
struct VideoColor {
    uint32_t value;
    constexpr VideoColor(uint32_t value = 0xff000000) : value(value) {}
    constexpr VideoColor(uint8_t r, uint8_t g, uint8_t b)
        : value(0xff000000u | (uint32_t(r) << 16) | (uint32_t(g) << 8) | b) {}
    constexpr uint8_t r() const { return value >> 16; }
    constexpr uint8_t g() const { return value >> 8; }
    constexpr uint8_t b() const { return value; }
    constexpr operator uint32_t() const { return value; }
};

class Bt481 {
public:
    // A reset doesn't change the palette's colors.
    void reset();
    // Set the current time in absolute emulated seconds, for the recovery from
    // sleep.
    void advance(double seconds) { now = seconds; }
    // Read or write a port of the chip. rs has the low two bits of the VGA
    // port: 0 address for writes ($3C8), 1 color ($3C9), 2 pixel mask ($3C6), 3
    // address for reads ($3C7). While Command A bit 2 is set, the same ports
    // are for the overlay palette and Command A.
    uint8_t vga_r(uint32_t rs);
    void vga_w(uint32_t rs, uint8_t data);
    // True if a write to port rs can change the picture: a mask or command
    // write, or the blue component, which stores the color.
    bool display_write(uint8_t rs) const {
        return (rs & 3) == 2 || ((rs & 3) == 1 && addr_rgb == 2);
    }
    // True if this access moves a whole color between the color registers and
    // the palette (L481A_C p. 6): a read or write of blue, the last component,
    // or a write of a read address, which loads that color.
    bool moves_color(uint8_t rs, bool write) const {
        return (rs & 3) == 1 ? addr_rgb == 2 : write && (rs & 3) == 3;
    }
    // Command register A. This read doesn't count for the hidden access to it
    // (vga_w()).
    uint8_t command_r() const { return cra; }
    // Registers for the debugger (L481A_C pp. 14-20). These reads change
    // nothing in the chip.
    uint8_t command_b() const { return crb; }
    uint8_t pixel_mask() const { return indirect_read(0); }
    bool eight_bit_palette() const { return eight_bit(); }
    uint8_t overlay_pixel_mask() const { return overlay_mask; }
    // An indirect register by its index (L481A_C p. 14).
    uint8_t indirect_read(unsigned offset) const {
        switch (offset) {
            case READ_MASK_REGISTER: return read_mask;
            case OVERLAY_MASK_REGISTER: return overlay_mask_pending;
            case COMMAND_REGISTER_B: return crb;
            case CURSOR_REGISTER: return cursor;
            default: return 0xff;
        }
    }
    unsigned bytes_per_pixel() const;
    // Clocks per output pixel.
    unsigned pixels_per_clock_divisor() const;
    // Clocks from a pixel at the inputs to its color at the output (L481A_C
    // Table 13, pipeline delay).
    unsigned pipeline_clocks() const;
    // Color of an 8-bit pixel. overlay has the four overlay inputs.
    VideoColor pixel_select(uint8_t index, uint8_t overlay = 0) const;
    VideoColor overlay_select(uint8_t index) const;
    // Color of a pixel in the format that Command A selects.
    VideoColor direct_color(uint32_t pixel, uint8_t overlay = 0) const;
    // True if the outputs are black, during sleep and the recovery from it.
    bool asleep() const { return (pin_6_8 && (crb & 1)) || now < recovery_end; }

    // Address register. After a write of a read address it is already one
    // higher, because the chip has loaded the color and moved on.
    uint8_t address_r();
    // Set the address for writes. Its red component comes next.
    void address_w(uint8_t data);
    // Read or write one component of the color, in the order red, green, blue.
    // Writing blue stores the color and moves to the next address.
    uint8_t palette_r();
    void palette_w(uint8_t data);
    // Pixel mask, or while Command A bit 0 is set, the indirect register that
    // address_w() selected. A new overlay mask takes effect at the next write
    // of the pixel mask.
    uint8_t mask_r();
    void mask_w(uint8_t data);
    // Set the address for reads: load its color and move to the next address.
    void address_read_w(uint8_t data);
    // Same functions for the overlay as above for the palette. Addresses 0 to
    // 15 are the 16 overlay colors, 16 to 19 the four cursor colors. Palette
    // and overlay share one address register. While cursor register bit 3
    // selects the Bt482's cursor RAM, a read address loads no color.
    uint8_t overlay_address_r();
    void overlay_address_w(uint8_t data);
    uint8_t overlay_r();
    void overlay_w(uint8_t data);
    void overlay_address_read_w(uint8_t data);
    // Write Command A. It applies from the next access and the next pixel on.
    void command_w(uint8_t data);
    // Direct access to the palette, without the address register.
    VideoColor get_color(unsigned index) const { return palette.at(index); }
    void set_color(unsigned index, VideoColor color) { palette.at(index) = color; }

private:
    // Register bits that this model uses (L481A_C pp. 14-20). Other bits are
    // only stored.
    // - Command A: 7 direct color; 6 pixels of 16 bits, else 15; 5 input on one
    //   clock edge, else on both; 4 pixels of 24 or 32 bits, else of 15 or 16;
    //   2 ports for the overlay palette and Command A; 1 blue in the first
    //   byte, else red (24 and 32 bits); 0 indirect registers at the pixel mask
    //   port.
    // - Indirect registers: 0 pixel mask; 1 overlay mask; 2 Command B; 3 cursor
    //   register of the Bt482.
    // - Command B: 6 overlay also over direct color; 1 color components of
    //   eight bits, else six; 0 sleep.
    static constexpr int READ_MASK_REGISTER = 0, OVERLAY_MASK_REGISTER = 1;
    static constexpr int COMMAND_REGISTER_B = 2, CURSOR_REGISTER = 3;
    uint8_t cra = 0, crb = 0x1e;
    // Color that the color port reads or writes now. addr_rgb: 0 red, 1 green,
    // 2 blue.
    uint8_t color[3] = {};
    uint8_t addr = 0, addr_rgb = 0, indirect_index = 0;
    uint8_t read_mask = 0xff, overlay_mask = 0x0f, overlay_mask_pending = 0x0f;
    uint8_t cursor = 0, hidden_reads = 0;
    // 6*/8 input (pin 2), high on this card.
    bool pin_6_8 = true;
    double now = 0, recovery_end = 0;
    // 256 pixel colors, 16 overlay colors and four cursor colors.
    std::array<VideoColor, 276> palette{};
    // Components of eight bits need both the pin and Command B bit 1 (L481A_C
    // p. 11).
    bool eight_bit() const { return pin_6_8 && (crb & 2); }
    // base is 0 for the pixel palette, 256 for the overlay palette.
    void palette_read_load(unsigned base);
    void command_b_w(uint8_t data);
};
