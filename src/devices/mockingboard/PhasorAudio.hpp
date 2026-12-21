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

// Appletini's verified SSI-263 fixed-point filter bank and the combined
// Phasor card stream both run on this timebase.  Keeping one definition avoids
// silently resampling the AY and speech halves of the same card differently.
inline constexpr uint32_t kSampleRate = 48000;

// The card synth and the host playback device are independent clocks. Feeding
// exactly one video frame of audio per video frame leaves no useful margin for
// a normal 1024-frame device callback, scheduler jitter, or small crystal-rate
// error. Keep a modest queue in device-rate frames and use a slow PI loop to
// steer the separate 48 kHz-to-device-rate converter. Filtering queue error is
// important: callback-sized steps in SDL's queue depth must not become 60 Hz
// pitch modulation.
class OutputClockRecovery {
public:
    static constexpr uint32_t kPrefillMilliseconds = 50;
    static constexpr uint32_t kTargetMilliseconds = 60;
    static constexpr uint32_t kMinimumDeviceRate = 8000;
    static constexpr uint32_t kMaximumDeviceRate = 384000;
    static constexpr uint32_t kMinimumCallbackFrames = 1;
    static constexpr uint32_t kMaximumCallbackFrames = 16384;
    static constexpr uint32_t kMaximumPrefillFrames =
        kMaximumCallbackFrames * 2;
    static constexpr uint32_t kMaximumTargetFrames =
        kMaximumPrefillFrames + kMaximumCallbackFrames;
    static constexpr float kMaximumRatioAdjustment = 0.005f;
    static constexpr float kMaximumRatioSlew = 0.00002f;
    static constexpr float kErrorFilterAlpha = 0.02f;
    static constexpr float kProportionalGain = 0.015f;
    static constexpr float kIntegralGain = 0.000010f;

    explicit OutputClockRecovery(uint32_t device_rate = kSampleRate,
                                 uint32_t callback_frames = 1024) {
        configure(device_rate, callback_frames);
    }

    void reset(uint32_t device_rate, uint32_t callback_frames) {
        configure(device_rate, callback_frames);
        reset();
    }

    void reset(uint32_t device_rate) {
        configure(device_rate, callback_frames_);
        reset();
    }

    void configure(uint32_t device_rate, uint32_t callback_frames) {
        device_rate_ = std::clamp(
            device_rate != 0 ? device_rate : kSampleRate,
            kMinimumDeviceRate, kMaximumDeviceRate);
        callback_frames_ = std::clamp(
            callback_frames != 0 ? callback_frames : kMinimumCallbackFrames,
            kMinimumCallbackFrames, kMaximumCallbackFrames);
    }

    void reset() {
        primed_ = false;
        filtered_error_ = 0.0f;
        integral_correction_ = 0.0f;
        frequency_ratio_ = 1.0f;
    }

    uint32_t prefillFrames() const {
        return clampFrameCount(std::max<uint64_t>(
            framesForMilliseconds(kPrefillMilliseconds),
            static_cast<uint64_t>(callback_frames_) * 2));
    }

    uint32_t targetFrames() const {
        return clampFrameCount(std::max<uint64_t>(
            framesForMilliseconds(kTargetMilliseconds),
            static_cast<uint64_t>(prefillFrames()) + callback_frames_));
    }

    uint32_t deviceRate() const { return device_rate_; }
    uint32_t callbackFrames() const { return callback_frames_; }

    bool needsStartupPrefill() const { return !primed_; }

    void markPrefilled() { primed_ = true; }

