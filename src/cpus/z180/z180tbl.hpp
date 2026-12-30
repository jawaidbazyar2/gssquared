// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Z180 decoder and clock tables (UM005004-0918 pp. 237-246 for clocks, pp.
 *   247-250 for valid opcodes, pp. 68-72 for the trap).
 *
 *   cc tables hold the PHI of each opcode without waits; ex holds what a taken
 *   jump or a repeat adds. DD and FD share table xy. Parity tables for block
 *   I/O give an undocumented flag and come from the MAME Z180 core:
 *   https://github.com/mamedev/mame/blob/master/src/devices/cpu/z180/z180tbl.h
 */

// block_io_flags() builds the P/V flag of block I/O instructions from three
// parts. This one depends on the low two bits of C and of the byte: irep if HL
// counts up, drep if down.
static const uint8_t irep_tmp1[4][4] = {{0, 0, 1, 0}, {0, 1, 0, 1}, {1, 0, 1, 1}, {0, 1, 1, 0}};

static const uint8_t drep_tmp1[4][4] = {{0, 1, 0, 0}, {1, 0, 0, 1}, {0, 0, 1, 0}, {0, 1, 0, 1}};

// Part that depends on B, after B was decremented.
static const uint8_t breg_tmp2[256] = {
    0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1,
    0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0,
    1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1,
    1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1,
    0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0,
    0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1,
    0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 0, 0, 1, 1, 0, 1, 0, 0, 1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1};

// Zero marks a prefix: its own table has the clocks.
static constexpr uint8_t cc_op[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    3, 9, 7,  4,  4, 4,  6, 3,  4, 7, 6,  4, 4, 4,  6, 3,  7, 9, 7,  4,  4,  4,  6, 3,  8, 7, 6,  4, 4, 4, 6, 3,
    6, 9, 16, 4,  4, 4,  6, 4,  6, 7, 15, 4, 4, 4,  6, 3,  6, 9, 13, 4,  10, 10, 9, 3,  6, 7, 12, 4, 4, 4, 6, 3,
    4, 4, 4,  4,  4, 4,  6, 4,  4, 4, 4,  4, 4, 4,  6, 4,  4, 4, 4,  4,  4,  4,  6, 4,  4, 4, 4,  4, 4, 4, 6, 4,
    4, 4, 4,  4,  4, 4,  6, 4,  4, 4, 4,  4, 4, 4,  6, 4,  7, 7, 7,  7,  7,  7,  3, 7,  4, 4, 4,  4, 4, 4, 6, 4,
    4, 4, 4,  4,  4, 4,  6, 4,  4, 4, 4,  4, 4, 4,  6, 4,  4, 4, 4,  4,  4,  4,  6, 4,  4, 4, 4,  4, 4, 4, 6, 4,
    4, 4, 4,  4,  4, 4,  6, 4,  4, 4, 4,  4, 4, 4,  6, 4,  4, 4, 4,  4,  4,  4,  6, 4,  4, 4, 4,  4, 4, 4, 6, 4,
    5, 9, 6,  9,  6, 11, 6, 11, 5, 9, 6,  0, 6, 16, 6, 11, 5, 9, 6,  10, 6,  11, 6, 11, 5, 3, 6,  9, 6, 0, 6, 11,
    5, 9, 6,  16, 6, 11, 6, 11, 5, 3, 6,  3, 6, 0,  6, 11, 5, 9, 6,  3,  6,  11, 6, 11, 5, 4, 6,  3, 6, 0, 6, 11};

static constexpr uint8_t cc_cb[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7,
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7,
    6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6,
    6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6, 6, 6, 6, 6, 6, 6, 9,  6,
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7,
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7,
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7,
    7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7, 7, 7, 7, 7, 7, 7, 13, 7};

