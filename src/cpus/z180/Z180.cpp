// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   The Zilog Z8S180 processor. The board that contains it supplies memory,
 *   port and pin callbacks. This file connects the instruction handlers to the
 *   on-chip timers, serial ports and bus scheduler.
 *   Callbacks must not enter execution recursively.
 *
 *   PHI is the processor clock. One T-state is one PHI period; a half-PHI is
 *   one rising-to-falling or falling-to-rising interval. A machine cycle is a
 *   bus operation or internal step made of T-states. T1, T2 and T3 name its
 *   successive clocks; TW is an inserted wait clock and Ti an internal clock.
 *   M1 identifies an instruction-byte fetch. IORQ selects an input/output port.
 *   WAIT lengthens a transfer. BUSREQ asks the processor to release its bus;
 *   BUSACK confirms that it has done so. These names denote asserted signals,
 *   regardless of whether the electrical pin is active low.
 *
 *   The MMU (memory management unit) maps a 16-bit program address to a
 *   20-bit physical address. DMA (direct memory access) has two channels,
 *   each a source, destination and byte counter that can copy without an
 *   instruction for each byte. DREQ is a channel's external request input.
 *   INT0-2 are maskable interrupt inputs; NMI is a non-maskable interrupt.
 *   PRT means programmable reload timer. FRC is the free-running counter
 *   used to divide PHI. ASCI is asynchronous serial communication; CSI/O
 *   is serial communication with a separate clock wire.
 *
 *   Sources: Zilog UM005004-0918 (UM0050), printed pp. 15-30 for bus timing,
 *   pp. 55-64 for the MMU, pp. 65-115 for interrupts, refresh and DMA,
 *   pp. 116-164 for serial ports and timers, and pp. 251-280 for instruction
 *   bus sequences: https://www.zilog.com/docs/z180/um0050.pdf.
 *   The scheduler grants a bounded interval of CPU time, ending at a board
 *   event or another execution deadline. Fast paths combine bus phases only
 *   when the interval and input state allow it. Direct reads use board-provided
 *   memory pointers only where reads have no device side effects.
 *   These are emulator mechanisms, not extra processor registers. K/N revision
 *   differences use Zilog TN0053
 *   and the Z8S180 data sheets cited at the affected operation.
 */

#include "Z180.hpp"
#include <algorithm>
#include <cassert>
#include <climits>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <utility>

// Format an invariant failure for the board to catch and report.
// Arguments have printf meanings; this never returns to a bus operation.
template <class... Args> [[noreturn]] static void z180_error(const char *format, Args... args) {
    char message[256];
    std::snprintf(message, sizeof(message), format, args...);
    throw std::runtime_error(message);
}
// Interrupt sources in priority order (Zilog UM0050, Interrupts). The vectors
// of the sources from INT1 on have this order too.
enum : int {
    Z180_INT_NMI = 1,
    Z180_INT_IRQ0,
    Z180_INT_IRQ1,
    Z180_INT_IRQ2,
    Z180_INT_PRT0,
    Z180_INT_PRT1,
    Z180_INT_DMA0,
    Z180_INT_DMA1,
    Z180_INT_CSIO,
    Z180_INT_ASCI0,
    Z180_INT_ASCI1
};

// F is the arithmetic-status byte (UM0050 pp. 177-179). S is the sign bit,
// Z means zero, H means a carry/borrow across bit 3, N marks subtraction,
// and C means carry/borrow across bit 7. P/V is parity for logical operations
// or signed overflow for arithmetic. Zilog does not document flag bits 3 and 5.
// For ordinary arithmetic this core copies result bits 3 and 5 into X and Y;
// other instructions use different values. These rules came from MAME's Z180
// core, z180.cpp flag-table initialization:
// https://github.com/mamedev/mame/blob/master/src/devices/cpu/z180/z180.cpp
#define CF 0x01
#define NF 0x02
#define PF 0x04
#define VF PF
#define XF 0x08
#define HF 0x10
#define YF 0x20
#define ZF 0x40
#define SF 0x80

/*
 * NetBSD headers can define these short register names as macros.
 */
#undef b8
#undef c8
#undef l8

#define pc16 PC.w

#define sp16 SP.w

#define af16 AF.w
#define a8 AF.b.h
#define f8 AF.b.l

#define bc16 BC.w
#define b8 BC.b.h
#define c8 BC.b.l

#define de16 DE.w
#define d8 DE.b.h
#define e8 DE.b.l

#define hl16 HL.w
#define h8 HL.b.h
#define l8 HL.b.l

#define ix16 IX.w

#define iy16 IY.w

// Zilog UM0050 pp. 157-164: PRT registers and flag-clearing sequence.
/* 10 TIMER control register (TIF1 and TIF0 are read-only) */
// TIF0/1: timeout occurred; TIE0/1: enable timeout interrupt; TDE0/1:
// enable counting. TOC1:0 select A18 or timer output and its toggle rate.
#define Z180_TCR_TIF1 0x80
#define Z180_TCR_TIF0 0x40
#define Z180_TCR_TIE1 0x20
#define Z180_TCR_TIE0 0x10
#define Z180_TCR_TOC1 0x08
#define Z180_TCR_TOC0 0x04
#define Z180_TCR_TDE1 0x02
#define Z180_TCR_TDE0 0x01

/* 1e (Z8S180/Z8L180) clock multiplier */
// X2 enables the N-revision multiplier. LOW_NOISE changes output drive,
// which is stored but has no analogue electrical effect here (UM0050 pp. 49-52).
#define Z180_CMR_X2 0x80
#define Z180_CMR_LOW_NOISE 0x40

#define Z180_CMR_MASK 0xc0

/* 1f (Z8S180/Z8L180) chip control register */
// CLOCK_DIVIDE=1 bypasses divide-by-two. STDBY_IDLE1:0 choose the low-power
// mode; BREXT permits BUSREQ wake-up. LNPHI, LNIO, LNCPU_CTL and LNAD_DATA
// select reduced drive for clock, I/O, CPU-control and address/data pins.
// UM0050 pp. 37-41, 49-52; the K revision reserves STDBY_IDLE0.
#define Z180_CCR_CLOCK_DIVIDE 0x80
#define Z180_CCR_STDBY_IDLE1 0x40
#define Z180_CCR_BREXT 0x20
#define Z180_CCR_LNPHI 0x10
#define Z180_CCR_STDBY_IDLE0 0x08
#define Z180_CCR_LNIO 0x04
#define Z180_CCR_LNCPU_CTL 0x02
#define Z180_CCR_LNAD_DATA 0x01

// Zilog UM0050 pp. 95-109: DMA register fields and request modes.
/* 20-22 DMA source address register ch 0 L, H, B */
#define Z180_SAR0_MASK 0x0fffff

/* 23-25 DMA destination address register ch 0 L, H, B */
#define Z180_DAR0_MASK 0x0fffff

/* 28-2a DMA memory address register ch 1 L, H, B */
#define Z180_MAR1_MASK 0x0fffff

/* 2b-2d DMA I/O address register ch 1 L, H, (Z8S180/Z8L180) B */
// IAR1 high-byte fields: ATF is the automatic-transfer flag; ATC controls
// automatic transfer; TOUT_DREQ selects the request source; SS selects
// external I/O or an ASCI channel. These extension fields are retained even
// where the board does not connect them (Z8S180 DS006002, pp. 56-57).
#define Z180_IAR1_ATF 0x800000
#define Z180_IAR1_ATC 0x400000
#define Z180_IAR1_TOUT_DREQ 0x080000
#define Z180_IAR1_SS 0x070000

#define Z180_IAR1_MASK 0xcfffff

/* 30 DMA status register (DWE1 and DWE0 are write-only, DME is read-only) */
#define Z180_DSTAT_DE1 0x80  /* DMA enable ch 1 */
#define Z180_DSTAT_DE0 0x40  /* DMA enable ch 0 */
#define Z180_DSTAT_DWE1 0x20 /* DMA write enable ch 1 (active low) */
#define Z180_DSTAT_DWE0 0x10 /* DMA write enable ch 0 (active low) */
#define Z180_DSTAT_DIE1 0x08 /* DMA IRQ enable ch 1 */
#define Z180_DSTAT_DIE0 0x04 /* DMA IRQ enable ch 0 */
#define Z180_DSTAT_DME 0x01  /* DMA enable (read only) */

#define Z180_DSTAT_MASK 0xfd

/* 31 DMA mode register */
#define Z180_DMODE_DM 0x30   /* DMA ch 0 destination addressing mode */
#define Z180_DMODE_SM 0x0c   /* DMA ch 0 source addressing mode */
#define Z180_DMODE_MMOD 0x02 /* DMA cycle steal/burst mode select */

#define Z180_DMODE_MASK 0x3e

/* 32 DMA/WAIT control register */
// MWI1:0 insert 0-3 memory waits. IWI1:0 select 1-4 external I/O waits.
// DMS0/1 select edge (1) or level (0) DREQ sensing for each channel.
// DIM1 selects DMA1 I/O-to-memory (1) or memory-to-I/O (0); DIM0 chooses
// decreasing (1) or increasing (0) memory addresses (UM0050 pp. 29-30, 101-103).
#define Z180_DCNTL_MWI1 0x80
#define Z180_DCNTL_MWI0 0x40
#define Z180_DCNTL_IWI1 0x20
#define Z180_DCNTL_IWI0 0x10
#define Z180_DCNTL_DMS1 0x08
#define Z180_DCNTL_DMS0 0x04
#define Z180_DCNTL_DIM1 0x02
#define Z180_DCNTL_DIM0 0x01

/* 33 INT vector low register */
#define Z180_IL_IL 0xe0

#define Z180_IL_MASK 0xe0

/* 34 INT/TRAP control register (UFO is read-only) */
// TRAP records an undefined instruction. UFO distinguishes a third-byte
// undefined opcode from a second-byte one. ITE0-2 enable INT0-2 separately
// from the CPU interrupt-enable flag (UM0050 pp. 69-72).
#define Z180_ITC_TRAP 0x80
#define Z180_ITC_UFO 0x40
#define Z180_ITC_ITE2 0x04
#define Z180_ITC_ITE1 0x02
#define Z180_ITC_ITE0 0x01

#define Z180_ITC_MASK 0xc7

// Zilog UM0050, Refresh Control: enable, extra wait and interval select.
/* 36 refresh control register */
// REFE enables dynamic-RAM refresh; REFW adds a refresh wait; CYC selects
// the interval. Static RAM needs no refresh (UM0050 pp. 87-90).
#define Z180_RCR_REFE 0x80
#define Z180_RCR_REFW 0x40
#define Z180_RCR_CYC 0x03

#define Z180_RCR_MASK 0xc3

// Zilog UM0050, Memory Management Unit: CBAR splits common/banked areas.
/* 3a MMU common/bank area register */
// CA and BA are 4-KiB boundaries: common area 1 starts at CA and the
// movable bank starts at BA. Common area 0 stays untranslated (pp. 58-64).
#define Z180_CBAR_CA 0xf0
#define Z180_CBAR_BA 0x0f

/* 3e operation mode control register (M1TE is write-only) */
// M1E selects M1-compatible timing; M1TE temporarily enables M1 output.
// IOC selects the IORQ/RD/WR timing convention (UM0050 pp. 15-17).
#define Z180_OMCR_M1E 0x80
#define Z180_OMCR_M1TE 0x40
#define Z180_OMCR_IOC 0x20

#define Z180_OMCR_MASK 0xe0

/* 3f I/O control register */
// IOSTP stops the internal I/O clocks. IOCR bits 7:6 relocate the 64-byte
// internal register window; port high bits must be zero (UM0050 pp. 42-48).
#define Z180_IOCR_IOSTP 0x20

static uint8_t SZ[256];       /* zero and sign flags */
static uint8_t SZ_BIT[256];   /* zero, sign and parity/overflow (=zero) flags for BIT opcode_arg */
static uint8_t SZP[256];      /* zero, sign and parity flags */
static uint8_t SZHV_inc[256]; /* zero, sign, half carry and overflow flags INC r8 */
static uint8_t SZHV_dec[256]; /* zero, sign, half carry and overflow flags DEC r8 */

