// Optional comparison of the complete F1.3.11 Phasor output stage.
#include "Vmockingboard_audio_mix.h"
#include "../../src/devices/mockingboard/PhasorAudio.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>

namespace {
using PhasorAudio::ToneControls;
using PhasorAudio::WideStereo;

void clockFabric(Vmockingboard_audio_mix& rtl) {
    rtl.clk = 0;
    rtl.eval();
    rtl.clk = 1;
    rtl.eval();
}

uint32_t controlsWord(const ToneControls& controls, int warmth) {
    return (controls.bass & 31) | ((controls.mid & 31) << 5) |
           ((controls.treble & 31) << 10) | (warmth << 15) |
           ((controls.volume & 31) << 20);
}

// Make sharp steps and plateaus as well as independent sample-to-sample
// variation. The first plateau forces clipping and four-AY cancellation.
uint32_t nextValue(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return state;
}

bool compare(const ToneControls& controls, bool flat, unsigned max_peak, double max_rms) {
    Vmockingboard_audio_mix rtl;
    rtl.card_enabled = 1;
    rtl.rstn = 0;
    clockFabric(rtl);
    rtl.rstn = 1;
    rtl.audio_control = controlsWord(controls, flat ? 0 : 8);
    PhasorAudio::ToneFilter tone;
    uint32_t sample_clock = 1203220;
    uint32_t random = 3;
    unsigned peak = 0;
    uint64_t squared_error = 0;
    constexpr unsigned samples = 768;
    for (unsigned sample = 0; sample < samples; ++sample) {
        const unsigned mode = (sample / 32) % 3; // native, Echo+, Mockingboard
        rtl.phasor_native = mode == 0;
        rtl.echo_plus = mode == 1;
        const int chip_mask = mode == 0 ? 15 : mode == 1 ? 10 : 3;
        WideStereo ay{};
        uint64_t pan_word = 0;
        for (int channel = 0; channel < 12; ++channel) {
            const uint32_t bits = nextValue(random);
            const bool plateau = sample % 64 < 16;
            const int dac = plateau ? 255 : int(bits >> 24);
            const uint8_t pan = plateau ? 8 : (bits >> 16) & 15;
            pan_word |= uint64_t(pan) << (4 * channel);
            rtl.channel[channel] = dac;
            if (chip_mask & (1 << (channel / 3))) {
                const auto panned = PhasorAudio::panSample(dac, pan);
                ay.left += panned.left;
                ay.right += panned.right;
            }
        }
        rtl.pan = pan_word;
        const int left = sample % 64 < 16 ? -32768 : int(nextValue(random) >> 15) - 65536;
        const int right = sample % 64 < 16 ? 32767 : int(nextValue(random) >> 15) - 65536;
        rtl.ssi_mix_l = left & 0x3ffff;
        rtl.ssi_mix_r = right & 0x3ffff;
        const int16_t base_l = PhasorAudio::mixCardPcm(ay.left, left);
        const int16_t base_r = PhasorAudio::mixCardPcm(ay.right, right);
        const WideStereo expected = flat ? WideStereo{base_l, base_r} :
                                          tone.process(base_l, base_r, controls);

        constexpr uint32_t tick_step = 1546188;
        const unsigned period = ~sample_clock / tick_step + 1;
        sample_clock += period * tick_step;
        for (unsigned clock = 0; clock < period; ++clock) clockFabric(rtl);
        const int delta_l = int16_t(rtl.audio_l) - expected.left;
        const int delta_r = int16_t(rtl.audio_r) - expected.right;
        peak = std::max<unsigned>(peak, std::max(std::abs(delta_l), std::abs(delta_r)));
        squared_error += int64_t(delta_l) * delta_l + int64_t(delta_r) * delta_r;
    }
    rtl.final();
    const double rms = std::sqrt(double(squared_error) / (2 * samples));
    std::printf("%s bass=%d mid=%d treble=%d volume=%d: peak=%u RMS=%.3f PCM\n",
                flat ? "Flat" : "Tone", controls.bass, controls.mid,
                controls.treble, controls.volume, peak, rms);
    return peak <= max_peak && rms <= max_rms;
}
} // namespace

int main() {
    if (!compare({}, true, 0, 0)) return 1;
    struct Preset {
        ToneControls controls;
        unsigned peak;
        double rms;
    };
    // The host integrates each pole once per 48 kHz period. These limits
    // include the RTL pipeline delay and truncation at each fabric update.
    for (const Preset& preset : std::array<Preset, 5>{{
             {{}, 25, 8}, {{8, 0, 0, 0}, 44, 13}, {{0, -6, 8, 0}, 41, 6.5},
             {{-8, 0, -8, 0}, 26, 9}, {{3, 6, -2, -5}, 84, 30}}}) {
        if (!compare(preset.controls, false, preset.peak, preset.rms)) return 1;
    }
    return 0;
}