    float update(uint32_t queued_frames) {
        const uint32_t target_frames = targetFrames();
        if (!primed_ || target_frames == 0) {
            frequency_ratio_ = 1.0f;
            return frequency_ratio_;
        }

        float error =
            (static_cast<float>(queued_frames) -
             static_cast<float>(target_frames)) /
            static_cast<float>(target_frames);
        if (error > 1.0f) error = 1.0f;
        if (error < -1.0f) error = -1.0f;

        filtered_error_ +=
            kErrorFilterAlpha * (error - filtered_error_);

        // Conditional integration keeps the I term from winding up behind
        // either actuator limit.  In particular, the ratio slew limiter is an
        // actuator saturation too: accumulating correction while the ratio
        // cannot follow it would guarantee a long wrong-direction recovery
        // after a queue transient.  Integration that moves a saturated output
        // back toward its usable range remains enabled.
        const float candidate_integral = std::clamp(
            integral_correction_ + kIntegralGain * filtered_error_,
            -kMaximumRatioAdjustment, kMaximumRatioAdjustment);
        const float integral_delta =
            candidate_integral - integral_correction_;
        const float candidate_unclamped =
            1.0f + kProportionalGain * filtered_error_ +
            candidate_integral;
        const float candidate_desired = std::clamp(
            candidate_unclamped,
            1.0f - kMaximumRatioAdjustment,
            1.0f + kMaximumRatioAdjustment);
        const float candidate_ratio_delta =
            candidate_desired - frequency_ratio_;

        const bool pushes_high = integral_delta > 0.0f &&
            (candidate_unclamped > 1.0f + kMaximumRatioAdjustment ||
             candidate_ratio_delta > kMaximumRatioSlew);
        const bool pushes_low = integral_delta < 0.0f &&
            (candidate_unclamped < 1.0f - kMaximumRatioAdjustment ||
             candidate_ratio_delta < -kMaximumRatioSlew);
        if (!pushes_high && !pushes_low) {
            integral_correction_ = candidate_integral;
        }

        const float desired_ratio = std::clamp(
            1.0f + kProportionalGain * filtered_error_ +
                integral_correction_,
            1.0f - kMaximumRatioAdjustment,
            1.0f + kMaximumRatioAdjustment);
        const float delta = std::clamp(
            desired_ratio - frequency_ratio_,
            -kMaximumRatioSlew, kMaximumRatioSlew);
        frequency_ratio_ = std::clamp(
            frequency_ratio_ + delta,
            1.0f - kMaximumRatioAdjustment,
            1.0f + kMaximumRatioAdjustment);
        return frequency_ratio_;
    }

    float frequencyRatio() const { return frequency_ratio_; }
    float filteredError() const { return filtered_error_; }
    float integralCorrection() const { return integral_correction_; }
    bool primed() const { return primed_; }

private:
    static constexpr uint32_t clampFrameCount(uint64_t frames) {
        return frames > kMaximumTargetFrames
            ? kMaximumTargetFrames
            : static_cast<uint32_t>(frames);
    }

    uint32_t framesForMilliseconds(uint32_t milliseconds) const {
        return static_cast<uint32_t>(
            (static_cast<uint64_t>(device_rate_) * milliseconds + 999) /
            1000);
    }

    uint32_t device_rate_ = kSampleRate;
    uint32_t callback_frames_ = 1024;
    bool primed_ = false;
    float filtered_error_ = 0.0f;
    float integral_correction_ = 0.0f;
    float frequency_ratio_ = 1.0f;
};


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

    void setSecondary(int16_t sample) { secondary_ = sample; }
    void setPrimary(int16_t sample) { primary_ = sample; }
    void setSamples(int16_t secondary, int16_t primary) {
        setSecondary(secondary);
        setPrimary(primary);
    }

    WideStereo output() const {
        return {scale(secondary_, gains_[0]) + scale(primary_, gains_[2]),
                scale(secondary_, gains_[1]) + scale(primary_, gains_[3])};
    }

private:
    static int32_t scale(int16_t sample, int gain) {
        const int32_t product = int32_t(sample) * gain;
        const int32_t rounded = (std::abs(product) + 8192) >> 14;
        return product < 0 ? -rounded : rounded;
    }
    std::array<int,4> gains_{16384, 0, 0, 16384};
    std::array<int,4> targets_{16384, 0, 0, 16384};
    int16_t secondary_ = 0;
    int16_t primary_ = 0;
};

constexpr int16_t saturatePcm(int value) {
    return static_cast<int16_t>(std::clamp(value, -32768, 32767));
}

constexpr int16_t mixCardPcm(int ay_dac_sum, int speech) {
    return saturatePcm(ay_dac_sum * 16 + speech);
}

struct ToneControls {
    int bass = 0;
    int mid = 0;
    int treble = 0;
    int volume = 0;
};

