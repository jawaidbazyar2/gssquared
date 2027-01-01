/*
 *   Checks Second Sight's video chips, the Oak OTI-087X and the Brooktree
 *   Bt481, and the Z180's DMA in the video memory. No firmware and no window.
 *
 *   Expected values come from the documents and are calculated here in a
 *   different way than in the model, for example bit by bit. If the model only
 *   guesses the behavior, the comment at the check says so.
 *
 *   Sources: IBM VGA/XGA Technical Reference, May 1992, chapter 2; Oak OTI-087
 *   databook, February 1993, pp. 29-46 and OTI-087X addendum; Brooktree Bt481A
 *   L481A_C, pp. 6-8 and 14-20; Chips and Technologies 82C450 data book, June
 *   1993, p. 55. Rules from the card's software:
 *   https://github.com/Webifi/second-sight-reference, docs/06-video.md,
 *   docs/14-custom-code.md, docs/15-oak-drawing.md,
 *   docs/reference/oti087-registers.md, firmware/v1.5/src/text.asm and
 *   firmware/v1.5/src/textsetup.asm.
 */
#include "devices/secondsight/ss_card.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

static unsigned checks = 0;
static void equal(uint64_t actual, uint64_t expected, int line) {
    ++checks;
    if (actual != expected) {
        std::fprintf(stderr, "line %d: got %llx, expected %llx\n", line,
                     (unsigned long long)actual, (unsigned long long)expected);
        std::abort();
    }
}
#define EQ(a,b) equal((a),(b),__LINE__)
static void reg(OTI087 &v, unsigned port, unsigned index, unsigned value) {
    v.io_w(port, index); v.io_w(port + 1, value);
}
// Write an indexed register: sequencer, graphics controller, CRTC, Oak.
static void seq(OTI087 &v, unsigned i, unsigned d) { reg(v, 0x3c4, i, d); }
static void gc(OTI087 &v, unsigned i, unsigned d) { reg(v, 0x3ce, i, d); }
static void cr(OTI087 &v, unsigned i, unsigned d) { reg(v, 0x3d4, i, d); }
static void oak(OTI087 &v, unsigned i, unsigned d) { reg(v, 0x3de, i, d); }
static unsigned read(OTI087 &v, unsigned port, unsigned i) {
    v.io_w(port, i); return v.io_r(port + 1);
}
// Write an attribute register. Reading $3DA makes the next write an index, and
// the last write ($20) switches the picture on again.
static void attr(OTI087 &v, unsigned i, unsigned d) {
    v.io_r(0x3da); v.io_w(0x3c0, i); v.io_w(0x3c0, d); v.io_w(0x3c0, 0x20);
}
// Enable the chip and its memory at $A0000, with writes to all four planes (Oak
// pp. 29-31).
static void enable(OTI087 &v) {
    v.io_w(0x46e8, 0x18); v.io_w(0x102, 1); v.io_w(0x46e8, 8);
    v.io_w(0x3c2, 3); seq(v, 0, 3); seq(v, 1, 1); seq(v, 2, 15); seq(v, 4, 6);
    gc(v, 6, 5); gc(v, 8, 255); oak(v, 0x19, 15);
}
static void beam(OTI087 &v, unsigned y, unsigned x = 0) {
    // Without a monitor that asks for pictures, the chip draws nothing.
    v.completed_frame();
    v.advance(v.time() + v.time_until_pos(y, x));
    EQ(v.vpos(), y); EQ(v.hpos(), x);
}
// Go to the time when pixel x of row y goes into the Bt481. In graphics, that is
// 13 dots after its count: two characters of eight dots, less the three dots in
// IBM's DAC (IBM pp. 2-111 and 4-4). When the picture is only 32 pixels wide, a
// pixel has two dots, so this is 6 pixels.
static void output(OTI087 &v, unsigned y, unsigned x) {
    beam(v, y, x + (v.display_timing().width == 32 ? 6 : 13));
}
// Set a small raster: 64 x 8 dots displayed, 160 x 16 with the blanking. packed
// selects the Oak's 8-bit packed mode, else c256 selects the VGA's 256-color
// mode, where a pixel is two dots and the picture 32 pixels wide.
static void mode(OTI087 &v, bool packed = false, bool c256 = true) {
    v.reset();
    enable(v);
    v.io_w(0x3c6, 255);
    cr(v, 0x11, 0); cr(v, 0, 15); cr(v, 1, 7); cr(v, 2, 8); cr(v, 3, 19);
    cr(v, 4, 12); cr(v, 5, 16); cr(v, 6, 14); cr(v, 7, 0x10);
    cr(v, 8, 0); cr(v, 9, 0x40); cr(v, 0x10, 12); cr(v, 0x11, 0x1e);
    cr(v, 0x12, 7); cr(v, 0x13, 4); cr(v, 0x14, 31); cr(v, 0x15, 9);
    cr(v, 0x16, 14); cr(v, 0x17, 0xc3); cr(v, 0x18, 255);
    gc(v, 5, c256 ? 0x40 : 0); oak(v, 0x21, packed ? 4 : 0);
    attr(v, 0x10, c256 && !packed ? 0x41 : 1); attr(v, 0x12, 15);
    attr(v, 0x13, 0);
    for (unsigned i = 0; i < 16; ++i) attr(v, i, i);
    for (unsigned i = 0; i < 256; ++i) v.dac().set_color(i, VideoColor(0, 0, i));
    beam(v, 0);
}
// Picture of this frame. Pixels that the renderer doesn't write keep the value
// $DEADBEEF.
static std::vector<uint32_t> beam_frame(OTI087 &v) {
    const auto &t = v.display_timing();
    std::vector<uint32_t> pixels(t.width * t.height, 0xdeadbeef);
    v.render_frame({pixels.data(), t.width, t.height, t.width});
    return pixels;
}
// Picture of the next frame, which has all changes made until now.
static std::vector<uint32_t> frame(OTI087 &v) {
    beam(v, 0);
    return beam_frame(v);
}
// Palette of mode(): color i has i in its blue component.
static uint32_t color(unsigned i) { return 0xff000000 | i; }

// Byte that a VGA write must store in plane (IBM pp. 2-79 to 2-88), one bit at
// a time. Write mode 1 stores the latch. sr and esr are the set/reset
// registers, mask is the bit mask.
static uint8_t written(unsigned mode, unsigned function, unsigned rotate, unsigned cpu,
                       unsigned plane, unsigned sr, unsigned esr, unsigned mask, unsigned latch) {
    if (mode == 1) return latch;
    unsigned result = 0;
    for (unsigned b = 0; b < 8; ++b) {
        bool old = (latch >> b) & 1;
        bool rotated = (cpu >> ((b + rotate) % 8)) & 1;
        bool source = mode == 0 ? (((esr >> plane) & 1) ? ((sr >> plane) & 1) : rotated)
                    : mode == 2 ? ((cpu >> plane) & 1) : ((sr >> plane) & 1);
        bool selected = ((mask >> b) & 1) && (mode != 3 || rotated);
        bool value = function == 0 ? source : function == 1 ? source && old
                   : function == 2 ? source || old : source != old;
        result |= unsigned(selected ? value : old) << b;
    }
    return result;
}
static void memory_checks() {
    OTI087 v; enable(v);
    const uint8_t latched[] = {0x13, 0x5c, 0xa9, 0xe6};
    for (bool packed : {false, true}) {
        oak(v, 0x21, packed ? 4 : 0); seq(v, 4, packed ? 14 : 6);
        for (unsigned wm = 0; wm < 4; ++wm)
        for (unsigned fn = 0; fn < 4; ++fn)
        for (unsigned rotate = 0; rotate < 8; ++rotate)
        for (unsigned mask : {0U, 0x3cU, 0x81U, 255U})
        for (unsigned maps = 0; maps < 16; ++maps) {
            gc(v, 0, 5); gc(v, 1, 9); gc(v, 3, fn * 8 + rotate); gc(v, 5, wm); gc(v, 8, mask);
            seq(v, 2, maps);
            for (unsigned p = 0; p < 4; ++p) {
                v.mem_linear_w(0x80 + p, latched[p]); v.mem_linear_w(0x100 + p, 0x77);
            }
            v.memory_r(0xa0000 + (packed ? 0x80 : 0x20));
            if (packed) {
                for (unsigned p = 0; p < 4; ++p) v.memory_w(0xa0100 + p, 0x96);
            } else v.memory_w(0xa0040, 0x96);
            for (unsigned p = 0; p < 4; ++p)
                EQ(v.mem_linear_r(0x100 + p), (maps & (1 << p))
                    ? written(wm, fn, rotate, 0x96, p, 5, 9, mask, latched[p]) : 0x77);
        }
        gc(v, 5, 8);
        for (unsigned compare = 0; compare < 16; ++compare)
        for (unsigned care = 0; care < 16; ++care) {
            gc(v, 2, compare); gc(v, 7, care);
            unsigned expected = 0;
            for (unsigned b = 0; b < 8; ++b) {
                bool matches = true;
                for (unsigned p = 0; p < 4; ++p)
                    if ((care & (1 << p)) && (((latched[p] >> b) ^ (compare >> p)) & 1)) matches = false;
                expected |= unsigned(matches) << b;
            }
            EQ(v.memory_r(0xa0000 + (packed ? 0x80 : 0x20)), expected);
        }
    }
    // Reads and writes have their own bank (Oak p. 42). In a planar mode, a
    // bank has 256 KiB: 64 KiB in each plane.
    gc(v, 5, 0); gc(v, 0, 0); gc(v, 1, 0); gc(v, 3, 0); gc(v, 8, 255); seq(v, 2, 15);
    for (bool packed : {false, true}) {
        oak(v, 0x21, packed ? 4 : 0); seq(v, 4, packed ? 14 : 6);
        for (unsigned bank = 0; bank < (packed ? 16U : 4U); ++bank) {
            oak(v, 0x24, bank); v.memory_w(0xa0010, 0x30 + bank);
            unsigned base = bank * (packed ? 0x10000 : 0x40000) + (packed ? 0x10 : 0x40);
            EQ(v.mem_linear_r(base), 0x30 + bank);
        }
        for (unsigned bank = 0; bank < (packed ? 16U : 4U); ++bank) {
            oak(v, 0x23, bank); EQ(v.memory_r(0xa0010), 0x30 + bank);
        }
    }
    oak(v, 0x25, 0); oak(v, 0x21, 0); seq(v, 4, 2); seq(v, 2, 15);
    // Odd/even mode: address bit 0 selects the plane. With the chain bit,
    // address bit 16 then takes its place, so $A0003 is in plane 1 of offset 2
    // (IBM pp. 2-54, 2-84, 2-86).
    gc(v, 6, 7); gc(v, 5, 0x10);
    v.memory_w(0xa0002, 0x61); v.memory_w(0xa0003, 0x72);
    EQ(v.mem_linear_r(8), 0x61); EQ(v.mem_linear_r(9), 0x72);
    EQ(v.memory_r(0xa0002), 0x61); EQ(v.memory_r(0xa0003), 0x72);
    gc(v, 6, 5); v.memory_w(0xa0003, 0x93); EQ(v.mem_linear_r(13), 0x93);
    // Four memory windows (IBM p. 2-86).
    for (unsigned map = 0; map < 4; ++map) {
        const unsigned base[] = {0xa0000, 0xa0000, 0xb0000, 0xb8000};
        const unsigned size[] = {0x20000, 0x10000, 0x8000, 0x8000};
        gc(v, 6, (map << 2) | 1);
        EQ(v.memory_read_selected(base[map]), true); EQ(v.memory_read_selected(base[map]+size[map]-1), true);
        EQ(v.memory_read_selected(base[map]-1), false); EQ(v.memory_read_selected(base[map]+size[map]), false);
    }
    std::puts("PASS IBM VGA memory truth tables, read compare, segments, odd/even and apertures");
}

static void font_address_checks() {
    // Font upload of firmware 1.5 (text.asm copy_user_font, textsetup.asm
    // copy_font_8x16 and copy_font_8x8). Each character has 32 bytes in plane
    // 2, and the font uses the first 8 or 16. Sequencer register 4 bit 2
    // switches odd/even mode off for writes; the chain bit alone must not
    // switch it on (IBM pp. 2-54, 2-84, 2-86).
    std::array<uint8_t, 4096> font;
    for (unsigned glyph = 0; glyph < 256; ++glyph)
        for (unsigned row = 0; row < 16; ++row)
            font[glyph * 16 + row] = row == 0 || row == 15 ? 0x81
                : row == 2 ? glyph : row == 3 ? glyph ^ 255
                : ((glyph << (row % 8) | glyph >> (8 - row % 8)) ^ (row * 29));
    const uint8_t glyph0[] = {0x81,0x1d,0x00,0xff,0x74,0x91,0xae,0xcb,
                             0xe8,0x05,0x22,0x3f,0x5c,0x79,0x96,0x81};
    for (unsigned row = 0; row < 16; ++row) EQ(font[row], glyph0[row]);
    for (unsigned height : {8U, 16U}) for (unsigned map : {0U, 3U}) {
        OTI087 v; enable(v);
        seq(v, 2, 4); seq(v, 4, 6); gc(v, 5, 0); gc(v, 6, (map << 2) | 2);
        gc(v, 4, 2);
        unsigned const base = map == 0 ? 0xa0000 : 0xb8000;
        for (unsigned a = 0; a < 8192 * 4; ++a) v.mem_linear_w(a, 3);
        for (unsigned glyph = 0; glyph < 256; ++glyph)
            for (unsigned row = 0; row < height; ++row)
                v.memory_w(base + glyph * 32 + row, font[glyph * height + row]);
        for (unsigned glyph = 0; glyph < 256; ++glyph)
            for (unsigned row = 0; row < 32; ++row) {
                unsigned const address = glyph * 32 + row;
                unsigned const expected = row < height ? font[glyph * height + row] : 3;
                for (unsigned plane = 0; plane < 4; ++plane)
                    EQ(v.mem_linear_r(address * 4 + plane), plane == 2 ? expected : 3);
                EQ(v.memory_r(base + address), expected);
            }
    }
    // Odd/even mode for writes, for reads, and the chain bit are three separate
    // bits.
    for (unsigned write_oe = 0; write_oe < 2; ++write_oe)
    for (unsigned read_oe = 0; read_oe < 2; ++read_oe)
    for (unsigned chain = 0; chain < 2; ++chain) {
        OTI087 v; enable(v);
        seq(v, 4, write_oe ? 2 : 6); gc(v, 5, read_oe << 4); gc(v, 6, chain << 1);
        for (unsigned a = 0; a < 8; ++a) v.memory_w(0xa0000 + a, 0x80 + a);
        for (unsigned a = 0; a < 8; ++a) for (unsigned plane = 0; plane < 4; ++plane) {
            unsigned expected = 0;
            if (!write_oe) expected = 0x80 + a;
            else if (chain) {
                if (!(a & 1)) expected = 0x80 + a + (plane & 1);
            } else if ((a & 1) == (plane & 1)) expected = 0x80 + a;
            EQ(v.mem_linear_r(a * 4 + plane), expected);
        }
        for (unsigned a = 0; a < 8; ++a) for (unsigned plane = 0; plane < 4; ++plane)
            v.mem_linear_w(a * 4 + plane, 0x40 + a * 4 + plane);
        for (unsigned selected = 0; selected < 4; ++selected) {
            gc(v, 4, selected);
            for (unsigned a = 0; a < 8; ++a) {
                unsigned const offset = read_oe && chain ? a & ~1U : a;
                unsigned const plane = read_oe ? (selected & 2) | (a & 1) : selected;
                EQ(v.memory_r(0xa0000 + a), 0x40 + offset * 4 + plane);
            }
        }
    }
    std::puts("PASS sequential user-font rows and independent odd/even read/write controls");
}

