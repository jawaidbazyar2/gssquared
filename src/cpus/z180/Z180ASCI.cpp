// license:BSD-3-Clause
// copyright-holders:Miodrag Milanovic

/*
 *   Z8S180 asynchronous serial ports. See Z180ASCI.hpp for sources and what is
 *   not emulated.
 */

#include "Z180ASCI.hpp"
// CNTLA (UM0050 pp. 125-129). TE: transmitter enable. MPBR: received
// multiprocessor bit. MODE_DATA: 8 data bits instead of 7. MODE_PARITY: parity
// bit. MODE_STOPB: 2 stop bits instead of 1. CKA1D: disables channel 1's
// external clock.
static constexpr uint8_t Z180_CNTLA_TE = 0x20;
static constexpr uint8_t Z180_CNTLA_RTS0 = 0x10;
static constexpr uint8_t Z180_CNTLA_MPBR_EFR = 0x08;
static constexpr uint8_t Z180_CNTLA_MODE_DATA = 0x04;
static constexpr uint8_t Z180_CNTLA_MODE_PARITY = 0x02;
static constexpr uint8_t Z180_CNTLA_MODE_STOPB = 0x01;

/* 01 ASCI control register A ch 1 */
static constexpr uint8_t Z180_CNTLA1_CKA1D = 0x10;

/* 02/03 ASCI control register B ch 0 */
// CNTLB (pp. 131-134). MPBT: multiprocessor bit to send if MP is set. CTS_PS:
// reads CTS, writes the prescaler (30 or 10). PEO: odd parity. DR: 64 clocks
// per bit instead of 16. SS: divide by 2^SS, or external clock if 7.
static constexpr uint8_t Z180_CNTLB_MPBT = 0x80;
static constexpr uint8_t Z180_CNTLB_MP = 0x40;
static constexpr uint8_t Z180_CNTLB_CTS_PS = 0x20;
static constexpr uint8_t Z180_CNTLB_PEO = 0x10;
static constexpr uint8_t Z180_CNTLB_DR = 0x08;
static constexpr uint8_t Z180_CNTLB_SS = 0x07;

/* 04 ASCI status register 0 (all bits read-only except RIE and TIE) */
// STAT (pp. 135-139). RDRF: byte ready. TDRE: TDR empty. RIE and TIE: enable
// their interrupts. CTS1E: CTS can stop channel 1's transmitter.
static constexpr uint8_t Z180_STAT_RDRF = 0x80;
static constexpr uint8_t Z180_STAT_RIE = 0x08;
static constexpr uint8_t Z180_STAT_TDRE = 0x02;
static constexpr uint8_t Z180_STAT_TIE = 0x01;

/* 05 ASCI status register 1 (all bits read-only except RIE, CTS1E and TIE) */
static constexpr uint8_t Z180_STAT1_CTS1E = 0x04;

/* 12/13 (Z8S180/Z8L180) ASCI extension control register 0 (break detect is read-only) */
// ASEXT (pp. 122-124). X1_BIT_CLK0: one clock per bit. BRG0_MODE: baud rate
// generator with time constant ASTC. BRK_EN: break functions enable. BRK_DET:
// break received. BRK_SEND: send break. Channel 1 has no DCD0 or CTS0 bit.
static constexpr uint8_t Z180_ASEXT_X1_BIT_CLK0 = 0x10;
static constexpr uint8_t Z180_ASEXT_BRG0_MODE = 0x08;
static constexpr uint8_t Z180_ASEXT_BRK_EN = 0x04;
static constexpr uint8_t Z180_ASEXT_BRK_DET = 0x02;
static constexpr uint8_t Z180_ASEXT_BRK_SEND = 0x01;

static constexpr uint8_t Z180_ASEXT0_MASK = 0xff;
static constexpr uint8_t Z180_ASEXT1_MASK = 0x9f;

