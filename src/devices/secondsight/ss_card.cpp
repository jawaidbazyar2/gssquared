/*
 *   Apple bus, Z180 memory and ports, and timing of the Second Sight card.
 *   Parts, terms and sources are listed in ss_card.hpp.
 */

#include "ss_card.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <utility>

// PH0 rise of the bus cycle that ends with the PH0 fall at tick fall. PH0 is
// high for the last seven ticks of a cycle.
static uint64_t slot_high(uint64_t fall) { return fall >= 7 ? fall - 7 : 0; }

// Last PH0 fall at or before tick ticks. A video line has 912 ticks and 65 bus
// cycles; only its last cycle is longer than 14 ticks (slot_bus.hpp).
static uint64_t slot_fall_at_or_before(uint64_t ticks) {
    const uint64_t position = ticks % 912;
    return ticks - position + std::min<uint64_t>(position / 14, 64) * 14;
}

SSCard::SSCard(const uint8_t *image, uint64_t rate, SSCapture::LatticeMap lattice_map, bool int0_pullup)
    : capture(lattice_map), int0_pullup(int0_pullup), ticks_per_second(rate) {
    std::memcpy(rom.data(), image, rom.size());
    // In its scan test mode, the Oak shows the byte on its data pins (extended
    // register $03). SD7:0 are on the card's data bus and SD15:8 are open
    // (second-sight-reference docs/reference/oti087-registers.md).
    vga.bind_system_data(bus_data);
    Z180::Bus bus;
    bus.memory_read = [this](uint32_t a) { return memory_read(a); };
    bus.memory_write = [this](uint32_t a, uint8_t d) { memory_write(a, d); };
    bus.io_read = [this](uint16_t p) { return io_read(p); };
    bus.io_write = [this](uint16_t p, uint8_t d) { io_write(p, d); };
    bus.irq_ack = [this] { return interrupt_bus_byte(); };
    bus.clock_changed = [this](uint32_t hz) { clock_changed(hz); };
    cpu = std::make_unique<Z180>(std::move(bus), EXTAL_HZ, Z180::Silicon::K);
    // RTS0 high puts the ROM at $00000, RTS0 low the SRAM.
    cpu->serial(0).rts_handler = [this](bool level) {
        rom_overlay = level;
        update_direct_reads();
    };
    // No wait states from the board for an I/O access: the Oak's registers need
    // one, which the Z180 always adds itself (UM0050 pp. 28-30).
    cpu->set_bus_wait([this](uint32_t a, bool write, bool io) { return io ? 0U : memory_wait(a, write); });
    // Board ports $A0-$A7 act at the edges of IORQ, not at the time of the data
    // transfer (UM0050 pp. 16-17).
    cpu->set_io_strobe([this](uint32_t port, bool write, uint8_t data, bool asserted) {
        // Do a due PH0 rise first, but only if it is at least one half-PHI
        // before this edge of IORQ. In the same half-PHI, the edge of IORQ
        // comes first.
        if (rise_due && card_time() - tick_period >= rise_time)
            transfer_rise();
        ax_selected = asserted;
        unsigned reg = port & 7;
        if (reg == 0) {
            // At the end of the write (BCLK of the U4 Z180 I/O decoder), the
            // byte goes into the U3 Apple data-out latch. Until then the Apple
            // reads the previous byte. This also happens if the firmware has
            // moved the Z180's internal registers to this port.
            if (!asserted && write) {
                host_output = data;
            }
            ack_selected = asserted;
            phase(phase_high, card_time());
        }
        if (!asserted)
            return;
        if (reg >= 4)
            ax_nibble = capture.status(reg, 0) & 15;
        else
            strobe(reg, write ? data : bus_data);
    }, 0xf8, 0xa0);
    // Now that the Z180 has released the bus, the U17 copy controller can
    // write. If the Z180 core can't end BUSREQ itself after the write, it must
    // stop for the scheduler.
    cpu->set_busack([this](bool asserted) {
        if (!asserted)
            return;
        Z180Time const now = card_time();
        advance_copy(now);
        copy_grant(now, now);
        if (!schedule_copy_release(now))
            cpu->request_yield();
    });
    cpu->set_board_edge([this] {
        copy_in_cpu_edge = true;
        advance_copy(copy_cpu_edge);
        copy_in_cpu_edge = false;
    });
    vga.bus_time = [this] { return cpu_time(); };
    vga.cint_callback = [this](bool asserted) { cpu->set_input(Z180::Input::INT0, this->int0_pullup && asserted); };
    cpu->set_scheduler([this] { return schedule(); });
    reset(0, true);
}

