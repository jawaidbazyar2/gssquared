#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <chrono>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "devices/mockingboard/Phasor.hpp"
#include "devices/mockingboard/MockingboardCard.hpp"

uint64_t debug_level = 0;

namespace PL = PhasorLogic;

static_assert(PL::modeSwitchBase(4) == 0xC0C0,
              "slot 4 mode switch base must be $C0C0");
static_assert(PL::updateModeLatch(0, 0xC0C5) == PL::kModePhasor,
              "$C0C5 selects native Phasor mode");
static_assert(PL::updateModeLatch(PL::kModePhasor, 0xC0C2) ==
                  PL::kModeEchoPlus,
              "mode bits accumulate when A3 is clear");
static_assert(PL::updateModeLatch(PL::kModeEchoPlus, 0xC0C8) ==
                  PL::kModeMockingboard,
              "A3 resets the mode latch");
static_assert(PL::updateModeLatch(PL::kModeEchoPlus, 0xC0CD) ==
                  PL::kModePhasor,
              "A3 resets before A2..A0 are applied");

namespace {

int failures = 0;

void expect(bool condition, const char *description) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", description);
    ++failures;
}

void expectVia(uint8_t mode, uint8_t offset, bool high, bool low,
               const char *description) {
    const PL::ViaHits hits = PL::decodeViaHits(mode, offset);
    expect(hits.high == high && hits.low == low, description);
    expect(PL::viaHit(hits, PL::kViaHigh) == high,
           "VIA-high indexed lookup agrees with decode");
    expect(PL::viaHit(hits, PL::kViaLow) == low,
           "VIA-low indexed lookup agrees with decode");
}

void expectSsiWrites(uint8_t mode, uint8_t offset, bool primary,
                     bool secondary, const char *description) {
    const PL::SsiSelects selects = PL::decodeSsiWrites(mode, offset);
    expect(selects.primary == primary && selects.secondary == secondary,
           description);
}

void expectSelection(PL::AySelection actual, bool primary, bool secondary,
                     const char *description) {
    expect(actual.primary == primary && actual.secondary == secondary,
           description);
}

void expectRoute(PL::AyRoute route, bool reset, bool primary,
                 bool secondary, bool selected_primary,
                 bool selected_secondary, const char *description) {
    expect(route.reset == reset &&
               route.drive_primary == primary &&
               route.drive_secondary == secondary &&
               route.next_selection.primary == selected_primary &&
               route.next_selection.secondary == selected_secondary,
           description);
}

void testModeLatch() {
    uint8_t mode = PL::kModeMockingboard;
    mode = PL::updateModeLatch(mode, 0xC0C0);
    expect(mode == PL::kModeMockingboard,
           "slot-4 $C0C0 leaves Mockingboard mode selected");
    mode = PL::updateModeLatch(mode, 0xC0C5);
    expect(mode == PL::kModePhasor,
           "slot-4 $C0C5 enters native Phasor mode");
    mode = PL::updateModeLatch(mode, 0xC0C2);
    expect(mode == PL::kModeEchoPlus,
           "slot-4 $C0C2 ORs mode 5 into Echo+ mode 7");
    mode = PL::updateModeLatch(mode, 0xC0CD);
    expect(mode == PL::kModePhasor,
           "slot-4 $C0CD resets and selects native mode 5");
    mode = PL::updateModeLatch(mode, 0xC0CF);
    expect(mode == PL::kModeEchoPlus,
           "slot-4 $C0CF resets and selects Echo+ mode 7");
    mode = PL::updateModeLatch(mode, 0xC0C8);
    expect(mode == PL::kModeMockingboard,
           "slot-4 $C0C8 returns to Mockingboard mode 0");
}

void testViaDecode() {
    expectVia(PL::kModeMockingboard, 0x00, false, true,
              "Mockingboard $Cn00 selects low VIA");
    expectVia(PL::kModeMockingboard, 0x7F, false, true,
              "Mockingboard $Cn7F selects low VIA");
    expectVia(PL::kModeMockingboard, 0x80, true, false,
              "Mockingboard $Cn80 selects high VIA");
    expectVia(PL::kModeMockingboard, 0xFF, true, false,
              "Mockingboard $CnFF selects high VIA");

    expectVia(PL::kModePhasor, 0x00, false, false,
              "native $Cn00 selects neither interleaved VIA");
    expectVia(PL::kModePhasor, 0x10, false, true,
              "native A4 selects low VIA");
    expectVia(PL::kModePhasor, 0x80, true, false,
              "native A7 selects high VIA");
    expectVia(PL::kModePhasor, 0x90, true, true,
              "native A7+A4 selects both VIAs");

    expectVia(PL::kModeEchoPlus, 0x00, true, false,
              "Echo+ aliases low addresses to high VIA");
    expectVia(PL::kModeEchoPlus, 0xFF, true, false,
              "Echo+ aliases high addresses to high VIA");
    expectVia(1, 0x90, false, false,
              "unsupported intermediate mode selects no VIA");
}

struct TimerProbeVia {
    uint8_t ticks = 0;
    uint8_t read_reg = 0xFF;

    void incr_cycle() { ++ticks; }
    uint8_t read(uint8_t reg) {
        read_reg = reg;
        return ticks;
    }
};

