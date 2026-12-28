// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the shared chips without a slot decoder or host audio device.
#include "devices/mockingboard/AY8910-2.hpp"
#include "devices/mockingboard/Ssi263.hpp"

#include <cstdlib>

uint64_t debug_level = 0;

static void check(bool condition, const char *what) {
    if (!condition) {
        std::printf("FAIL %s\n", what);
        std::exit(1);
    }
}

static void ay_pair() {
    AY8910s pair(nullptr, nullptr, nullptr);
    auto write = [&](int chip, int reg, int value, uint64_t tick) {
        pair.busCycle(chip, reg, 7, tick);
        pair.busCycle(chip, value, 6, tick);
    };
    write(0, Mixer_Control, 0x3f, 0);
    write(0, Ampl_A, 15, 0);
    write(1, Mixer_Control, 0x3f, 0);
    write(1, Ampl_C, 13, 0);
    write(1, A_Tone_Low, 128, 0);
    pair.setClockMultiplier(2, 46);
    pair.setClockMultiplier(1, 92);

    const auto sample = pair.sampleAt(23);
    check(sample[0] == normalized_levels[15] && sample[1] == normalized_levels[13],
          "independent AY levels before stereo routing");
    const auto &osc = pair.chips[1].tone_channels[0].osc;
    const uint64_t phase = (1020484ull << 32) / (16ull * 128 * OUTPUT_SAMPLE_RATE_INT);
    const uint64_t twice = (2040968ull << 32) / (16ull * 128 * OUTPUT_SAMPLE_RATE_INT);
    check(osc.getPhase() == phase, "future clock change must not affect current sample");
    pair.sampleAt(46);
    pair.sampleAt(69);
    pair.sampleAt(92);
    check(osc.getPhase() == 2 * phase + 2 * twice, "clock changes preserve phase");

    pair.setResetLine(1, true, 138);
    check(pair.read_register(1, Ampl_C) == 0, "reset visible immediately on bus");
    check(pair.sampleAt(115)[1] == normalized_levels[13], "reset does not mute earlier PCM");
    check(pair.sampleAt(138)[1] == 0, "reset silences selected chip");
    check(pair.sampleAt(161)[0] == normalized_levels[15], "other chip keeps playing");
    check(osc.getPhase() == 0, "held reset stops divider");
    pair.setResetLine(1, false, 170);
    check(!pair.busCycle(1, 0, 5, 170).drove_data, "release leaves latch invalid");
    write(1, A_Tone_Low, 128, 171);
    pair.sampleAt(184);
    check(osc.getPhase() == phase, "released chip restarts with clean phase");
}

static void ay_resync() {
    AY8910s raw(nullptr, nullptr, nullptr);
    raw.setResetLine(0, true, 1);
    raw.sampleAt(23);
    raw.setResetLine(0, false, 30);
    raw.setClockMultiplier(2, 31);
    raw.syncHorizon();
    raw.busCycle(0, A_Tone_Low, 7, 32);
    raw.busCycle(0, 128, 6, 33);
    raw.sampleAt(46);
    const uint64_t step = (2040968ull << 32) / (16ull * 128 * OUTPUT_SAMPLE_RATE_INT);
    check(raw.chips[0].tone_channels[0].osc.getPhase() == step,
          "sync without a device clock retains reset release and clock switch");

    // The default Mockingboard path skips all but one frame after a stall.
    // Retain the release and register writes in the skipped interval and
    // apply the silence command only halfway through the rendered frame.
    struct TestClock : NClock { using NClock::tick_vid; } clock;
    const auto frame = clock.get_vid_cycles_per_frame();
    for (bool resync : {false, true}) {
        std::vector<float> pcm;
        AY8910s pair(&pcm, &clock, nullptr);
        pair.busCycle(0, 0, 0, 1);
        pair.generateSamples(frame);
        pcm.clear();
        pair.busCycle(0, 0, 4, frame + 1);
        pair.queueRegisterChange(frame + 2, 0, Mixer_Control, 0x3f);
        pair.queueRegisterChange(frame + 3, 0, Ampl_A, 15);
        pair.queueRegisterChange(5 * frame + frame / 2, 0, Ampl_A, 0);
        if (resync) {
            for (uint64_t t = 0; t < 6 * frame; ++t) clock.tick_vid();
            pair.syncHorizon();
        }
        pair.generateSamples(6 * frame);
        check(pcm.size() >= 4 && pcm.front() == normalized_levels[15] && pcm[pcm.size() - 2] == 0,
              "skip old audio without dropping control events or applying future writes early");
    }
}