namespace tone {

constexpr int bandGain(int control) {
    constexpr int boost[] = {0, 1, 2, 4, 6, 8, 12, 16, 24};
    return control <= 0 ? std::max(control, -8) : boost[std::min(control, 8)];
}

// F1.3.11 updates each side on alternate 133 1/3 MHz fabric clocks.
// A 48 kHz interval gives each pole 1388 or 1389 updates.
constexpr int32_t decayQ31(unsigned shift, unsigned clocks) {
    double base = 1.0 - 1.0 / static_cast<double>(1u << shift);
    double result = 1.0;
    while (clocks != 0) {
        if (clocks & 1) result *= base;
        base *= base;
        clocks >>= 1;
    }
    return static_cast<int32_t>(result * 2147483648.0 + 0.5);
}

constexpr int64_t floorShift(int64_t value, unsigned shift) {
    return value >= 0 ? value >> shift : -((-value + ((int64_t{1} << shift) - 1)) >> shift);
}

template<unsigned shift>
int32_t advancePole(int32_t state, int64_t target, unsigned updates) {
    constexpr int32_t decay[] = {decayQ31(shift, 1388), decayQ31(shift, 1389)};
    // A truncating Q12 pole stops moving at a positive distance below
    // 2^shift. Its closed form includes the half-LSB average truncation.
    constexpr int64_t band = int64_t{1} << shift;
    const int64_t distance = target - state;
    if (distance >= 0 && distance < band) return state;
    int64_t left = band / 2 +
        floorShift((distance - band / 2) * decay[updates - 1388], 31);
    left = distance >= band ? std::max(left, band - 1) : std::min<int64_t>(left, 0);
    return static_cast<int32_t>(target - left);
}

} // namespace tone

class ToneChannel {
public:
    int16_t process(int16_t input, unsigned updates, const ToneControls &controls) {
        const int64_t target = int64_t(input) * 4096;
        low_ = tone::advancePole<15>(low_, target, updates);
        warm_ = tone::advancePole<13>(warm_, target, updates);
        mid_ = tone::advancePole<12>(mid_, target, updates);
        const int low = int(tone::floorShift(low_, 12));
        const int warm = int(tone::floorShift(warm_, 12));
        const int mid = int(tone::floorShift(mid_, 12));
        // The control menu fixes warmth at +8. Bass and treble cuts use the
        // wider 1.3 kHz band, as in mockingboard_audio_mix.sv.
        const int bass = controls.bass < 0 ? warm : low;
        const int treble = saturatePcm(input - (controls.treble < 0 ? warm : mid));
        const int warm_band = saturatePcm(warm - low);
        const int mid_band = saturatePcm(mid - low);
        const int high_band = saturatePcm(input - mid);
        int shaped = input + warm_band + int(tone::floorShift(-high_band, 2))
            + int(tone::floorShift(bass * tone::bandGain(controls.bass), 3))
            + int(tone::floorShift(treble * tone::bandGain(controls.treble), 3))
            + int(tone::floorShift(mid_band * tone::bandGain(controls.mid), 3))
            + int(tone::floorShift(input * std::clamp(controls.volume, -8, 8), 3));
        constexpr int knee = 28672 - 8 * 1024;
        const int excess = std::abs(shaped) - knee;
        if (excess > 0) {
            const int magnitude = knee + (excess >> 1) + (excess >> 3);
            shaped = shaped < 0 ? -magnitude : magnitude;
        }
        return saturatePcm(shaped);
    }
private:
    int32_t low_ = 0;
    int32_t warm_ = 0;
    int32_t mid_ = 0;
};

class ToneFilter {
public:
    void reset() {
        left_ = {};
        right_ = {};
        tick_phase_ = 1203220;
        odd_fabric_clock_ = false;
    }

    WideStereo process(int16_t left, int16_t right, const ToneControls &controls) {
        constexpr uint32_t tick_step = 1546188;
        const unsigned period = ~tick_phase_ / tick_step + 1;
        tick_phase_ += period * tick_step;
        const unsigned left_updates = (period + unsigned(!odd_fabric_clock_)) / 2;
        const unsigned right_updates = period - left_updates;
        if (period & 1) odd_fabric_clock_ = !odd_fabric_clock_;
        return {left_.process(left, left_updates, controls),
                right_.process(right, right_updates, controls)};
    }
private:
    ToneChannel left_, right_;
    uint32_t tick_phase_ = 1203220;
    bool odd_fabric_clock_ = false;
};

} // namespace PhasorAudio