// Appletini serves the read value at serve_en; the extra native-mode tick
// lands with the read strobe at data_en, after it.
void testNativeTimerReadTiming() {
    TimerProbeVia t1;
    expect(PL::readVia(PL::kModePhasor, 0x94, t1) == 0 &&
               t1.ticks == 1 && t1.read_reg == 0x04,
           "native T1C-L read samples the VIA, then advances it");

    TimerProbeVia t2;
    expect(PL::readVia(PL::kModePhasor, 0x98, t2) == 0 &&
               t2.ticks == 1 && t2.read_reg == 0x08,
           "native T2C-L read samples the VIA, then advances it");

    TimerProbeVia high;
    expect(PL::readVia(PL::kModePhasor, 0x95, high) == 0 &&
               high.ticks == 0 && high.read_reg == 0x05,
           "native timer-high read has no extra tick");

    TimerProbeVia compatible;
    expect(PL::readVia(PL::kModeMockingboard, 0x84, compatible) == 0 &&
               compatible.ticks == 0 && compatible.read_reg == 0x04,
           "Mockingboard-mode T1C-L timing remains unchanged");

    TimerProbeVia echo;
    expect(PL::readVia(PL::kModeEchoPlus, 0x08, echo) == 0 &&
               echo.ticks == 0 && echo.read_reg == 0x08,
           "Echo+ T2C-L timing remains unchanged");
}

void testCardAudioBuffer() {
    ay::CardAudioBuffer buffer;
    for (unsigned rate : {44100u, 48000u, 96000u, 22051u}) {
        buffer.configure(rate);
        const unsigned block = (rate + 49) / 50;
        for (unsigned count : {1u, block, block + 1, 2 * block, 2 * block + 1, 7 * block + 3}) {
            for (unsigned i = 1; i <= count; ++i) buffer.push(float(i), -float(i));

            // Original overflow policy discarded a whole block at a time.
            unsigned dropped = 0;
            while (count - dropped > 2 * block) dropped += block;
            unsigned next = dropped + 1;
            unsigned calls = 0;
            buffer.flush((count - dropped) * 2 * sizeof(float), [&](const float *data, size_t bytes) {
                ++calls;
                for (size_t i = 0; i < bytes / sizeof(float); i += 2, ++next)
                    expect(data[i] == float(next) && data[i + 1] == -float(next),
                           "double buffer preserves stereo sample order");
            });
            expect(next == count + 1 && buffer.empty(), "flush at exact queue limit");
            expect(calls == (count > block ? 2u : 1u), "submit each occupied block once");
        }
        for (unsigned i = 0; i <= block; ++i) buffer.push(1, 2);
        buffer.flush(block * 2 * sizeof(float), [](const float *, size_t) {
            expect(false, "insufficient queue space must reject both blocks");
        });
        expect(buffer.empty(), "rejected audio does not carry into the next frame");
    }
}

void testSampleClock() {
    for (unsigned rate : {44100u, 48000u, 96000u}) {
        for (uint64_t hz : {1020484u, 1015657u}) {
            ay::SampleClock ticks, blocks;
            unsigned frames = 0, batched = 0;
            for (uint64_t i = 0; i < hz; ++i) {
                frames += ticks.tick(hz, rate);
                if (i % 7 == 0) batched += blocks.advance(std::min<uint64_t>(7, hz - i), hz, rate);
            }
            expect(frames == rate && batched == frames && !ticks.phase && !blocks.phase,
                   "short register intervals preserve the exact sample count");
        }
    }
}

void testLiveSampleClock() {
    for (auto region : {CLOCK_SET_US, CLOCK_SET_PAL}) {
        NClock clock(region);
        const auto hz = clock.get_vid_cycles_per_second();
        InterruptController irq;
        Phasor board(&clock, irq, 4, 44100, {});
        ay::SampleClock samples;
        uint64_t total = 0, frames = 0, rendered = 0;
        // Integrate the entire rate history without reducing the reference
        // after each block. Cross sample boundaries in both directions.
        for (unsigned i = 1; i <= 128; ++i) {
            for (unsigned rate : {44100u, 48000u, 96000u, 48000u}) {
                board.setRate(rate);
                const auto next = (total / hz + 1) * hz;
                const auto edges = (next - total + rate - 1) / rate;
                const int before = failures;
                expect(samples.untilNext(hz, rate) == edges, "next sample after rate switch");
                for (uint64_t cycles : {edges - 1, uint64_t(1), uint64_t(i * 37)}) {
                    total += cycles * rate;
                    frames += samples.advance(cycles, hz, rate);
                    board.advance(cycles, ay::Waveform::Square, [&](PhasorAudio::Stereo) { ++rendered; });
                    expect(frames == total / hz && samples.phase == total % hz,
                           "rate changes preserve fractional sample phase");
                    expect(rendered == total / hz, "live Phasor rate change preserves sample schedule");
                    if (failures != before) return; // avoid cascading failures after a phase error
                }
            }
        }
    }
}

