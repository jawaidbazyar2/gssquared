/*
 *   Z180 accesses to the video RAM of the Oak OTI-087X. This file finds the
 *   address in the VRAM, through the Oak's banks, and reads or writes there in
 *   the way of the current mode.
 *
 *   In the planar VGA modes, the four planes each have one bit of a pixel. A
 *   read loads a latch from each plane, and later writes can use the latches.
 *   With chain-4, the low two address bits select the plane. In the Oak's
 *   packed modes, the bytes of the pixels follow each other; these modes have a
 *   latch of eight bytes and a mask with a bit for each pixel. All modes use
 *   the same storage, so a mode change moves no data.
 *
 *   Sources: Oak OTI-087 February 1993 databook pp. 35, 42-44, with its
 *   OTI-087X addendum; IBM VGA/XGA Technical Reference May 1992 pp. 2-38, 2-54
 *   and 2-72 to 2-75. Rules from the firmware:
 *   https://github.com/Webifi/second-sight-reference, docs/06-video.md and
 *   docs/15-oak-drawing.md.
 */

#include "oti087.hpp"
#include <algorithm>
#include <iterator>

namespace {
constexpr unsigned bit(uint32_t value, unsigned n) {
    return (value >> n) & 1;
}
} // namespace

bool OTI087::decode_memory(uint32_t address, bool write, uint32_t &offset) const {
    uint32_t const relative = address - memory_base;
    if (relative >= memory_size)
        return false;
    offset = relative + (relative < bank_window ? memory_bank[write] : 0);
    return true;
}

void OTI087::update_memory_mapping() {
    memory_bank[0] = uint32_t(ext[0x23]) << 16;
    memory_bank[1] = uint32_t(ext[0x24]) << 16;
    bank_window = 0;
    if (bit(ext[5], 0) && (ext[5] & 0xf0)) {
        memory_size = 0x40000U << ((ext[5] >> 2) & 3);
        memory_base = (uint32_t(ext[5] & 0xf0) << 16) & ~(memory_size - 1);
    } else {
        // With a base address of zero, the chip keeps the VGA window, also when
        // bit 0 is set (OTI-087X p. 35). Bits 3:2 of the Graphics Miscellaneous
        // register select its address and size.
        static constexpr uint32_t bases[] = {0xa0000, 0xa0000, 0xb0000, 0xb8000};
        static constexpr uint32_t sizes[] = {0x20000, 0x10000, 0x8000, 0x8000};
        unsigned const map = gc.memory_map_sel & 3;
        memory_base = bases[map];
        memory_size = sizes[map];
        bank_window = map < 2 ? 0x10000 : 0;
    }
    if (!enabled() || !bit(miscellaneous_output, 1))
        memory_size = 0;
}

void OTI087::linear_byte_w(uint32_t address, uint8_t data) {
    if (address >= VRAM_SIZE)
        return;
    uint8_t &byte = memory[storage_address(address)];
    // Programs often store the byte that is already there, which never changes
    // the picture. A host processor can't predict when that happens, so all
    // conditions go into one branch, with & and | in place of && and ||.
    bool const change = byte != data, is_near = near.contains(address), is_font = font_byte(address);
    changed |= change & watched.contains(address);
    if (change & (is_near | is_font))
        before_vram_change(address);
    byte = data;
}

void OTI087::set_cpu_clock(double hz, unsigned waits) {
    dram_changed();
    tick_seconds = 0.5 / hz;
    board_waits = waits;
    beam.end = 0;
}

void OTI087::mem_linear_w(uint32_t address, uint8_t data) {
    if (bus_time)
        advance(bus_time());
    // Pixels that the DRAM has read until now must show the old byte.
    dram_changed();
    set_up_dram(0);
    dram.run_to(dram_clock(now));
    dram_valid = false;
    linear_byte_w(address, data);
}

OTI087DRAM::Place OTI087::dram_place(uint32_t address, bool write) const {
    uint32_t offset = 0;
    decode_memory(address, write, offset);
    bool const chain4 = bit(sequencer.data[4], 3), wide = write && half_store();
    if (packed())
        return {wide ? (offset & ~7U) / 4 + (offset & 1) : offset / 4,
                uint8_t(wide ? 15 : 1 << (offset & 3))};
    bool const odd_even = write ? !bit(sequencer.data[4], 2) : gc.host_oe;
    uint32_t const word = chain4 ? chain4_address(offset) : odd_even ? odd_even_address(offset) : offset;
    return {word & sequencer.address_mask, sequencer.map_mask};
}

[[gnu::noinline]] unsigned OTI087::timed_wait(uint32_t address, bool write, uint64_t tick) {
    if (!dram_valid)
        set_up_dram(tick);
    return dram.access(write, address, tick);
}

