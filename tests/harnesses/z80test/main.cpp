/*
 *   The Z80 option of the Z180 core: the clocks of each kind of instruction,
 *   the clocks at which it uses the bus, interrupts, HALT, and the
 *   instructions that Zilog does not document.
 *
 *   Sources: Zilog UM008011 (UM0080), the instruction descriptions and pp. 8-18;
 *   Sean Young, "The Undocumented Z80 Documented".
 *
 *   With an argument it runs a CP/M program, for example ZEXALL.COM, and
 *   prints its text.
 */

#include "cpus/z180/Z180.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <utility>
#include <vector>

#define CHECK(condition) \
    do { if (!(condition)) { std::printf("line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (0)

struct Access {
    char kind;       // r, w, i (IN), o (OUT)
    unsigned clock;  // The clock of its T1, from the start of the program.
    uint16_t address;
    bool operator==(const Access &o) const { return kind == o.kind && clock == o.clock && address == o.address; }
};

struct Machine {
    uint8_t memory[0x10000] = {};
    std::vector<Access> accesses;
    std::vector<std::pair<unsigned, uint16_t>> refreshes; // Clock and address
    uint8_t in = 0x5a;
    std::unique_ptr<Z80> cpu;
    unsigned instructions = 0;

    explicit Machine(const std::vector<uint8_t> &program, bool each_edge = false) {
        std::copy(program.begin(), program.end(), memory);
        const auto add = [this](char kind, uint16_t address) {
            accesses.push_back({kind, unsigned(cpu->half_cycles() - cpu->half_cycles_since_t1()) / 2, address});
        };
        Z80::Bus bus;
        bus.memory_read = [this, add](uint32_t a) { add('r', uint16_t(a)); return memory[a]; };
        bus.memory_write = [this, add](uint32_t a, uint8_t d) { add('w', uint16_t(a)); memory[a] = d; };
        bus.io_read = [this, add](uint16_t a) { add('i', a); return in; };
        bus.io_write = [add](uint16_t a, uint8_t) { add('o', a); };
        bus.refresh = [this](uint16_t a) { refreshes.push_back({unsigned(cpu->cycles()), a}); };
        bus.irq_ack = [this] { return uint32_t(in); };
        cpu = std::make_unique<Z80>(bus, 4'000'000);
        cpu->trace = [this](const Z80::State &) {
            if (--instructions == 0) cpu->stop_after_instruction();
        };
        // An observer stops the core at each clock edge.
        if (each_edge) cpu->set_cycle_observer([](uint64_t, uint8_t, uint8_t, uint32_t, uint8_t) {});
    }

    // Run some instructions. Returns their clocks.
    unsigned run(unsigned count = 1) {
        const uint64_t start = cpu->cycles();
        instructions = count;
        cpu->run();
        return unsigned(cpu->cycles() - start);
    }
    Z80::State state() const { return cpu->get_state(); }
    template <typename Change> void change(Change &&change) {
        auto s = state();
        change(s);
        cpu->set_state(s);
    }
};

// Each kind of instruction, with its clocks. F is $FF: the conditions C, Z, PE
// and M are true. BC is $0201, HL $4000, IX $5000, SP $6000.
static void check_clocks() {
    static const struct { std::vector<uint8_t> program; unsigned clocks; } tests[] = {
        {{0x00}, 4}, {{0x01, 1, 2}, 10}, {{0x02}, 7}, {{0x03}, 6}, {{0x04}, 4}, {{0x06, 1}, 7}, {{0x08}, 4},
        {{0x09}, 11}, {{0x0a}, 7}, {{0x10, 2}, 13}, {{0x18, 2}, 12}, {{0x20, 2}, 7}, {{0x28, 2}, 12},
        {{0x22, 0, 0x40}, 16}, {{0x2a, 0, 0x40}, 16}, {{0x32, 0, 0x40}, 13}, {{0x3a, 0, 0x40}, 13},
        {{0x34}, 11}, {{0x35}, 11}, {{0x36, 1}, 10}, {{0x41}, 4}, {{0x46}, 7}, {{0x70}, 7}, {{0x80}, 4}, {{0x86}, 7},
        {{0xc0}, 5}, {{0xc8}, 11}, {{0xc9}, 10}, {{0xc1}, 10}, {{0xc5}, 11}, {{0xc7}, 11}, {{0xc3, 0, 0}, 10},
        {{0xc2, 0, 0}, 10}, {{0xca, 0, 0}, 10}, {{0xcd, 0, 0}, 17}, {{0xc4, 0, 0}, 10}, {{0xcc, 0, 0}, 17},
        {{0xc6, 1}, 7}, {{0xd3, 1}, 11}, {{0xdb, 1}, 11}, {{0xe3}, 19}, {{0xe9}, 4}, {{0xeb}, 4}, {{0xf9}, 6},
        {{0xcb, 0x00}, 8}, {{0xcb, 0x06}, 15}, {{0xcb, 0x46}, 12}, {{0xcb, 0xc6}, 15},
        {{0xed, 0x40}, 12}, {{0xed, 0x41}, 12}, {{0xed, 0x42}, 15}, {{0xed, 0x43, 0, 0x40}, 20}, {{0xed, 0x44}, 8},
        {{0xed, 0x45}, 14}, {{0xed, 0x46}, 8}, {{0xed, 0x47}, 9}, {{0xed, 0x4b, 0, 0x40}, 20}, {{0xed, 0x4d}, 14},
        {{0xed, 0x57}, 9}, {{0xed, 0x67}, 18}, {{0xed, 0xa0}, 16}, {{0xed, 0xa1}, 16}, {{0xed, 0xa2}, 16},
        {{0xed, 0xa3}, 16}, {{0xed, 0xb0}, 21}, {{0xed, 0xb1}, 21}, {{0xed, 0xb2}, 21}, {{0xed, 0xb3}, 21},
        {{0xdd, 0x09}, 15}, {{0xdd, 0x21, 0, 0x50}, 14}, {{0xdd, 0x22, 0, 0x40}, 20}, {{0xdd, 0x23}, 10},
        {{0xdd, 0x34, 1}, 23}, {{0xdd, 0x36, 1, 2}, 19}, {{0xdd, 0x46, 1}, 19}, {{0xdd, 0x70, 1}, 19},
        {{0xdd, 0x86, 1}, 19}, {{0xdd, 0xe1}, 14}, {{0xdd, 0xe3}, 23}, {{0xdd, 0xe5}, 15}, {{0xdd, 0xe9}, 8},
        {{0xdd, 0xf9}, 10}, {{0xdd, 0xcb, 1, 0x06}, 23}, {{0xdd, 0xcb, 1, 0x46}, 20}, {{0xdd, 0xcb, 1, 0xc6}, 23},
        // A prefix without a function takes 4 clocks. An undefined ED opcode takes 8.
        {{0xdd, 0x00}, 8}, {{0xed, 0x00}, 8}, {{0xed, 0xff}, 8},
    };
    for (const auto &test : tests)
        for (const bool each_edge : {false, true}) {
            Machine m(test.program, each_edge);
            m.change([](Z80::State &s) {
                s.af = 0xffff; s.bc = 0x0201; s.hl = 0x4000; s.ix = 0x5000; s.sp = 0x6000;
            });
            const unsigned clocks = m.run();
            if (clocks == test.clocks) continue;
            std::printf("opcode %02x: %u clocks, not %u\n", test.program[0], clocks, test.clocks);
            std::exit(1);
        }
}

// The clocks at which an instruction uses the bus.
static void check_bus() {
    for (const bool each_edge : {false, true}) {
        const auto uses = [each_edge](std::vector<uint8_t> program, std::vector<Access> expected) {
            Machine m(program, each_edge);
            m.change([](Z80::State &s) { s.af = 0x12ff; s.bc = 0x0234; s.hl = 0x4000; s.ix = 0x5000; s.sp = 0x6000; });
            m.run();
            return m.accesses == expected;
        };
        CHECK(uses({0x34}, {{'r', 0, 0}, {'r', 4, 0x4000}, {'w', 8, 0x4000}}));
        CHECK(uses({0xcd, 0, 0x30}, {{'r', 0, 0}, {'r', 4, 1}, {'r', 7, 2}, {'w', 11, 0x5fff}, {'w', 14, 0x5ffe}}));
        CHECK(uses({0xd3, 0x56}, {{'r', 0, 0}, {'r', 4, 1}, {'o', 7, 0x1256}}));
        CHECK(uses({0xed, 0x78}, {{'r', 0, 0}, {'r', 4, 1}, {'i', 8, 0x0234}}));
        CHECK(uses({0xdd, 0x36, 1, 2}, {{'r', 0, 0}, {'r', 4, 1}, {'r', 8, 2}, {'r', 11, 3}, {'w', 16, 0x5001}}));
        CHECK(uses({0xdd, 0xcb, 1, 6}, {{'r', 0, 0}, {'r', 4, 1}, {'r', 8, 2}, {'r', 11, 3}, {'r', 16, 0x5001}, {'w', 20, 0x5001}}));

        // A refresh at T3 of each opcode fetch. R counts in its low 7 bits.
        Machine m({0xdd, 0x36, 1, 2}, each_edge);
        m.change([](Z80::State &s) { s.i = 0x37; s.r = 0xff; });
        m.run();
        CHECK((m.refreshes == std::vector<std::pair<unsigned, uint16_t>>{{2, 0x37ff}, {6, 0x3780}}));
    }
}

// The core samples the pins in the last clock of an instruction. A run that
// starts with an interrupt also does the first instruction of the service.
static void check_interrupts() {
    {   // Mode 1. EI permits the interrupt after the next instruction.
        Machine m({0xed, 0x56, 0xfb, 0x00, 0x00});
        m.cpu->set_input(Z80::Input::INT0, true);
        m.run(3);
        CHECK(m.state().pc == 4 && m.state().iff1 == 1);
        const uint8_t r = m.state().r;
        CHECK(m.run() == 13 + 4 && m.state().pc == 0x39 && m.state().iff1 == 0 && m.state().iff2 == 0);
        CHECK(m.state().r == r + 2);
    }
    {   // Mode 0: the instruction on the data bus, here RST 28H.
        Machine m({0xfb, 0x00});
        m.in = 0xef;
        m.cpu->set_input(Z80::Input::INT0, true);
        m.run(2);
        CHECK(m.run() == 13 + 4 && m.state().pc == 0x29);
    }
    {   // Mode 2: a table of addresses.
        Machine m({0xed, 0x5e, 0xfb, 0x00});
        m.memory[0x3710] = 0x34;
        m.memory[0x3711] = 0x12;
        m.in = 0x10;
        m.change([](Z80::State &s) { s.i = 0x37; });
        m.cpu->set_input(Z80::Input::INT0, true);
        m.run(3);
        CHECK(m.run() == 19 + 4 && m.state().pc == 0x1235);
    }
    {   // NMI (non-maskable interrupt) ends HALT after its 4 clocks. RETN restores IFF1.
        Machine m({0xfb, 0x76});
        m.memory[0x66] = 0xed;
        m.memory[0x67] = 0x45;
        m.run(2);
        CHECK(m.cpu->halted());
        m.cpu->set_input(Z80::Input::NMI, true);
        CHECK(m.run() == 4 + 11 + 14 && !m.cpu->halted() && m.state().pc == 2 && m.state().iff1 == 1);
    }
}

static void check_undocumented() {
    const auto after = [](std::vector<uint8_t> program, unsigned count = 1) {
        Machine m(program);
        m.change([](Z80::State &s) { s.af = 0x8100; s.bc = 0x1122; s.hl = 0x4000; s.ix = 0x5060; s.iy = 0x7080; });
        m.memory[0x5061] = 0x41;
        m.run(count);
        return m.state();
    };
    CHECK(after({0xcb, 0x37}).af >> 8 == 0x03);             // SLL A
    CHECK(after({0xdd, 0x7c}).af >> 8 == 0x50);             // LD A,IXH
    CHECK(after({0xfd, 0x7d}).af >> 8 == 0x80);             // LD A,IYL
    CHECK(after({0xdd, 0x26, 0x33}).ix == 0x3360);          // LD IXH,33H
    CHECK(after({0xdd, 0xcb, 1, 0x00}).bc >> 8 == 0x82);    // RLC (IX+1),B
    CHECK(after({0xed, 0x7c}).af >> 8 == 0x7f);             // NEG at ED 7C
    CHECK(after({0xed, 0x00}).pc == 2);                     // No operation
    // The last of some prefixes counts, and no interrupt comes between them.
    Machine m({0xed, 0x56, 0xfb, 0x00, 0xdd, 0xfd, 0xdd, 0x23});
    m.run(3);
    CHECK(m.run() == 8);
    m.cpu->set_input(Z80::Input::INT0, true);
    const uint16_t ix = m.state().ix;
    CHECK(m.run(2) == 10 && m.state().ix == uint16_t(ix + 1) && m.state().pc == 8);
    m.run();
    CHECK(m.state().pc == 0x39);
}

static int run_cpm(const char *path) {
    Machine m({});
    std::FILE *file = std::fopen(path, "rb");
    if (!file) {
        std::perror(path);
        return 1;
    }
    std::fread(m.memory + 0x100, 1, 0xe000, file);
    std::fclose(file);
    // The program calls address 5 to print, and address 0 ends it.
    const uint8_t at_0[] = {0xd3, 0x00, 0, 0, 0, 0xc3, 0x00, 0xf0};
    std::copy(std::begin(at_0), std::end(at_0), m.memory);
    m.memory[0xf000] = 0xd3;
    m.memory[0xf001] = 0x01;
    m.memory[0xf002] = 0xc9;
    bool done = false;
    Z80::Bus bus;
    bus.memory_read = [&](uint32_t a) { return m.memory[a]; };
    bus.memory_write = [&](uint32_t a, uint8_t d) { m.memory[a] = d; };
    std::unique_ptr<Z80> cpu;
    bus.io_write = [&](uint16_t port, uint8_t) {
        if (!(port & 1)) {
            done = true;
            cpu->stop_after_instruction();
            return;
        }
        const auto s = cpu->get_state();
        if ((s.bc & 0xff) == 2) std::putchar(s.de & 0xff);
        if ((s.bc & 0xff) == 9)
            for (uint16_t a = s.de; m.memory[a] != '$'; ++a) std::putchar(m.memory[a]);
        std::fflush(stdout);
    };
    cpu = std::make_unique<Z80>(bus, 4'000'000);
    auto s = cpu->get_state();
    s.pc = 0x100;
    cpu->set_state(s);
    while (!done) cpu->run();
    std::putchar('\n');
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) return run_cpm(argv[1]);
    check_clocks();
    check_bus();
    check_interrupts();
    check_undocumented();
    std::printf("Z80 OK\n");
    return 0;
}
