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
 *   The fast paths are emulator mechanisms, not extra processor registers. K/N
 *   revision differences use Zilog TN0053 and the Z8S180 data sheets cited at
 *   the affected operation.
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
    Z180_TABLE_ex // cycle counts for taken jr/jp/call and interrupt latency (rst opcodes)
};

// The processors that this core implements. The Z180 runs Z80 object code
// (UM0050 p. 28), so the two share the instructions and the bus engine. A Z80
// has no on-chip devices, and other clock counts.
struct Z180Traits {
    static constexpr bool z80 = false;
};
struct Z80Traits {
    static constexpr bool z80 = true;
};
// Processor state owned by one board.
template <typename CPUTraits>
class Z180Core : Z180Registers {
public:
    enum class Input { INT0, INT1, INT2, NMI, DREQ0, DREQ1 };

    // Board wiring copied into Z180.
    // Memory addresses are physical 20-bit values; port addresses are 16-bit.
    // Reads return the driven byte; writes receive that byte. refresh receives
    // the refresh address when RFSH becomes active. irq_ack returns the
    // interrupt bus value; reti signals return-from-interrupt. tend receives
    // channel 0/1 and asserted transfer-end state. clock_changed receives the
    // new PHI frequency in Hz. A board leaves out the optional ones it does not wire.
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

    // Debugger copy of programmer-visible state; the caller owns the copy.
    // PC is the next instruction address, SP the stack pointer, AF the
    // accumulator/flags pair, BC/DE/HL general pairs, IX/IY index registers.
    // Suffix 2 denotes the alternate register set. R counts refresh fetches;
    // I supplies the interrupt-vector high byte; IM is interrupt mode 0-2.
    // IFF1/2 hold interrupt enables. halt: 0 running, 1 HALT, 2 SLP.
    // tstates is elapsed whole PHI, not the number of retired instructions.
    // Register layout: UM0050 pp. 173-179.
    struct State {
        uint16_t pc, sp, af, bc, de, hl, ix, iy;
        uint16_t af2, bc2, de2, hl2;
        uint8_t r, i, im, iff1, iff2, halt;
        uint64_t tstates;
    };

    // Return the asserted BUSACK output; the board may own the bus only while true (UM0050 pp. 26-27).
    bool bus_acknowledged() const { return bus_ack; }
    // Convert phi whole processor clocks into an emulated duration at the current divider.
    Z180Time phi_time(unsigned phi) const { return cycles_to_time(phi * 2); }
    // IORQ edges, separate from the T3 data sample/write. A board may
    // acknowledge DREQ at select assertion before the data transfer ends.
    // Observe external port-select edges. Callback arguments are port, write flag,
    // outgoing byte, and asserted select. Data transfer is a separate later edge
    // (UM0050 pp. 17, 23).
    // Only ports with (port & mask) == match have the callback.
    void set_io_strobe(std::function<void(uint32_t, bool, uint8_t, bool)> callback, uint16_t mask = 0, uint16_t match = 0) {
        io_strobe = std::move(callback);
        strobe_mask = mask;
        strobe_match = match;
    }
    // Bind the board wait query: physical address/port, write flag and I/O flag
    // in; additional TW clocks out. The core combines these with DCNTL waits.
    void set_bus_wait(std::function<unsigned(uint32_t, bool, bool)> callback) { bus_wait = std::move(callback); }
    // Observe half-PHI time, encoded owner/kind, edge number, address and byte.
    // Edges 0-5 mark cycle start, T1 falling, T2 rising, wait end, data, and end;
    // edge 6 marks instruction retirement. Installing it disables skipped edges.
    void set_cycle_observer(std::function<void(uint64_t, uint8_t, uint8_t, uint32_t, uint8_t)> callback) {
        cycle_observer = std::move(callback);
    }
    // Observe asserted/deasserted BUSACK so the board can start or stop its bus transfer.
    void set_busack(std::function<void(bool)> callback) { busack_cb = std::move(callback); }
    // Register a physical page for direct reads and retain its data-bus drive
    // side effect; changing the page invalidates logical read caches.
    // page is a physical 64-KiB page number 0-15; data must remain valid while
    // registered. bus and valid receive the last driven byte and its validity.
    // The board promises reads need no callback; null data removes a page.
    void set_direct_read_page(unsigned page, uint8_t const *data, uint8_t &bus, bool *valid = nullptr) {
        direct_read[page] = data;
        direct_read_bus = &bus;
        direct_read_valid = valid ? valid : &direct_read_valid_default;
        instruction_fast = false;
        cycle_update_direct_reads();
    }