void testAyReset() {
    AY8910 chip;
    chip.setClockRate(1020484, 48000);
    for (bool pin : {false, true}) {
        for (uint8_t reg = 0; reg < 16; ++reg) {
            chip.busCycle(reg, 7);
            chip.busCycle(0x3f, 6);
            const auto before = chip.busCycle(0, 5);
            expect(before.drove_data && before.data != 0, "AY register programmed before reset");
        }
        if (pin) chip.busCycle(0, 0);
        else chip.reset();
        chip.busCycle(0, 4); // release RESET with the bus inactive
        expect(!chip.busCycle(0, 5).drove_data, "AY reset invalidates the register latch");
        for (uint8_t reg = 0; reg < 16; ++reg) {
            chip.busCycle(reg, 7);
            const auto after = chip.busCycle(0, 5);
            expect(after.drove_data && after.data == (reg < 14 ? 0 : reg),
                   reg == 7 ? "AY mixer resets to $00" : "AY reset readback including absent ports");
        }
        for (float level : chip.sample(ay::Waveform::Square))
            expect(level == 0, "all AY channels silent after reset");
    }
}

struct SilentAudio {
    explicit SilentAudio(uint32_t rate) : hz(rate) {}
    uint32_t hz;
    uint32_t rate() const { return hz; }
    ay::Waveform waveform() const { return ay::Waveform::Square; }
    void push(float, float, float) {}
    void clear() {}
};

void testMockingboardSpeechIrq() {
    for (unsigned rate : {44100u, 48000u, 96000u}) {
        NClock clock;
        InterruptController irq;
        MockingboardCard<SilentAudio> board(clock, irq, 4, rate);
        board.reset(true);
        auto tick = [&]() { clock.phase0_low(); clock.phase0_high(); };
        // Offset the start so the request falls between host samples at all rates.
        for (int i = 0; i < 3; ++i) tick();
        board.write(0x8e, 0x82); // enable high VIA CA1 interrupt
        board.write(0x43, 0x80);
        board.write(0x40, 0xcb); // duration mode 3
        board.write(0x42, 0xf0); // 16 slots of 256 XCK edges
        board.write(0x43, 0x0f);
        constexpr unsigned period = 16 * 256;
        for (int request = 0; request < 2; ++request) {
            const auto boundary = clock.get_vid_cycles() + period;
            const auto hz = clock.get_vid_cycles_per_second();
            expect(boundary * rate / hz == (boundary - 1) * rate / hz,
                   "CA1 test boundary does not produce a host sample");
            // Change phonemes during the second interval. With no polling
            // or frame dispatch, CA1 must still fall on the original edge.
            for (unsigned i = 1; i < period; ++i) {
                tick();
                if (request == 1 && i == 1234) board.write(0x40, 0xc5);
            }
            expect(board.ca1High() && !irq.any_irq_asserted(), "Mockingboard CA1 not early");
            tick();
            expect(!board.ca1High() && irq.get_irq(IRQ_SLOT_4), "Mockingboard CA1 on exact XCK edge");
            board.write(0x41, 0x58); // ACK without restarting the duration counter
            expect(board.ca1High() && irq.get_irq(IRQ_SLOT_4), "ACK releases CA1 but leaves IFR latched");
            board.read(0x81); // high VIA ORA clears IFR.CA1
            expect(!irq.any_irq_asserted(), "ORA clears the Mockingboard slot IRQ");
        }
    }
}

void testAyReadback() {
    NClock clock;
    InterruptController irq;
    unsigned rate = 48000;
    MockingboardCard<SilentAudio> mb(clock, irq, 4, rate);
    mb.reset(true);
    NClock phasorClock;
    InterruptController phasorIrq;
    Phasor phasor(&phasorClock, phasorIrq, 4, rate, {});
    phasor.accessModeSwitch(0xc0cd);
    auto check = [](auto &board, auto read, uint8_t port, uint8_t select) {
        constexpr uint8_t expected[] = {
            255, 15, 255, 15, 255, 15, 31, 63, 31, 31, 31, 255, 255, 15, 14, 15
        };
        board.write(port + 2, 0x1f);
        for (uint8_t reg = 0; reg < 16; ++reg) {
            board.write(port + 3, 0xff);
            board.write(port + 1, reg);
            board.write(port, select | 7);
            board.write(port, select | 4);
            board.write(port + 1, 0xff);
            board.write(port, select | 6);
            board.write(port, select | 4);
            board.write(port + 3, 0);
            board.write(port, select | 5);
            expect(read(port + 1) == expected[reg], "AY-3-8913 register readback through VIA");
            board.write(port, select | 4);
        }
    };
    check(mb, [&](uint8_t addr) { return mb.read(addr); }, 0, 0);
    check(phasor, [&](uint8_t addr) { return phasor.read(addr, 0); }, 0x10, 8);
}

