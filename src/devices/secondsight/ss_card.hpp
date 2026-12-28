/*
 *   Second Sight is a video card with its own Z8S180 processor and memory.
 *   The U7 Lattice chip watches Apple bus accesses. It captures video writes
 *   and asks the U17 copy controller to put them in the card's static RAM
 *   (SRAM). Other accesses become events: requests for the firmware to handle.
 *   The Oak OTI-087X Video Graphics Array (VGA) controller turns video
 *   memory written by the firmware into pixels.
 *
 *   This file joins those parts. The machine's memory mapper calls observe(); the
 *   card runs its processor and video clocks up to each Apple access. Reads
 *   can return the byte held in the U3 Apple data-out latch. A latch holds a
 *   value until its next load. A pending event can hold RDY (Ready) low to
 *   make the Apple wait before finishing another access.
 *
 *   Mega II is the IIgs chip providing the Apple II memory and expansion bus.
 *   Host ticks count the Apple 14.31818 MHz clock, about 70 ns per tick.
 *   A slow Apple bus cycle normally takes fourteen ticks. PHI is the Z180
 *   processor clock. A T-state is one PHI period; a half-PHI is the interval
 *   between successive rising and falling edges. PH0 is the Apple bus clock.
 *   ACK acknowledges a captured host event. RUN permits another event;
 *   STALL holds the Apple access until the acknowledgement has settled.
 *   BUSREQ asks the Z180 to give up its bus; BUSACK says it has done so. DMA
 *   (direct memory access) copies bytes without executing a CPU instruction.
 *   DREQ is a request input to one of the Z180's two DMA channels.
 *
 *   IRQ is an interrupt request. The card runs behind the Apple, so the
 *   Apple gets a card-to-Apple IRQ edge late, by TIME_STEP at most.
 *   RTS is the serial request-to-send output, wired here to select ROM
 *   (read-only memory).
 *   EPROM is the erasable read-only chip containing the firmware. EEPROM
 *   is electrically erasable memory holding the video configuration.
 *
 *   The application owns SSCard. The card has no time of its own: it runs up to
 *   each Apple access in observe(), and advance() keeps it near the Apple's
 *   clock between accesses.
 *   Sources: Second Sight manual, card operation; Jawaid
 *   Bazyar's ROM_BEEF.asm (Reset, ClearScreen and host-command routines), at
 *   https://github.com/jawaidbazyar2/secondsight . Zilog UM005004-0918 pp. 16-30
 *   and 95-113 describe processor bus ownership and DMA. Board grant lengths
 *   below are scheduling choices; those Zilog pages do not specify card delays.
 *   Board analysis: https://github.com/Webifi/second-sight-reference,
 *   docs/07-glue-logic.md, docs/05-z180.md and docs/04-capture-logic.md;
 *   chip equations: data/lattice/Lattice_original-BE8C.ldf.
 */

#pragma once

#include <array>
#include <functional>
#include <memory>
#include "ss_capture.hpp"
#include "cpus/z180/Z180.hpp"
#include "oti087.hpp"

// Owns the physical card chips and their shared bus schedule.
class SSCard {
public:
    // Board EPROM and SRAM are each 128 KiB; address decode mirrors them.
    static constexpr size_t ROM_SIZE = 0x20000;
    static constexpr size_t SRAM_SIZE = 0x20000;

    // Copy ROM_SIZE bytes from rom; ticks_per_second is the host clock rate.
    // lattice_map selects the U7 Lattice chip equations used for capture.
    // int0_pullup adds the /INT0 pull-up that the stock board lacks.
    explicit SSCard(const uint8_t *rom, uint64_t ticks_per_second, SSCapture::LatticeMap lattice_map = SSCapture::LatticeMap::BE8C,
                    bool int0_pullup = false);
    // Reset at an absolute host tick; power_on also clears RAM and card latches.
    void reset(uint64_t ticks, bool power_on = false);
    // Install a ROM_SIZE-byte image, capture map and INT0 pull-up at ticks as a power cycle.
    void change_hardware(uint64_t ticks, const uint8_t *image, SSCapture::LatticeMap lattice_map, bool int0_pullup);
    // Observe one Apple access; update read data and return extra RDY wait ticks.
    uint64_t observe(slot_bus_transfer_t &transfer);
    // A debugger read of $C0B0-$C0BF gets the U3 Apple data-out latch at host
    // time ticks. It is not a bus cycle: no event, no copy and no RDY hold.
    void inspect(slot_bus_transfer_t &transfer, uint64_t ticks);
    // Run the card through the last slot bus cycle that ends at or before this
    // absolute host tick, for a caller that reads its state.
    void catch_up(uint64_t ticks);
    // Called after each cycle of the Apple's clock, when the card has observed
    // every access before ticks.
    void advance(uint64_t ticks);
    // CPU bus callbacks: physical 20-bit byte addresses, with device side effects.
    uint8_t memory_read(uint32_t address);
    // The byte that memory_read returns, for the debugger: no latch and no bus
    // byte changes.
    uint8_t peek_memory(uint32_t address);
    // Drive data and store through the same physical address decoder as reads.
    void memory_write(uint32_t address, uint8_t data);
    // Read a Z180 I/O port, including board acknowledgement and status effects.
    uint8_t io_read(uint16_t port);
    // Write a byte to a Z180 I/O port; board ports decode their low address byte.
    void io_write(uint16_t port, uint8_t data);

