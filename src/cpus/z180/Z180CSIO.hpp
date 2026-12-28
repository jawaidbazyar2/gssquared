// license:BSD-3-Clause
// copyright-holders:Vas Crabb, Sandro Ronco, Miodrag Milanovic

/*
 *   Z8S180 clocked serial port, CSI/O (UM005004-0918 pp. 147-156; Table 22 for
 *   the divider, Figs. 59-62 for data edges).
 *
 *   Sends or receives one byte at a time. Only the internal clock and the
 *   outputs CKS and TXS work: no external clock, and data input RXS stays high.
 *   Callbacks get the pin voltage.
 */

#pragma once
#include "Z180Types.hpp"
#include "Z180Time.hpp"
class Z180CSIO {
public:
    // Set reset values. CKS and TXS go high (UM0050 pp. 148-150).
    void reset();
    // IOCR bit IOSTP changed. Stopping the port clears the enables and end flag
    // but keeps the data (UM0050 pp. 148-149).
    void set_iostop(bool stopped);
    // PHI in Hz, used from the next CKS edge.
    void set_clock(uint32_t hz) { clock_rate = hz; }
    // Time of the next CKS edge.
    Z180Time next_event() const { return io_stopped ? Z180Time::never : timer.deadline; }
    // Run one CKS edge if due.
    void dispatch(Z180Time at) {
        if (!io_stopped && timer.deadline <= at) {
            timer.expire();
            internal_clock();
        }
    }
    // time returns the CPU's time.
    void bind_time(std::function<Z180Time()> time) { timer.now = time; }
    std::function<void(bool)> cks_cb, txs_cb;
    bool io_stopped = false;
    // CNTR and TRDR (UM0050 pp. 149-152). Accessing TRDR clears the end flag,
    // reading CNTR doesn't. A transfer starts when TE or RE is set in CNTR, not
    // when TRDR is written.
    uint8_t cntr_r(), trdr_r();
    void cntr_w(uint8_t data), trdr_w(uint8_t data);
    // Interrupt request: end flag and its enable are both set (UM0050 p. 151).
    [[gnu::always_inline]] bool check_interrupt() const { return (cntr & 0xc0) == 0xc0; }

private:
    template <typename> friend class Z180Core;
    // Falling CKS edges send a bit, rising edges receive one. After eight bits,
    // the end flag is set and both enables are cleared (UM0050 pp. 153-156).
    void clock_edge(uint8_t cks), internal_clock();
    uint32_t clock_rate = 18'000'000;
    Z180Timer timer;
    uint8_t cntr = 0, trdr = 0, shift_cnt = 0;
    uint8_t cks_out = 1, txs_out = 1;
};
