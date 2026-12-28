// license:BSD-3-Clause
// copyright-holders:Miodrag Milanovic

/*
 *   The two asynchronous serial ports inside the Zilog Z8S180.
 *   ASCI means asynchronous serial communication interface: a byte is sent
 *   as a start bit, data bits, optional parity and stop bits without a separate
 *   clock wire. A shift register holds the bits as they move onto or off a pin.
 *   The CPU's internal-port decoder calls the register methods. Its scheduler
 *   calls dispatch at emulated deadlines; pin callbacks report changed outputs.
 *
 *   RTS is request to send. A board can use it as a plain output pin.
 *   TXA/RXA are transmitted/received data, CKA is an optional external clock,
 *   CTS is clear-to-send and DCD is data-carrier-detect. Callbacks give
 *   voltage levels 0/1; CTS, DCD and RTS are active low. PHI is the CPU clock.
 *   Only the outputs are emulated. RXA stays idle, so no byte arrives and no
 *   receive error occurs. CTS and DCD stay active, and CKA has no clock.
 *   A baud clock measures serial bits, 1, 16 or 64 clocks for each bit.
 *
 *   Source: Zilog UM005004-0918 pp. 116-146 (ASCI).
 */

#include "Z180ASCI.hpp"
// Zilog UM0050 ASCI register map: CNTLA controls enables, RTS and framing.
/* 00 ASCI control register A ch 0 */
// CNTLA (pp. 125-129): RE/TE enable receive/transmit; RTS0 drives channel 0
// request-to-send. MPBR reads the received multiprocessor bit. MODE_DATA
// selects 8 versus 7 data bits, MODE_PARITY enables parity, MODE_STOPB selects
// two versus one stop bit. Channel 1 bit 4 (CKA1D) disables its external clock.
static constexpr uint8_t Z180_CNTLA_TE = 0x20;
static constexpr uint8_t Z180_CNTLA_RTS0 = 0x10;
static constexpr uint8_t Z180_CNTLA_MPBR_EFR = 0x08;
static constexpr uint8_t Z180_CNTLA_MODE_DATA = 0x04;
static constexpr uint8_t Z180_CNTLA_MODE_PARITY = 0x02;
static constexpr uint8_t Z180_CNTLA_MODE_STOPB = 0x01;

/* 01 ASCI control register A ch 1 */
static constexpr uint8_t Z180_CNTLA1_CKA1D = 0x10;

/* 02/03 ASCI control register B ch 0 */
// CNTLB (pp. 131-134): MPBT is the transmitted multiprocessor bit; MP selects
// that ninth-bit protocol. CTS_PS reads CTS and writes the /10 or /30 prescale.
// PEO chooses odd parity; DR chooses /64 versus /16 sampling; SS selects
// a power-of-two baud divisor, with 7 selecting an external clock.
static constexpr uint8_t Z180_CNTLB_MPBT = 0x80;
static constexpr uint8_t Z180_CNTLB_MP = 0x40;
static constexpr uint8_t Z180_CNTLB_CTS_PS = 0x20;
static constexpr uint8_t Z180_CNTLB_PEO = 0x10;
static constexpr uint8_t Z180_CNTLB_DR = 0x08;
static constexpr uint8_t Z180_CNTLB_SS = 0x07;

/* 04 ASCI status register 0 (all bits read-only except RIE and TIE) */
// STAT (pp. 135-139): RDRF means receive data ready; OVRN is overrun (a byte
// arrived without buffer space); PE is parity error; FE is a missing stop bit.
// RIE/TIE enable receive/transmit interrupts. DCD0 reports carrier state;
// TDRE means transmit holding register empty. Channel 1 bit 2 enables CTS gating.
static constexpr uint8_t Z180_STAT_RDRF = 0x80;
static constexpr uint8_t Z180_STAT_RIE = 0x08;
static constexpr uint8_t Z180_STAT_TDRE = 0x02;
static constexpr uint8_t Z180_STAT_TIE = 0x01;

/* 05 ASCI status register 1 (all bits read-only except RIE, CTS1E and TIE) */
static constexpr uint8_t Z180_STAT1_CTS1E = 0x04;