    // The chips, for the debugger, the display and the tests.
    const SSCapture &capture_state() const { return capture; }
    Z180 &processor() { return *cpu; }
    OTI087 &video() { return vga; }
    // The card RAM, indexed by physical SRAM byte.
    const std::array<uint8_t, SRAM_SIZE> &sram_data() const { return sram; }
    // The byte in the U3 Apple data-out latch, for Apple reads of $C0B0-$C0BF.
    uint8_t output_latch() const { return host_output; }
    // Interrupt acknowledge data: use all ones until any device drives the bus.
    uint8_t interrupt_bus_byte() const { return bus_valid ? bus_data : 0xff; }
    // Whether the retained card bus byte has a known driver since power-on.
    bool data_bus_driven() const { return bus_valid; }
    // U12 RGB timing logic combines the electrical sync pins in negative
    // logic: either low pulls XSYNC low (second-sight-reference
    // docs/07-glue-logic.md, "U12: AppleColor RGB timing").
    int composite_sync() { return vga.hsync_r() & vga.vsync_r(); }
    // Diagnostic totals: copied bytes, firmware events, held accesses, held ticks.
    uint64_t copies = 0, events = 0, stalls = 0, stall_ticks = 0;
    // True asserts the card interrupt on the Apple CPU.
    std::function<void(bool)> irq_handler;
    // The card holds the Apple's access at this PH0 fall with RDY. The other
    // motherboard devices continue through it.
    std::function<void(uint64_t)> held_progress;

private:
    // 36 MHz board oscillator; Z8S180 reset divides EXTAL by two.
    static constexpr uint32_t EXTAL_HZ = 36'000'000;
    // U17 copy controller (undumped 18CV8), modeled using the copy timing
    // budget (second-sight-reference docs/07-glue-logic.md, "Copy timing
    // budget"): BUSREQ at the first PHI edge after CATCH, /WR at the first
    // PHI edge after BUSACK, then two PHI of /WR, the shortest registered
    // pulse meeting the SRAM's 60 ns at 18 MHz.
    static constexpr unsigned COPY_WRITE_PHI = 2;
    // U15 Z180 memory decoder (undumped) has no read/write input: three waits,
    // the least common count meeting the Oak's worst-case write at 18 MHz
    // (second-sight-reference docs/05-z180.md, "External waits and
    // worst-case margins").
    static constexpr unsigned FORCED_MEMORY_WAITS = 3;
    std::array<uint8_t, ROM_SIZE> rom{};
    std::array<uint8_t, SRAM_SIZE> sram{};
    SSCapture capture;
    // Schematic: the /INT0 net joins only Z180 pin 10 and Oak CINT (pin 90),
    // with no pull-up, so on a stock card CINT never reaches INT0.
    bool int0_pullup;
    OTI087 vga;
    std::unique_ptr<Z180> cpu;
    // The time between two calls of advance() that run the card: 256 bus cycles
    // of 14 host ticks, about 250 microseconds.
    static constexpr uint64_t TIME_STEP = 256 * 14;
    uint64_t step_ticks = 0;
    // What the card runs to: the PH0 fall of the Apple's access, or a stop.
    enum class Step : uint8_t { none, fall, stop };
    Step next_step = Step::none;
    Z180Time next_time;
    // The Apple access that the card takes now, null without one. Its present
    // bus cycle ends at fall. held: RDY was low at an earlier fall. rise_due:
    // the chip did not get the PH0 rise of this cycle, at rise_time, yet.
    slot_bus_transfer_t *access = nullptr;
    uint64_t fall = 0;
    bool held = false, rise_due = false;
    Z180Time rise_time;
    uint64_t schedule();
    void run();
    void run_through(uint64_t ticks);
    void expect_fall(uint64_t ticks);
    bool rom_overlay = true, vga_half = false, linear = false, rgb = false, apple_irq = false;
    uint8_t bus_data = 0xff, host_output = 0;
    bool bus_valid = false;
    // The Apple 14.31818 MHz clock.
    Z180Rate ticks_per_second;
    uint64_t next_transfer_tick = 0;
    bool bus_request = false, ax_selected = false, ack_selected = false;
    uint8_t ax_nibble = 0;
    // U5/U6 address latches with the bank bit, loaded by every rising CATCH.
    uint32_t copy_address = 0;
    // The U17 copy controller remembers one CATCH edge; copy_deadline is its
    // next registered edge.
    enum class CopyPhase : uint8_t { idle, synchronize, busack, write_start, write_end };
    CopyPhase copy_phase = CopyPhase::idle;
    bool copy_pending = false;
    // copy_cpu_edge is the copy controller edge the CPU calls back at
    // (BUSREQ or its release).
    Z180Time copy_deadline = Z180Time::never, copy_cpu_edge, host_epoch;
    bool copy_in_cpu_edge = false;
    // Retained slot pins and feedback state, including ACK edges between
    // PH0 transitions. The chip's equation listing is second-sight-reference
    // data/lattice/Lattice_original-BE8C.ldf, lines 424-445.
    slot_bus_transfer_t phase_transfer;
    ss_capture_result_t phase_decode;
    bool phase_high = false;
    Z180Time ready_since;
    void phase(bool high, Z180Time timestamp);
    void transfer_rise();
    [[gnu::always_inline]] inline void transfer_fall();
    [[gnu::always_inline]] inline void service_card_deadlines(Z180Time now);
    [[gnu::always_inline]] inline Z180Time limit_card_deadline(Z180Time end);
    // Half-PHI edges per second: twice the PHI rate.
    Z180Rate edge_rate{EXTAL_HZ};
    // Periods at this rate: one execution tick, one PHI and the copy /WR. Each
    // copy uses them several times; converting each time costs divisions.
    Z180Time tick_period, phi_period, copy_write_period;
    void update_periods();
    // PHI waits of an Oak access at this rate.
    unsigned oak_wait = 0, oak_cached_write_wait = 0;
    double event_seconds = -1;
    Z180Time event_time;
    uint64_t transfer_epoch_tick = UINT64_MAX;
    Z180Time transfer_epoch_time;