void testSharedAy() {
    AY8910 chip;
    auto write = [&](uint8_t r, uint8_t v) {
        chip.busCycle(r, 7);
        chip.busCycle(v, 6);
        expect(chip.busCycle(0, 5).data == v, "immediate AY readback");
    };
    // With eight master clocks per sample, periods zero and one both
    // toggle every sample. The raw divider values remain readable.
    chip.setClockRate(384000, 48000);
    write(0, 0);
    write(2, 1);
    write(7, 0x3c);
    write(8, 15);
    write(9, 15);
    for (int i = 0; i < 8; ++i) {
        const auto sample = chip.sample(ay::Waveform::Square);
        expect(sample[0] == sample[1] && sample[0] == (i % 2 ? 0.f : .25f),
               "AY tone period zero counts as one");
    }

    // At 16 clocks/sample, a zero-period ramp advances two steps per
    // sample. Doubling the Phasor clock doubles the step count again.
    for (unsigned scale : {1u, 2u}) {
        for (unsigned period : {0u, 1u, 2u, 16u}) {
            ay::EnvelopeGenerator env;
            env.setClockRate(768000 * scale, 48000);
            env.setEnvelopePeriod(period);
            unsigned steps = 0;
            for (int i = 0; i < 256; ++i) steps += env.step();
            expect(steps == scale * (period ? 256 / period : 512),
                   "AY envelope divider including period zero");
        }
    }

    chip.setClockRate(768000, 48000);
    write(7, 0x3f);
    write(8, 16);
    write(11, 1);
    for (int shape = 0; shape < 16; ++shape) {
        write(13, shape);
        float last = (shape & 4) ? 0.f : .25f;
        for (int i = 1; i <= 15; ++i) {
            const auto sample = chip.sample(ay::Waveform::Square);
            expect((shape & 4) ? sample[0] > last : sample[0] < last, "16-step AY ramp");
            last = sample[0];
        }
        const float next = chip.sample(ay::Waveform::Square)[0];
        const bool high = shape == 8 || shape == 11 || shape == 13 || shape == 14;
        expect(next == (high ? .25f : 0.f), "AY hold, alternate and continue");
    }
    chip.setResetLine(true);
    expect(chip.sample(ay::Waveform::Square)[0] == 0, "held AY is silent");
    chip.setResetLine(false);
    expect(!chip.busCycle(0, 5).drove_data, "reset invalidates address");
}

void startSpeech(Phasor &card, uint8_t offset, uint8_t filter = 231) {
    card.write(offset + 3, 0x80);
    card.write(offset, 0xcb);
    card.write(offset + 1, 0x58);
    card.write(offset + 2, 0xf0);
    card.write(offset + 4, filter);
    card.write(offset + 3, 15);
}

// Optional Release microbenchmark. Exclude startup, guest execution and SDL.
void benchmarkCard(uint8_t filter) {
    std::printf("SSI FILFREQ %u\n", unsigned(filter));
    using Clock = std::chrono::steady_clock;
    enum Scenario { Idle, Tone, Primary, Both, Warm };
    const char *names[] = {"Idle", "AY tone", "Primary SSI", "Both SSIs", "Warm reset"};
    for (auto scenario : {Idle, Tone, Primary, Both, Warm}) {
        std::array<double, 7> times{};
        float sum = 0;
        for (auto &time : times) {
            NClock clock;
            InterruptController irq;
            Phasor board(&clock, irq, 4, 44100, {});
            if (scenario == Warm) board.reset(false);
            if (scenario == Tone) {
                board.write(2, 7);
                board.write(3, 255);
                for (auto reg : {0, 7, 8}) {
                    board.write(1, reg);
                    board.write(0, 7);
                    board.write(0, 4);
                    board.write(1, reg == 0 ? 100 : reg == 7 ? 0x3e : 15);
                    board.write(0, 6);
                    board.write(0, 4);
                }
            }
            if (scenario == Primary || scenario == Both) {
                board.accessModeSwitch(0xc0cd);
                startSpeech(board, scenario == Primary ? 0x40 : 0x60, filter);
            }
            const auto hz = clock.get_vid_cycles_per_second();
            unsigned pending = 0;
            const auto start = Clock::now();
            for (uint64_t i = 1; i <= hz; ++i) {
                ++pending;
                if (!board.tickTimers() && pending < 17030 && i != hz) continue;
                board.advance(pending, ay::Waveform::Square, [&](PhasorAudio::Stereo out) {
                    sum += out.left + out.right;
                });
                pending = 0;
            }
            time = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }
        std::sort(times.begin(), times.end());
        std::printf("%-12s %7.3f ms per emulated second (sum %.9g)\n",
                    names[scenario], times[times.size() / 2], sum);
    }
}

void testHostRates() {
    NClock clock;
    InterruptController irq;
    const auto hz = clock.get_vid_cycles_per_second();
    Phasor board(&clock, irq, 4, 48000, {});
    for (unsigned rate : {96000u, 44100u, 48000u}) {
        board.setRate(rate);
        board.reset(true);
        board.accessModeSwitch(0xc0cd);
        startSpeech(board, 0x40);
        unsigned frames = 0;
        float peak = 0;
        bool isolated = true;
        uint64_t elapsed = 0;
        for (uint64_t i = 1; i <= hz; ++i) {
            ++elapsed;
            if (!board.tickTimers() && elapsed < 17030 && i != hz) continue;
            board.advance(elapsed, ay::Waveform::Square, [&](PhasorAudio::Stereo out) {
                ++frames;
                peak = std::max(peak, std::abs(out.right));
                isolated &= out.left == 0;
            });
            elapsed = 0;
        }
        expect(frames == rate && isolated && peak > 100.f / 32768, "host rate and primary speech routing");
    }

    // Vary the remainder at the exact point of a downward rate switch.
    // The filter should pass a settled DC value through every transition.
    PhasorAudio::ToneFilter tone;
    const PhasorAudio::ToneControls warm{0, 0, 0, 0, 8, true};
    for (int i = 0; i < 2048; ++i) tone.process(1000, 1000, warm);
    // Changing the host rate must retain the settled filter state.
    const auto settled = tone.process(1000, 1000, warm);
    bool stable = true;
    for (int i = 1; i <= 128; ++i) {
        tone.setRate(96000);
        for (int j = 0; j < i; ++j) tone.process(1000, 1000, warm);
        tone.setRate(44100);
        const auto sample = tone.process(1000, 1000, warm);
        stable &= sample.left == settled.left && sample.right == settled.right;
    }
    expect(stable, "high to low device-rate transitions preserve filter state");
}