// Derive ADD/ADC flags from the input/result pair without a large lookup table.
static uint8_t add_flags(uint8_t before, uint8_t result, unsigned carry = 0) {
    const int operand = int(result) - before - carry;
    return SZ[result] | (((result & 15) < (before & 15) + carry) ? HF : 0) |
           ((unsigned(result) < unsigned(before) + carry) ? CF : 0) |
           (((operand ^ before ^ 0x80) & (operand ^ result) & 0x80) ? VF : 0);
}

// Derive SUB/SBC flags with the same nibble carry and signed-overflow rules.
static uint8_t sub_flags(uint8_t before, uint8_t result, unsigned carry = 0) {
    const int operand = int(before) - result - carry;
    return SZ[result] | NF | (((result & 15) + carry > (before & 15)) ? HF : 0) |
           ((unsigned(result) + carry > before) ? CF : 0) |
           (((operand ^ before) & (before ^ result) & 0x80) ? VF : 0);
}

#include "z180ops.hpp"
#include "z180tbl.hpp"
#include "z80.hxx"

#include "z180cb.hxx"
#include "z180xy.hxx"
#define XY IX
#define XY_OP(opcode_arg) OP(dd, opcode_arg)
#include "z180index.hxx"
#undef XY
#undef XY_OP
#define XY IY
#define XY_OP(opcode_arg) OP(fd, opcode_arg)
#include "z180index.hxx"
#undef XY
#undef XY_OP
#include "z180ed.hxx"
#include "z180op.hxx"

// Build byte-result tables for sign, zero, parity and INC/DEC flag effects.
static void init_flags() {
    for (int i = 0; i < 256; i++) {
        int p = 0;
        for (int bits = i; bits; bits >>= 1)
            p += bits & 1;
        SZ[i] = i ? i & SF : ZF;
        SZ[i] |= (i & (YF | XF)); /* undocumented flag bits 5+3 */
        SZ_BIT[i] = i ? i & SF : ZF | PF;
        SZ_BIT[i] |= (i & (YF | XF)); /* undocumented flag bits 5+3 */
        SZP[i] = SZ[i] | ((p & 1) ? 0 : PF);
        SZHV_inc[i] = SZ[i];
        if (i == 0x80)
            SZHV_inc[i] |= VF;
        if ((i & 0x0f) == 0x00)
            SZHV_inc[i] |= HF;
        SZHV_dec[i] = SZ[i] | NF;
        if (i == 0x7f)
            SZHV_dec[i] |= VF;
        if ((i & 0x0f) == 0x0f)
            SZHV_dec[i] |= HF;
    }
}
// Select internal I/O after IOCR relocation; the low six port bits identify
// the register (Zilog UM0050, internal I/O map and IOCR).
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::z180_readcontrol(uint32_t port) {
    // normal external readport (ignore the data)
    (void)read_io(port);

    // read the internal register
    return z180_internal_port_read(port & (0x3f));
}

// Read peripheral registers with their latch/acknowledgement side effects.
// Reserved bits and debugger peeks must not create interrupt acknowledgements.
// Offsets within the relocated internal-port window (UM0050 pp. 293-302):
// 00/01 CNTLA: serial control A; 02/03 CNTLB: serial control B;
// 04/05 STAT: serial status; 06/07 TDR: transmit byte; 08/09 RDR: receive byte;
// 0A CNTR: clocked-serial control/status; 0B TRDR: its shared data byte;
// 0C/0D TMDR0: timer 0 low/high count; 0E/0F RLDR0: its low/high reload;
// 10 TCR: timer control; 12/13 ASEXT: enhanced serial extension controls;
// 14/15 TMDR1 and 16/17 RLDR1: timer 1 count/reload low/high bytes;
// 18 FRC: free-running counter; 1A-1D ASTC: enhanced serial time constants;
// 1E CMR: clock multiplier; 1F CCR: clock/power/drive control;
// 20-22 SAR0: DMA0 source low/high/bank; 23-25 DAR0: destination low/high/bank;
// 26/27 BCR0: DMA0 count low/high; 28-2A MAR1: DMA1 memory low/high/bank;
// 2B-2D IAR1: DMA1 port low/high/extensions; 2E/2F BCR1: count low/high;
// 30 DSTAT: DMA status/enables; 31 DMODE: DMA0 addressing/burst modes;
// 32 DCNTL: wait insertion and DMA1/request modes; 33 IL: vector low bits;
// 34 ITC: interrupt/trap control; 36 RCR: refresh control;
// 38 CBR: MMU common offset; 39 BBR: bank offset; 3A CBAR: area boundaries;
// 3E OMCR: bus operation mode; 3F IOCR: port-window base and I/O clock stop.
// Other offsets read 0xff and ignore writes. Masks above describe bit meanings.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::z180_internal_port_read(uint8_t port) {
    // A read of a serial or timer register can clear a flag.
    if (port < 0x18)
        instruction_fast = false;
    uint8_t data = 0xff;

    // The timer and free-running counter registers expose their current PHI
    // state (UM0050 pp. 157-164), including the TCR read/clear sequence.
    if ((port >= 0x0c && port <= 0x10) || (port >= 0x14 && port <= 0x17))
        sync_timers();

    // TN0053 pp1-2: these enhancements are absent from original K silicon.
    if (silicon == Silicon::K && (port == 0x12 || port == 0x13 || (port >= 0x1a && port <= 0x1e)))
        return 0xff;
    switch (port) {
    case 0x12:
    case 0x13:
        data = asci[port & 1].asext_r();
        break;

    case 0x1a:
    case 0x1c:
        data = asci[(port - 0x1a) >> 1].astcl_r();
        break;

    case 0x1b:
    case 0x1d:
        data = asci[(port - 0x1a) >> 1].astch_r();
        break;

    case 0x1e:
        data = cmr | ~Z180_CMR_MASK;
        break;

    case 0x1f:
        data = ccr;
        break;

    case 0x00:
    case 0x01:
        data = asci[port & 1].cntla_r();
        break;

    case 0x02:
    case 0x03:
        data = asci[port & 1].cntlb_r();
        break;

    case 0x04:
    case 0x05:
        data = asci[port & 1].stat_r();
        break;

    case 0x06:
    case 0x07:
        data = asci[port & 1].tdr_r();
        break;

    case 0x08:
    case 0x09:
        data = asci[port & 1].rdr_r();
        break;

    case 0x0a:
        data = csio.cntr_r();
        break;

    case 0x0b:
        data = csio.trdr_r();
        break;

    case 0x0c:
        data = tmdr_value[0] & 0x00ff;

        /* Hold the high byte while reading low so a later high read cannot tear across a decrement (p. 159). */
        if (tcr & Z180_TCR_TDE0) {
            tmdr_latch |= 1;
            tmdrh[0] = (tmdr_value[0] & 0xff00) >> 8;
        }

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[0] & 1) {
            tcr &= ~Z180_TCR_TIF0;
            read_tcr_tmdr[0] = 0;
        } else
            read_tcr_tmdr[0] = 2;
        break;

    case 0x0d:
        /* Consume a previously held high byte; otherwise read the live counter (p. 159). */
        if (tmdr_latch & 1) {
            tmdr_latch &= ~1;
            data = tmdrh[0];
        } else {
            data = (tmdr_value[0] & 0xff00) >> 8;
        }

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[0] & 1) {
            tcr &= ~Z180_TCR_TIF0;
            read_tcr_tmdr[0] = 0;
        } else
            read_tcr_tmdr[0] = 2;
        break;

    case 0x0e:
        data = rldr[0].b.l;
        break;

    case 0x0f:
        data = rldr[0].b.h;
        break;

    case 0x10:
        data = tcr;

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[0] & 2) {
            tcr &= ~Z180_TCR_TIF0;
            read_tcr_tmdr[0] = 0;
        } else
            read_tcr_tmdr[0] = 1;

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[1] & 2) {
            tcr &= ~Z180_TCR_TIF1;
            read_tcr_tmdr[1] = 0;
        } else
            read_tcr_tmdr[1] = 1;
        break;

    case 0x14:
        data = tmdr_value[1];

        /* Hold the high byte while reading low so a later high read cannot tear across a decrement (p. 159). */
        if (tcr & Z180_TCR_TDE1) {
            tmdr_latch |= 2;
            tmdrh[1] = (tmdr_value[1] & 0xff00) >> 8;
        }

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[1] & 1) {
            tcr &= ~Z180_TCR_TIF1;
            read_tcr_tmdr[1] = 0;
        } else
            read_tcr_tmdr[1] = 2;
        break;

    case 0x15:
        /* Consume a previously held high byte; otherwise read the live counter (p. 159). */
        if (tmdr_latch & 2) {
            tmdr_latch &= ~2;
            data = tmdrh[1];
        } else {
            data = (tmdr_value[1] & 0xff00) >> 8;
        }

        // UM0050 p162: acknowledge by reading both TCR and TMDR.
        if (read_tcr_tmdr[1] & 1) {
            tcr &= ~Z180_TCR_TIF1;
            read_tcr_tmdr[1] = 0;
        } else
            read_tcr_tmdr[1] = 2;
        break;

    case 0x16:
        data = rldr[1].b.l;
        break;

    case 0x17:
        data = rldr[1].b.h;
        break;

    case 0x18:
        // FRC reads do not change its divider or either PRT. Project the
        // byte without materializing both timers (UM0050 pp. 157-158).
        data = frc - (frc_prescale + (half_phi - phi_half() - timer_anchor) / 2) / 10;
        break;

    case 0x19:
        data = 0xff;
        break;

    case 0x20:
        data = dma_sar0.b.l;
        break;

    case 0x21:
        data = dma_sar0.b.h;
        break;

    case 0x22:
        data = dma_sar0.b.h2 & (Z180_SAR0_MASK >> 16);
        break;

    case 0x23:
        data = dma_dar0.b.l;
        break;

    case 0x24:
        data = dma_dar0.b.h;
        break;

    case 0x25:
        data = dma_dar0.b.h2 & (Z180_DAR0_MASK >> 16);
        break;

    case 0x26:
        data = dma_bcr[0].b.l;
        break;

    case 0x27:
        data = dma_bcr[0].b.h;
        break;

    case 0x28:
        data = dma_mar1.b.l;
        break;

    case 0x29:
        data = dma_mar1.b.h;
        break;

    case 0x2a:
        data = dma_mar1.b.h2 & (Z180_MAR1_MASK >> 16);
        break;

    case 0x2b:
        data = dma_iar1.b.l;
        break;

    case 0x2c:
        data = dma_iar1.b.h;
        break;

    case 0x2d:
        data = dma_iar1.b.h2 & (Z180_IAR1_MASK >> 16);
        break;

    case 0x2e:
        data = dma_bcr[1].b.l;
        break;

    case 0x2f:
        data = dma_bcr[1].b.h;
        break;

    case 0x30:
        data = dstat | ~Z180_DSTAT_MASK | Z180_DSTAT_DWE0 | Z180_DSTAT_DWE1;
        break;

    case 0x31:
        data = dmode | ~Z180_DMODE_MASK;
        break;

    case 0x32:
        data = dcntl;
        break;

    case 0x33:
        data = il & Z180_IL_MASK;
        break;

    case 0x34:
        data = itc | ~Z180_ITC_MASK;
        break;

    case 0x36:
        data = rcr | ~Z180_RCR_MASK;
        break;

    case 0x38:
        data = mmu_cbr;
        break;

    case 0x39:
        data = mmu_bbr;
        break;

    case 0x3a:
        data = mmu_cbar;
        break;

    case 0x3e:
        data = omcr | Z180_OMCR_M1TE | ~Z180_OMCR_MASK;
        break;

    case 0x3f:
        data = iocr | ~(0xe0);
        break;

    default:
        data = 0xff;
        break;
    }

    return data;
}

