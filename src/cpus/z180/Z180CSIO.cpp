// license:BSD-3-Clause
// copyright-holders:Vas Crabb, Sandro Ronco, Miodrag Milanovic

/*
 *   Z8S180 clocked serial port. See Z180CSIO.hpp for sources and what is not
 *   emulated.
 */

#include "Z180CSIO.hpp"
// CNTR (UM0050 pp. 149-150). EF: byte complete. RE and TE: receiver and
// transmitter enable. SS: divider, or external clock if 7. Bit 3 reads as zero.
static constexpr uint8_t Z180_CNTR_EF = 0x80;
static constexpr uint8_t Z180_CNTR_RE = 0x20;
static constexpr uint8_t Z180_CNTR_TE = 0x10;
static constexpr uint8_t Z180_CNTR_SS = 0x07;

static constexpr uint8_t Z180_CNTR_MASK = 0xf7;

uint8_t Z180CSIO::cntr_r() {
    return cntr & Z180_CNTR_MASK;
}

uint8_t Z180CSIO::trdr_r() {
    cntr &= ~Z180_CNTR_EF;
    return trdr;
}

void Z180CSIO::cntr_w(uint8_t data) {
    if (io_stopped)
        data &= ~(Z180_CNTR_RE | Z180_CNTR_TE);
    // Only one of RE and TE may be set (UM0050 pp. 149, 152). Zilog doesn't say
    // what happens with both, so both stay set here.

    if (data & (Z180_CNTR_RE | Z180_CNTR_TE)) {
        // Start the clock if it is stopped.
        if (!(cntr & (Z180_CNTR_RE | Z180_CNTR_TE))) {
            if ((data & Z180_CNTR_SS) != 7)
                timer.adjust(Z180Time::from_hz(clock_rate));
            else
                timer.adjust(Z180Time::never);
        }
    } else {
        shift_cnt = 0;
        if (!cks_out) {
            cks_out = 1;
            if ((data & Z180_CNTR_SS) != 7)
                if (cks_cb)
                    cks_cb(1);
        }
        timer.adjust(Z180Time::never);
    }

    // TE and RE must be clear when the clock source changes (UM0050 p. 152), so
    // a change makes no clock edge here.

    cntr = (cntr & Z180_CNTR_EF) | (data & ~Z180_CNTR_EF & Z180_CNTR_MASK); // EF is read-only
}

void Z180CSIO::trdr_w(uint8_t data) {

    cntr &= ~Z180_CNTR_EF;
    trdr = data;
}

void Z180CSIO::clock_edge(uint8_t cks) {
    if (io_stopped)
        return;
    if (!cks) {
        if (cntr & Z180_CNTR_TE) {
            uint8_t const txs = z180_bit(trdr, shift_cnt);
            if (txs_out != txs) {
                txs_out = txs;
                if (txs_cb)
                    txs_cb(txs);
            }
        }
    } else {
        // RXS has no input here and stays high.
        if (cntr & Z180_CNTR_RE)
            trdr |= uint8_t(1) << shift_cnt;

        if (cntr & (Z180_CNTR_RE | Z180_CNTR_TE)) {
            shift_cnt = (shift_cnt + 1) & 7;
            if (!shift_cnt)
                cntr = Z180_CNTR_EF | (cntr & ~(Z180_CNTR_RE | Z180_CNTR_TE));
        }
    }
}

void Z180CSIO::reset() {
    io_stopped = false;
    cntr = 0x07;
    shift_cnt = 0;
    cks_out = 1;
    txs_out = 1; // Idle level.

    timer.adjust(Z180Time::never);

    if (cks_cb)
        cks_cb(cks_out);
    if (txs_cb)
        txs_cb(txs_out);
}

void Z180CSIO::internal_clock() {
    if ((cntr & Z180_CNTR_SS) != 7) {
        cks_out ^= 1;
        if (cks_cb)
            cks_cb(cks_out);
        clock_edge(cks_out);

        if (cntr & (Z180_CNTR_RE | Z180_CNTR_TE)) {
            // UM0050 Table 22: PHI / 20 to PHI / 1280.
            int const div = 20 << (cntr & Z180_CNTR_SS);
            timer.adjust(Z180Time::from_hz(clock_rate / div));
        }
    }
}

void Z180CSIO::set_iostop(bool stopped) {
    io_stopped = stopped;
    if (stopped) {
        cntr &= ~(Z180_CNTR_EF | Z180_CNTR_RE | Z180_CNTR_TE);
        cntr_w(cntr);
    }
}