// Compare a compatible VIA with the unmodified Mockingboard AY sum,
// allowing only the Phasor DC blocker. Include writes inside a sample.
void testCompatibleMix() {
    NClock clock;
    InterruptController irq;
    constexpr unsigned rate = 44100;
    const auto hz = clock.get_vid_cycles_per_second();
    Phasor board(&clock, irq, 4, rate, {});
    AY8910 chip;
    chip.setClockRate(hz, rate);
    ay::SampleClock samples;
    PhasorAudio::AyCoupling coupling;
    coupling.setRate(rate);
    board.write(2, 7);
    board.write(3, 255);
    auto write = [&](uint8_t reg, uint8_t value) {
        board.write(1, reg);
        board.write(0, 7);
        board.write(0, 4);
        board.write(1, value);
        board.write(0, 6);
        board.write(0, 4);
        chip.busCycle(reg, 7);
        chip.busCycle(value, 6);
    };
    write(0, 121);
    write(2, 58);
    write(7, 0x3c);
    write(8, 13);
    bool match = true, audible = false;
    for (auto waveform : {ay::Waveform::Square, ay::Waveform::SoftSquare}) {
        for (unsigned block : {1, 16, 7, 529, 987, 17030}) {
            write(9, block & 15);
            for (unsigned i = 0; i < block; ++i) board.tickTimers();
            uint64_t count = 0;
            board.advance(block, waveform, [&](PhasorAudio::Stereo frame) {
                ++count;
                const auto v = chip.sample(waveform);
                const auto expected = coupling.process(0, v[0] + v[1] + v[2]);
                match &= frame.left == 0 && frame.right == expected.right;
                audible |= frame.right != 0;
            });
            match &= count == samples.advance(block, hz, rate);
        }
    }
    expect(match && audible, "compatible AY samples match Mockingboard plus DC removal");
}

void testBatchTiming() {
    NClock clock;
    InterruptController irq;
    Phasor board(&clock, irq, 4, 44100, {});
    auto run = [&](unsigned block) {
        board.reset(true);
        board.setRate(44100);
        board.accessModeSwitch(0xc0cd);
        startSpeech(board, 0x40);
        std::vector<float> audio;
        unsigned pending = 0, first = 0;
        for (unsigned cycle = 1; cycle <= 20000; ++cycle) {
            ++pending;
            const bool due = board.tickTimers();
            if (due && !first) first = cycle;
            if (due || pending == block || cycle == 511 || cycle == 9000 || cycle == 20000) {
                board.advance(pending, ay::Waveform::Square, [&](PhasorAudio::Stereo frame) {
                    audio.push_back(frame.right);
                });
                pending = 0;
            }
            if (cycle == 511) board.write(0x42, 0xe0); // current slot keeps its original period
            if (cycle == 9000) board.setRate(96000);
            if (cycle == 7679) expect(!irq.any_irq_asserted(), "batched speech IRQ not early");
            if (cycle == 7680) expect(irq.get_irq(IRQ_SLOT_4), "batched speech IRQ on exact edge");
        }
        expect(first == 7680, "live RATE write reschedules the first request");
        return audio;
    };
    const auto single = run(1);
    expect(single == run(17030), "frame batches match single-cycle rendering across rate changes");
}

