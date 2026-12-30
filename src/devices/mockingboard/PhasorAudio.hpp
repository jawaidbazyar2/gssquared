/*
 *   Copyright (c) 2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cmath>
#include <cstdint>

namespace PhasorAudio {

// Reference cadence of the unmodified SSI engine and speech gain ramp.
inline constexpr uint32_t kSampleRate = 48000;

// F1.3.11 uses the same shift-and-add pan curve for PSG DAC codes and SSI
// gain coefficients. Each fractional term truncates before the addition.
inline constexpr std::array<int,16> kPanLeft = {16,16,16,16,16,16,16,16,16,14,11,9,7,5,2,0};
inline constexpr std::array<int,16> kPanRight = {0,2,4,6,8,10,12,14,16,16,16,16,16,16,16,16};

constexpr int panGain(int value, int weight) {
    if (weight == 16) return value;
    return ((weight & 8) ? value >> 1 : 0) + ((weight & 4) ? value >> 2 : 0)
         + ((weight & 2) ? value >> 3 : 0) + ((weight & 1) ? value >> 4 : 0);
}

struct WideStereo {
    int32_t left;
    int32_t right;
};

constexpr WideStereo panSample(int value, uint8_t pan) {
    return {panGain(value, kPanLeft[pan & 15]), panGain(value, kPanRight[pan & 15])};
}

struct Stereo {
    float left;
    float right;
};

class SpeechMixer {
public:
    void reset() {
        gains_ = {16384, 0, 0, 16384};
        secondary_ = 0;
        primary_ = 0;
    }

    void setControls(int db, uint8_t pan) {
        // Q14 coefficients from ssi263_stereo_mixer.sv.
        constexpr int gain_by_db[] = {
            9213, 10338, 11599, 13014, 14602, 16384, 18383, 20626, 23143, 25967, 29135
        };
        const int gain = gain_by_db[std::clamp(db, -5, 5) + 5];
        const auto secondary = panSample(gain, pan & 15);
        const auto primary = panSample(gain, pan >> 4);
        targets_ = {secondary.left, secondary.right, primary.left, primary.right};
    }

    void tick() {
        for (size_t lane = 0; lane < gains_.size(); ++lane) {
            gains_[lane] += std::clamp(targets_[lane] - gains_[lane], -64, 64);
        }
    }

    void setSecondary(float sample) { secondary_ = sample; }
    void setPrimary(float sample) { primary_ = sample; }
    void setSamples(float secondary, float primary) {
        setSecondary(secondary);
        setPrimary(primary);
    }

    Stereo output() const {
        return {scale(secondary_, gains_[0]) + scale(primary_, gains_[2]),
                scale(secondary_, gains_[1]) + scale(primary_, gains_[3])};
    }

private:
    static float scale(float sample, int gain) {
        return sample * (gain / 16384.f);
    }
    std::array<int,4> gains_{16384, 0, 0, 16384};
    std::array<int,4> targets_{16384, 0, 0, 16384};
    float secondary_ = 0;
    float primary_ = 0;
};

// Disabled tone and noise gates leave a steady DAC level. Twelve such
// voices can exceed full scale before even one oscillator starts.
class AyCoupling {
public:
    void setRate(uint32_t rate) {
        constexpr double cutoffHz = 8.0;
        alpha_ = 1.0 - std::exp(-2.0 * 3.141592653589793 * cutoffHz / rate);
    }

    void reset() { left_ = right_ = 0; }

    // Sum the shared AY outputs at their original scale before conversion.
    Stereo process(float left, float right) {
        return {couple(left, left_), couple(right, right_)};
    }

private:
    float couple(float input, double &dc) const {
        dc += alpha_ * (input - dc);
        return static_cast<float>(input - dc);
    }

    double alpha_ = 0;
    double left_ = 0, right_ = 0;
};

struct ToneControls {
    int bass = 0;
    int mid = 0;
    int treble = 0;
    int volume = 0;
    int warmth = 0;
    bool soft_limiter = false;

    bool hasEq() const { return bass || mid || treble || warmth; }
};

namespace tone {

constexpr int bandGain(int control) {
    constexpr int boost[] = {0, 1, 2, 4, 6, 8, 12, 16, 24};
    return control <= 0 ? std::max(control, -8) : boost[std::min(control, 8)];
}

// F1.3.11 updates each side on alternate 133 1/3 MHz fabric clocks.
// A 48 kHz interval gives each pole 1388 or 1389 updates.
constexpr double decay(unsigned shift, unsigned clocks) {
    double base = 1.0 - 1.0 / static_cast<double>(1u << shift);
    double result = 1.0;
    while (clocks != 0) {
        if (clocks & 1) result *= base;
        base *= base;
        clocks >>= 1;
    }
    return result;
}

} // namespace tone

struct PoleDecay {
    double low, warm, mid;
    explicit constexpr PoleDecay(unsigned ticks)
        : low(tone::decay(15, ticks)), warm(tone::decay(13, ticks)),
          mid(tone::decay(12, ticks)) {}
};

// Keep the mix in SDL float units, including peaks above unity. The
// optional limiter changes the slope above the original 20480/32768 knee.
inline float finishSample(float shaped, float input, const ToneControls &controls) {
    shaped += input * (controls.volume / 8.f);
    constexpr float knee = 0.625f;
    if (controls.soft_limiter && std::abs(shaped) > knee)
        return std::copysign(knee + (std::abs(shaped) - knee) * 0.625f, shaped);
    return shaped;
}

class ToneChannel {
public:
    float process(float input, const PoleDecay &decay, const ToneControls &controls) {
        low_ = input + (low_ - input) * decay.low;
        warm_ = input + (warm_ - input) * decay.warm;
        mid_ = input + (mid_ - input) * decay.mid;
        const double bass = controls.bass < 0 ? warm_ : low_;
        const double treble = input - (controls.treble < 0 ? warm_ : mid_);
        const double warmth = (warm_ - low_) - 0.25 * (input - mid_);
        const double shaped = input + (controls.warmth * warmth
            + bass * tone::bandGain(controls.bass)
            + treble * tone::bandGain(controls.treble)
            + (mid_ - low_) * tone::bandGain(controls.mid)) / 8.0;
        return finishSample(static_cast<float>(shaped), input, controls);
    }
private:
    double low_ = 0, warm_ = 0, mid_ = 0;
};

class ToneFilter {
public:
    // Each channel gets half the FPGA fabric ticks. Precompute the two
    // possible decay factors when the device rate changes.
    void setRate(uint32_t rate) {
        const auto step = static_cast<uint32_t>((uint64_t{1546188} * rate + 24000) / kSampleRate);
        // Preserve the fractional fabric tick. A remainder from a higher
        // rate can otherwise exceed the new step on the first sample.
        tick_phase_ = uint64_t(tick_phase_) * step / tick_step_;
        tick_step_ = step;
        base_ = (uint64_t{1} << 32) / (2 * tick_step_);
        decays_[0] = PoleDecay(base_);
        decays_[1] = PoleDecay(base_ + 1);
    }

    void reset() {
        left_ = {};
        right_ = {};
        tick_phase_ = uint64_t(1203220) * tick_step_ / 1546188;
        odd_fabric_clock_ = false;
    }

    Stereo process(float left, float right, const ToneControls &controls) {
        if (!controls.hasEq()) {
            if (!controls.volume && !controls.soft_limiter)
                return {left, right};
            return {finishSample(left, left, controls), finishSample(right, right, controls)};
        }
        const uint32_t tick_step = tick_step_;
        const unsigned period = ~tick_phase_ / tick_step + 1;
        tick_phase_ += period * tick_step;
        const unsigned left_updates = (period + unsigned(!odd_fabric_clock_)) / 2;
        const unsigned right_updates = period - left_updates;
        if (period & 1) odd_fabric_clock_ = !odd_fabric_clock_;
        return {left_.process(left, decays_[left_updates - base_], controls),
                right_.process(right, decays_[right_updates - base_], controls)};
    }
private:
    ToneChannel left_, right_;
    uint32_t tick_step_ = 1546188;
    unsigned base_ = 1388;
    PoleDecay decays_[2]{PoleDecay(1388), PoleDecay(1389)};
    uint32_t tick_phase_ = 1203220;
    bool odd_fabric_clock_ = false;
};

} // namespace PhasorAudio
