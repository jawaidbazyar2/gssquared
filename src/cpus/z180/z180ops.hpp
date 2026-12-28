// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Operations shared by the instruction handlers. Each macro is named after
 *   its instruction; see UM0050 pp. 211-236 for results and flags, pp. 251-280
 *   for bus cycle order.
 *
 *   XF and YF are the undocumented flag bits 3 and 5. Tables SZ, SZP and SZHV
 *   give the flags of a result byte. Rules for undocumented flags come from the
 *   MAME Z180 core:
 *   https://github.com/mamedev/mame/blob/master/src/devices/cpu/z180/z180ops.h
 */

// PC goes back to the HALT opcode until an interrupt ends HALT. Meanwhile the
// CPU keeps fetching the opcode after HALT (UM0050 pp. 32-33).
#define ENTER_HALT()                                                                                                   \
    {                                                                                                                  \
        cycle_leave_whole();                                                                                           \
        pc16--;                                                                                                        \
        HALT = 1;                                                                                                      \
    }

// Move PC to the next instruction: HALT is one byte, SLP two (UM0050 pp.
// 33-36).
#define LEAVE_HALT()                                                                                                   \
    {                                                                                                                  \
        if (HALT) {                                                                                                    \
            if (HALT == 2) {                                                                                           \
                pc16 += 2;                                                                                             \
            } else {                                                                                                   \
                pc16++;                                                                                                \
            }                                                                                                          \
            HALT = 0;                                                                                                  \
        }                                                                                                              \
    }

template <typename CPUTraits>
inline uint8_t Z180Core<CPUTraits>::IN(uint16_t port) {
    return cycle_access(cycle_kind::input, port);
}

