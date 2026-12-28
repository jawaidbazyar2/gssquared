// license:BSD-3-Clause
// copyright-holders:Miodrag Milanovic

/*
 *   Z8S180 asynchronous serial ports, ASCI (UM005004-0918 pp. 116-146).
 *
 *   Only the outputs TXA and RTS work. Nothing arrives on RXA, CTS and DCD are
 *   always active, and the external clock CKA doesn't run. Callbacks get the
 *   pin voltage, so RTS is active low; boards can also use it as a plain output
 *   pin.
 */

#pragma once
#include "Z180Types.hpp"
#include "Z180Time.hpp"
class Z180ASCI {
public:
    explicit Z180ASCI(unsigned channel) : id(channel) {}
    // Set reset values (UM0050 pp. 118-130). Callbacks stay.
    void reset();
    // IOCR bit IOSTP changed. Stopping the port clears the enables and the
    // received byte (UM0050 pp. 120-129, 172).
    void set_iostop(bool stopped);
    // PHI in Hz. Call again after every change.
    void set_clock(uint32_t hz) {
        clock_rate = hz;
        update_clock();
    }
    // Time of the next transmit event.
    Z180Time next_event() const { return io_stopped ? Z180Time::never : transmit_timer.deadline; }
    // Run one transmit event if due.
    void dispatch(Z180Time at) {
        if (!io_stopped && transmit_timer.deadline <= at) {
            transmit_timer.expire();
            transmit_edge();
        }
    }
    // time returns the CPU's time.
    void bind_time(std::function<Z180Time()> time) { transmit_timer.now = time; }
    std::function<void(bool)> txa_handler, rts_handler;
    bool io_stopped = false;
    // Registers (UM0050 pp. 118-146). CNTLB reads CTS in place of the prescaler
    // bit. Reading RDR clears receive ready; reading TDR changes nothing.
    uint8_t cntla_r();
    uint8_t cntlb_r();
    uint8_t stat_r();
    uint8_t tdr_r();
    uint8_t rdr_r();
    uint8_t asext_r();
    uint8_t astcl_r();
    uint8_t astch_r();
    void cntla_w(uint8_t data);
    void cntlb_w(uint8_t data);
    // Writes change only the interrupt enables and, on channel 1, the CTS
    // enable.
    void stat_w(uint8_t data);
    // TDR stays full until its byte moves to the shift register.
    void tdr_w(uint8_t data);
    // Software can write RDR only while it is empty (UM0050 pp. 119-120).
    void rdr_w(uint8_t data);
    void asext_w(uint8_t data);
    void astcl_w(uint8_t data);
    void astch_w(uint8_t data);

    // Interrupt request: TDR empty or byte ready, each with its own enable
    // (UM0050 p. 140). On the N revision, ASEXT bit 7 blocks the byte ready
    // request.
    [[gnu::always_inline]] int check_interrupt() const {
        bool const rx = (asci_stat & 0x80) && !(ext && (asci_ext & 0x80));
        return ((asci_stat & 3) == 3) || ((asci_stat & 8) && rx);
    }
    // DMA request: byte ready, or TDR empty (UM0050 p. 120).
    bool dma_request(bool receive) const { return (asci_stat & (receive ? 0x80 : 2)) != 0; }

private:
    template <typename> friend class Z180Core;
    // Calculate bit time from PHI, prescaler and time constant. never for the
    // external clock, which doesn't run (UM0050 pp. 141-146).
    void update_clock();
    // Call back only when the pin changes.
    void output_txa(int txa_arg);
    void output_rts(int rts_arg);
    enum SerialState { STATE_WAIT, STATE_DATA, STATE_BREAK };
    uint32_t clock_rate = 18'000'000;
    unsigned id;
    // True for N silicon (SL1919), which has more serial features than K
    // silicon (SL1960) (Zilog TN0053 pp. 1-3).
    bool ext = true;
    Z180Time bit_rate = Z180Time::never;
    Z180Timer transmit_timer;
    // Put the next bit on TXA, or stop the timer if no byte is left (UM0050 pp.
    // 121, 140-141).
    void transmit_edge();
    // Build a byte's frame in tsr: start, data, parity or multiprocessor, and
    // stop bits (UM0050 pp. 130-133).
    void prepare_tsr();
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