// Called by the Z180 core when it has run to the end of its time. Does what the
// board must do now, and returns the half-PHI count up to which the Z180 can
// run next.
uint64_t SSCard::schedule() {
    const Z180Time now = card_time();
    Z180Time const event = service_card_deadlines(now);
    if (next_step != Step::none && now >= next_time) {
        if (next_step == Step::fall)
            transfer_fall();
        // Now the Apple can continue. At the end of its machine cycle the Z180
        // stops. That is before the Apple's next access, which is 7 ticks away
        // or more, except in a cycle with a long wait for the VRAM. Then the
        // card gets that access at the end of the cycle.
        next_step = Step::none;
        next_time = Z180Time::never;
        cpu->stop_after_cycle();
    }
    // With no step left, REST_PHI are enough for the end of the machine cycle.
    bool const rest = next_step == Step::none;
    Z180Time const end = rest ? now + rest_period : next_time, first = std::min(event, copy_wake());
    if (first < end)
        return cpu->half_cycles() + std::max<uint64_t>(1, (first - now).ceil_ticks(edge_rate));
    if (rest)
        return cpu->half_cycles() + 2 * REST_PHI;
    return cpu->half_cycles() + std::max<uint64_t>(1, (end - now).ceil_ticks(edge_rate));
}

// Run the Z180 up to next_step. It stops at the end of a machine cycle, which
// can be in the middle of an instruction.
void SSCard::run() {
    while (next_step != Step::none)
        cpu->run();
}

// Run the card up to the last PH0 fall at or before tick ticks, not to ticks
// itself, because the Apple can start an access right after that fall.
void SSCard::run_through(uint64_t ticks) {
    next_time = transfer_deadline(slot_fall_at_or_before(ticks));
    if (card_time() >= next_time) return;
    next_step = Step::stop;
    run();
}

void SSCard::advance(uint64_t ticks) {
    if (ticks < step_ticks) return;
    step_ticks = ticks + TIME_STEP;
    run_through(ticks);
}

void SSCard::change_hardware(uint64_t ticks, const uint8_t *image, SSCapture::LatticeMap lattice_map, bool int0_pullup) {
    std::memcpy(rom.data(), image, rom.size());
    capture.lattice_map = lattice_map;
    this->int0_pullup = int0_pullup;
    reset(ticks, true);
}

// Apple reset, which goes to the Z180, the U17 copy controller and the Oak.
// Without a reset input, the U7 Lattice chip, U4 Z180 I/O decoder and U15 Z180
// memory decoder keep their state.
void SSCard::reset(uint64_t ticks, bool power_on) {
    if (!power_on)
        catch_up(ticks);
    next_transfer_tick = ticks;
    phase_transfer = {};
    phase_decode = {};
    phase_high = false;
    step_ticks = ticks;
    if (power_on) {
        // Real SRAM has random data after power-on. Zeros make every run the
        // same.
        sram.fill(0);
        capture.power_on();
        vga_half = linear = rgb = apple_irq = false;
        bus_data = 0xff;
        bus_valid = false;
        host_output = 0;
        copies = events = held_cycles = 0;
    }
    // A Z180 reset sets RTS0 high.
    rom_overlay = true;
    bus_request = ax_selected = ack_selected = false;
    copy_phase = CopyPhase::idle;
    copy_pending = false;
    copy_deadline = Z180Time::never;
    cpu->reset();
    // DREQ0 is always active on this board, so DMA channel 0 never waits for a
    // request. This is how the firmware fills memory (ROM_BEEF.asm ClearScreen,
    // UM0050 pp. 105-109).
    cpu->set_input(Z180::Input::DREQ0, true);
    update_direct_reads();
    host_epoch = Z180Time::from_ticks(ticks, ticks_per_second) - cpu->time();
    edge_rate = cpu->clock_hz() * 2;
    update_periods();
    beam_check = 0;
    vga.reset();
    vga.output_divider_w(rgb);
    vga.advance(cpu_time());
    drive_event();
    if (irq_handler)
        irq_handler(apple_irq);
}

