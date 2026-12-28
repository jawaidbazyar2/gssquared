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
 *   docs/07-glue-logic.md, docs/05-z180.md, docs/04-capture-logic.md,
 *   docs/reference/oti087-registers.md and
 *   data/lattice/Lattice_original-BE8C.ldf (the chip's equation listing).
 */

#include "ss_card.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <utility>

// A transfer's first observable phase precedes its falling-edge sample. The
// model's PH0 high is seven ticks before the falling edge (slot_bus.hpp).
static uint64_t slot_high(uint64_t fall) { return fall >= 7 ? fall - 7 : 0; }

// The last PH0 fall at or before an absolute tick.
static uint64_t slot_fall_at_or_before(uint64_t ticks) {
    const uint64_t position = ticks % 912;
    return ticks - position + std::min<uint64_t>(position / 14, 64) * 14;
}

// Connect the processor pins to the board decode and VGA chip. The serial RTS
// output selects the ROM overlay, so its callback must update direct-read pages.
SSCard::SSCard(const uint8_t *image, uint64_t rate, SSCapture::LatticeMap lattice_map, bool int0_pullup)
    : capture(lattice_map), int0_pullup(int0_pullup), ticks_per_second(rate) {
    // image supplies exactly ROM_SIZE bytes; rate is host ticks per second.
    std::memcpy(rom.data(), image, rom.size());
    // SD7:0 is this bus; SD15:8 is open. Oak's scan-test convention borrows
    // the byte already retained by every CPU access, including direct reads.
    // Second-sight-reference docs/reference/oti087-registers.md,
    // extended register $03.
    vga.bind_system_data(bus_data);
    // The CPU has no knowledge of Apple addresses or video chips. These
    // callbacks translate its physical memory and I/O cycles into card actions.
    // An interrupt acknowledge reads whatever byte the card bus last held.
    Z180::Bus bus;
    bus.memory_read = [this](uint32_t a) { return memory_read(a); };
    bus.memory_write = [this](uint32_t a, uint8_t d) { memory_write(a, d); };
    bus.io_read = [this](uint16_t p) { return io_read(p); };
    bus.io_write = [this](uint16_t p, uint8_t d) { io_write(p, d); };
    bus.irq_ack = [this] { return interrupt_bus_byte(); };
    bus.clock_changed = [this](uint32_t hz) { clock_changed(hz); };
    cpu = std::make_unique<Z180>(std::move(bus), EXTAL_HZ, Z180::Silicon::K);
    cpu->serial(0).rts_handler = [this](bool level) {
        rom_overlay = level;
        update_direct_reads();
    };
    // VGA register I/O needs one wait, which the Z180's own I/O wait always gives.
    cpu->set_bus_wait([this](uint32_t a, bool write, bool io) { return io ? 0U : memory_wait(a, write); });
    // IORQ is the Z180 I/O-request signal. Its select and release edges
    // matter separately from the data read/write (UM0050 pp. 16-17).
    cpu->set_io_strobe([this](uint32_t port, bool write, uint8_t data, bool asserted) {
        // As at the fall, an edge of the Z180 in the same half-PHI comes first.
        if (rise_due && card_time() - tick_period >= rise_time)
            transfer_rise();
        ax_selected = asserted;
        unsigned reg = port & 7;
        if (reg == 0) {
            // BCLK, the U4 Z180 I/O decoder latch clock, rises at the final
            // write-data edge, also when relocated internal I/O owns the CPU's
            // data transfer. Until then the Apple reads the byte of before.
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
    // The U17 copy controller writes only after the CPU has surrendered the
    // bus. The CPU then releases BUSREQ at the end of /WR without a scheduler
    // return if it can.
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
    vga.cint_callback = [this](bool asserted) { cpu->set_input(Z180::Input::INT0, this->int0_pullup && asserted); };
    cpu->set_scheduler([this] { return schedule(); });
    reset(0, true);
}

// Service the board at this card time and return the end of the Z180's next grant.
uint64_t SSCard::schedule() {
    const Z180Time now = card_time();
    service_card_deadlines(now);
    if (next_step != Step::none && now >= next_time) {
        if (next_step == Step::fall)
            transfer_fall();
        // The Apple continues. Its next access is at least 7 ticks away,
        // which is more than the rest of a machine cycle.
        next_step = Step::none;
        next_time = Z180Time::never;
        cpu->stop_after_cycle();
    }
    // Without a next step, the grant is for the rest of the machine cycle.
    Z180Time end = limit_card_deadline(next_step == Step::none ? now + cpu->phi_time(16) : next_time);
    return cpu->half_cycles() + std::max<uint64_t>(1, (end - now).ceil_ticks(edge_rate));
}

// Run the card until its next step is done. The Z180 completes the machine
// cycle in which that comes, also inside an instruction.
void SSCard::run() {
    while (next_step != Step::none)
        cpu->run();
}

// Run through this absolute host tick. Only its last PH0 fall counts: the Apple
// can start an access after it.
void SSCard::run_through(uint64_t ticks) {
    next_time = transfer_deadline(slot_fall_at_or_before(ticks));
    if (card_time() >= next_time) return;
    next_step = Step::stop;
    run();
}

// Called after each cycle of the Apple's clock, when the card has observed
// every access before ticks.
void SSCard::advance(uint64_t ticks) {
    if (ticks < step_ticks || access) return;
    step_ticks = ticks + TIME_STEP;
    run_through(ticks);
}

// Replace the EPROM, Lattice map and INT0 pull-up as a power cycle; keep the
// display and nonvolatile EEPROM objects that the application already owns.
void SSCard::change_hardware(uint64_t ticks, const uint8_t *image, SSCapture::LatticeMap lattice_map, bool int0_pullup) {
    std::memcpy(rom.data(), image, rom.size());
    capture.lattice_map = lattice_map;
    this->int0_pullup = int0_pullup;
    reset(ticks, true);
}

// Apple reset restarts the Z180, but does not clear the Lattice chip or host
// latches. Only power-on clears SRAM and those board-level retained outputs.
void SSCard::reset(uint64_t ticks, bool power_on) {
    if (!power_on)
        catch_up(ticks);
    next_transfer_tick = ticks;
    phase_transfer = {};
    phase_decode = {};
    phase_high = false;
    ready_since = Z180Time::from_ticks(ticks, ticks_per_second);
    step_ticks = ticks;
    // ticks anchors the reset to host time. A power cycle initializes RAM
    // and retained card latches; an Apple reset only restarts the processor.
    // Zero-filled SRAM is a deterministic emulator choice, not power-up data.
    if (power_on) {
        sram.fill(0);
        capture.power_on();
        vga_half = linear = rgb = apple_irq = false;
        bus_data = 0xff;
        bus_valid = false;
        host_output = 0;
        copies = events = stalls = stall_ticks = 0;
    }
    // U7 Lattice chip and the U4 Z180 I/O decoder/U15 Z180 memory decoder outputs have no Apple reset input.
    rom_overlay = true;
    bus_request = ax_selected = ack_selected = false;
    copy_phase = CopyPhase::idle;
    copy_pending = false;
    copy_deadline = Z180Time::never;
    cpu->reset();
    // The card holds DMA request 0 active. Fixed-source memory fills need
    // that request (UM0050 pp. 105-109; ROM_BEEF.asm ClearScreen).
    cpu->set_input(Z180::Input::DREQ0, true);
    update_direct_reads();
    host_epoch = Z180Time::from_ticks(ticks, ticks_per_second) - cpu->time();
    edge_rate = cpu->clock_hz() * 2;
    update_periods();
    vga.reset();
    vga.output_divider_w(rgb);
    vga.advance(double(cpu_time()));
    drive_event();
    if (irq_handler)
        irq_handler(apple_irq);
}

// hz is the new PHI frequency in cycles per second. Yield so the card can
// convert deadlines at that rate.
// Zilog UM0050 pp. 34-41 describe the clock multiplier and divider.
void SSCard::clock_changed(uint32_t hz) {
    edge_rate = hz * 2;
    if (cpu) {
        update_periods();
        cpu->request_yield();
    }
}

void SSCard::update_periods() {
    tick_period = cpu->cycles_to_time(1);
    phi_period = cpu->phi_time(1);
    copy_write_period = cpu->phi_time(COPY_WRITE_PHI);
    // The external wait of an Oak access, in PHI. Without the Oak's DRAM
    // timeline, use the reference's no-contention counts at 18 MHz
    // (second-sight-reference docs/05-z180.md, "A functional timing estimate"):
    // reads 5, writes 5, or 3 with the write cache on. Round the half-PHI count
    // up, so that no CPU access is before the video chip is ready. The U15 Z180
    // memory decoder forces its own count, so that count is a floor.
    const auto waits = [this](unsigned clocks) {
        const auto ticks = cpu->time_to_cycles(Z180Time::from_seconds(double(clocks) / 18'000'000));
        return std::max(FORCED_MEMORY_WAITS, unsigned((ticks + 1) / 2));
    };
    oak_wait = waits(5);
    oak_cached_write_wait = waits(3);
}

// Expose only ROM/SRAM pages whose reads have no board-side decode action;
// the CPU must still update the retained data-bus byte on each direct read.
void SSCard::update_direct_reads() {
    for (unsigned page = 0; page < 4; ++page)
        cpu->set_direct_read_page(page, (rom_overlay && page < 2 ? rom.data() : sram.data()) + ((page & 1) << 16),
                                  bus_data, &bus_valid);
    for (unsigned page = 6; page < 8; ++page)
        cpu->set_direct_read_page(page, rom.data() + ((page & 1) << 16), bus_data, &bus_valid);
}

// Convert the U17 copy controller's release edge to a CPU half-PHI edge
// without rounding earlier; BUSREQ releases only after the SRAM write.
bool SSCard::schedule_copy_release(Z180Time now) {
    if (copy_phase != CopyPhase::write_start && copy_phase != CopyPhase::write_end)
        return false;
    Z180Time const release = copy_phase == CopyPhase::write_start ? copy_deadline + copy_write_period : copy_deadline;
    return schedule_copy_edge(release, now);
}

bool SSCard::schedule_copy_edge(Z180Time at, Z180Time now) {
    if (at <= now)
        return false;
    copy_cpu_edge = at;
    return cpu->schedule_board_edge(cpu->half_cycles() + (at - now).ceil_ticks(edge_rate));
}

// Bridge the VGA raster clock to integer CPU time. Cache by the exact double
// value so unchanged raster deadlines have identical rounding.
Z180Time SSCard::vga_deadline(double event) {
    // Timing-register writes and raster events can change the deadline. Its
    // binary64 value is the complete conversion input, including after reset.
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

// Translate host ticks to card time using the same truncated oscillator
// period as from_ticks; batching must not change when a bus access occurs.
Z180Time SSCard::transfer_deadline(uint64_t ticks) {
    // Retain from_ticks' whole-second boundary and truncated tick period.
    // Consecutive captured bytes normally share this host-clock second.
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

// U17 copy controller edges. See UM0050 pp. 28-30 for BUSREQ/BUSACK.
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
            // /WR starts: write what the U5/U6 address latches and the U2
            // Apple data-in latch hold now, not what they held at CATCH
            // (second-sight-reference docs/07-glue-logic.md, "Copy timing
            // budget"). The latch drives the card data bus.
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

// A CATCH while the U17 copy controller is busy sets its one pending edge;
// later edges merge. This is an approximation: the controller is undumped.
void SSCard::copy_capture(Z180Time when, Z180Time now) {
    copy_pending = true;
    if (copy_phase == CopyPhase::idle) {
        copy_phase = CopyPhase::synchronize;
        copy_deadline = next_phi_edge(when, now);
        // Inside board_edge the CPU continues without a scheduler call, so an
        // edge it cannot hold needs one.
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

// Count from the CPU's own PHI phase so the edge converts back to the same
// half-PHI deadline exactly.
Z180Time SSCard::next_phi_edge(Z180Time when, Z180Time now) const {
    if (cpu->phi_phase()) {
        Z180Time const last = now - tick_period;
        return last > when ? last : now + tick_period;
    }
    return now > when ? now : now + phi_period;
}

// The U7 Lattice chip pending-event output feeds both Z180 INT1 and DMA request 1;
// acknowledging the host port must drop both signals together.
void SSCard::drive_event() {
    cpu->set_input(Z180::Input::INT1, capture.pending);
    cpu->set_input(Z180::Input::DREQ1, capture.pending);
}

// Translate a Z180 byte address to the address presented to Oak. An aperture
// is the memory range through which the CPU reaches video RAM. Board latches
// provide its upper address bits; Oak's own bank registers act afterwards.
uint32_t SSCard::oak_address(uint32_t address) const {
    return (linear ? 0x100000 : 0) | (vga_half ? 0x80000 : 0) | (address & 0x7ffff);
}

// The memory decoder's wait overlaps the programmed DCNTL waits rather than
// adding a second wait train; UM0050 p. 30 samples WAIT at T2.
unsigned SSCard::memory_wait(uint32_t address, bool write) {
    address = cpu->a18_tout_address(address);
    if (address < 0x80000)
        return 0;
    return write && vga.write_cache_enabled() ? oak_cached_write_wait : oak_wait;
}

// Read a 20-bit Z180 physical byte address. Return the byte driven by ROM,
// SRAM or Oak; an unselected device leaves the previous bus byte in place.
// ROM_BEEF.asm Reset uses the overlay to copy ROM into RAM, then removes it.
// Map: 00000-1FFFF ROM or SRAM, 20000-3FFFF SRAM mirror, 40000-5FFFF
// half-select latch, 60000-7FFFF ROM mirror, 80000-FFFFF Oak aperture.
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

// Write data to a 20-bit physical byte address, using the map above. A CPU
// write drives the data bus even if ROM is selected and discards the store.
// Address bit 18 can instead be the timer output pin (UM0050 pp. 157-164).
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
    else
        vga.memory_w(oak_address(address), data);
}

// Decode the low nibble of Z180 ports $A0-$AF: $A0 acknowledges the host,
// $A1 bit 2 inhibits copies and bit 3 enables IIgs bank selection. $A2/$A3
// have no action here. $A4/$A5 read and clear dirty-band bits; $A6/$A7 read
// the event address. $A8/$A9 select VGA/RGB timing; $AA/$AB disable/enable
// linear addressing; $AC/$AD assert/release Apple IRQ; $AE/$AF do nothing.
// port is the low nibble, data is the driven byte. Port selection itself
// acts, on reads too. See ROM_BEEF.asm Reset and its IN0/OUT0 $A0-$AD uses.
void SSCard::strobe(unsigned port, uint8_t data) {
    switch (port) {
        case 0: {
            // Debugger/direct port accesses have no surrounding IORQ callback.
            // Give those accesses the same select/release edges at this time.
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
            // The decoder inputs are live even during a held Apple phase.
            phase_decode = capture.transfer(phase_transfer);
            phase(phase_high, card_time());
            break;
        case 8:
        case 9:
            rgb = port & 1;
            vga.advance(double(cpu_time()));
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

// Return the Apple data-in latch at $A0 or capture status at $A4-$A7.
// Other VGA-selected ports go to Oak; unselected bits retain the data bus.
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
    } else if (vga.io_read_selected(port)) {
        vga.advance(double(cpu_time()));
        bus_data = vga.io_r(port);
        bus_valid = true;
    }
    return bus_data;
}

// Apply board port strobes or forward VGA/DAC register writes to Oak.
// The $A0 output latch uses the IORQ release edge during real CPU cycles.
void SSCard::io_write(uint16_t port, uint8_t data) {
    bus_data = data;
    bus_valid = true;
    if ((port & 0xf0) == 0xa0) {
        const unsigned reg = port & 15;
        // Direct fixture/debug accesses complete here. Machine cycles load
        // U3 Apple data-out latch and release ACK through the IORQ edge callback.
        if (reg == 0 && !ack_selected) {
            host_output = data;
        }
        if (reg >= 4 && reg <= 7)
            bus_data = ax_selected ? (data & 0xf0) | ax_nibble : capture.status(reg, data);
        else if (reg != 0 || !ack_selected)
            strobe(reg, data);
    } else {
        vga.advance(double(cpu_time()));
        double const event = vga.next_event();
        vga.io_w(port, data);
        // The present grant ends no later than the event of before.
        if (vga.next_event() < event)
            cpu->request_yield();
    }
}

// Advance the two card-owned deadlines in the same order at every scheduler edge.
inline void SSCard::service_card_deadlines(Z180Time now) {
    advance_copy(now);
    if (cpu->bus_acknowledged())
        schedule_copy_release(now);
    else if (copy_phase == CopyPhase::synchronize)
        schedule_copy_edge(copy_deadline, now);
    // cpu_time() can round below now, so one pass can leave a later Oak event
    // whose deadline has also passed. A grant limited to it would be empty.
    for (double event = vga.next_event(); now >= vga_deadline(event); event = vga.next_event())
        vga.advance(std::max(cpu_time(), event));
}

// A scheduled board edge already supplies its own deadline.
inline Z180Time SSCard::limit_card_deadline(Z180Time end) {
    return std::min({end, vga_deadline(vga.next_event()), copy_wake()});
}

// Apply U7 Lattice chip pin changes, then pass a copy edge to the U17 copy
// controller. CATCH does not depend on RUN: see the chip's equation listing,
// data/lattice/Lattice_original-BE8C.ldf, blocks A7/A2/B1. A held phase
// can pair a new address with the old byte in the U2 Apple data-in latch.
void SSCard::phase(bool high, Z180Time timestamp) {
    // U17 copy controller edges before this one act on the latches as they were.
    advance_copy(timestamp);
    const bool was_stalled = capture.stall;
    phase_high = high;
    const auto edge = capture.phase(phase_transfer, phase_decode, high, ack_selected);
    if (was_stalled && !capture.stall) ready_since = timestamp;
    if (edge.interrupt) drive_event();
    if (edge.event) ++events;
    if (edge.copy) {
        copy_address = (phase_decode.bank ? 0x10000 : 0) | phase_transfer.address;
        Z180Time const now = card_time();
        copy_capture(timestamp, now);
        // The first PHI edge after CATCH can be the current half-PHI itself.
        advance_copy(now);
    }
}

// The next bus cycle of the Apple access ends at this PH0 fall. The card does
// not stop for the PH0 rise: it changes no input of the Z180, which can see it
// only through ports $A0-$A7.
void SSCard::expect_fall(uint64_t ticks) {
    fall = ticks;
    rise_time = transfer_deadline(slot_high(ticks));
    rise_due = true;
    next_time = transfer_deadline(ticks);
    next_step = Step::fall;
}

// One physical PH0 rise. Before it, the new address alone changes nothing in
// the chip's feedback terms.
void SSCard::transfer_rise() {
    rise_due = false;
    if (!held) {
        phase_transfer = *access;
        phase_decode = capture.transfer(*access);
    }
    phase(true, rise_time);
}

// Sample the U3 Apple data-out latch at one physical fall. The access ends
// here unless RDY is low: then the same cycle comes again.
inline void SSCard::transfer_fall() {
    if (rise_due)
        transfer_rise();
    // RDY does not hold a card's access (DMA): it ends, and an event is lost.
    const bool ready = access->dma || (!capture.stall &&
        (!held || ready_since + Z180Time(0, 60'000'000'000) <= next_time));
    if (phase_decode.drive) {
        access->data = host_output;
        access->driven = true;
    }
    phase(false, next_time);
    if (ready) {
        access = nullptr;
        // The next bus cycle has another address.
        phase_transfer = {};
        phase_decode = {};
    } else if (!held) {
        held = true;
        ++stalls;
    }
}

// Run the card through this host time, for a reset or to read its state.
void SSCard::catch_up(uint64_t ticks) {
    if (access) return;
    run_through(ticks);
    advance_vga();
}

// Take one Apple access at its own PH0 edges, before the MMU completes it.
uint64_t SSCard::observe(slot_bus_transfer_t &transfer) {
    // An access that the U7 Lattice chip does not use takes no card time: on a
    // IIe these are most of the bus cycles. While the card holds IRQ low, each
    // cycle does: the Apple must see the IRQ end. RDY can stay low after a
    // card's access (DMA), and it then holds the next access of any kind.
    if (!SSCapture::uses(transfer) && !apple_irq && !capture.stall)
        return 0;
    // Virtual disk DMA may submit a whole block at one host tick. The bus
    // can carry one byte per cycle: assign those bytes successive card-side
    // event times. This does not advance the Apple clock or drop a byte.
    const uint64_t first = slot_bus_fall_at_or_after(std::max(transfer.ticks, next_transfer_tick));
    access = &transfer;
    held = false;
    expect_fall(first);
    assert(card_time() < rise_time + tick_period);
    run();
    // While RDY is low, the motherboard devices continue in step with the card.
    while (access) {
        if (held_progress) held_progress(fall);
        expect_fall(slot_bus_next_fall(fall));
        run();
    }
    next_transfer_tick = slot_bus_next_fall(fall);
    step_ticks = std::max(step_ticks, fall + TIME_STEP);
    stall_ticks += fall - first;
    return fall - first;
}

// The debugger reads the card's port as the Apple would see it, without the
// access itself: catch the card up to the current host time, then sample U3.
void SSCard::inspect(slot_bus_transfer_t &transfer, uint64_t ticks) {
    if ((transfer.address & 0xfff0) != 0xc0b0) return;
    catch_up(ticks);
    transfer.data = host_output;
    transfer.driven = true;
}