template <typename CPUTraits>
inline void Z180Core<CPUTraits>::OUT(uint16_t port, uint8_t value) {
    cycle_access(cycle_kind::output, port, value);
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::z180_mmu() {
    uint32_t addr, page, bb, cb;
    bb = mmu_cbar & 15;
    cb = mmu_cbar >> 4;
    for (page = 0; page < 16; page++) {
        addr = page << 12;
        if (page >= bb) {
            if (page >= cb)
                addr += (mmu_cbr << 12);
            else
                addr += (mmu_bbr << 12);
        }
        mmu[page] = (addr & 0xfffff);
    }
    cycle_update_direct_reads();
}

#define MMU_REMAP_ADDR(addr) (mmu[((addr) >> 12) & 15] | ((addr) & 4095))

#include "z180cycles_inline.hxx"

template <typename CPUTraits>
inline uint8_t Z180Core<CPUTraits>::RM(uint32_t addr) {
    return cycle_access(cycle_kind::read, uint16_t(addr));
}

template <typename CPUTraits>
inline void Z180Core<CPUTraits>::write_mem(uint32_t addr, uint8_t data) {
    cycle_access(cycle_kind::write, uint16_t(addr), data);
}
#define WM(addr, value) write_mem(addr, value)

template <typename CPUTraits>
void Z180Core<CPUTraits>::RM16(uint32_t addr, Z180Word *r) {
    r->b.l = RM(addr);
    r->b.h = RM(addr + 1);
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::WM16(uint32_t addr, Z180Word *r) {
    WM(addr, r->b.l);
    WM(addr + 1, r->b.h);
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::ROP() {
    ++R; // Once per opcode fetch, prefixes included (UM0050 p. 177).
    uint16_t const addr = pc16++;
    return cycle_access(cycle_kind::fetch, addr);
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::ARG() {
    uint16_t const addr = pc16++;
    return cycle_access(cycle_kind::operand, addr);
}

template <typename CPUTraits>
uint32_t Z180Core<CPUTraits>::ARG16() {
    uint8_t const low = ARG();
    return low | (uint16_t(ARG()) << 8);
}

// Set ea to IX+d or IY+d, modulo 64 KiB (UM0050 p. 182).
#define XY_EA() ea = (uint32_t)(uint16_t)(XY.w + (int8_t)ARG())

#define POP(DR)                                                                                                        \
    {                                                                                                                  \
        RM16(sp16, &DR);                                                                                               \
        sp16 += 2;                                                                                                     \
    }

// High byte first (UM0050 pp. 272-273).
#define PUSH(SR)                                                                                                       \
    {                                                                                                                  \
        --sp16;                                                                                                        \
        WM(sp16, SR.b.h);                                                                                              \
        --sp16;                                                                                                        \
        WM(sp16, SR.b.l);                                                                                              \
    }

#define JP                                                                                                             \
    {                                                                                                                  \
        pc16 = ARG16();                                                                                                \
    }


// A JP not taken reads only the low address byte; a taken one adds three PHI
// (UM0050 pp. 239-240, 257). A Z80 always reads both bytes (UM0080, JP cc).
#define JP_COND(cond)                                                                                                  \
    if (cond) {                                                                                                        \
        pc16 = ARG16();                                                                                                \
        if constexpr (!CPUTraits::z80) extra_cycles += 3;                                                              \
    } else if constexpr (CPUTraits::z80) {                                                                             \
        (void)ARG16();                                                                                                 \
    } else {                                                                                                           \
        (void)ARG();                                                                                                   \
        pc16++;                                                                                                        \
    }

#define JR()                                                                                                           \
    {                                                                                                                  \
        int8_t arg = (int8_t)ARG(); /* ARG() also increments pc16 */                                                   \
        pc16 += arg;                /* so don't do pc16 += ARG() */                                                    \
    }

// opcode_arg selects the extra PHI for a taken jump (UM0050 p. 257).
#define JR_COND(cond, opcode_arg)                                                                                      \
    {                                                                                                                  \
        int8_t arg = (int8_t)ARG(); /* ARG() also increments pc16 */                                                   \
        if (cond) {                                                                                                    \
            pc16 += arg; /* so don't do pc16 += ARG() */                                                               \
            CC(ex, opcode_arg);                                                                                        \
        }                                                                                                              \
    }
#define CALL()                                                                                                         \
    ea = ARG16();                                                                                                      \
    PUSH(PC);                                                                                                          \
    pc16 = ea;

// A CALL not taken reads only the low address byte, or both on a Z80 (UM0050
// pp. 252-253).
#define CALL_COND(cond, opcode_arg)                                                                                    \
    if (cond) {                                                                                                        \
        ea = ARG16();                                                                                                  \
        PUSH(PC);                                                                                                      \
        pc16 = ea;                                                                                                     \
        CC(ex, opcode_arg);                                                                                            \
    } else if constexpr (CPUTraits::z80) {                                                                             \
        (void)ARG16();                                                                                                 \
    } else {                                                                                                           \
        (void)ARG();                                                                                                   \
        pc16++;                                                                                                        \
    }

#define RET_COND(cond, opcode_arg)                                                                                     \
    if (cond) {                                                                                                        \
        POP(PC);                                                                                                       \
        CC(ex, opcode_arg);                                                                                            \
    }

// RETN returns from an NMI, which saved IFF1 in IFF2 (UM0050 pp. 73-75).
#define RETN                                                                                                           \
    {                                                                                                                  \
                                                                                                                       \
        POP(PC);                                                                                                       \
        IFF1 = IFF2;                                                                                                   \
    }

// If M1E is clear, a Z180 fetches RETI a second time with Z80 bus timing, which
// makes RETI 22 clocks instead of 12 (UM0050 pp. 84-85, Z8S180 DS006002 p. 67).
// A Z80 also copies IFF2 to IFF1, like RETN ("The Undocumented Z80
// Documented").
#define RETI                                                                                                           \
    {                                                                                                                  \
        if (!(omcr & Z180_OMCR_M1E)) {                                                                                 \
            cycle_leave_whole();                                                                                       \
            pc16 -= 2;                                                                                                 \
            ROP();                                                                                                     \
            ROP();                                                                                                     \
            extra_cycles += 10;                                                                                        \
        }                                                                                                              \
        POP(PC);                                                                                                       \
        if constexpr (CPUTraits::z80) IFF1 = IFF2;                                                                     \
        cycle_reti();                                                                                                  \
    }

// R counts only in its low seven bits (UM0050 pp. 177, 224).
#define LD_R_A                                                                                                         \
    {                                                                                                                  \
        R = a8;                                                                                                        \
        R2 = a8 & 0x80; /* keep bit 7 of R */                                                                          \
    }

// P/V shows IFF2 (UM0050 p. 224).
#define LD_A_R                                                                                                         \
    {                                                                                                                  \
        a8 = (R & 0x7f) | R2;                                                                                          \
        f8 = (f8 & CF) | SZ[a8] | (IFF2 << 2);                                                                         \
    }

#define LD_I_A                                                                                                         \
    {                                                                                                                  \
        I = a8;                                                                                                        \
    }

#define LD_A_I                                                                                                         \
    {                                                                                                                  \
        a8 = I;                                                                                                        \
        f8 = (f8 & CF) | SZ[a8] | (IFF2 << 2);                                                                         \
    }

#define RST(addr)                                                                                                      \
    PUSH(PC);                                                                                                          \
    pc16 = addr;

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::INC(uint8_t value) {
    uint8_t res = value + 1;
    f8 = (f8 & CF) | SZHV_inc[res];
    return (uint8_t)res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::DEC(uint8_t value) {
    uint8_t res = value - 1;
    f8 = (f8 & CF) | SZHV_dec[res];
    return res;
}

#define RLCA                                                                                                           \
    a8 = (a8 << 1) | (a8 >> 7);                                                                                        \
    f8 = (f8 & (SF | ZF | PF)) | (a8 & (YF | XF | CF))

#define RRCA                                                                                                           \
    f8 = (f8 & (SF | ZF | PF)) | (a8 & (YF | XF | CF));                                                                \
    a8 = (a8 >> 1) | (a8 << 7);                                                                                        \
    z80_xy(a8)

#define RLA                                                                                                            \
    {                                                                                                                  \
        uint8_t res = (a8 << 1) | (f8 & CF);                                                                           \
        uint8_t c = (a8 & 0x80) ? CF : 0;                                                                              \
        f8 = (f8 & (SF | ZF | PF)) | c | (res & (YF | XF));                                                            \
        a8 = res;                                                                                                      \
    }

#define RRA                                                                                                            \
    {                                                                                                                  \
        uint8_t res = (a8 >> 1) | (f8 << 7);                                                                           \
        uint8_t c = (a8 & 0x01) ? CF : 0;                                                                              \
        f8 = (f8 & (SF | ZF | PF)) | c | (res & (YF | XF));                                                            \
        a8 = res;                                                                                                      \
    }

// Rotate three nibbles: the low one of A and both in the byte at HL (UM0050 p.
// 218).
#define RRD                                                                                                            \
    {                                                                                                                  \
        uint8_t n = RM(hl16);                                                                                          \
        WM(hl16, (n >> 4) | (a8 << 4));                                                                                \
        a8 = (a8 & 0xf0) | (n & 0x0f);                                                                                 \
        f8 = (f8 & CF) | SZP[a8];                                                                                      \
    }

#define RLD                                                                                                            \
    {                                                                                                                  \
        uint8_t n = RM(hl16);                                                                                          \
        WM(hl16, (n << 4) | (a8 & 0x0f));                                                                              \
        a8 = (a8 & 0xf0) | (n >> 4);                                                                                   \
        f8 = (f8 & CF) | SZP[a8];                                                                                      \
    }

#define ADD(value)                                                                                                     \
    {                                                                                                                  \
        uint32_t ah = af16 & 0xff00;                                                                                   \
        uint32_t res = (uint8_t)((ah >> 8) + value);                                                                   \
        f8 = add_flags(ah >> 8, res);                                                                                  \
        a8 = res;                                                                                                      \
    }

#define ADC(value)                                                                                                     \
    {                                                                                                                  \
        uint32_t ah = af16 & 0xff00, c = af16 & 1;                                                                     \
        uint32_t res = (uint8_t)((ah >> 8) + value + c);                                                               \
        f8 = add_flags(ah >> 8, res, c);                                                                               \
        a8 = res;                                                                                                      \
    }

#define SUB(value)                                                                                                     \
    {                                                                                                                  \
        uint32_t ah = af16 & 0xff00;                                                                                   \
        uint32_t res = (uint8_t)((ah >> 8) - value);                                                                   \
        f8 = sub_flags(ah >> 8, res);                                                                                  \
        a8 = res;                                                                                                      \
    }

#define SBC(value)                                                                                                     \
    {                                                                                                                  \
        uint32_t ah = af16 & 0xff00, c = af16 & 1;                                                                     \
        uint32_t res = (uint8_t)((ah >> 8) - value - c);                                                               \
        f8 = sub_flags(ah >> 8, res, c);                                                                               \
        a8 = res;                                                                                                      \
    }

#define NEG                                                                                                            \
    {                                                                                                                  \
        uint8_t value = a8;                                                                                            \
        a8 = 0;                                                                                                        \
        SUB(value);                                                                                                    \
    }

// Add or subtract 6 for each digit above 9 or with a carry (UM0050 p. 215).
#define DAA                                                                                                            \
    {                                                                                                                  \
        uint8_t r = a8;                                                                                                \
        if (f8 & NF) {                                                                                                 \
            if ((f8 & HF) | ((a8 & 0xf) > 9))                                                                          \
                r -= 6;                                                                                                \
            if ((f8 & CF) | (a8 > 0x99))                                                                               \
                r -= 0x60;                                                                                             \
        } else {                                                                                                       \
            if ((f8 & HF) | ((a8 & 0xf) > 9))                                                                          \
                r += 6;                                                                                                \
            if ((f8 & CF) | (a8 > 0x99))                                                                               \
                r += 0x60;                                                                                             \
        }                                                                                                              \
        f8 = (f8 & 3) | (a8 > 0x99) | ((a8 ^ r) & HF) | SZP[r];                                                        \
        a8 = r;                                                                                                        \
    }

#define AND(value)                                                                                                     \
    a8 &= value;                                                                                                       \
    f8 = SZP[a8] | HF

#define OR(value)                                                                                                      \
    a8 |= value;                                                                                                       \
    f8 = SZP[a8]

#define XOR(value)                                                                                                     \
    a8 ^= value;                                                                                                       \
    f8 = SZP[a8]

#define CP(value)                                                                                                      \
    {                                                                                                                  \
        uint32_t ah = af16 & 0xff00;                                                                                   \
        uint8_t const operand = value;                                                                                 \
        uint32_t res = (uint8_t)((ah >> 8) - operand);                                                                 \
        f8 = sub_flags(ah >> 8, res);                                                                                  \
        z80_xy(operand);                                                                                               \
    }

#define EX_AF                                                                                                          \
    {                                                                                                                  \
        Z180Word tmp;                                                                                                  \
        tmp = AF;                                                                                                      \
        AF = AF2;                                                                                                      \
        AF2 = tmp;                                                                                                     \
    }

#define EX_DE_HL                                                                                                       \
    {                                                                                                                  \
        Z180Word tmp;                                                                                                  \
        tmp = DE;                                                                                                      \
        DE = HL;                                                                                                       \
        HL = tmp;                                                                                                      \
    }

#define EXX                                                                                                            \
    {                                                                                                                  \
        Z180Word tmp;                                                                                                  \
        tmp = BC;                                                                                                      \
        BC = BC2;                                                                                                      \
        BC2 = tmp;                                                                                                     \
        tmp = DE;                                                                                                      \
        DE = DE2;                                                                                                      \
        DE2 = tmp;                                                                                                     \
        tmp = HL;                                                                                                      \
        HL = HL2;                                                                                                      \
        HL2 = tmp;                                                                                                     \
    }

// Bus order: read low, read high, write high, write low (UM0050 pp. 256-257).
#define EXSP(DR)                                                                                                       \
    {                                                                                                                  \
        Z180Word tmp = {};                                                                                             \
        RM16(sp16, &tmp);                                                                                              \
        WM(uint16_t(sp16 + 1), DR.b.h);                                                                                \
        WM(sp16, DR.b.l);                                                                                              \
        DR = tmp;                                                                                                      \
    }

#define ADD16(DR, SR)                                                                                                  \
    {                                                                                                                  \
        uint32_t res = DR.w + SR.w;                                                                                    \
        f8 = (f8 & (SF | ZF | VF)) | (((DR.w ^ res ^ SR.w) >> 8) & HF) | ((res >> 16) & CF);                           \
        DR.w = (uint16_t)res;                                                                                          \
        z80_xy(res >> 8);                                                                                              \
    }

#define ADC16(DR)                                                                                                      \
    {                                                                                                                  \
        uint32_t res = hl16 + DR.w + (f8 & CF);                                                                        \
        f8 = (((hl16 ^ res ^ DR.w) >> 8) & HF) | ((res >> 16) & CF) | ((res >> 8) & SF) | ((res & 0xffff) ? 0 : ZF) |  \
             (((DR.w ^ hl16 ^ 0x8000) & (DR.w ^ res) & 0x8000) >> 13);                                                 \
        hl16 = (uint16_t)res;                                                                                          \
        z80_xy(h8);                                                                                                    \
    }

#define SBC16(DR)                                                                                                      \
    {                                                                                                                  \
        uint32_t res = hl16 - DR.w - (f8 & CF);                                                                        \
        f8 = (((hl16 ^ res ^ DR.w) >> 8) & HF) | NF | ((res >> 16) & CF) | ((res >> 8) & SF) |                         \
             ((res & 0xffff) ? 0 : ZF) | (((DR.w ^ hl16) & (hl16 ^ res) & 0x8000) >> 13);                              \
        hl16 = (uint16_t)res;                                                                                          \
        z80_xy(h8);                                                                                                    \
    }

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::RLC(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x80) ? CF : 0;
    res = ((res << 1) | (res >> 7)) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::RRC(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x01) ? CF : 0;
    res = ((res >> 1) | (res << 7)) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::RL(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x80) ? CF : 0;
    res = ((res << 1) | (f8 & CF)) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::RR(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x01) ? CF : 0;
    res = ((res >> 1) | (f8 << 7)) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::SLA(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x80) ? CF : 0;
    res = (res << 1) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::SRA(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x01) ? CF : 0;
    res = ((res >> 1) | (res & 0x80)) & 0xff;
    f8 = SZP[res] | c;
    return res;
}


template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::SRL(uint8_t value) {
    unsigned res = value;
    unsigned c = (res & 0x01) ? CF : 0;
    res = (res >> 1) & 0xff;
    f8 = SZP[res] | c;
    return res;
}

#define BIT_TEST(bit, reg)                                                                                             \
    {                                                                                                                  \
        uint8_t const operand = reg;                                                                                   \
        f8 = (f8 & CF) | HF | SZ_BIT[operand & (1 << bit)];                                                            \
        z80_xy(operand);                                                                                               \
    }

// Undocumented flags of BIT n,(IX+d) come from the high address byte, as on a
// Z80.
#define BIT_XY(bit, reg) f8 = (f8 & CF) | HF | (SZ_BIT[reg & (1 << bit)] & ~(YF | XF)) | ((ea >> 8) & (YF | XF))

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::RES(uint8_t bit, uint8_t value) { return value & ~(1 << bit); }

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::SET(uint8_t bit, uint8_t value) { return value | (1 << bit); }

// P/V stays set while bytes are left (UM0050 p. 225). XF and YF are bits 3 and
// 1 of A plus the byte.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::block_copy_registers(uint8_t io, int step) {
    hl16 += step;
    de16 += step;
    --bc16;
    uint8_t const sum = a8 + io;
    f8 = (f8 & (SF | ZF | CF)) | (sum & 0x02 ? YF : 0) | (sum & 0x08 ? XF : 0) | (bc16 ? VF : 0);
}

// P/V stays set while bytes are left (UM0050 p. 226). XF and YF are bits 3 and
// 1 of A minus the byte minus H.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::block_compare(int step) {
    uint8_t const val = RM(hl16);
    uint8_t res = a8 - val;
    hl16 += step;
    --bc16;
    f8 = (f8 & CF) | (SZ[res] & ~(YF | XF)) | ((a8 ^ val ^ res) & HF) | NF | (bc16 ? VF : 0);
    if (f8 & HF)
        res -= 1;
    f8 |= (res & 0x02 ? YF : 0) | (res & 0x08 ? XF : 0);
}

// Flags of block I/O instructions, after B was decremented. step is 1 if HL
// counts up, -1 if down. H and C are the carry or borrow of C + byte + step, N
// is bit 7 of the byte, and P/V comes from the tables in z180tbl.hpp. A Z80
// uses z80_addend instead of C + step.
template <typename CPUTraits>
inline uint8_t Z180Core<CPUTraits>::block_io_flags(uint8_t io, int step, uint8_t z80_addend) const {
    if constexpr (CPUTraits::z80)
        return z80_block_io_flags(io, z80_addend);
    auto const &low_bits = step > 0 ? irep_tmp1 : drep_tmp1;
    bool const parity = (low_bits[c8 & 3][io & 3] ^ breg_tmp2[b8] ^ (c8 >> 2) ^ (io >> 2)) & 1;
    return SZ[b8] | (io & SF ? NF : 0) | ((c8 + io + step) & 0x100 ? HF | CF : 0) | (parity ? PF : 0);
}

#define LDI                                                                                                            \
    {                                                                                                                  \
        uint8_t const io = RM(hl16);                                                                                   \
        WM(de16, io);                                                                                                  \
        block_copy_registers(io, 1);                                                                                   \
    }

#define CPI block_compare(1)

#define INI                                                                                                            \
    {                                                                                                                  \
        uint8_t const io = IN(bc16);                                                                                   \
        b8--;                                                                                                          \
        WM(hl16, io);                                                                                                  \
        hl16++;                                                                                                        \
        f8 = block_io_flags(io, 1, c8 + 1);                                                                            \
    }

#define OUTI                                                                                                           \
    {                                                                                                                  \
        uint8_t const io = RM(hl16);                                                                                   \
        b8--;                                                                                                          \
        OUT(bc16, io);                                                                                                 \
        hl16++;                                                                                                        \
        f8 = block_io_flags(io, 1, l8);                                                                                \
    }

#define LDD                                                                                                            \
    {                                                                                                                  \
        uint8_t const io = RM(hl16);                                                                                   \
        WM(de16, io);                                                                                                  \
        block_copy_registers(io, -1);                                                                                  \
    }

#define CPD block_compare(-1)

#define IND                                                                                                            \
    {                                                                                                                  \
        uint8_t const io = IN(bc16);                                                                                   \
        b8--;                                                                                                          \
        WM(hl16, io);                                                                                                  \
        hl16--;                                                                                                        \
        f8 = block_io_flags(io, -1, c8 - 1);                                                                           \
    }

#define OUTD                                                                                                           \
    {                                                                                                                  \
        uint8_t const io = RM(hl16);                                                                                   \
        b8--;                                                                                                          \
        OUT(bc16, io);                                                                                                 \
        hl16--;                                                                                                        \
        f8 = block_io_flags(io, -1, l8);                                                                               \
    }

// Each repeat is a new instruction at the same PC, so interrupts can occur
// between bytes. Repeating takes extra PHI (UM0050 pp. 225-226, 232-234).
#define LDIR                                                                                                           \
    LDI;                                                                                                               \
    if (bc16) {                                                                                                        \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb0);                                                                                                  \
    }

#define CPIR                                                                                                           \
    CPI;                                                                                                               \
    if (bc16 && !(f8 & ZF)) {                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb1);                                                                                                  \
    }

