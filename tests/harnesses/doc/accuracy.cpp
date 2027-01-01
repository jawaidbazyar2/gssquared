// Standalone digital DOC and Sound GLU tests. No disk, firmware or audio device required.
#include "devices/es5503/doc_bus.hpp"
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
void check(bool ok, const char *what) {
    if (!ok) {
        std::fprintf(stderr, "DOC: %s\n", what);
        std::exit(1);
    }
}

struct Machine {
    ES5503 chip;
    DocBus bus;
    std::array<uint8_t, 65536> ram{};
    int16_t frame[2]{};
    uint64_t next = 15;
    bool irq = false;

    explicit Machine(bool rom03 = false) {
        if (rom03) ++next; // opposite 7M edge
        ram.fill(0x80);
        chip.init(7159090, 2);
        chip.set_wave_memory(ram.data());
        chip.set_irq_callback([this](bool value) { irq = value; });
    }

    bool tick() {
        const bool end = chip.clock_slot(frame, 6);
        if (bus.needs_clock()) bus.clock_slot(chip, ram.data(), next);
        next += 16;
        return end;
    }

    void until(uint64_t time) {
        while (next <= time) tick();
    }

    void write(uint64_t time, unsigned port, uint8_t value) {
        until(time);
        bus.write(port, value, time, next);
    }

    uint8_t read(uint64_t time, unsigned port) {
        until(time);
        return bus.read(port, time, next);
    }
};

void deferred_clock() {
    Machine m;
    auto &d = m.chip;
    check(d.can_defer(), "idle DOC can defer");
    d.write(0xa0, 0);
    check(d.can_defer(), "playing without interrupts can defer");
    m.write(1, 2, 0x40);
    m.write(2, 1, 9);
    check(!m.bus.can_arm_irq(), "volume transfer can defer");
    m.write(3, 2, 0xa0);
    check(m.bus.can_arm_irq(), "pending control write redirected by address");
    m.write(4, 0, 0x40);
    check(!m.bus.can_arm_irq(), "pending write redirected to RAM");
    m.write(5, 0, 0);
    check(m.bus.can_arm_irq(), "RAM transfer redirected back to control");
    m.tick();
    check(!m.bus.can_arm_irq() && !d.can_defer(), "halted IRQ source needs clock");
    m.ram[0] = 0;
    m.until(63);
    check(m.irq, "halted source fires without CPU access");
    d.write(0xa0, 1);
    check(!d.can_defer(), "presented interrupt still needs clock");
    m.tick();
    d.read(0xe0);
    check(!d.can_defer(), "acknowledgement awaits scanner");
    m.until(111);
    check(d.can_defer(), "scanner completed acknowledgement");

    Machine held;
    held.write(1, 2, 0xa0);
    held.write(2, 1, 1);
    held.write(18, 2, 0x40);
    held.write(19, 1, 9);
    check(held.bus.can_arm_irq(), "previous control address held into volume write");
    held.tick();
    check(!held.chip.can_defer(), "held address enabled interrupts");

    Machine n;
    n.chip.write(0xa1, 9);
    check(n.chip.can_defer(), "unscanned IRQ source can defer");
    n.write(1, 2, 0xe1);
    n.write(2, 1, 2);
    check(n.bus.can_arm_irq(), "pending scan expansion needs clock");
    n.tick();
    check(!n.chip.can_defer(), "count change still in flight");
    n.until(160);
    check(!n.chip.can_defer(), "newly scanned IRQ source needs clock");
    n.chip.reset();
    check(n.chip.can_defer(), "reset returns to deferred operation");
}