    // Absolute board time = host reset epoch + elapsed processor time.
    Z180Time card_time() const { return host_epoch + cpu->time(); }
    // Same time in seconds for the video model, whose deadlines use doubles.
    double cpu_time() const { return card_time().as_seconds(); }
    // Publish stable ROM/SRAM read pages to the CPU after overlay/address changes.
    // Pages selecting a device retain callbacks so their side effects are not skipped.
    void update_direct_reads();
    // Run the U17 copy controller edges due at or before now: BUSREQ, the
    // SRAM write from the live latches, then the release. Every pin edge
    // checks, so keep the idle test inline.
    void advance_copy(Z180Time now) {
        if (copy_deadline <= now)
            run_copy_edges(now);
    }
    void run_copy_edges(Z180Time now);
    // Record one rising CATCH at when; the U5/U6 address latches already hold
    // its address.
    // now is the current card time, which the PHI edge search needs.
    void copy_capture(Z180Time when, Z180Time now);
    // BUSACK while the U17 copy controller requests the bus: /WR starts at
    // the next PHI edge.
    void copy_grant(Z180Time when, Z180Time now);
    // The next copy controller edge the CPU must stop at; never while the
    // CPU itself holds that edge as a scheduled board edge.
    Z180Time copy_wake() const {
        if (copy_phase == CopyPhase::idle || copy_phase == CopyPhase::busack || cpu->board_edge_scheduled())
            return Z180Time::never;
        return copy_deadline;
    }
    // The first rising PHI edge after when; now is the current card time,
    // and when is at most one PHI before it.
    Z180Time next_phi_edge(Z180Time when, Z180Time now) const;
    // Try to schedule the copy controller's BUSREQ release inside the current
    // CPU grant; return false when the scheduler must service it instead.
    bool schedule_copy_release(Z180Time now);
    // Have the CPU call back at copy controller edge at, inside its grant.
    // False leaves the edge to copy_wake().
    bool schedule_copy_edge(Z180Time at, Z180Time now);
    // Convert a video event in absolute seconds to integer card time, rounding
    // forward. Cache unchanged deadlines to avoid repeated floating-point conversion.
    Z180Time vga_deadline(double event);
    // Advance Oak to card time. Dispatch an event whose integer deadline has
    // passed even when the floating-point card time rounds below it.
    void advance_vga();
    // Convert absolute host ticks to card time using a retained whole-second epoch.
    Z180Time transfer_deadline(uint64_t ticks);
    // Accept a new processor PHI rate hz and invalidate cached wait conversions.
    void clock_changed(uint32_t hz);
    // Translate the Z180 video window address plus board half/linear selections
    // into an Oak address. This changes address wiring, not memory contents.
    uint32_t oak_address(uint32_t address) const;
    // Present the retained event to Z180 INT1 and DREQ1 until firmware acknowledges it.
    void drive_event();
    // Apply low-three-bit board port selection with data on the card bus.
    // The IORQ select edge can acknowledge an event before the data sample.
    void strobe(unsigned port, uint8_t data);
    // Return the external wait of a memory access in PHI (UM0050 pp. 28-30).
    unsigned memory_wait(uint32_t address, bool write);
};