static void oak_checks() {
    OTI087 v; enable(v); oak(v, 0x21, 4); seq(v, 4, 14);
    // A write in mode 0 without the pixel mask stores one byte, also with the
    // wide latch on.
    for(unsigned wide : {0U,16U}) for(unsigned maps=0;maps<16;++maps) {
        oak(v,0x22,wide); seq(v,2,maps);
        for(unsigned p=0;p<4;++p) v.mem_linear_w(p,0xee);
        for(unsigned p=0;p<4;++p) v.memory_w(0xa0000+p,0x31+p);
        for(unsigned p=0;p<4;++p) EQ(v.mem_linear_r(p),(maps&(1<<p)) ? 0x31+p : 0xee);
    }
    // Color expansion (Oak p. 44): each write makes four pixels, with the wide
    // latch on or off. Address bit 0 selects the half of the group
    // (docs/15-oak-drawing.md, "Color expansion: 4 pixels from 4 bits").
    for (unsigned wide : {0U, 16U})
    for (unsigned order : {0U, 16U}) {
        oak(v, 0x22, wide); oak(v, 0x30, 13 | order); oak(v, 0x31, 0xa5); oak(v, 0x32, 0x5a);
        oak(v, 0x33, 0xb2); oak(v, 0x34, 0x96); seq(v, 2, 0);
        for (unsigned i = 0; i < 8; ++i) v.mem_linear_w(i, 0xee);
        v.memory_w(0xa0000, 0); v.memory_w(0xa0001, 0);
        for (unsigned i = 0; i < 8; ++i) {
            bool mask = (0x96 >> (order ? 7-i : i)) & 1;
            EQ(v.mem_linear_r(i), mask ? ((0xb2 >> (7-i)) & 1 ? 0xa5 : 0x5a) : 0xee);
        }
    }
    // In a planar mode, the pixel mask selects planes: its high four bits at an
    // even address, its low four at an odd one (Oak p. 44).
    oak(v, 0x21, 0); seq(v, 4, 6); oak(v, 0x30, 15); oak(v, 0x34, 0x69);
    oak(v, 0x33, 0x96); oak(v, 0x31, 5); oak(v, 0x32, 10);
    for (unsigned a = 0; a < 2; ++a) {
        for (unsigned p = 0; p < 4; ++p) v.mem_linear_w(4*a+p, 0xee);
        v.memory_w(0xa0000+a, 0);
        for (unsigned p = 0; p < 4; ++p) EQ(v.mem_linear_r(4*a+p), ((a ? 9 : 6) & (1<<p))
            ? ((5 & (1<<p)) ? 0x96 : 0x69) : 0xee);
    }
    oak(v, 0x21, 4); seq(v, 4, 14); oak(v, 0x30, 8); oak(v, 0x34, 255); gc(v, 5, 1);
    for (unsigned swap : {0U, 32U}) {
        oak(v, 0x22, 16 | swap); oak(v, 0x35, 0);
        oak(v, 0x35, 0); v.io_w(0x3de, 0x36);
        for (unsigned i = 0; i < 8; ++i) v.io_w(0x3df, 0x40+i);
        EQ(read(v, 0x3de, 0x35), 0);
        for (unsigned address = 0; address < 8; ++address) {
            for (unsigned i = 0; i < 8; ++i) v.mem_linear_w(0x100+i, 0xee);
            v.memory_w(0xa0100+address, 0);
            for (unsigned i = 0; i < 8; ++i) EQ(v.mem_linear_r(0x100+i), (i/4 == (address&1))
                ? 0x40 + (i ^ (swap ? 4 : 0)) : 0xee);
        }
    }
    // Copies from the wide latch, with each value of the pixel mask. Mask bit
    // order and the swap of the two latch halves are separate settings (Oak pp.
    // 42-44; docs/06-video.md, "The 64-bit latch lane rule"). A pixel with its
    // mask bit clear must not change.
    for (unsigned swap : {0U,32U}) for (unsigned order : {0U,16U}) {
        oak(v,0x22,16|swap); oak(v,0x30,8|order);
        for (unsigned mask=0;mask<256;++mask) {
            oak(v,0x34,mask);
            for (unsigned address=0;address<8;++address) {
                for (unsigned i=0;i<8;++i) v.mem_linear_w(0x100+i,0xee);
                v.memory_w(0xa0100+address,0);
                for (unsigned i=0;i<8;++i) {
                    bool selected = i/4==(address&1) && ((mask>>(order ? 7-i : i))&1);
                    EQ(v.mem_linear_r(0x100+i),selected ? 0x40+(i^(swap ? 4 : 0)) : 0xee);
                }
            }
        }
    }
    // With $22 bit 0 set, address bits 2:0 select the byte of the latch.
    // Register $36 reads the latch and moves to its next byte.
    oak(v, 0x22, 1); oak(v, 0x30, 0); seq(v, 2, 15);
    for (unsigned i = 0; i < 8; ++i) { v.memory_w(0xa0200+i, 0); EQ(v.mem_linear_r(0x200+i), 0x40+i); }
    oak(v, 0x35, 7); v.io_w(0x3de, 0x36); EQ(v.io_r(0x3df), 0x47);
    EQ(read(v, 0x3de, 0x35), 0);
    // A swap applies here too (Oak p. 42). It is a guess that the pixel mask
    // makes this write four bytes, as with the wide latch.
    oak(v,0x22,0x21); oak(v,0x30,8); oak(v,0x34,255);
    for(unsigned i=0;i<8;++i) v.mem_linear_w(0x300+i,0xee);
    v.memory_w(0xa0301,0);
    for(unsigned i=0;i<8;++i) EQ(v.mem_linear_r(0x300+i),i>=4 ? 0x45 : 0xee);
    oak(v,0x30,0);
    // A linear window shows the same memory as the banks. $19 puts 1 MiB at
    // $100000.
    gc(v, 5, 0); oak(v, 5, 0x19); oak(v, 0x22, 0);
    v.memory_w(0x180010, 0x7b); EQ(v.mem_linear_r(0x80010), 0x7b);
    EQ(v.memory_read_selected(0xfffff), false); EQ(v.memory_read_selected(0x200000), false);
    // Registers that show bits of other registers, and the 16 clocks (Oak p.
    // 35; OTI-068 clock generator p. 7).
    const unsigned clocks[] = {25175000,28322000,65000000,44900000,28322000,36000000,40000000,36000000,
                               25175000,28322000,78000000,65000000,63000000,72000000,40000000,50000000};
    for (unsigned c = 0; c < 16; ++c) { oak(v, 6, c); EQ(v.vclk_hz(), clocks[c]); EQ((v.io_r(0x3cc)>>2)&3, c&3); }
    v.io_w(0x3c2, 3|8); EQ(read(v,0x3de,6)&3,2);
    oak(v, 0x0d, 0); EQ(read(v,0x3de,6)&4,0);
    oak(v, 0x14, 8); EQ(read(v,0x3de,0x17)&1,1);
    oak(v, 0x17, 6); EQ(read(v,0x3de,0x14)&8,0);
    oak(v, 0x25, 31); EQ(read(v,0x3de,0x23),31); EQ(read(v,0x3de,0x24),31);
    for (unsigned size=0; size<4; ++size) { oak(v,2,size*2+1); EQ(read(v,0x3de,2),size*2); }
    oak(v,0x19,4); v.io_w(0x342,0x7f); EQ(v.io_r(0x3c6),0x7f);
    oak(v,0x19,15); EQ(v.io_read_selected(0x342),false);
    std::puts("PASS Oak expansion, packed lane conventions, planar mask, latch registers, aperture and aliases");
}

static void timing_checks() {
    OTI087 v; mode(v);
    EQ(v.display_timing().width,32); EQ(v.display_timing().height,8);
    beam(v,2,1); cr(v,0x0d,0x20);
    beam(v,8); EQ(v.io_r(0x3c2)&0x80,0x80); EQ(v.cint_r(),true);
    EQ(v.display_state().start,0); EQ(v.io_r(0x3da)&8,0);
    beam(v,10); EQ(v.display_state().start,0); EQ(v.io_r(0x3da)&8,0);
    beam(v,12); EQ(v.display_state().start,0x20); EQ(v.io_r(0x3da)&8,8);
    cr(v,0x11,0x2e); EQ(v.cint_r(),false); EQ(v.io_r(0x3c2)&0x80,0);
    cr(v,0x11,0x3e); beam(v,8); EQ(v.cint_r(),false); EQ(v.io_r(0x3c2)&0x80,0x80);
    cr(v,0x11,0x1e); EQ(v.cint_r(),true);
    cr(v,0x11,0); cr(v,0x16,0xc7); EQ(read(v,0x3d4,0x16),0xc7);
    // Write protection doesn't cover the bit of register $07 that belongs to
    // the split screen.
    cr(v,0x11,0x80); cr(v,0,0x77); EQ(read(v,0x3d4,0),15);
    cr(v,7,0); EQ(read(v,0x3d4,7)&0x10,0);
    cr(v,0x11,0); cr(v,0x17,0xc7); EQ(v.display_timing().total_height,32); EQ(v.display_timing().height,16);
    cr(v,0x17,0xc3); auto period=v.display_timing().frame_period(); seq(v,1,9);
    EQ(std::abs(v.display_timing().frame_period()/period-2)<1e-9,true);
    seq(v,1,1); oak(v,0x14,0x80); oak(v,0x15,3); EQ(v.display_timing().total_height,32);
    beam(v,28,0); EQ(v.io_r(0x3da)&8,0); beam(v,28,12); EQ(v.io_r(0x3da)&8,8);
    // In interlace, the beam does lines 0-15 for the even field and 16-31 for
    // the odd one. So the picture ends at line 24, eight lines into the odd
    // field.
    beam(v,0); auto frames=v.frame_number(); beam(v,24); EQ(v.frame_number(),frames);
    beam(v,0); EQ(v.frame_number(),frames+1);
    // In the odd field, retrace starts at the character position in $15 (Oak p.
    // 40). It is a guess that the chip also takes the new start address there.
    // Sequencer register 1 bit 0 selects eight or nine dots for a
    // character, in text and in graphics. A pixel is two dots here.
    for (unsigned graphics : {0U, 1U}) for (unsigned clock8 : {0U, 1U})
        for (unsigned position : {0U, 1U, 3U, 7U}) {
            OTI087 scan; mode(scan);
            gc(scan, 6, 4 | graphics); seq(scan, 1, clock8);
            oak(scan, 0x14, 0x80); oak(scan, 0x15, position);
            unsigned phase = position * (clock8 ? 8 : 9) / 2;
            beam(scan, 27); cr(scan, 0x0d, 0x20);
            if (phase) {
                beam(scan, 28, phase - 1);
                EQ(scan.display_state().start, 0);
                EQ(scan.io_r(0x3da) & 8, 0);
            }
            beam(scan, 28, phase);
            EQ(scan.display_state().start, 0x20);
            EQ(scan.io_r(0x3da) & 8, 8);
        }
    // Two disk mode files of Sequential Systems, SECOND/MISC/XX and
    // SECOND/MISC/XXX: 40 characters of eight dots (320 pixels) or of nine (360
    // pixels), with a line of 68 or 62 characters, so the line rate stays
    // almost the same.
    for (unsigned xxx : {0U, 1U}) {
        OTI087 v; mode(v, false, false);
        seq(v, 1, xxx ? 0 : 1); cr(v, 0, xxx ? 0x39 : 0x3f); cr(v, 1, 0x27);
        cr(v, 3, 0x9a); cr(v, 4, xxx ? 0x31 : 0x33); cr(v, 5, 0x9a);
        EQ(v.display_timing().width, xxx ? 360 : 320);
        EQ(v.display_timing().total_width, xxx ? 558 : 544);
        unsigned const sync = xxx ? 49 * 9 : 51 * 8;
        beam(v, 0, sync - 1); EQ(v.hsync_r(), 0);
        beam(v, 0, sync); EQ(v.hsync_r(), 1);
    }
    // With nine dots, a graphics character shows its eight dots and then index
    // zero. maps has planes 0-3 of characters 0 and 1; eight and nine are the
    // indexes of the first line.
    struct NineDots { unsigned gc5, attr10; uint8_t maps[8]; std::vector<unsigned> eight, nine; };
    NineDots const nine_dots[] = {
        {0x00, 0x01, {0xf1, 0x3c, 0, 0, 0, 0, 0x81, 0xff}, // planar
         {1,1,3,3,2,2,0,1, 12,8,8,8,8,8,8,12}, {1,1,3,3,2,2,0,1,0, 12,8,8,8,8,8,8,12,0}},
        {0x20, 0x01, {0x1b, 0xe4, 0, 0x03, 0x55, 0xaa, 0, 0}, // CGA shift
         {0,1,2,3,3,2,1,12, 1,1,1,1,2,2,2,2}, {0,1,2,3,3,2,1,12,0, 1,1,1,1,2,2,2,2,0}},
        {0x40, 0x01, {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf1}, // 256-color, PW=0
         {1,2,3,4,5,6,7,8, 9,10,11,12,13,14,15,1}, {1,2,3,4,5,6,7,8,0, 9,10,11,12,13,14,15,1,0}},
        {0x40, 0x41, {0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc, 0xde, 0xf1}, // 256-color, PW=1
         {0x12,0x34,0x56,0x78,0x9a,0xbc,0xde,0xf1}, {0x12,0x34,0x56,0x78,0x09,0xab,0xcd,0xef,0x10}},
    };
    for (auto const &c : nine_dots) for (unsigned nine : {0U, 1U}) {
        OTI087 v; mode(v, false, false);
        gc(v, 5, c.gc5); attr(v, 0x10, c.attr10); seq(v, 1, nine ? 0 : 1);
        for (unsigned i = 0; i < 8; ++i) v.mem_linear_w(i, c.maps[i]);
        auto const pixels = frame(v);
        auto const &expected = nine ? c.nine : c.eight;
        for (unsigned x = 0; x < expected.size(); ++x) EQ(pixels[x], color(expected[x]));
    }
    std::puts("PASS independent interrupt/retrace/blank edges, protection, overflow, divider and interlace phase");
}

