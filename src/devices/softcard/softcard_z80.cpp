/*
 *   The bus cycles of the Z-80 SoftCard: its address map, WAIT, the refresh
 *   cycle that it gives to the CPU, and the start and stop of the Z80.
 */

#include "softcard_z80.hpp"

#include <utility>

#include "NClock.hpp"
#include "cpus/z180/Z180Disassembler.hpp"

// The Apple address of a Z80 address, with S1-1 off (manual p. 2-32).
static uint16_t apple_address(uint16_t address) {
    if (address < 0xb000) return address + 0x1000;  // $1000-$BFFF
    if (address < 0xe000) return address + 0x2000;  // $D000-$FFFF
    if (address < 0xf000) return address - 0x2000;  // $C000-$CFFF
    return address - 0xf000;                        // $0000-$0FFF
}

// MREQ and IORQ have no connection on the card, so a port is an address too.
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

// The Z80 starts one clock after the start of a bus cycle.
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
        // WAIT held the Z80 in this write. It has three more clocks.
        start_half_clock -= 5;
        write_from(0, *std::exchange(held_write, std::nullopt));
        start_half_clock -= 1;
    }
    if (on()) z80.run();
    if (on()) read_until(tick() / 14);
}

// The time of an edge of the Z80 clock since the CPU's write, in ticks of the
// 14M clock. A bus cycle has 14 ticks, and PHI0 is high in the last 7. The Z80
// has 2, 4 or 7 clocks in a bus cycle. At 2 MHz the edges are 2 ticks apart from
// the start of the bus cycle, and then the clock stays low to its end.
uint64_t SoftCard::tick(int half_clocks) const {
    const uint64_t n = z80.half_cycles() + half_clocks - start_half_clock;
    switch (z80_speed) {
    case Speed::MHZ_4: return n * 7 / 4;
    case Speed::MHZ_7: return n;
    default: return n / 4 * 14 + n % 4 * 2;
    }
}

// The first bus cycle for a signal of this time: PHI0 is not high yet.
static uint64_t first_cycle(uint64_t tick) {
    return (tick + 7) / 14;
}

// The last bus cycle of a video line has 16 ticks. The 7 MHz clock is a clock
// of the slot (7M), so the Z80 gets one more. The other clocks follow PHI0.
void SoftCard::end_cycle(uint64_t start) {
    ++bus_cycle;
    if (z80_speed == Speed::MHZ_7 && clock->get_c14m() - start == 16) start_half_clock += 2;
}

void SoftCard::read_until(uint64_t cycle) {
    while (bus_cycle < cycle) {
        const uint64_t start = clock->get_c14m();
        data = mmu->dma_read_memory(apple_address(address));
        end_cycle(start);
    }
}

// The write that stops the Z80 is the last one.
void SoftCard::write_until(uint64_t cycle, uint8_t value) {
    while (on() && bus_cycle < cycle) {
        const uint64_t start = clock->get_c14m();
        mmu->dma_write_memory(apple_address(address), value);
        end_cycle(start);
    }
}

// WAIT holds the Z80, in steps of one clock, until the bus cycle is complete.
// At 2 MHz the clock of the Z80 fits the bus, and there is no wait.
void SoftCard::wait_for(uint64_t cycle) {
    if (z80_speed == Speed::MHZ_2) return;
    while (tick() < (cycle + 1) * 14) start_half_clock -= 2;
}

// The new address comes on the bus at T1, and MREQ starts the access half a
// clock later. Returns the first bus cycle of the access.
uint64_t SoftCard::begin_access(uint16_t new_address) {
    const uint64_t cycle = first_cycle(tick(1 - int(z80.half_cycles_since_t1())));
    read_until(cycle);
    address = new_address;
    z80.stop_after_instruction();
    return cycle;
}

// The card has a latch for the byte of each bus cycle. The Z80 gets the byte of
// the last cycle that is complete when it takes the data.
uint8_t SoftCard::read(uint16_t new_address) {
    const uint64_t cycle = begin_access(new_address);
    read_until(cycle + 1);
    wait_for(cycle);
    read_until(tick() / 14);
    return data;
}

// At 2 MHz, WR is low from T2 to T3 (UM0080 pp. 9-10), where the core has its
// callback. At the other speeds MREQ without RD starts the write.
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

// The card holds R/W low until the rise of the Z80 clock after T3.
void SoftCard::write_from(uint64_t cycle, uint8_t value) {
    read_until(cycle);
    write_until(cycle + 1, value);
    wait_for(cycle);
    write_until(first_cycle(tick(1)), value);
}

void SoftCard::refresh(uint16_t new_address) {
    read_until(first_cycle(tick()));
    if (z80_speed == Speed::MHZ_2) {
        mmu->dma_refresh_cpu();
        ++bus_cycle;
    }
    address = new_address;
}

// The Apple has its I/O at Z80 addresses E000 to EFFF. They show as zero,
// because a read of the I/O can change the machine.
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
