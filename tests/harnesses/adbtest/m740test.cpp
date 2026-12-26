#include "M5074x.hpp"
#include "M740Opcodes.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

using CPU = m740::M5074x;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    std::exit(1); \
} } while (false)

static CPU program(std::initializer_list<uint8_t> bytes) {
    std::array<uint8_t, 4096> image{};
    std::copy(bytes.begin(), bytes.end(), image.begin());
    image[0xFFF] = 0xF0; // Reset at $F000
    image[0xFF4] = 0x20;
    image[0xFF5] = 0xF0; // BRK handler at $F020
    image[0x020] = 0x40; // RTI
    image[0xF13] = 0x60; // Special-page RTS
    CPU cpu;
    CHECK(cpu.load_rom(image.data(), image.size()));
    return cpu;
}

static void core_tests() {
    CPU empty;
    CHECK(!empty.load_rom(nullptr, 4096));
    CHECK(empty.run_until(100) == CPU::State::NoRom);
    auto cpu = program({0xA2,0x5F, 0x9A, 0x32, 0x08, 0x12, 0x28, 0x22,0x13,
                        0x00,0xEA, 0x42});
    CHECK(cpu.step() == 2 && cpu.step() == 2 && cpu.regs().s == 0x5F);
    CHECK(cpu.step() == 2 && cpu.step() == 3 && (cpu.read(0x5F) & CPU::T));
    CHECK(cpu.step() == 2 && !(cpu.regs().p & CPU::T));
    CHECK(cpu.step() == 4 && (cpu.regs().p & CPU::T));
    CHECK(cpu.step() == 5 && cpu.regs().pc == 0x1F13);
    CHECK(cpu.read(0x5F) == 0xF0 && cpu.read(0x5E) == 8);
    CHECK(cpu.step() == 6 && cpu.regs().pc == 0xF009);
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF020);
    CHECK(cpu.read(0x5D) == (CPU::T | CPU::I | CPU::B));
    CHECK(cpu.step() == 6 && cpu.regs().pc == 0xF00B && cpu.regs().s == 0x5F);
    CHECK(cpu.run_until(100) == CPU::State::Stopped && cpu.step() == 0);
    cpu.power_on();
    CHECK(cpu.cycles() == 0 && cpu.regs().pc == 0xF000 && !cpu.read(0x5F));
    cpu.write(0xE001, 0xAB);
    cpu.write(0xF000, 0);
    cpu.write(0x60, 0);
    CHECK(cpu.read(1) == 0xAB && cpu.read(0x1000) == 0xA2 && cpu.read(0x60) == 0xFF);

    // All seven T-mode operations, including non-destructive CMP.
    cpu = program({0xA9,0xAB, 0xA2,0x20, 0x32, 0xA9,0x7F, 0x69,1, 0x09,3,
                   0x29,0x0F, 0x49,1, 0xC9,2, 0xE9,3, 0x12, 0x1A, 0x3A});
    cpu.run_until(5);
    CHECK(cpu.cycles() == 6);
    cpu.run_until(6);
    CHECK(cpu.cycles() == 6);
    CHECK(cpu.step() == 4 && cpu.read(0x20) == 0x7F);
    CHECK(cpu.step() == 5 && cpu.read(0x20) == 0x80 && (cpu.regs().p & CPU::V));
    CHECK(cpu.step() == 5 && cpu.read(0x20) == 0x83);
    CHECK(cpu.step() == 5 && cpu.read(0x20) == 3);
    CHECK(cpu.step() == 5 && cpu.read(0x20) == 2);
    CHECK(cpu.step() == 3 && (cpu.regs().p & CPU::Z) && cpu.read(0x20) == 2);
    CHECK(cpu.step() == 5 && cpu.read(0x20) == 255 && !(cpu.regs().p & CPU::C));
    CHECK(cpu.regs().a == 0xAB && cpu.step() == 2);
    CHECK(cpu.step() == 2 && cpu.regs().a == 0xAA);
    CHECK(cpu.step() == 2 && cpu.regs().a == 0xAB);

    cpu = program({0x3C,0x12,0x10, 0x82,0x10, 0x07,0x10,2, 0x04,0x04,
                   0x1F,0x10, 0x07,0x10,2, 0x80,0xFE});
    CHECK(cpu.step() == 4 && cpu.read(0x10) == 0x12);
    CHECK(cpu.step() == 8 && cpu.read(0x10) == 0x21);
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF00A);
    CHECK(cpu.step() == 5 && cpu.read(0x10) == 0x20);
    CHECK(cpu.step() == 5 && cpu.regs().pc == 0xF00F);
    CHECK(cpu.step() == 4 && cpu.regs().pc == 0xF00F);

    cpu = program({0xA0,2, 0xA2,0x55, 0x96,0xFF, 0xB6,0xFF, 0xF8, 0xA9,0x99, 0x69,1, 0xE9,1});
    cpu.run_until(4);
    CHECK(cpu.step() == 5 && cpu.read(1) == 0x55); // STX zp,Y wraps
    CHECK(cpu.step() == 4 && cpu.regs().x == 0x55);
    CHECK(cpu.step() == 2 && cpu.step() == 2);
    CHECK(cpu.step() == 2 && cpu.regs().a == 0 && (cpu.regs().p & CPU::C));
    CHECK(cpu.step() == 2 && cpu.regs().a == 0x99 && !(cpu.regs().p & CPU::C));

    for (int i = 0; i < 256; ++i) {
        cpu = program({uint8_t(i), 0, 0});
        unsigned cost = cpu.step();
        const auto &op = m740::opcodes[i];
        if (op.mode == m740::Unknown) {
            CHECK(!cost && cpu.state() == CPU::State::InvalidOpcode && cpu.regs().pc == 0xF000);
        } else {
            CHECK(cost >= 2 && cost <= 8 && cpu.cycles() == cost);
        }
    }
}