static void deadline_checks() {
    OTI087 v; mode(v,true);
    double edge = v.time() + v.time_until_pos(8);
    EQ(std::abs(v.next_event()-edge)<1e-12,true);
    // A memory access must not move the time of the next event. A write to a
    // timing register must.
    v.memory_r(0xa0000);
    EQ(std::abs(v.next_event()-edge)<1e-12,true);
    seq(v,1,9);
    beam(v,0);
    edge = v.time() + v.time_until_pos(8);
    EQ(std::abs(v.next_event()-edge)<1e-12,true);
    // An interrupt comes at the end of the picture, and the new start address
    // only at the retrace (IBM pp. 2-67, 2-70).
    cr(v,0x0d,0x20);
    v.advance(edge);
    EQ(v.cint_r(),true); EQ(v.display_state().start,0);
    EQ(std::abs(v.next_event()-v.time()-v.time_until_pos(12))<1e-12,true);
    v.advance(v.next_event()); EQ(v.display_state().start,0x100);
    // A write to a timing register just before the retrace must not delay the
    // new start address.
    beam(v,10); cr(v,0x0d,0x40);
    edge = v.time() + v.time_until_pos(12);
    v.advance(edge-1e-9); cr(v,0x17,0xc3);
    v.advance(edge+1e-9); EQ(v.display_state().start,0x200);
    v.reset(); EQ(v.next_event()>v.time(),true);
    v.advance(v.next_event()); EQ(v.next_event()>v.time(),true);
    std::puts("PASS raster deadline retiming, retrace latch and reset");
}

static void raster_checks() {
    OTI087 v; mode(v);
    for (unsigned a=0; a<512; ++a) for(unsigned p=0;p<4;++p) v.mem_linear_w(a*4+p,a&255);
    // Row 2 keeps its address 16. Each row after it adds the new pitch of 2.
    beam(v,2,3); cr(v,0x13,1);
    beam(v,8);
    auto pixels=beam_frame(v);
    const unsigned rows[]={0,8,16,18,20,22,24,26};
    for(unsigned y=0;y<8;++y) EQ(pixels[y*32],color(rows[y]));
    // Drawing must not change the chip's registers.
    EQ(read(v,0x3d4,0x13),1);
    // With a split at line 3, the address starts again at zero there.
    mode(v); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,1);
    beam(v,12); output(v,3,8);
    v.io_w(0x3c8,1); v.io_w(0x3c9,0x44); v.io_w(0x3c9,0x55);
    EQ(v.dac().pixel_select(1),color(1)); v.io_w(0x3c9,0x66);
    beam(v,8); pixels=beam_frame(v);
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<32;++x)
        // While the Bt481 stores the color, pixel 8 repeats pixel 7.
        EQ(pixels[y*32+x],y<3||(y==3&&x<9)?color(1):0xff445566);
    mode(v); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,0x21);
    beam(v,12); output(v,2,5); v.io_w(0x3c6,0x0f); beam(v,8); pixels=beam_frame(v);
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<32;++x)
        EQ(pixels[y*32+x],y<2||(y==2&&x<5)?color(0x21):color(1));
    // In a 256-color mode without chain-4, pixel p comes from plane p. A step
    // of two in the panning register moves the picture by one pixel (IBM p.
    // 2-95).
    mode(v); v.io_w(0x3c6,255);
    for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,a&255);
    for(unsigned pan=0;pan<4;++pan) {
        attr(v,0x13,pan*2); pixels=frame(v);
        for(unsigned x=0;x<32;++x) EQ(pixels[x],color(x+pan));
    }
    cr(v,0x18,2); cr(v,7,0); cr(v,9,0); attr(v,0x10,0x61);
    pixels=frame(v);
    EQ(pixels[3*32],color(0)); EQ(pixels[2*32],color(67));
    // In doubleword mode, address bits 13:12 go to bits 1:0 (IBM p. 2-75).
    mode(v); cr(v,0x14,0x40); cr(v,0x0c,0x10); cr(v,0x0d,0);
    v.mem_linear_w(0x10004,0x7d); pixels=frame(v); EQ(pixels[0],color(0x7d));
    std::puts("PASS cumulative offset, pixel-level palette/mask changes, unchained scanout, panning and split");
}

static void text_and_cga_checks() {
    OTI087 v; mode(v,false,false); gc(v,6,4); attr(v,0x10,0); seq(v,3,4);
    v.mem_linear_w(0,1); v.mem_linear_w(1,9);
    v.mem_linear_w((2*8192+32)*4+2,0x80); v.mem_linear_w(32*4+2,0);
    auto pixels=frame(v); EQ(pixels[0],color(1)); EQ(pixels[1],color(0));
    seq(v,3,0); v.mem_linear_w(32*4+2,0x80); pixels=frame(v); EQ(pixels[0],color(9));
    // An underline covers the eight dots. Only for line graphics characters
    // does the ninth dot copy the eighth (IBM p. 2-99).
    cr(v,9,7); cr(v,0x14,2); v.mem_linear_w(1,1); pixels=frame(v);
    for(unsigned x=0;x<8;++x) EQ(pixels[2*64+x],color(1));
    EQ(pixels[3*64+1],color(0));
    // In CGA graphics, planes 0 and 1 have the low two bits of the colors, and
    // planes 2 and 3 the high two (IBM p. 2-84).
    mode(v,false,false); gc(v,5,0x20);
    const uint8_t bytes[]={0x1b,0xe4,0x6c,0x93};
    for(unsigned p=0;p<4;++p) v.mem_linear_w(p,bytes[p]);
    pixels=frame(v);
    const unsigned expected[]={4,9,14,3,11,6,1,12};
    for(unsigned x=0;x<8;++x) EQ(pixels[x],color(expected[x]));
    attr(v,0x12,3); pixels=frame(v);
    for(unsigned x=0;x<8;++x) EQ(pixels[x],color(expected[x]&3));
    std::puts("PASS text font/intensity/underline and four-map CGA serialization");
}

// Bt481 alone (L481A_C pp. 6-8, 14-20).
static void dac_checks() {
    Bt481 d;
    for (unsigned depth : {6U,8U}) {
        d.command_w(1); d.address_w(2); d.mask_w(depth==8 ? 0x1e : 0x1c); d.command_w(0);
        for (unsigned index=0;index<256;++index) {
            d.address_w(index); d.palette_w(index); d.palette_w(index^0x55); d.palette_w(index^0xaa);
            EQ(d.address_r(),(index+1)&255);
            d.address_read_w(index); EQ(d.address_r(),(index+1)&255);
            EQ(d.palette_r(),index & (depth==8 ? 255 : 63));
            EQ(d.palette_r(),(index^0x55) & (depth==8 ? 255 : 63));
            EQ(d.palette_r(),(index^0xaa) & (depth==8 ? 255 : 63));
            EQ(d.address_r(),(index+2)&255);
        }
    }
    for (unsigned i=0;i<256;++i) d.set_color(i,VideoColor(i,i^0x55,i^0xaa));
    for (unsigned mask=0;mask<256;++mask) {
        d.mask_w(mask);
        for (unsigned i=0;i<256;++i) EQ(d.pixel_select(i),VideoColor(i&mask,(i&mask)^0x55,(i&mask)^0xaa));
    }
    d.mask_w(255);
    // All 15- and 16-bit pixels. Unused low bits of each component are zero.
    for (unsigned format : {0x80U,0xc0U}) {
        d.command_w(format); EQ(d.bytes_per_pixel(),2);
        for (unsigned word=0;word<65536;++word) {
            unsigned b=(word%32)*8;
            unsigned g=(word/32%(format==0xc0 ? 64 : 32))*(format==0xc0 ? 4 : 8);
            unsigned r=(word/(format==0xc0 ? 2048 : 1024)%32)*8;
            EQ(d.direct_color(word),VideoColor(r,g,b));
        }
    }
    for (unsigned format : {0x90U,0x92U,0xb0U,0xb2U}) {
        d.command_w(format); EQ(d.bytes_per_pixel(),format&32 ? 3 : 4);
        EQ(d.direct_color(0x00123456),format&2 ? 0xff123456 : 0xff563412);
        EQ(d.direct_color(0x80123456),format&32 ? (format&2 ? 0xff123456 : 0xff563412) : uint32_t(d.get_color(128)));
    }
    // Hidden access: four reads of the mask port open Command A for one write.
    d.command_w(0); d.vga_w(2,0x7f); EQ(d.command_r(),0); EQ(d.pixel_mask(),0x7f);
    for (unsigned i=0;i<4;++i) d.vga_r(2);
    d.vga_w(2,0x84); EQ(d.command_r(),0x84); EQ(d.vga_r(2),0x84);
    d.vga_w(2,0); EQ(d.command_r(),0);
    // A new overlay mask takes effect at the next write of the pixel mask
    // (L481A_C p. 14).
    d.command_w(1); d.address_w(1); d.mask_w(5); EQ(d.overlay_pixel_mask(),15);
    d.address_w(0); d.mask_w(255); EQ(d.overlay_pixel_mask(),5);
    d.set_color(261,VideoColor(0x12,0x34,0x56)); EQ(d.pixel_select(0,15),0xff123456);
    std::puts("PASS Bt481 palette sequencing/precision, all masks, direct formats, and command access");
}

static void address_checks() {
    // CRTC address bits in byte, word and doubleword mode (IBM p. 2-75), byte
    // panning (p. 2-64) and the bits that the row of the character replaces
    // (pp. 2-73, 2-77). Each example has a CRTC count and its address,
    // calculated by hand.
    struct Example { unsigned counter, mode, underline, address; };
    const Example examples[] = {
        {0x1234,0xc3,0,0x1234}, {0x2000,0x83,0,0x4001},
        {0x8000,0xa3,0,1}, {0x1000,0xc3,0x40,0x4001},
        {0x2000,0xc3,0x40,0x8002}, {0x3000,0xc3,0x40,0xc003}
    };
    for (auto e : examples) {
        OTI087 v; mode(v); cr(v,0x17,e.mode); cr(v,0x14,e.underline);
        cr(v,0xc,e.counter>>8); cr(v,0xd,e.counter); v.mem_linear_w(e.address*4,0x79);
        auto pixels=frame(v); EQ(pixels[0],color(0x79));
    }
    OTI087 v; mode(v);
    for(unsigned a=0;a<1024;++a) for(unsigned p=0;p<4;++p) v.mem_linear_w(4*a+p,a&255);
    cr(v,8,0x20); auto pixels=frame(v); EQ(pixels[0],color(1));
    cr(v,8,2); cr(v,9,0x43); pixels=frame(v);
    const unsigned preset[]={0,0,8,8,8,8,16,16};
    for(unsigned y=0;y<8;++y) EQ(pixels[32*y],color(preset[y]));
    cr(v,8,0); cr(v,9,0xc0); pixels=frame(v);
    for(unsigned y=0;y<8;++y) EQ(pixels[32*y],color((y/2)*8));
    cr(v,9,0x43); cr(v,0x17,0xc0);
    v.mem_linear_w(0,1); v.mem_linear_w(0x8000,2); v.mem_linear_w(0x10000,3); v.mem_linear_w(0x18000,4);
    pixels=frame(v); for(unsigned y=0;y<4;++y) EQ(pixels[32*y],color(y+1));
    // Bits 8 and 9 of the split line are in registers $07 and $09.
    cr(v,0x18,0x9a); cr(v,7,0x10); cr(v,9,0x40);
    const OTI087 &view=v; EQ(view.crtc_state().line_compare,0x39a);
    cr(v,7,0); EQ(view.crtc_state().line_compare,0x29a);
    cr(v,9,0); EQ(view.crtc_state().line_compare,0x9a);
    // At the end of a row the CRTC adds the pitch. A new pitch, written at the
    // start of row 2, thus moves row 3 first (IBM p. 2-103).
    mode(v); for(unsigned a=0;a<256;++a) for(unsigned p=0;p<4;++p) v.mem_linear_w(4*a+p,a);
    beam(v,12); beam(v,2); cr(v,0x13,1); beam(v,8); pixels=beam_frame(v);
    const unsigned offsets[]={0,8,16,18,20,22,24,26};
    for(unsigned y=0;y<8;++y) EQ(pixels[32*y],color(offsets[y]));
    std::puts("PASS byte/word/dword mux, byte pan, preset, double scan, row substitutions and offset edge");
}

