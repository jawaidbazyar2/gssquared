#pragma once

#include <cstdint>

namespace Ay8910ToneNoise {

struct ToneChannel {
    uint16_t period = 0;
    uint16_t counter = 0;
    bool output = false;
    float volume = 0.0f;
    bool use_envelope = false;
};

// Cycle-exact port of Appletini hdl/apple/YM2149.sv's shared /8 divider,
// three tone counters, /16 noise enable, and 17-bit noise generator (SEL=0).
// One clock() call is one asserted YM2149 CE.
struct State {
    ToneChannel tone_channels[3]{};
    uint16_t noise_period = 1;
    uint16_t noise_counter = 0;
    uint32_t noise_rng = 1;
    bool noise_toggle = false;
    bool noise_output = true;
    uint8_t mixer_control = 0;

    void reset() noexcept {
        divider_counter = 0;
        divider_enable = false;
        divider_noise_enable = false;
        noise_divider = false;
        for (ToneChannel& tone : tone_channels) {
            tone = {};
        }
        noise_period = 1;
        noise_counter = 0;
        noise_rng = 1;
        noise_toggle = false;
        noise_output = true;
        mixer_control = 0;
    }

    void setNoisePeriod(uint8_t value) noexcept {
        noise_period = value & 0x1f;
        if (noise_period == 0) {
            noise_period = 1;
        }
    }

    // YM2149 register 6 asserts noise_reset for one fabric clock. It resets
    // only the period counter, retaining the polynomial and output phase.
    void resetNoiseCounter() noexcept {
        noise_counter = 0;
    }

    void clock(bool noise_reset_pulse = false) noexcept {
        // Separate always blocks observe the divider enables registered by
        // the preceding CE, matching SystemVerilog nonblocking assignments.
        const bool old_divider_enable = divider_enable;
        const bool old_divider_noise_enable = divider_noise_enable;

        divider_enable = false;
        divider_noise_enable = false;
        if (divider_counter == 0) {
            divider_counter = 7;
            divider_enable = true;
            const bool old_noise_divider = noise_divider;
            noise_divider = !noise_divider;
            if (old_noise_divider) {
                divider_noise_enable = true;
            }
        } else {
            --divider_counter;
        }

        if (old_divider_enable) {
            clockTones();
        }
        if (noise_reset_pulse) {
            noise_counter = 0;
        } else if (old_divider_noise_enable) {
            clockNoise();
        }
    }

private:
    uint8_t divider_counter = 0;
    bool divider_enable = false;
    bool divider_noise_enable = false;
    bool noise_divider = false;

    void clockTones() noexcept {
        for (unsigned channel = 0; channel < 3; ++channel) {
            ToneChannel& tone = tone_channels[channel];
            if (tone.period != 0) {
                if (tone.counter >= tone.period - 1) {
                    tone.counter = 0;
                    tone.output = !tone.output;
                } else {
                    ++tone.counter;
                }
            } else {
                // Appletini's RTL uses one-based tone_gen_op indices here:
                // tone channel A/B/C samples ymreg[7] bit 1/2/3 respectively.
                // This is deliberately not the channel's ordinary 0/1/2
                // tone-disable bit used by the final mixer equation.
                tone.output =
                    (mixer_control & (1u << (channel + 1))) != 0;
                tone.counter = 0;
            }
        }
    }

    void clockNoise() noexcept {
        const bool old_toggle = noise_toggle;
        const uint32_t old_rng = noise_rng;
        if (noise_counter >= noise_period - 1) {
            noise_counter = 0;
            const bool toggle_feedback =
                ((old_rng >> 0) ^ (old_rng >> 1)) & 1u;
            if (toggle_feedback) {
                noise_toggle = !old_toggle;
            }
            const uint32_t polynomial_feedback =
                ((old_rng >> 0) ^ (old_rng >> 2)) & 1u;
            noise_rng = (old_rng >> 1) | (polynomial_feedback << 16);
        } else {
            ++noise_counter;
        }

        // noise_gen_op samples the old toggle on the same CE that can update
        // it, again preserving nonblocking-assignment ordering.
        noise_output = !old_toggle;
    }
};

} // namespace Ay8910ToneNoise