// Route relocated internal-register writes through the same peripheral decode.
template <typename CPUTraits>
void Z180Core<CPUTraits>::z180_writecontrol(uint32_t port, uint8_t data) {
    // normal external write port
    write_io(port, data);

    // store the data in the internal register
    z180_internal_port_write(port & (0x3f), data);
}

// Apply register-specific masks and side effects, including DMA requests,
// clock changes and MMU mapping (Zilog UM0050, internal I/O registers).
// port is the six-bit internal offset; data is the sampled CPU bus byte.
// Use the map above the read decoder. Register writes can change clocks and
// memory views, so affected cases notify the scheduler before it runs again.
template <typename CPUTraits>
void Z180Core<CPUTraits>::z180_internal_port_write(uint8_t port, uint8_t data) {
    instruction_fast = false;
    bool const timer_register = (port >= 0x0c && port <= 0x10) ||
                                (port >= 0x14 && port <= 0x18) || port == 0x3f;
    if (timer_register)
        sync_timers();
    // TN0053 pp1-2: these enhancements are absent from original K silicon.
    if (silicon == Silicon::K && (port == 0x12 || port == 0x13 || (port >= 0x1a && port <= 0x1e)))
        return;
    switch (port) {
    case 0x12:
    case 0x13:
        asci[port & 1].asext_w(data);
        break;

    case 0x1a:
    case 0x1c:
        asci[(port - 0x1a) >> 1].astcl_w(data);
        break;

    case 0x1b:
    case 0x1d:
        asci[(port - 0x1a) >> 1].astch_w(data);
        break;

    case 0x1e:
        prepare_deferred_clock_change();
        cmr = data & Z180_CMR_MASK;

        notify_clock_changed();
        break;

    case 0x1f:
        prepare_deferred_clock_change();
        ccr = silicon == Silicon::K ? data & ~0x08 : data;

        notify_clock_changed();
        break;

    case 0x00:
    case 0x01:
        asci[port & 1].cntla_w(data);
        break;

    case 0x02:
    case 0x03:
        asci[port & 1].cntlb_w(data);
        break;

    case 0x04:
    case 0x05:
        asci[port & 1].stat_w(data);
        break;

    case 0x06:
    case 0x07:
        asci[port & 1].tdr_w(data);
        break;

    case 0x08:
    case 0x09:
        asci[port & 1].rdr_w(data);
        break;

    case 0x0a:
        csio.cntr_w(data);
        break;

    case 0x0b:
        csio.trdr_w(data);
        break;

    case 0x0c:
        tmdr[0].b.l = data;
        tmdr_value[0] = (tmdr_value[0] & 0xff00) | tmdr[0].b.l;
        break;

    case 0x0d:
        tmdr[0].b.h = data;
        tmdr_value[0] = (tmdr_value[0] & 0x00ff) | (tmdr[0].b.h << 8);
        break;

    case 0x0e:
        rldr[0].b.l = data;
        break;

    case 0x0f:
        rldr[0].b.h = data;
        break;

    case 0x10:
        // UM0050 pp158,163: enabling counting preserves a programmed TMDR.
        tcr = (tcr & (Z180_TCR_TIF1 | Z180_TCR_TIF0)) | (data & ~(Z180_TCR_TIF1 | Z180_TCR_TIF0));
        // TOUT is the timer output shared with address pin A18 (UM0050 p. 164).
        // The model retains timeout parity across pin selection: before the
        // first timeout it is high. Forced levels are applied by handle_io_timers
        // at a timeout, rather than immediately by this write.
        tout_level = !prt1_timeout_odd;
        cycle_update_direct_reads();
        break;

    case 0x14:
        tmdr[1].b.l = data;
        tmdr_value[1] = (tmdr_value[1] & 0xff00) | tmdr[1].b.l;
        break;

    case 0x15:
        tmdr[1].b.h = data;
        tmdr_value[1] = (tmdr_value[1] & 0x00ff) | (tmdr[1].b.h << 8);
        break;

    case 0x16:
        rldr[1].b.l = data;
        break;

    case 0x17:
        rldr[1].b.h = data;
        break;

    case 0x18:
        // FRC is read-only
        break;

    case 0x20:
        dma_sar0.b.l = data;
        break;

    case 0x21:
        dma_sar0.b.h = data;
        break;

    case 0x22:
        dma_sar0.b.h2 = data & (Z180_SAR0_MASK >> 16);
        break;

    case 0x23:
        dma_dar0.b.l = data;
        break;

    case 0x24:
        dma_dar0.b.h = data;
        break;

    case 0x25:
        dma_dar0.b.h2 = data & (Z180_DAR0_MASK >> 16);
        break;

    case 0x26:
        dma_bcr[0].b.l = data;
        break;

    case 0x27:
        dma_bcr[0].b.h = data;
        break;

    case 0x28:
        dma_mar1.b.l = data;
        break;

    case 0x29:
        dma_mar1.b.h = data;
        break;

    case 0x2a:
        dma_mar1.b.h2 = data & (Z180_MAR1_MASK >> 16);
        break;

    case 0x2b:
        dma_iar1.b.l = data;
        break;

    case 0x2c:
        dma_iar1.b.h = data;
        break;

    case 0x2d:
        dma_iar1.b.h2 = data & (Z180_IAR1_MASK >> 16);
        break;

    case 0x2e:
        dma_bcr[1].b.l = data;
        break;

    case 0x2f:
        dma_bcr[1].b.h = data;
        break;

    case 0x30:
        // UM0050 pp95-97: DWE=1 protects DE, and reads back as 1.
        {
            uint8_t const previous = dstat;
            uint8_t const writable = Z180_DSTAT_DIE0 | Z180_DSTAT_DIE1 |
                                     ((data & Z180_DSTAT_DWE0) ? 0 : Z180_DSTAT_DE0) |
                                     ((data & Z180_DSTAT_DWE1) ? 0 : Z180_DSTAT_DE1);
            dstat = (dstat & ~writable) | (data & writable) | Z180_DSTAT_DWE0 | Z180_DSTAT_DWE1;
            if (data & writable & (Z180_DSTAT_DE0 | Z180_DSTAT_DE1))
                dstat |= Z180_DSTAT_DME;
            // UM0050 pp107-109: after enabling a channel, edge-sense
            // transfers are requested by DREQ falling edges. Events from
            // before that enable are not a queue of pending DMA requests.
            for (unsigned ch = 0; ch < 2; ++ch)
                if ((dstat & (0x40 << ch)) && (!(previous & (0x40 << ch)) || !(previous & Z180_DSTAT_DME)))
                    dma_edge_sampled[ch] = dma_edge_accepted[ch] = dma_edge_generation[ch];
            // UM0050 p106: a memory-to-memory start follows one further CPU
            // MC. The register-write MC itself does not satisfy that delay.
            if ((data & writable & Z180_DSTAT_DE0) && ((dmode >> 2) & 3) < 2 &&
                ((dmode >> 4) & 3) < 2) {
                dma_allowed = false;
                dma_start_pending = cycle_executing;
            }
        }
        break;

    case 0x31:
        dmode = data & Z180_DMODE_MASK;
        break;

    case 0x32:
        // Switching to edge-sensed DREQ starts with a fresh edge history;
        // a previously asserted level is not a new request (UM0050 pp. 107-110).
        for (unsigned ch = 0; ch < 2; ++ch)
            if ((data & ~dcntl) & (4 << ch))
                dma_edge_sampled[ch] = dma_edge_accepted[ch] = dma_edge_generation[ch];
        dcntl = data;
        break;

    case 0x33:
        il = data & Z180_IL_MASK;
        break;

    case 0x34:
        // UFO is read-only; TRAP can be cleared but not set by a write.
        // Low three bits independently gate INT0-2 (UM0050 pp. 69-72).
        itc = (itc & Z180_ITC_UFO) | (itc & data & Z180_ITC_TRAP) | (data & 7);
        break;

    case 0x36:
        rcr = data & Z180_RCR_MASK;
        schedule_refresh();
        break;

    case 0x38:
        mmu_cbr = data;
        z180_mmu();
        break;

    case 0x39:
        mmu_bbr = data;
        z180_mmu();
        break;

    case 0x3a:
        mmu_cbar = data;
        z180_mmu();
        break;

    case 0x3e:
        omcr = data & Z180_OMCR_MASK;
        break;

    case 0x3f:
        iocr = data & (0xe0);
        for (auto &a : asci)
            a.set_iostop(iocr & 0x20);
        csio.set_iostop(iocr & 0x20);
        break;

    default:
        break;
    }
    if (timer_register)
        schedule_timers();
    // A serial port can have a new deadline: ask for the next grant now.
    if (port <= 0x0b || port == 0x12 || port == 0x13 || (port >= 0x1a && port <= 0x1d) || port == 0x3f)
        grant_end = half_phi;
}

// Restore CPU and peripheral reset state while keeping external bus callbacks.
// Zilog UM0050, Reset and register reset-value descriptions.
template <typename CPUTraits>
void Z180Core<CPUTraits>::reset_core() {
    pc16 = 0;
    sp16 = 0;
    af16 = 0;
    bc16 = 0;
    de16 = 0;
    hl16 = 0;
    ix16 = 0;
    iy16 = 0;
    AF2.w = 0;
    BC2.w = 0;
    DE2.w = 0;
    HL2.w = 0;
    R = 0;
    R2 = 0;
    IFF1 = 0;
    IFF2 = 0;
    HALT = 0;
    IM = 0;
    I = 0;
    tmdr_latch = 0;
    read_tcr_tmdr[0] = 0;
    read_tcr_tmdr[1] = 0;
    dreq = 0;
    memset(mmu, 0, sizeof(mmu));
    tmdrh[0] = 0;
    tmdrh[1] = 0;
    tmdr_value[0] = 0xffff;
    tmdr_value[1] = 0xffff;
    tmdr[0].w = tmdr[1].w = 0xffff;
    rldr[0].w = rldr[1].w = 0xffff; // UM0050 pp. 157, 159, 164: timer reset values.
    nmi_state = 0;
    nmi_pending = 0;
    irq_state[0] = 0;
    irq_state[1] = 0;
    irq_state[2] = 0;
    after_EI = 0;
    ea = 0;

    ix16 = iy16 = 0xffff; /* IX and IY are FFFF after a reset! */
    f8 = 0;               // UM0050 p178: all defined F bits reset to zero.
    if constexpr (CPUTraits::z80)
        af16 = sp16 = 0xffff; // "The Undocumented Z80 Documented"

    frc = 0xff;
    frc_prescale = 0;
    bus_released = false;

    /* reset io registers */
    tcr = 0x00;
    prt1_timeout_odd = false;
    tout_level = true;
    dma_iar1.b.h2 = 0x00;
    dstat = Z180_DSTAT_DWE1 | Z180_DSTAT_DWE0;
    dmode = 0x00;
    dcntl = 0xf0; // maximum number of memory and I/O wait states
    il = 0x00;
    itc = Z180_ITC_ITE0;
    rcr = Z180_RCR_REFE | Z180_RCR_REFW;
    mmu_cbr = 0x00;
    mmu_bbr = 0x00;
    mmu_cbar = 0xf0;
    omcr = Z180_OMCR_M1E | Z180_OMCR_M1TE | Z180_OMCR_IOC;
    iocr = 0x00;

    // A Z80 has none of these registers. With these values the core adds no
    // wait to a memory cycle, one to a port cycle, and no refresh cycle.
    if constexpr (CPUTraits::z80) {
        dcntl = rcr = 0;
        omcr = Z180_OMCR_M1E;
    }

    z180_mmu();
    cycle_reset();
}