static void display_control_checks() {
    OTI087 v; mode(v);
    for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,1);
    // Blanking can start inside the picture (IBM pp. 2-58, 2-73). At the output
    // it starts one count after the start register and ends with the count in
    // the end register (OTI087::horizontal_blank_first()).
    cr(v,2,2); cr(v,3,4); cr(v,0x15,2); cr(v,0x16,4);
    auto pixels=frame(v);
    for(unsigned y=0;y<8;++y) for(unsigned x=0;x<32;++x)
        EQ(pixels[y*32+x],(x>=12&&x<20)||(y>=3&&y<=4) ? color(0) : color(1));
    beam(v,3,0); EQ(v.io_r(0x3da)&1,1); beam(v,6,0); EQ(v.io_r(0x3da)&1,0);
    // Retrace delay moves the sync pulse. Sync pulses continue when the screen
    // is off.
    mode(v); cr(v,5,0x30); beam(v,0,48); EQ(v.hsync_r(),0);
    beam(v,0,52); EQ(v.hsync_r(),1); seq(v,1,0x21);
    EQ(v.hsync_r(),1); pixels=beam_frame(v);
    // Pixels from before the screen went off must stay.
    EQ(pixels[0],color(1)); EQ(pixels[32],color(0));
    // Skew delays the picture; its place shows the overscan color.
    mode(v); cr(v,3,0x33); attr(v,0x11,0x2a); pixels=frame(v);
    EQ(pixels[0],color(0x2a)); EQ(pixels[4],color(1));
    // Bits 7:6 of the index come from the color select register, and with
    // attribute mode bit 7 also bits 5:4 (IBM pp. 2-92, 2-96).
    mode(v,false,false); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,0);
    v.mem_linear_w(0,0xff); attr(v,1,0x25); attr(v,0x14,0x0a);
    pixels=frame(v); EQ(pixels[0],color(0xa5));
    attr(v,0x10,0x81); pixels=frame(v); EQ(pixels[0],color(0xa5));
    attr(v,0x14,0x09); pixels=frame(v); EQ(pixels[0],color(0x95));
    // With attribute mode bit 6 clear, each dot shows four bits of a byte (IBM
    // p. 2-22), the high four first (82C450 p. 55).
    mode(v); attr(v,0x10,1); v.mem_linear_w(0,0xa3); pixels=frame(v);
    EQ(pixels[0],color(10)); EQ(pixels[1],color(3));
    attr(v,0x12,5); pixels=frame(v); EQ(pixels[0],color(0)); EQ(pixels[1],color(1));
    // With nine dots, a panning value of 8 means no shift, and 0 means one dot
    // (IBM p. 2-95).
    mode(v,false,false); gc(v,6,4); attr(v,0x10,0); seq(v,1,0);
    v.mem_linear_w(0,1); v.mem_linear_w(1,1); v.mem_linear_w(32*4+2,0x80);
    attr(v,0x13,8); pixels=frame(v); EQ(pixels[0],color(1));
    attr(v,0x13,0); pixels=frame(v); EQ(pixels[0],color(0));
    // Monochrome graphics of mode $0F: black, normal, blinking and bright,
    // through the palette registers.
    mode(v,false,false); attr(v,0x10,0x0b); attr(v,1,7); attr(v,4,7); attr(v,5,15);
    v.mem_linear_w(0,0x50); v.mem_linear_w(1,0); v.mem_linear_w(2,0x30); v.mem_linear_w(3,0);
    pixels=frame(v); EQ(pixels[0],color(0)); EQ(pixels[1],color(7));
    EQ(pixels[2],color((v.frame_number()&32) ? 0 : 7)); EQ(pixels[3],color(15));
    std::puts("PASS blanking, sync skew, screen off, display skew, color select, PW, nine-dot pan and monochrome palette");
}

// A program that flips pages changes the old page as soon as the beam has drawn
// its last line. Even then, the monitor must get the picture from before that.
static void completed_frame_checks() {
    OTI087 v; mode(v);
    v.mem_linear_w(0, 0x11);
    beam(v, 12); beam(v, 8);
    v.mem_linear_w(0, 0x22); EQ(v.completed_frame().pixels[0], color(0x11));
    for (unsigned line : {12U, 0U}) {
        beam(v, line); EQ(v.completed_frame().pixels[0], color(0x11));
    }
    beam(v, 8); EQ(v.completed_frame().pixels[0], color(0x22));
    // Pixels of an old mode don't fit the size of a new one.
    cr(v, 0x12, 5); EQ(v.completed_frame().pixels == nullptr, true);
    beam(v, 0); beam(v, 8); EQ(v.completed_frame().pixels[0], color(0x22));
    std::puts("PASS completed picture stays the same after its last line");
    // Without a write, a frame is drawn again only for a cursor or a character
    // that blinks, or when the Bt481 wakes up.
    auto same = [&](int count) {
        beam(v, 9); beam(v, 0);
        while (count--) {
            beam(v, 8);
            const auto &t = v.display_timing();
            std::vector<uint32_t> now(t.width * t.height);
            v.render({now.data(), t.width, t.height, t.width}, {0, t.width - 1, 0, t.height - 1});
            const uint32_t *shown = v.completed_frame().pixels;
            EQ(std::equal(now.begin(), now.end(), shown), true);
            beam(v, 0);
        }
    };
    mode(v); gc(v, 6, 4); attr(v, 0x10, 8); cr(v, 9, 7); cr(v, 0x0a, 0); cr(v, 0x0b, 7); cr(v, 0x0f, 2);
    v.mem_linear_w(1, 0x87); for (unsigned a = 0; a < 32; ++a) v.mem_linear_w(a * 4 + 2, 0xaa);
    same(130);
    for (unsigned rate = 0; rate < 4; ++rate) {
        mode(v, true); oak(v, 0x48, 0x20); oak(v, 0x4a, 2); oak(v, 0x4b, 3); oak(v, 0x4c, 9 | rate << 4);
        v.mem_linear_w(0x10000, 0xcc);
        same(130);
    }
    mode(v, true); v.mem_linear_w(0, 1); same(3);
    v.dac().command_w(1); same(3); v.dac().command_w(0); same(3);
    v.reset(); same(3); EQ(v.completed_frame().pixels[0], 0xff000000);
    std::puts("PASS picture without changes");
}

// Value of a register or a byte of the memory at each time of a test. Times are
// beam positions, counted in pixels from the start of the test.
class History {
public:
    explicit History(unsigned first = 0) : entries{{-1000000, first}} {}
    void set(int64_t when, unsigned value) { entries.push_back({when, value}); }
    // Value for a use at this time. A write at the same time comes first.
    unsigned at(int64_t when) const {
        size_t n = entries.size();
        while (entries[n - 1].first > when) --n;
        return entries[n - 1].second;
    }
private:
    std::vector<std::pair<int64_t, unsigned>> entries;
};

// Random changes of colors, border, pixel mask, panning, pitch, start address,
// split and video memory, and reads of the pixel that goes into the Bt481
// (Input Status Register 1), at any pixel of the frame, as in a program that
// races the beam. Expected pixels come from the time at which the chip uses
// each value: memory when the display FIFO reads it, a color when the pixel
// goes into the Bt481, the address of a row when the FIFO starts to read the
// row, and the panning of a row when it starts.
static void racing_checks() {
    enum Kind { packed, unchained, planar, text };
    unsigned random = 1;
    auto pick = [&](unsigned count) {
        random = random * 1103515245 + 12345;
        return (random >> 16) % count;
    };
    unsigned border_changes = 0, held_border = 0, status_reads = 0, pixels = 0, open_pixels = 0;
    // For a pixel whose byte changes within one clock of the DRAM (25 ns) from
    // its read. This clock has another phase after each power-on, so the pixel
    // can show the old byte or the new one.
    constexpr unsigned OPEN = ~0U;
    for (Kind kind : {packed, unchained, planar, text}) for (int fields : {1, 2}) {
        OTI087 v; mode(v, kind == packed, kind == unchained);
        if (kind == text) { gc(v, 6, 4); attr(v, 0x10, 0); }
        if (fields == 2) oak(v, 0x14, 0x80);
        // One field has 24 rows, more than follow_beam() looks ahead. Each
        // field has eight more lines, with the retrace at the fourth.
        const int rows = fields == 1 ? 24 : 8, lines = rows + 8;
        cr(v, 6, lines - 2); cr(v, 0x10, rows + 4); cr(v, 0x12, rows - 1);
        cr(v, 0x15, rows + 1); cr(v, 0x16, lines - 2);
        cr(v, 7, 0); cr(v, 9, 0); attr(v, 0x11, 0x80);
        const int width = v.display_timing().width, line = v.display_timing().total_width;
        const int64_t field = line * lines, total = field * fields;
        EQ(v.display_timing().height, rows * fields); EQ(v.display_timing().total_height, lines * fields);
        // Two characters less three dots, and in text one more character (IBM
        // pp. 2-111 and 4-4).
        const int delay = kind == unchained ? 6 : kind == text ? 21 : 13, character = kind == unchained ? 4 : 8;
        // Position in a row at which the FIFO has read this word of the row:
        // the first 16 words from the start of the blanking before the row, 100
        // ns for the first and 50 ns for each other word, and then one word for
        // each one that has been shown. In text, each word takes 175 ns.
        const double pixel_time = v.display_timing().pixel_period();
        auto read_at = [&](int word) {
            if (word >= 16) return (word - 15) * (kind == packed ? 4 : character);
            const double start = kind == text ? word * 175e-9 : word ? 100e-9 + (word - 1) * 50e-9 : 0;
            return width - line + int(std::ceil(start / pixel_time - 1e-6));
        };
        std::vector<History> memory(256 * 128), colors(256), attributes(16);
        for (unsigned i = 0; i < 256; ++i) colors[i] = History(color(i));
        for (unsigned i = 0; i < 16; ++i) attributes[i] = History(i);
        for (unsigned a = 0; a < memory.size(); ++a) {
            memory[a] = History(pick(256));
            v.mem_linear_w(a, memory[a].at(0));
        }
        History pan(0), pitch(4), start(0), split(255), mask(255), overscan(0x80);
        // Positions of the output while the Bt481 stored a new color. A pixel
        // at such a position has the color of the pixel before it.
        std::vector<int64_t> held;
        auto is_held = [&](int64_t position) { return std::binary_search(held.begin(), held.end(), position); };
        // As SSCard does, write to the memory without advance(), except when
        // follow_beam() is due. These writes take no time of the DRAM.
        double bus = 0, due = 0;
        v.bus_time = [&] { return bus; };
        beam(v, 0);
        for (int64_t f = 0; f < 12000 / rows; ++f) {
            // Of each five frames, the third has changes only below the
            // picture, and the last two have none. In those, the chip can skip
            // the drawing, and the picture must still be correct.
            std::vector<int> times;
            for (unsigned n = f % 5 < 3 ? pick(3 * rows * fields) : 0; n; --n)
                times.push_back(f % 5 == 2 ? (fields * lines - 8 + pick(6)) * line + 1 + pick(line - 1)
                                           : 1 + pick((fields * lines - 2) * line - 1));
            std::sort(times.begin(), times.end());
            struct Read { int64_t when; unsigned pair, status; };
            std::vector<Read> reads;
            for (size_t n = 0; n < times.size(); ++n) {
                if (times[n] % line == 0 || (n && times[n] == times[n - 1])) continue;
                const int64_t when = f * total + times[n];
                const unsigned action = pick(14);
                if (action < 9) beam(v, times[n] / line, times[n] % line);
                switch (action) {
                    case 0: { const unsigned i = pick(16); overscan.set(when, i); attr(v, 0x11, i); break; }
                    case 1: { const unsigned m = pick(2) ? 255 : 0x3f; mask.set(when, m); v.io_w(0x3c6, m); break; }
                    case 2: { const unsigned p = pick(4) * 2; pan.set(when, p); attr(v, 0x13, p); break; }
                    case 3: { const unsigned p = 1 + pick(4); pitch.set(when, p); cr(v, 0x13, p); break; }
                    case 4: { const unsigned s = pick(64); start.set(when, s); cr(v, 0x0d, s); break; }
                    case 5: { const unsigned s = pick(rows + 4); split.set(when, s); cr(v, 0x18, s); break; }
                    case 6: case 7: {
                        const unsigned i = pick(kind < planar ? 256 : 16), c = pick(256);
                        colors[i].set(when, 0xff000000 | c * 0x10101);
                        v.io_w(0x3c8, i); for (int part = 0; part < 3; ++part) v.io_w(0x3c9, c);
                        held.push_back(when - delay);
                        break;
                    }
                    case 8: {
                        const unsigned i = pick(16), c = pick(16);
                        attributes[i].set(when, c); attr(v, i, c);
                        break;
                    }
                    case 9: {
                        beam(v, times[n] / line, times[n] % line);
                        const unsigned pair = pick(4);
                        attr(v, 0x12, pair << 4 | 15);
                        reads.push_back({when, pair, v.io_r(0x3da) & 0x30u});
                        break;
                    }
                    default: {
                        // In text, half of the writes change the font.
                        const unsigned a = kind == text && pick(2) ? pick(256) * 128 + 2 : pick(100 * rows * fields);
                        const unsigned d = pick(256);
                        memory[a].set(when, d);
                        bus = v.time() + v.time_until_pos(times[n] / line, times[n] % line);
                        if (bus >= due) {
                            v.advance(bus);
                            due = bus + v.follow_beam();
                        }
                        v.mem_linear_w(a, d);
                    }
                }
            }
            // After the retrace, the picture and its border are complete.
            beam(v, fields * lines - 2);
            const auto shown = v.completed_frame();
            std::vector<unsigned> indexes(width * rows * fields);
            unsigned row = 0;
            for (int number = 0; number < rows * fields; ++number) {
                const int y = number % rows, odd = number / rows;
                const int64_t begin = f * total + odd * field + y * line;
                // A new start address was taken at the retrace before.
                if (!y) row = start.at(begin - 4 * line - 1) + odd * pitch.at(begin - line + width - 1) * 2;
                const unsigned move = pan.at(begin - 1) >> (kind == unchained ? 1 : 0);
                uint32_t before = colors[overscan.at(begin + delay) & mask.at(begin + delay)].at(begin + delay - 1);
                for (int x = 0; x < width; ++x) {
                    const unsigned dot = x + move, cell = (row + dot / 8) * 4;
                    const int word = kind == packed ? dot / 4 : dot / character;
                    // A byte that changed after this time shows its old value.
                    const int64_t read = begin + read_at(word) - 1, out = begin + x + delay;
                    bool open = false;
                    auto byte = [&](unsigned a, int64_t when) {
                        open |= memory[a].at(when - 1) != memory[a].at(when + 1);
                        return memory[a].at(when);
                    };
                    unsigned index = 0;
                    if (kind == packed) index = byte(row * 8 + dot, read);
                    else if (kind == unchained) index = byte(row * 4 + dot, read);
                    else if (kind == planar)
                        for (unsigned p = 0; p < 4; ++p)
                            index |= ((byte(cell + p, read) >> (7 - dot % 8)) & 1) << p;
                    else {
                        const unsigned glyph = byte(byte(cell, read) * 128 + 2, begin + read_at(word + 1) - 1);
                        index = byte(cell + 1, read) >> (((glyph >> (7 - dot % 8)) & 1) ? 0 : 4) & 15;
                    }
                    if (kind >= planar) index = attributes[index].at(out);
                    const int place = (y * fields + odd) * width + x;
                    indexes[place] = open ? OPEN : index;
                    ++pixels;
                    open_pixels += open;
                    if (open) before = shown.pixels[place];
                    else if (!is_held(out - delay)) before = colors[index & mask.at(out)].at(out);
                    EQ(shown.pixels[place], before);
                }
                if (split.at(begin + width - 1) == unsigned(y)) row = 0;
                else row += pitch.at(begin + width - 1) * 2 * fields;
            }
            for (const Read &read : reads) {
                const int64_t position = (read.when - delay + total) % total;
                const int x = position % line, y = position / line % lines, odd = position / line / lines;
                // Blanking starts one character and one line after the start
                // registers and ends with the count in the end registers.
                const bool blank = x >= width + character || (y >= rows + 2 && y < lines - 1);
                const unsigned index = blank ? 0 : x < width && y < rows ? indexes[(y * fields + odd) * width + x]
                                                                         : overscan.at(read.when);
                const unsigned low[] = {0, 4, 1, 6}, high[] = {2, 5, 3, 7};
                if (index == OPEN) continue;
                EQ(read.status, ((index >> low[read.pair]) & 1) << 4 | ((index >> high[read.pair]) & 1) << 5);
                ++status_reads;
            }
            // Lines after the retrace belong to the border above the next
            // picture.
            const int last = (fields * lines - 4) * line - delay;
            for (int position = 0; f && position < total; ++position) {
                const int64_t out = (position < last ? f : f - 1) * total + position + delay;
                uint32_t actual = shown.border;
                if (shown.border_changes) {
                    size_t n = 0;
                    while ((*shown.border_changes)[n].end <= position) ++n;
                    actual = (*shown.border_changes)[n].color;
                    ++border_changes;
                }
                uint32_t expected = colors[overscan.at(out) & mask.at(out)].at(out);
                const int y = position / line % lines, odd = position / line / lines;
                if (position % line == width && y < rows && is_held(out - delay)) {
                    expected = shown.pixels[(y * fields + odd + 1) * width - 1];
                    ++held_border;
                }
                EQ(actual, expected);
            }
            beam(v, 0);
        }
    }
    EQ(border_changes > 1000, true); EQ(held_border > 10, true); EQ(status_reads > 1000, true);
    EQ(open_pixels * 100 < pixels, true);
    // Just before the time that follow_beam() gives, a write still changes no
    // pixel that the beam has passed.
    OTI087 v; mode(v, true);
    cr(v, 6, 30); cr(v, 0x10, 28); cr(v, 0x12, 23); cr(v, 0x15, 25); cr(v, 0x16, 30); cr(v, 7, 0); cr(v, 9, 0);
    double bus = 0;
    v.bus_time = [&] { return bus; };
    for (unsigned start = 0; start < 15; ++start) for (unsigned x : {0, 159}) {
        for (unsigned i = 0; i < 24 * 64; ++i) v.mem_linear_w(i, 1);
        beam(v, 31); beam(v, 0); if (start || x) beam(v, start, x);
        bus = v.time() + v.follow_beam() - v.display_timing().pixel_period();
        const unsigned pixel = (start + 8) * 64 + 20;
        v.mem_linear_w(pixel, 2);
        beam(v, 25); EQ(v.completed_frame().pixels[pixel], color(1));
        beam(v, 0); beam(v, 25); EQ(v.completed_frame().pixels[pixel], color(2));
    }
    // A write cycle can start before the FIFO starts a frame, and end after it.
    // This frame must show its byte and all later ones.
    for (int before = 0; before < 20; ++before) {
        constexpr double TICKS = 36e6;
        OTI087 w; mode(w, true);
        for (unsigned i = 0; i < 8 * 64; ++i) w.mem_linear_w(i, 1);
        beam(w, 9);
        uint64_t tick = uint64_t((w.time() + w.time_until_pos(15, 64)) * TICKS) - before;
        w.bus_time = [&] { return double(tick) / TICKS; };
        w.set_cpu_clock(TICKS / 2, 3);
        oak(w, 0x22, 8);
        for (unsigned pixel : {5, 6 * 64 + 20}) {
            const unsigned waits = w.memory_wait(0xa0000 + pixel, true, tick);
            tick += 5 + 2 * std::max(3U, waits);
            w.advance(w.bus_time());
            w.follow_beam();
            w.memory_w(0xa0000 + pixel, 2);
            tick += 20;
        }
        beam(w, 9);
        const auto picture = w.completed_frame().pixels;
        EQ(picture[6 * 64 + 20], color(2));
        // With a later start, the DRAM reads this byte before its write.
        if (before > 5) EQ(picture[5], color(2));
    }
    std::puts("PASS random changes of all display values at any pixel of the frame");
}

