// SPDX-License-Identifier: GPL-3.0-or-later AND BSD-3-Clause
// SSI-263AP bus and speech model for the Phasor card. The native controller,
// pitch dividers, source and tract implement Appletini-One F1.3.11.

/* License retained from the earlier SSI-263 implementation.
 * Copyright (c) 2015 Olivier Galibert
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 * * Redistributions of source code must retain the above copyright notice,
 *   this list of conditions and the following disclaimer.
 * * Redistributions in binary form must reproduce the above copyright notice,
 *   this list of conditions and the following disclaimer in the documentation
 *   and/or other materials provided with the distribution.
 * * Neither the name of vsim nor the names of its contributors may be used to
 *   endorse or promote products derived from this software without specific
 *   prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include "PhasorSSI263.hpp"
#include "PhasorSpeechSource.hpp"

#include <algorithm>

namespace {
// ssi263_native_pitch.sv. The three dividers keep running while powered down.
// RATE and INFLECT writes change the next terminal reload.
struct NativePitch {
    uint8_t selector = 0;
    uint8_t rate_left = 16;
    uint8_t move_left = 8;
    uint8_t glide = 0;
    bool rate_clock = false;
    bool seeded = false;

    void clock(uint8_t inflect, uint8_t rate) {
        if (++selector != 64) return;
        selector = 0;
        if (--rate_left != 0) return;
        rate_left = 16 - (rate >> 4);
        rate_clock = !rate_clock;
        if (!rate_clock || --move_left != 0) return;
        move_left = 8 - (inflect & 7);
        const uint8_t target = inflect & 0xf8;
        if (glide < target) ++glide;
        else if (glide > target) --glide;
    }
};

float nativePitchHz(uint16_t inflection) {
    // Native source toggles at terminal count, once per four XCK periods
    // per inflection step. Two toggles make one pitch period.
    return static_cast<float>(SSI263::kXckRate) / (8 * (4096 - inflection));
}
} // namespace

class SSI263::Impl {
public:
    void reset(bool cold_start) {
        if (cold_start) {
            control = {};
            pitch = {};
            current_function = 0;
        } else {
            control.warmReset();
        }
        inputsChanged = true;
        source = {};
        tract = {};
        ready = false;
        active = false;
        completion_pending = false;
        interrupts_enabled = false;
        acknowledge_guard = false;
        response_ticks_left = 0;
        duration_ticks_left = 0;
        response_slot = 0;
        duration_frame = 0;
        samples_remaining = 0;
        samples_total = 0;
    }

    void controlPowerDown() {
        // CTL gates the native drive and clears D7. The wrapper's response
        // timing continues until the next CTL falling edge starts a phone.
        ready = false;
        completion_pending = false;
    }

    void latchModeAndInterrupts() {
        const uint8_t function = control.registers()[0] >> 6;
        if (function != 0) {
            current_function = function;
            interrupts_enabled = true;
        } else {
            interrupts_enabled = false;
        }
    }

    void startPhoneme() {
        if (current_function == 3 && !pitch.seeded) {
            pitch.glide = control.registers()[1] & 0xf8;
            pitch.seeded = true;
        }
        active = true;
        ready = false;
        completion_pending = false;
        response_slot = 0;
        duration_frame = 0;
        response_ticks_left = responseSlotTicks();
        duration_ticks_left = durationSlotTicks();
        samples_total = estimateSamples();
        samples_remaining = samples_total;
    }

    uint32_t responseSlotTicks() const {
        const uint32_t rate = control.registers()[2] >> 4;
        return (16U - rate) * 256U;
    }

    uint32_t durationSlotTicks() const {
        const uint32_t duration = control.registers()[0] >> 6;
        return (4U - duration) * responseSlotTicks();
    }

    uint64_t responseIntervalTicks() const {
        if (current_function == 1) {
            return static_cast<uint64_t>(responseSlotTicks()) * 16U;
        }
        if (current_function == 2 || current_function == 3) {
            return static_cast<uint64_t>(durationSlotTicks()) * 16U;
        }
        return 0;
    }

    uint32_t estimateSamples() const {
        const uint64_t ticks = responseIntervalTicks();
        if (ticks == 0) {
            return 0;
        }
        return static_cast<uint32_t>((ticks * SSI263::kSampleRate +
            SSI263::kXckRate - 1U) / SSI263::kXckRate);
    }

    void raiseResponseRequest() {
        if ((control.registers()[3] & 0x80) != 0 || acknowledge_guard) {
            return;
        }
        if (!ready) {
            ready = true;
            completion_pending = true;
        }
        samples_remaining = 0;
    }

    // Between events only the free-running counters change. Execute the
    // event edge itself with the original ordering, including simultaneous
    // events and the first edge after a register write or reset.
    void advance(uint32_t edges) {
        // active stays set after CTL power-down. Only a reset guarantees
        // an empty tract, even if a programmed chip currently sounds silent.
        const bool idle = !active && !inputsChanged && control.setupComplete();
        // With FILFREQ at its maximum every edge is a filter event after
        // the current divider expires. Scheduling cannot save work here.
        if (!idle && control.registers()[4] == 255) {
            while (edges--) clockXck();
            return;
        }
        while (edges) {
            unsigned next = 1;
            if (!inputsChanged) {
                next = std::min(source.clocksUntilEvent(), 64u - pitch.selector);
                if (!idle) next = std::min(next, control.clocksUntilEvent());
                if (active) next = std::min(next, std::min(response_ticks_left, duration_ticks_left));
            }
            const unsigned quiet = std::min(edges, next - 1);
            if (quiet) {
                if (idle) control.advanceIdle(quiet);
                else control.advanceQuiet(quiet);
                source.advanceQuiet(quiet);
                pitch.selector += quiet;
                if (active) {
                    response_ticks_left -= quiet;
                    duration_ticks_left -= quiet;
                }
                edges -= quiet;
                if (!edges) break;
            }
            clockXck(inputsChanged);
            --edges;
        }
    }

    void clockXck(bool forceSource = true) {
        inputsChanged = false;
        const bool sourceEvent = control.tick(source.ampct_zero());
        pitch.clock(control.registers()[1], control.registers()[2]);
        if (forceSource || sourceEvent || source.clocksUntilEvent() == 1) {
            source.tick(control, activeInflection());
            tract.process(source.output());
        } else {
            source.advanceQuiet(1);
        }

        bool response_boundary = false;

        if (active) {
            if (--response_ticks_left == 0) {
                // A live RATE write takes effect at this 1/16-frame reload,
                // never by rewriting the slot already in progress.
                response_ticks_left = responseSlotTicks();
                if (response_slot == 0x0F) {
                    response_slot = 0;
                    response_boundary = current_function == 1;
                } else {
                    ++response_slot;
                }
            }
        }

        if (active && --duration_ticks_left == 0) {
            // D and live RATE are sampled only when an internal duration slot
            // reloads. The tract repeats at slot 16 instead of stopping.
            duration_ticks_left = durationSlotTicks();
            if (duration_frame == 0x0F) {
                duration_frame = 0;
                response_boundary = response_boundary ||
                    current_function == 2 || current_function == 3;
            } else {
                ++duration_frame;
            }
        }

        if (response_boundary) {
            raiseResponseRequest();
        }
        // A reg0/1/2 write in this emulated cycle wins over a coincident
        // boundary. The following XCK edge may assert a new request normally.
        acknowledge_guard = false;
    }

    uint16_t liveInflection() const {
        const uint8_t rate = control.registers()[2];
        return ((rate & 8) << 8) | (control.registers()[1] << 3) | (rate & 7);
    }

    uint16_t activeInflection() const {
        const uint16_t live = liveInflection();
        return current_function == 3 ? ((live & 0x807) | (pitch.glide << 3)) : live;
    }

    float generateSample() {
        if (samples_remaining) --samples_remaining;
        return static_cast<float>(tract.sample()) / 32768.0f;
    }

    PhasorSpeech::NativeControl control;
    PhasorSpeech::NativeSource source;
    PhasorSpeech::NativeTract tract;
    NativePitch pitch;
    bool inputsChanged = true;
    bool ready = false;
    bool active = false;
    bool completion_pending = false;
    bool interrupts_enabled = false;
    bool acknowledge_guard = false;
    uint8_t current_function = 0;
    uint8_t response_slot = 0;
    uint8_t duration_frame = 0;
    uint32_t response_ticks_left = 0;
    uint32_t duration_ticks_left = 0;
    uint32_t samples_remaining = 0;
    uint32_t samples_total = 0;
};

SSI263::SSI263() : impl_(std::make_unique<Impl>()) {
    reset(true);
}

SSI263::~SSI263() = default;
SSI263::SSI263(SSI263 &&) noexcept = default;
SSI263 &SSI263::operator=(SSI263 &&) noexcept = default;

void SSI263::reset(bool cold_start) {
    impl_->reset(cold_start);
}

void SSI263::clockXck() {
    impl_->clockXck();
}

void SSI263::clockXck(uint32_t edges) {
    impl_->advance(edges);
}

uint32_t SSI263::clocksUntilRequest() const {
    const auto &s = *impl_;
    if (!s.active || s.ready || (s.control.registers()[3] & 0x80)) return 0;
    // The current slot retains its old period after live RATE or D writes.
    // Subsequent slots reload from the current registers.
    if (s.current_function == 1)
        return s.response_ticks_left + (15 - s.response_slot) * s.responseSlotTicks();
    if (s.current_function == 2 || s.current_function == 3)
        return s.duration_ticks_left + (15 - s.duration_frame) * s.durationSlotTicks();
    return 0;
}

void SSI263::write(uint8_t reg, uint8_t value) {
    if (reg > 7) {
        return;
    }
    impl_->inputsChanged = true;
    reg = std::min<uint8_t>(reg, 4);
    const uint8_t old_control = impl_->control.registers()[3];
    // Sample D7 before the write acknowledges it. An overlapping R0 loads
    // the new voice immediately but leaves the running response slots intact.
    const bool responseInFlight = impl_->active && !impl_->ready;
    impl_->control.write(reg, value);

    // Writes to DURPHON, INFLECT or RATEINF acknowledge A/!R.
    if (reg <= 2) {
        impl_->ready = false;
        impl_->completion_pending = false;
        impl_->acknowledge_guard = true;
    }

    switch (reg) {
        case 0:
            if (!(old_control & 0x80) && !responseInFlight) {
                impl_->startPhoneme();
            }
            break;

        case 1:
        case 2:
            // ACK only. The current phone and both XCK timing phases continue.
            break;

        case 3:
            if (value & 0x80) {
                impl_->controlPowerDown();
            } else if (old_control & 0x80) {
                impl_->latchModeAndInterrupts();
                impl_->startPhoneme();
            }
            break;

        default:
            break;
    }
}

uint8_t SSI263::read(uint8_t /*reg*/) const {
    return impl_->ready ? 0x80 : 0x00;
}

