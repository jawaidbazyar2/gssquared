/*
 *   Z180 core register types: a register pair and its two bytes (UM005004-0918
 *   pp. 173-179).
 */

#pragma once

#include <cstdint>

// Byte views below need a little-endian host, which all GS2 targets are.
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error The Z180 register byte views require a little endian target.
#endif

// 16-bit register or counter, usable as one word or two bytes.
union Z180Word {
    uint16_t w = 0;
    struct {
        uint8_t l, h;
    } b;
};

// 20-bit direct memory access (DMA) address; b.l, b.h and b.h2 are its bytes.
union Z180Address {
    uint32_t d = 0;
    struct {
        uint8_t l, h, h2, h3;
    } b;
};

// Registers that an instruction can change (names: z180_state.hpp).
struct Z180Registers {
    Z180Word PC, SP, AF, BC, DE, HL, IX, IY, AF2, BC2, DE2, HL2;
    uint8_t R = 0, R2 = 0, IFF1 = 0, IFF2 = 0, HALT = 0, IM = 0, I = 0;
    uint8_t after_EI = 0;   // EI, DI or a Z80 prefix ran: no interrupt before the next instruction (p. 69)
    uint8_t z80_prefix = 0; // DD or FD after another DD or FD, which starts the next instruction (z80.hxx)
};

constexpr unsigned z180_bit(uint32_t value, unsigned bit) {
    return (value >> bit) & 1;
}