// OTI087DRAM calculates a wait from formulas. This simulation follows the same
// rules one clock at a time, so it finds an error in them. Modes and accesses
// are random, and some accesses come minutes after the one before.
static void dram_checks() {
    struct Simulation {
        OTI087DRAM::Setup setup;
        int64_t clock = -1000000000, line = 0, next_line = 0, busy = 0, access_end = 0;
        double start = 0; // of the line, with a fraction
        int words = 0, read = 0, refresh = 0;
        bool open = false, refreshed = false;
        // First clock at which n words of the line have gone to the picture
        int64_t gone(int n) const {
            return n <= 0 ? line : n > words ? INT64_MAX : int64_t(std::ceil(start + setup.blank + n * setup.word));
        }
        void start_line() {
            const double number = std::floor((double(next_line) - setup.start) / setup.line);
            const int row = int(std::fmod(std::fmod(number, setup.lines) + setup.lines, setup.lines));
            start = setup.start + number * setup.line;
            line = next_line;
            next_line = int64_t(std::floor(start + setup.line)) + 1;
            words = row % setup.field < setup.shown ? setup.words : 0;
            refresh = setup.refresh;
            read = 0;
            busy = access_end;
            open = refreshed = false;
        }
        void read_word() {
            busy = clock + (!setup.paged ? 7 : open ? 2 : 4);
            open = setup.paged;
            ++read;
        }
        void step() {
            if (clock >= next_line) start_line();
            if (clock < busy) return;
            if (refresh && (read >= 16 || !words)) {
                // After an open page, a precharge comes first.
                if (clock < busy + (open ? 3 : 0)) return;
                busy = clock + 7 + !refreshed;
                open = false;
                refreshed = true;
                --refresh;
            } else if (words && read < words + 16 && gone(read - 15) <= clock) {
                read_word();
            }
        }
        // Returns the clock at which the DRAM cycle starts for an access that
        // comes at this clock.
        int64_t access(int64_t at) {
            // After a long time, start two lines before the access: older work
            // has no effect on it.
            if (at - clock > 4 * setup.line) {
                const double number = std::floor((double(at) - setup.start) / setup.line) - 2;
                clock = next_line = int64_t(std::floor(setup.start + number * setup.line)) + 1;
            }
            for (; clock < at; ++clock) step();
            if (clock >= next_line) start_line();
            for (;; ++clock) {
                if (clock < busy) continue;
                const int64_t begin = clock + (open ? 3 : 0);
                int level = read;
                for (int n = 1; n <= words && gone(n) <= begin; ++n) --level;
                if (!words || level >= setup.minimum) {
                    busy = access_end = begin + 7;
                    open = refreshed = false;
                    return begin;
                }
                read_word();
            }
        }
    };
    unsigned random = 1;
    auto pick = [&](unsigned count) {
        random = random * 1103515245 + 12345;
        return int((random >> 16) % count);
    };
    unsigned kept = 0;
    for (int number = 0; number < 300; ++number) {
        OTI087DRAM::Setup setup;
        // As in text, a third of the modes need a whole cycle for each word, and
        // one word more than the line shows.
        setup.paged = pick(3);
        setup.word = (setup.paged ? 2 : 7) + pick(3000) * 0.00937;
        setup.words = 20 + pick(140);
        setup.blank = 60 + pick(400) + pick(1000) * 0.00097;
        setup.line = setup.blank + setup.words * setup.word + pick(60) + 0.377;
        setup.words += !setup.paged;
        setup.start = -pick(5000) * 1.0031;
        setup.refresh = 1 + 2 * pick(3);
        setup.field = 10 + pick(20);
        setup.shown = setup.field - pick(8);
        setup.lines = setup.field * (1 + pick(2));
        setup.minimum = pick(3) ? pick(8) : pick(16);
        setup.write_cache = true;
        // About 18 and 36 MHz. At 36 MHz, a write into the empty write cache
        // can need more wait states than the board adds.
        setup.tick = 40 / (number % 8 ? 36.864 : 73.1);
        setup.board_waits = 3;
        // With these, no time is exactly at a clock or at the end of a wait.
        setup.command = 4.317;
        setup.ready = 2 * setup.tick - 5.0003;
        OTI087DRAM dram;
        dram.place = [](uint32_t address, bool) { return OTI087DRAM::Place{address, 15}; };
        dram.set_up(setup);
        Simulation simulation{setup};
        const int reads = pick(4) * 25, rest = pick(3) ? pick(30) : pick(400);
        uint64_t tick = 1000 + pick(3000);
        int64_t write_end = 0;
        for (int n = 0; n < 600; ++n) {
            const bool write = pick(100) >= reads, posted = write && pick(8) && dram.post(n, tick);
            const unsigned waits = posted ? 0 : dram.access(write, n, tick);
            kept += posted;
            // The command of a write comes one tick later than that of a read,
            // and leaves one tick less for the answer.
            const double command = double(tick + write) * setup.tick + setup.command;
            const int64_t at = int64_t(command), from = std::max(at, write_end), begin = simulation.access(from);
            const int64_t ready = write ? from : begin + 5;
            if (write) write_end = begin + 7;
            const double late = (double(ready) - command - setup.ready + write * setup.tick) / (2 * setup.tick);
            const unsigned expected = std::ceil(std::max(0.0, late));
            EQ(std::max(3U, waits), std::max(3U, expected));
            tick += 6 + 2 * std::max(3U, waits) + rest + pick(rest / 2 + 3);
            if (!pick(100)) tick += uint64_t(pick(30000)) * 1000000;
        }
    }
    EQ(kept > 10000, true);
    std::puts("PASS waits for the DRAM, clock by clock");
}

static void sequencer_checks() {
    // The chip loads its four shift registers every 1, 2 or 4 characters (IBM
    // pp. 2-49, 2-50). Between two loads, each register gets the bits of the
    // next one (82C450 p. 55), and it is a guess that the last one gets zeros.
    // So each character shows the color index of the one before it, shifted right
    // by one. In word mode, a load at the wrong character gives a wrong address.
    // Text gets no new font bits between two loads, which is a guess too.
    OTI087 v;
    for(unsigned kind=0;kind<4;++kind) {
        mode(v,false,kind==1); cr(v,0x17,0x83);
        if(kind==2) gc(v,5,0x20);
        if(kind==3) { gc(v,6,4); attr(v,0x10,0); cr(v,0xa,0x20); }
        for(unsigned a=0;a<32;++a) for(unsigned p=0;p<4;++p) {
            unsigned value=kind==0 ? ((a>>p)&1)*255 : kind==1 ? a*4+p
                : kind==2 ? ((a>>(p<2 ? 0 : 2))&3)*0x55 : p==0 ? 1 : p==1 ? (a&15)<<4|(~a&15) : 0;
            v.mem_linear_w(a*4+p,value);
        }
        if(kind==3) v.mem_linear_w(32*4+2,255);
        for(unsigned bits : {0U,4U,16U,20U}) {
            seq(v,1,1|bits); auto pixels=frame(v);
            unsigned const length=bits&16 ? 4 : bits&4 ? 2 : 1;
            for(unsigned c=0;c<8;++c) for(unsigned pixel=0;pixel<(kind==1 ? 4U : 8U);++pixel) {
                unsigned const later=c%length, address=(c-later)*2;
                unsigned index=address;
                for(unsigned n=0;n<later;++n) index/=2;
                if(kind==1) {
                    unsigned high=(address*4+pixel)/16, low=(address*4+pixel)%16;
                    for(unsigned n=0;n<later;++n) { high/=2; low/=2; }
                    index=high*16+low;
                }
                if(kind==3) index=later ? c*2 : ~(c*2)&15;
                EQ(pixels[c*(kind==1 ? 4 : 8)+pixel],color(index));
            }
        }
    }
    mode(v,false,false); cr(v,0x17,0x8b); seq(v,1,5);
    for(unsigned a=0;a<32;++a) for(unsigned p=0;p<4;++p) v.mem_linear_w(a*4+p,((a>>p)&1)*255);
    auto pixels=frame(v);
    // Mode control bit 3 (count by two) is a separate setting.
    for(unsigned c=0;c<8;++c) EQ(pixels[c*8],color(c%2 ? (c-1)/2 : c));
    mode(v,true); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,a&255);
    auto ordinary=frame(v); seq(v,1,0x15); EQ(frame(v)==ordinary,true);

    // With the extended memory bit clear, the VGA has 64 KiB (IBM p. 2-54).
    // It is a guess that each plane then repeats every 16 KiB inside the Oak's
    // bank.
    v.reset(); enable(v); seq(v,4,4);
    for(unsigned p=0;p<4;++p) v.mem_linear_w(0x1048c+p,0xee);
    for(unsigned quarter=0;quarter<4;++quarter) {
        v.memory_w(0xa0123+quarter*0x4000,0x30+quarter);
        for(unsigned p=0;p<4;++p) EQ(v.mem_linear_r(0x48c+p),0x30+quarter);
        EQ(v.memory_r(0xa0123),0x30+quarter);
    }
    for(unsigned p=0;p<4;++p) EQ(v.mem_linear_r(0x1048c+p),0xee);
    oak(v,0x25,1); v.memory_w(0xa4123,0x78);
    EQ(v.mem_linear_r(0x4048c),0x78); EQ(v.memory_r(0xac123),0x78);
    oak(v,0x25,0); EQ(v.memory_r(0xa8123),0x33);
    seq(v,4,12); v.memory_w(0xa4004,0x91); EQ(v.mem_linear_r(20),0x91);
    seq(v,4,14); v.memory_w(0xa4004,0x92); EQ(v.mem_linear_r(0x10014),0x92);
    EQ(v.mem_linear_r(20),0x91);
    mode(v); cr(v,0xc,0x40); beam(v,12); beam(v,0);
    v.mem_linear_w(0,0x31); v.mem_linear_w(0x10000,0x79);
    seq(v,4,4); pixels=frame(v); EQ(pixels[0],color(0x31));
    seq(v,4,6); pixels=frame(v); EQ(pixels[0],color(0x79));
    // In a packed mode, the extended memory bit has no effect.
    mode(v,true); seq(v,4,12); oak(v,0x25,1); v.memory_w(0xa4004,0x93);
    EQ(v.mem_linear_r(0x14004),0x93); EQ(v.memory_r(0xa4004),0x93);
    std::puts("PASS loads every 1, 2 or 4 characters in four VGA paths, independent counting and EM capacity");
}