void SSCard::clock_changed(uint32_t hz) {
    edge_rate = hz * 2;
    beam_check = 0;
    if (cpu) {
        update_periods();
        // Until now, the time that the Z180 can run was calculated with the old
        // rate. Stop for the scheduler, which calculates it again.
        cpu->request_yield();
    }
}

void SSCard::update_periods() {
    tick_period = cpu->cycles_to_time(1);
    phi_period = cpu->phi_time(1);
    copy_write_period = cpu->phi_time(COPY_WRITE_PHI);
    rest_period = cpu->phi_time(REST_PHI);
    vga.set_cpu_clock(cpu->clock_hz(), FORCED_MEMORY_WAITS);
}

// Pages of 64 KiB. Like memory_read(), a direct read also stores its byte in
// bus_data.
void SSCard::update_direct_reads() {
    for (unsigned page = 0; page < 4; ++page)
        cpu->set_direct_read_page(page, (rom_overlay && page < 2 ? rom.data() : sram.data()) + ((page & 1) << 16),
                                  bus_data, &bus_valid);
    for (unsigned page = 6; page < 8; ++page)
        cpu->set_direct_read_page(page, rom.data() + ((page & 1) << 16), bus_data, &bus_valid);
}

// At the end of the copy's /WR.
bool SSCard::schedule_copy_release(Z180Time now) {
    if (copy_phase != CopyPhase::write_start && copy_phase != CopyPhase::write_end)
        return false;
    Z180Time const release = copy_phase == CopyPhase::write_start ? copy_deadline + copy_write_period : copy_deadline;
    return schedule_copy_edge(release, now);
}

// Rounded up to a half-PHI, so that BUSREQ doesn't end before the SRAM write.
bool SSCard::schedule_copy_edge(Z180Time at, Z180Time now) {
    if (at <= now)
        return false;
    copy_cpu_edge = at;
    return cpu->schedule_board_edge(cpu->half_cycles() + (at - now).ceil_ticks(edge_rate));
}

Z180Time SSCard::vga_deadline(double event) {
    // Most calls have the same event as the last one, so keep its conversion.
    if (event_seconds != event) {
        event_seconds = event;
        event_time = Z180Time::from_seconds(event);
    }
    return event_time;
}

void SSCard::advance_vga() {
    const double event = vga.next_event();
    vga.advance(std::max(cpu_time(), card_time() >= vga_deadline(event) ? event : 0.0));
}

// Same result as Z180Time::from_ticks(ticks, ticks_per_second). Most calls are
// in the same second as the last one, and then need no division.
Z180Time SSCard::transfer_deadline(uint64_t ticks) {
    const uint32_t rate = ticks_per_second.hz;
    if (!rate)
        return Z180Time::never;
    if (ticks < transfer_epoch_tick || ticks - transfer_epoch_tick >= rate) {
        const uint64_t seconds = ticks / rate;
        transfer_epoch_tick = seconds * rate;
        transfer_epoch_time = Z180Time(seconds);
    }
    return transfer_epoch_time + Z180Time::from_ticks(ticks - transfer_epoch_tick, ticks_per_second);
}

void SSCard::run_copy_edges(Z180Time now) {
    while (copy_deadline <= now) {
        Z180Time const edge = copy_deadline;
        switch (copy_phase) {
        case CopyPhase::synchronize:
            copy_phase = CopyPhase::busack;
            copy_deadline = Z180Time::never;
            bus_request = true;
            if (copy_in_cpu_edge)
                cpu->bus_request_edge();
            else
                cpu->bus_release_w(true);
            if (cpu->bus_acknowledged())
                copy_grant(edge, card_time());
            break;
        case CopyPhase::write_start:
            // Start of /WR. Byte and address are what the U2 Apple data-in
            // latch and the U5/U6 address latches have at this moment, because
            // a later CATCH can have changed them (second-sight-reference
            // docs/07-glue-logic.md, "Copy timing budget"). This byte is now on
            // the card's data bus.
            copy_phase = CopyPhase::write_end;
            copy_pending = false;
            copy_deadline = edge + copy_write_period;
            sram[copy_address] = capture.host_input;
            bus_data = capture.host_input;
            bus_valid = true;
            ++copies;
            break;
        default:
            assert(copy_phase == CopyPhase::write_end);
            copy_phase = CopyPhase::idle;
            copy_deadline = Z180Time::never;
            bus_request = false;
            cpu->bus_release_w(false);
            if (copy_pending)
                copy_capture(edge, card_time());
            break;
        }
    }
}

