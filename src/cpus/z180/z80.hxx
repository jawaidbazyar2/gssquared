/*
 *   Where a Z80 differs from the Z180 (Z80Traits). Z180.cpp includes this file
 *   before the opcode files. Clocks inside an instruction are in
 *   z80_prelude_rule (z180cycles_inline.hxx).
 *
 *   A Z80 runs the opcodes that a Z180 traps. DD and FD do nothing before an
 *   instruction that doesn't use HL, H or L; if it uses H or L, they select a
 *   half of IX or IY. DD CB and FD CB also put a result in the register given
 *   by the low three bits.
 *
 *   Not emulated: flag bits 3 and 5 after BIT n,(HL) and after SCF or CCF,
 *   where a Z80 uses internal registers, and flag changes between two repeats
 *   of a block instruction.
 *
 *   Sources: Zilog UM008011-0816 (UM0080), clock counts of each instruction and
 *   pp. 7-20 for bus cycles. Undocumented opcodes and flags: Sean Young, "The
 *   Undocumented Z80 Documented" v0.91, based on tests of real chips.
 */

// Clocks per instruction. Zero marks a prefix, as in cc_op.
static constexpr uint8_t z80_cc_op[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    4, 10, 7,  6,  4,  4,  7,  4,  4, 11, 7,  6,  4,  4,  7, 4,  8, 10, 7,  6,  4,  4,  7,  4,  12, 11, 7,  6,  4,  4, 7, 4,
    7, 10, 16, 6,  4,  4,  7,  4,  7, 11, 16, 6,  4,  4,  7, 4,  7, 10, 13, 6,  11, 11, 10, 4,  7,  11, 13, 6,  4,  4, 7, 4,
    4, 4,  4,  4,  4,  4,  7,  4,  4, 4,  4,  4,  4,  4,  7, 4,  4, 4,  4,  4,  4,  4,  7,  4,  4,  4,  4,  4,  4,  4, 7, 4,
    4, 4,  4,  4,  4,  4,  7,  4,  4, 4,  4,  4,  4,  4,  7, 4,  7, 7,  7,  7,  7,  7,  4,  7,  4,  4,  4,  4,  4,  4, 7, 4,
    4, 4,  4,  4,  4,  4,  7,  4,  4, 4,  4,  4,  4,  4,  7, 4,  4, 4,  4,  4,  4,  4,  7,  4,  4,  4,  4,  4,  4,  4, 7, 4,
    4, 4,  4,  4,  4,  4,  7,  4,  4, 4,  4,  4,  4,  4,  7, 4,  4, 4,  4,  4,  4,  4,  7,  4,  4,  4,  4,  4,  4,  4, 7, 4,
    5, 10, 10, 10, 10, 11, 7,  11, 5, 10, 10, 0,  10, 17, 7, 11, 5, 10, 10, 11, 10, 11, 7,  11, 5,  4,  10, 11, 10, 0, 7, 11,
    5, 10, 10, 19, 10, 11, 7,  11, 5, 4,  10, 4,  10, 0,  7, 11, 5, 10, 10, 4,  10, 11, 7,  11, 5,  6,  10, 4,  10, 0, 7, 11};

// Extra clocks for a taken jump, call or return, and for a block instruction
// that repeats.
static constexpr uint8_t z80_cc_ex[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, /* DJNZ */
    5, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0, /* JR cc */
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 5, 0, 0, 0, 0, 5, 5, 5, 5, 0, 0, 0, 0, /* LDIR ... OTDR */
    6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, /* RET cc, CALL cc */
    6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0, 6, 0, 0, 0, 7, 0, 0, 0};