static void cursor_checks() {
    OTI087 v; mode(v,true); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,1);
    // Cursor at $2000 x 8 = $10000.
    oak(v,0x48,0x20);
    oak(v,0x4a,2); oak(v,0x4b,3);
    v.mem_linear_w(0x10000,0xcc); v.mem_linear_w(0x10008,0xaa);
    const uint32_t expected[]={color(2),color(3),color(1),color(254),
                               color(2),color(3),color(1),color(254)};
    for(unsigned reverse : {0U,4U}) {
        oak(v,0x4c,1|reverse); auto pixels=frame(v);
        for(unsigned x=0;x<8;++x) EQ(pixels[64+x],expected[reverse?7-x:x]);
        // Y = 0 puts the cursor at row 1.
        EQ(pixels[0],color(1));
    }
    oak(v,0x4c,1); oak(v,0x44,61); auto pixels=frame(v);
    // A crop of 61 leaves three columns of the cursor.
    EQ(pixels[64+3],color(1));
    oak(v,0x44,64); pixels=frame(v); EQ(pixels[64],color(1));
    oak(v,0x44,0); oak(v,0x45,64); pixels=frame(v); EQ(pixels[64],color(1));
    oak(v,0x45,0);
    // Cursor, palette mask and pitch change in the same line. Pixels before the
    // beam must stay.
    output(v,2,8); oak(v,0x41,16); cr(v,0x13,1); v.io_w(0x3c6,3); beam(v,8);
    pixels=beam_frame(v); EQ(pixels[64],color(2)); EQ(pixels[2*64],color(2)); EQ(pixels[2*64+16],color(2));
    for(unsigned rate=0;rate<4;++rate) {
        mode(v,true); oak(v,0x48,0x20); oak(v,0x4a,2); oak(v,0x4b,3); oak(v,0x4c,9|(rate<<4));
        unsigned on=0,off=0,period=4<<rate;
        for(unsigned f=0;f<period*2;++f) {
            pixels=beam_frame(v);
            if ((v.frame_number()/period)&1) { EQ(pixels[64],color(1)); ++off; }
            else { EQ(pixels[64],color(2)); ++on; }
            beam(v,0);
        }
        EQ(on,period); EQ(off,period);
    }
    std::puts("PASS Oak cursor planes/order/presets/blink and simultaneous raster controls");
}

static void cursor_position_checks() {
    // Oak's Windows driver uses signed positions, and its Y is the row above
    // the cursor (STD8_HC.DRV offsets $56AD-$56C6 and $5537-$557A). This model
    // also adds one to a negative Y. X = -14 is in the list because the driver
    // avoids it for an unknown reason (docs/06-video.md, "Hardware cursor").
    OTI087 v;
    for (int x : {-65,-64,-15,-14,-2,0,3})
    for (int y : {-65,-64,-2,-1,0,2,7}) {
        mode(v,true);
        for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,1);
        for(unsigned a=0;a<1024;++a) v.mem_linear_w(0x10000+a,0);
        // One pixel of the cursor, at row 2 and column 2, has the second color.
        v.mem_linear_w(0x10000+2*16+8,0x20);
        oak(v,0x48,0x20); oak(v,0x4a,2); oak(v,0x4b,3); oak(v,0x4c,5);
        oak(v,0x40,uint16_t(x)>>8); oak(v,0x41,x);
        oak(v,0x42,uint16_t(y)>>8); oak(v,0x43,y);
        auto pixels=frame(v);
        int top=y+1;
        for(int row=0;row<8;++row) for(int col=0;col<64;++col) {
            bool inside=col>=x && col<x+64 && row>=top && row<top+64;
            EQ(pixels[row*64+col],color(!inside ? 1 : col==x+2 && row==top+2 ? 3 : 2));
        }
    }
    mode(v,true);
    for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,1);
    for(unsigned a=0;a<1024;++a) v.mem_linear_w(0x10000+a,0);
    oak(v,0x48,0x20); oak(v,0x4a,2); oak(v,0x4c,5);
    oak(v,0x40,255); oak(v,0x41,254); oak(v,0x42,255); oak(v,0x43,254);
    beam(v,0); output(v,2,8);
    oak(v,0x40,0); oak(v,0x41,16); oak(v,0x42,0); oak(v,0x43,2);
    beam(v,8);
    auto pixels=beam_frame(v);
    for(unsigned row=0;row<8;++row) for(unsigned col=0;col<64;++col) {
        bool old=row<2 || (row==2 && col<8);
        bool visible=old ? col<62 : row>=3 && col>=16;
        EQ(pixels[row*64+col],color(visible ? 2 : 1));
    }
    std::puts("PASS signed Oak cursor clipping, Y+1 offset and mid-frame X/Y changes");
}

static void cursor_index_checks() {
    // An inverted cursor pixel inverts the palette index before the Bt481 (Oak
    // p. 21), which then applies its pixel mask and palette (L481A_C p. 14).
    // Colors 0 and 1 are the same here, but their inverted indexes have
    // different colors: a renderer that inverts the drawn color would fail.
    auto palette = [](unsigned i) -> uint32_t {
        return i < 2 ? 0xff123456 : uint32_t(VideoColor(i ^ 0x71, i * 37, i * 13));
    };
    auto source = [](unsigned a) { return a % 4 < 2 ? a % 4 : a & 255; };
    OTI087 v;
    for (unsigned kind = 0; kind < 3; ++kind)
    for (unsigned precision : {6U, 8U})
    for (unsigned mask : {255U, 127U, 0U}) {
        bool const packed = kind == 0;
        mode(v, packed);
        if (kind == 2) seq(v, 4, 14);
        v.dac().command_w(1); v.dac().address_w(2);
        v.dac().mask_w(precision == 8 ? 0x1e : 0x1c); v.dac().command_w(0);
        for (unsigned i = 0; i < 256; ++i) v.dac().set_color(i, palette(i));
        for (unsigned a = 0; a < 2048; ++a) v.mem_linear_w(a, source(a));
        for (unsigned a = 0; a < 1024; ++a) v.mem_linear_w(0x10000 + a, 255);
        oak(v, 0x48, 0x20); oak(v, 0x4c, 5); v.io_w(0x3c6, mask);
        // Panning, byte panning and the split must move the index and the
        // picture together (IBM pp. 2-64, 2-77, 2-95).
        attr(v, 0x13, packed ? 3 : 6); attr(v, 0x10, packed ? 0x21 : 0x61);
        cr(v, 8, packed ? 0 : 0x20); cr(v, 7, 0); cr(v, 9, 0); cr(v, 0x18, 2);
        beam(v, 0);
        auto pixels = frame(v);
        unsigned const width = packed ? 64 : 32;
        for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < width; ++x) {
            unsigned const row = y < 3 ? y : y - 3;
            unsigned const address = row * width + (packed ? 0 : 4) + (y < 3 ? 3 : 0) + x;
            unsigned const index = (source(address) ^ (y ? 255 : 0)) & mask;
            EQ(pixels[y * width + x], palette(index) & (precision == 8 ? 0xffffffff : 0xfffcfcfc));
        }
    }
    // With nine dots for a character, some pixels contain the ninth dot, which
    // has no bits in the VRAM. An inverted pixel must use the same bits as the
    // picture.
    mode(v); seq(v, 1, 0);
    for (unsigned a = 0; a < 2048; ++a) v.mem_linear_w(a, a * 29);
    for (unsigned a = 0; a < 1024; ++a) v.mem_linear_w(0x10000 + a, 255);
    oak(v, 0x48, 0x20);
    auto const plain = frame(v);
    oak(v, 0x4c, 5);
    auto const inverted = frame(v);
    EQ(v.display_timing().width, 36);
    for (unsigned n = 0; n < plain.size(); ++n) EQ(inverted[n], n < 36 ? plain[n] : plain[n] ^ 255);
    // A new mask, palette and pitch in the same line also apply to an inverted
    // pixel. Pixels before the beam must stay, and pixel 16 repeats pixel 15
    // while the Bt481 stores the color.
    mode(v, true);
    for (unsigned a = 0; a < 2048; ++a) v.mem_linear_w(a, 1);
    for (unsigned a = 0; a < 1024; ++a) v.mem_linear_w(0x10000 + a, 255);
    oak(v, 0x48, 0x20); oak(v, 0x4c, 5);
    beam(v, 0); output(v, 2, 16); v.io_w(0x3c6, 127);
    v.io_w(0x3c8, 126); v.io_w(0x3c9, 0x31); v.io_w(0x3c9, 0x57); v.io_w(0x3c9, 0x93);
    cr(v, 0x13, 1); beam(v, 8);
    auto pixels = beam_frame(v);
    for (unsigned y = 0; y < 8; ++y) for (unsigned x = 0; x < 64; ++x)
        EQ(pixels[y * 64 + x], !y ? color(1) : y < 2 || (y == 2 && x < 17) ? color(254) : 0xff315793);
    // Bit 1 lets the cursor go into the border (Oak p. 46). There it inverts
    // the index of the overscan color, which has eight bits (IBM p. 2-94).
    mode(v, true); attr(v, 0x11, 0x35); oak(v, 0x48, 0x20);
    oak(v, 0x41, 60); oak(v, 0x4c, 7); cr(v, 2, 12);
    std::vector<uint32_t> border(96 * 8);
    v.render({border.data(), 96, 8, 96}, {0, 95, 0, 7});
    for (unsigned x = 64; x < 96; ++x) EQ(border[96 + x], color(0xca));
    std::puts("PASS cursor index inversion before Bt481 precision/mask/palette, panning, split, history and overscan");
}

static void cursor_size_checks() {
    // A cursor has 64 x 64 pixels (Oak pp. 44-46), also when a pixel is two
    // dots (IBM p. 2-92). A slower dot clock (IBM p. 2-50) changes only the
    // time.
    OTI087 v;
    for (unsigned kind = 0; kind < 4; ++kind)
    for (unsigned clock : {1U, 9U})
    for (unsigned preset : {0U, 31U, 63U}) {
        mode(v, kind < 2); seq(v, 1, clock);
        if (kind == 1) attr(v, 0x10, 0x41);
        if (kind == 3) seq(v, 4, 14);
        cr(v, 0, 47); cr(v, 1, 23); cr(v, 2, 24); cr(v, 3, 30); cr(v, 4, 32); cr(v, 5, 36);
        cr(v, 6, 98); cr(v, 0x10, 90); cr(v, 0x11, 0x1f); cr(v, 0x12, 79);
        cr(v, 0x13, 12); cr(v, 0x15, 80); cr(v, 0x16, 95);
        for (unsigned a = 0; a < 32768; ++a) v.mem_linear_w(a, 1);
        for (unsigned row = 0; row < 64; ++row) for (unsigned a = 0; a < 16; ++a)
            v.mem_linear_w(0x10000 + row * 16 + a, a < 8 ? 0 : row & 1 ? 0xaa : 0x55);
        oak(v, 0x48, 0x20); oak(v, 0x4a, 2); oak(v, 0x4b, 3); oak(v, 0x4c, 5);
        oak(v, 0x41, 7); oak(v, 0x43, 2); oak(v, 0x44, preset); oak(v, 0x45, preset);
        auto pixels = frame(v);
        unsigned const width = kind == 0 ? 192 : 96;
        EQ(v.display_timing().width, width); EQ(v.display_timing().height, 80);
        for (unsigned y = 0; y < 80; ++y) for (unsigned x = 0; x < width; ++x) {
            bool const inside = x >= 7 && x < 7 + 64 - preset && y >= 3 && y < 3 + 64 - preset;
            EQ(pixels[y * width + x], color(inside ? 2 + ((x - 7 + y - 3) & 1) : 1));
        }
    }
    std::puts("PASS 64x64 cursor size and presets with one/two dot clocks per pixel and divided dot clock");
}

static void packed_address_checks() {
    // A packed mode counts the pitch in units of 16 bytes (docs/06-video.md,
    // "Packed-pixel mode and the CRTC") and the start address in units of eight
    // (docs/15-oak-drawing.md, "Display features that cost no drawing"). Preset
    // row, repeated rows and split work as in a VGA (IBM pp. 2-65 to 2-77).
    OTI087 v; mode(v,true);
    for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
    auto pixels=frame(v); EQ(pixels[64],color(64));
    pixels=frame(v); EQ(pixels[64],color(64));
    cr(v,0x13,1); pixels=frame(v); EQ(pixels[64],color(16));
    cr(v,0x0d,1); pixels=frame(v); EQ(pixels[0],color(8));
    cr(v,0x18,2); cr(v,7,0); cr(v,9,0); pixels=frame(v);
    EQ(pixels[2*64],color(40)); EQ(pixels[3*64],color(0));
    cr(v,0x18,255); cr(v,7,0x10); cr(v,9,0x41); pixels=frame(v);
    EQ(pixels[64],color(8)); EQ(pixels[2*64],color(24));
    cr(v,8,1); pixels=frame(v); EQ(pixels[64],color(24));
    cr(v,8,0); cr(v,9,0xc0); pixels=frame(v);
    EQ(pixels[64],color(8)); EQ(pixels[2*64],color(24));
    cr(v,9,0x40); oak(v,0x14,0x80); pixels=frame(v);
    EQ(pixels[0],color(8)); EQ(pixels[64],color(24)); EQ(pixels[2*64],color(40));
    cr(v,0x18,2); cr(v,7,0); cr(v,9,0); pixels=frame(v);
    EQ(pixels[6*64],color(0)); EQ(pixels[7*64],color(0));
    // With the hardware cursor on, the general renderer draws the picture. Its
    // odd field must also start at address zero below the split.
    oak(v,0x4c,1); oak(v,0x44,64); pixels=frame(v);
    EQ(pixels[6*64],color(0)); EQ(pixels[7*64],color(0));
    std::puts("PASS packed row reuse across pitch, start, split, preset, double scan and interlace");
}