void testBoard() {
    NClock clock;
    InterruptController irq;
    PhasorAudio::WideStereo out{};
    Phasor board(&clock, irq, 4, 48000, {});
    auto tick = [&]() {
        board.tickTimers();
        bool ready = false;
        board.advance(1, ay::Waveform::Square, [&](PhasorAudio::Stereo frame) {
            out = {int(std::lround(frame.left * 32768)), int(std::lround(frame.right * 32768))};
            ready = true;
        });
        return ready;
    };
    board.accessModeSwitch(0xc0cd);
    board.write(0x14, 10);
    board.write(0x15, 0);
    board.write(0x18, 0);
    board.write(0x19, 0);
    board.write(0x1e, 0xa0);
    tick();
    expect(!irq.any_irq_asserted() && board.read(0x14, 0) == 10 && irq.get_irq(IRQ_SLOT_4),
           "native T1 read ticks T2 on the same VIA after sampling");
    board.reset(true);
    board.accessModeSwitch(0xc0cd);
    board.write(0x12, 0x1f);
    board.write(0x13, 0xff);
    auto writeAy = [&](uint8_t reg, uint8_t value, uint8_t select, uint8_t port = 0x10) {
        board.write(port + 1, reg);
        board.write(port, select | 7);
        board.write(port, select | 4);
        board.write(port + 1, value);
        board.write(port, select | 6);
        board.write(port, select | 4);
    };
    writeAy(0, 100, 8);
    writeAy(7, 0x3e, 8);
    writeAy(8, 15, 8);
    auto crossings = [&]() {
        int rising = 0;
        bool high = false;
        for (int i = 0; i < 160000; ++i) {
            if (!tick()) continue;
            if (!high && out.right > 500) ++rising;
            high = out.right > 500;
        }
        return rising;
    };
    const int native = crossings();
    board.accessModeSwitch(0xc0c8);
    const int normal = crossings();
    expect(std::abs(normal - 100) <= 1 && std::abs(native - 200) <= 1,
           "native AY doubles pitch and switching back restores it");
    board.accessModeSwitch(0xc0cd);
    writeAy(8, 0, 8);
    writeAy(0, 100, 16);
    writeAy(7, 0x3e, 16);
    writeAy(8, 15, 16);
    expect(std::abs(crossings() - 200) <= 1, "secondary AY independently audible");
    board.write(0x10, 0);
    for (int i = 0; i < 200000; ++i) tick();
    expect(std::abs(out.left) < 10 && std::abs(out.right) < 10, "PB2 holds both AY banks reset");

    // mb-audit holds eleven DACs at maximum while key 1 toggles the twelfth.
    board.reset(true);
    board.accessModeSwitch(0xc0cd);
    board.write(0x92, 0x1f);
    board.write(0x93, 0xff);
    writeAy(7, 0x3f, 0, 0x90);
    for (int reg : {8, 9, 10}) writeAy(reg, 15, 0, 0x90);
    writeAy(0, 255, 8);
    writeAy(1, 3, 8);
    for (int i = 0; i < 250000; ++i) tick();
    expect(std::abs(out.left) < 12 && std::abs(out.right) < 12, "steady AY bias decays");
    writeAy(7, 0x3e, 8);
    auto checkTone = [&](bool right) {
        int rising = 0, leakage = 0, peak = 0;
        bool low = false;
        for (int i = 0; i < 204600; ++i) {
            if (!tick()) continue;
            const int value = right ? out.right : out.left;
            leakage = std::max(leakage, std::abs(right ? out.left : out.right));
            if (i > 160000) peak = std::max(peak, std::abs(value));
            if (value < -500) low = true;
            if (low && value > 500) {
                ++rising;
                low = false;
            }
        }
        expect(std::abs(rising - 25) <= 1, "native tone survives full DAC bias");
        expect(leakage < 2, "opposite VIA stays silent");
        expect(peak > 4000 && peak < 4800, "single AY voice retains Mockingboard gain");
    };
    checkTone(true);
    writeAy(7, 0x3f, 8);
    for (int i = 0; i < 250000; ++i) tick();
    writeAy(0, 255, 8, 0x80);
    writeAy(1, 3, 8, 0x80);
    writeAy(7, 0x3e, 8, 0x80);
    checkTone(false);

    for (unsigned rate : {44100u, 48000u, 96000u}) {
        board.setRate(rate);
        board.reset(true);
        board.accessModeSwitch(0xc0cd);
        startSpeech(board, 0x60);
        for (int i = 1; i < 4096; ++i) {
            tick();
            if (i == 2000) board.setRate(96000);
        }
        expect(!irq.any_irq_asserted() && board.read(0x40, 0x55) == 0x55,
               "both sockets wait the full XCK interval");
        tick();
        expect(irq.get_irq(IRQ_SLOT_4) && board.read(0x60, 0x55) == 0xd5,
               "broadcast completion overlays D7 on the floating bus");
        board.write(0x21, 0x58);
        expect(irq.get_irq(IRQ_SLOT_4) && board.read(0x60, 0x55) == 0x55,
               "secondary owns D7 while primary still asserts IRQ");
        board.write(0x8e, 0x82);
        board.accessModeSwitch(0xc0c8);
        expect((board.read(0x8d, 0) & 0x82) == 0x82, "pending primary transfers to VIA-B");
        board.accessModeSwitch(0xc0cd);
        board.write(0x41, 0x58);
        expect(irq.get_irq(IRQ_SLOT_4), "speech ACK preserves the VIA IRQ");
        board.read(0x81, 0);
        expect(!irq.any_irq_asserted(), "last source releases IRQ");
    }
    board.reset(false);
    startSpeech(board, 0x20);
    for (int i = 0; i < 4096; ++i) tick();
    expect((board.read(0x0d, 0) & 2) && !(board.read(0x8d, 0) & 2),
           "compatible secondary completion reaches only VIA-A");
}

// Independent, per-clock model of the three Q12 poles in F1.3.11
// mockingboard_audio_mix.sv, using the menu's +8 warmth and flat EQ.
void testAppletiniWarmth() {
    PhasorAudio::ToneFilter filter;
    int32_t state[3]{};
    const unsigned shift[] = {15,13,12};
    uint32_t phase = 1203220;
    bool half = false;
    int worst = 0;
    uint32_t rng = 7;
    for (unsigned i = 0; i < 8192; ++i) {
        rng = rng * 1664525u + 1013904223u;
        const int input = int(rng >> 16) - 32768;
        const unsigned period = ~phase / 1546188u + 1;
        phase += period * 1546188u;
        const unsigned clocks = (period + !half) / 2;
        if (period & 1) half = !half;
        for (unsigned n = 0; n < clocks; ++n) {
            for (unsigned j = 0; j < 3; ++j) {
                state[j] += (input * 4096 - state[j]) >> shift[j];
            }
        }
        const int warm_band = (state[1] >> 12) - (state[0] >> 12);
        const int high_band = input - (state[2] >> 12);
        int expected = input + warm_band + ((-high_band) >> 2);
        if (std::abs(expected) > 20480) {
            const int excess = std::abs(expected) - 20480;
            const int magnitude = 20480 + excess / 2 + excess / 8;
            expected = expected < 0 ? -magnitude : magnitude;
        }
        expected = std::clamp(expected, -32768, 32767);
        const auto actual = filter.process(input / 32768.f, 0, {0, 0, 0, 0, 8, true});
        worst = std::max(worst, std::abs(std::clamp(int(std::lround(actual.left * 32768)), -32768, 32767) - expected));
        if (actual.right != 0) {
            expect(false, "left tone impulse leaked into the right channel");
            break;
        }
    }
    expect(worst <= 4, "sample-domain warmth tracks the F1.3.11 clocked poles within 4 PCM counts");

    // A settled DC signal exercises bass/volume gains and the nonlinear
    // boost scale. Warm and high bands vanish when the input falls onto zero.
    auto settled = [](PhasorAudio::ToneControls controls) {
        PhasorAudio::ToneFilter tone;
        PhasorAudio::Stereo out{};
        for (int i = 0; i < 2048; ++i) out = tone.process(-1000, 0, controls);
        return int(std::lround(out.left));
    };
    expect(settled({8,0,0,0}) == -4000 && settled({-8,0,0,0}) == 0,
           "bass boost x4 and full bass cut at DC");
    expect(settled({0,0,0,8}) == -2000 && settled({0,0,0,-8}) == 0,
           "master volume uses one eighth per step");
}

