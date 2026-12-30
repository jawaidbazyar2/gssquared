// license:BSD-3-Clause
// copyright-holders:Juergen Buchmueller

/*
 *   Zilog Z8S180 processor, and the Z80 from the same code. Boards supply
 *   memory, ports and pins as callbacks. A callback must not call run().
 *
 *   PHI is the processor clock. Times count half periods of PHI, because pins
 *   change on both edges. A bus cycle has clocks T1, T2 and T3, plus TW for
 *   each wait; Ti is a clock without bus access, M1 an instruction fetch. A
 *   signal is true when asserted, even if its pin is active low: BUSREQ is true
 *   while its pin is low.
 *
 *   On-chip devices: MMU maps 16-bit addresses to 20 bits. DMA has two
 *   channels, each with a request input DREQ. PRT is the two timers, FRC the
 *   counter that divides PHI. ASCI is the two asynchronous serial ports, CSI/O
 *   the clocked one.
 *
 *   Sources: Zilog UM005004-0918 (UM0050), printed pp. 15-30 for bus timing,
 *   pp. 55-64 for the MMU, pp. 65-115 for interrupts, refresh and DMA, pp.
 *   116-164 for serial ports and timers, and pp. 251-280 for instruction bus
 *   sequences: https://www.zilog.com/docs/z180/um0050.pdf. For the K and N
 *   silicon revisions, Zilog TN0053 and the Z8S180 data sheets, cited where
 *   used.
 */

#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <utility>
#include "Z180Types.hpp"
#include "Z180Time.hpp"
#include "Z180ASCI.hpp"
#include "Z180CSIO.hpp"
#include "z180dispatch.hxx"
enum {
    Z180_TABLE_op,
    Z180_TABLE_cb,
    Z180_TABLE_ed,
    Z180_TABLE_xy,
    Z180_TABLE_xycb,
    Z180_TABLE_ex // extra clocks of a taken jump, call or return, and of a repeat
};

// Two kinds of Z180Core. A Z180 runs Z80 machine code (UM0050 p. 28), so both
// share the instruction handlers and bus cycle code. A Z80 has no on-chip
// devices and different clock counts per instruction.
struct Z180Traits {
    static constexpr bool z80 = false;
};
struct Z80Traits {
    static constexpr bool z80 = true;
};
template <typename CPUTraits>
class Z180Core : Z180Registers {
public:
    enum class Input { INT0, INT1, INT2, NMI, DREQ0, DREQ1 };

    // Connections to the board. Memory addresses have 20 bits, port addresses
    // 16. Reads without a callback give $FF; callbacks with a default can stay
    // empty.
    // - refresh: RFSH becomes active, with the refresh address.
    // - irq_ack: returns the data bus byte when the CPU acknowledges INT0.
    // - reti: the CPU ran RETI, which tells a Zilog peripheral that its
    //   interrupt is done.
    // - tend: transfer-end output TEND of a DMA channel changed (channel,
    //   asserted).
    // - clock_changed: new PHI in Hz, after a reset or a write to CCR or CMR.
    struct Bus {
        std::function<uint8_t(uint32_t)> memory_read;
        std::function<void(uint32_t, uint8_t)> memory_write;
        std::function<uint8_t(uint16_t)> io_read;
        std::function<void(uint16_t, uint8_t)> io_write;
        std::function<void(uint16_t)> refresh = nullptr;
        std::function<uint32_t()> irq_ack = nullptr;
        std::function<void()> reti = nullptr;
        std::function<void(unsigned, bool)> tend = nullptr;
        std::function<void(uint32_t)> clock_changed = nullptr;
    };

    // CPU registers (UM0050 pp. 173-179). pc is the next instruction's address,
    // af2 to hl2 the alternate set. halt is 0 while running, 1 in HALT, 2 in
    // SLP. tstates is the time since the last reset in PHI periods.
    struct State {
        uint16_t pc, sp, af, bc, de, hl, ix, iy;
        uint16_t af2, bc2, de2, hl2;
        uint8_t r, i, im, iff1, iff2, halt;
        uint64_t tstates;
    };