// Advance the FRC divider and PRT counters by cycles whole PHI. Serial
// deadlines are dispatched separately by the scheduler (UM0050 pp. 157-164).
template <typename CPUTraits>
void Z180Core<CPUTraits>::handle_io_timers(int cycles) {
    if (cycles <= 0)
        return;
    // The FRC falls every ten clocks; a falling edge to an even FRC clocks
    // both PRTs. Retain the timeout parity and the final multiplexed TOUT
    // level; instruction/DMA boundaries observe those outputs.
    const unsigned frc_ticks = (frc_prescale + cycles) / 10;
    frc_prescale = (frc_prescale + cycles) % 10;
    const unsigned ticks = (frc_ticks + (frc & 1)) / 2;
    frc -= frc_ticks;
    if (!ticks || (iocr & 0x20))
        return;
    for (unsigned ch = 0; ch != 2; ++ch) {
        if (!(tcr & (1 << ch)))
            continue;
        const unsigned value = tmdr_value[ch];
        const unsigned period = unsigned(rldr[ch].w) + 1;
        // Zero is a real count state: reload occurs on its following tick.
        const unsigned first = value ? value : period;
        const unsigned timeouts = ticks < first ? 0 : 1 + (ticks - first) / period;
        if (timeouts) {
            tcr |= Z180_TCR_TIF0 << ch;
            if (ch == 1) {
                prt1_timeout_odd ^= bool(timeouts & 1);
                bool const old_tout = tout_level;
                switch (tcr & (Z180_TCR_TOC1 | Z180_TCR_TOC0)) {
                case 0:
                    tout_level = !prt1_timeout_odd;
                    break;
                case Z180_TCR_TOC0:
                    tout_level ^= bool(timeouts & 1);
                    break;
                case Z180_TCR_TOC1:
                    tout_level = false;
                    break;
                case Z180_TCR_TOC1 | Z180_TCR_TOC0:
                    tout_level = true;
                    break;
                }
                if (old_tout != tout_level && (tcr & 0x0c))
                    cycle_update_direct_reads();
            }
        }
        if (ticks <= value)
            tmdr_value[ch] = value - ticks;
        else {
            const unsigned remainder = (ticks - value) % period;
            tmdr_value[ch] = remainder ? period - remainder : 0;
        }
    }
}

// Z180 machine-cycle execution, UM0050 Tables 51-52 and Figs 9-18,32-49.
// Instruction handlers remain the only implementation of ISA arithmetic.
// A handler stays on the host stack until its instruction retires, or the board stops it.

// Rebuild direct-read pages after MMU or board-overlay changes. Pages without
// board-provided pointers continue through the memory callbacks.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_update_direct_reads() {
    instruction_fast = false;
    if (!direct_read_bus) {
        direct_logical.fill(nullptr);
        return;
    }
    for (unsigned page = 0; page < 16; ++page) {
        uint32_t const physical = a18_tout_address(mmu[page]);
        auto const base = direct_read[(physical >> 16) & 15];
        direct_logical[page] = base ? base + (physical & 0xffff) : nullptr;
    }
}

// Clear the resumable bus-cycle state at processor reset.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_reset() {
    board_edge_at = UINT64_MAX;
    cycle = {};
    instruction_fast = instruction_whole = cycle_executing = false;
    cycle_stop = leaving = false;
    resume_nominal = 0;
    fast_irq_valid = false;
    // No decoded instruction survives reset, including a cancelled tail.
    family = opcode = extra_cycles = 0;
    z80_prefix = 0;
    trapping = third_trap = false;
    bus_number = nominal = 0;
    bus_ack = sampled_bus_request = false;
    boundary_allowed = true;
    dma_allowed = dma_start_pending = false;
    refresh_pending = refresh_after_sleep = false;
    refresh_address = 0;
    half_phi = grant_end = stopped_half_phi = 0;
    run_soft_target = UINT64_MAX;
    timer_anchor = 0;
    timer_deadline = UINT64_MAX;
    schedule_refresh();
    power_mode = 0;
    wake_remaining = 0;
    dma_channel = dma_continue = 0xff;
    dma_stage = dma_byte = 0;
    sampled_dreq = 0;
    for (unsigned n = 0; n < 2; ++n)
        dma_edge_generation[n] = dma_edge_accepted[n] = dma_edge_sampled[n] = 0;
    instruction_interrupt = sampled_interrupt = -1;
    ack_vector = -1;
    interrupt_recovery = dma_nmi = false;
}

// Publish the selected bus edge to the board and optional test observer.
// IORQ assertion/release is distinct from the data sample (UM0050 pp. 16-17).
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_send_edge(uint8_t edge) {
    // UM0050 p108 Fig49: TEND is low from T1 falling through T3
    // falling of the last write cycle, including all inserted waits.
    if (cycle.owner == cycle_owner::dma && dma_stage && dma_bcr[dma_channel].w == 1 && (edge == 1 || edge == 4))
        tend(dma_channel, edge == 1);
    // UM0050 pp16-17 Figs7/8: IOC=1 selects at T1 falling;
    // IOC=0 selects at T2 rising. Internal I/O also asserts IORQ (UM p44).
    if (cycle.io_select_edge && (edge == cycle.io_select_edge || edge == 4))
        io_strobe(cycle.address, cycle.kind == cycle_kind::output, cycle.data, edge != 4);
    if (cycle_observer)
        cycle_observer(half_phi, uint8_t(cycle.kind) + 16 * uint8_t(cycle.owner), edge, cycle.address, cycle.data);
}

template <typename CPUTraits>
bool Z180Core<CPUTraits>::pass_timer_limit() {
    if (timer_limit > half_phi)
        return false;
    timer_limit = UINT64_MAX;
    fast_irq_valid = false;
    instruction_fast = false;
    uint64_t const end = std::min(scheduler_limit, board_edge_at);
    if (yield_requested || end <= half_phi)
        return false;
    grant_end = end;
    return true;
}

// Meet the board at an exact half-PHI boundary. The board services
// its inputs here and resumes this same handler after the next grant.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_suspend() {
    if (pass_timer_limit())
        return;
    if (board_edge_at <= half_phi) {
        board_edge_at = UINT64_MAX;
        timer_limit = UINT64_MAX;
        board_edge();
        fast_irq_valid = false;
        instruction_fast = false;
        // Only the current time slice ended. No other board or serial event
        // was scheduled within it.
        // The callback may have scheduled the board's next edge.
        if (!yield_requested && scheduler_limit > half_phi) {
            grant_end = std::min(scheduler_limit, board_edge_at);
            return;
        }
    }
    if (refill_budget())
        return;
    // The handler stays on this stack until more CPU time is available.
    z180_error("%s", "Z180: active instruction has no scheduler grant");
}

// Derive the next PRT timeout from the materialized FRC phase. Each timeout
// can set TIF or change TOUT, even before the CPU next reads a register
// (UM0050 pp. 157-164). Both PRTs share the FRC's divide-by-20 clock.
template <typename CPUTraits>
void Z180Core<CPUTraits>::schedule_timers() {
    timer_deadline = UINT64_MAX;
    if ((tcr & 3) && !(iocr & 0x20)) {
        unsigned ticks = UINT_MAX;
        for (unsigned ch = 0; ch != 2; ++ch) {
            if (tcr & (1 << ch)) {
                unsigned const value = tmdr_value[ch];
                ticks = std::min(ticks, value ? value : unsigned(rldr[ch].w) + 1);
            }
        }
        // Each PRT decrement needs two FRC steps; the current odd/even phase
        // may supply one already. Each FRC step takes ten PHI. Subtract its
        // elapsed prescaler clocks, then convert the remaining PHI to half-PHI.
        uint64_t const falls = 2 * uint64_t(ticks) - (frc & 1);
        timer_deadline = timer_anchor + 2 * (10 * falls - frc_prescale);
    }
    divider_deadline = std::min(timer_deadline, refresh_deadline);
}

// The refresh divider asks for a cycle each 10, 20, 40 or 80 PHI (UM0050 p. 88).
template <typename CPUTraits>
void Z180Core<CPUTraits>::schedule_refresh() {
    unsigned const period = 20U << (rcr & 3);
    refresh_deadline = (rcr & 0x80) ? half_phi + period - (half_phi - stopped_half_phi) % period : UINT64_MAX;
    divider_deadline = std::min(timer_deadline, refresh_deadline);
}

// Bring the divider/reload counters to the last completed PHI edge. An odd
// half-PHI remains pending. Chunk long spans because handle_io_timers takes
// a signed clock count, then recompute the next timeout from the new phase.
template <typename CPUTraits>
void Z180Core<CPUTraits>::sync_timers() {
    uint64_t const edge = half_phi - phi_half();
    uint64_t elapsed = (edge - timer_anchor) / 2;
    while (elapsed) {
        int const clocks = int(std::min<uint64_t>(elapsed, INT_MAX));
        handle_io_timers(clocks);
        elapsed -= clocks;
    }
    timer_anchor = edge;
    schedule_timers();
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::divider_event() {
    if (half_phi >= timer_deadline) {
        sync_timers();
        fast_irq_valid = false;
    }
    if (half_phi >= refresh_deadline) {
        // A refresh that is due takes the next bus boundary (UM0050 p. 86).
        if (!bus_ack)
            refresh_pending = true;
        schedule_refresh();
    }
}

// Limit CPU time so a fast opcode fetch cannot cross a timer change. Return
// false to use individual bus phases when the next edge is too close.
template <typename CPUTraits>
bool Z180Core<CPUTraits>::admit_timers() {
    if (timer_limit != UINT64_MAX) {
        // Replace the earlier stop; a register write may have moved it.
        timer_limit = UINT64_MAX;
        if (!yield_requested)
            grant_end = std::min(scheduler_limit, board_edge_at);
    }
    uint64_t const horizon = timer_deadline;
    if (horizon == UINT64_MAX)
        return true;
    // Each machine cycle samples inputs before it ends, so a fast span ending
    // at the timeout sees the earlier counter state. The opcode fetch and its
    // DCNTL waits must fit before that edge.
    if (horizon < half_phi + 8 + 2 * memory_wait_states())
        return false;
    if (horizon < grant_end)
        timer_limit = grant_end = horizon;
    return true;
}

// A step inside the available time needs no scheduler callback.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_advance(unsigned ticks) {
    if (!grant_has(ticks))
        return cycle_advance_slow(ticks);
    cycle_clock_step(ticks);
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_advance_slow(unsigned ticks) {
    uint64_t const end = half_phi + ticks;
    for (;;) {
        // No callback occurs inside this span. FRC/PRT already implement
        // their divider and reload recurrences arithmetically; update them
        // once at the next externally observable edge or scheduler boundary.
        cycle_clock_step(std::min(end, grant_end) - half_phi);
        if (half_phi == end)
            return;
        cycle_suspend();
    }
}

// Create a bus cycle with its initial strobes, synchronization and wait count.
// Zilog UM0050 pp. 16-30 describes the external memory/I/O phases.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_begin(cycle_owner owner, cycle_kind kind, uint32_t address, uint8_t data, bool no_arbitration,
                       bool force_memory_wait) {
    cycle_initialize(owner, kind, address, data, no_arbitration);
    bool const io = kind == cycle_kind::input || kind == cycle_kind::output;
    bool const write = kind == cycle_kind::write || kind == cycle_kind::output;
    if (cycle_observer)
        cycle.edges = 0x3f;
    if (owner == cycle_owner::dma && bus.tend)
        cycle.edges |= 1 << 1 | 1 << 4;
    if (io && io_strobe && (address & strobe_mask) == strobe_match) {
        cycle.io_select_edge = (omcr & 0x20) ? 1 : 2;
        cycle.edges |= 1 << cycle.io_select_edge | 1 << 4;
    }
    if (io && is_internal_io_address(address)) {
        unsigned const reg = address & 0x3f;
        bool const data_register = (write ? reg == 6 || reg == 7 : reg == 8 || reg == 9) || reg == 0x0b ||
                                   (reg >= 0x0c && reg <= 0x0f) || (reg >= 0x14 && reg <= 0x17);
        // Model the UM0050 p. 30 synchronization bound with a shared five-PHI phase.
        // Flush counters before using their phase. T3's candidate rising
        // edge is four half-PHI ahead; derive q from the shared FRC phase.
        // This is the same future phase as evaluation at T2 falling.
        if (data_register) {
            sync_timers();
            unsigned const q = (frc_prescale + (phi_half() + 4) / 2) % 5;
            cycle.waits = (5 - q) % 5;
        }
    } else if (io || kind <= cycle_kind::write || kind == cycle_kind::halt) {
        cycle.waits = io ? io_wait_states() : memory_wait_states();
        if (bus_wait && (io || write || force_memory_wait || !cycle_direct_read(address)))
            cycle.waits = std::max<unsigned>(cycle.waits, bus_wait(address, write, io));
    } else if (kind == cycle_kind::refresh)
        cycle.nominal = (rcr & 0x40) ? 3 : 2;
    else if (kind == cycle_kind::acknowledge) {
        cycle.nominal = 5;
        cycle.waits = owner == cycle_owner::cpu && instruction_interrupt == Z180_INT_IRQ0
                          ? (((dcntl >> 4) & 3) ? ((dcntl >> 4) & 3) + 3 : 2)
                          : 2;
        if constexpr (CPUTraits::z80) {
            // T4 follows the vector, and T5 where the push comes next (UM0080 p. 12).
            cycle.trailing = IM == 0 ? 1 : 2;
            cycle.nominal += cycle.trailing;
        }
    } else if (kind != cycle_kind::nmi)
        cycle.nominal = 1; // internal or release
    if constexpr (CPUTraits::z80) {
        // The refresh in T4 (UM0080 p. 8), and the wait that each port cycle has (p. 10).
        bool const opcode_cycle = kind == cycle_kind::fetch || kind == cycle_kind::halt || kind == cycle_kind::nmi;
        if (opcode_cycle)
            cycle.trailing = 1;
        if (opcode_cycle || io)
            ++cycle.nominal;
    }
    cycle_emit(0);
}