// Other clock tables, built from a few rules. xy covers only instructions that
// use IX+d, IY+d, or IX or IY as a pair.
struct z80_clock_tables {
    uint8_t cb[0x100]{}, ed[0x100]{}, xy[0x100]{}, xycb[0x100]{};
};
static constexpr z80_clock_tables z80_make_clock_tables() {
    z80_clock_tables t{};
    for (unsigned op = 0; op < 0x100; ++op) {
        bool const memory = (op & 7) == 6, test = (op & 0xc0) == 0x40;
        t.cb[op] = !memory ? 8 : test ? 12 : 15;
        t.xycb[op] = test ? 20 : 23;

        uint8_t ed = 8;
        if (op >= 0x40 && op < 0x80) {
            switch (op & 7) {
            case 0: case 1: ed = 12; break;           // IN r,(C); OUT (C),r
            case 2: ed = 15; break;                   // SBC HL; ADC HL
            case 3: ed = 20; break;                   // LD (nn),rr; LD rr,(nn)
            case 5: ed = 14; break;                   // RETN; RETI
            case 7: ed = op < 0x60 ? 9 : (op & 0x10) ? 8 : 18; break; // LD A,I and the like; RRD; RLD
            }
        } else if ((op & 0xe4) == 0xa0)
            ed = 16;                                  // block instructions
        t.ed[op] = ed;

        uint8_t xy = 19;                              // instructions with IX+d
        if (op == 0xcb) xy = 0;
        else if ((op & 0xcf) == 0x09) xy = 15;        // ADD IX,rr
        else if (op == 0x21 || op == 0xe1) xy = 14;   // LD IX,nn; POP IX
        else if (op == 0x22 || op == 0x2a) xy = 20;   // LD (nn),IX; LD IX,(nn)
        else if (op == 0x23 || op == 0x2b || op == 0xf9) xy = 10; // INC IX; DEC IX; LD SP,IX
        else if (op == 0x34 || op == 0x35 || op == 0xe3) xy = 23; // INC (IX+d); DEC (IX+d); EX (SP),IX
        else if (op == 0xe5) xy = 15;                 // PUSH IX
        else if (op == 0xe9) xy = 8;                  // JP (IX)
        t.xy[op] = xy;
    }
    return t;
}
static constexpr z80_clock_tables z80_clocks = z80_make_clock_tables();
static constexpr const uint8_t *z80_cc[6] = {z80_cc_op, z80_clocks.cb, z80_clocks.ed, z80_clocks.xy, z80_clocks.xycb, z80_cc_ex};

// Longest possible clock count per instruction, by family and opcode. For a
// prefix, that of the longest instruction it can start.
static constexpr auto z180_longest_table(const uint8_t *const *counts) {
    std::array<std::array<uint8_t, 256>, 5> table{};
    unsigned most[5]{};
    for (unsigned f = table.size(); f--;) {
        for (unsigned op = 0; op != 256; ++op) {
            unsigned clocks = counts[f][op];
            if (f == Z180_TABLE_op || f == Z180_TABLE_ed)
                clocks += counts[Z180_TABLE_ex][op];
            if (f == Z180_TABLE_ed && (op == 0x93 || op == 0x9b))
                clocks += 2; // OTIMR and OTDMR repeat.
            if (f == Z180_TABLE_op && op == 0xcb)
                clocks = most[Z180_TABLE_cb];
            else if (f == Z180_TABLE_op && op == 0xed)
                clocks = most[Z180_TABLE_ed];
            else if (f == Z180_TABLE_op && (op == 0xdd || op == 0xfd))
                clocks = most[Z180_TABLE_xy];
            else if (f == Z180_TABLE_xy && op == 0xcb)
                clocks = most[Z180_TABLE_xycb];
            table[f][op] = clocks;
            most[f] = clocks > most[f] ? clocks : most[f];
        }
    }
    return table;
}
static constexpr auto z180_longest = z180_longest_table(cc_default);
static constexpr auto z80_longest = z180_longest_table(z80_cc);

template <typename CPUTraits>
inline unsigned Z180Core<CPUTraits>::clock_count(unsigned family_arg, unsigned opcode_arg) {
    return (CPUTraits::z80 ? z80_cc : cc_default)[family_arg][opcode_arg];
}
template <typename CPUTraits>
inline unsigned Z180Core<CPUTraits>::longest_clock_count(unsigned family_arg, unsigned opcode_arg) {
    return (CPUTraits::z80 ? z80_longest : z180_longest)[family_arg][opcode_arg];
}