struct PinTrace : CPU::Pins {
    int changes = 0;
    CPU::Port port{};
    uint8_t levels = 0, mask = 0;
    uint64_t when = 0;
    bool pulse = false, driving = false;
    void port_changed(CPU::Port p, uint8_t data, uint8_t dir, uint64_t cycle) override {
        ++changes;
        port = p;
        levels = data;
        mask = dir;
        when = cycle;
    }
    void cntr_changed(bool high, bool active, uint64_t cycle) override {
        pulse = high;
        driving = active;
        when = cycle;
    }
};

static void port_tests() {
    PinTrace trace;
    auto cpu = program({0x3C,0xAB,0xE4, 0x3C,0x1F,0xE5, 0x8F,0xE4, 0x9F,0xE4});
    cpu.connect(&trace);
    CHECK(trace.changes == 4 && !trace.mask);
    cpu.set_input(CPU::Port::P2, 0xD0);
    CHECK(cpu.step() == 4 && cpu.read(0xE4) == 0xD0 && trace.changes == 4);
    CHECK(cpu.step() == 4 && cpu.read(0xE4) == 0xCB && trace.changes == 5);
    CHECK(trace.port == CPU::Port::P2 && trace.mask == 0x1F && trace.when == 8);
    CHECK(cpu.step() == 5 && trace.levels == 0x1B && trace.when == 13);
    CHECK(cpu.step() == 5 && trace.levels == 0x0B && trace.when == 18);
    cpu.write(0xE4, 0x0B);
    CHECK(trace.changes == 7); // Input-only latch bits changed.
    cpu.write(0xE5, 0);
    CHECK(!trace.mask && cpu.read(0xE4) == 0xD0);
    cpu.set_input(CPU::Port::P3, 0xFF);
    cpu.write(0xE9, 8);
    CHECK(cpu.read(0xE8) == 0xF7 && trace.port == CPU::Port::P3);
    cpu.write(0xE8, 8);
    CHECK(trace.levels == 8 && cpu.read(0xE8) == 0xFF);
    cpu.power_on();
    CHECK(cpu.read(0xE9) == 0 && trace.mask == 0);
}