// Perform a memory transfer at its documented sample edge. The direct-page
// and mapped paths use the same byte and bus-drive rules (UM0050 pp. 19-23).
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_sample_memory() {
    auto const direct = cycle.kind != cycle_kind::write ? cycle_direct_read(cycle.address) : nullptr;
    if (direct)
        cycle.data = drive_direct_read(*direct);
    else if (cycle.kind == cycle_kind::write)
        write_memory(cycle.address, cycle.data);
    else
        cycle.data = read_memory(cycle.address);
}

// A Z80 has its refresh at the end of each opcode fetch, from the rise of T3,
// with I and the R of before the fetch on the bus (UM0080 pp. 8-9).
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::z80_refresh() {
    if constexpr (CPUTraits::z80)
        if (bus.refresh)
            bus.refresh(uint16_t(I << 8 | (R2 & 0x80) | ((R - 1) & 0x7f)));
}

// Perform the read/write callback at the bus data edge, not at instruction
// retirement.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_sample_data() {
    switch (cycle.kind) {
    case cycle_kind::input:
        cycle.data = is_internal_io_address(cycle.address) ? z180_readcontrol(cycle.address) : read_io(cycle.address);
        break;
    case cycle_kind::output:
        if (is_internal_io_address(cycle.address))
            z180_writecontrol(cycle.address, cycle.data);
        else
            write_io(cycle.address, cycle.data);
        break;
    case cycle_kind::acknowledge:
        if (instruction_interrupt == Z180_INT_IRQ0 && ack_vector < 0)
            ack_vector = bus.irq_ack ? bus.irq_ack() : 0xff;
        cycle.data = ack_vector < 0 ? 0 : uint8_t(ack_vector);
        break;
    default:
        cycle_sample_memory();
        break;
    }
    cycle_emit(4);
}

// Execute machine-cycle edges, sampling WAIT at T2/TW falling. Internal I/O
// retains strobes but ignores external wait insertion (UM0050 pp. 19, 27, 44).
// Each pin sample, strobe and data transfer has its own edge. Clocks without
// one pass in one step: a deadline inside a step comes at its exact half-PHI,
// and no reader needs a pin sample that a later wait clock replaces.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_run() {
    if (cycle.kind == cycle_kind::internal || cycle.kind == cycle_kind::release || cycle.kind == cycle_kind::refresh) {
        bool const pins = cycle.kind != cycle_kind::refresh;
        if (pins) {
            cycle_sample_dma_inputs();
            cycle_sample_requests(true);
        }
        cycle_advance(2 * cycle.nominal - 1);
        if (pins)
            cycle_sample_requests(false);
        cycle_emit(1);
        cycle_advance(1);
        cycle_emit(5);
        return;
    }
    // An opcode comes when T3 rises, other data when it falls.
    // UM0050 p72: TTP is not a bus boundary.
    bool const opcode_cycle = cycle.kind == cycle_kind::fetch || cycle.kind == cycle_kind::halt ||
                              cycle.kind == cycle_kind::nmi || cycle.kind == cycle_kind::acknowledge;
    unsigned data_edge = (opcode_cycle ? 1 : 2) + (cycle.ttp ? 2 : 0);
    unsigned const to_data = 2 * cycle.waits + 3 + data_edge;
    if (!cycle.edges && half_phi + to_data <= grant_end && half_phi + to_data < divider_deadline) {
        // Nothing can change a pin before the data edge.
        half_phi += to_data;
        if (!(instruction_fast && fast_irq_valid)) {
            cycle_sample_dma_inputs();
            sampled_bus_request = bus_released;
            cycle_sample_irq_edge();
        }
    } else {
        bool const early_edge = cycle.edges & (1 << 1 | 1 << 2);
        if (early_edge) {
            cycle_advance(1);
            cycle_emit(1); // T1 falls
            cycle_advance(1);
            cycle_sample_dma_inputs();
            cycle_emit(2); // T2 rises
            for (unsigned n = 0; cycle_observer && n != cycle.waits; ++n) {
                cycle_advance(1);
                if (n)
                    cycle_emit(3); // TW falls
                cycle_advance(1);
                cycle_sample_dma_inputs();
            }
        }
        // The last TW, or T2, rises.
        if (unsigned const rise = cycle_observer ? 0 : 2 * cycle.waits + (early_edge ? 0 : 2)) {
            cycle_advance(rise);
            cycle_sample_dma_inputs();
        }
        cycle_advance(1);
        if (cycle.waits)
            cycle_emit(3);
        cycle_sample_requests(false);
        if constexpr (CPUTraits::z80) {
            cycle_advance(1);
            --data_edge;
            if (!cycle.trailing)
                cycle_sample_requests(true);
        }
        if (data_edge)
            cycle_advance(data_edge);
    }
    cycle_sample_data();
    if (opcode_cycle)
        z80_refresh();
    cycle_advance(opcode_cycle ? 2 : 1);
    if (cycle.trailing) {
        cycle_sample_requests(true);
        cycle_advance(2 * cycle.trailing);
    }
    cycle_emit(5);
}

// Record the decoded family and opcode for the shared Ti timing table.
// Check whether the longest form of the instruction fits in the available time.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::cycle_decode(unsigned family_arg, unsigned opcode_arg) {
    family = family_arg;
    opcode = opcode_arg;
    // A device can add its own waits: cycle_device_access() checks again after those.
    if (instruction_whole && instruction_start + 2 * longest_clock_count(family_arg, opcode_arg) > whole_end)
        cycle_leave_whole();
}

template <typename CPUTraits>
inline bool Z180Core<CPUTraits>::cycle_admit_whole() {
    uint64_t const end = std::min(grant_end, refresh_deadline);
    whole_end = end - std::min<uint64_t>(end, 2 * 6 * memory_wait_states());
    return instruction_fast && !cycle_observer && !refresh_pending && !trace && run_soft_target == UINT64_MAX;
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_leave_whole() {
    if (!instruction_whole)
        return;
    instruction_whole = false;
    nominal = cycle_nominal_before(false);
    cycle_settle(nominal + memory_wait_states() * bus_number);
    cycle_record_whole();
}

template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_record_whole() {
    unsigned const fetches = family == Z180_TABLE_op ? 1 : 2;
    for (accesses = 0; accesses != bus_number; ++accesses)
        access[accesses].clocks = memory_clocks(accesses < fetches ? cycle_kind::fetch : cycle_kind::read);
}

// The Ti clocks of the cases that the table of cycle_prelude does not have.
// Zilog UM0050 Tables 51-52 specify the machine-cycle sequence.
template <typename CPUTraits>
unsigned Z180Core<CPUTraits>::cycle_prelude_slow(cycle_kind kind) const {
    if (trapping) {
        if (kind == cycle_kind::write && bus_number == (third_trap ? 5U : 2U))
            return third_trap ? 4 : 5;
        return 0;
    }
    return z180_prelude_rule(family, opcode, bus_number, kind == cycle_kind::write, !(omcr & 0x80));
}

template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_device_access(cycle_kind kind, uint32_t address, uint8_t data) {
    bool const port = kind == cycle_kind::input || kind == cycle_kind::output;
    nominal = cycle_nominal_before(true);
    cycle_settle(nominal + memory_wait_states() * bus_number);
    ++bus_number;
    cycle_begin(cycle_owner::cpu, kind, port ? address : MMU_REMAP_ADDR(address), data, false, true);
    cycle_run();
    cycle_finish_access(cycle.nominal, false);
    access[bus_number - 1].data = cycle.data;
    // The callback can change an input, the time grant or the mapping, and the
    // device can add waits. A Z80 port cycle is longer than a memory cycle.
    instruction_start = half_phi - 2 * (nominal + memory_wait_states() * bus_number);
    instruction_whole = cycle_admit_whole() && !(CPUTraits::z80 && port) &&
                        instruction_start + 2 * longest_clock_count(family, opcode) <= whole_end;
    if (!instruction_whole) {
        cycle_record_whole();
        access[bus_number - 1].clocks = cycle.nominal;
    }
    if (!instruction_fast && !port)
        cycle_resume_admission();
    return cycle.data;
}

// Perform the accesses that need a callback or individual clock edges.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_access_slow(cycle_kind kind, uint32_t address, uint8_t data) {
    if (instruction_whole)
        return cycle_device_access(kind, address, data);
    unsigned const pre = cycle_prelude(kind);
    if (!cycle_observer && instruction_fast && !trapping && !refresh_pending &&
        grant_has(2 * (pre + memory_clocks(kind) + memory_wait_states()))) {
        if (kind <= cycle_kind::write)
            return cycle_whole_access(kind, address, data, pre);
        if ((kind == cycle_kind::input || kind == cycle_kind::output) && !sampled_bus_request && !(rcr & 0x80))
            return cycle_whole_io(kind, address, data, pre);
    }
    for (unsigned n = 0; n < pre; ++n)
        cycle_transaction(cycle_kind::internal, 0, 0, family == Z180_TABLE_op && opcode == 0x10);
    ++bus_number;
    return cycle_transaction(kind, address, data);
}

// Advance internal instruction clocks while preserving arbitration boundaries.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_whole_internal(unsigned count, bool no_arbitration) {
    assert(count);
    // These Ti boundaries have identical sampled inputs and no requester.
    // The exact divider recurrence covers the span.
    if (!fast_irq_valid)
        cycle_sample_stable_inputs();
    cycle_clock_step(2 * count);
    nominal += count;
    boundary_allowed = !no_arbitration;
    dma_allowed = true;
    dma_start_pending = false;
    refresh_after_sleep = false;
}

// Use the shared phase engine for a memory access at a physical address.
// Its board wait callback is required even if a direct physical page exists.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_mapped_access(cycle_kind kind, uint32_t physical, uint8_t data) {
    cycle_begin(cycle_owner::cpu, kind, physical, data, false, true);
    cycle_run();
    cycle_finish_access(cycle.nominal, cycle.no_arbitration);
    cycle_record(cycle.data, cycle.nominal);
    if (!instruction_fast)
        cycle_resume_admission();
    return cycle.data;
}

// Restore pending arbitration before resuming an instruction access.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_resume_admission(bool interrupt) {
    // The pending cycle is finished. Check again whether
    // the rest of the instruction can run before the next event. Invalidate, but do
    // not take a new pin sample here: a late IRQ after T2 must wait for the
    // next real Ti/memory cycle, if this instruction has one at all.
    if (grant_has(2) && !cycle_observer && !trapping && (interrupt || instruction_interrupt < 0) &&
        boundary_allowed && !cycle_stop && nominal >= resume_nominal &&
        !bus_released && !sampled_bus_request && !bus_ack && !nmi_pending && !refresh_pending &&
        (!(dstat & 0xc0) || dma_idle()) && (std::min(timer_deadline, timer_limit) == UINT64_MAX || admit_timers())) {
        instruction_fast = true;
        fast_irq_valid = false;
    }
}