// Register given by the low three bits of an opcode; 6 is not a register.
template <typename CPUTraits>
uint8_t &Z180Core<CPUTraits>::z80_register(unsigned number) {
    uint8_t *const registers[8] = {&b8, &c8, &d8, &e8, &h8, &l8, nullptr, &a8};
    return *registers[number];
}

template <typename CPUTraits>
inline void Z180Core<CPUTraits>::z80_xy(uint8_t value) {
    if constexpr (CPUTraits::z80)
        f8 = (f8 & ~(YF | XF)) | (value & (YF | XF));
}

// SLL shifts left and sets bit 0.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::SLL(uint8_t value) {
    uint8_t const result = (value << 1) | 1;
    f8 = SZP[result] | (value >> 7);
    return result;
}

template <typename CPUTraits>
int Z180Core<CPUTraits>::z80_cb(uint8_t opcode_arg) {
    unsigned const number = opcode_arg & 7;
    if (number == 6) WM(hl16, SLL(RM(hl16)));
    else z80_register(number) = SLL(z80_register(number));
    return clock_count(Z180_TABLE_cb, opcode_arg);
}

template <typename CPUTraits>
int Z180Core<CPUTraits>::z80_xycb(uint8_t opcode_arg) {
    unsigned const bit = (opcode_arg >> 3) & 7;
    uint8_t value = RM(ea);
    if ((opcode_arg & 0xc0) == 0x40) {
        BIT_XY(bit, value);
        return clock_count(Z180_TABLE_xycb, opcode_arg);
    }
    if (opcode_arg & 0x80) value = (opcode_arg & 0x40) ? SET(bit, value) : RES(bit, value);
    else switch (bit) {
        case 0: value = RLC(value); break;
        case 1: value = RRC(value); break;
        case 2: value = RL(value); break;
        case 3: value = RR(value); break;
        case 4: value = SLA(value); break;
        case 5: value = SRA(value); break;
        case 6: value = SLL(value); break;
        case 7: value = SRL(value); break;
    }
    WM(ea, value);
    if ((opcode_arg & 7) != 6) z80_register(opcode_arg & 7) = value;
    return clock_count(Z180_TABLE_xycb, opcode_arg);
}

template <typename CPUTraits>
int Z180Core<CPUTraits>::z80_ed(uint8_t opcode_arg) {
    if (opcode_arg >= 0x40 && opcode_arg < 0x80) {
        switch (opcode_arg & 7) {
        case 1: OUT(bc16, 0); break; // an NMOS Z80 sends 0
        case 4: NEG; break;
        case 5: RETN; break;
        case 6: IM = (opcode_arg & 0x10) ? ((opcode_arg & 8) ? 2 : 1) : 0; break;
        }
    }
    return clock_count(Z180_TABLE_ed, opcode_arg);
}

// Before most opcodes, DD and FD do nothing: the prefix takes one opcode fetch
// and the next opcode runs normally. If that is DD or FD too, a new instruction
// starts there. No interrupt occurs between a prefix and the next opcode.
template <typename CPUTraits>
int Z180Core<CPUTraits>::z80_index(uint8_t prefix, uint8_t opcode_arg) {
    if (opcode_arg == 0xdd || opcode_arg == 0xfd) {
        z80_prefix = opcode_arg;
        defer_interrupts();
        return 8;
    }
    cycle_leave_whole();
    --bus_number;
    // H and L mean the halves of the index register, except in EX DE,HL, EXX
    // and instructions with a pair. None of these opcodes uses (HL).
    bool const halves = (opcode_arg >= 0x40 && opcode_arg < 0xc0) || (opcode_arg & 0xf4) == 0x24;
    Z180Word &index = prefix == 0xdd ? IX : IY;
    if (halves) std::swap(HL, index);
    int const clocks = exec_op(opcode_arg);
    if (halves) std::swap(HL, index);
    return clocks + 4;
}

// Flags of block input or output. addend is C + 1 or C - 1 for input, L for
// output. Adding it to the byte gives H, C and part of P/V.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::z80_block_io_flags(uint8_t data, uint8_t addend) const {
    unsigned const sum = data + addend;
    return SZ[b8] | (data & 0x80 ? NF : 0) | (sum > 0xff ? HF | CF : 0) | (SZP[(sum & 7) ^ b8] & PF);
}
