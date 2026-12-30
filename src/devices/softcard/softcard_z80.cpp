/*
 *   Z-80 SoftCard bus cycles. read() and write() are called by the Z80 core at
 *   the clock edge where an access moves its data, refresh() at the start of
 *   the refresh in an opcode fetch. Each call then makes the bus cycles that
 *   passed up to that edge.
 */

#include "softcard_z80.hpp"

#include <utility>

#include "NClock.hpp"
#include "cpus/z180/Z180Disassembler.hpp"

// Apple address for a Z80 address, with switch S1-1 off (SoftCard manual p.
// 2-32).
static uint16_t apple_address(uint16_t address) {
    if (address < 0xb000) return address + 0x1000;  // $1000-$BFFF
    if (address < 0xe000) return address + 0x2000;  // $D000-$FFFF
    if (address < 0xf000) return address - 0x2000;  // $C000-$CFFF
    return address - 0xf000;                        // $0000-$0FFF
}

// SoftCards don't use MREQ or IORQ (schematic), so IN and OUT access memory at
// the 16-bit port address.
SoftCard::SoftCard(MMU *mmu, NClock *clock, SlotType_t slot, Speed speed)
    : mmu(mmu), clock(clock), slot(slot), z80_speed(speed),
      z80({[this](uint32_t memory) { return read(uint16_t(memory)); },
           [this](uint32_t memory, uint8_t value) { write(uint16_t(memory), value); },
           [this](uint16_t port) { return read(port); },
           [this](uint16_t port, uint8_t value) { write(port, value); },
           [this](uint16_t refresh_address) { refresh(refresh_address); }}) {
    mmu->set_dma_handler(slot, [this] { run_instruction(); });
}

void SoftCard::select() {
    if (on()) {
        mmu->deassert_dma(slot);
        return;
    }
    mmu->assert_dma(slot);
    start();
}

// WAIT ends in the first bus cycle that has the Z80's address (manual p. 2-31).
// A Z80 continues one clock after the start of that cycle.
void SoftCard::start() {
    start_half_clock = z80.half_cycles() - 2;
    bus_cycle = 0;
}

void SoftCard::set_speed(Speed speed) {
    z80_speed = speed;
    start();
}

void SoftCard::reset() {
    mmu->deassert_dma(slot);
    held_write.reset();
    z80.reset();
}

void SoftCard::run_instruction() {
    if (held_write) {
        // This write's three clocks have already run in the core. Add them to
        // the time here: five half clocks up to the data, one after it.
        start_half_clock -= 5;
        write_from(0, *std::exchange(held_write, std::nullopt));
        start_half_clock -= 1;
    }
    if (on()) z80.run();
    if (on()) read_until(tick() / 14);
}

// Time of a Z80 clock edge in ticks of the 14M clock, counting every bus cycle
// since start() as 14 ticks. half_clocks selects an edge before or after the
// current one. PHI0 is high in the last 7 ticks of a bus cycle. A bus cycle has
// 2, 4 or 7 Z80 clocks. At 2 MHz their edges are at ticks 0, 2, 4 and 6, then
// the clock stays low to the end of the bus cycle (manual p. 2-30).
uint64_t SoftCard::tick(int half_clocks) const {
    const uint64_t n = z80.half_cycles() + half_clocks - start_half_clock;
    switch (z80_speed) {
    case Speed::MHZ_4: return n * 7 / 4;
    case Speed::MHZ_7: return n;
    default: return n / 4 * 14 + n % 4 * 2;
    }
}

// First bus cycle for an address or write that arrives at this tick. It has to
// arrive before PHI0 goes high.
static uint64_t first_cycle(uint64_t tick) {
    return (tick + 7) / 14;
}

// A video line's last bus cycle has 16 ticks. At 7 MHz the Z80 runs on the
// slot's 7M clock, so it gets one more clock in that cycle. Clocks for 2 and 4
// MHz restart in every bus cycle.
void SoftCard::end_cycle(uint64_t start) {
    ++bus_cycle;
    if (z80_speed == Speed::MHZ_7 && clock->get_c14m() - start == 16) start_half_clock += 2;
}

// Make the bus cycles before this one, each as a read of the address on the
// bus.
void SoftCard::read_until(uint64_t cycle) {
    while (bus_cycle < cycle) {
        const uint64_t start = clock->get_c14m();
        data = mmu->dma_read_memory(apple_address(address));
        end_cycle(start);
    }
}