static constexpr uint8_t cc_ed[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    12, 13, 6,  6,  7,  6,  6,  6,  12, 13, 6,  6,  7,  6,  6,  6,  12, 13, 6,  6,  7,  6,  6,  6,  12, 13, 6,  6,  7,
    6,  6,  6,  12, 13, 6,  6,  7,  6,  6,  6,  12, 13, 6,  6,  7,  6,  6,  6,  12, 13, 6,  6,  10, 6,  6,  6,  12, 13,
    6,  6,  7,  6,  6,  6,  9,  10, 10, 19, 6,  12, 6,  6,  9,  10, 10, 18, 17, 12, 6,  6,  9,  10, 10, 19, 6,  12, 6,
    6,  9,  10, 10, 18, 17, 12, 6,  6,  9,  10, 10, 19, 9,  12, 6,  16, 9,  10, 10, 18, 17, 12, 6,  16, 9,  10, 10, 19,
    12, 12, 8,  6,  9,  10, 10, 18, 17, 12, 6,  6,  6,  6,  6,  14, 6,  6,  6,  6,  6,  6,  6,  14, 6,  6,  6,  6,  6,
    6,  6,  14, 6,  6,  6,  6,  6,  6,  6,  14, 6,  6,  6,  6,  12, 12, 12, 12, 6,  6,  6,  6,  12, 12, 12, 12, 6,  6,
    6,  6,  12, 12, 12, 12, 6,  6,  6,  6,  12, 12, 12, 12, 6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,
    6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6,  6};

static constexpr uint8_t cc_xy[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    4, 4,  4,  4,  4, 4,  4,  4, 4, 10, 4,  4, 4, 4, 4,  4, 4,  4,  4,  4,  4,  4,  4,  4,  4, 10, 4, 4, 4, 4, 4,  4,
    4, 12, 19, 7,  9, 9,  15, 4, 4, 10, 18, 7, 9, 9, 9,  4, 4,  4,  4,  4,  18, 18, 15, 4,  4, 10, 4, 4, 4, 4, 4,  4,
    4, 4,  4,  4,  9, 9,  14, 4, 4, 4,  4,  4, 9, 9, 14, 4, 4,  4,  4,  4,  9,  9,  14, 4,  4, 4,  4, 4, 9, 9, 14, 4,
    9, 9,  9,  9,  9, 9,  14, 9, 9, 9,  9,  9, 9, 9, 14, 9, 15, 15, 15, 15, 15, 15, 4,  15, 4, 4,  4, 4, 9, 9, 14, 4,
    4, 4,  4,  4,  9, 9,  14, 4, 4, 4,  4,  4, 9, 9, 14, 4, 4,  4,  4,  4,  9,  9,  14, 4,  4, 4,  4, 4, 9, 9, 14, 4,
    4, 4,  4,  4,  9, 9,  14, 4, 4, 4,  4,  4, 9, 9, 14, 4, 4,  4,  4,  4,  9,  9,  14, 4,  4, 4,  4, 4, 9, 9, 14, 4,
    4, 4,  4,  4,  4, 4,  4,  4, 4, 4,  4,  0, 4, 4, 4,  4, 4,  4,  4,  4,  4,  4,  4,  4,  4, 4,  4, 4, 4, 4, 4,  4,
    4, 12, 4,  19, 4, 14, 4,  4, 4, 6,  4,  4, 4, 4, 4,  4, 4,  4,  4,  4,  4,  4,  4,  4,  4, 7,  4, 4, 4, 4, 4,  4};

// Includes the displacement and both opcode fetches.
static constexpr uint8_t cc_xycb[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19};

// Extra clocks for a taken jump, call or return, and for a block instruction
// that repeats (UM0050 pp. 238, 241-242). JP_COND adds the three of a taken JP
// cc itself. RST's two apply in interrupt mode 0, where cycle_interrupt() adds
// them.
static constexpr uint8_t cc_ex[0x100] = {
    /*-0 -1 -2 -3 -4 -5 -6 -7 -8 -9 -a -b -c -d -e -f */
    0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  0,  0, 0, 2, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  0,  0, 0, /* DJNZ */
    2, 0, 0, 0,  0,  0, 0, 0, 2, 0, 0, 0,  0,  0,  0, 0, /* JR NZ/JR Z */
    2, 0, 0, 0,  0,  0, 0, 0, 2, 0, 0, 0,  0,  0,  0, 0, /* JR NC/JR C */
    0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  10, 0, 0, 0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  10, 0, 0, 0,
    0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  10, 0,  0, 0, 0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  10, 0,  0, 0, 0,
    0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  0,  0, 0, 0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  0,  0, 0, 0,
    0, 0, 0, 0,  0,  0, 0, 0, 0, 0, 0, 0,  0,  2,  2, 2, 2, 0, 0, 0,  0,  2, 2, 2, 2, 0, 0, 0,  0,
    5, 0, 3, 0,  10, 0, 0, 2, 5, 0, 3, 0,  10, 0,  0, 2, 5, 0, 3, 0,  10, 0, 0, 2, 5, 0, 3, 0,  10, 0,  0, 2, 5,
    0, 3, 0, 10, 0,  0, 2, 5, 0, 3, 0, 10, 0,  0,  2, 5, 0, 3, 0, 10, 0,  0, 2, 5, 0, 3, 0, 10, 0,  0,  2};

