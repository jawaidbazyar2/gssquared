// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from Henri Asseily's Appletini-One F1.3.11 reference renderer,
// scripts/ssi263_host/prototype_tract.{h,cpp}, d225b7512e7b1fdf7162a1d90a55e4ef2927ad9d.
// https://github.com/hasseily/appletini-one

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace PhasorSpeech {

// NativeSource latches each four-bit bank selection during its precharge
// phase. All selected plates therefore start the transfer at the same
// voltage. Disconnected plates cannot rejoin until precharge. Sum the
// capacitances once and still round only after accumulating all charge.
constexpr auto capacitance(std::array<int, 4> caps, int fixed = 0) {
    std::array<int, 16> table{};
    for (int mask = 0; mask < 16; ++mask) {
        table[mask] = fixed;
        for (int bit = 0; bit < 4; ++bit)
            if (mask & (1 << bit)) table[mask] += caps[bit];
    }
    return table;
}

constexpr auto voice_caps = capacitance({220, 430, 870, 1800});
constexpr auto fric1_caps = capacitance({270, 512, 1068, 2160});
constexpr auto fric2_caps = capacitance({270, 530, 1082, 2160});
constexpr auto f1_caps = capacitance({160, 330, 660, 1300}, 250);
constexpr auto f2_caps = capacitance({280, 560, 1120, 2300}, 500);
constexpr auto f3_caps = capacitance({210, 420, 820, 1640}, 820);
constexpr auto f4_caps = capacitance({200, 400, 820, 1620}, 1670);
constexpr auto amp_caps = capacitance({76, 150, 300, 600});

struct AnalogCodes {
    int f1{}, f2{}, f2q{}, f3{}, f4{}, filter_amp{}, voice_amp{}, fric_amp{};
};

struct FilterEvent {
    bool phase{};       // false = Phi0, true = Phi1
    bool phase_edge{};  // one actual edge into phase; false for held-phase edits
    AnalogCodes codes{};
    int voice_drive{};  // signed Q16 voltage at the U116 input, before VA bank
    int fric_drive{};   // signed Q16 voltage at the fricative source input
    bool fric1{}, fric2{};
    bool output_open{true}; // U148 reconstruction switch follows output when true
};

class NativeTract {
public:
    struct FormantState {
        int output{}, history{}, plate{};
    };
    struct State {
        int voice{}, fric1{}, fric2_source{}, fric2_shape{};
        int voice_plate{}, fric1_plate{};
        std::array<FormantState, 5> formants{};
        int c143_plate{}, c151_plate{};
        int c150_delta{}, c151_delta{};
        int output{}, reconstruction{};
    };
    void process(const FilterEvent& e) {
        const bool changed = e.phase_edge || e.phase != applied_.phase ||
            !same_codes(e.codes, applied_.codes) || e.voice_drive != applied_.voice_drive ||
            e.fric_drive != applied_.fric_drive || e.fric1 != applied_.fric1 || e.fric2 != applied_.fric2;
        if (!changed) {
            if (e.output_open) state_.reconstruction = state_.output;
            applied_.output_open = e.output_open;
            return;
        }
        const bool phi0 = e.phase_edge && !e.phase;
        const bool phi1 = e.phase_edge && e.phase;
        const int old_fric = applied_.fric_drive;
        applied_ = e;

        auto& f1 = state_.formants[0]; auto& f2 = state_.formants[1];
        auto& f3 = state_.formants[2]; auto& f4 = state_.formants[3];
        auto& f5 = state_.formants[4];
        if (!e.phase) {
            state_.voice = state_.voice_plate = 0;
            f1.plate = f3.plate = f5.plate = 0;
        } else {
            state_.fric1 = state_.fric1_plate = 0;
            f2.plate = f4.plate = 0;
            if (e.fric1) state_.c143_plate = 0;
        }

        // U152/U154, including source edges while either phase stays open.
        if (phi0) {
            const int delta = divide(int64_t(3600) * state_.fric2_shape, 3900);
            state_.fric2_source = saturate(int64_t(state_.fric2_source) + delta);
            state_.fric2_shape = saturate(int64_t(state_.fric2_shape) + divide(int64_t(-5700) * delta, 3900));
        } else if (phi1) {
            state_.fric2_shape = saturate(int64_t(state_.fric2_shape) + divide(int64_t(-3600) * state_.fric2_source, 3900));
        }
        int edge_delta = 0;
        if (e.fric_drive != old_fric && e.codes.fric_amp) {
            const int64_t charge = int64_t(fric2_caps[e.codes.fric_amp]) * (old_fric - e.fric_drive);
            edge_delta = divide(charge, 3900);
            state_.fric2_source = saturate(int64_t(state_.fric2_source) + edge_delta);
            state_.fric2_shape = saturate(int64_t(state_.fric2_shape) +
                                         divide(int64_t(e.phase ? -9300 : -5700) * edge_delta, 3900));
        }
        state_.c150_delta = e.phase ? edge_delta : 0;
        state_.c151_delta = e.phase && e.fric2 ? state_.fric2_source - state_.c151_plate : 0;
        if (e.fric2) state_.c151_plate = state_.fric2_source;

        const int old_voice = state_.voice;
        if (e.phase) {
            state_.voice = saturate(int64_t(state_.voice) -
                divide(int64_t(voice_caps[e.codes.voice_amp]) * (e.voice_drive - state_.voice_plate), 3300));
            state_.voice_plate = e.voice_drive;
            const int value = phi1 ? divide(int64_t(11500) * f1.history +
                int64_t(2700) * (f1.output - state_.voice) - int64_t(2700) * state_.voice, 11700) :
                divide(int64_t(-5400) * (state_.voice - old_voice), 11700);
            f1.history = phi1 ? value : saturate(int64_t(f1.history) + value);
        } else {
            state_.fric1 = saturate(int64_t(state_.fric1) -
                divide(int64_t(fric1_caps[e.codes.fric_amp]) * (e.fric_drive - state_.fric1_plate), 3900));
            state_.fric1_plate = e.fric_drive;
            // F2Q can only change on Phi1, when its plates are grounded.
            if (phi0) {
                f2.history = divide(int64_t(6800) * f2.history + int64_t(4700) * (f2.output - f1.output),
                                    7000 + voice_caps[e.codes.f2q]);
            }
        }

        const int old_f1 = f1.output;
        if (e.phase) {
            move_formant(0, f1_caps[e.codes.f1], 11500);
            const int value = phi1 ? divide(int64_t(4700) * f3.history +
                int64_t(3900) * (f3.output - f2.output) + int64_t(2000) * (old_f1 - f1.output), 4900) :
                divide(int64_t(-2000) * (f1.output - old_f1), 4900);
            f3.history = phi1 ? value : saturate(int64_t(f3.history) + value);
            move_formant(2, f3_caps[e.codes.f3], 4700);
            const int64_t side_charge = int64_t(-1150) * state_.c150_delta - int64_t(3700) * state_.c151_delta;
            const int last_history = phi1 ? divide(int64_t(3450) * f5.history +
                int64_t(4700) * (f5.output - f4.output) + side_charge, 3730) : divide(side_charge, 3730);
            f5.history = phi1 ? last_history : saturate(int64_t(f5.history) + last_history);
            // The output bank tracks F5 during precharge and after every transfer.
            const int old_f5 = f5.output;
            move_formant(4, 4700, 3450);
            const int64_t output_charge = int64_t(amp_caps[e.codes.filter_amp]) * (f5.output - old_f5);
            if (phi1) state_.output = divide(int64_t(2700) * state_.output - output_charge, 2750);
            else state_.output = saturate(int64_t(state_.output) - divide(output_charge, 2750));
        } else {
            const int c143_delta = e.fric1 ? state_.c143_plate - state_.fric1 : 0;
            move_formant(1, f2_caps[e.codes.f2], 6800, int64_t(-1000) * c143_delta);
            if (e.fric1) state_.c143_plate = state_.fric1;
            if (phi0) f4.history = divide(int64_t(4300) * f4.history + int64_t(4700) * (f4.output - f3.output), 4500);
            move_formant(3, f4_caps[e.codes.f4], 4300);
        }
        if (e.output_open) state_.reconstruction = state_.output;
    }

    int16_t sample() const {
        // F1.3.11 OUTPUT_GAIN=2 cancels the output's arithmetic right shift.
        return static_cast<int16_t>(std::clamp(state_.reconstruction, -32768, 32767));
    }

private:
    int saturate(int64_t value) {
        return static_cast<int>(std::clamp<int64_t>(value, -8388608, 8388607));
    }

    int divide(int64_t numerator, int denominator) {
        // One nearest-away rounding after summing raw pF * Q16 plate charge.
        const int64_t rounded = numerator < 0 ? numerator - denominator / 2 : numerator + denominator / 2;
        return saturate(rounded / denominator);
    }

    static bool same_codes(const AnalogCodes& a, const AnalogCodes& b) {
        return a.f1 == b.f1 && a.f2 == b.f2 && a.f2q == b.f2q && a.f3 == b.f3 &&
               a.f4 == b.f4 && a.filter_amp == b.filter_amp &&
               a.voice_amp == b.voice_amp && a.fric_amp == b.fric_amp;
    }

    void move_formant(int index, int cap, int denominator, int64_t extra_charge = 0) {
        auto& f = state_.formants[index];
        const int delta = divide(int64_t(cap) * (f.history - f.plate) + extra_charge, denominator);
        f.output = saturate(int64_t(f.output) - delta);
        f.plate = f.history;
    }

    State state_{};
    FilterEvent applied_{};
};

} // namespace PhasorSpeech