uint8_t OTI087::memory_r(uint32_t address) {
    uint32_t offset;
    if (!decode_memory(address, false, offset))
        return 0xff;
    if (!packed())
        return planar_r(offset);
    // storage_address() gives the four bytes of a group the same offset in the
    // four planes.
    if (offset >= VRAM_SIZE) {
        std::fill(std::begin(latch), std::end(latch), 0xff);
        std::fill(std::begin(gc.latch), std::end(gc.latch), 0xff);
    } else if (bit(ext[0x22], 4) && bit(sequencer.data[4], 3)) {
        // With chain-4 on, a read loads the four bytes of its group into both
        // halves of the wide latch. The firmware needs this to build its table
        // for Super Hi-Res (ROM_BEEF.asm sub_AE92; second-sight-reference
        // docs/06-video.md, "The 64-bit latch lane rule").
        uint32_t const base = storage_address(offset & ~3U);
        for (unsigned i = 0; i != 4; ++i)
            latch[i] = latch[4 + i] = gc.latch[i] = memory[base + (i << 16)];
    } else {
        // Guess: in a packed mode with chain-4 off, a read loads the eight
        // bytes of its group, and returns the plane of the Read Map Select
        // register, as in the VGA modes (IBM p. 2-83). Neither IBM nor Oak
        // defines this combination, and the firmware's packed modes all have
        // chain-4 on.
        uint32_t const base = storage_address(offset & ~7U);
        for (unsigned i = 0; i != 4; ++i) {
            latch[i] = memory[base + (i << 16)];
            latch[i + 4] = memory[base + (i << 16) + 1];
        }
        // Each read also loads the VGA's four latches, with the Oak's wide
        // latch on or off (IBM VGA/XGA TRM p. 2-98).
        for (unsigned p = 0; p != 4; ++p)
            gc.latch[p] = latch[(offset & 4) + p];
    }
    // Read mode 1 compares the bytes in the latches (IBM p. 2-85).
    if (!gc.read_mode)
        return gc.latch[bit(sequencer.data[4], 3) ? offset & 3 : gc.read_map_sel & 3];
    uint8_t result = 0xff;
    for (unsigned p = 0; p != 4; ++p)
        if (bit(gc.color_dont_care, p))
            result &= gc.latch[p] ^ (bit(gc.color_compare, p) ? 0 : 0xff);
    return result;
}

uint8_t OTI087::peek_memory(uint32_t address) {
    const graphics_t saved_gc = gc;
    uint8_t saved_latch[sizeof(latch)];
    std::copy(std::begin(latch), std::end(latch), saved_latch);
    const uint8_t data = memory_r(address);
    gc = saved_gc;
    std::copy(std::begin(saved_latch), std::end(saved_latch), latch);
    return data;
}

void OTI087::memory_w(uint32_t address, uint8_t data) {
    uint32_t offset;
    if (!decode_memory(address, true, offset))
        return;
    if (packed())
        packed_w(offset, data);
    else
        planar_w(offset, data);
}

uint32_t OTI087::chain4_address(uint32_t address) const {
    // Address in a plane with chain-4 on. IBM doesn't state it; it follows from
    // VGA/XGA TRM pp. 2-38, 2-54, 2-72, 2-74 and 2-75. Address bits 1:0 select
    // the plane, and bits 15:14 take their place in the address. In its
    // doubleword mode, the CRTC reads the memory in the same order. Bank bits
    // above bit 15 stay.
    return (address & ~uint32_t(3)) | ((address >> 14) & 3);
}

uint32_t OTI087::odd_even_address(uint32_t address) const {
    return gc.chain_oe ? (address & ~1U) | bit(address, 16) : address;
}

uint8_t OTI087::planar_r(uint32_t address) {
    unsigned plane = gc.read_map_sel & 3;
    if (bit(sequencer.data[4], 3)) {
        plane = address & 3;
        address = chain4_address(address);
    } else if (gc.host_oe) {
        plane = (plane & 2) | (address & 1);
        // Odd/even mode: bit 0 of the address selects the plane (IBM VGA/XGA TRM
        // pp. 2-84, 2-86). All other bits stay, also those of the Oak's bank.
        address = odd_even_address(address);
    }
    address &= sequencer.address_mask;
    uint8_t plane_latch[4];
    for (unsigned p = 0; p != 4; ++p)
        plane_latch[p] = linear_byte((address << 2) | p);
    std::copy(std::begin(plane_latch), std::end(plane_latch), std::begin(gc.latch));
    for (unsigned i = 0; i != 8; ++i)
        latch[i] = linear_byte(((address & ~1) << 2) + i);
    if (!gc.read_mode)
        return plane_latch[plane];
    uint8_t result = 0xff;
    for (unsigned p = 0; p != 4; ++p)
        if (bit(gc.color_dont_care, p))
            result &= plane_latch[p] ^ (bit(gc.color_compare, p) ? 0 : 0xff);
    return result;
}

inline uint8_t OTI087::latch_byte(unsigned pos, uint32_t address) const {
    unsigned const swap = bit(ext[0x22], 5) ? 4 : 0;
    if (bit(ext[0x22], 4))
        return latch[pos ^ swap];
    if (bit(ext[0x22], 0) && gc.write_mode == 1)
        return latch[(address & 7) ^ swap];
    return gc.latch[pos & 3];
}

