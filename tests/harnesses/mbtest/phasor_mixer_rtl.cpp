// Differential test of F1.3.11's two-voice mixer. The FPGA consumes each
// socket's valid pulse independently; compare when both channels publish.
#include "Vssi263_stereo_mixer.h"
#include "../../../src/devices/mockingboard/PhasorAudio.hpp"

#include <cstdint>
#include <cstdio>
#include <stdexcept>

namespace {
int32_t signed18(uint32_t raw) {
    return static_cast<int32_t>(raw & 0x3FFFF) - ((raw & 0x20000) ? 0x40000 : 0);
}

class MixerComparison {
public:
    MixerComparison() {
        rtl_.rstn = rtl_.audio_tick = rtl_.sample0_valid = rtl_.sample1_valid = 0;
        rtl_.volume_db = 0;
        rtl_.pan = 0xF0;
        rtl_.sample0 = rtl_.sample1 = 0;
        edge();
        rtl_.rstn = 1;
    }

    void controls(int db, uint8_t pan) {
        model_.setControls(db, pan);
        rtl_.volume_db = static_cast<uint8_t>(db) & 31;
        rtl_.pan = pan;
        // The four control lanes share one coefficient unit in hardware.
        for (int n = 0; n < 16; ++n) edge();
    }

    void update(bool tick, bool secondary, bool primary, int16_t a, int16_t b) {
        if (tick) model_.tick();
        if (secondary) model_.setSecondary(a);
        if (primary) model_.setPrimary(b);
        rtl_.audio_tick = tick;
        rtl_.sample0_valid = secondary;
        rtl_.sample1_valid = primary;
        rtl_.sample0 = static_cast<uint16_t>(a);
        rtl_.sample1 = static_cast<uint16_t>(b);
        edge();
        rtl_.audio_tick = rtl_.sample0_valid = rtl_.sample1_valid = 0;
        for (int n = 0; n < 32; ++n) {
            edge();
            if (rtl_.mix_valid) {
                const auto actual = model_.output();
                const auto left = signed18(rtl_.speech_l);
                const auto right = signed18(rtl_.speech_r);
                // RTL rounds both products independently. Float preserves
                // the fractional PCM counts through the sum.
                if (std::abs(actual.left - left) > 1.01f || std::abs(actual.right - right) > 1.01f) {
                    std::fprintf(stderr, "mix %u pan %02X: emulator (%f,%f) FPGA (%d,%d)\n",
                                 checks_, rtl_.pan, actual.left, actual.right, left, right);
                    throw std::runtime_error("stereo output mismatch");
                }
                ++checks_;
                return;
            }
        }
        throw std::runtime_error("no stereo output within 32 clocks");
    }

    unsigned checks() const { return checks_; }

private:
    Vssi263_stereo_mixer rtl_;
    PhasorAudio::SpeechMixer model_;
    unsigned checks_ = 0;

    void edge() {
        rtl_.clk = 0;
        rtl_.eval();
        rtl_.clk = 1;
        rtl_.eval();
    }
};
} // namespace

int main() {
    try {
        MixerComparison bench;
        uint32_t random = 1;
        for (int db : {-16, -5, -4, -3, -2, -1, 0, 1, 2, 3, 4, 5, 15}) {
            for (int pan = 0; pan < 16; ++pan) {
                bench.controls(db, static_cast<uint8_t>(pan * 16 + ((pan + 7) % 16)));
                // Include the entire 64-unit gain ramp, held samples and
                // maximum opposing amplitudes, followed by both polarities.
                for (unsigned i = 0; i < 512; ++i) {
                    random = random * 1664525u + 1013904223u;
                    const int16_t a = i % 8 == 0 ? -32768 : static_cast<int16_t>(random >> 16);
                    const int16_t b = i % 8 == 0 ? 32767 : static_cast<int16_t>(random);
                    bench.update(true, i % 5 != 2, i % 7 != 3, a, b);
                    if (i % 64 == 0) bench.update(false, true, false, b, 0);
                }
            }
        }
        std::printf("F1.3.11 SSI mixer: %u stereo outputs within rounding tolerance\n", bench.checks());
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