void halted_frames() {
    for (int count = 1; count <= 32; ++count) {
        Machine m;
        auto &d = m.chip;
        d.write(0xe1, (count - 1) << 1);
        int16_t initial[6];
        d.generate_samples(initial, 3, 1);
        for (int i = 0; i < count; ++i) {
            d.write(0x80 + i, i);
            d.write(0xa0 + i, 1 + 2 * (i % 3)); // free, one-shot, sync/AM
            d.get_oscillator(i)->accumulator = 512;
            d.get_oscillator(i)->sync_pending = i % 5 == 0;
            m.ram[i * 256] = i % 2 ? 0 : 0x92;
            m.ram[i * 256 + 1] = 0x91;
        }
        auto reference = d;
        std::array<int16_t, 512> fast, slow;
        fast.fill(-1);
        check(d.advance_halted_frames(fast.data(), 256, 12), "halted scan accepted");
        reference.generate_samples(slow.data(), 256, 12);
        check(fast == slow && d.bus_fetch() == reference.bus_fetch(), "silence and last fetch");
        for (int i = 0; i < 32; ++i) {
            const auto &a = *d.get_oscillator(i);
            const auto &b = *reference.get_oscillator(i);
            check(a.data == b.data && a.last_refresh == b.last_refresh &&
                  a.accumulator == b.accumulator && a.sync_pending == b.sync_pending,
                  "halted DATA, refresh and phase agree with individual slots");
        }
        // Restart after the gain ramp. Exercise the next scan and partial slots.
        for (auto *chip : {&d, &reference}) {
            chip->write(0x40, 31);
            chip->write(0xa0, 0);
            chip->write(0, 87);
        }
        d.generate_samples(fast.data(), 256, 12);
        reference.generate_samples(slow.data(), 256, 12);
        check(fast == slow && fast[1] != 0, "gain and audio after silent scans");
        for (int i = 0; i < count + 2; ++i) {
            check(d.clock_slot(fast.data(), 6) == reference.clock_slot(slow.data(), 6) &&
                  d.bus_fetch() == reference.bus_fetch(), "scan position after silence");
        }
        check(d.get_oscillator(0)->last_refresh == reference.get_oscillator(0)->last_refresh,
              "tick count after silence");
    }

    Machine m;
    auto &d = m.chip;
    int16_t buffer[16]{};
    for (int control : {0, 7, 9}) {
        d.write(0xa0, control);
        check(!d.advance_halted_frames(buffer, 8, 6), "active, swap or IRQ voice cannot skip");
    }
    d.write(0xa0, 1);
    d.get_oscillator(0)->start_pending = true;
    check(!d.advance_halted_frames(buffer, 8, 6), "pending start cannot skip");
    d.get_oscillator(0)->start_pending = false;
    m.tick();
    check(!d.advance_halted_frames(buffer, 8, 6), "partial scan cannot skip");
}

void active_scans() {
    for (int count = 1; count <= 32; ++count) {
        Machine m;
        auto &d = m.chip;
        d.write(0xe1, (count - 1) << 1);
        check(!d.can_batch_scans(), "pending count change prevents batching");
        int16_t initial[6];
        d.generate_samples(initial, 3, 6);
        for (int i = 0; i < count; ++i) {
            for (int j = 0; j < 256; ++j)
                m.ram[256 * i + j] = 1 + (j * 17 + i * 31) % 255;
            if (i % 5 == 4) m.ram[256 * i + 17] = 0;
            d.write(0x80 + i, i);
            d.write(i, 39 + i);
            d.write(0x20 + i, 2 + i);
            d.write(0x40 + i, 8 + i);
            // Pairs in free, one-shot, sync/AM and swap modes, alternating L/R.
            const int mode = (i / 2) % 4;
            d.write(0xa0 + i, ((i & 1) << 4) | (mode << 1) | (mode == 3 && (i & 1)));
        }
        auto reference = d;
        check(d.can_batch_scans(), "stable active scan can batch");
        for (int f = 0; f < 300; ++f) {
            int16_t fast[2], slow[2];
            const uint8_t volume = (f / 20) & 15;
            d.clock_scan(fast, volume);
            reference.generate_samples(slow, 1, volume);
            check(fast[0] == slow[0] && fast[1] == slow[1], "active stereo samples match");
            check(d.bus_fetch() == reference.bus_fetch() &&
                  d.get_channel_strobe() == reference.get_channel_strobe(), "active fetch and channel");
            for (int i = 0; i < 32; ++i) {
                const auto &a = *d.get_oscillator(i);
                const auto &b = *reference.get_oscillator(i);
                check(a.data == b.data && a.control == b.control && a.accumulator == b.accumulator &&
                      a.last_refresh == b.last_refresh && a.sync_pending == b.sync_pending &&
                      a.start_pending == b.start_pending && a.irqpend == b.irqpend,
                      "active scan agrees with individual slots");
            }
        }
        d.clock_slot(m.frame, 6);
        check(!d.can_batch_scans(), "partial active scan cannot batch");
    }
    Machine m;
    m.chip.write(0xa0, 8);
    check(!m.chip.can_batch_scans(), "IRQ-enabled active voice needs individual slots");
}