void testSsiDecode() {
    expectSsiWrites(PL::kModeMockingboard, 0x40, true, false,
                    "Mockingboard A6 selects primary SSI");
    expectSsiWrites(PL::kModeMockingboard, 0x20, false, true,
                    "Mockingboard A5 selects secondary SSI");
    expectSsiWrites(PL::kModeMockingboard, 0x60, true, true,
                    "Mockingboard A6+A5 broadcasts to both SSIs");
    expectSsiWrites(PL::kModePhasor, 0x60, true, true,
                    "native A6+A5 broadcasts to both SSIs");
    expectSsiWrites(PL::kModeMockingboard, 0x00, false, false,
                    "SSI sockets are idle without A6 or A5");
    expectSsiWrites(PL::kModeEchoPlus, 0x60, false, false,
                    "Echo+ hides both SSI sockets");

    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x40) ==
               PL::SsiSocket::Primary,
           "native A6 reads primary SSI D7");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x20) ==
               PL::SsiSocket::Secondary,
           "native A5 reads secondary SSI D7");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x60) ==
               PL::SsiSocket::Secondary,
           "secondary SSI has native D7 priority on A6+A5");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x50) ==
               PL::SsiSocket::None,
           "native A4 VIA select suppresses SSI status reads");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0xC0) ==
               PL::SsiSocket::None,
           "native A7 VIA select suppresses SSI status reads");
    expect(PL::nativeStatusSocket(PL::kModeMockingboard, 0x40) ==
               PL::SsiSocket::None,
           "Mockingboard mode has no native D7 readback");
    expect(PL::nativeStatusSocket(PL::kModeEchoPlus, 0x40) ==
               PL::SsiSocket::None,
           "Echo+ mode has no SSI D7 readback");

    expect(PL::nativeStatusValue(0xD5, false) == 0x55,
           "not-ready status clears D7 and preserves floating low bits");
    expect(PL::nativeStatusValue(0x55, true) == 0xD5,
           "ready status sets D7 and preserves floating low bits");
}

void testAyDecode() {
    constexpr PL::AySelection none{false, false};
    constexpr PL::AySelection primary_only{true, false};
    constexpr PL::AySelection both{true, true};

    expect(PL::ayControlPinsChanged(0x00),
           "ORB writes update AY control and RESET pins");
    expect(PL::ayControlPinsChanged(0x02),
           "DDRB writes can assert or release AY RESET");
    expect(!PL::ayControlPinsChanged(0x01) &&
               !PL::ayControlPinsChanged(0x03),
           "Port A writes do not change AY control pins");

    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x03, both),
                true, true, true, false, false,
                "AY reset drives both banks and clears selection");
    expectRoute(PL::decodeAyRoute(PL::kModeMockingboard, PL::kViaLow,
                                  0x1F, none),
                false, true, false, false, false,
                "Mockingboard ignores Phasor chip-select pins");

    const PL::AyRoute latch_primary =
        PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow, 0x0F, none);
    expectRoute(latch_primary, false, true, false, true, false,
                "native primary latch drives and selects primary AY");
    const PL::AyRoute latch_secondary =
        PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow, 0x17, none);
    expectRoute(latch_secondary, false, true, true, true, true,
                "native secondary latch is observed by both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x07, none),
                false, true, true, true, true,
                "native latch with both selects drives both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x1F, both),
                false, false, false, true, true,
                "native latch with neither select preserves selection");

    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0D, primary_only),
                false, true, false, true, false,
                "native primary transfer reaches selected primary AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x15, both),
                false, false, true, true, true,
                "native secondary transfer reaches selected secondary AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x05, both),
                false, true, true, true, true,
                "native transfer with both selects broadcasts to both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0D, both),
                false, true, true, true, true,
                "selected secondary AY follows a primary transfer");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x1D, both),
                false, false, false, true, true,
                "native transfer with neither chip select drives no AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0C, both),
                false, false, false, true, true,
                "native inactive bus command drives no AY");

    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaLow,
                                  0x17, none),
                false, false, false, true, true,
                "Echo+ low VIA has no AY route");
    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaHigh,
                                  0x17, none),
                false, true, true, true, true,
                "Echo+ high VIA secondary latch reaches both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaHigh,
                                  0x0D, both),
                false, true, true, true, true,
                "Echo+ primary transfer can broadcast to selected secondary");

    expect(PL::combineAyRead(false, 0x12, false, 0x34) == 0xFF,
           "undriven AY read returns pull-ups");
    expect(PL::combineAyRead(true, 0x12, false, 0x34) == 0x12,
           "primary-only AY read returns primary data");
    expect(PL::combineAyRead(false, 0x12, true, 0x34) == 0x34,
           "secondary-only AY read returns secondary data");
    expect(PL::combineAyRead(true, 0x12, true, 0x81) == 0x93,
           "dual AY read wire-ORs both data sources");

    expectSelection(latch_primary.next_selection, true, false,
                    "primary latch selection is retained for transfers");
    expectSelection(latch_secondary.next_selection, true, true,
                    "secondary latch selection is retained for transfers");
}