#define INIR                                                                                                           \
    INI;                                                                                                               \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb2);                                                                                                  \
    }

#define OTIR                                                                                                           \
    OUTI;                                                                                                              \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb3);                                                                                                  \
    }

#define LDDR                                                                                                           \
    LDD;                                                                                                               \
    if (bc16) {                                                                                                        \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb8);                                                                                                  \
    }

#define CPDR                                                                                                           \
    CPD;                                                                                                               \
    if (bc16 && !(f8 & ZF)) {                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xb9);                                                                                                  \
    }

#define INDR                                                                                                           \
    IND;                                                                                                               \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xba);                                                                                                  \
    }

#define OTDR                                                                                                           \
    OUTD;                                                                                                              \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        CC(ex, 0xbb);                                                                                                  \
    }

#define EI                                                                                                             \
    {                                                                                                                  \
        IFF1 = IFF2 = 1;                                                                                               \
        defer_interrupts();                                                                                            \
    }

#define TST(value) f8 = SZP[a8 & value] | HF

#define MLT(DR)                                                                                                        \
    {                                                                                                                  \
        DR.w = DR.b.l * DR.b.h;                                                                                        \
    }

// OTIM sends the byte at HL to port C, and C counts along with HL (UM0050 pp.
// 232-234).
#define OTIM                                                                                                           \
    {                                                                                                                  \
        uint8_t const data = RM(hl16);                                                                                 \
        OUT(c8, data);                                                                                                 \
        b8--;                                                                                                          \
        hl16++;                                                                                                        \
        c8++;                                                                                                          \
        /* Flags of B - 1, with H and C as its borrows. N is bit 7 of the byte. */                                     \
        f8 = SZP[b8] | ((b8 & 15) == 15 ? HF : 0) | (b8 == 255 ? CF : 0) | ((data & 0x80) ? NF : 0);                   \
    }