void bus_idle() {
    Machine m;
    check(!m.bus.needs_clock(), "idle GLU needs no slots");
    m.write(1, 0, 0x60);
    m.write(9, 1, 0x55); // Too late for slot 15, data edge at 31.
    m.tick();
    check(!m.bus.busy(26) && m.bus.needs_clock(), "busy clears before transfer");
    m.tick();
    check(m.ram[0] == 0x55 && m.bus.address == 0 && m.bus.needs_clock(),
          "increment needs service after data edge");
    m.tick();
    check(m.bus.address == 1 && !m.bus.needs_clock(), "increment retires once");

    m.read(50, 1);
    m.tick();
    check(m.read(66, 2) == 2 && !m.bus.needs_clock(), "CPU settles increment between slots");
    m.write(70, 0, 0x40);
    m.write(71, 1, 0x77);
    m.tick();
    check(m.ram[2] == 0x77 && !m.bus.needs_clock(), "plain write retires at data edge");
}

void registers() {
    Machine m;
    auto &d = m.chip;
    d.write(0xe1, 0x3e);
    check(d.read(0xe1) == 0xff && d.get_oscsenabled() == 32, "E1 pull-ups");
    d.write(0xc5, 0x40);
    d.write(0x85, 0x13);
    check(d.read(0xc5) == 0xc0 && d.read(0x85) == 0x13, "bank survives pointer write");
    m.write(10, 0, 0x40);
    check(m.read(20, 0) == 0x5f, "volume bits read high");
    m.ram[0] = 0x21;
    m.read(60, 1);
    m.write(110, 1, 0x43);
    check(m.read(160, 1) == 0x21 && m.read(210, 1) == 0x43, "write preserves read latch");
    m.write(270, 0, 0x60);
    m.write(330, 2, 0xff);
    m.write(390, 3, 0xff);
    m.write(450, 1, 0x27);
    m.until(500);
    check(m.ram[0xffff] == 0x27 && m.bus.address == 0, "16-bit increment wraps");
}

void oscillator() {
    Machine m;
    auto &d = m.chip;
    m.ram[0] = 0x23;
    m.ram[1] = 0;
    m.ram[2] = 0x45;
    d.write(0x20, 2);
    d.write(0xa0, 2);
    check(!m.tick() && d.read(0x60) == 0x23, "first visit");
    check(!m.tick() && m.tick(), "two refresh slots per round");
    m.tick();
    check(d.read(0xa0) == 3 && d.read(0x60) == 0x23, "zero halts without entering DATA");
    m.until(111);
    check(d.read(0x60) == 0x45, "first halted visit fetches past zero");
    m.until(159);
    check(d.read(0x60) == 0x23, "halted one-shot returns to base");
    d.write(0x80, 1);
    m.ram[256] = 0x76;
    m.until(207);
    check(d.read(0x60) == 0x76, "halted DATA follows pointer");
    d.write(0x00, 1);
    d.write(0xa0, 0);
    d.get_oscillator(0)->accumulator = (1u << 17) - 10;
    m.until(255);
    check(d.get_oscillator(0)->accumulator == 503, "wrap preserves fractional phase");
    d.write(0xa0, 5);
    m.until(303);
    d.write(0xa0, 4);
    check(d.get_oscillator(0)->accumulator == 503, "sync restart preserves phase");
}