void OTI087::planar_w(uint32_t address, uint8_t data) {
    // Oak's 16-bit moves (pp. 1, 6) don't occur here, because the Z180 has only
    // 8-bit cycles.
    uint32_t const cpu_address = address;
    // Chain-4 writes one plane. Odd/even mode writes planes 0 and 2 at an even
    // address, 1 and 3 at an odd one.
    uint8_t mask = sequencer.map_mask;
    if (bit(sequencer.data[4], 3)) {
        mask &= 1 << (address & 3);
        address = chain4_address(address);
    } else if (!bit(sequencer.data[4], 2)) {
        mask &= (address & 1) ? 10 : 5;
        // Sequencer register 4 bit 2, tested above, switches odd/even mode off
        // for writes. Then the chain bit has no effect; programs leave it set
        // when they load fonts (IBM pp. 2-54, 2-86).
        address = odd_even_address(address);
    }
    address &= sequencer.address_mask;
    // In a planar mode, the pixel mask ($34) selects planes: its high four bits
    // at an even address, its low four at an odd one (Oak p. 44). $30 bit 4,
    // which reverses the order of the pixels, is only for packed modes.
    if (bit(ext[0x30], 3))
        mask = ext[0x34] >> ((address & 1) ? 0 : 4);
    uint32_t values;
    if ((ext[0x30] & 3) == 3 && gc.write_mode != 1) {
        // Color expansion: bits of the pattern select the plane's bit of the
        // foreground or of the background color (Oak p. 43).
        uint8_t const pattern = bit(ext[0x30], 2) ? ext[0x33] : data;
        values = 0;
        for (unsigned p = 0; p != 4; ++p)
            values |= uint32_t((bit(ext[0x31], p) ? pattern : 0) | (bit(ext[0x32], p) ? uint8_t(~pattern) : 0)) << (8 * p);
    } else {
        uint32_t saved = 0;
        if (!gc.plain_write)
            for (unsigned p = 0; p != 4; ++p)
                saved |= uint32_t(latch_byte((address & 1) * 4 + p, cpu_address)) << (8 * p);
        values = vga_write_word(data, saved);
    }
    for (unsigned p = 0; p != 4; ++p)
        if (bit(mask, p))
            linear_byte_w((address << 2) | p, uint8_t(values >> (8 * p)));
}

void OTI087::packed_w(uint32_t address, uint8_t data) {
    if (address >= VRAM_SIZE)
        return;
    bool const pixel_mask = bit(ext[0x30], 3);
    bool const expand = (ext[0x30] & 3) == 1;
    if (!expand && !pixel_mask) {
        // Without them, the chip writes one byte as a VGA does (Oak p. 43).
        unsigned const p = address & 3;
        if (bit(sequencer.map_mask, p))
            linear_byte_w(address, gc.plain_write ? data : vga_write_byte(p, data, latch_byte(address & 7, address)));
        return;
    }
    // Most frequent copy through the wide latch: four stores from one half of
    // it. For this case the loop below would give the same result, but slower.
    if (bit(ext[0x22], 4) && pixel_mask && !expand && gc.write_mode == 1) {
        unsigned const half = (address & 1) * 4;
        uint32_t const base = (address & ~7U) + half;
        unsigned const source = half ^ (bit(ext[0x22], 5) ? 4 : 0);
        bool const reverse = bit(ext[0x30], 4);
        for (unsigned p = 0; p != 4; ++p)
            if (bit(ext[0x34], reverse ? 7 - half - p : half + p))
                linear_byte_w(base + p, latch[source + p]);
        return;
    }
    // With the pixel mask or the color expansion on, a write goes to four
    // bytes: address bit 0 selects the half of the eight-byte group, and bits
    // 2:1 have no effect (second-sight-reference docs/06-video.md, "The 64-bit
    // latch lane rule", and docs/15-oak-drawing.md, "Color expansion: 4 pixels
    // from 4 bits" and "The pixel mask: transparency for latch writes"). The
    // pixel mask also switches off the VGA's map mask (OTI-087X data book p.
    // 43).
    //
    // Guess: this is the same with the wide latch or chain-4 off. No known
    // program does that.
    uint32_t const base = (address & ~7) + 4 * (address & 1);
    uint8_t const pattern = bit(ext[0x30], 2) ? ext[0x33] : data;
    for (unsigned i = 0; i != 4; ++i) {
        unsigned const pos = (base + i) & 7;
        if (pixel_mask) {
            // Bit 4 reverses the order of the mask bits (OTI-087X data book pp.
            // 43-44).
            if (!bit(ext[0x34], bit(ext[0x30], 4) ? 7 - pos : pos))
                continue;
        } else if (!bit(sequencer.map_mask, pos & 3))
            continue;
        // Guess: an expanded color goes to the memory without the VGA's logical
        // functions and bit mask, as in chips of Cirrus Logic (CL-GD542x
        // manual, register GR3), and write mode 1 still writes the latch. No
        // known program combines these.
        linear_byte_w(base + i, expand && gc.write_mode != 1 ? ext[bit(pattern, 7 - pos) ? 0x31 : 0x32]
                                                             : vga_write_byte(pos & 3, data, latch_byte(pos, address)));
    }
}