    // BUSACK output. A board may drive the bus only while this is true (UM0050
    // pp. 26-27).
    bool bus_acknowledged() const { return bus_ack; }
    // Length of this many PHI periods at the current clock rate.
    Z180Time phi_time(unsigned phi) const { return cycles_to_time(phi * 2); }
    // Get both edges of IORQ for every port cycle with (port & mask) == match,
    // including internal registers (UM0050 pp. 16-17, 44). Arguments: port,
    // true for a write, the byte (for a read only in the second call), and true
    // if IORQ becomes active. That edge comes before the data transfer in T3,
    // so a device can act on its select first, for example to end its DREQ. A
    // second call comes right after the transfer.
    void set_io_strobe(std::function<void(uint32_t, bool, uint8_t, bool)> callback, uint16_t mask = 0, uint16_t match = 0) {
        io_strobe = std::move(callback);
        strobe_mask = mask;
        strobe_match = match;
    }
    // Return the wait clocks (TW) that the board needs for a memory or port
    // cycle. Arguments: address or port, true for a write, true for a port.
    // Each cycle gets this number or the waits programmed in DCNTL, whichever
    // is larger.
    void set_bus_wait(std::function<unsigned(uint32_t, bool, bool)> callback) { bus_wait = std::move(callback); }
    // Observe the edges of every bus cycle. Arguments: time in half PHI, kind
    // plus 16 times the owner (cycle_kind and cycle_owner in z180cycles.hpp),
    // edge, address and byte.
    // - Edges: 0 start, 1 T1 falls, 2 T2 rises, 3 a TW falls, 4 data transfer,
    //   5 end.
    // - Internal, release and refresh cycles only have edges 0, 1 and 5, where
    //   edge 1 is the fall of the last clock.
    // - Edge 6 is the end of an instruction, with the next pc as address.
    //
    // An observer turns the fast paths off. Results are the same.
    void set_cycle_observer(std::function<void(uint64_t, uint8_t, uint8_t, uint32_t, uint8_t)> callback) {
        cycle_observer = std::move(callback);
    }
    // Called with true when the board can use the bus, and false when the
    // processor takes it back.
    void set_busack(std::function<void(bool)> callback) { busack_cb = std::move(callback); }
    // Read physical 64 KiB page 0-15 from data instead of memory_read. Only for
    // memory where reads have no side effects. A read stores its byte in bus
    // and sets *valid: that is the board's copy of the data bus, for later
    // floating bus reads. This page only gets the DCNTL waits; set_bus_wait()
    // is not called for it. data must stay valid until the page changes; null
    // removes the page.
    void set_direct_read_page(unsigned page, uint8_t const *data, uint8_t &bus, bool *valid = nullptr) {
        direct_read[page] = data;
        direct_read_bus = &bus;
        direct_read_valid = valid ? valid : &direct_read_valid_default;
        instruction_fast = false;
        cycle_update_direct_reads();
    }

    // Silicon revision. N has the clock multiplier and more serial features
    // (Zilog TN0053).
    enum class Silicon { K, N };
    // extal_hz is the EXTAL pin frequency, before the divider that makes PHI.
    explicit Z180Core(Bus bus, uint32_t extal_hz = 36'000'000, Silicon silicon = Silicon::N);
    // RESET input (UM0050 pp. 25, 45-48). time() continues, but cycles()
    // restarts at zero.
    void reset();
    // Run until the scheduler gives no more time or a stop function ends the
    // run. Without a scheduler, only a stop function ends it.
    void run();
    // End run() once the current instruction is complete. When called from
    // trace(), that is the instruction trace() announced. Until then, the
    // scheduler must keep giving time.
    void stop_after_instruction() {
        run_soft_target = half_phi;
        instruction_fast = false;
    }
    // End run() after the current bus cycle, even inside an instruction; the
    // next run() continues it. Until then, the scheduler must keep giving time.
    void stop_after_cycle() {
        stop_after_instruction();
        cycle_stop = true;
    }