// Guess: while the U17 copy controller is busy, it remembers one CATCH, and
// more than one gives one copy. This matters only if an access of the Z180
// waits so long that the next byte comes before the copy of the last one. A
// chip that forgets the CATCH would then leave an old byte on the card's
// screen.
void SSCard::copy_capture(Z180Time when, Z180Time now) {
    copy_pending = true;
    if (copy_phase == CopyPhase::idle) {
        copy_phase = CopyPhase::synchronize;
        copy_deadline = next_phi_edge(when, now);
        // After the callback for a copy step, the Z180 core runs on without the
        // scheduler. If it can't call back at the next step, it must stop for
        // the scheduler.
        if (!schedule_copy_edge(copy_deadline, now) && copy_in_cpu_edge)
            cpu->request_yield();
    }
}

void SSCard::copy_grant(Z180Time when, Z180Time now) {
    if (copy_phase != CopyPhase::busack)
        return;
    copy_phase = CopyPhase::write_start;
    copy_deadline = next_phi_edge(when, now);
}

// Calculated from the Z180's current PHI phase, because converting when to PHI
// and back could round to a different half-PHI.
Z180Time SSCard::next_phi_edge(Z180Time when, Z180Time now) const {
    if (cpu->phi_phase()) {
        Z180Time const last = now - tick_period;
        return last > when ? last : now + tick_period;
    }
    return now > when ? now : now + phi_period;
}

// IRQ_PENDING, an output of the U7 Lattice chip, is wired to both inputs.
void SSCard::drive_event() {
    cpu->set_input(Z180::Input::INT1, capture.pending);
    cpu->set_input(Z180::Input::DREQ1, capture.pending);
}

uint32_t SSCard::oak_address(uint32_t address) const {
    return (linear ? 0x100000 : 0) | (vga_half ? 0x80000 : 0) | (address & 0x7ffff);
}

// Waits from the board and waits programmed in DCNTL are at the same time, so
// the longer of the two counts (UM0050 p. 30).
unsigned SSCard::memory_wait(uint32_t address, bool write) {
    address = cpu->a18_tout_address(address);
    if (address < 0x80000)
        return 0;
    return std::max(FORCED_MEMORY_WAITS, vga.memory_wait(oak_address(address), write, cpu->half_cycles()));
}

// Z180 memory map:
//   $00000-$1FFFF  ROM while RTS0 is high, else SRAM
//   $20000-$3FFFF  SRAM
//   $40000-$5FFFF  no memory; address bit 16 goes to the half-select latch
//   $60000-$7FFFF  ROM
//   $80000-$FFFFF  Oak
// After a reset the firmware starts from the ROM at $00000, copies its code to
// the SRAM at $20000 and sets RTS0 low (ROM_BEEF.asm Reset). Pin A18 of the
// Z180 can be the output of its timer in place of the address bit (UM0050 pp.
// 157-164). A read that no device answers gets the last byte on the data bus.
uint8_t SSCard::memory_read(uint32_t address) {
    address = cpu->a18_tout_address(address & 0xfffff);
    if ((address < 0x20000 && rom_overlay) || (address >= 0x60000 && address < 0x80000)) {
        bus_data = rom[address & 0x1ffff];
        bus_valid = true;
    } else if (address < 0x40000) {
        bus_data = sram[address & 0x1ffff];
        bus_valid = true;
    } else if (address < 0x60000) {
        vga_half = address & 0x10000;
    } else {
        if (vga.memory_read_selected(oak_address(address))) {
            bus_data = vga.memory_r(oak_address(address));
            bus_valid = true;
        }
    }
    return bus_data;
}

uint8_t SSCard::peek_memory(uint32_t address) {
    address = cpu->a18_tout_address(address & 0xfffff);
    if ((address < 0x20000 && rom_overlay) || (address >= 0x60000 && address < 0x80000))
        return rom[address & 0x1ffff];
    if (address < 0x40000)
        return sram[address & 0x1ffff];
    if (address >= 0x80000 && vga.memory_read_selected(oak_address(address)))
        return vga.peek_memory(oak_address(address));
    return bus_data;
}

