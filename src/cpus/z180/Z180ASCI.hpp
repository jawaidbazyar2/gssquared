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

#pragma once
#include "Z180Types.hpp"
#include "Z180Time.hpp"
// One asynchronous channel with its own bit clocks, holding/shift registers
// and interrupt state (Zilog UM0050, ASCI chapter).
class Z180ASCI {
public:
    // Construct channel 0 or 1 owned by Z180.
    explicit Z180ASCI(unsigned channel) : id(channel) {}
    // Apply register reset values and idle output levels, retaining callbacks (UM0050 pp. 118-130).
    void reset();
    // Apply IOCR internal-I/O stop. stopped clears enables and received state (UM0050 pp. 120-129, 172).
    void set_iostop(bool stopped);
    // Set PHI frequency hz and recompute deadlines after a CPU divider change.
    void set_clock(uint32_t hz) {
        clock_rate = hz;
        update_clock();
    }
    // Return the next serial deadline, or never while I/O clocks are stopped.
    Z180Time next_event() const { return io_stopped ? Z180Time::never : transmit_timer.deadline; }
    // Process a due transmit event at emulated instant at; the CPU calls
    // again if more events remain due.
    void dispatch(Z180Time at) {
        if (!io_stopped && transmit_timer.deadline <= at) {
            transmit_timer.expire();
            transmit_edge();
        }
    }
    // Attach the CPU time reader of the timer; it must outlive the channel.
    void bind_time(std::function<Z180Time()> time) { transmit_timer.now = time; }
    // Synchronous output-voltage callbacks; the board connects them.
    std::function<void(bool)> txa_handler, rts_handler;
    bool io_stopped = false;
    // Return control A (UM0050 pp. 125-129).
    uint8_t cntla_r();
    // Return control B with CTS replacing its write-only prescaler field (UM0050 pp. 131-134).
    uint8_t cntlb_r();
    // Return status (UM0050 pp. 138-139).
    uint8_t stat_r();
    // Return the transmit holding byte without consuming it (UM0050 p. 121).
    uint8_t tdr_r();
    // Return the receive byte and clear receive-ready (UM0050 pp. 118-120).
    uint8_t rdr_r();
    // Return the extension-control byte (UM0050 pp. 122-124).
    uint8_t asext_r();
    // Return the low eight bits of the serial baud-rate time constant (UM0050 pp. 143-146).
    uint8_t astcl_r();
    // Return the high eight bits of the serial baud-rate time constant (UM0050 pp. 143-146).
    uint8_t astch_r();
    // Write enables, framing and RTS from data (UM0050 pp. 125-129).
    void cntla_w(uint8_t data);
    // Write data as parity/multiprocessor and clock selection; recompute bit timing (UM0050 pp. 131-134).
    void cntlb_w(uint8_t data);
    // Change only interrupt enables and channel 1 CTS selection from data; preserve hardware status (pp. 135-139).
    void stat_w(uint8_t data);
    // Queue byte data for transmission; the holding register becomes empty only when moved to the shifter (p. 121).
    void tdr_w(uint8_t data);
    // Write the receive register, which is possible only while no byte is ready (UM0050 pp. 119-120).
    void rdr_w(uint8_t data);
    // Store the writable extension bits from data (UM0050 pp. 122-124).
    void asext_w(uint8_t data);
    // Replace the time constant low byte with data and recalculate baud periods (UM0050 pp. 143-146).
    void astcl_w(uint8_t data);
    // Replace the time constant high byte with data and recalculate baud periods (UM0050 pp. 143-146).
    void astch_w(uint8_t data);

    // Return nonzero if an enabled transmit/receive condition requests a CPU interrupt (UM0050 p. 140).
    [[gnu::always_inline]] int check_interrupt() const {
        bool const rx = (asci_stat & 0x80) && !(ext && (asci_ext & 0x80));
        return ((asci_stat & 3) == 3) || ((asci_stat & 8) && rx);
    }
    // Return receive-ready when receive is true, otherwise transmit-ready; no byte is consumed (UM0050 p. 120).
    bool dma_request(bool receive) const { return (asci_stat & (receive ? 0x80 : 2)) != 0; }

private:
    template <typename> friend class Z180Core;
    // Recompute the bit period from PHI, prescale and time constant;
    // external-clock mode has no scheduled deadline (UM0050 pp. 141-146).
    void update_clock();
    // Publish transmitted-data voltage txa_arg only when it changes.
    void output_txa(int txa_arg);
    // Publish request-to-send voltage rts_arg only when it changes.
    void output_rts(int rts_arg);
    // Transmitter states: WAIT waits for a byte; DATA shifts a frame; BREAK
    // holds the output low. These are not register encodings.
    enum SerialState { STATE_WAIT, STATE_DATA, STATE_BREAK };
    uint32_t clock_rate = 18'000'000;
    unsigned id;
    // Enable the later N-revision (SL1919) serial features.
    // K-revision (SL1960) silicon lacks them (Zilog TN0053 pp. 1-3).
    bool ext = true;
    Z180Time bit_rate = Z180Time::never;
    Z180Timer transmit_timer;
    // Emit the next framed bit, or enter idle when no byte remains (UM0050 pp. 121, 140-141).
    void transmit_edge();
    // Build the transmit shift register from start, data, parity/multiprocessor and stop bits (UM0050 pp. 130-133).
    void prepare_tsr();
    // Set transmit-ready status from holding-buffer emptiness (UM0050 pp. 138-139).
    void update_tdre();

    uint8_t asci_cntla{}; // ASCI control register A
    uint8_t asci_cntlb{}; // ASCI control register B
    uint8_t asci_stat{};  // ASCI status register
    uint8_t asci_tdr{};   // ASCI transmit data register
    uint8_t asci_rdr{};   // ASCI receive data register
    uint8_t asci_ext{};   // ASCI extension control register
    Z180Word asci_tc{};   // ASCI time constant

    bool tdr_empty = true;
    uint16_t tsr{};
    uint8_t txa{};
    uint8_t rts{};
    uint8_t tx_state{};
};