void pairs_and_interrupts() {
    Machine m;
    auto &d = m.chip;
    d.write(0xe1, 2);
    m.until(63);
    d.write(0xa0, 3);
    d.write(0xa1, 7);
    m.until(175);
    check(d.read(0xa0) == 2, "halted odd swap starts even");
    d.write(0xa1, 1);
    d.write(0xa0, 0x0a);
    d.write(0xa0, 0x0b);
    check(!m.irq, "CPU halt does not request IRQ");

    Machine q;
    q.ram[0] = 0;
    q.chip.write(0xa0, 8);
    q.tick();
    check(q.irq && q.chip.read(0xe0) == 0x41 && q.irq, "presenting slot read repeats");
    q.tick();
    check(q.chip.read(0xe0) == 0x41 && !q.irq, "read answers presented IRQ");
    q.until(63);
    check(!q.irq && q.chip.read(0xe0) == 0xc1, "answer inhibits the next visit");
    q.until(111);
    check(q.irq, "halted zero requests on second visit");

    Machine s;
    s.chip.write(0xe1, 6);
    s.until(63); // oscillator 0 of a new scan, with four rows enabled
    s.ram[0] = 0;
    s.chip.write(0xa0, 9);
    s.chip.write(0xa2, 9);
    s.until(159);
    check(s.chip.read(0xe0) == 0x45 && !s.irq, "higher row visited first wins IRQ");
    s.until(239);
    check(!s.irq, "answer releases priority only at the answered row");
    s.until(255);
    check(s.irq && s.chip.read(0xe0) == 0x41, "waiting request presented next round");
    s.chip.reset();
    check(!s.irq, "reset clears IRQ line");
}

void retention() {
    Machine m;
    // Scale the input clock down to exercise seconds of retention cheaply.
    m.chip.init(8000, 2);
    m.chip.write(0, 0x12);
    m.chip.write(1, 0x34);
    m.chip.write(0xa2, 0xf1);
    for (unsigned n = 0; n < 2000; ++n) m.tick();
    check(m.chip.read(0) == 0x12 && m.chip.read(1) == 0xff, "unscanned registers decay");
    m.chip.write(0xe1, 6);
    for (unsigned n = 0; n < 18; ++n) m.tick();
    check(m.chip.read(0xa2) == 0xf3 && m.chip.get_oscillator(2)->accumulator == 0 && !m.irq,
          "partial control decay must not start a swap pair or assert IRQ");
}

void scan_count() {
    Machine m;
    auto &d = m.chip;
    d.write(0xe1, 30); // sixteen oscillators
    m.until(111); // rows 0 through 3
    m.ram[0] = 0x37;
    d.write(0xe1, 2); // already past the new terminal row
    for (int i = 4; i < 32; ++i) {
        check(!m.tick() && d.read(0x60 + i) == 0x37, "late cut continues through row 31");
        if (i < 31) check(!d.can_defer(), "overrun can still visit unselected IRQ sources");
    }
    check(!m.tick() && m.tick(), "refresh after scan overrun");
    m.tick();
    m.ram[0] = 0x56;
    d.write(0xe1, 62); // change immediately before row 1
    m.tick();
    check(d.read(0x75) == 0x37 && d.read(0x76) == 0x56, "late count change reaches row 22");
}

void transfer_collisions() {
    // G8. The write replaces the read after its address strobe. The
    // oscillator fetch is visible instead of the byte at the GLU pointer.
    Machine m;
    m.ram[0] = 0xf2;
    m.bus.address = 0x40;
    m.bus.control = 0x60;
    m.bus.data = 0xd7;
    const auto value = m.read(44, 1);
    m.write(58, 1, value);
    m.write(72, 1, value + 1);
    check(m.read(134, 1) == 0xf2 && m.ram[0x40] == 0xd7 && m.ram[0x41] == 0xd8,
          "INC replacement captures DOC fetch");

    // G9. Slot 0 writes register $12, slot 1 reads the held register
    // while oscillator 1 fetches $F2. The pointer advances independently.
    Machine r;
    r.chip.write(0xe1, 6);
    r.chip.write(0x81, 1);
    r.ram[0x100] = 0xf2;
    r.bus.address = 0x12;
    r.bus.control = 0x20;
    r.write(52, 1, 0x5b);
    r.read(66, 1);
    check(r.read(125, 1) == 0x52 && r.bus.address == 0x14 && r.chip.read(0x13) == 0,
          "held register and oscillator both drive read");
}