/* 12/13 (Z8S180/Z8L180) ASCI extension control register 0 (break detect is read-only) */
// ASEXT (pp. 122-124): DCD0/CTS0 disable their automatic gating; X1_BIT_CLK0
// selects one clock per bit; BRG0_MODE selects the programmable time constant.
// BRK_EN enables break control, BRK_DET records an all-low frame, BRK_SEND
// holds TXA low. Bit 7 selects receive interrupt behavior on enhanced silicon.
// Channel 1 lacks the DCD0/CTS0 fields, hence its 0x9f writable mask.
static constexpr uint8_t Z180_ASEXT_X1_BIT_CLK0 = 0x10;
static constexpr uint8_t Z180_ASEXT_BRG0_MODE = 0x08;
static constexpr uint8_t Z180_ASEXT_BRK_EN = 0x04;
static constexpr uint8_t Z180_ASEXT_BRK_DET = 0x02;
static constexpr uint8_t Z180_ASEXT_BRK_SEND = 0x01;

static constexpr uint8_t Z180_ASEXT0_MASK = 0xff;
static constexpr uint8_t Z180_ASEXT1_MASK = 0x9f;

// Recompute the bit period from PHI, prescale and time constant;
// external-clock mode has no scheduled deadline (UM0050 pp. 141-146).
void Z180ASCI::update_clock() {
    uint32_t brg_divisor;
    // Divide ratio
    uint32_t const divisor = (asci_ext & Z180_ASEXT_X1_BIT_CLK0) ? 1 : ((asci_cntlb & Z180_CNTLB_DR) ? 64 : 16);

    if ((asci_cntlb & Z180_CNTLB_SS) == Z180_CNTLB_SS) {
        // External clock
        brg_divisor = 0;
    } else {
        if (asci_ext & Z180_ASEXT_BRG0_MODE) {
            // UM0050 p144: BRG = PHI / (2 * (TC + 2)).
            brg_divisor = 2 * (uint32_t(asci_tc.w) + 2);
        } else {
            // Regular bitrate generator mode
            brg_divisor = 1 << (asci_cntlb & Z180_CNTLB_SS);
            brg_divisor *= ((asci_cntlb & Z180_CNTLB_CTS_PS) ? 30 : 10); // Prescale
        }
    }

    bit_rate = brg_divisor ? Z180Time::from_ticks(uint64_t(brg_divisor) * divisor, clock_rate) : Z180Time::never;
    transmit_timer.adjust(Z180Time::never);
}

// Return control A (UM0050 pp. 125-129).
uint8_t Z180ASCI::cntla_r() {
    return asci_cntla;
}

// Return control B with CTS replacing its write-only prescaler field (UM0050 pp. 131-134).
uint8_t Z180ASCI::cntlb_r() {
    return asci_cntlb & ~Z180_CNTLB_CTS_PS; // CTS stays active, which reads as zero
}

// Return status (UM0050 pp. 138-139).
uint8_t Z180ASCI::stat_r() {
    return asci_stat;
}

// Return the transmit holding byte without consuming it (UM0050 p. 121).
uint8_t Z180ASCI::tdr_r() {
    return asci_tdr;
}

// Return the receive byte and clear receive-ready (UM0050 pp. 118-120).
uint8_t Z180ASCI::rdr_r() {
    asci_stat &= ~Z180_STAT_RDRF;
    return asci_rdr;
}

// Return the extension-control byte (UM0050 pp. 122-124).
uint8_t Z180ASCI::asext_r() {
    return asci_ext;
}

// Return the low eight bits of the serial baud-rate time constant (UM0050 pp. 143-146).
uint8_t Z180ASCI::astcl_r() {
    return asci_tc.b.l;
}

// Return the high eight bits of the serial baud-rate time constant (UM0050 pp. 143-146).
uint8_t Z180ASCI::astch_r() {
    return asci_tc.b.h;
}

// Write enables, framing and RTS from data (UM0050 pp. 125-129).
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

// Write data as parity/multiprocessor and clock selection; recompute bit timing (UM0050 pp. 131-134).
void Z180ASCI::cntlb_w(uint8_t data) {
    asci_cntlb = data;
    update_clock();
}

// Queue byte data for transmission; the holding register becomes empty only when moved to the shifter (p. 121).
void Z180ASCI::tdr_w(uint8_t data) {
    asci_tdr = data;
    tdr_empty = false;
    update_tdre();

    if ((asci_cntla & Z180_CNTLA_TE) && !bit_rate.is_never() && !transmit_timer.enabled())
        transmit_timer.adjust(bit_rate, bit_rate);
}

// Write the receive register, which is possible only while no byte is ready (UM0050 pp. 119-120).
void Z180ASCI::rdr_w(uint8_t data) {
    if (asci_stat & Z180_STAT_RDRF)
        return;
    asci_rdr = data;
    asci_stat |= Z180_STAT_RDRF;
}