    // Handle due board events and return the time of the next one in half PHI
    // (half_cycles()). Time up to there is a grant: the processor runs it, then
    // calls the scheduler again. A time that is not later than now ends run()
    // between two instructions; inside an instruction it is an error and throws
    // std::runtime_error. Boards without timed events need no scheduler.
    void set_scheduler(std::function<uint64_t()> callback) {
        scheduler = std::move(callback);
        if (!scheduler)
            board_edge_at = UINT64_MAX;
    }
    // Callback for schedule_board_edge(): one input change at an exact time,
    // for example the start or end of BUSREQ.
    void set_board_edge(std::function<void()> callback) { board_edge = std::move(callback); }
    // Call the board_edge callback once at this time in half PHI, even while
    // BUSACK is active, so that the scheduler need not end the grant for it.
    // Edges still open at the next scheduler call are dropped and must be
    // scheduled again. Returns false if the core can't take the edge (time has
    // passed, no run() is active, an observer is set, or a low-power mode has
    // stopped PHI); the board must then make the change itself.
    bool schedule_board_edge(uint64_t half_deadline);
    bool board_edge_scheduled() const { return board_edge_at != UINT64_MAX; }
    // Give back the rest of the grant, for example because a callback changed
    // the time of the next event. Inside an instruction, the core calls the
    // scheduler before the next bus cycle. After the last cycle of an
    // instruction, run() ends.
    void request_yield() {
        yield_requested = true;
        if (executing)
            grant_end = half_phi;
    }
    // PHI periods since the last reset, rounded down, and half periods.
    uint64_t cycles() const { return half_phi / 2; }
    uint64_t half_cycles() const { return half_phi; }
    // 0 after a rising PHI edge, 1 after a falling one, for board logic clocked
    // by one of them.
    unsigned phi_phase() const { return phi_half(); }
    // For bus callbacks: half PHI since T1 of this bus cycle, when its address
    // appeared on the bus.
    unsigned half_cycles_since_t1() const { return unsigned(half_phi - cycle.start); }
    // Current PHI in Hz. CCR and CMR select its ratio to EXTAL (UM0050 pp.
    // 49-52).
    uint32_t clock_hz() const;
    // Set an input. NMI and an edge-programmed DREQ remember each new assertion
    // (UM0050 pp. 73, 101). INT0-2 and a level DREQ count only while asserted.
    void set_input(Input input, bool asserted);
    // BUSREQ input. Releasing it also cancels an edge from
    // schedule_board_edge().
    void bus_release_w(bool state) {
        instruction_fast = false;
        bus_released = state;
        if (!state)
            board_edge_at = UINT64_MAX;
        if (state && executing)
            request_yield();
    }
    // BUSREQ from the board_edge callback. Unlike bus_release_w(), this doesn't
    // end the grant, because the CPU samples BUSREQ in its next bus cycle
    // anyway.
    void bus_request_edge() {
        instruction_fast = false;
        bus_released = true;
    }
    // True in HALT and SLP; State::halt tells which.
    bool halted() const { return HALT != 0; }
    // Address with bit 18 as on the A18 pin, which TCR can switch from the
    // address bit to the timer 1 output (UM0050 p. 164).
    uint32_t a18_tout_address(uint32_t a) const {
        return (tcr & 0x0c) ? (a & ~uint32_t(0x40000)) | (uint32_t(tout_level) << 18) : a;
    }
    // CPU registers without on-chip devices. If stop_after_cycle() stopped
    // inside an instruction, these are the values from before it.
    State get_state() const;
    // CPU registers and on-chip devices for a debugger. Has no side effects,
    // while reading the internal ports can clear a timer or serial interrupt
    // request. Register names: UM0050 pp. 55-115.
    struct DebugState {
        State registers;
        uint8_t cbar, cbr, bbr;                  // MMU: areas, common base, bank base
        uint32_t sar0, dar0, mar1, iar1;         // DMA source, destination, memory and I/O addresses
        uint16_t bcr0, bcr1;                     // DMA byte counts; 0 means 65536
        uint8_t dstat, dmode, dcntl, dreq;       // DMA controls and DREQ0-1 inputs
        uint8_t il, itc;                         // interrupt vector low byte and control
        std::array<uint8_t, 3> irq;              // INT0-2 inputs
        uint8_t nmi, nmi_pending, after_ei;
        uint8_t tcr, iocr;                       // timer and I/O control
        std::array<bool, 3> serial_irq;          // requests of CSI/O, ASCI0 and ASCI1
    };
    DebugState debug_state() const;
    // Set the CPU registers. An instruction interrupted by a stop is not
    // continued. tstates is ignored: time doesn't change.
    void set_state(const State &state);
    // 20-bit address from the MMU (UM0050 pp. 58-64), without the timer output
    // on A18.
    uint32_t physical_address(uint16_t a) const { return mmu[a >> 12] | (a & 4095); }
    // Access internal register reg (0-63), wherever IOCR maps the registers.
    // Has the same effects as a port access: a read can clear a flag, for
    // example.
    uint8_t read_register(uint8_t reg) { return z180_internal_port_read(reg & 0x3f); }
    void write_register(uint8_t reg, uint8_t value) { z180_internal_port_write(reg & 0x3f, value); }
    Z180ASCI &serial(unsigned ch) {
        instruction_fast = false; // callers may change an interrupt or DMA request
        return asci[ch & 1];
    }
    // Called before each instruction. State is only valid during the call.
    std::function<void(const State &)> trace;
    // Time since the core was created. Counts half PHI from the last clock rate
    // change, so rounding doesn't depend on how the time was split into runs.
    Z180Time time() const { return epoch_time + Z180Time::from_ticks(half_phi - epoch_half, epoch_rate); }
    // Length of n half PHI at the current clock rate.
    Z180Time cycles_to_time(uint64_t n) const;
    // Completed half PHI in t. Rounds down, so that a limit made from it is
    // never after t.
    uint64_t time_to_cycles(Z180Time t) const;

private:
    Bus bus;
    uint32_t extal_hz;
    Silicon silicon;
    bool executing = false, yield_requested = false;
    std::function<uint64_t()> scheduler;
    uint64_t run_soft_target = UINT64_MAX;
    uint64_t scheduler_limit = 0, board_edge_at = UINT64_MAX;
    std::function<void()> board_edge;
    // Call the scheduler, handle due serial events, and set the end of the next
    // grant. Returns false if there is no time left to run.
    bool refill_budget();
    Z180Time epoch_time;
    uint64_t epoch_half = 0;
    Z180Rate epoch_rate;
    Z180ASCI asci[2] = {Z180ASCI(0), Z180ASCI(1)};
    Z180CSIO csio;
    uint8_t cmr = 0, ccr = 0;
    int extra_cycles = 0;
    // Let time pass while SLP has stopped PHI, and during the delay before PHI
    // restarts (UM0050 pp. 37-41). Returns false if PHI is running and the CPU
    // can do bus cycles.
    bool run_low_power();
    void low_power_step(uint64_t ticks);
    // 0 none, 1 IDLE, 2 STANDBY, 3 STANDBY with quick recovery, 4 a K revision
    // that gave the bus away and is still in STANDBY.
    uint8_t power_mode = 0;
    uint32_t wake_remaining = 0;
    // Clock multiplier needs an N revision, X2 set in CMR and 10 to 16 MHz at
    // EXTAL (Z8S180 data sheet DS006002, clock multiplier section).
    bool clock_multiplier_enabled() const {
        return silicon == Silicon::N && (cmr & 0x80) && extal_hz >= 10'000'000 && extal_hz <= 16'000'000;
    }
    // Convert EXTAL clocks to half PHI.
    uint64_t clocks_to_cycles(uint64_t n) const;
    // Count elapsed time at the old rate before the clock rate changes.
    void prepare_deferred_clock_change();
    // Pass the new PHI to the serial ports and the board.
    void notify_clock_changed();
    // Reset values: UM0050 pp. 45-48.
    void reset_core();
    uint8_t read_memory(uint32_t a) {
        return bus.memory_read ? bus.memory_read(a & 0xfffff) : 0xff;
    }
    void write_memory(uint32_t a, uint8_t d) {
        if (bus.memory_write)
            bus.memory_write(a & 0xfffff, d);
    }
    uint8_t read_io(uint16_t a) {
        return bus.io_read ? bus.io_read(a) : 0xff;
    }
    void write_io(uint16_t a, uint8_t d) {
        if (bus.io_write)
            bus.io_write(a, d);
    }
    void tend(unsigned ch, bool state) {
        if (bus.tend)
            bus.tend(ch, state);
    }
    // port is the register number 0-63 (UM0050 pp. 293-302). A read can latch a
    // value or clear a flag. A write changes only writable bits.
    uint8_t z180_internal_port_read(uint8_t port);
    void acknowledge_timer(unsigned ch, uint8_t reg);
    void z180_internal_port_write(uint8_t port, uint8_t data);
    // Waits programmed in DCNTL: 0-3 TW for memory, 1-4 TW for ports (UM0050
    // pp. 29-30).
    int memory_wait_states() const { return (dcntl & 0xc0) >> 6; }
    int io_wait_states() const { return ((dcntl & 0x30) >> 4) + 1; }
    // Internal registers take 64 ports. Port bits 7:6 must match IOCR, bits
    // 15:8 must be zero (UM0050 pp. 42-43).
    bool is_internal_io_address(uint16_t port) const { return !CPUTraits::z80 && ((port ^ iocr) & 0xffc0) == 0; }
// Remaining private members: registers, bus cycles and instructions.
#include "z180_state.hpp"
#include "z180cycles.hpp"
#include "z180_instructions.hpp"
};

using Z180 = Z180Core<Z180Traits>;
using Z80 = Z180Core<Z80Traits>;
extern template class Z180Core<Z180Traits>;
extern template class Z180Core<Z80Traits>;