static void ay_readback() {
    AY8910s gi(nullptr, nullptr, nullptr, AY8910s::Model::AY8913);
    AY8910s legacy(nullptr, nullptr, nullptr);
    for (auto *pair : {&gi, &legacy}) {
        for (int r : {1, 6, 7, 8, 13, 14, 15}) {
            pair->busCycle(0, r, 7, 0);
            pair->busCycle(0, 0xff, 6, 0);
            auto result = pair->busCycle(0, 0, 5, 0);
            const int mask = r >= 14 ? r : r == 7 ? 63 : r == 6 || r == 8 ? 31 : 15;
            check(result.drove_data && result.data == (pair == &gi ? mask : 255),
                  "model-specific readback of register bits and ports");
        }
    }
}

static void clock_ticks(Ssi263 &chip, int ticks) {
    while (ticks-- > 0) chip.clockXck();
}

static void start(Ssi263 &chip, int function) {
    chip.write(3, 0x80);
    chip.write(2, 0xf0);
    chip.write(0, function << 6);
    chip.write(3, 0);
}

static void speech() {
    // mb-audit T263_2 exercises modes 3/0, 2/0, 1/0, polling D7
    // independently of the physical A/!R pin.
    Ssi263 chip(1020484, OUTPUT_SAMPLE_RATE_INT, Ssi263::Timing::External);
    for (int mode : {3, 2, 1}) {
        for (int fn : {mode, 0}) {
            start(chip, fn);
            const int frames = mode == 1 ? 1 : 4 - fn;
            clock_ticks(chip, frames * 4096 - 1);
            check(!chip.ready() && !chip.request(), "no early completion");
            chip.clockXck();
            check(chip.ready() && chip.request() == (fn != 0), "D7 and A/!R gating");
            check(chip.reg(0) == fn << 6, "mode masking preserves guest duration");
        }
    }

    start(chip, 3);
    float samples[512];
    check(chip.run(512, samples) == 512 && !chip.ready(), "PCM cannot drive external IRQ");
    clock_ticks(chip, 4096);
    chip.write(4, 230);
    check(chip.request(), "filter change leaves request latched");
    clock_ticks(chip, 1024);
    chip.write(1, 0x60);
    check(!chip.request() && !chip.ready(), "inflection acknowledges both pins");
    clock_ticks(chip, 3072);
    check(chip.request(), "acknowledge does not restart phoneme timer");
    chip.write(3, 0x80);
    clock_ticks(chip, 8192);
    check(!chip.request() && !chip.ready(), "power down releases request and stops timer");

    // AE Phasor Rev E capture, PAL-01: PA at tick 840 followed by
    // a new R0 at tick 850. D7 was already high at tick 853/854.
    // RATE=8, DUR=0, with phoneme timing retained while IRQs are off.
    start(chip, 2);
    chip.write(3, 0x80);
    chip.write(2, 0x80);
    chip.write(0, 0);
    chip.write(3, 0);
    constexpr int interval = 4096 * 8 * 4;
    constexpr int tenth_second = 102048;
    clock_ticks(chip, tenth_second);
    check(!chip.ready(), "first response still pending");
    chip.write(0, 0x05);
    check(chip.reg(0) == 0x05, "new phoneme loads immediately");
    clock_ticks(chip, interval - tenth_second - 1);
    check(!chip.ready(), "no early response on an in-flight R0 write");
    chip.clockXck();
    check(chip.ready() && !chip.request(), "in-flight R0 preserves the D7 deadline");
    chip.write(0, 0xc0);
    check(!chip.ready(), "R0 acknowledges a completed response");
    clock_ticks(chip, 4096 * 8);
    check(chip.ready(), "R0 after completion starts the new interval");

    Ssi263 ordinary(1020484, OUTPUT_SAMPLE_RATE_INT);
    start(ordinary, 3);
    ordinary.run(512, samples);
    check(ordinary.request(), "default Mockingboard completion still follows PCM");
}

int main() {
    ay_pair();
    ay_resync();
    ay_readback();
    speech();
    std::puts("PASS AY and SSI interfaces");
}