void output() {
    Machine m;
    auto &d = m.chip;
    d.write(0xe1, 4);
    d.generate_samples(m.frame, 1, 15); // allow the count change to settle
    m.ram[0] = 0xc0;
    m.ram[0x100] = 0x20;
    m.ram[0x200] = 0x40;
    d.write(0x81, 1);
    d.write(0x82, 2);
    d.write(0x40, 40);
    d.write(0x42, 60);
    d.write(0xa0, 0x10); // odd channel, left
    d.write(0xa1, 0x15); // halted modulator
    d.write(0xa2, 0x00); // carrier, right
    d.generate_samples(m.frame, 1, 15);
    check(!m.frame[0] && !m.frame[1], "DAC plays previous visit");
    d.generate_samples(m.frame, 1, 15);
    check(m.frame[0] == 9043 && m.frame[1] == -10662, "stereo, AM and a louder last voice");
    d.write(0xa1, 0x14);
    d.generate_samples(m.frame, 1, 15);
    check(m.frame[0] == 14564 && m.frame[1] == -10662, "modulator holds preceding output");
    d.write(0xa1, 1);
    d.write(0xa2, 1);
    d.generate_samples(m.frame, 1, 15);
    check(d.read(0x42) == 60 && !m.frame[1], "AM leaves programmed volume intact");
}

void swap_output() {
    Machine m;
    auto &d = m.chip;
    m.ram.fill(0x81);
    d.write(0xe1, 2);
    d.generate_samples(m.frame, 1, 15);
    for (int i = 0; i < 2; ++i) {
        d.write(0x20 + i, 0x80); // Four visits per wave.
        d.write(0x40 + i, 40);
    }
    d.write(0xa0, 6);
    d.write(0xa1, 7);
    // IIgs Technical Note #11. The even-to-odd handover is continuous.
    // Only the handover back to the even voice has a silent sample.
    for (int i = 0; i < 18; ++i) {
        d.generate_samples(m.frame, 1, 15);
        const int phase = i % 9;
        check(m.frame[1] == (phase < 4 ? 192 : phase < 8 ? 616 : 0),
              "alternating swap waves and one odd-to-even gap");
        check((d.read(0xa0) & 1) || (d.read(0xa1) & 1), "swap pair never starts both voices");
    }
}

void bus_phases(bool rom03) {
    unsigned high = 0, low = 0, busy = 0, lost = 0;
    unsigned patterns[4]{};
    for (unsigned phase = 0; phase < 16; phase += 2) {
        const uint64_t t = 32 + phase;
        for (unsigned port : {2u, 3u}) {
            Machine m(rom03);
            m.write(0, 0, 0x40);
            m.ram[0] = 0x12;
            m.ram[1] = m.ram[256] = 0x34;
            m.read(t, 1);
            m.write(t + 14, port, 1);
            const uint8_t v = m.read(t + 90, 1);
            check(v == 0x12 || v == 0x34, "adjacent pointer write");
            if (v == 0x34) ++(port == 2 ? low : high);
        }
        Machine m(rom03);
        m.write(0, 0, 0x60);
        m.read(t, 1);
        if (m.read(t + 14, 0) & 0x80) ++busy;
        Machine w(rom03);
        w.write(0, 0, 0x40);
        w.write(t, 1, 0x42);
        w.write(t + 14, 0, 0);
        w.until(t + 50);
        if (w.ram[0] != 0x42 && w.chip.read(0) != 0x42) ++lost;

        // G6, MVN with X=Y=$C03D. The two trailing reads are significant.
        Machine v(rom03);
        v.bus.control = 0x60;
        v.bus.data = 0xd7;
        v.ram[0] = 0x11;
        v.ram[1] = 0x22;
        v.ram[2] = 0x33;
        const auto value = v.read(t, 1);
        v.write(t + 14, 1, value);
        v.read(t + 28, 1);
        v.read(t + 42, 1);
        const auto result = v.read(t + 100, 1);
        check((v.bus.address == 2 && result == 0x22 && v.ram[1] == 0x22) ||
              (v.bus.address == 3 && result == 0x33 && (v.ram[0] == 0xd7 || v.ram[1] == 0xd7)),
              "MVN read latch and address");
        ++patterns[2 * (v.bus.address == 3) + (v.ram[0] == 0xd7)];
    }
    check(high == low + 1 && low > 0, "high address redirects one phase earlier");
    check(busy == 1 || busy == 2, "busy visible on next cycle");
    check(lost == (rom03 ? 2 : 1), "RAM write colliding with mode change");
    for (unsigned count : patterns) {
        check(rom03 ? count > 0 : count == 2, "MVN accepted transfer patterns");
    }
}