// Same address map as memory_read(). A write to ROM stores nothing, but its
// byte stays on the data bus.
void SSCard::memory_write(uint32_t address, uint8_t data) {
    address = cpu->a18_tout_address(address & 0xfffff);
    bus_data = data;
    bus_valid = true;
    if ((address < 0x20000 && rom_overlay) || (address >= 0x60000 && address < 0x80000))
        return;
    if (address < 0x40000) {
        sram[address & 0x1ffff] = data;
    }
    else if (address < 0x60000)
        vga_half = address & 0x10000;
    else {
        if (cpu->half_cycles() >= beam_check) {
            vga.advance(cpu_time());
            beam_check = cpu->half_cycles() + uint64_t(vga.follow_beam() * edge_rate.hz);
        }
        vga.memory_w(oak_address(address), data);
    }
}

// Board ports. Any access does the action, even a read:
//   $A0      ACK: the firmware has taken the event
//   $A1      write: bit 2 stops the copies, bit 3 enables the IIgs bank signal
//   $A2-$A7  nothing here; io_read() returns the data of $A4-$A7
//   $A8/$A9  timing for a VGA monitor / for AppleColor RGB
//   $AA/$AB  linear latch off / on
//   $AC/$AD  set / clear the Apple's IRQ
//   $AE/$AF  nothing
// See ROM_BEEF.asm Reset and its IN0 and OUT0 instructions for $A0-$AD.
void SSCard::strobe(unsigned port, uint8_t data) {
    switch (port) {
        case 0: {
            // A test can call io_read() or io_write() without the Z180. Then
            // there are no edges of IORQ, so make them here.
            const bool direct = !ack_selected;
            if (direct) ack_selected = true;
            phase(phase_high, card_time());
            drive_event();
            if (direct) {
                ack_selected = false;
                phase(phase_high, card_time());
            }
            break;
        }
        case 1:
            capture.configure(data);
            // A new mode applies at once, also to an Apple access that RDY
            // holds.
            phase_decode = capture.transfer(phase_transfer);
            phase(phase_high, card_time());
            break;
        case 8:
        case 9:
            rgb = port & 1;
            vga.advance(cpu_time());
            vga.output_divider_w(rgb);
            cpu->request_yield();
            break;
        case 10:
        case 11:
            linear = port & 1;
            break;
        case 12:
        case 13:
            if (apple_irq != !(port & 1)) {
                apple_irq = !(port & 1);
                if (irq_handler) irq_handler(apple_irq);
            }
            break;
    }
}

// $A0 reads the U2 Apple data-in latch, $A4-$A7 the state of the U7 Lattice
// chip (SSCapture::status). Data bits that no device drives keep the value of
// the last byte on the bus.
uint8_t SSCard::io_read(uint16_t port) {
    if ((port & 0xf0) == 0xa0) {
        const unsigned reg = port & 15;
        const uint8_t data = reg == 0 ? capture.host_input
                             : reg >= 4 && reg <= 7
                                 ? (ax_selected ? (bus_data & 0xf0) | ax_nibble : capture.status(reg, bus_data))
                                 : bus_data;
        if (reg != 0 || !ack_selected)
            strobe(reg, bus_data);
        bus_data = data;
        if (reg == 0 || (reg >= 4 && reg <= 7))
            bus_valid = true;
    } else if (vga.is_input_status(port)) {
        bus_data = vga.input_status(cpu->half_cycles());
        bus_valid = true;
    } else if (vga.io_read_selected(port)) {
        vga.advance(cpu_time());
        bus_data = vga.io_r(port);
        bus_valid = true;
    }
    return bus_data;
}

void SSCard::io_write(uint16_t port, uint8_t data) {
    bus_data = data;
    bus_valid = true;
    if ((port & 0xf0) == 0xa0) {
        const unsigned reg = port & 15;
        // With a real Z180 access, the U3 Apple data-out latch loads at the end
        // of IORQ, in the constructor's set_io_strobe callback. A test that
        // calls io_write() has no IORQ.
        if (reg == 0 && !ack_selected) {
            host_output = data;
        }
        if (reg >= 4 && reg <= 7)
            bus_data = ax_selected ? (data & 0xf0) | ax_nibble : capture.status(reg, data);
        else if (reg != 0 || !ack_selected)
            strobe(reg, data);
    } else {
        vga.advance(cpu_time());
        double const event = vga.next_event();
        vga.io_w(port, data);
        // Until now the Z180 could run up to the old event. If this write made
        // an earlier one, stop for the scheduler.
        if (vga.next_event() < event)
            cpu->request_yield();
    }
}