// Perform a port cycle of a fast instruction with the begin, edges and
// callbacks of cycle_transaction, without its arbitration layer.
// Fast execution has no DMA, refresh or BUSREQ requester at this boundary.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_whole_io(cycle_kind kind, uint32_t port, uint8_t data, unsigned pre) {
    if (pre)
        cycle_whole_internal(pre, family == Z180_TABLE_op && opcode == 0x10);
    ++bus_number;
    cycle_begin(cycle_owner::cpu, kind, port, data);
    cycle_run();
    cycle_finish_access(cycle.nominal, cycle.no_arbitration);
    cycle_record(cycle.data, cycle.nominal);
    return cycle.data;
}

// Perform one bus operation. address is logical for CPU memory (ports
// remain 16-bit); data is the outgoing byte and the return is the sampled byte.
// no_arbitration suppresses a bus hand-off where instruction timing requires it.
template <typename CPUTraits>
uint8_t Z180Core<CPUTraits>::cycle_transaction(cycle_kind kind, uint32_t address, uint8_t data, bool no_arbitration) {
    if (leaving) {
        nominal += kind == cycle_kind::internal;
        return 0;
    }
    if (nominal < resume_nominal) {
        // This cycle was complete before the stop.
        if (kind == cycle_kind::internal) {
            ++nominal;
            return 0;
        }
        nominal += access[accesses].clocks;
        return access[accesses++].data;
    }
    // The instruction's stable-input path has no DMA/refresh requester.
    // I/O or external input changes invalidate that condition. Arbitrate
    // explicitly for observed edges.
    if (!instruction_fast || cycle_observer || sampled_bus_request || refresh_pending)
        cycle_arbitrate();
    if (half_phi >= grant_end && !cycle_stop)
        cycle_suspend();
    if (cycle_stop) {
        leaving = true;
        resume_nominal = nominal;
        nominal += kind == cycle_kind::internal;
        return 0;
    }
    // Bus ownership or a scheduler callback may have ended at this boundary.
    // If the fast-path conditions hold again, run the complete access.
    if (kind <= cycle_kind::write && !trapping && !cycle_observer) {
        if (!instruction_fast) {
            cycle_resume_admission();
        }
        // Same routing as cycle_whole_access, which also needs the whole cycle.
        if (instruction_fast && !refresh_pending && grant_has(2 * (memory_clocks(kind) + memory_wait_states()))) {
            auto const page = kind != cycle_kind::write ? direct_logical[(address >> 12) & 15] : nullptr;
            if (page)
                return cycle_certified_read(kind, page + (address & 4095));
            return cycle_mapped_access(kind, MMU_REMAP_ADDR(address), data);
        }
    }
    uint32_t physical = address;
    if (kind == cycle_kind::fetch || kind == cycle_kind::operand || kind == cycle_kind::read ||
        kind == cycle_kind::write || kind == cycle_kind::nmi || kind == cycle_kind::halt)
        physical = MMU_REMAP_ADDR(address);
    cycle_begin(cycle_owner::cpu, kind, physical, data, no_arbitration);
    if (trapping && third_trap && kind == cycle_kind::read && bus_number == 5) {
        cycle.ttp = true;
        ++cycle.nominal;
    }
    cycle_run();
    cycle_finish_access(cycle.nominal, cycle.no_arbitration);
    if (kind != cycle_kind::internal)
        cycle_record(cycle.data, cycle.nominal);
    uint8_t const result = cycle.data;
    if (!instruction_fast && kind <= cycle_kind::write)
        cycle_resume_admission();
    return result;
}

// Account for internal clocks left after explicit bus cycles, then retire
// the instruction at its interrupt/arbitration boundary.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_finish_cpu(int nominal_arg) {
    if (leaving)
        return;
    if (nominal > unsigned(nominal_arg))
        z180_error("Z180 cycle table overrun before %04x: %u > %u", pc16, nominal, nominal_arg);
    if (!cycle_observer && !trapping && instruction_fast && !(rcr & 0x80) && nominal < unsigned(nominal_arg) &&
        grant_has(2 * (nominal_arg - nominal)))
        cycle_whole_internal(nominal_arg - nominal);
    while (nominal < unsigned(nominal_arg))
        cycle_transaction(cycle_kind::internal, 0, 0);
}

// Notify the board once for RETI (return from interrupt).
// A peripheral interrupt chain may release its in-service state.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_reti() {
    cycle_leave_whole();
    // Not again for an instruction that had its last access before a stop.
    if (leaving || nominal <= resume_nominal)
        return;
    if (bus.reti)
        bus.reti();
}

// Check whether DMA is enabled and requested without consuming the request edge.
// Zilog UM0050 pp. 95-109 distinguishes edge and level request modes.
template <typename CPUTraits>
inline bool Z180Core<CPUTraits>::cycle_dma_ready(unsigned ch) const { return dma_request(ch, sampled_dreq, dma_edge_sampled[ch]); }

template <typename CPUTraits>
inline bool Z180Core<CPUTraits>::dma_idle() const {
    if (!(dstat & 0xc0))
        return true;
    if (dma_channel != 0xff || dma_continue != 0xff)
        return false;
    // Fast spans neither arbitrate nor resample DREQ. They are safe while
    // no enabled channel requests on the last sample or on the present pins:
    // pins change only at a grant boundary, ASCI flags at serial deadlines or
    // through I/O cycles, and each of those ends the span.
    for (unsigned ch = 0; ch != 2; ++ch)
        if ((dstat & (0x40 << ch)) && (cycle_dma_ready(ch) || dma_request(ch, dreq, dma_edge_generation[ch])))
            return false;
    return true;
}

template <typename CPUTraits>
inline bool Z180Core<CPUTraits>::dma_request(unsigned ch, uint8_t lines, uint64_t edge) const {
    if (HALT == 2 || !(dstat & 1) || !(dstat & (0x40 << ch)))
        return false;
    unsigned route = 0;
    bool receive = false;
    if (!ch) {
        unsigned sm = (dmode >> 2) & 3, dm = (dmode >> 4) & 3;
        if (sm >= 2 && dm >= 2)
            return false;
        if (sm < 2 && dm < 2)
            return true;
        if (sm == 3) {
            route = (dma_sar0.d >> 16) & 3;
            receive = true;
        } else if (dm == 3)
            route = (dma_dar0.d >> 16) & 3;
    } else {
        route = (dma_iar1.d >> 16) & 7;
        receive = (dcntl & 2) != 0;
    }
    if (route == 1 || route == 2)
        return asci[route - 1].dma_request(receive);
    if (route)
        return false; // DS006002 p57: selectors 3-7 are reserved.
    return (dcntl & (4 << ch)) ? (edge != dma_edge_accepted[ch]) : bool(lines & (1 << ch));
}

// Latch a DMA byte transfer and its memory/I/O directions before taking
// bus ownership (UM0050 DMA modes, pp. 95-109).
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_dma_begin(unsigned ch) {
    dma_channel = ch;
    dma_stage = 0;
    if (!ch) {
        dma_source_mode = (dmode >> 2) & 3;
        dma_destination_mode = (dmode >> 4) & 3;
        dma_source = dma_sar0.d;
        dma_destination = dma_dar0.d;
        dma_source_io = dma_source_mode == 3;
        dma_destination_io = dma_destination_mode == 3;
    } else {
        bool receive = (dcntl & 2) != 0;
        dma_source = receive ? dma_iar1.d : dma_mar1.d;
        dma_destination = receive ? dma_mar1.d : dma_iar1.d;
        dma_source_io = receive;
        dma_destination_io = !receive;
        dma_source_mode = receive ? 3 : (dcntl & 1);
        dma_destination_mode = receive ? (dcntl & 1) : 3;
    }
    unsigned const req = ch;
    if (dcntl & (4 << req))
        dma_edge_accepted[req] = dma_edge_sampled[req];
}

// Execute DMA read/write phases and update addresses/count after the byte.
// BUSREQ or refresh may suspend a burst without ending it (UM0050 pp. 105, 113).
// dma_stage=0 reads one byte; stage=1 writes that retained byte. Only the
// write completion decrements the byte count. Address arithmetic wraps at
// 20 bits; crossing a 64-KiB boundary costs the carry clock (UM0050 pp. 104-105).
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_dma_run() {
    unsigned const ch = dma_channel;
    bool const writing = dma_stage != 0;
    bool const io = writing ? dma_destination_io : dma_source_io;
    uint32_t const address = writing ? dma_destination : dma_source;
    unsigned const mode = writing ? dma_destination_mode : dma_source_mode;
    cycle_begin(cycle_owner::dma,
                io ? (writing ? cycle_kind::output : cycle_kind::input)
                   : (writing ? cycle_kind::write : cycle_kind::read),
                io ? uint16_t(address) : address, dma_byte);
    if (mode < 2 && ((mode == 0 && (address & 0xffff) == 0xffff) || (mode == 1 && !(address & 0xffff)))) {
        cycle.trailing = 1;
        ++cycle.nominal;
    }
    cycle_run();
    if (!writing)
        dma_byte = cycle.data;
    uint32_t const next = mode < 2 ? (address + (mode ? -1 : 1)) & 0xfffff : address;
    if (!ch) {
        if (writing)
            dma_dar0.d = next;
        else
            dma_sar0.d = next;
    } else if (!io)
        dma_mar1.d = next;
    boundary_allowed = true;
    if (!writing) {
        dma_stage = 1;
        return;
    }
    // A programmed zero count means 65536 bytes: the first decrement wraps
    // to 65535, and only the final decrement disables the channel (p. 96).
    --dma_bcr[ch].w;
    if (!dma_bcr[ch].w) {
        dstat &= ~(0x40 << ch);
    }
    // Memory-to-memory cycle steal returns one MC to the CPU. I/O DMA
    // continues while the sampled level/next edge requests another byte
    // (UM0050 pp105-108); DMODE.MM applies only to memory-to-memory.
    if (dma_nmi) {
        dstat &= ~1;
        dma_nmi = false;
        // Preserve the CPU's interrupt sampling point across DMA. A newly
        // latched NMI resumes and completes the interrupted CPU instruction
        // (Zilog AN0066 pp. 6-6, 6-8).
    }
    bool const memory = dma_source_mode < 2 && dma_destination_mode < 2;
    dma_continue = (!memory || (dmode & 2)) && cycle_dma_ready(ch) ? ch : 0xff;
    dma_channel = 0xff;
    dma_allowed = false;
}