void testAudioMixer() {
    using namespace PhasorAudio;
    SpeechMixer mixer;
    mixer.setSamples(10000, -20000);
    expect(mixer.output().left == 10000 && mixer.output().right == -20000,
           "SSI0 is secondary/left and SSI1 is primary/right at reset");
    mixer.setPrimary(124);
    expect(mixer.output().left == 10000, "primary arrival holds the secondary sample");

    mixer.setSamples(16384, 0);
    mixer.setControls(0, 0x88);
    expect(mixer.output().right == 0, "control changes wait for an audio tick");
    mixer.tick();
    expect(mixer.output().right == 64, "first pan step is 64 Q14 units");
    for (int i = 1; i < 256; ++i) mixer.tick();
    expect(mixer.output().left == 16384 && mixer.output().right == 16384,
           "center pan gives full gain on both channels");
    mixer.setControls(5, 0x88);
    for (int i = 0; i < 512; ++i) mixer.tick();
    mixer.setSamples(32767, 32767);
    expect(mixer.output().left == 32767.f * (29135.f / 8192) && mixer.output().right == mixer.output().left,
           "full-level centered sockets retain the 18-bit gain sum");
    mixer.setSamples(-32768, -32768);
    expect(mixer.output().left == -116540, "negative PCM endpoint preserves gain");
    mixer.reset();
    mixer.setSamples(-1234, 5678);
    expect(mixer.output().left == -1234 && mixer.output().right == 5678,
           "reset discards gain ramps and holds");

    AyCoupling coupling;
    for (unsigned rate : {44100u, 48000u, 96000u}) {
        coupling.setRate(rate);
        coupling.reset();
        auto ac = coupling.process(1.5f, 0);
        expect(ac.left > 1.49f && ac.right == 0, "full AY sum retains headroom");
        for (unsigned i = 1; i < rate / 10; ++i) ac = coupling.process(1.5f, 0);
        expect(std::abs(ac.left - 1.5 * std::exp(-1.6 * ay::detail::PI)) < 1e-7, "8 Hz coupling has rate-independent decay");
        const double falling = (ac.left - 1.5) * std::exp(-16 * ay::detail::PI / rate);
        expect(std::abs(coupling.process(0, 0).left - falling) < 1e-7, "falling edge retains headroom");
    }
    ToneFilter filter;
    bool transparent = true;
    for (int i = -32768; i <= 32767; ++i) {
        const float input = (i + 0.375f) / 32768.f;
        auto flat = filter.process(input, -input, {});
        transparent &= flat.left == input && flat.right == -input;
    }
    expect(transparent, "neutral mix retains sub-PCM precision");
    const auto limited = filter.process(0.875f, -0.875f, {0, 0, 0, 0, 0, true});
    expect(limited.left == 0.78125f && limited.right == -0.78125f, "limiter works without EQ");
    const auto warm = filter.process(0.25f, 0, {0, 0, 0, 0, 4, false});
    expect(warm.left != 0.25f && warm.right == 0, "warmth works without limiting");
    auto loud = filter.process(1.75f, -1.75f, {});
    expect(loud.left == 1.75f && loud.right == -1.75f, "preserve float headroom for SDL");
    expect(panSample(16,11).left == 9 && panSample(16,11).right == 16 &&
           panSample(16,5).left == 16 && panSample(16,5).right == 10,
           "optional Appletini AY pan weights");
}

} // namespace

int main(int argc, char **argv) {
    if (argc >= 2 && std::strcmp(argv[1], "--benchmark") == 0) {
        char *end = nullptr;
        const long filter = argc == 3 ? std::strtol(argv[2], &end, 10) : 231;
        if (argc > 3 || (end && (end == argv[2] || *end)) || filter < 0 || filter > 255) {
            std::fprintf(stderr, "Usage: phasor --benchmark [FILFREQ 0..255]\n");
            return 2;
        }
        benchmarkCard(static_cast<uint8_t>(filter));
        return 0;
    }
    testModeLatch();
    testViaDecode();
    testNativeTimerReadTiming();
    testSampleClock();
    testLiveSampleClock();
    testAyReset();
    testMockingboardSpeechIrq();
    testCardAudioBuffer();
    testAyReadback();
    testSharedAy();
    testBoard();
    testCompatibleMix();
    testBatchTiming();
    testHostRates();
    testAppletiniWarmth();
    testSsiDecode();
    testAyDecode();
    testAudioMixer();

    if (failures != 0) {
        std::fprintf(stderr, "%d Phasor test(s) failed\n", failures);
        return 1;
    }
    std::puts("Phasor tests passed");
    return 0;
}
