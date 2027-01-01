/*
 *   Second Sight is a video card for the Apple II with its own processor,
 *   memory and firmware. It copies the Apple's video memory while the Apple
 *   writes it, and the firmware can show that copy on the card's own monitor.
 *   Programs can also use the card's VGA modes. Its parts:
 *
 *   - U7 Lattice chip: watches the Apple bus. It captures writes to video
 *     memory. For an access to a display soft switch or to $C0B0-$C0B7 it gives
 *     the firmware an event.
 *   - U17 copy controller: writes each captured byte to the card's static RAM
 *     (SRAM).
 *   - Z180: runs the firmware, which draws into the memory of the video chip.
 *   - Oak OTI-087X: VGA controller, which makes the picture.
 *
 *   SSCard joins these parts and keeps their time. For every Apple bus cycle
 *   the MMU calls observe(), and the card runs up to the time of that cycle. If
 *   the Apple makes an access that the U7 Lattice chip must take while the
 *   firmware still has the last event, the card holds RDY (Ready) low and the
 *   Apple waits. An Apple read of $C0B0-$C0BF gets the byte that the firmware
 *   wrote to the U3 Apple data-out latch.
 *
 *   While the Apple makes no access that the card needs, advance() runs the
 *   card at intervals of TIME_STEP. An IRQ from the card can reach the Apple
 *   late by that time, at most.
 *
 *   Terms:
 *   - Host tick: one period of the Apple's 14.31818 MHz clock, about 70 ns. PH0
 *     is the Apple's bus clock, with 14 or 16 ticks per cycle (slot_bus.hpp).
 *   - PHI: Z180 clock. A half-PHI is the time between two of its edges.
 *   - CATCH: signal of the U7 Lattice chip for a captured write. After it, the
 *     U17 copy controller asks the Z180 for the bus (BUSREQ), gets it (BUSACK)
 *     and writes the byte.
 *   - ACK: the firmware has taken the event (port $A0). RUN: the U7 Lattice
 *     chip is ready for a new access. STALL: the chip holds RDY low.
 *
 *   Sources: Second Sight manual, card operation; Jawaid Bazyar's ROM_BEEF.asm
 *   (Reset, ClearScreen and host-command routines),
 *   https://github.com/jawaidbazyar2/secondsight ; Zilog UM005004-0918 (UM0050
 *   below), pp. 16-30 and 95-113, for bus ownership and DMA. Board analysis:
 *   https://github.com/Webifi/second-sight-reference, docs/07-glue-logic.md,
 *   docs/05-z180.md and docs/04-capture-logic.md; chip equations:
 *   data/lattice/Lattice_original-BE8C.ldf.
 */

#pragma once

#include <array>
#include <functional>
#include <memory>
#include "ss_capture.hpp"
#include "cpus/z180/Z180.hpp"
#include "oti087.hpp"

class SSCard {
public:
    // ROM and SRAM are each at two addresses of the Z180; see memory_read().
    static constexpr size_t ROM_SIZE = 0x20000;
    static constexpr size_t SRAM_SIZE = 0x20000;

    // rom has ROM_SIZE bytes. ticks_per_second: rate of the Apple's 14.31818
    // MHz clock. lattice_map: equations of the U7 Lattice chip. int0_pullup:
    // add a pull-up resistor to the Z180's /INT0 input, which the stock board
    // doesn't have.
    explicit SSCard(const uint8_t *rom, uint64_t ticks_per_second, SSCapture::LatticeMap lattice_map = SSCapture::LatticeMap::BE8C,
                    bool int0_pullup = false);
    // Apple reset at host tick ticks. With power_on, a power-on, which also
    // clears the SRAM and the board's latches.
    void reset(uint64_t ticks, bool power_on = false);
    // Switch the card off, change the EPROM image, the equations of the U7
    // Lattice chip or the /INT0 pull-up, and switch it on. Its serial EEPROM
    // keeps its contents.
    void change_hardware(uint64_t ticks, const uint8_t *image, SSCapture::LatticeMap lattice_map, bool int0_pullup);
    // Give the card one Apple bus cycle (MMU::add_bus_observer). For a read of
    // $C0B0-$C0BF, the card sets the data. Returns true if the card holds RDY
    // low, so the Apple must make the same access again in its next bus cycle.
    bool observe(slot_bus_transfer_t &transfer);
    // For a debugger read of $C0B0-$C0BF at host tick ticks: gives the byte in
    // the U3 Apple data-out latch. This is not a bus cycle, so the firmware
    // gets no event and the card doesn't hold RDY.
    void inspect(slot_bus_transfer_t &transfer, uint64_t ticks);
    // Run the card up to the last PH0 fall at or before host tick ticks. Call
    // this before you read the card's state.
    void catch_up(uint64_t ticks);
    // Called after every cycle of the Apple's clock. Runs the card if TIME_STEP
    // has passed since it last ran. Before this call, the card must have
    // observed every access before host tick ticks.
    void advance(uint64_t ticks);
    // Z180 accesses, with their effects on the chips. A memory address is the
    // physical one, 20 bits. Board ports $A0-$AF are decoded from the low byte
    // of port.
    uint8_t memory_read(uint32_t address);
    // Byte that memory_read() would return, for the debugger, without a change
    // of the card's state.
    uint8_t peek_memory(uint32_t address);
    void memory_write(uint32_t address, uint8_t data);
    uint8_t io_read(uint16_t port);
    void io_write(uint16_t port, uint8_t data);

