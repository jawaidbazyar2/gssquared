/*
 *   Z-80 SoftCard in an Apple IIe: passing the bus between CPU and Z80, address
 *   map, access in every bus cycle at each speed, and debugger functions.
 */

#include "NClock.hpp"
#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "devices/softcard/softcard_z80.hpp"
#include "mmus/mmu_iie2.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

uint64_t debug_level = 0;

#define CHECK(condition) \
    do { if (!(condition)) { std::printf("line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (0)

// One bus cycle: 'r' and 'w' are a card's read and write, 'c' is a CPU cycle.
struct Cycle {
    char kind;
    uint16_t address;
    bool operator==(const Cycle &other) const { return kind == other.kind && address == other.address; }
};

struct Machine {
    std::vector<uint8_t> rom = std::vector<uint8_t>(16 * 1024);
    MMU_IIe2 mmu{256, 128 * 1024, rom.data()};
    NClockII clock;
    cpu_state cpu{PROCESSOR_65C02};
    std::unique_ptr<SoftCard> card;
    std::vector<Cycle> cycles;
    std::vector<uint64_t> times;
    // Number of bus cycles that another card holds RDY low in a CPU access.
    unsigned hold = 0;

    // 65C02 code goes to $0300, Z80 code to Apple address $1000, which is Z80
    // address 0.
    Machine(const std::vector<uint8_t> &apple, const std::vector<uint8_t> &z80, clock_mode_t mode = CLOCK_1_024MHZ)
        : clock(CLOCK_SET_US, mode) {
        mmu.set_clock(&clock);
        cpu.cpun = createCPU(PROCESSOR_65C02, &clock);
        cpu.core = cpu.cpun.get();
        cpu.set_mmu(&mmu);
        cpu.trace = false;
        card = std::make_unique<SoftCard>(&mmu, &clock, SLOT_4);
        mmu.map_c1cf_page_write_h(0xc4, {[](void *context, uint32_t, uint8_t) {
            static_cast<SoftCard *>(context)->select(); }, card.get()}, "SOFTCARD");
        load(0x0300, apple);
        load(0x1000, z80);
        cpu.pc = 0x0300;
        mmu.add_bus_observer(SLOT_5, [this](slot_bus_transfer_t &t) {
            if (t.inspect) return false;
            cycles.push_back({t.dma ? t.read ? 'r' : 'w' : 'c', t.address});
            times.push_back(clock.get_cycles());
            return !t.dma && hold && hold--;
        });
    }
    void load(uint16_t address, const std::vector<uint8_t> &bytes) {
        for (uint8_t byte : bytes) mmu.write(address++, byte);
    }
    uint8_t peek(uint16_t address) {
        MMUAccess debug(&mmu, MMU::accessor_t::DEBUGGER);
        return mmu.read(address);
    }
    // Alternate CPU batches and clock events, like the frame loop.
    void run(uint64_t count) {
        for (const uint64_t end = clock.get_cycles() + count; clock.get_cycles() < end;) {
            clock.process_due();
            cpu.cpun->execute_batch(&cpu, 4);
        }
        clock.process_due();
    }
    void run_until(bool on) {
        for (int i = 0; card->on() != on; ++i) {
            CHECK(i < 1000);
            run(1);
        }
    }
    // Bus cycles from a card's first one to its last, including the CPU cycles
    // in between.
    std::vector<Cycle> card_cycles() const {
        size_t first = 0, last = cycles.size();
        while (first < last && cycles[first].kind == 'c') ++first;
        while (last > first && cycles[last - 1].kind == 'c') --last;
        return {cycles.begin() + first, cycles.begin() + last};
    }
};

// 65C02: LDA #$77, STA $C400 (starts the Z80), STA $0211, JMP to itself.
static const std::vector<uint8_t> START = {0xa9, 0x77, 0x8d, 0x00, 0xc4, 0x8d, 0x11, 0x02, 0x4c, 0x08, 0x03};

static void check_cycles(clock_mode_t mode, SoftCard::Speed speed, const std::vector<Cycle> &expected) {
    // Z80: LD A,55H; LD (0F210H),A; LD (0E400H),A. This last write stops the
    // Z80.
    Machine m(START, {0x3e, 0x55, 0x32, 0x10, 0xf2, 0x32, 0x00, 0xe4}, mode);
    m.card->set_speed(speed);
    m.run(60);
    CHECK(m.card_cycles() == expected);
    CHECK(m.peek(0x0210) == 0x55 && m.peek(0x0211) == 0x77 && !m.card->on());
    // Every bus cycle has one access. A card's first cycle comes right after
    // the write that starts it, and the CPU continues right after its last one.
    size_t write = 0;
    while (!(m.cycles[write] == Cycle{'c', 0xc400})) ++write;
    CHECK(m.cycles[write + 1] == expected[0] && (m.cycles[write + 1 + expected.size()] == Cycle{'c', 0x0305}));
    for (size_t i = 0; i <= expected.size(); ++i) CHECK(m.times[write + 1 + i] == m.times[write] + 1 + i);
}

static void check_speeds(clock_mode_t mode) {
    check_cycles(mode, SoftCard::Speed::MHZ_2, {
        {'r', 0x1000}, {'c', 0x0305}, {'r', 0x1001}, {'r', 0x1001},
        {'r', 0x1002}, {'c', 0x0305}, {'r', 0x1003}, {'r', 0x1004}, {'r', 0x1004}, {'w', 0x0210},
        {'r', 0x1005}, {'c', 0x0305}, {'r', 0x1006}, {'r', 0x1006}, {'r', 0x1007}, {'r', 0xc400}, {'w', 0xc400},
    });
    // At 4 MHz the CPU gets no cycles. After an opcode fetch, the next access
    // is too late for the next bus cycle, which then reads the refresh address.
    check_cycles(mode, SoftCard::Speed::MHZ_4, {
        {'r', 0x1000}, {'r', 0x1000}, {'r', 0x1001},
        {'r', 0x1002}, {'r', 0x1001}, {'r', 0x1003}, {'r', 0x1004}, {'w', 0x0210},
        {'r', 0x1005}, {'r', 0x1002}, {'r', 0x1006}, {'r', 0x1007}, {'w', 0xc400},
    });
    check_cycles(mode, SoftCard::Speed::MHZ_7, {
        {'r', 0x1000}, {'r', 0x1001},
        {'r', 0x1002}, {'r', 0x1003}, {'r', 0x1004}, {'w', 0x0210},
        {'r', 0x1005}, {'r', 0x1006}, {'r', 0x1007}, {'w', 0xc400},
    });
}

// Change the speed while the Z80 runs. ADD HL,BC takes 11 clocks, which is 5.5
// bus cycles at 2 MHz. At 4 and 7 MHz, WAIT rounds that to 3 and 2 whole bus
// cycles.
static void check_speed_change() {
    Machine m(START, std::vector<uint8_t>(4096, 0x09));
    m.run_until(true);
    const auto check = [&m](SoftCard::Speed speed, uint64_t cycles) {
        m.card->set_speed(speed);
        CHECK(m.card->speed() == speed);
        m.cpu.cpun->execute_batch(&m.cpu, 1);
        const uint64_t start = m.clock.get_cycles();
        const size_t accesses = m.cycles.size();
        for (int i = 0; i < 100; ++i) m.cpu.cpun->execute_batch(&m.cpu, 1);
        CHECK(m.clock.get_cycles() - start == cycles && m.cycles.size() - accesses == cycles);
    };
    check(SoftCard::Speed::MHZ_7, 200);
    check(SoftCard::Speed::MHZ_4, 300);
    check(SoftCard::Speed::MHZ_2, 550);
}

// Debugger reads use Z80 addresses, take no bus cycle, and never touch Apple
// I/O.
static void check_debugger() {
    Machine m(START, {0x3a, 0x34, 0x12, 0xed, 0x4c, 0x18, 0xf9});
    m.load(0x0210, {0x5a});
    m.run_until(true);
    const auto cycles = m.cycles;
    const uint64_t time = m.clock.get_c14m();
    bool io = false;
    m.mmu.set_C0XX_read_handler(0xc0a0, {[](void *context, uint32_t) -> uint8_t { *static_cast<bool *>(context) = true; return 0xff; }, &io});
    CHECK(m.card->peek(0x0002) == 0x12 && m.card->peek(0xf210) == 0x5a && m.card->peek(0xe0a0) == 0 && !io);
    uint16_t pc = 0;
    const auto lines = m.card->list(pc, 3);
    CHECK(pc == 7 && lines[0] == "0000  3A 34 12     ld    a,($1234)" && lines[1] == "0003  ED 4C        neg" &&
          lines[2] == "0005  18 F9        jr    $0000");
    const std::unique_ptr<DebugFormatter> panel(m.card->debug());
    CHECK(panel->getLines().size() == 11 && panel->getLines()[0].find("Z80 runs  2 MHz") == 0);
    CHECK(m.cycles == cycles && m.clock.get_c14m() == time);
    // One debugger step is one Z80 instruction.
    const uint16_t before = pc = m.card->state().pc;
    m.card->list(pc, 1);
    m.cpu.cpun->execute_next(&m.cpu);
    CHECK(pc > before && m.card->state().pc == pc && m.card->on());
}


static void check_map() {
    // LD A,(n234H) for n = 0 to F, then a write that stops the Z80.
    std::vector<uint8_t> z80;
    for (int page = 0; page < 16; ++page) z80.insert(z80.end(), {0x3a, 0x34, uint8_t(page << 4 | 2)});
    z80.insert(z80.end(), {0x32, 0x00, 0xe4});
    Machine m(START, z80);
    m.run(400);
    std::vector<uint16_t> seen;
    for (const Cycle &cycle : m.card_cycles())
        if (cycle.kind == 'r' && (cycle.address & 0xfff) == 0x234 && (seen.empty() || seen.back() != cycle.address))
            seen.push_back(cycle.address);
    CHECK((seen == std::vector<uint16_t>{0x1234, 0x2234, 0x3234, 0x4234, 0x5234, 0x6234, 0x7234, 0x8234, 0x9234,
                                         0xa234, 0xb234, 0xd234, 0xe234, 0xf234, 0xc234, 0x0234}));
}

static void check_ports() {
    // LD A,0F2H; IN A,(20H); OUT (30H),A; LD (0E400H),A. Ports are memory
    // addresses with A as the high byte.
    Machine m(START, {0x3e, 0xf2, 0xdb, 0x20, 0xd3, 0x30, 0x32, 0x00, 0xe4});
    m.load(0x0220, {0xf2});
    m.run(80);
    const auto cycles = m.card_cycles();
    const std::vector<Cycle> expected = {
        {'r', 0x1000}, {'c', 0x0305}, {'r', 0x1001}, {'r', 0x1001},
        {'r', 0x1002}, {'c', 0x0305}, {'r', 0x1003}, {'r', 0x0220}, {'r', 0x0220},
        {'r', 0x1004}, {'c', 0x0305}, {'r', 0x1005}, {'r', 0x1005}, {'w', 0x0230}, {'w', 0x0230},
    };
    CHECK(cycles.size() > expected.size());
    CHECK(std::equal(expected.begin(), expected.end(), cycles.begin()));
    CHECK(m.peek(0x0230) == 0xf2);
}

static void check_wait() {
    // Z80: LD HL,1234H; LD (0E400H),HL; LD (0F210H),A; HALT. Writing the first
    // byte of LD (nn),HL stops the Z80, and WAIT holds it in the write of the
    // second. After the next start that write comes first and stops the Z80
    // again.
    Machine m({0x8d, 0x00, 0xc4, 0xee, 0x20, 0x02, 0x4c, 0x00, 0x03},
              {0x21, 0x34, 0x12, 0x22, 0x00, 0xe4, 0x32, 0x10, 0xf2, 0x76});
    m.load(0x0210, {0});
    m.load(0x0220, {0});
    m.run_until(true);
    m.run_until(false);
    CHECK(m.card->state().hl == 0x1234 && m.peek(0x0220) == 0);
    m.cycles.clear();
    m.run_until(true);
    CHECK(m.peek(0x0220) == 1);
    m.run_until(false);
    CHECK((m.card_cycles() == std::vector<Cycle>{{'w', 0xc401}}));
    CHECK(m.peek(0x0210) == 0);
    // A halted Z80 keeps the bus. A reset stops the card, and the Z80 starts again at
    // address 0.
    m.run(400);
    CHECK(m.card->on() && m.card->state().halt && m.peek(0x0210) == 0xff);
    m.card->reset();
    CHECK(!m.card->on() && m.card->state().pc == 0 && !m.card->state().halt);
}

// While the Z80 has the bus, one Z80 instruction runs instead of each CPU
// batch. Another card's RDY doesn't stop the Z80.
static void check_batch() {
    Machine m(START, std::vector<uint8_t>(512)); // NOP
    m.run_until(true);
    for (const unsigned hold : {0, 40}) {
        m.cycles.clear();
        m.hold = hold;
        const uint64_t start = m.clock.get_cycles();
        for (int i = 0; i < 32; ++i) CHECK(m.cpu.cpun->execute_batch(&m.cpu, 128) == 1);
        CHECK(m.cycles.size() == 64 && m.clock.get_cycles() == start + 64 && m.card->on());
    }
    // A reset from a clock event stops the Z80 after its current instruction.
    m.clock.c14m.schedule_after(C14mTicks{100}, [](uint64_t, void *context) {
        auto &m = *static_cast<Machine *>(context);
        CHECK(m.cpu.batch_exit);
        m.cpu.reset_asserted = 1;
        m.cpu.after_batch([&m] {
            m.cpu.reset();
            m.card->reset();
        });
    }, 1, &m);
    m.run(20);
    CHECK(!m.card->on() && m.card->state().pc == 0);
}

// Here the Z80 starts another card that uses DMA. With switch S1-2 off the
// SoftCard keeps the bus, so a card in any other slot waits until the Z80 stops
// (SoftCard manual p. 2-34), then gets the bus before the CPU.
static void check_other_card(SlotType_t slot) {
    // LD (0E0xxH),A; LD (0F210H),A; LD (0E400H),A
    Machine m(START, {0x32, uint8_t(0x80 + 16 * slot), 0xe0, 0x32, 0x10, 0xf2, 0x32, 0x00, 0xe4});
    static MMU *mmu;
    static SlotType_t other;
    mmu = &m.mmu;
    other = slot;
    m.mmu.set_C0XX_write_handler(0xc080 + 16 * slot, {[](void *, uint32_t, uint8_t) { mmu->assert_dma(other); }, nullptr});
    m.mmu.set_dma_handler(slot, [] {
        mmu->dma_write_memory(0x0212, 0x99);
        mmu->deassert_dma(other);
    });
    m.run(80);
    const auto cycles = m.card_cycles();
    CHECK(cycles.size() > 2 && (cycles[cycles.size() - 2] == Cycle{'w', 0xc400}) && (cycles.back() == Cycle{'w', 0x0212}));
    CHECK(m.peek(0x0212) == 0x99 && m.peek(0x0211) == 0x77 && !m.mmu.dma_asserted());
}

int main() {
    for (const auto mode : {CLOCK_1_024MHZ, CLOCK_2_8MHZ, CLOCK_14_3MHZ}) check_speeds(mode);
    check_speed_change();
    check_debugger();
    check_map();
    check_ports();
    check_wait();
    check_batch();
    check_other_card(SLOT_2);
    check_other_card(SLOT_7);
    std::printf("SoftCard OK\n");
    return 0;
}