static void dma_checks() {
    std::array<uint8_t,SSCard::ROM_SIZE> rom{}; rom[0]=0x76;
    SSCard card(rom.data(),18'000'000); auto &v=card.video(); enable(v);
    // On the board, the half-select latch gives the Oak its address bit 19 for
    // the window at $A0000.
    card.memory_read(0x50000);
    oak(v,0x23,1); oak(v,0x24,2); gc(v,5,1); seq(v,2,11);
    for(unsigned a=0;a<16;++a) {
        v.mem_linear_w(0x40000+4*0x100+a,0x40+a);
        v.mem_linear_w(0x80000+4*0x200+a,0xee);
    }
    auto &z=card.processor(); z.write_register(0x32,0); z.write_register(0x36,0);
    const uint8_t regs[]={0,1,10,0,2,10,4,0};
    for(unsigned i=0;i<8;++i) z.write_register(0x20+i,regs[i]);
    z.write_register(0x31,2); z.write_register(0x30,0x41); card.catch_up(1800);
    EQ(z.read_register(0x26),0); EQ(z.read_register(0x27),0);
    for(unsigned a=0;a<16;++a) EQ(v.mem_linear_r(0x80000+4*0x200+a),(a%4==2)?0xee:0x40+a);
    std::puts("PASS Z180 DMA0 independently banked unchained VGA latch copy and map mask");
}
static void revision_e_checks() {
    // Values from Oak's revision E (docs/06-video.md, "Which Oak chip";
    // docs/reference/oti087-registers.md, "Identification, configuration and
    // bus fields").
    OTI087 v; enable(v);
    EQ(read(v,0x3de,0),1); EQ(read(v,0x3de,1),0x20); EQ(read(v,0x3de,2),0);
    for(unsigned value=0;value<256;++value) {
        v.io_w(0x3de,value); EQ(v.io_r(0x3de),value);
        oak(v,0,value); oak(v,1,value);
        EQ(read(v,0x3de,0),1); EQ(read(v,0x3de,1),0x20);
        oak(v,2,value); EQ(read(v,0x3de,2),value&6);
        oak(v,4,value); EQ(read(v,0x3de,4),value&31);
        oak(v,8,value); EQ(read(v,0x3de,8),1);
    }
    v.reset(); enable(v); EQ(read(v,0x3de,2),0);
    // Oak's true-color driver 8ETRU640.DRV stores red, green, blue in this
    // order and sets Command A to $F0 (docs/06-video.md, "24-bit (true-color)
    // pixels"). This line also has pixels that don't fill a complete vector.
    mode(v,true); oak(v,0x21,6); v.dac().command_w(0xf0);
    const unsigned rgb[][3]={{255,0,0},{0,255,0},{0,0,255},{0x12,0x67,0xab}};
    for(unsigned x=0;x<64;++x) for(unsigned c=0;c<3;++c) v.mem_linear_w(x*3+c,rgb[x%4][c]);
    auto pixels=frame(v);
    for(unsigned x=0;x<64;++x) EQ(pixels[x],0xff000000|(rgb[x%4][0]<<16)|(rgb[x%4][1]<<8)|rgb[x%4][2]);
    std::vector<uint32_t> clipped(pixels.size());
    v.render({clipped.data(),64,int(pixels.size()/64),64},{1,62,0,0});
    for(unsigned x=1;x<=62;++x) EQ(clipped[x],pixels[x]);
    std::puts("PASS OTI-087X revision E IDs, index, size, local-bus/strap fields and RGB byte order");
}

static void wide_function_checks() {
    // Each byte of a write from the wide latch follows the rules of a VGA
    // write, and mode 0 writes four pixels, as Oak's drivers need
    // (docs/15-oak-drawing.md, "The standard VGA graphics controller").
    OTI087 v; enable(v); oak(v,0x21,4); seq(v,4,14); seq(v,2,0);
    const unsigned saved[]={0x12,0x34,0x56,0x78,0x87,0x65,0x43,0x21};
    for(unsigned wm=0;wm<4;++wm) for(unsigned fn=0;fn<4;++fn)
    for(unsigned rotate=0;rotate<8;++rotate) for(unsigned mask : {0U,0x39U,0xc6U,255U})
    for(unsigned sr : {0U,5U,10U,15U}) for(unsigned esr : {0U,9U,15U})
    for(unsigned swap : {0U,32U}) for(unsigned order : {0U,16U}) {
        oak(v,0x22,16|swap); oak(v,0x30,8|order); oak(v,0x34,0xa5);
        gc(v,0,sr); gc(v,1,esr); gc(v,3,fn*8+rotate); gc(v,5,wm); gc(v,8,mask);
        oak(v,0x35,0);
        v.io_w(0x3de,0x36); for(unsigned value:saved) v.io_w(0x3df,value);
        for(unsigned address=0;address<8;++address) {
            for(unsigned p=0;p<8;++p) v.mem_linear_w(0x100+p,0xee);
            v.memory_w(0xa0100+address,0x96);
            for(unsigned p=0;p<8;++p) {
                bool selected=(p/4==(address&1)) && ((0xa5>>(order?7-p:p))&1);
                EQ(v.mem_linear_r(0x100+p),selected ? written(wm,fn,rotate,0x96,p&3,sr,esr,mask,saved[p^(swap?4:0)]) : 0xee);
            }
        }
    }
    // Four pixels are also written with the wide latch off, which is a guess.
    gc(v,0,0); gc(v,1,0); gc(v,3,0); gc(v,5,0); gc(v,8,255);
    for(unsigned wide : {0U,16U}) for(unsigned address=0;address<8;++address) {
        oak(v,0x22,wide); oak(v,0x30,8); oak(v,0x34,255);
        for(unsigned p=0;p<8;++p) v.mem_linear_w(0x100+p,0xee);
        v.memory_w(0xa0100+address,0x5a);
        for(unsigned p=0;p<8;++p) EQ(v.mem_linear_r(0x100+p),p/4==(address&1) ? 0x5a : 0xee);
    }
    // Without the pixel mask, the same rules write one byte.
    oak(v,0x30,0); seq(v,2,15); gc(v,3,0x18); gc(v,8,0x3c);
    oak(v,0x22,0x30); oak(v,0x35,0); v.io_w(0x3de,0x36);
    for(unsigned value:saved) v.io_w(0x3df,value);
    for(unsigned p=0;p<8;++p) {
        v.memory_w(0xa0100+p,0x96);
        EQ(v.mem_linear_r(0x100+p),written(0,3,0,0x96,p&3,0,0,0x3c,saved[p^4]));
    }
    // In a planar mode, address bit 0 selects the half of the wide latch. A copy
    // between an even and an odd address needs the swap (Oak p. 42).
    oak(v,0x21,0); oak(v,0x30,0); seq(v,4,6); seq(v,2,15); gc(v,6,5); gc(v,8,255); gc(v,3,0);
    for(unsigned source=0;source<2;++source) for(unsigned target=0;target<2;++target)
    for(unsigned swap : {0U,32U}) for(unsigned wide : {0U,16U}) for(unsigned fn : {0U,3U}) {
        for(unsigned p=0;p<8;++p) { v.mem_linear_w(0x200+p,saved[p]); v.mem_linear_w(0x300+p,0xee); }
        oak(v,0x22,wide|swap); gc(v,3,fn*8); gc(v,5,fn ? 0 : 1);
        v.memory_r(0xa0080+source); v.memory_w(0xa00c0+target,0x96);
        for(unsigned p=0;p<4;++p) {
            unsigned const latch=wide ? saved[(target*4+p)^(swap ? 4 : 0)] : saved[source*4+p];
            EQ(v.mem_linear_r(0x300+target*4+p),fn ? latch^0x96 : latch);
        }
    }
    // It is a guess that expanded colors don't use the VGA's functions.
    oak(v,0x21,4); oak(v,0x22,0); seq(v,4,14); gc(v,3,0x18); gc(v,5,0);
    oak(v,0x30,1); oak(v,0x31,0x5a); oak(v,0x32,0xa5); v.memory_w(0xa0100,0xc3);
    for(unsigned p=0;p<4;++p) EQ(v.mem_linear_r(0x100+p),(0xc3>>(7-p))&1 ? 0x5a : 0xa5);
    std::puts("PASS per-byte wide-latch functions, masks, set/reset, swap and mode-0 half fills");
}

static void memory_end_and_pan_checks() {
    // Addresses past 1 MiB select DRAM that the card doesn't have
    // (docs/15-oak-drawing.md, "Hardware scrolling"). $FF is a guess.
    OTI087 v; mode(v,true); seq(v,4,14);
    v.mem_linear_w(0,0x12); v.mem_linear_w(0xfffff,0x34);
    for(unsigned address : {0x100000U,0x1fffffU,0x200000U}) {
        v.mem_linear_w(address,0x91); EQ(v.mem_linear_r(address),255);
    }
    EQ(v.mem_linear_r(0),0x12); EQ(v.mem_linear_r(0xfffff),0x34);
    oak(v,0x22,16); oak(v,0x23,16); EQ(v.memory_r(0xa0000),255);
    oak(v,0x24,0); oak(v,0x30,8); oak(v,0x34,255); gc(v,5,1);
    v.memory_w(0xa0100,0); for(unsigned p=0;p<4;++p) EQ(v.mem_linear_r(0x100+p),255);
    gc(v,5,0); oak(v,0x30,0); oak(v,0x24,16); v.memory_w(0xa0000,0x87); EQ(v.mem_linear_r(0),0x12);
    // A linear window of 2 MiB at $200000. For its upper half the card has no
    // memory.
    oak(v,5,0x2d);
    v.memory_w(0x200000,0x56); v.memory_w(0x300000,0x78);
    EQ(v.memory_r(0x200000),0x56); EQ(v.memory_r(0x300000),255);
    // In a planar mode, bank 4 is the first one past the 1 MiB.
    oak(v,5,0); oak(v,0x21,0); seq(v,4,6); oak(v,0x25,4);
    EQ(v.memory_r(0xa0000),255); v.memory_w(0xa0000,0x91); EQ(v.mem_linear_r(0),0x56);
    // Packed modes pan by one pixel for each step (docs/15-oak-drawing.md,
    // "Horizontal pixel panning"). All of these must agree: the fast renderer,
    // its second picture and the general renderer.
    for(unsigned x=0;x<16;++x) {
        mode(v,true); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,a&255);
        cr(v,0xd,x/8); attr(v,0x13,x%8); beam(v,12); beam(v,0);
        auto pixels=frame(v); auto repeated=frame(v); EQ(pixels==repeated,true);
        for(unsigned p=0;p<64;++p) EQ(pixels[p],color(x+p));
        std::vector<uint32_t> general(pixels.size());
        v.render({general.data(),64,8,64},{0,63,0,7}); EQ(pixels==general,true);
        attr(v,0x10,0x21); cr(v,7,0); cr(v,9,0); cr(v,0x18,2); pixels=frame(v);
        EQ(pixels[3*64],color(0));
    }
    mode(v,true); for(unsigned a=0;a<64;++a) v.mem_linear_w(a,0x33);
    for(unsigned a=0;a<8;++a) v.mem_linear_w(0xffff8+a,0x20+a);
    cr(v,0xc,255); cr(v,0xd,255); oak(v,0x17,1); beam(v,12); beam(v,0);
    auto pixels=frame(v);
    for(unsigned x=0;x<64;++x) EQ(pixels[x],color(x<8?0x20+x:255));
    for(unsigned x=0;x<64;++x) EQ(pixels[64+x],color(255));
    oak(v,0x17,2); cr(v,0xc,0); cr(v,0xd,0); beam(v,12); beam(v,0);
    pixels=frame(v); for(uint32_t pixel:pixels) EQ(pixel,color(255));
    // A row that crosses from one 256 KiB block of the storage to the next,
    // with each panning value and short parts of the row.
    for(unsigned pan=0;pan<8;++pan) {
        mode(v,true);
        for(unsigned a=0x3fff8;a<0x40050;++a) v.mem_linear_w(a,a&255);
        cr(v,0xc,0x7f); cr(v,0xd,255); attr(v,0x13,pan); beam(v,12); beam(v,0);
        pixels=frame(v);
        for(unsigned x=0;x<64;++x) EQ(pixels[x],color((0x3fff8+pan+x)&255));
        for(unsigned start=0;start<4;++start) for(unsigned width=1;width<=20;++width) {
            std::vector<uint32_t> clipped(pixels.size());
            v.render({clipped.data(),64,8,64},{int(start),int(start+width-1),0,0});
            for(unsigned x=start;x<start+width;++x) EQ(clipped[x],pixels[x]);
        }
    }
    std::puts("PASS unpopulated DRAM without mirroring, latch reads, linear/planar banks and fine packed scrolling");
}

// docs/15-oak-drawing.md, "Hardware scrolling" to "Bands that start anywhere";
// IBM pp. 2-67, 2-77, 2-95 and 2-103.
static void display_address_and_pan_checks() {
    // Oak mode $58: 1280 pixels in 16 colors with 160 addresses in a row. Row
    // 409 goes past address 65,535.
    OTI087 v; mode(v,false,false);
    cr(v,0,195); cr(v,1,159); cr(v,2,160); cr(v,3,0x80); cr(v,4,170); cr(v,5,15);
    cr(v,6,0xae); cr(v,7,0x1f); cr(v,9,0x40); cr(v,0x10,0xa4); cr(v,0x12,0x9f);
    cr(v,0x13,0x50); cr(v,0x15,0xa0); cr(v,0x16,0xaa);
    EQ(v.display_timing().width,1280); EQ(v.display_timing().height,416);
    // Store at each address its own number, as eight pixels of four bits, so
    // that the picture shows which address it came from. Memory that the card
    // doesn't have shows $FFFFFFFF.
    auto put=[&](uint32_t a) {
        for(unsigned p=0;p<4;++p) {
            uint8_t byte=0;
            for(unsigned k=0;k<8;++k) byte|=((a>>(4*(7-k)+p))&1)<<(7-k);
            v.mem_linear_w(a*4+p,byte);
        }
    };
    auto shown=[](const std::vector<uint32_t> &pixels, unsigned y, unsigned cell) {
        uint32_t a=0;
        for(unsigned k=0;k<8;++k) a=a<<4|(pixels[y*1280+cell*8+k]&15);
        return a;
    };
    for(uint32_t a=0;a<66000;++a) put(a);
    for(uint32_t a=0x3fff0;a<0x40000;++a) put(a);
    beam(v,420); beam(v,0);
    auto pixels=frame(v);
    for(unsigned y=408;y<=410;++y) for(unsigned cell=0;cell<160;++cell) EQ(shown(pixels,y,cell),y*160+cell);
    EQ(shown(pixels,409,95),65535); EQ(shown(pixels,409,96),65536);
    // End of the memory: past the last address, the picture must not show
    // address zero.
    cr(v,0xc,0xff); cr(v,0xd,0xf0); oak(v,0x17,3); beam(v,420); beam(v,0);
    pixels=frame(v);
    for(unsigned cell=0;cell<160;++cell) EQ(shown(pixels,0,cell),cell<16?0x3fff0+cell:0xffffffff);
    for(unsigned cell=0;cell<160;++cell) EQ(shown(pixels,1,cell),0xffffffff);

    // A new start address applies only at the start of the vertical retrace,
    // here at line 12.
    mode(v,true); for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
    v.mem_linear_w(0x80010,0x5a);
    beam(v,2); cr(v,0xd,1); beam(v,11); pixels=beam_frame(v);
    EQ(pixels[0],color(0)); EQ(pixels[7*64],color(0xc0));
    pixels=frame(v); EQ(pixels[0],color(8));
    beam(v,13); cr(v,0xd,2); pixels=frame(v); EQ(pixels[0],color(8));
    pixels=frame(v); EQ(pixels[0],color(16));
    beam(v,3); oak(v,0x17,1); beam(v,11); pixels=beam_frame(v); EQ(pixels[0],color(16));
    pixels=frame(v); EQ(pixels[0],color(0x5a));

    // A new panning value doesn't wait for the retrace. A start address from
    // the picture and a panning value from the retrace show in the same frame.
    mode(v,true); for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
    beam(v,2); cr(v,0xd,1); beam(v,12); attr(v,0x13,3);
    pixels=beam_frame(v); EQ(pixels[0],color(0));
    pixels=frame(v);
    for(unsigned y=0;y<8;++y) EQ(pixels[y*64],color((8+3+y*64)&255));
    // A panning value that is written in the middle of a line shows from the
    // next line.
    mode(v,true); for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
    beam(v,3,8); attr(v,0x13,2); beam(v,8); pixels=beam_frame(v);
    for(unsigned y=0;y<8;++y) for(unsigned x:{0U,8U,63U})
        EQ(pixels[y*64+x],color((y*64+x+(y>3?2:0))&255));
    mode(v); for(unsigned a=0;a<2048;++a) v.mem_linear_w(a,a&255);
    beam(v,3,8); attr(v,0x13,4); beam(v,8); pixels=beam_frame(v);
    for(unsigned y=0;y<8;++y) for(unsigned x:{0U,8U,31U})
        EQ(pixels[y*32+x],color((y*32+x+(y>3?2:0))&255));

    // Below the split, the rows start again at address zero. With attribute
    // mode bit 5 set, they don't pan.
    for(unsigned compat:{0U,1U}) {
        mode(v,true); for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
        cr(v,0xd,1); attr(v,0x13,3); attr(v,0x10,compat?0x21:1);
        cr(v,0x18,2); cr(v,7,0); cr(v,9,0);
        for(unsigned frames=0;frames<2;++frames) {
            pixels=frame(v);
            for(unsigned y=0;y<8;++y) for(unsigned x:{0U,63U})
                EQ(pixels[y*64+x],color(((y<3?8+y*64+3:(y-3)*64+(compat?0:3))+x)&255));
        }
    }

    // A new pitch during the frame moves all rows after it.
    mode(v,true); for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,a&255);
    beam(v,2,3); cr(v,0x13,1); beam(v,8); pixels=beam_frame(v);
    const unsigned rows[]={0,64,128,144,160,176,192,208};
    for(unsigned y=0;y<8;++y) EQ(pixels[y*64],color(rows[y]));
    std::puts("PASS display address past 64K, 1 MB end, start latch, unlatched pan, split restart and mid-frame offset");
}