void Z180ASCI::update_clock() {
    uint32_t brg_divisor;
    uint32_t const divisor = (asci_ext & Z180_ASEXT_X1_BIT_CLK0) ? 1 : ((asci_cntlb & Z180_CNTLB_DR) ? 64 : 16);

    if ((asci_cntlb & Z180_CNTLB_SS) == Z180_CNTLB_SS) {
        brg_divisor = 0;
    } else {
        if (asci_ext & Z180_ASEXT_BRG0_MODE) {
            // BRG = PHI / (2 * (TC + 2)), UM0050 p. 144.
            brg_divisor = 2 * (uint32_t(asci_tc.w) + 2);
        } else {
            brg_divisor = 1 << (asci_cntlb & Z180_CNTLB_SS);
            brg_divisor *= ((asci_cntlb & Z180_CNTLB_CTS_PS) ? 30 : 10); // Prescale
        }
    }

    bit_rate = brg_divisor ? Z180Time::from_ticks(uint64_t(brg_divisor) * divisor, clock_rate) : Z180Time::never;
    transmit_timer.adjust(Z180Time::never);
}

uint8_t Z180ASCI::cntla_r() {
    return asci_cntla;
}

uint8_t Z180ASCI::cntlb_r() {
    return asci_cntlb & ~Z180_CNTLB_CTS_PS; // CTS always active, reads as zero
}

uint8_t Z180ASCI::stat_r() {
    return asci_stat;
}

uint8_t Z180ASCI::tdr_r() {
    return asci_tdr;
}

uint8_t Z180ASCI::rdr_r() {
    asci_stat &= ~Z180_STAT_RDRF;
    return asci_rdr;
}

uint8_t Z180ASCI::asext_r() {
    return asci_ext;
}

uint8_t Z180ASCI::astcl_r() {
    return asci_tc.b.l;
}

uint8_t Z180ASCI::astch_r() {
    return asci_tc.b.h;
}

void Z180ASCI::cntla_w(uint8_t data) {
    if (io_stopped)
        data &= ~0x60;

    asci_cntla = data & ~Z180_CNTLA_MPBR_EFR;
    output_rts(z180_bit(data, 4)); // Z180_CNTLA_RTS0
    if (!(data & Z180_CNTLA_TE)) {
        tx_state = STATE_WAIT;
        transmit_timer.adjust(Z180Time::never);
        output_txa(1);
    } else if (!tdr_empty && !bit_rate.is_never() && !transmit_timer.enabled())
        transmit_timer.adjust(bit_rate, bit_rate);
}

void Z180ASCI::cntlb_w(uint8_t data) {
    asci_cntlb = data;
    update_clock();
}

void Z180ASCI::tdr_w(uint8_t data) {
    asci_tdr = data;
    tdr_empty = false;
    update_tdre();

    if ((asci_cntla & Z180_CNTLA_TE) && !bit_rate.is_never() && !transmit_timer.enabled())
        transmit_timer.adjust(bit_rate, bit_rate);
}

void Z180ASCI::rdr_w(uint8_t data) {
    if (asci_stat & Z180_STAT_RDRF)
        return;
    asci_rdr = data;
    asci_stat |= Z180_STAT_RDRF;
}

void Z180ASCI::astcl_w(uint8_t data) {
    asci_tc.b.l = data;
    update_clock();
}

void Z180ASCI::astch_w(uint8_t data) {
    asci_tc.b.h = data;
    update_clock();
}

void Z180ASCI::update_tdre() {
    if (tdr_empty)
        asci_stat |= Z180_STAT_TDRE;
    else
        asci_stat &= ~Z180_STAT_TDRE;
}

