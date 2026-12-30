// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from Henri Asseily's Appletini-One F1.3.11 reference renderer,
// scripts/ssi263_host/native_source.{h,cpp}, d225b7512e7b1fdf7162a1d90a55e4ef2927ad9d.
// https://github.com/hasseily/appletini-one

#pragma once

#include "PhasorSpeechControl.hpp"
#include "PhasorSpeechTract.hpp"

#include <cassert>

namespace PhasorSpeech {

// Sheet-6 U75/CD4006 noise counters and deterministic power-up seed.
struct NativeNoise {
    int d1{1}, d2{}, d3{}, d4{}, count{15};
    void rising_edge() {
        count = count == 15 ? 1 : count + 1;
    }

    void falling_edge() {
        const int force = (count & 12) == 0 ? 1 : 0;
        const int feedback = force ^ ((d1 >> 3) & 1) ^ ((d2 >> 4) & 1) ^
                             ((d4 >> 3) & 1) ^ ((d4 >> 4) & 1);
        // All inputs name pre-edge state. U73 has two four-stage and two
        // five-stage sections.
        const int next_d1 = ((d1 << 1) | ((d3 >> 3) & 1)) & 15;
        const int next_d2 = ((d2 << 1) | ((d4 >> 4) & 1)) & 31;
        const int next_d3 = ((d3 << 1) | ((d2 >> 4) & 1)) & 15;
        const int next_d4 = ((d4 << 1) | feedback) & 31;
        d1 = next_d1;
        d2 = next_d2;
        d3 = next_d3;
        d4 = next_d4;
    }
};

class NativeSource {
public:
    // The released engine starts with FRIC1 selected until U20 supplies a
    // known route. Each SSI socket retains its own source and capacitor state.
    NativeSource() { output_.fric1 = true; }

    unsigned clocksUntilEvent() const { return voice_left_; }
    void advanceQuiet(unsigned clocks) { voice_left_ -= clocks; }

    void tick(const NativeControl& control, int inflection) {
        const bool phase = control.filter_phase();
        const bool edge = control.filter_phase_edge();
        const bool powered_down = control.latched_ctrl();
        const auto& codes = control.parameter_codes();
        output_.phase = phase;
        output_.phase_edge = edge;
        output_.output_open = edge && !phase;

        // These are transparent phase latches, not just edge-triggered samples.
        if (!phase) {
            output_.codes.f1 = codes[0];
            output_.codes.f3 = codes[3];
            output_.codes.voice_amp = codes[5];
        } else {
            output_.codes.f2 = codes[1];
            output_.codes.f2q = codes[2];
            output_.codes.f4 = codes[3];
            output_.codes.fric_amp = codes[6];
        }
        if (control.fric1_sw() >= 0) output_.fric1 = control.fric1_sw() != 0;
        if (control.fric2_sw() >= 0) output_.fric2 = control.fric2_sw() != 0;

        settle(control);
        // The parallel pitch register takes effect on the next divider reload.
        // No host phone write or CTL edge resets this divider.
        if (--voice_left_ == 0) {
            voice_left_ = 4 * (4096 - inflection);
            if (!u62_reset(control)) {
                u62_ = !u62_;
                settle(control);
            }
        }

        if (powered_down) {
            pitch_sync1_ = load_pending_ = false;
        } else if (edge && !phase) {
            const bool old_sync1 = pitch_sync1_;
            pitch_sync1_ = u62_;
            if (u62_ && !old_sync1) load_pending_ = true;
        }
        if (edge) {
            if (phase) {
                if (!powered_down && load_pending_) {
                    voice_count_ = 11; // U60 P3..P0 = 1011.
                    load_pending_ = false;
                } else if (voice_count_ != 15) {
                    ++voice_count_;
                }
            } else {
                const bool u104c = control.pw3() == 1 && !u62_;
                output_.codes.filter_amp = codes[4] & ((ampct_ & 14) | (u104c ? 0 : 1));
            }
        }
        const bool u104c = control.pw3() == 1 && !u62_;
        const bool noise_bit = !(((noise_.d3 >> 3) & 1) || u104c) &&
                     (!u62_ || output_.codes.voice_amp == 0);
        output_.voice_drive = !powered_down && voice_count_ != 15 ? -16384 : 0;
        output_.fric_drive = powered_down ? 0 : noise_bit ? 301 : -301;
    }

    const FilterEvent& output() const { return output_; }
    int ampct_zero() const { return (ampct_ & 14) == 0 ? 1 : 0; }

private:
    void settle(const NativeControl& control) {
        // Resolve actual drawn gate levels, including a gate that opens while
        // SEL2 is already high. Counting only 3->4 selector edges misses that
        // case. Each pass represents settling between counter/latch events;
        // it is not another XCK edge or a model of analog propagation delays.
        for (int pass = 0; pass < 16; ++pass) {
            bool changed = false;
            if (u62_reset(control) && u62_) {
                u62_ = false;
                changed = true;
            }
            const bool u104c = control.pw3() == 1 && !u62_;
            const bool up = !u104c && (output_.codes.voice_amp != 0 || output_.codes.fric_amp != 0);
            const bool nco = up ? ampct_ != 15 : ampct_ != 0;
            const bool clock = (control.selector() & 4) &&
                               !((!nco && up) || (!up && ampct_zero()));
            if (clock && !u68_clock_) {
                ampct_ = (ampct_ + (up ? 1 : 15)) & 15;
                changed = true;
            }
            if (clock != u68_clock_) changed = true;
            u68_clock_ = clock;

            const bool u41c = !(control.pw3() == 1 && !u62_) &&
                              !(control.selector() & 2) && output_.codes.fric_amp != 0;
            if (u41c && !noise_clock_) {
                noise_.rising_edge();
            } else if (!u41c && noise_clock_) {
                noise_.falling_edge();
            }
            noise_clock_ = u41c;
            if (!changed) return;
        }
        assert(false && "SSI source did not settle");
    }

    bool u62_reset(const NativeControl& control) const {
        // Unknown PW3 leaves the gate open until its latch resolves.
        const bool u104c = control.pw3() == 1 && !u62_;
        const bool up = !u104c && (output_.codes.voice_amp != 0 || output_.codes.fric_amp != 0);
        const bool nco = up ? ampct_ != 15 : ampct_ != 0;
        return u104c || nco;
    }

    FilterEvent output_{};
    NativeNoise noise_{};
    int voice_left_{16384}, voice_count_{15}, ampct_{};
    bool u62_{}, u68_clock_{}, noise_clock_{}, pitch_sync1_{};
    bool load_pending_{};
};

} // namespace PhasorSpeech