// Choose external grant, refresh, DMA or CPU at a legal bus boundary.
// A suspended burst retains priority over CPU execution (UM0050 pp. 281-282).
// The loop returns only when the CPU may own the next cycle. Each competing
// owner either uses clocks or releases its request. It must not execute a CPU
// access inside a DMA burst.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_arbitrate() {
    if (!boundary_allowed)
        return;
    // Each continue below follows work by another bus owner.
    for (;;) {
        // The board's events of this moment come before the next cycle.
        if (half_phi >= grant_end) {
            if (!cycle_executing)
                return;
            cycle_suspend();
        }
        if (cycle_stop)
            return;
        if (sampled_bus_request || bus_ack) {
            if (!bus_ack) {
                bus_ack = true;
                refresh_pending = false;
                if (busack_cb)
                    busack_cb(true);
            }
            if (!cycle_observer && bus_released && grant_has(2)) {
                // BUSREQ is constant until this scheduler grant ends. Compose
                // its complete one-PHI release cycles with the exact divider
                // recurrences; leave an odd final half-PHI to a single cycle.
                // No IRQ is accepted or refresh cycle issued while BUSACK is
                // asserted.
                cycle_sample_dma_inputs();
                sampled_bus_request = true;
                cycle_clock_step((grant_end - half_phi) & ~uint64_t(1));
            } else {
                cycle_begin(cycle_owner::cpu, cycle_kind::release, 0);
                cycle_run();
            }
            // UM0050 pp. 105, 113: BUSREQ suspends DMA.
            // Resume its grant after release. Clearing it here allows CPU
            // cycles inside a burst, including writes to the live DMA registers.
            if (!sampled_bus_request) {
                bus_ack = false;
                if (busack_cb)
                    busack_cb(false);
            }
            continue;
        }
        if (refresh_pending && (rcr & 0x80) && HALT != 2 && !refresh_after_sleep) {
            refresh_pending = false;
            cycle_begin(cycle_owner::refresh, cycle_kind::refresh, refresh_address);
            if (bus.refresh)
                bus.refresh(refresh_address);
            // Refresh takes the bus without consuming the suspended DMA
            // grant or the CPU breakpoint (UM0050 pp86-90,281-282).
            cycle_run();
            ++refresh_address;
            continue;
        }
        if (dma_channel != 0xff) {
            cycle_dma_run();
            continue;
        }
        if (dma_continue != 0xff) {
            unsigned const ch = dma_continue;
            dma_continue = 0xff;
            if (cycle_dma_ready(ch)) {
                cycle_dma_begin(ch);
                continue;
            }
        }
        if (dma_allowed) {
            if (cycle_dma_ready(0)) {
                cycle_dma_begin(0);
                continue;
            }
            if (cycle_dma_ready(1)) {
                cycle_dma_begin(1);
                continue;
            }
        }
        return;
    }
}

// Latch interrupt inputs at the documented final-cycle sampling edge,
// separately from DMA stopping on NMI (UM0050 pp. 73, 75, 81).
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_sample_interrupts() {
    // UM0050 pp73,75,81: falling edge before T3/T1 of the final MC.
    // Sampling each CPU MC and retaining the last sample implements that
    // rule without predicting whether a conditional instruction will stop.
    if (nmi_pending) {
        sampled_interrupt = Z180_INT_NMI;
        return;
    }
    // Priority encoder: lower-priority sources need not be evaluated once
    // a higher-priority asserted source fixes the result.
    unsigned const pins = (irq_state[0] ? 1 : 0) | (irq_state[1] ? 2 : 0) | (irq_state[2] ? 4 : 0);
    if (unsigned const enabled = pins & itc & 7) {
        sampled_interrupt = enabled & 1 ? Z180_INT_IRQ0 : enabled & 2 ? Z180_INT_IRQ1 : Z180_INT_IRQ2;
        return;
    }
    int irq = -1;
    bool const io = !(iocr & 0x20);
    if (io && (tcr & 0x50) == 0x50)
        irq = Z180_INT_PRT0;
    else if (io && (tcr & 0xa0) == 0xa0)
        irq = Z180_INT_PRT1;
    else if ((dstat & 0x44) == 4)
        irq = Z180_INT_DMA0;
    else if ((dstat & 0x88) == 8)
        irq = Z180_INT_DMA1;
    else if (io && csio.check_interrupt())
        irq = Z180_INT_CSIO;
    else if (io && asci[0].check_interrupt())
        irq = Z180_INT_ASCI0;
    else if (io && asci[1].check_interrupt())
        irq = Z180_INT_ASCI1;
    sampled_interrupt = irq;
}

// Resolve enabled interrupt sources in the Z180 priority order.
// Return a priority index, or -1 if no interrupt may start. EI defers acceptance
// through the following instruction. SLP can wake from a masked interrupt
// without taking its handler (UM0050 pp. 34-36, 68-69).
template <typename CPUTraits>
int Z180Core<CPUTraits>::cycle_choose_interrupt() {
    if (after_EI || interrupt_recovery)
        return -1;
    int const irq = sampled_interrupt;
    if (irq >= 0 && HALT == 2) {
        refresh_after_sleep = true;
        LEAVE_HALT();
    }
    return irq == Z180_INT_NMI || IFF1 ? irq : -1;
}

// Run one Ti of an interrupt sequence, using the fast path when it fits.
template <typename CPUTraits>
void Z180Core<CPUTraits>::cycle_interrupt_internal() {
    if (instruction_fast && !cycle_observer && grant_has(2) &&
        !(rcr & 0x80))
        cycle_whole_internal(1);
    else
        cycle_transaction(cycle_kind::internal, 0, 0);
}

// Perform acknowledge/vector and stack cycles for the selected interrupt.
// Zilog UM0050 Tables 51-52 distinguishes IM0, IM1, IM2 and NMI sequences.
template <typename CPUTraits>
int Z180Core<CPUTraits>::cycle_interrupt() {
    int const irq = instruction_interrupt;
    LEAVE_HALT();
    if constexpr (CPUTraits::z80)
        ++R;
    if (irq == Z180_INT_NMI) {
        if constexpr (!CPUTraits::z80) // A Z80 keeps IFF2 (UM0080 p. 18).
            IFF2 = IFF1;
        IFF1 = 0;
        dstat &= ~1;
        cycle_transaction(cycle_kind::nmi, pc16, 0);
        cycle_resume_admission(true);
        if constexpr (!CPUTraits::z80)
            cycle_interrupt_internal();
        cycle_interrupt_internal();
        PUSH(PC);
        pc16 = 0x66;
        return 11;
    }
    IFF1 = IFF2 = 0;
    uint8_t const vector = cycle_transaction(cycle_kind::acknowledge, pc16, 0);
    // The stack and vector cycles after the acknowledge are ordinary memory
    // cycles; IM0 executes its bus byte through the instruction path instead.
    if (irq != Z180_INT_IRQ0 || IM != 0)
        cycle_resume_admission(true);
    if (irq == Z180_INT_IRQ0 && IM == 0) {
        // UM0050 Table52 p279: subsequent operands are memory reads at PC,
        // PC+1; an inserted CALL stacks PC+2. Only the initial byte is ACK.
        if constexpr (!CPUTraits::z80)
            ++R;
        ++bus_number;
        int const nominal_arg = exec_op(vector);
        return nominal_arg + extra_cycles + 2;
    }
    if (irq == Z180_INT_IRQ0 && IM == 1) {
        PUSH(PC);
        pc16 = 0x38;
        return CPUTraits::z80 ? 13 : 11;
    }
    if constexpr (!CPUTraits::z80)
        cycle_interrupt_internal();
    unsigned const low = irq == Z180_INT_IRQ0 ? vector : ((il & 0xe0) + (irq - Z180_INT_IRQ1) * 2) & 0xff;
    PUSH(PC);
    RM16((I << 8) | low, &PC);
    return CPUTraits::z80 ? 19 : 18;
}

// Run one instruction, and the next ones as long as each fits before the next
// deadline with the same inputs. Between those only the interrupt decision can
// change, and the clocks need no value until a callback or the end of the span.
template <typename CPUTraits>
inline void Z180Core<CPUTraits>::execute_instructions() {
    unsigned const fetch = memory_clocks(cycle_kind::fetch), waits = memory_wait_states();
    instruction_whole = cycle_admit_whole() && half_phi + 2 * fetch <= whole_end;
    if (instruction_whole) {
        if (!fast_irq_valid)
            cycle_sample_stable_inputs();
        instruction_start = half_phi;
        boundary_allowed = dma_allowed = true;
        dma_start_pending = refresh_after_sleep = false;
    }
    for (;;) {
        unsigned const clocks = exec_op(ROP()) + extra_cycles;
        if (!instruction_whole) {
            if (nominal != clocks)
                cycle_finish_cpu(clocks);
            return;
        }
        instruction_start += 2 * (clocks + waits * bus_number);
        if (instruction_start + 2 * fetch > whole_end || (sampled_interrupt >= 0 && IFF1))
            break;
        bus_number = 0;
        extra_cycles = 0;
        start = *this;
    }
    instruction_whole = false;
    cycle_settle(0);
}

// Run instructions, low-power states and DMA within the supplied half-PHI
// budget; meet the board before crossing any external deadline.
// Each iteration retires an instruction, advances an idle/bus cycle, or leaves
// when the half-PHI budget is exhausted or the board stops the run.
template <typename CPUTraits>
void Z180Core<CPUTraits>::execute_machine_cycles() {
    while (half_phi < grant_end) {
        if (stopped())
            break;
        if (!cycle_executing) {
            // run_low_power() acts only in SLP; test that before the call.
            if (HALT == 2 && run_low_power())
                continue;
            if (!instruction_fast || cycle_observer || sampled_bus_request || refresh_pending)
                cycle_arbitrate();
            if (half_phi >= grant_end || cycle_stop)
                return;
            instruction_interrupt = cycle_choose_interrupt();
            if (instruction_interrupt == Z180_INT_NMI)
                nmi_pending = 0;
            if (instruction_interrupt < 0 && HALT) {
                if (HALT == 2) {
                    refresh_after_sleep = true;
                    cycle_begin(cycle_owner::cpu, cycle_kind::internal, 0);
                } else {
                    if constexpr (CPUTraits::z80)
                        ++R;
                    cycle_begin(cycle_owner::cpu, cycle_kind::halt, MMU_REMAP_ADDR(uint16_t(pc16 + 1)));
                }
                cycle_run();
                boundary_allowed = true;
                dma_allowed = HALT != 2;
                continue;
            }
            // An NMOS Z80 clears IFF2 before LD A,I or LD A,R copies it, if an interrupt
            // comes after that instruction (Zilog, Z80 Family Questions and Answers).
            if constexpr (CPUTraits::z80)
                if (instruction_interrupt == Z180_INT_IRQ0 && family == Z180_TABLE_ed && (opcode & 0xf7) == 0x57)
                    f8 &= ~PF;
            after_EI = 0;
            ack_vector = -1;
            if (instruction_interrupt < 0 && trace) {
                trace(get_state());
                // The hook can change divider and pin registers.
                instruction_fast = false;
            }
            // The CPU time budget ends at the next external pin or timer event.
            // An instruction that passes it meets the board there, before the
            // handler can perform a later access.
            if (instruction_fast && !cycle_observer) {
                // No callback or timed source has changed these inputs
                // since the previous fast instruction. Only the budget and
                // instruction-boundary interrupt decision are new.
                instruction_fast = instruction_interrupt < 0 && grant_has(2 * (memory_clocks(cycle_kind::fetch) + memory_wait_states()));
            } else {
                fast_irq_valid = false;
                instruction_fast = instruction_interrupt < 0 &&
                                   grant_has(2 * (memory_clocks(cycle_kind::fetch) + memory_wait_states())) &&
                                   !bus_released &&
                                   !nmi_pending && (!(dstat & 0xc0) || dma_idle()) &&
                                   (std::min(timer_deadline, timer_limit) == UINT64_MAX || admit_timers());
            }
            cycle_executing = true;
        }
        bus_number = nominal = accesses = 0;
        family = Z180_TABLE_op;
        opcode = 0;
        extra_cycles = 0;
        trapping = third_trap = false;
        start = *this;
        if (instruction_interrupt >= 0) {
            cycle_finish_cpu(cycle_interrupt());
        } else if (CPUTraits::z80 && z80_prefix) {
            nominal = 4;
            bus_number = 1;
            cycle_finish_cpu(exec_op(std::exchange(z80_prefix, 0)) + extra_cycles);
        } else {
            execute_instructions();
        }
        if (leaving) {
            leaving = false;
            static_cast<Z180Registers &>(*this) = start;
            return;
        }
        cycle_executing = false;
        resume_nominal = 0;
        interrupt_recovery = !CPUTraits::z80 && instruction_interrupt >= 0;
        if (cycle_observer)
            cycle_observer(half_phi, 0, 6, pc16, 0);
    }
}

// The board supplies scheduler deadlines; local serial timers shorten each grant.
template <typename CPUTraits>
Z180Core<CPUTraits>::Z180Core(Bus callbacks, uint32_t extal, Silicon revision)
    : bus(std::move(callbacks)), extal_hz(extal), silicon(revision) {
    // All CPUs share the flag tables. The first one makes them.
    [[maybe_unused]] static const bool initialized = (init_flags(), true);
    auto now = [this] { return time(); };
    for (auto &a : asci) {
        a.ext = silicon == Silicon::N;
        a.bind_time(now);
    }
    csio.bind_time(now);
    reset();
}