#define OTDM                                                                                                           \
    {                                                                                                                  \
        uint8_t const data = RM(hl16);                                                                                 \
        OUT(c8, data);                                                                                                 \
        b8--;                                                                                                          \
        hl16--;                                                                                                        \
        c8--;                                                                                                          \
        /* Flags of B - 1, with H and C as its borrows. N is bit 7 of the byte. */                                     \
        f8 = SZP[b8] | ((b8 & 15) == 15 ? HF : 0) | (b8 == 255 ? CF : 0) | ((data & 0x80) ? NF : 0);                   \
    }

#define OTIMR                                                                                                          \
    OTIM;                                                                                                              \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        extra_cycles += 2; /* UM0050 pp232-234 */                                                                      \
    }

#define OTDMR                                                                                                          \
    OTDM;                                                                                                              \
    if (b8) {                                                                                                          \
        pc16 -= 2;                                                                                                     \
        extra_cycles += 2; /* UM0050 pp232-234 */                                                                      \
    }

// PC goes back to the SLP opcode until an interrupt wakes the CPU (UM0050 pp.
// 34-41).
#define SLP                                                                                                            \
    {                                                                                                                  \
        cycle_leave_whole();                                                                                           \
        pc16 -= 2;                                                                                                     \
        HALT = 2;                                                                                                      \
    }

template <typename CPUTraits>
int Z180Core<CPUTraits>::take_trap(bool third) {
    cycle_leave_whole();
    trapping = true;
    third_trap = third;
    if (third)
        RM(ea); // memory operand is read before the trap (Figure 33)
    if (!leaving)
        itc = (itc & ~Z180_ITC_UFO) | Z180_ITC_TRAP | (third ? Z180_ITC_UFO : 0);
    // PC on the stack is the instruction's start plus one, or plus two for a
    // third opcode. An opcode from an interrupt acknowledge didn't move PC.
    pc16 -= (third ? 2 : 1) - (instruction_interrupt >= 0);
    PUSH(PC);
    pc16 = 0;
    return third ? 26 : 17;
}
