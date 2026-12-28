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

bool OTI087::enabled() const {
    return bit(enable, 0) && bit(setup, 3) && !bit(setup, 4);
}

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

uint32_t OTI087::storage_address(uint32_t linear) const {
    // Each block of 256 KiB is stored as four planes of 64 KiB, the layout of
    // the VGA modes.
    return (linear & 0xc0000) | ((linear & 3) << 16) | ((linear >> 2) & 0xffff);
}

uint8_t OTI087::linear_byte(uint32_t address) const {
    // Addresses above $FFFFF select a second bank of DRAM (RASHn), which this
    // card doesn't have (Oak p. 22; second-sight-reference
    // docs/15-oak-drawing.md, "Hardware scrolling"). They don't mirror the
    // first bank. $FF for a read there is this model's choice.
    return address < VRAM_SIZE ? memory[storage_address(address)] : 0xff;
}

void OTI087::linear_byte_w(uint32_t address, uint8_t data) {
    if (address < VRAM_SIZE)
        memory[storage_address(address)] = data;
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
        // halves of the wide latch. No document says this. It follows from how
        // the firmware builds its table for Super Hi-Res (ROM_BEEF.asm
        // sub_AE92; second-sight-reference docs/06-video.md, "The 64-bit latch
        // lane rule").
        uint32_t const base = storage_address(offset & ~3U);
        for (unsigned i = 0; i != 4; ++i)
            latch[i] = latch[4 + i] = gc.latch[i] = memory[base + (i << 16)];
    } else {
        // No IBM or Oak document defines a packed mode with chain-4 off. This
        // model loads the eight bytes of the aligned group.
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
        return gc.latch[offset & 3];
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

uint8_t OTI087::planar_r(uint32_t address) {
    unsigned plane = gc.read_map_sel & 3;
    if (bit(sequencer.data[4], 3)) {
        plane = address & 3;
        address = chain4_address(address);
    } else if (gc.host_oe) {
        plane = (plane & 2) | (address & 1);
        // Odd/even mode: bit 0 of the address selects the plane. With the chain
        // bit set, address bit 16 then takes its place in the address (IBM
        // VGA/XGA TRM pp. 2-84, 2-86). All other bits stay, also those of the
        // Oak's bank.
        if (gc.chain_oe)
            address = (address & ~1U) | bit(address, 16);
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

void OTI087::planar_w(uint32_t address, uint8_t data) {
    // How a write in a VGA mode uses the latches is in extended register $22:
    // - Bits 4 and 0 clear: the VGA's four latches.
    // - Bit 4 clear, bit 0 set, write mode 1: address bits 2:0 select one byte
    //   of the eight-byte latch, as register $35 does (OTI-087X data book,
    //   index $22).
    // - Bit 4 set: a read loads eight bytes. For a write, the Oak documents
    //   give only the swap and the mask rules (pp. 42, 44), not the logical
    //   functions. This model uses the VGA's four latches for these.
    //
    // Oak's 16-bit moves (pp. 1, 6) don't occur here, because the Z180 has only
    // 8-bit cycles.
    bool const addressed_latch = (ext[0x22] & 0x11) == 1 && gc.write_mode == 1;
    uint8_t const latch_byte = latch[(address & 7) ^ (bit(ext[0x22], 5) ? 4 : 0)];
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
        if (gc.chain_oe)
            address = (address & ~1U) | bit(address, 16);
    }
    address &= sequencer.address_mask;
    // In a planar mode, the pixel mask ($34) selects planes: its high four bits
    // at an even address, its low four at an odd one (Oak p. 44). $30 bit 4,
    // which reverses the order of the pixels, is only for packed modes.
    if (bit(ext[0x30], 3))
        mask = ext[0x34] >> ((address & 1) ? 0 : 4);
    for (unsigned p = 0; p != 4; ++p) {
        if (!bit(mask, p))
            continue;
        uint8_t value = addressed_latch ? latch_byte : vga_latch_write(p, data);
        if ((ext[0x30] & 3) == 3) {
            uint8_t const pattern = bit(ext[0x30], 2) ? ext[0x33] : data;
            value = (bit(ext[0x31], p) ? pattern : 0) | (bit(ext[0x32], p) ? ~pattern : 0);
        }
        linear_byte_w((address << 2) | p, value);
    }
}

void OTI087::packed_w(uint32_t address, uint8_t data) {
    if (address >= VRAM_SIZE)
        return;
    // All groups below are aligned, so all their bytes are in the VRAM too.
    auto store = [this](uint32_t a, uint8_t value) { memory[storage_address(a)] = value; };
    bool const pixel_mask = bit(ext[0x30], 3);
    bool const expand = (ext[0x30] & 3) == 1;
    bool const wide_chain4 = bit(ext[0x22], 4) && bit(sequencer.data[4], 3);
    if (!expand && !pixel_mask) {
        unsigned const p = address & 3;
        // A plain write in mode 0 stores one byte, also with the wide latch on.
        if (gc.plain_write) {
            if (bit(sequencer.map_mask, p))
                store(address, data);
            return;
        }
        if (!wide_chain4) {
            // Without the pixel mask, the Oak writes as a VGA does (Oak p. 43):
            // the byte goes together with the latch of its plane.
            if (bit(sequencer.map_mask, p)) {
                bool const addressed = (ext[0x22] & 0x11) == 1 && gc.write_mode == 1;
                store(address, addressed ? latch[(address & 7) ^ (bit(ext[0x22], 5) ? 4 : 0)]
                                         : vga_latch_write(p, data));
            }
            return;
        }
        if (bit(sequencer.map_mask, p))
            store(address, vga_write_byte(p, data, latch[(address & 7) ^ (bit(ext[0x22], 5) ? 4 : 0)]));
        return;
    }
    // Most frequent copy through the wide latch: four stores from one half of
    // it. For this case the loop below would give the same result, but slower.
    if (wide_chain4 && pixel_mask && !expand && gc.write_mode == 1) {
        unsigned const half = (address & 1) * 4;
        uint32_t const base = (address & ~7U) + half;
        unsigned const source = half ^ (bit(ext[0x22], 5) ? 4 : 0);
        bool const reverse = bit(ext[0x30], 4);
        for (unsigned p = 0; p != 4; ++p)
            if (bit(ext[0x34], reverse ? 7 - half - p : half + p))
                store(base + p, latch[source + p]);
        return;
    }
    // $22 bit 4 makes the latch eight bytes wide, but only write mode 1 writes
    // from it. This is what the firmware needs: while bit 4 is set, it builds
    // its table for Super Hi-Res with writes in mode 0. Then it selects mode 1
    // and the pixel mask for the copy (ROM_BEEF.asm sub_AE92).
    bool const addressed_latch = (ext[0x22] & 0x11) == 1;
    bool const use_latch = (bit(ext[0x22], 4) || addressed_latch) && gc.write_mode == 1;
    // Bytes that this write goes to:
    // - With the pixel mask on, the VGA's map mask has no effect (OTI-087X data
    //   book p. 43).
    // - Wide latch and pixel mask: four bytes. Address bit 0 selects the half
    //   of the eight-byte group, and bits 2:1 have no effect
    //   (second-sight-reference docs/06-video.md, "The 64-bit latch lane
    //   rule").
    // - Color expansion: the same half (docs/15-oak-drawing.md, "Color
    //   expansion: 4 pixels from 4 bits").
    // - Mode 0 with the pixel mask: the same half, also without expansion.
    //   Oak's Windows driver writes such bytes in pairs
    //   (docs/15-oak-drawing.md, "The pixel mask: transparency for latch
    //   writes").
    bool const half_store = (pixel_mask && (wide_chain4 || gc.write_mode != 1)) || expand;
    bool const single_store = addressed_latch && gc.write_mode == 1 && !expand;
    uint32_t const base = single_store ? address
                          : half_store ? (address & ~7) + 4 * (address & 1)
                                       : address & ~7;
    unsigned const count = single_store ? 1 : half_store ? 4 : 8;
    uint8_t const pattern = bit(ext[0x30], 2) ? ext[0x33] : data;
    for (unsigned i = 0; i != count; ++i) {
        unsigned const pos = (base + i) & 7;
        if (pixel_mask) {
            // Bit 4 reverses the order of the mask bits (OTI-087X data book pp.
            // 43-44).
            if (!bit(ext[0x34], bit(ext[0x30], 4) ? 7 - pos : pos))
                continue;
        } else if (!bit(sequencer.map_mask, (base + i) & 3))
            continue;
        uint8_t value;
        if (use_latch)
            value = latch[(addressed_latch ? address & 7 : pos) ^ (bit(ext[0x22], 5) ? 4 : 0)];
        else if (expand)
            value = ext[bit(pattern, 7 - pos) ? 0x31 : 0x32];
        else
            value = vga_write_byte(pos & 3, data, bit(ext[0x22], 4)
                ? latch[pos ^ (bit(ext[0x22], 5) ? 4 : 0)] : gc.latch[pos & 3]);
        store(base + i, value);
    }
}