// Return the active PHI frequency in Hz, after CMR/CCR clock selection
// (UM0050 pp. 49-52). EXTAL is the external oscillator input frequency.
template <typename CPUTraits>
uint32_t Z180Core<CPUTraits>::clock_hz() const {
    if constexpr (CPUTraits::z80)
        return extal_hz; // A Z80 has no divider.
    return clock_multiplier_enabled() ? extal_hz * 2 : (ccr & 0x80) ? extal_hz : extal_hz / 2;
}
// Convert EXTAL clocks to half-PHI using CMR/CCR divisors.
template <typename CPUTraits>
uint64_t Z180Core<CPUTraits>::clocks_to_cycles(uint64_t clocks) const {
    if constexpr (CPUTraits::z80)
        return clocks * 2;
    return clock_multiplier_enabled() ? clocks * 4 : (ccr & 0x80) ? clocks * 2 : clocks;
}
// Convert half-PHI to an elapsed emulated duration.
template <typename CPUTraits>
Z180Time Z180Core<CPUTraits>::cycles_to_time(uint64_t n) const { return Z180Time::from_ticks(n, clocks_to_cycles(extal_hz)); }
// Return the complete half-PHI contained in duration t; round down so
// the caller cannot grant execution beyond its deadline.
template <typename CPUTraits>
uint64_t Z180Core<CPUTraits>::time_to_cycles(Z180Time t) const { return t.floor_ticks(clocks_to_cycles(extal_hz)); }
// Save time under the old divider before a register write changes clock rate.
template <typename CPUTraits>
void Z180Core<CPUTraits>::prepare_deferred_clock_change() {
    epoch_time = time();
    epoch_half = half_phi;
}
// Rebase the CPU time epoch and serial clocks, then tell the board to
// recompute waits that depend on PHI.
template <typename CPUTraits>
void Z180Core<CPUTraits>::notify_clock_changed() {
    board_edge_at = UINT64_MAX;
    epoch_rate = clock_hz() * 2;
    for (auto &a : asci)
        a.set_clock(clock_hz());
    csio.set_clock(clock_hz());
    if (bus.clock_changed)
        bus.clock_changed(clock_hz());
    if (executing)
        request_yield();
}
// Reset CPU execution and peripheral clocks together; board-retained latches
// and SRAM are owned by the board rather than this processor reset.
template <typename CPUTraits>
void Z180Core<CPUTraits>::reset() {
    Z180Time const now = epoch_rate.hz ? time() : Z180Time::zero;
    reset_core();
    power_mode = 0;
    wake_remaining = 0;
    epoch_time = now;
    epoch_half = 0;
    epoch_rate = extal_hz;
    cmr = ccr = 0;
    for (auto &a : asci)
        a.reset();
    csio.reset();
    notify_clock_changed();
}
// Run instructions in the grants of the board scheduler. Return when a grant is
// empty, the board asked for a yield or it called one of the stop functions.
template <typename CPUTraits>
void Z180Core<CPUTraits>::run() {
    assert(!executing);
    executing = true;
    yield_requested = false;
    while (!stopped() && !yield_requested && (pass_timer_limit() || refill_budget()))
        execute_machine_cycles();
    run_soft_target = timer_limit = UINT64_MAX;
    cycle_stop = false;
    executing = false;
}

// Meet the board scheduler at the current deadline and accept its next
// grant without recursively entering a suspended instruction handler.
template <typename CPUTraits>
bool Z180Core<CPUTraits>::refill_budget() {
    yield_requested = false;
    // Move the epoch by whole seconds, so time() needs no division. The
    // period is truncated within each second, so the time stays the same.
    if (half_phi - epoch_half >= epoch_rate.hz) {
        uint64_t const seconds = (half_phi - epoch_half) / epoch_rate.hz;
        epoch_time = epoch_time + Z180Time(int64_t(seconds));
        epoch_half += seconds * epoch_rate.hz;
    }
    // The board sets its edge again in each call.
    board_edge_at = UINT64_MAX;
    uint64_t limit = scheduler ? scheduler() : UINT64_MAX;
    if (limit <= half_phi) {
        yield_requested = true;
        grant_end = half_phi;
        return false;
    }
    // A future deadline includes the callback's input changes. A zero-length
    // interval above tells the scheduler to exit.
    yield_requested = false;
    auto next = std::min({asci[0].next_event(), asci[1].next_event(), csio.next_event()});
    if (!next.is_never()) {
        auto now = time();
        if (next <= now) {
            instruction_fast = false;
            for (auto &a : asci)
                a.dispatch(now);
            csio.dispatch(now);
            next = std::min({asci[0].next_event(), asci[1].next_event(), csio.next_event()});
        }
        if (!next.is_never())
            limit = std::min(limit, half_phi + (next - now).ceil_ticks(epoch_rate));
    }
    scheduler_limit = half_phi + std::min<uint64_t>(limit - half_phi, 0x3fffffff);
    timer_limit = UINT64_MAX;
    grant_end = std::min(scheduler_limit, board_edge_at);
    // The board functions that change a pin clear instruction_fast.
    if (instruction_fast)
        instruction_fast = admit_timers();
    return half_phi < grant_end;
}

// Arrange a board edge inside a granted interval so a batch need not
// return at every idle half-PHI.
template <typename CPUTraits>
bool Z180Core<CPUTraits>::schedule_board_edge(uint64_t half_deadline) {
    if (!executing || cycle_observer || power_mode ||
        !board_edge || half_deadline <= half_phi)
        return false;
    board_edge_at = half_deadline;
    grant_end = std::min(grant_end, half_deadline);
    return true;
}
// asserted is the logical active state, not voltage. NMI and an edge-sensitive
// DREQ remember a new assertion (UM0050 pp. 73, 101); INT0-2 are levels.
template <typename CPUTraits>
void Z180Core<CPUTraits>::set_input(Input input, bool asserted) {
    instruction_fast = false;
    switch (input) {
    case Input::INT0:
    case Input::INT1:
    case Input::INT2:
        irq_state[unsigned(input) - unsigned(Input::INT0)] = asserted;
        break;
    case Input::NMI:
        if (asserted && !nmi_state)
            nmi_pending = 1;
        nmi_state = asserted;
        break;
    case Input::DREQ0:
    case Input::DREQ1: {
        unsigned const ch = input == Input::DREQ1;
        uint8_t const line = 1 << ch;
        if (asserted && !(dreq & line))
            ++dma_edge_generation[ch];
        dreq = asserted ? dreq | line : dreq & ~line;
        break;
    }
    }
}
// Export the CPU registers.
template <typename CPUTraits>
typename Z180Core<CPUTraits>::State Z180Core<CPUTraits>::get_state() const {
    return {PC.w,
            SP.w,
            AF.w,
            BC.w,
            DE.w,
            HL.w,
            IX.w,
            IY.w,
            AF2.w,
            BC2.w,
            DE2.w,
            HL2.w,
            uint8_t((R & 0x7f) | (R2 & 0x80)),
            I,
            IM,
            IFF1,
            IFF2,
            HALT,
            cycles()};
}

template <typename CPUTraits>
typename Z180Core<CPUTraits>::DebugState Z180Core<CPUTraits>::debug_state() const {
    return {get_state(), mmu_cbar, mmu_cbr, mmu_bbr,
            dma_sar0.d, dma_dar0.d, dma_mar1.d, dma_iar1.d, dma_bcr[0].w, dma_bcr[1].w,
            dstat, dmode, dcntl, dreq, il, itc,
            {irq_state[0], irq_state[1], irq_state[2]}, nmi_state, nmi_pending, after_EI, tcr, iocr,
            {csio.check_interrupt(), asci[0].check_interrupt() != 0, asci[1].check_interrupt() != 0}};
}

// Import debugger registers and invalidate execution assumptions tied to the
// previous PC, interrupt state or address mapping.
template <typename CPUTraits>
void Z180Core<CPUTraits>::set_state(const State &s) {
    PC.w = s.pc;
    SP.w = s.sp;
    AF.w = s.af;
    BC.w = s.bc;
    DE.w = s.de;
    HL.w = s.hl;
    IX.w = s.ix;
    IY.w = s.iy;
    AF2.w = s.af2;
    BC2.w = s.bc2;
    DE2.w = s.de2;
    HL2.w = s.hl2;
    R = s.r & 0x7f;
    R2 = s.r & 0x80;
    I = s.i;
    IM = s.im;
    IFF1 = s.iff1;
    IFF2 = s.iff2;
    HALT = s.halt;
    z80_prefix = 0;
    instruction_fast = false;
    if (!executing) {
        // An unfinished instruction does not continue with other registers.
        cycle_executing = false;
        resume_nominal = 0;
    }
}

// Time in which the dividers do not run.
template <typename CPUTraits>
void Z180Core<CPUTraits>::low_power_step(uint64_t ticks) {
    half_phi += ticks;
    stopped_half_phi += ticks;
    timer_anchor += ticks;
    schedule_timers();
    schedule_refresh();
}

// K: 1992 Zilog data book pp374-377, STANDBY is 2^19 cycles; CCR3
// is reserved. N: UM0050 pp37-41,49 adds IDLE and quick recovery.
// While PHI is stopped, half_phi is elapsed scheduler time in half-PHI units;
// it must not clock FRC, refresh, PRT, serial or DMA.
// Apply silicon-specific SLEEP/standby clock stopping and wake-up timing;
// K silicon must not inherit N-only idle/quick-recovery behaviour.
template <typename CPUTraits>
bool Z180Core<CPUTraits>::run_low_power() {
    if (HALT != 2 || !(iocr & 0x20) || !(ccr & 0x48))
        return false;
    if (!power_mode) {
        power_mode = silicon == Silicon::K ? 2 : ((ccr >> 5) & 2) | ((ccr >> 3) & 1);
        wake_remaining = 0;
    }
    int source = -1;
    if (nmi_pending)
        source = Z180_INT_NMI;
    else if (irq_state[0] && (itc & 1))
        source = Z180_INT_IRQ0;
    else if (irq_state[1] && (itc & 2))
        source = Z180_INT_IRQ1;
    else if (irq_state[2] && (itc & 4))
        source = Z180_INT_IRQ2;
    bool const bus_wake = (ccr & 0x20) && bus_released;
    // K BUSREQ-only wake temporarily runs the released bus. On release it
    // re-enters STANDBY without executing the instruction following SLP (p375).
    if (power_mode == 4) {
        if (source >= 0) {
            power_mode = 0;
            sampled_interrupt = source;
            LEAVE_HALT();
            return false;
        }
        if (bus_released)
            return false;
        // Finish the already-started release cycle and drop BUSACK first.
        if (bus_ack) {
            cycle_arbitrate();
            if (bus_ack)
                return true;
        }
        power_mode = 2;
    }
    if (source < 0 && !bus_wake) {
        wake_remaining = 0; // Level-triggered recovery withdrawn: restart standby.
        low_power_step(grant_end - half_phi);
        return true;
    }
    if (!wake_remaining) {
        unsigned const clocks = power_mode == 1 ? 8 : power_mode == 2 ? 131072 : 64;
        wake_remaining = silicon == Silicon::K ? 2 * 524288 : 2 * clocks + 3;
    }
    unsigned const ticks = std::min<uint64_t>(grant_end - half_phi, wake_remaining);
    low_power_step(ticks);
    wake_remaining -= ticks;
    if (wake_remaining)
        return true;
    power_mode = silicon == Silicon::K && source < 0 && bus_wake ? 4 : 0;
    sampled_interrupt = source;
    sampled_bus_request = bus_released;
    refresh_pending = false;
    refresh_after_sleep = true;
    boundary_allowed = true;
    dma_allowed = false;
    if (power_mode != 4)
        LEAVE_HALT();
    return false;
}

template class Z180Core<Z180Traits>;
template class Z180Core<Z80Traits>;