// Replace the time constant low byte with data and recalculate baud periods (UM0050 pp. 143-146).
void Z180ASCI::astcl_w(uint8_t data) {
    asci_tc.b.l = data;
    update_clock();
}

// Replace the time constant high byte with data and recalculate baud periods (UM0050 pp. 143-146).
void Z180ASCI::astch_w(uint8_t data) {
    asci_tc.b.h = data;
    update_clock();
}

// Set transmit-ready status from holding-buffer emptiness (UM0050 pp. 138-139).
void Z180ASCI::update_tdre() {
    if (tdr_empty)
        asci_stat |= Z180_STAT_TDRE;
    else
        asci_stat &= ~Z180_STAT_TDRE;
}

// Build the transmit shift register from start, data, parity/multiprocessor and stop bits (UM0050 pp. 130-133).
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

// Emit the next framed bit, or enter idle when no byte remains (UM0050 pp. 121, 140-141).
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
        // Stop bits are ones at the top of the frame. Once the last one has
        // shifted out, zero means the whole frame has left the pin.
        if (!tsr)
            tx_state = STATE_WAIT;
        break;
    case STATE_BREAK:
        output_txa(0);
        break;
    }
}

// Publish transmitted-data voltage txa_arg only when it changes.
void Z180ASCI::output_txa(int txa_arg) {
    if (txa != txa_arg) {
        txa = txa_arg;
        if (txa_handler)
            txa_handler(txa);
    }
}

// Publish request-to-send voltage rts_arg only when it changes.
void Z180ASCI::output_rts(int rts_arg) {
    if (rts != rts_arg) {
        rts = rts_arg;
        if (rts_handler)
            rts_handler(rts);
    }
}

// Apply register reset values and idle output levels, retaining callbacks (UM0050 pp. 118-130).
void Z180ASCI::reset() {
    io_stopped = false;
    asci_ext = 0;
    asci_tc.w = 0;

    output_txa(1);
    output_rts(1);

    tsr = 0;
    tdr_empty = true;
    tx_state = STATE_WAIT;

    // Preserve the documented indeterminate/control bits while disabling
    // reception and transmission. The control writes also recompute clocks.
    if (id == 0) {
        cntla_w(Z180_CNTLA_RTS0);
        cntlb_w((asci_cntlb & (Z180_CNTLB_MPBT | Z180_CNTLB_CTS_PS)) | 0x07);
    } else {
        cntla_w(Z180_CNTLA1_CKA1D);
        cntlb_w((asci_cntlb & Z180_CNTLB_MPBT) | 0x07);
    }
    asci_stat = Z180_STAT_TDRE;
}
// Change only interrupt enables and channel 1 CTS selection from data; preserve hardware status (pp. 135-139).
void Z180ASCI::stat_w(uint8_t data) {
    if (id == 0) {
        asci_stat = (asci_stat & ~(Z180_STAT_RIE | Z180_STAT_TIE)) | (data & (Z180_STAT_RIE | Z180_STAT_TIE));
    } else {
        asci_stat = (asci_stat & ~(Z180_STAT_RIE | Z180_STAT1_CTS1E | Z180_STAT_TIE)) |
                    (data & (Z180_STAT_RIE | Z180_STAT1_CTS1E | Z180_STAT_TIE));
    }
}
// Store the writable extension bits from data (UM0050 pp. 122-124).
void Z180ASCI::asext_w(uint8_t data) {
    asci_ext = data & (id ? Z180_ASEXT1_MASK : Z180_ASEXT0_MASK) & ~Z180_ASEXT_BRK_DET;
    if (asci_ext & Z180_ASEXT_BRK_EN)
        tx_state = (asci_ext & Z180_ASEXT_BRK_SEND) ? STATE_BREAK : STATE_WAIT;
    update_clock();
}

// Apply IOCR internal-I/O stop. stopped clears enables and received state (UM0050 pp. 120-129, 172).
void Z180ASCI::set_iostop(bool stopped) {
    if (io_stopped == stopped)
        return;
    io_stopped = stopped;
    if (stopped) {
        // UM0050 pp120-129: clear RE/TE, RDRF and errors; keep format,
        // interrupt enables and baud selection. This is not a device reset.
        cntla_w(asci_cntla & ~0x60);
        asci_stat &= ~Z180_STAT_RDRF;
        tdr_empty = true;
        update_tdre();
    }
}