// Level of one voice in dB below full volume, for a sine of the given size.
double level(int volume, int size = 127, int previous = -1, int voice = 1, bool stereo = true, int system = 6) {
    static constexpr int count = 256;
    static double full = 0;
    if (!full) {
        full = 1;
        full = std::pow(10, level(255) / 20);
    }
    Machine m;
    auto &d = m.chip;
    for (int i = 0; i < 256; ++i)
        m.ram[i] = 128 + std::lround(size * std::sin(i * 2 * 3.14159265358979 / 256));
    d.write(0xe1, 62);
    d.set_stereo_card(stereo);
    std::array<int16_t, 2 * count> frames;
    d.generate_samples(frames.data(), 2, system);
    if (previous >= 0) { // silent wave, so only its volume can be heard
        d.write(0x3f + voice, previous);
        d.write(0x7f + voice, 1);
        d.write(0x9f + voice, 0);
    }
    d.write(0x20 + voice, 2); // one wave byte per scan
    d.write(0x40 + voice, volume);
    d.write(0xa0 + voice, 0);
    d.generate_samples(frames.data(), 2, system);
    d.generate_samples(frames.data(), count, system);
    double a = 0, b = 0;
    for (int i = 0; i < count; ++i) {
        a += frames[2 * i + 1] * std::sin(i * 2 * 3.14159265358979 / count);
        b += frames[2 * i + 1] * std::cos(i * 2 * 3.14159265358979 / count);
    }
    return 20 * std::log10(std::hypot(a, b) / full);
}

void levels() {
    auto expect = [](double measured, double expected, double range, const char *what) {
        if (std::abs(measured - expected) > range) {
            std::fprintf(stderr, "DOC: %s: %.2f dB, expected %.2f\n", what, measured, expected);
            std::exit(1);
        }
    };
    // Recorded from real machines, see k_levels in ensoniq.cpp.
    static constexpr double volumes[][2] = {{192, -2.9}, {128, -7.3}, {64, -16.1}, {32, -30.6}};
    for (auto &v : volumes) expect(level(v[0]), v[1], 0.3, "voice volume");
    expect(level(64, 8) - level(64) - 20 * std::log10(8.0 / 127), -0.9, 0.3, "small wave at volume 64");
    expect(level(23, 127, 255, 2) - level(23), 13, 1, "quiet voice after a loud one");
    expect(level(255, 127, 255, 2), 0.2, 0.1, "loud voice after a loud one");
    expect(level(128, 127, -1, 31, false) - level(128), 10.1, 0.1, "last voice in mono");
    expect(level(128, 127, -1, 31, true) - level(128), 0, 0.1, "last voice on a stereo card");
    static constexpr double steps[16] = {-51.4, -43.3, -35.4, -28.8, -22.3, -17.4, -12.9, -9.6,
                                         -6.8, -4.9, -3.2, -2.2, -1.3, -0.7, -0.3, 0};
    for (int i = 0; i < 16; ++i)
        expect(level(192, 127, -1, 1, true, i) - level(192, 127, -1, 1, true, 15), steps[i], 0.1, "system volume");
}
}

int main() {
    levels();
    deferred_clock();
    halted_frames();
    active_scans();
    bus_idle();
    registers();
    oscillator();
    pairs_and_interrupts();
    retention();
    scan_count();
    transfer_collisions();
    output();
    swap_output();
    bus_phases(false);
    bus_phases(true);
    return 0;
}