    // K and N select documented silicon revisions; N adds clock multiplier
    // and serial features. See Zilog TN0053.
    enum class Silicon { K, N };
    // Copy board callbacks, select the silicon revision, and reset the processor.
    // extal_hz is the external oscillator frequency, before the PHI divider.
    explicit Z180Core(Bus bus, uint32_t extal_hz = 36'000'000, Silicon silicon = Silicon::N);
    // Reset CPU and internal peripherals while preserving elapsed emulated time.
    // The board owns ROM, RAM and external latch reset (UM0050 pp. 25, 45-48).
    void reset();
    // Run in the grants of the scheduler, or without a scheduler until one of
    // the stop functions.
    void run();
    // End run() at the next instruction boundary. The scheduler must still
    // grant the time up to there.
    void stop_after_instruction() {
        run_soft_target = half_phi;
        instruction_fast = false;
    }
    // End run() after the present machine cycle, also inside an instruction:
    // the next run() continues that instruction. The scheduler must still
    // grant the time up to the end of the cycle.
    void stop_after_cycle() {
        stop_after_instruction();
        cycle_stop = true;
    }

    // Service due board events on the current CPU stack and return the next
    // absolute half-PHI deadline. At a boundary, a deadline at or before now
    // ends the run. Inside an active instruction, the callback must grant
    // later time; an exhausted grant is an error.
    // The callback must not execute this CPU recursively. A board without
    // timed events needs no scheduler.
    void set_scheduler(std::function<uint64_t()> callback) {
        scheduler = std::move(callback);
        if (!scheduler)
            board_edge_at = UINT64_MAX;
    }
    // Board callback for a scheduled edge, such as the copy controller's BUSREQ
    // or its release. An edge is valid only until the next scheduler call; the
    // board keeps its absolute deadline.
    void set_board_edge(std::function<void()> callback) { board_edge = std::move(callback); }
    // Call board_edge at an absolute half-PHI deadline inside this grant, with
    // or without BUSACK. Return false if this grant cannot schedule it; the
    // board must then retain and service the deadline itself.
    bool schedule_board_edge(uint64_t half_deadline);
    // Return whether this grant has a pending board edge.
    bool board_edge_scheduled() const { return board_edge_at != UINT64_MAX; }
    // Stop the current grant at the next safe return to the board scheduler.
    void request_yield() {
        yield_requested = true;
        if (executing)
            grant_end = half_phi;
    }
    // Return elapsed whole PHI; an unfinished half clock is rounded down.
    uint64_t cycles() const { return half_phi / 2; }
    // Return elapsed half-PHI for scheduling a board event between clock edges.
    uint64_t half_cycles() const { return half_phi; }
    // Half-PHI periods since the last rising PHI edge, for board logic registered on PHI.
    unsigned phi_phase() const { return phi_half(); }
    // In a bus callback: half-PHI periods since the T1 of this bus cycle, when
    // its address came on the bus.
    unsigned half_cycles_since_t1() const { return unsigned(half_phi - cycle.start); }
    // Return current PHI clocks per second after CMR/CCR division (UM0050 pp. 49-52).
    uint32_t clock_hz() const;
    // Set the logical asserted state of an interrupt or DMA-request pin.
    // NMI assertions are remembered until serviced; INT0-2 are level requests.
    void set_input(Input input, bool asserted);
    // Apply board BUSREQ state; ending the request cancels a pending board
    // edge (Zilog UM0050, BUSREQ/BUSACK).
    void bus_release_w(bool state) {
        instruction_fast = false;
        bus_released = state;
        if (!state)
            board_edge_at = UINT64_MAX;
        if (state && executing)
            request_yield();
    }
    // Assert BUSREQ from inside board_edge. The CPU samples it at its next
    // machine-cycle input sample, so this needs no scheduler return.
    void bus_request_edge() {
        instruction_fast = false;
        bus_released = true;
    }
    // Return true in either HALT or SLP; these states have different clock and wake rules.
    bool halted() const { return HALT != 0; }
    // Substitute timer output on the multiplexed A18/TOUT pin when selected
    // by TCR; the external board sees this pin rather than the MMU address bit.
    uint32_t a18_tout_address(uint32_t a) const {
        return (tcr & 0x0c) ? (a & ~uint32_t(0x40000)) | (uint32_t(tout_level) << 18) : a;
    }
    // Return a debugger register snapshot; it excludes peripherals and partial-cycle state.
    State get_state() const;
    // The registers and the on-chip devices for the debugger. A read of the
    // internal ports instead can clear a timer or serial interrupt request.
    // Register names: UM0050 pp. 55-115.
    struct DebugState {
        State registers;
        uint8_t cbar, cbr, bbr;                  // MMU: areas, common base, bank base
        uint32_t sar0, dar0, mar1, iar1;         // DMA source, destination, memory and I/O addresses
        uint16_t bcr0, bcr1;                     // DMA byte counts; 0 means 65536
        uint8_t dstat, dmode, dcntl, dreq;       // DMA controls and the DREQ0-1 inputs
        uint8_t il, itc;                         // interrupt vector low byte and control
        std::array<uint8_t, 3> irq;              // INT0-2 inputs
        uint8_t nmi, nmi_pending, after_ei;
        uint8_t tcr, iocr;                       // timer and I/O control
        std::array<bool, 3> serial_irq;          // requests of CSI/O, ASCI0 and ASCI1
    };
    DebugState debug_state() const;
    // Apply debugger registers. The tstates member is informational and does
    // not rewind the scheduler.
    void set_state(const State &state);
    // Translate logical address a through the cached MMU page map (UM0050 pp. 58-64).
    uint32_t physical_address(uint16_t a) const { return mmu[a >> 12] | (a & 4095); }
    // Read internal register number reg modulo 64, including hardware read side effects.
    uint8_t read_register(uint8_t reg) { return z180_internal_port_read(reg & 0x3f); }
    // Write internal register number reg modulo 64; value is the bus byte.
    // These calls bypass relocated port-address matching but retain register effects.
    void write_register(uint8_t reg, uint8_t value) { z180_internal_port_write(reg & 0x3f, value); }
    // Return the CPU-owned ASCI channel (ch low bit selects 0/1).
    Z180ASCI &serial(unsigned ch) {
        instruction_fast = false; // The caller can change an interrupt or DMA request.
        return asci[ch & 1];
    }
    // Optional synchronous debugger hook before instruction execution. The
    // snapshot is temporary; a hook must copy it to retain it.
    std::function<void(const State &)> trace;
    // Derive absolute CPU time from the current oscillator epoch and half-PHI
    // counter, preserving period rounding across execution chunks.
    Z180Time time() const { return epoch_time + Z180Time::from_ticks(half_phi - epoch_half, epoch_rate); }
    // Convert half-PHI to a duration at the current divider.
    Z180Time cycles_to_time(uint64_t n) const;
    // Return the complete half-PHI in duration t, rounded down.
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
    // Service the board and serial deadlines; return true only when another
    // positive half-PHI budget is available. Never recursively execute an instruction.
    bool refill_budget();
    Z180Time epoch_time;
    uint64_t epoch_half = 0;
    Z180Rate epoch_rate;
    Z180ASCI asci[2] = {Z180ASCI(0), Z180ASCI(1)};
    Z180CSIO csio;
    uint8_t cmr = 0, ccr = 0;
    int extra_cycles = 0;
    // Advance stopped-clock SLP or its wake delay. Return true if this call
    // consumed the interval without ordinary CPU execution (UM0050 pp. 37-41).
    bool run_low_power();
    void low_power_step(uint64_t ticks);
    uint8_t power_mode = 0;
    uint32_t wake_remaining = 0;
    // The N multiplier is valid only for 10-16 MHz EXTAL with CMR.X2 set
    // (Z8S180 data sheet DS006002, clock multiplier section).
    bool clock_multiplier_enabled() const {
        return silicon == Silicon::N && (cmr & 0x80) && extal_hz >= 10'000'000 && extal_hz <= 16'000'000;
    }
    // Convert oscillator clocks to half-PHI.
    uint64_t clocks_to_cycles(uint64_t n) const;
    // Record elapsed time at the old clock rate before changing its divider.
    void prepare_deferred_clock_change();
    // Rebase serial clocks and notify the board so its next deadline uses the new PHI rate.
    void notify_clock_changed();
    // Apply documented CPU/internal-register reset values (UM0050 pp. 45-48).
    void reset_core();
    // Read one physical 20-bit byte through the board callback; an unwired bus returns 0xff.
    uint8_t read_memory(uint32_t a) {
        return bus.memory_read ? bus.memory_read(a & 0xfffff) : 0xff;
    }
    // Route a translated CPU write to the board while retaining bus timing effects.
    // Write byte d at physical address a modulo 1 MiB if the board has a write callback.
    void write_memory(uint32_t a, uint8_t d) {
        if (bus.memory_write)
            bus.memory_write(a & 0xfffff, d);
    }
    // Read an external 16-bit port; return 0xff if the board has no read callback.
    uint8_t read_io(uint16_t a) {
        return bus.io_read ? bus.io_read(a) : 0xff;
    }
    // Write byte d to an external 16-bit port. Internal registers are decoded before this call.
    void write_io(uint16_t a, uint8_t d) {
        if (bus.io_write)
            bus.io_write(a, d);
    }
    // Notify the board of DMA terminal-count output transitions.
    void tend(unsigned ch, bool state) {
        if (bus.tend)
            bus.tend(ch, state);
    }
    // Return the internal register byte at offset port, including latches and flag clearing
    // (UM0050 pp. 293-302). The caller has already decoded the register window.
    uint8_t z180_internal_port_read(uint8_t port);
    void acknowledge_timer(unsigned ch, uint8_t reg);
    // Apply data to internal offset port with that register's reserved-bit and side-effect rules.
    void z180_internal_port_write(uint8_t port, uint8_t data);
    // Return DCNTL memory waits, 0-3 TW clocks (UM0050 p. 29).
    int memory_wait_states() const { return (dcntl & 0xc0) >> 6; }
    // Return DCNTL external port waits, 1-4 TW clocks (UM0050 p. 30).
    int io_wait_states() const { return ((dcntl & 0x30) >> 4) + 1; }
    // Test the relocated 64-byte window; only port bits 7:6 may vary (UM0050 pp. 42-43).
    bool is_internal_io_address(uint16_t port) const { return !CPUTraits::z80 && ((port ^ iocr) & 0xffc0) == 0; }
// These fragments declare private members, not independent classes. They
// split register state, bus continuations and instruction handlers by purpose.
#include "z180_state.hpp"
#include "z180cycles.hpp"
#include "z180_instructions.hpp"
};

using Z180 = Z180Core<Z180Traits>;
using Z80 = Z180Core<Z80Traits>;
extern template class Z180Core<Z180Traits>;
extern template class Z180Core<Z80Traits>;