static void timer_tests() {
    auto cpu = program({0x80,0xFE}); // Four cycles per iteration.
    CHECK(cpu.read(0xFC) == 255 && cpu.read(0xFD) == 1);
    cpu.write(0xF9, 1);
    cpu.write(0xFA, 1);
    cpu.write(0xFB, 2);
    cpu.run_until(12);
    CHECK(cpu.read(0xFA) == 0 && cpu.read(0xFB) == 1 && cpu.read(0xFE) == 0);
    cpu.run_until(24);
    CHECK(cpu.read(0xFA) == 1 && cpu.read(0xFB) == 0 && cpu.read(0xFE) == 0x20);
    cpu.run_until(36);
    CHECK(cpu.read(0xFB) == 2 && cpu.read(0xFE) == 0x28);
    cpu.write(0xFE, 0xFF);
    CHECK(cpu.read(0xFE) == 0x7D); // Cannot set /INT or /CNTR requests.
    cpu.write(0xFE, 0x08);
    CHECK(cpu.read(0xFE) == 0x08);

    // Timer X runs from rising edges in event mode, regardless of elapsed time.
    cpu.power_on();
    cpu.write(0xFC, 1);
    cpu.write(0xFD, 1);
    cpu.write(0xFF, 8);
    cpu.run_until(100);
    CHECK(cpu.read(0xFD) == 1 && cpu.read(0xFF) == 8);
    for (int i = 0; i < 6; ++i) {
        cpu.set_cntr(false);
        cpu.set_cntr(false);
        CHECK(cpu.read(0xFF) == 8);
        cpu.set_cntr(true);
    }
    CHECK(cpu.read(0xFF) == 0x88 && cpu.read(0xFE) == 0x80);
    cpu.write(0xFF, 0x0C);
    cpu.run_until(124);
    CHECK(cpu.read(0xFF) == 0x0C);
    cpu.set_cntr(false);
    cpu.run_until(136);
    CHECK(cpu.read(0xFD) == 0);
    cpu.write(0xFF, 0x2C);
    cpu.run_until(160);
    CHECK(cpu.read(0xFD) == 0);
    cpu.write(0xFF, 0x0C);
    cpu.run_until(172);
    CHECK(cpu.read(0xFF) == 0x8C);
    PinTrace trace;
    cpu.connect(&trace);
    cpu.write(0xFF, 4);
    CHECK(trace.driving && trace.pulse);
    cpu.run_until(220);
    CHECK(trace.driving && trace.pulse && trace.when == 220);
    cpu.run_until(244);
    CHECK(!trace.pulse && trace.when == 244);
    cpu.write(0xFF, 0);
    CHECK(!trace.driving);
}

static void interrupt_tests() {
    // Each source gets a separate RTI handler. Arrange for all five
    // requests are latched, then disable the counters to isolate priority.
    std::array<uint8_t, 4096> image{};
    image[0xFFF] = 0xF0;
    const uint8_t start[] = {0xA2,0x5F,0x9A,0x32,0x58,0xEA};
    std::copy(std::begin(start), std::end(start), image.begin());
    for (int i = 0; i < 5; ++i) {
        image[0xFF4+2*i] = 0x20+i;
        image[0xFF5+2*i] = 0xF0;
        image[0x20+i] = 0x40;
    }
    CPU cpu;
    CHECK(cpu.load_rom(image.data(), image.size()));
    cpu.set_int(false);
    cpu.set_cntr(false);
    for (int reg = 0xF9; reg <= 0xFD; ++reg) cpu.write(reg, 1);
    cpu.run_until(6);
    CHECK(cpu.read(0xFE) == 0x82);
    cpu.write(0xFE, 0xFF);
    cpu.write(0xFF, 0xC0);
    CHECK(cpu.step() == 2); // CLI
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF024);
    CHECK(cpu.read(0x5F) == 0xF0 && cpu.read(0x5E) == 5 && cpu.read(0x5D) == CPU::T);
    cpu.set_cntr(false);
    CHECK(!(cpu.read(0xFE) & 0x80)); // Held low does not retrigger.
    CHECK(cpu.step() == 6 && cpu.regs().pc == 0xF005);
    // Allow timer requests to accumulate while servicing /INT.
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF020);
    cpu.set_int(true);
    cpu.set_int(false);
    cpu.set_cntr(true);
    cpu.set_cntr(false);
    CHECK(cpu.read(0xFE) == 0xFF && cpu.read(0xFF) == 0xC0);
    cpu.write(0xF9, 255);
    cpu.write(0xFF, 0xE0);
    CHECK(cpu.step() == 6);
    for (int i = 4; i >= 0; --i) {
        CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF020+i);
        CHECK(cpu.regs().p & CPU::I);
        CHECK(cpu.step() == 6 && cpu.regs().pc == 0xF005 && cpu.regs().p == CPU::T);
    }
    CHECK(cpu.read(0xFE) == 0x55 && cpu.read(0xFF) == 0x60);

    cpu = program({0x3C,0,0xFE, 0x27,0xFE,2, 0x04,0x04, 0x27,0xFE,2});
    cpu.set_int(false);
    CHECK(cpu.step() == 4 && cpu.read(0xFE) == 0);
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF008);
    CHECK(cpu.step() == 5 && cpu.regs().pc == 0xF00B);

    cpu = program({0xA2,0x5F,0x9A,0x58,0x42,0xEA});
    cpu.write(0xFE, 1);
    CHECK(cpu.run_until(100) == CPU::State::Stopped && cpu.cycles() == 100);
    cpu.set_int(false);
    CHECK(cpu.run_until(2155) == CPU::State::Stopped);
    CHECK(cpu.run_until(2156) == CPU::State::Running);
    CHECK(cpu.step() == 7 && cpu.regs().pc == 0xF020);
}