    // Chips of the card, for the debugger, display and tests.
    const SSCapture &capture_state() const { return capture; }
    Z180 &processor() { return *cpu; }
    OTI087 &video() { return vga; }
    const std::array<uint8_t, SRAM_SIZE> &sram_data() const { return sram; }
    // Byte in the U3 Apple data-out latch, for Apple reads of $C0B0-$C0BF.
    uint8_t output_latch() const { return host_output; }
    // Byte that the Z180 reads in an interrupt acknowledge cycle. No device
    // drives the data bus in that cycle.
    // Guess: the bus then keeps its last byte, or has $FF after power-on. The
    // firmware uses interrupt mode 1, which ignores this byte.
    uint8_t interrupt_bus_byte() const { return bus_valid ? bus_data : 0xff; }
    // True if a device has driven the bus since power-on.
    bool data_bus_driven() const { return bus_valid; }
    // Counts for the debugger: bytes that the U17 copy controller wrote, events
    // for the firmware, and Apple bus cycles that ended with RDY low.
    uint64_t copies = 0, events = 0, held_cycles = 0;
    // Called when the card changes its interrupt request to the Apple. true:
    // requested.
    std::function<void(bool)> irq_handler;

private:
    // Oscillator on the board. After a reset the Z8S180 divides this clock by
    // two.
    static constexpr uint32_t EXTAL_HZ = 36'000'000;
    // Guess: the U17 copy controller asks for the bus at the first PHI edge
    // after CATCH, and its /WR starts at the first PHI edge after BUSACK and
    // lasts two PHI. Nobody has read the logic out of this chip, an 18CV8. But
    // two PHI are the shortest pulse that gives the SRAM its 60 ns, and a copy
    // must end before the next one comes, so the chip can't be much slower
    // (second-sight-reference docs/07-glue-logic.md, "Copy timing budget").
    // Each PHI more would take one PHI from the Z180 for each byte that the
    // Apple writes to its screen.
    static constexpr unsigned COPY_WRITE_PHI = 2;
    // Every access to the Oak's memory gets wait states from the U15 Z180
    // memory decoder. It has no read/write input, so reads and writes get the
    // same count.
    //
    // Guess: three, because nobody has read the logic out of this chip. Three
    // is the smallest count that is enough for the Oak's slowest write at 18
    // MHz: with two, 6 ns are missing (second-sight-reference docs/05-z180.md,
    // "External waits and worst-case margins"). Four would also work. Then each
    // write, and each read from the Oak's read cache, needs one PHI more, and
    // drawing the Apple's screen takes about 2% longer.
    static constexpr unsigned FORCED_MEMORY_WAITS = 3;
    // How long the Z180 runs when the card has no step left.
    static constexpr unsigned REST_PHI = 16;
    std::array<uint8_t, ROM_SIZE> rom{};
    std::array<uint8_t, SRAM_SIZE> sram{};
    SSCapture capture;
    // On this board the Z180's /INT0 (pin 10) is only connected to the Oak's
    // interrupt output (CINT, pin 90). Without a pull-up resistor the Oak's
    // interrupt never reaches the Z180.
    bool int0_pullup;
    OTI087 vga;
    std::unique_ptr<Z180> cpu;
    // Interval at which advance() runs the card: 256 bus cycles of 14 host
    // ticks, about 250 microseconds.
    static constexpr uint64_t TIME_STEP = 256 * 14;
    uint64_t step_ticks = 0;
    // Where run() must stop: at the PH0 fall that ends an Apple access (fall),
    // or at a time with no access (stop).
    enum class Step : uint8_t { none, fall, stop };
    Step next_step = Step::none;
    Z180Time next_time;
    // Apple bus cycle that the card does now. held: RDY was low at its PH0
    // fall. rise_due: the U7 Lattice chip still has to get the PH0 rise of the
    // cycle, which is at rise_time.
    slot_bus_transfer_t *access = nullptr;
    bool held = false, rise_due = false;
    Z180Time rise_time;
    uint64_t schedule();
    void run();
    void run_through(uint64_t ticks);
    void expect_fall(uint64_t ticks);
    bool rom_overlay = true, vga_half = false, linear = false, rgb = false, apple_irq = false;
    uint8_t bus_data = 0xff, host_output = 0;
    bool bus_valid = false;
    // Rate of the Apple's clock, 14.31818 MHz.
    Z180Rate ticks_per_second;
    uint64_t next_transfer_tick = 0;
    bool bus_request = false, ax_selected = false, ack_selected = false;
    uint8_t ax_nibble = 0;
    // Address in the U5/U6 address latches, with the bank bit. Every rise of
    // CATCH loads it.
    uint32_t copy_address = 0;
    // States of the U17 copy controller. It can remember one more CATCH
    // (copy_pending). copy_deadline is the time of its next step.
    enum class CopyPhase : uint8_t { idle, synchronize, busack, write_start, write_end };
    CopyPhase copy_phase = CopyPhase::idle;
    bool copy_pending = false;
    // copy_cpu_edge: step of the copy controller for which the Z180 core calls
    // back (set_board_edge), the start or the end of BUSREQ.
    Z180Time copy_deadline = Z180Time::never, copy_cpu_edge, host_epoch;
    // Half-PHI count from which a write to the Oak's memory must first call
    // vga.follow_beam().
    uint64_t beam_check = 0;
    bool copy_in_cpu_edge = false;
    // Apple access that is on the slot now, and what the U7 Lattice chip
    // decodes from it. Both are needed again if ACK changes between two PH0
    // edges.
    slot_bus_transfer_t phase_transfer;
    ss_capture_result_t phase_decode;
    bool phase_high = false;
    void phase(bool high, Z180Time timestamp);
    void transfer_rise();
    [[gnu::always_inline]] inline void transfer_fall();
    // Do all card events that are due, except those of the slot bus. Returns
    // the time of the Oak's next one.
    [[gnu::always_inline]] inline Z180Time service_card_deadlines(Z180Time now);
    // Half-PHI edges per second: two times the PHI rate.
    Z180Rate edge_rate{EXTAL_HZ};
    // Length of a half-PHI, of a PHI, of the copy's /WR and of REST_PHI at the
    // current PHI rate. Kept, because each conversion needs divisions.
    Z180Time tick_period, phi_period, copy_write_period, rest_period;
    void update_periods();
    double event_seconds = -1;
    Z180Time event_time;
    uint64_t transfer_epoch_tick = UINT64_MAX;
    Z180Time transfer_epoch_time;