uint8_t SSI263::reg(uint8_t index) const {
    return impl_->control.registers()[std::min<uint8_t>(index, 4)];
}

bool SSI263::ready() const { return impl_->ready; }
bool SSI263::active() const { return impl_->active; }
bool SSI263::interruptsEnabled() const { return impl_->interrupts_enabled; }
uint8_t SSI263::phoneme() const { return impl_->control.phone(); }
uint32_t SSI263::samplesRemaining() const { return impl_->samples_remaining; }
uint32_t SSI263::samplesTotal() const { return impl_->samples_total; }

float SSI263::pitchHz() const {
    return nativePitchHz(impl_->liveInflection());
}

float SSI263::activePitchHz() const {
    return nativePitchHz(impl_->activeInflection());
}

uint64_t SSI263::nativeParameterRow(uint8_t phone) {
    return PhasorSpeech::kSsi263ParameterRom[phone & 0x3F];
}

bool SSI263::takeCompletion() {
    const bool pending = impl_->completion_pending;
    impl_->completion_pending = false;
    return pending;
}

float SSI263::renderSample() {
    return impl_->generateSample();
}

void SSI263::mixSamples(std::vector<float> &stereo, uint32_t sample_count) {
    const size_t required = static_cast<size_t>(sample_count) * 2;
    if (stereo.size() < required) {
        stereo.resize(required, 0.0f);
    }

    for (uint32_t i = 0; i < sample_count; ++i) {
        const float speech = renderSample();
        const size_t index = static_cast<size_t>(i) * 2;
        stereo[index] = std::clamp(stereo[index] + speech, -1.0f, 1.0f);
        stereo[index + 1] = std::clamp(stereo[index + 1] + speech,
                                       -1.0f, 1.0f);
    }
}
