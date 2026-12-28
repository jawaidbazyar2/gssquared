/*
 *   Fixed-width storage used by the Zilog Z8S180 core.
 *   Instruction handlers need both a register pair and its individual bytes.
 *   These unions provide those views without changing the emulated byte order.
 *   The helpers perform no bus access and advance no emulated time.
 *
 *   Source for the register layout: Zilog UM005004-0918 pp. 173-179.
 *   The host storage types and bit helper are software implementation choices.
 */

#pragma once

#include <cstdint>

// GSSquared's supported targets are little endian.
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error The Z180 register byte views require a little endian target.
#endif

// A 16-bit register or counter, accessible as one word or two bytes.
union Z180Word {
    uint16_t w = 0;
    struct {
        uint8_t l, h;
    } b;
};

// A 20-bit direct memory access (DMA) address; b.l, b.h and b.h2 are its bytes.
union Z180Address {
    uint32_t d = 0;
    struct {
        uint8_t l, h, h2, h3;
    } b;
};

// The registers that an instruction can change (names: z180_state.hpp).
struct Z180Registers {
    Z180Word PC, SP, AF, BC, DE, HL, IX, IY, AF2, BC2, DE2, HL2;
    uint8_t R = 0, R2 = 0, IFF1 = 0, IFF2 = 0, HALT = 0, IM = 0, I = 0;
    uint8_t after_EI = 0;   // defer interrupts through the instruction after EI (p. 69)
    uint8_t z80_prefix = 0; // a Z80 prefix that was fetched after a prefix without a function (z80.hxx)
};

// Return bit 0-31 of value as 0 or 1 for pin and register-field decoding.
constexpr unsigned z180_bit(uint32_t value, unsigned bit) {
    return (value >> bit) & 1;
}