void Z180ASCI::prepare_tsr() {
    int bits = (asci_cntla & Z180_CNTLA_MODE_DATA) ? 8 : 7;

    tsr = (asci_cntla & Z180_CNTLA_MODE_STOPB) ? 3 : 1; // stop bit(s)

    if ((asci_cntlb & Z180_CNTLB_MP) || (asci_cntla & Z180_CNTLA_MODE_PARITY)) {
        tsr <<= 1;
        if (asci_cntlb & Z180_CNTLB_MP) {
            tsr |= (asci_cntlb & Z180_CNTLB_MPBT) ? 1 : 0;
        } else {
            uint8_t parity = 0;
            for (int i = 0; i < bits; i++)
                parity ^= z180_bit(asci_tdr, i);
            if (asci_cntlb & Z180_CNTLB_PEO)
                parity ^= 1; // odd parity
            tsr |= parity;
        }
    }
    tsr <<= bits;
    tsr |= asci_tdr & ((1U << bits) - 1); // UM0050 Table 17: 7 or 8 data bits
    tsr <<= 1;                            // start bit
    tdr_empty = true;                     // TDR -> TSR releases the buffer (UM0050 p121).
    update_tdre();
}

void Z180ASCI::transmit_edge() {
    if (io_stopped)
        return;
    if (!(asci_cntla & Z180_CNTLA_TE))
        return;
    switch (tx_state) {
    case STATE_WAIT:
        if (tdr_empty) {
            transmit_timer.adjust(Z180Time::never);
            return;
        }
        prepare_tsr();
        tx_state = STATE_DATA;
        [[fallthrough]];
    case STATE_DATA:
        output_txa(z180_bit(tsr, 0));
        tsr >>= 1;
        // Stop bits are ones at the top of the frame, so tsr is zero only once
        // the whole frame is out.
        if (!tsr)
            tx_state = STATE_WAIT;
        break;
    case STATE_BREAK:
        output_txa(0);
        break;
    }
}

void Z180ASCI::output_txa(int txa_arg) {
    if (txa != txa_arg) {
        txa = txa_arg;
        if (txa_handler)
            txa_handler(txa);
    }
}

void Z180ASCI::output_rts(int rts_arg) {
    if (rts != rts_arg) {
        rts = rts_arg;
        if (rts_handler)
            rts_handler(rts);
    }
}

void Z180ASCI::reset() {
    io_stopped = false;
    asci_ext = 0;
    asci_tc.w = 0;

    output_txa(1);
    output_rts(1);

    tsr = 0;
    tdr_empty = true;
    tx_state = STATE_WAIT;

    // Keep the bits that reset leaves undefined. These writes also set the
    // outputs and the bit clock.
    if (id == 0) {
        cntla_w(Z180_CNTLA_RTS0);
        cntlb_w((asci_cntlb & (Z180_CNTLB_MPBT | Z180_CNTLB_CTS_PS)) | 0x07);
    } else {
        cntla_w(Z180_CNTLA1_CKA1D);
        cntlb_w((asci_cntlb & Z180_CNTLB_MPBT) | 0x07);
    }
    asci_stat = Z180_STAT_TDRE;
}
void Z180ASCI::stat_w(uint8_t data) {
    if (id == 0) {
        asci_stat = (asci_stat & ~(Z180_STAT_RIE | Z180_STAT_TIE)) | (data & (Z180_STAT_RIE | Z180_STAT_TIE));
    } else {
        asci_stat = (asci_stat & ~(Z180_STAT_RIE | Z180_STAT1_CTS1E | Z180_STAT_TIE)) |
                    (data & (Z180_STAT_RIE | Z180_STAT1_CTS1E | Z180_STAT_TIE));
    }
}
void Z180ASCI::asext_w(uint8_t data) {
    asci_ext = data & (id ? Z180_ASEXT1_MASK : Z180_ASEXT0_MASK) & ~Z180_ASEXT_BRK_DET;
    if (asci_ext & Z180_ASEXT_BRK_EN)
        tx_state = (asci_ext & Z180_ASEXT_BRK_SEND) ? STATE_BREAK : STATE_WAIT;
    update_clock();
}

void Z180ASCI::set_iostop(bool stopped) {
    if (io_stopped == stopped)
        return;
    io_stopped = stopped;
    if (stopped) {
        // Clear RE, TE, RDRF and the errors (UM0050 pp. 120-129). Format,
        // interrupt enables and baud rate stay, unlike in a reset.
        cntla_w(asci_cntla & ~0x60);
        asci_stat &= ~Z180_STAT_RDRF;
        tdr_empty = true;
        update_tdre();
    }
}