static void boot(const char *path) {
    std::ifstream input(path, std::ios::binary);
    std::vector<uint8_t> image(std::istreambuf_iterator<char>(input), {});
    CPU cpu;
    CHECK(cpu.load_rom(image.data(), image.size()));
    const bool rom03 = image.size() == 4096;
    CPU batched = cpu;
    auto reach = [&](uint16_t pc) {
        while (cpu.regs().pc != pc) {
            CHECK(cpu.cycles() < 2200000);
            CHECK(cpu.step() != 0);
        }
        std::printf("PC=%04X S=%02X P=%02X cycles=%llu\n", pc, cpu.regs().s, cpu.regs().p,
                    static_cast<unsigned long long>(cpu.cycles()));
    };
    CHECK(cpu.regs().pc == (rom03 ? 0xF000 : 0x1400));
    reach(rom03 ? 0xF02D : 0x1433);
    CHECK(cpu.regs().s == 0x5D && !(cpu.regs().p & (CPU::T | CPU::D)));
    CHECK(cpu.read(0x5F) == (rom03 ? 0xF0 : 0x14));
    CHECK(cpu.read(0x5E) == (rom03 ? 0x0C : 0x09));
    reach(0x1F13);
    CHECK(cpu.regs().s == 0x5B && cpu.read(0xE5) == 0x1F && cpu.read(0xE9) == 0x38);
    reach(rom03 ? 0xF010 : 0x140A);
    CHECK(cpu.cycles() == (rom03 ? 267 : 120) && cpu.regs().s == 0x5F);
    if (rom03) CHECK(cpu.read(0x52) == 0x5F && cpu.read(4) == 1);
    // No KeyGLU response. The firmware times out, sets defaults and enters its main loop.
    reach(rom03 ? 0xF056 : 0x1457);
    reach(rom03 ? 0xF02D : 0x1433);
    CHECK(cpu.read(0xF9) == 0x31 && cpu.read(0xFA) == 0x24 && cpu.read(0xFB) == 0x24);
    // Two four-cycle stores follow the prescaler write.
    const auto timer_start = cpu.cycles() / 4 - 2;
    reach(rom03 ? 0xF06C : 0x146C);
    CHECK(cpu.read(rom03 ? 0x44 : 0x0C) == 0x32 && cpu.read(1) == 0x24);
    const auto ticks = (cpu.cycles() / 4 - timer_start) / (0x33 + 2);
    CHECK(cpu.read(0xFA) == 0x24 - ticks % 0x25 && cpu.read(0xFB) == cpu.read(0xFA));
    CHECK(cpu.regs().s == 0x5F && !(cpu.regs().p & CPU::I));
    for (uint64_t t = 57; t < cpu.cycles(); t += 57)
        CHECK(batched.run_until(t) == CPU::State::Running);
    batched.run_until(cpu.cycles());
    const auto &a = cpu.regs(), &b = batched.regs();
    CHECK(batched.cycles() == cpu.cycles() && a.pc == b.pc && a.p == b.p);
    CHECK(a.a == b.a && a.x == b.x && a.y == b.y && a.s == b.s);
    for (int i = 0; i < 256; ++i) CHECK(cpu.read(i) == batched.read(i));

    // Shorten the watchdog period without changing firmware IRQ enables.
    CHECK(cpu.read(0xFF) == 0x40);
    cpu.write(0xFC, 1);
    cpu.write(0xFD, 1);
    while (!(cpu.read(0xFF) & 0x80)) {
        CHECK(cpu.cycles() < batched.cycles() + 32 && cpu.step() != 0);
    }
    const auto interrupted = cpu.regs(); // May be inside a subroutine.
    CHECK(cpu.step() == 7 && cpu.regs().pc == (rom03 ? 0xF13E : 0x14DC));
    CHECK(cpu.regs().s == interrupted.s - 3 && (cpu.regs().p & CPU::I));
    CHECK(cpu.read(interrupted.s) == interrupted.pc >> 8);
    CHECK(cpu.read(interrupted.s - 1) == (interrupted.pc & 0xFF));
    CHECK(cpu.read(interrupted.s - 2) == (interrupted.p & ~CPU::B));
    CHECK(cpu.read(0xFF) == 0x40);
    // The handler polls KeyGLU status through P0. Simulate status bit 5
    // becoming set after the first write to register 7.
    reach(0x1F23);
    CHECK((cpu.read(0xE4) & 0x1F) == 0x17);
    cpu.set_input(CPU::Port::P0, 0x20);
    reach(rom03 ? 0xF000 : 0x1400);
}

int main(int argc, char **argv) {
    if (argc == 1) {
        core_tests();
        port_tests();
        timer_tests();
        interrupt_tests();
    }
    else boot(argv[1]);
}