    // Card time since host tick 0.
    Z180Time card_time() const { return host_epoch + cpu->time(); }
    // card_time() in seconds, for the Oak model, which keeps its times as
    // double.
    double cpu_time() const { return card_time().as_seconds(); }
    // Let the Z180 core read the ROM and SRAM directly. All other addresses go
    // through memory_read(), because a read there changes the state of a chip.
    void update_direct_reads();
    // Do the U17 copy controller's steps up to the time now: BUSREQ, SRAM
    // write, end of BUSREQ. Called at every pin edge, so the test for no work
    // is inline.
    void advance_copy(Z180Time now) {
        if (copy_deadline <= now)
            run_copy_edges(now);
    }
    void run_copy_edges(Z180Time now);
    // CATCH rose at the time when, and copy_address has the new address. now is
    // the card's current time.
    void copy_capture(Z180Time when, Z180Time now);
    // At the time when, the Z180 released the bus. /WR of the copy starts at
    // the next PHI edge.
    void copy_grant(Z180Time when, Z180Time now);
    // Time of the copy controller's next step, for the scheduler. never: it has
    // no step to wait for, or the Z180 core calls back at it.
    Z180Time copy_wake() const {
        if (copy_phase == CopyPhase::idle || copy_phase == CopyPhase::busack || cpu->board_edge_scheduled())
            return Z180Time::never;
        return copy_deadline;
    }
    // First rising PHI edge after the time when. when is not more than one PHI
    // before now, the card's current time.
    Z180Time next_phi_edge(Z180Time when, Z180Time now) const;
    // Let the Z180 core end BUSREQ itself, without a stop for the scheduler.
    // Returns false if the core can't, so the scheduler must do it.
    bool schedule_copy_release(Z180Time now);
    // Let the Z180 core call back at the time at. Returns false if the core
    // can't, so it must stop there for the scheduler (copy_wake()).
    bool schedule_copy_edge(Z180Time at, Z180Time now);
    // Card time of an Oak event that is at event seconds, rounded up.
    Z180Time vga_deadline(double event);
    // Advance the Oak to the card's time. Seconds as a double can round down to
    // a time before an event that is due; the Oak then goes to that event.
    void advance_vga();
    Z180Time transfer_deadline(uint64_t ticks);
    // Called when the Z180 has changed its clock. hz is the new PHI rate
    // (UM0050 pp. 34-41).
    void clock_changed(uint32_t hz);
    // Oak address for a Z180 address from $80000. Bit 19 comes from the board's
    // half-select latch and bit 20 from its linear latch. After that come the
    // Oak's own bank registers.
    uint32_t oak_address(uint32_t address) const;
    void drive_event();
    // Do the action of board port $A0 + port; the list is in ss_card.cpp.
    void strobe(unsigned port, uint8_t data);
    // Wait states that the board adds to a memory access (UM0050 pp. 28-30).
    unsigned memory_wait(uint32_t address, bool write);
};