static void cursor_087x_checks() {
    // A cursor shows only in 256-color modes, as the program WHATVGA found
    // (docs/06-video.md, "Hardware cursor").
    OTI087 v;
    for(unsigned kind=0;kind<10;++kind) {
        mode(v,kind>=4 && kind<=8,kind>=2 && kind<=8);
        if(kind==0) { gc(v,6,4); attr(v,0x10,0); }
        if(kind==3) seq(v,4,14);
        if(kind>=5 && kind<=8) { oak(v,0x21,kind>=7?6:5); v.dac().command_w(kind==5?0xa0:kind==6?0xe0:kind==7?0xf0:0xd0); }
        if(kind==9) gc(v,5,0x20);
        for(unsigned a=0;a<4096;++a) v.mem_linear_w(a,1);
        for(unsigned a=0;a<1024;++a) v.mem_linear_w(0x10000+a,0);
        oak(v,0x48,0x20); oak(v,0x4a,0x82); v.io_w(0x3c6,0x7f);
        auto without=frame(v); oak(v,0x4c,1); auto with=frame(v);
        if(kind>=2 && kind<=4) EQ(with[v.display_timing().width],color(2));
        else EQ(with==without,true);
    }
    // Y position with each value of the crop register. In interlace, the cursor
    // is two times as high, which is probable but not documented.
    for(unsigned interlace : {0U,128U}) for(unsigned preset=0;preset<64;++preset)
    for(int y : {-2,-1,0,1}) {
        mode(v,true); cr(v,6,148); cr(v,0x12,127); cr(v,0x15,128); cr(v,0x16,145);
        cr(v,0x10,140); cr(v,0x11,0x1f); oak(v,0x14,interlace); beam(v,0);
        for(unsigned a=0;a<16384;++a) v.mem_linear_w(a,1);
        for(unsigned row=0;row<64;++row) for(unsigned a=0;a<16;++a)
            v.mem_linear_w(0x10000+row*16+a,a<8?0:row&1?255:0);
        oak(v,0x48,0x20); oak(v,0x4a,2); oak(v,0x4b,3); oak(v,0x4c,5);
        oak(v,0x45,preset); oak(v,0x42,uint16_t(y)>>8); oak(v,0x43,y);
        auto pixels=frame(v); unsigned scale=interlace?2:1;
        int top=(y+1)*int(scale),height=(64-preset)*scale;
        for(int row=0;row<v.display_timing().height;++row) {
            bool inside=row>=top && row<top+height;
            EQ(pixels[row*64],color(inside ? 2+((unsigned(row-top)/scale+preset)&1) : 1));
        }
    }
    std::puts("PASS cursor mode gating, Bt481 indexes/mask, every preset Y+1 and probable interlace height");
}

static void test_register_checks() {
    // Extended register $03 reads back as written (Oak p. 33). CRTC $10 and $11
    // never read as a light pen position (docs/14-custom-code.md, "The current
    // line").
    OTI087 v;
    mode(v, true);
    EQ(read(v, 0x3de, 3), 0);
    for (unsigned data = 0; data < 256; ++data) {
        oak(v, 3, data);
        EQ(read(v, 0x3de, 3), data);
    }
    v.reset(); enable(v); EQ(read(v, 0x3de, 3), 0);

    // A byte can be read back at once, with the write cache and its flush on or
    // off.
    for (unsigned cache : {0U, 8U}) for (unsigned control : {0U, 0x10U, 0x80U, 0x90U}) {
        mode(v, true); seq(v, 4, 14); oak(v, 0x22, cache); oak(v, 3, control);
        for (unsigned a = 0; a < 32; ++a) {
            v.memory_w(0xa0000 + a, a ^ 0x93);
            EQ(v.memory_r(0xa0000 + a), a ^ 0x93);
            EQ(v.mem_linear_r(a), a ^ 0x93);
        }
    }
    // With chain-4 off, a read gets the plane of the Read Map Select register
    // (IBM p. 2-83).
    mode(v, true);
    for (unsigned a = 0; a < 16; ++a) v.mem_linear_w(a, a ^ 0x93);
    for (unsigned plane = 0; plane < 4; ++plane) {
        gc(v, 4, plane);
        for (unsigned a = 0; a < 16; ++a) EQ(v.memory_r(0xa0000 + a), (a / 4 * 4 + plane) ^ 0x93);
    }
    // Test modes without a defined output show the normal picture, which is a
    // guess.
    for (unsigned kind = 0; kind < 5; ++kind) {
        mode(v, kind == 4, kind == 2 || kind == 4);
        if (kind == 0) { gc(v, 6, 4); attr(v, 0x10, 0); }
        if (kind == 3) gc(v, 5, 0x20);
        for (unsigned a = 0; a < 4096; ++a) v.mem_linear_w(a, a * 17 + 39);
        auto normal = frame(v);
        for (unsigned data : {0x08U, 0x10U, 0x40U, 0x80U, 0x81U, 0x82U, 0x83U, 0x84U, 0x86U, 0x87U}) {
            oak(v, 3, data);
            EQ(frame(v) == normal, true);
        }
    }

    // Bit 5 toggles only the VSYNC pin. Status register, interrupt and beam
    // must stay the same, at each position of the raster.
    mode(v, true);
    // Both sync pulses are low.
    v.io_w(0x3c2, 0xc3);
    for (unsigned cr03 : {20U, 148U}) {
        cr(v, 3, cr03);
        unsigned blank_edges = 0;
        for (int y = 0; y < 16; ++y) {
            bool was_blank = true;
            for (int x = 0; x < 160; ++x) {
                beam(v, y, x);
                unsigned status = v.io_r(0x3da);
                EQ(status & 1, x >= 64 || y >= 8);
                EQ(status & 8, y >= 12 && y < 14 ? 8 : 0);
                if (!(status & 1) && was_blank) ++blank_edges;
                was_blank = status & 1;
                EQ(read(v, 0x3d4, 0x10), 12);
                EQ(read(v, 0x3d4, 0x11), 0x1e);
                bool irq = v.cint_r();
                auto number = v.frame_number();
                int sync = v.vsync_r();
                unsigned before = read(v, 0x3de, 3);
                oak(v, 3, before ^ 0x20);
                EQ(v.vsync_r(), sync ^ 1);
                oak(v, 3, before ^ 0x20);
                EQ(v.vsync_r(), sync ^ 1);
                EQ(v.io_r(0x3da), status);
                EQ(v.cint_r(), irq);
                EQ(v.frame_number(), number);
                EQ(v.hpos(), x); EQ(v.vpos(), y);
                oak(v, 3, before);
                EQ(v.vsync_r(), sync);
            }
        }
        EQ(blank_edges, 8);
    }

    // In the scan test, the pixels come from the data pins, which are all ones
    // here. They still go through the plane enable and the Bt481.
    for (unsigned kind = 0; kind < 8; ++kind) {
        mode(v, kind >= 3, kind == 0 || kind >= 3);
        if (kind == 2) gc(v, 5, 0x20);
        if (kind >= 4) {
            v.dac().command_w(kind == 4 ? 0xa0 : kind == 5 ? 0xe0 : kind == 6 ? 0xf0 : 0xd0);
            // A register write makes the Oak use the new pixel width.
            oak(v, 0x21, 4);
            beam(v, 0);
        }
        attr(v, 0x12, 5); v.io_w(0x3c6, 0x7f);
        for (unsigned a = 0; a < 4096; ++a) v.mem_linear_w(a, 0);
        oak(v, 3, 0x85);
        auto pixels = frame(v);
        // In a 32-bit pixel the fourth byte is $FF too, so it selects a palette
        // color (L481A_C pp. 7-8).
        uint32_t expected = kind == 0 ? color(0x55) : kind < 3 ? color(5) : kind == 3 || kind == 7 ? color(0x7f)
                          : kind == 4 ? 0xfff8f8f8 : kind == 5 ? 0xfff8fcf8 : kind == 6 ? 0xffffffff
                          : 0;
        for (auto pixel : pixels) EQ(pixel, expected);
        oak(v, 3, 0); pixels = frame(v);
        EQ(pixels[0], color(0));
    }
    mode(v, true);
    for (unsigned flags = 0; flags < 16; ++flags) {
        oak(v, 3, 0x85 | (flags << 3));
        EQ(frame(v)[0], color(255));
    }
    // Register $0D also changes the format bits of $21.
    mode(v, false, false); gc(v, 6, 4); attr(v, 0x10, 0);
    v.mem_linear_w(0, 1); v.mem_linear_w(1, 2); v.mem_linear_w(32 * 4 + 2, 0x80);
    EQ(frame(v)[0], color(2)); oak(v, 0x0d, 8); EQ(frame(v)[0], color(1));
    oak(v, 0x0d, 0); EQ(frame(v)[0], color(2));

    // In text, the scan test gets the attribute from the last byte on the
    // card's data bus, and the font from pins that are open.
    std::array<uint8_t, SSCard::ROM_SIZE> rom{};
    rom[0] = 0x76; rom[1] = 0x2b;
    SSCard card(rom.data(), 18'000'000);
    auto &text = card.video(); mode(text, false, false);
    gc(text, 6, 4); attr(text, 0x10, 0);
    text.mem_linear_w(0, 1); text.mem_linear_w(1, 0x14);
    text.mem_linear_w(32 * 4 + 2, 0);
    card.io_write(0x3de, 3); card.io_write(0x3df, 0x85);
    for (unsigned data : {0x17U, 0x2aU, 0xf3U}) {
        // Writing to ROM stores nothing, but the byte stays on the data bus.
        card.memory_write(0x60000, data);
        auto pixels = frame(text);
        for (unsigned x = 0; x < 8; ++x) EQ(pixels[x], color(data & 15));
        EQ(text.mem_linear_r(1), 0x14);
        EQ(text.mem_linear_r(32 * 4 + 2), 0);
    }
    EQ(card.memory_read(0x60001), 0x2b); EQ(frame(text)[0], color(11));
    card.io_write(0x1234, 0x39); EQ(frame(text)[0], color(9));
    seq(text, 1, 0); attr(text, 0x13, 8); beam(text, 12); beam(text, 0);
    card.memory_write(0x60000, 0x2a);
    auto pixels = frame(text); EQ(pixels[0], color(10)); EQ(pixels[8], color(2));
    text.mem_linear_w(0, 0xc0); attr(text, 0x10, 4);
    EQ(frame(text)[8], color(10));
    card.catch_up(100);
    // A halted Z180 reads the byte after HALT again and again.
    EQ(card.interrupt_bus_byte(), 0x2b);
    EQ(frame(text)[0], color(11));
    // Pixels from before the scan test must stay.
    mode(v, true); for (unsigned a = 0; a < 4096; ++a) v.mem_linear_w(a, 3);
    beam(v, 0); output(v, 2, 16); oak(v, 3, 0x85);
    auto split = beam_frame(v);
    EQ(split[2 * 64 + 15], color(3)); EQ(split[2 * 64 + 16], color(255));
    // A scan test doesn't hide the cursor.
    mode(v, true); oak(v, 3, 0x85);
    for (unsigned a = 0; a < 1024; ++a) v.mem_linear_w(0x10000 + a, 255);
    oak(v, 0x48, 0x20); oak(v, 0x4c, 1);
    auto cursor = frame(v); EQ(cursor[0], color(255)); EQ(cursor[64], color(0));
    // A direct call of render() shows the same byte.
    card.memory_write(0x60000, 0x29);
    pixels.assign(text.display_timing().width * text.display_timing().height, 0);
    oak(text, 0x21, 0); gc(text, 6, 4); attr(text, 0x10, 0); oak(text, 3, 0x85);
    text.render({pixels.data(), text.display_timing().width, text.display_timing().height,
                 text.display_timing().width}, {0, 0, 0, 0});
    EQ(pixels[0], color(9));
    std::puts("PASS Oak test register readback/cache/sync/scan modes and per-line status without light-pen alias");
}

int main() {
    memory_checks(); font_address_checks(); oak_checks(); timing_checks(); deadline_checks(); raster_checks(); text_and_cga_checks();
    dac_checks(); address_checks(); display_control_checks(); completed_frame_checks(); racing_checks();
    dram_checks(); sequencer_checks();
    cursor_checks(); cursor_position_checks(); cursor_index_checks(); cursor_size_checks(); packed_address_checks(); dma_checks();
    revision_e_checks(); wide_function_checks(); memory_end_and_pan_checks(); display_address_and_pan_checks();
    cursor_087x_checks();
    test_register_checks();
    std::printf("PASS %u document-derived checks\n",checks);
}