static constexpr const uint8_t *cc_default[6] = {cc_op, cc_cb, cc_ed, cc_xy, cc_xycb, cc_ex};

#define Z180_TABLE_dd Z180_TABLE_xy
#define Z180_TABLE_fd Z180_TABLE_xy

#define OP(prefix, opcode_arg)                                                                                         \
    template <typename CPUTraits>                                                                                      \
    inline void Z180Core<CPUTraits>::prefix##_##opcode_arg()

#define CC(prefix, opcode_arg) extra_cycles += clock_count(Z180_TABLE_##prefix, opcode_arg)


// Valid Z180 opcodes, one bit each, one word per high nibble (UM0050 Tables
// 48-50, pp. 248-250). Undocumented Z80 opcodes trap: SLL, IX and IY halves,
// and the copies of ED and DD CB opcodes.
static constexpr uint16_t valid_ed[16] = {0x1313, 0x1313, 0x1313, 0x1311, 0xbfff, 0xdfcf, 0x9f9f, 0x1f5d,
                                          0x0808, 0x0808, 0x0f0f, 0x0f0f, 0,      0,      0,      0};
// Valid ED opcodes of a Z80: same, without the instructions added on the Z180.
static constexpr uint16_t z80_valid_ed[16] = {0, 0, 0,      0,      0xafff, 0xcfcf, 0x8f8f, 0x0f0d,
                                              0, 0, 0x0f0f, 0x0f0f, 0,      0,      0,      0};
static constexpr uint16_t valid_index[16] = {0x0200, 0x0200, 0x0e0e, 0x0270, 0x4040, 0x4040, 0x4040, 0x40bf,
                                             0x4040, 0x4040, 0x4040, 0x4040, 0x0800, 0,      0x022a, 0x0200};

// Decode and run an opcode, and return its PHI. For an invalid opcode, a Z180
// traps, with third set if it is a third opcode (UM0050 p. 70), and a Z80 runs
// z80_other.
#define EXEC_PROTOTYPE(prefix, valid, third, z80_other)                                                                \
    template <typename CPUTraits>                                                                                      \
    int Z180Core<CPUTraits>::exec##_##prefix(const uint8_t opcode_arg) {                                               \
        cycle_decode(Z180_TABLE_##prefix, opcode_arg);                                                                 \
        if (!(valid)) {                                                                                                \
            if constexpr (CPUTraits::z80) return z80_other;                                                            \
            else return take_trap(third);                                                                              \
        }                                                                                                              \
        Z180_DIRECT_DISPATCH(prefix)                                                                                   \
        return clock_count(Z180_TABLE_##prefix, opcode_arg);                                                           \
    }

EXEC_PROTOTYPE(op, true, false, 0)
EXEC_PROTOTYPE(cb, (opcode_arg & 0xf8) != 0x30, false, z80_cb(opcode_arg))
EXEC_PROTOTYPE(dd, (valid_index[opcode_arg >> 4] >> (opcode_arg & 15)) & 1, false, z80_index(0xdd, opcode_arg))
EXEC_PROTOTYPE(ed, ((CPUTraits::z80 ? z80_valid_ed : valid_ed)[opcode_arg >> 4] >> (opcode_arg & 15)) & 1, false, z80_ed(opcode_arg))
EXEC_PROTOTYPE(fd, (valid_index[opcode_arg >> 4] >> (opcode_arg & 15)) & 1, false, z80_index(0xfd, opcode_arg))
EXEC_PROTOTYPE(xycb, (opcode_arg & 7) == 6 && opcode_arg != 0x36, true, z80_xycb(opcode_arg))