inline Z180Time SSCard::service_card_deadlines(Z180Time now) {
    advance_copy(now);
    if (cpu->bus_acknowledged())
        schedule_copy_release(now);
    else if (copy_phase == CopyPhase::synchronize)
        schedule_copy_edge(copy_deadline, now);
    // cpu_time() can round to a time before now. One pass could then leave an
    // Oak event that is already due, and the Z180 would get no time to run.
    for (;;) {
        double const event = vga.next_event();
        Z180Time const time = vga_deadline(event);
        if (now < time)
            return time;
        vga.advance(std::max(cpu_time(), event));
    }
}

// CATCH also comes while RUN is low, but the U2 Apple data-in latch doesn't
// load then. So a write that RDY holds can first copy the previous byte to its
// address (data/lattice/Lattice_original-BE8C.ldf, blocks A7/A2/B1).
void SSCard::phase(bool high, Z180Time timestamp) {
    // First do the U17 copy controller's steps that come before this edge,
    // because the edge can change the latches that they use.
    advance_copy(timestamp);
    phase_high = high;
    const auto edge = capture.phase(phase_transfer, phase_decode, high, ack_selected);
    if (edge.interrupt) drive_event();
    if (edge.event) ++events;
    if (edge.copy) {
        copy_address = (phase_decode.bank ? 0x10000 : 0) | phase_transfer.address;
        Z180Time const now = card_time();
        copy_capture(timestamp, now);
        // CATCH can be exactly at a PHI edge. In that case the copy
        // controller's first step is due now.
        advance_copy(now);
    }
}

// Set the next step to the PH0 fall at tick ticks, which ends the Apple's bus
// cycle. There is no stop at the PH0 rise: it changes no input of the Z180, and
// the firmware can see its effect only through ports $A0-$A7.
void SSCard::expect_fall(uint64_t ticks) {
    rise_time = transfer_deadline(slot_high(ticks));
    rise_due = true;
    next_time = transfer_deadline(ticks);
    next_step = Step::fall;
}

// At the PH0 rise the U7 Lattice chip gets the access. An address change while
// PH0 is low has no effect in it.
void SSCard::transfer_rise() {
    rise_due = false;
    phase_transfer = *access;
    phase_decode = capture.transfer(*access);
    phase(true, rise_time);
}

// This PH0 fall ends the access, or with RDY low only the bus cycle: the Apple
// then repeats it. RDY never changes at the fall, because the chip ends STALL
// only at a PH0 rise.
inline void SSCard::transfer_fall() {
    if (rise_due)
        transfer_rise();
    // RDY can't hold an access that a card makes by DMA. Such an access ends,
    // and if it was an event, the firmware doesn't get it.
    held = capture.stall && !access->dma;
    if (phase_decode.drive) {
        access->data = host_output;
        access->driven = true;
    }
    phase(false, next_time);
    if (!held) {
        // No access is on the slot until the next PH0 rise.
        phase_transfer = {};
        phase_decode = {};
    }
}

void SSCard::catch_up(uint64_t ticks) {
    run_through(ticks);
    advance_vga();
}

bool SSCard::observe(slot_bus_transfer_t &transfer) {
    // Skip an access that the U7 Lattice chip doesn't use; on a IIe that is
    // most of them. Do not skip in two cases. While the card holds the Apple's
    // IRQ low, it must run up to each access, so that the Apple sees the end of
    // the IRQ in time. While RDY is low after a DMA access, it holds the next
    // access of any kind.
    if (!SSCapture::uses(transfer) && !apple_irq && !capture.stall)
        return false;
    // A disk device can write a whole block by DMA at one host tick. A real bus
    // carries one byte per cycle, so give each byte its own bus cycle in the
    // card's time. This doesn't change the Apple's clock.
    const uint64_t fall = slot_bus_fall_at_or_after(std::max(transfer.ticks, next_transfer_tick));
    access = &transfer;
    expect_fall(fall);
    run();
    next_transfer_tick = slot_bus_next_fall(fall);
    step_ticks = std::max(step_ticks, fall + TIME_STEP);
    held_cycles += held;
    return held;
}

void SSCard::inspect(slot_bus_transfer_t &transfer, uint64_t ticks) {
    if ((transfer.address & 0xfff0) != 0xc0b0) return;
    catch_up(ticks);
    transfer.data = host_output;
    transfer.driven = true;
}