// Make the bus cycles before this one, each as a write of value. A write to the
// card's page stops the Z80 and gives the CPU the bus.
void SoftCard::write_until(uint64_t cycle, uint8_t value) {
    while (on() && bus_cycle < cycle) {
        const uint64_t start = clock->get_c14m();
        mmu->dma_write_memory(apple_address(address), value);
        end_cycle(start);
    }
}

// WAIT holds the Z80, one clock at a time, until this bus cycle is complete. At
// 2 MHz the Z80 clock fits the bus, so there is no wait.
void SoftCard::wait_for(uint64_t cycle) {
    if (z80_speed == Speed::MHZ_2) return;
    while (tick() < (cycle + 1) * 14) start_half_clock -= 2;
}

// Put a new address on the bus and return the first bus cycle of its access. A
// Z80 changes the address at T1. At 4 and 7 MHz the access starts with MREQ,
// half a clock later. At 2 MHz both are in the same bus cycle.
uint64_t SoftCard::begin_access(uint16_t new_address) {
    const uint64_t cycle = first_cycle(tick(1 - int(z80.half_cycles_since_t1())));
    read_until(cycle);
    address = new_address;
    z80.stop_after_instruction();
    return cycle;
}

// A latch (U15, manual p. 2-33) keeps the byte of every bus cycle. When the Z80
// takes the data, it gets the byte of the last completed bus cycle.
uint8_t SoftCard::read(uint16_t new_address) {
    const uint64_t cycle = begin_access(new_address);
    read_until(cycle + 1);
    wait_for(cycle);
    read_until(tick() / 14);
    return data;
}

// At 2 MHz a write starts with WR, when T2 falls (UM0080 pp. 9-10), so any bus
// cycle before that still reads. At 4 and 7 MHz it starts with MREQ, because RD
// stays high.
void SoftCard::write(uint16_t new_address, uint8_t value) {
    if (!on()) {
        address = new_address;
        held_write = value;
        return;
    }
    const uint64_t t2 = first_cycle(tick(3 - int(z80.half_cycles_since_t1())));
    const uint64_t cycle = begin_access(new_address);
    write_from(z80_speed == Speed::MHZ_2 ? t2 : cycle, value);
}

// R/W stays low until the Z80 clock rises after T3 (schematic), so a long
// write, as in an OUT, can take two bus cycles.
void SoftCard::write_from(uint64_t cycle, uint8_t value) {
    read_until(cycle);
    write_until(cycle + 1, value);
    wait_for(cycle);
    write_until(first_cycle(tick(1)), value);
}

// At 2 MHz, the card gives the CPU one bus cycle during the refresh of an
// opcode fetch (manual pp. 2-33 to 2-34). At other speeds, the bus reads the
// refresh address.
void SoftCard::refresh(uint16_t new_address) {
    read_until(first_cycle(tick()));
    if (z80_speed == Speed::MHZ_2) {
        mmu->dma_refresh_cpu();
        ++bus_cycle;
    }
    address = new_address;
}

// Apple I/O is at Z80 addresses E000 to EFFF. Show it as zero, because reading
// I/O can change the state of the machine.
uint8_t SoftCard::peek(uint16_t z80_address) const {
    const uint16_t apple = apple_address(z80_address);
    return (apple & 0xf000) == 0xc000 ? 0 : mmu->dma_peek_memory(apple);
}

std::vector<std::string> SoftCard::list(uint16_t &pc, unsigned count) const {
    return Z180Disassembler::list(pc, count, [this](uint16_t z80_address) { return peek(z80_address); }, true);
}

DebugFormatter *SoftCard::debug() const {
    static const char *const speeds[] = {"2 MHz", "4 MHz", "7 MHz"};
    const auto s = z80.get_state();
    auto *f = new DebugFormatter();
    f->addLine("Z80 %s  %s  PC %04X  SP %04X  IM %d  IFF %d%s", on() ? "runs" : "waits", speeds[int(z80_speed)], s.pc, s.sp,
               s.im, s.iff1, s.halt ? "  HALT" : "");
    f->addLine("AF %04X  BC %04X  DE %04X  HL %04X  IX %04X  IY %04X", s.af, s.bc, s.de, s.hl, s.ix, s.iy);
    f->addLine("AF'%04X  BC'%04X  DE'%04X  HL'%04X  I %02X  R %02X", s.af2, s.bc2, s.de2, s.hl2, s.i, s.r);
    uint16_t pc = s.pc;
    for (const auto &line : list(pc, 8)) f->addLine(line);
    return f;
}
