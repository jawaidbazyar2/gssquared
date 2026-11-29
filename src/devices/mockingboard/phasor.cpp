/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <algorithm>
#include <iostream>
#include <limits>
#include <memory>
#include <vector>

#include <cstdint>
#include <SDL3/SDL.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_audio.h>

#include "PhasorAY8910.hpp"
#include "PhasorAudio.hpp"
#include "PhasorLogic.hpp"
#include "PhasorSSI263.hpp"
#include "W6522.hpp"

#include "gs2.hpp"
#include "mb2.hpp"
#include "debug.hpp"
#include "util/DebugFormatter.hpp"
#include "util/DebugHandlerIDs.hpp"

namespace {

class Phasor {
private:
    struct AudioResetCallbackState {
        Phasor *owner = nullptr;
    };

    N6522 *n6522[2];
    PhasorAY::AY8910s *ay_primary;
    PhasorAY::AY8910s *ay_secondary;
    SSI263 ssi_primary;
    SSI263 ssi_secondary;
    SDL_AudioStream *stream = nullptr;
    SDL_AudioStream *output_converter = nullptr;
    uint64_t last_cycle;
    uint8_t slot;
    InterruptController *irq_control = nullptr;
    InterruptController *local_irq_control = nullptr;
    AudioSystem *audio_system;
    bool shutting_down = false;

    uint8_t phasor_mode = PhasorLogic::kModeMockingboard;
    PhasorLogic::AySelection ay_selected[2] = {};

    uint64_t vid_cycles_rate;

    NClock *clock;

    // TODO: this is an undimensioned vector, which will be doing all kinds of memory allocation
    std::vector<float> audio_buffer;
    std::vector<float> secondary_audio_buffer;
    struct SpeechFrame {
        float secondary;
        float primary;
        uint8_t secondary_passes;
        uint8_t primary_passes;
    };
    std::vector<SpeechFrame> speech_frames;
    std::vector<float> output_audio_buffer;
    uint64_t speech_sample_phase = 0;
    size_t max_frame_samples = 0;
    // Appletini colors the physical L/R socket paths before GSSquared's
    // requested speech centering.  A parallel AY-only path lets us extract
    // the exact post-warmth contribution of each SSI without collapsing AY
    // stereo or moving the card's nonlinear processing ahead of the sockets.
    PhasorAudio::WarmthFilter physical_card_warmth_filter;
    PhasorAudio::WarmthFilter ay_only_warmth_filter;
    PhasorAudio::OutputClockRecovery output_clock_recovery;
    uint32_t output_sample_rate = PhasorAudio::kSampleRate;
    uint32_t output_callback_frames = 1024;
    bool output_transport_ready = false;
    bool starvation_silence_appended = false;
    uint32_t output_recovery_retry_frames = 0;
    bool converter_clear_error_reported = false;
    bool playback_clear_error_reported = false;
    bool bound_format_error_reported = false;
    bool device_format_error_reported = false;
    bool converter_format_error_reported = false;
    bool queue_error_reported = false;
    bool ratio_error_reported = false;
    bool converter_put_error_reported = false;
    bool converter_available_error_reported = false;
    bool converter_get_error_reported = false;
    bool output_put_error_reported = false;
    bool output_size_error_reported = false;
    bool input_alignment_error_reported = false;
    bool output_alignment_error_reported = false;
    std::shared_ptr<AudioResetCallbackState> audio_reset_callback_state;

    static constexpr uint32_t kOutputChannels = 2;
    static constexpr uint32_t kOutputBytesPerFrame =
        kOutputChannels * sizeof(float);
    static constexpr uint32_t kOutputRecoveryRetryFrames = 60;

    void logOutputErrorOnce(bool &reported, const char *operation) {
        if (reported) return;
        SDL_Log("Phasor audio %s failed: %s", operation, SDL_GetError());
        reported = true;
    }

    bool checkedFloatByteCount(size_t sample_values, int &byte_count) {
        constexpr size_t kMaximumFloatValues =
            static_cast<size_t>(std::numeric_limits<int>::max()) /
            sizeof(float);
        if (sample_values > kMaximumFloatValues) {
            if (!output_size_error_reported) {
                SDL_Log("Phasor audio buffer is too large (%zu float values)",
                        sample_values);
                output_size_error_reported = true;
            }
            return false;
        }
        byte_count = static_cast<int>(sample_values * sizeof(float));
        return true;
    }

    void scheduleOutputTransportRecovery() {
        output_transport_ready = false;
        starvation_silence_appended = false;
        output_recovery_retry_frames = kOutputRecoveryRetryFrames;
    }

    bool queueOutputSilence(uint32_t frames, const char *operation) {
        if (frames >
            PhasorAudio::OutputClockRecovery::kMaximumTargetFrames) {
            if (!output_size_error_reported) {
                SDL_Log("Phasor audio silence request is too large "
                        "(%u frames)", frames);
                output_size_error_reported = true;
            }
            return false;
        }
        const size_t sample_values =
            static_cast<size_t>(frames) * kOutputChannels;
        int byte_count = 0;
        if (!checkedFloatByteCount(sample_values, byte_count)) {
            return false;
        }

        output_audio_buffer.assign(sample_values, 0.0f);
        if (!audio_system->put_stream_data(
                stream, output_audio_buffer.data(),
                static_cast<size_t>(byte_count))) {
            logOutputErrorOnce(output_put_error_reported, operation);
            return false;
        }
        return true;
    }

    bool queuedOutputFrames(uint32_t &queued_frames) {
        if (!stream) return false;
        const int queued_bytes = audio_system->get_stream_queued(stream);
        if (queued_bytes < 0) {
            logOutputErrorOnce(queue_error_reported,
                               "queue-depth query");
            return false;
        }
        queued_frames = queued_bytes > 0
            ? static_cast<uint32_t>(queued_bytes) / kOutputBytesPerFrame
            : 0;
        return true;
    }

    bool queryBoundOutputFormat(uint32_t &sample_rate,
                                uint32_t &callback_frames) {
        if (!stream) return false;

        SDL_AudioSpec source_spec{};
        SDL_AudioSpec destination_spec{};
        if (!SDL_GetAudioStreamFormat(
                stream, &source_spec, &destination_spec)) {
            logOutputErrorOnce(bound_format_error_reported,
                               "bound format query");
            return false;
        }
        using Recovery = PhasorAudio::OutputClockRecovery;
        if (destination_spec.freq <
                static_cast<int>(Recovery::kMinimumDeviceRate) ||
            destination_spec.freq >
                static_cast<int>(Recovery::kMaximumDeviceRate)) {
            if (!bound_format_error_reported) {
                SDL_Log("Phasor audio bound stream returned unsupported "
                        "destination rate %d Hz", destination_spec.freq);
                bound_format_error_reported = true;
            }
            return false;
        }

        sample_rate = static_cast<uint32_t>(destination_spec.freq);
        callback_frames = 4096;

        const SDL_AudioDeviceID device =
            SDL_GetAudioStreamDevice(stream);
        SDL_AudioSpec device_spec{};
        int device_callback_frames = 0;
        if (device == 0 || !SDL_GetAudioDeviceFormat(
                device, &device_spec, &device_callback_frames)) {
            // The queried bound destination rate is still authoritative. Use
            // a conservative 4096-frame fallback, but report the missing
            // hardware quantum once so it cannot silently shrink margins.
            logOutputErrorOnce(device_format_error_reported,
                               "device callback-size query");
        } else {
            if (device_spec.freq <
                    static_cast<int>(Recovery::kMinimumDeviceRate) ||
                device_spec.freq >
                    static_cast<int>(Recovery::kMaximumDeviceRate) ||
                device_callback_frames <
                    static_cast<int>(Recovery::kMinimumCallbackFrames)) {
                if (!device_format_error_reported) {
                    SDL_Log("Phasor audio device returned unsupported "
                            "format (%d Hz, %d callback frames)",
                            device_spec.freq, device_callback_frames);
                    device_format_error_reported = true;
                }
                return false;
            }

            const uint64_t scaled_callback_frames =
                (static_cast<uint64_t>(device_callback_frames) *
                     sample_rate +
                 static_cast<uint32_t>(device_spec.freq) - 1) /
                static_cast<uint32_t>(device_spec.freq);
            if (scaled_callback_frames <
                    Recovery::kMinimumCallbackFrames ||
                scaled_callback_frames >
                    Recovery::kMaximumCallbackFrames) {
                if (!device_format_error_reported) {
                    SDL_Log("Phasor audio device callback quantum is "
                            "unsupported (%llu device-rate frames)",
                            static_cast<unsigned long long>(
                                scaled_callback_frames));
                    device_format_error_reported = true;
                }
                return false;
            }
            callback_frames = static_cast<uint32_t>(
                scaled_callback_frames);
        }
        return true;
    }

    bool clearOutputTransport() {
        bool cleared = true;
        if (output_converter &&
            !SDL_ClearAudioStream(output_converter)) {
            logOutputErrorOnce(converter_clear_error_reported,
                               "converter clear");
            cleared = false;
        }
        if (stream && !SDL_ClearAudioStream(stream)) {
            logOutputErrorOnce(playback_clear_error_reported,
                               "playback clear");
            cleared = false;
        }
        return cleared;
    }

    bool resetAndPrimeOutputTransport() {
        // Every failure below gets one bounded retry opportunity per second
        // instead of permanently muting the card or clearing at frame rate.
        scheduleOutputTransportRecovery();
        if (!stream || !output_converter || !clearOutputTransport()) {
            return false;
        }

        uint32_t sample_rate = 0;
        uint32_t callback_frames = 0;
        if (!queryBoundOutputFormat(sample_rate, callback_frames)) {
            return false;
        }

        // The playback stream is intentionally a format/channel converter
        // only. Its input rate is made identical to the rate SDL reports on
        // the bound device side, so it never performs asynchronous resampling.
        if (!audio_system->update_stream(
                stream, static_cast<int>(sample_rate),
                kOutputChannels, SDL_AUDIO_F32LE, false)) {
            return false;
        }

        SDL_AudioSpec bound_source{};
        SDL_AudioSpec bound_destination{};
        if (!SDL_GetAudioStreamFormat(
                stream, &bound_source, &bound_destination)) {
            logOutputErrorOnce(bound_format_error_reported,
                               "configured bound format query");
            return false;
        }
        if (bound_destination.freq <= 0 ||
            bound_source.freq != bound_destination.freq ||
            bound_source.format != SDL_AUDIO_F32LE ||
            bound_source.channels != kOutputChannels) {
            if (!bound_format_error_reported) {
                SDL_Log("Phasor playback stream has an invalid configured "
                        "source (%d -> %d Hz, %d channels, format %u)",
                        bound_source.freq, bound_destination.freq,
                        bound_source.channels,
                        static_cast<unsigned>(bound_source.format));
                bound_format_error_reported = true;
            }
            return false;
        }

        // Re-query after changing the source side. This catches a device
        // migration racing the setup and refreshes the real callback quantum.
        if (!queryBoundOutputFormat(sample_rate, callback_frames) ||
            sample_rate != static_cast<uint32_t>(bound_source.freq)) {
            return false;
        }

        const SDL_AudioSpec converter_source = {
            SDL_AUDIO_F32LE, static_cast<int>(kOutputChannels),
            static_cast<int>(PhasorAudio::kSampleRate)
        };
        const SDL_AudioSpec converter_destination = {
            SDL_AUDIO_F32LE, static_cast<int>(kOutputChannels),
            static_cast<int>(sample_rate)
        };
        if (!SDL_SetAudioStreamFormat(
                output_converter, &converter_source,
                &converter_destination)) {
            logOutputErrorOnce(converter_format_error_reported,
                               "converter format setup");
            return false;
        }
        if (!SDL_SetAudioStreamFrequencyRatio(output_converter, 1.0f)) {
            logOutputErrorOnce(ratio_error_reported,
                               "converter ratio reset");
            return false;
        }

        output_sample_rate = sample_rate;
        output_callback_frames = callback_frames;
        output_clock_recovery.reset(
            output_sample_rate, output_callback_frames);
        if (!queueOutputSilence(output_clock_recovery.targetFrames(),
                                "startup prefill")) {
            return false;
        }
        output_clock_recovery.markPrefilled();
        output_transport_ready = true;
        output_recovery_retry_frames = 0;
        return true;
    }

    bool recoverOutputTransportIfDue() {
        if (output_transport_ready) return true;
        if (!stream || !output_converter) return false;
        if (output_recovery_retry_frames != 0) {
            --output_recovery_retry_frames;
            return false;
        }
        return resetAndPrimeOutputTransport();
    }

    float updateOutputClockRecovery() {
        if (!output_transport_ready) return 1.0f;

        uint32_t queued_frames = 0;
        if (!queuedOutputFrames(queued_frames)) {
            // A query failure is not an empty queue. Preserve converter state
            // and the last PLL setting; a device event will perform the next
            // full reset if the format actually changed.
            return output_clock_recovery.frequencyRatio();
        }

        if (queued_frames == 0) {
            if (!starvation_silence_appended) {
                // The device has already exposed a discontinuity. Preserve
                // the converter's sample history, but restart the PLL from
                // nominal speed and restore the full target safety margin.
                output_clock_recovery.reset(
                    output_sample_rate, output_callback_frames);
                if (!SDL_SetAudioStreamFrequencyRatio(
                        output_converter, 1.0f)) {
                    logOutputErrorOnce(ratio_error_reported,
                                       "starvation ratio reset");
                    scheduleOutputTransportRecovery();
                    return 1.0f;
                }

                const uint32_t recovery_frames =
                    output_clock_recovery.targetFrames();
                if (!queueOutputSilence(
                        recovery_frames, "starvation recovery prefill")) {
                    scheduleOutputTransportRecovery();
                    return 1.0f;
                }
                output_clock_recovery.markPrefilled();
                starvation_silence_appended = true;
                queued_frames = recovery_frames;
            }
        } else {
            starvation_silence_appended = false;
        }

        return output_clock_recovery.update(queued_frames);
    }

    bool convertAndQueueOutput(const float *samples,
                               size_t sample_values) {
        if (!output_converter || !stream || !samples ||
            sample_values == 0) {
            return false;
        }
        if (!recoverOutputTransportIfDue()) {
            return false;
        }

        const float frequency_ratio = updateOutputClockRecovery();
        if (!output_transport_ready) return false;
        if (!SDL_SetAudioStreamFrequencyRatio(
                output_converter, frequency_ratio)) {
            // Keep converting with SDL's last accepted ratio. This is not a
            // reason to clear either persistent stream.
            logOutputErrorOnce(ratio_error_reported,
                               "converter ratio update");
        }

        if ((sample_values % kOutputChannels) != 0) {
            if (!input_alignment_error_reported) {
                SDL_Log("Phasor converter received %zu float values, not a "
                        "whole stereo frame", sample_values);
                input_alignment_error_reported = true;
            }
            scheduleOutputTransportRecovery();
            return false;
        }
        int source_bytes = 0;
        if (!checkedFloatByteCount(sample_values, source_bytes)) {
            scheduleOutputTransportRecovery();
            return false;
        }
        if (!SDL_PutAudioStreamData(
                output_converter, samples, source_bytes)) {
            logOutputErrorOnce(converter_put_error_reported,
                               "converter input");
            scheduleOutputTransportRecovery();
            return false;
        }

        for (;;) {
            const int available =
                SDL_GetAudioStreamAvailable(output_converter);
            if (available < 0) {
                logOutputErrorOnce(converter_available_error_reported,
                                   "converter available query");
                scheduleOutputTransportRecovery();
                return false;
            }
            if (available == 0) return true;

            if ((available % static_cast<int>(kOutputBytesPerFrame)) != 0) {
                if (!output_alignment_error_reported) {
                    SDL_Log("Phasor converter reported %d available bytes, "
                            "not a whole stereo float frame", available);
                    output_alignment_error_reported = true;
                }
                scheduleOutputTransportRecovery();
                return false;
            }

            const uint32_t available_frames =
                static_cast<uint32_t>(available) / kOutputBytesPerFrame;
            if (available_frames >
                PhasorAudio::OutputClockRecovery::kMaximumTargetFrames) {
                if (!output_size_error_reported) {
                    SDL_Log("Phasor converter output is unexpectedly large "
                            "(%u frames)", available_frames);
                    output_size_error_reported = true;
                }
                scheduleOutputTransportRecovery();
                return false;
            }

            output_audio_buffer.resize(
                static_cast<size_t>(available) / sizeof(float));
            const int received = SDL_GetAudioStreamData(
                output_converter, output_audio_buffer.data(), available);
            if (received < 0) {
                logOutputErrorOnce(converter_get_error_reported,
                                   "converter output");
                scheduleOutputTransportRecovery();
                return false;
            }
            if (received == 0) return true;
            if ((received % static_cast<int>(kOutputBytesPerFrame)) != 0) {
                if (!output_alignment_error_reported) {
                    SDL_Log("Phasor converter returned %d bytes, not a "
                            "whole stereo float frame", received);
                    output_alignment_error_reported = true;
                }
                scheduleOutputTransportRecovery();
                return false;
            }
            if (!audio_system->put_stream_data(
                    stream, output_audio_buffer.data(),
                    static_cast<size_t>(received))) {
                logOutputErrorOnce(output_put_error_reported,
                                   "converted playback output");
                scheduleOutputTransportRecovery();
                return false;
            }
        }
    }

    bool mockingboardMode() const {
        return PhasorLogic::isMockingboard(phasor_mode);
    }
    bool phasorNative() const {
        return PhasorLogic::isPhasorNative(phasor_mode);
    }
    bool echoPlus() const { return PhasorLogic::isEchoPlus(phasor_mode); }
    bool phasorExtended() const {
        return PhasorLogic::isExtended(phasor_mode);
    }

    bool directSpeechIrq() const {
        if (!phasorNative()) return false;
        return (ssi_primary.ready() && ssi_primary.interruptsEnabled()) ||
               (ssi_secondary.ready() && ssi_secondary.interruptsEnabled());
    }

    void updateCardIrq() {
        if (!irq_control) return;
        const bool asserted = !shutting_down &&
            ((local_irq_control && local_irq_control->any_irq_asserted()) ||
             directSpeechIrq());
        irq_control->set_irq(static_cast<device_irq_id>(slot), asserted);
    }

    void routeSpeechCompletion(SSI263 &ssi, uint8_t via) {
        if (ssi.takeCompletion() && mockingboardMode() &&
            ssi.interruptsEnabled()) {
            n6522[via]->signal_ca1_falling_edge();
        }
    }

    void clockDevices() {
        n6522[PhasorLogic::kViaHigh]->incr_cycle();
        n6522[PhasorLogic::kViaLow]->incr_cycle();

        // Render speech on the emulated cycle timeline, before advancing the
        // XCK state at this boundary. Bulk-rendering at the end of a video
        // frame would incorrectly apply the final phone/closure state to all
        // roughly 801 samples that came before it. The integer phase
        // accumulator converts the actual video-cycle rate to exactly 48 kHz
        // without accumulating floating-point drift.
        if (PhasorLogic::advanceAudioSamplePhase(
                speech_sample_phase, PhasorAY::OUTPUT_SAMPLE_RATE_INT,
                vid_cycles_rate)) {
            const uint64_t c14m_now = clock->get_c14m();
            const uint64_t c14m_rate = clock->get_c14m_per_second();
            const float secondary =
                ssi_secondary.renderSampleTimed(c14m_now, c14m_rate);
            const float primary =
                ssi_primary.renderSampleTimed(c14m_now, c14m_rate);
            // Single-step mode can suppress frame delivery while cycle
            // callbacks continue. Keep at most two frames of recent samples;
            // delivery below discards any older, now-inaudible history.
            if (max_frame_samples != 0 &&
                speech_frames.size() >= max_frame_samples * 2) {
                speech_frames.erase(speech_frames.begin(),
                                    speech_frames.begin() + max_frame_samples);
            }
            // Retain the two mono socket signals independently. The card
            // mixer routes them after the AY banks have rendered: the
            // secondary to the left channel, the primary to the right.
            speech_frames.push_back({secondary, primary,
                                     ssi_secondary.renderedSamplePasses(),
                                     ssi_primary.renderedSamplePasses()});
        }

        // NClock's video-cycle callback is the effective SSI XCK cadence
        // (~1.020484 MHz). Completion routing therefore happens at the exact
        // XCK boundary rather than being delayed until the next audio frame.
        ssi_primary.clockXck();
        ssi_secondary.clockXck();
        routeSpeechCompletion(ssi_primary, PhasorLogic::kViaHigh);
        routeSpeechCompletion(ssi_secondary, PhasorLogic::kViaLow);
        updateCardIrq();
    }

    void setAyClockRate() {
        const uint8_t multiplier = phasorNative() ? 2 : 1;
        ay_primary->setClockMultiplier(multiplier);
        ay_secondary->setClockMultiplier(multiplier);
    }

    void clearAySelections() {
        for (auto &selection : ay_selected) {
            selection = {false, false};
        }
    }

    void modeSwitch(uint32_t addr) {
        const uint8_t next_mode =
            PhasorLogic::updateModeLatch(phasor_mode,
                                         static_cast<uint16_t>(addr));
        if (next_mode == phasor_mode) return;

        phasor_mode = next_mode;
        setAyClockRate();
        if (!phasorExtended()) clearAySelections();

        // A/R is a level request. Re-route an already pending response when
        // software changes modes, just as the Phasor GAL does.
        if (mockingboardMode()) {
            if (ssi_primary.ready() && ssi_primary.interruptsEnabled()) {
                n6522[PhasorLogic::kViaHigh]->signal_ca1_falling_edge();
            }
            if (ssi_secondary.ready() && ssi_secondary.interruptsEnabled()) {
                n6522[PhasorLogic::kViaLow]->signal_ca1_falling_edge();
            }
        }
        updateCardIrq();
    }

    void ayBusCycle(uint8_t via) {
        // AY8910s renders chip 0 on the left and chip 1 on the right. Map
        // $Cn00/VIA0 to chip 0 and $Cn80/VIA1 to chip 1 even though the
        // legacy N6522 array uses the opposite index order.
        const uint8_t ay_chip = PhasorLogic::ayChipForVia(via);
        const uint8_t ddra = n6522[via]->get_ddra();
        const uint8_t pa = static_cast<uint8_t>(
            (n6522[via]->get_ora() & ddra) | static_cast<uint8_t>(~ddra));
        const uint8_t ddrb = n6522[via]->get_ddrb();
        const uint8_t pb = static_cast<uint8_t>(
            (n6522[via]->get_orb() & ddrb) | static_cast<uint8_t>(~ddrb));
        const double t = static_cast<double>(clock->get_vid_cycles()) /
                         static_cast<double>(vid_cycles_rate);

        // PB2 is a level-connected, active-low reset shared by both AY banks
        // on this VIA. Deliver both assertion and release even when the GAL
        // routes no BDIR/BC1 transfer to a particular bank; otherwise that AY
        // sees reset as a pulse and resumes its generators while PB2 is low.
        const bool ay_reset_asserted = (pb & 0x04) == 0;
        ay_primary->setResetLine(ay_chip, ay_reset_asserted, t);
        ay_secondary->setResetLine(ay_chip, ay_reset_asserted, t);

        const PhasorLogic::AyRoute route =
            PhasorLogic::decodeAyRoute(phasor_mode, via, pb,
                                       ay_selected[via]);

        if (route.reset) {
            ay_selected[via] = route.next_selection;
            n6522[via]->set_ira(0xFF);
            return;
        }

        PhasorAY::AyBusResult primary_result{false, 0};
        PhasorAY::AyBusResult secondary_result{false, 0};
        if (route.drive_primary) {
            primary_result = ay_primary->busCycle(ay_chip, pa, pb, t);
        }
        if (route.drive_secondary) {
            secondary_result = ay_secondary->busCycle(ay_chip, pa, pb, t);
        }

        n6522[via]->set_ira(PhasorLogic::combineAyRead(
            primary_result.drove_data, primary_result.data,
            secondary_result.drove_data, secondary_result.data));
        ay_selected[via] = route.next_selection;
    }

public:
    Phasor(NClock *clock, InterruptController *irq_control, AudioSystem *audio_system, uint8_t slot)
        : slot(slot), irq_control(irq_control),
          audio_system(audio_system), clock(clock) {
        // we need a local InterruptController to merge the IRQs from the two 6522 chips.
        local_irq_control = new InterruptController();
        local_irq_control->register_irq_receiver([this](bool) {
            updateCardIrq();
        });
        n6522[0] = new N6522("MB_6522 1 0x80", clock, local_irq_control, slot, 0);
        n6522[1] = new N6522("MB_6522 2 0x00", clock, local_irq_control, slot, 1);

        ay_primary = new PhasorAY::AY8910s(&audio_buffer, audio_system);
        ay_secondary = new PhasorAY::AY8910s(&secondary_audio_buffer, audio_system);

        last_cycle = 0;

        vid_cycles_rate = clock->get_vid_cycles_per_second();
        speech_sample_phase = vid_cycles_rate - PhasorAY::OUTPUT_SAMPLE_RATE_INT;
        max_frame_samples =
            (clock->get_vid_cycles_per_frame() * PhasorAY::OUTPUT_SAMPLE_RATE_INT +
             vid_cycles_rate - 1) / vid_cycles_rate + 1;
        speech_frames.reserve(max_frame_samples * 2);

        output_sample_rate = audio_system->get_device_sample_rate();
        if (output_sample_rate == 0) {
            output_sample_rate = PhasorAudio::kSampleRate;
        }
        stream = audio_system->create_stream(
            static_cast<int>(output_sample_rate), kOutputChannels,
            SDL_AUDIO_F32LE, false);

        // This converter remains unbound: conversion happens synchronously
        // when generate_frame pulls data from it. The separately bound stream
        // below is configured to the actual device destination rate and never
        // receives a frequency-ratio adjustment.
        const SDL_AudioSpec converter_source = {
            SDL_AUDIO_F32LE, static_cast<int>(kOutputChannels),
            static_cast<int>(PhasorAudio::kSampleRate)
        };
        const SDL_AudioSpec converter_destination = {
            SDL_AUDIO_F32LE, static_cast<int>(kOutputChannels),
            static_cast<int>(output_sample_rate)
        };
        output_converter = SDL_CreateAudioStream(
            &converter_source, &converter_destination);
        if (!output_converter) {
            SDL_Log("Couldn't create Phasor output converter: %s",
                    SDL_GetError());
        }

        // Binding fixes the playback destination format. Query it now, make
        // the source rate exactly match it, and prime the transport before
        // any card samples can be submitted.
        resetAndPrimeOutputTransport();

        // AudioSystem clears bound streams when the default device format
        // changes. Re-prime this stream in the same event turn; otherwise its
        // first post-change video frame is smaller than a common host callback
        // and starts with an audible underrun. The indirection makes the
        // retained callback harmless after this card has been destroyed.
        audio_reset_callback_state =
            std::make_shared<AudioResetCallbackState>();
        audio_reset_callback_state->owner = this;
        audio_system->register_device_reset_callback(
            [state = std::weak_ptr<AudioResetCallbackState>(
                 audio_reset_callback_state)]() {
                if (const std::shared_ptr<AudioResetCallbackState> live =
                        state.lock();
                    live && live->owner) {
                    live->owner->resetAndPrimeOutputTransport();
                }
            });

        // Port A pull-ups hold the bus high at power-on; match reset().
        n6522[0]->set_ira(0xFF);
        n6522[1]->set_ira(0xFF);

        clock->set_cycle_handler([this]() { clockDevices(); });
    }
    ~Phasor() {
        audio_reset_callback_state->owner = nullptr;
        shutting_down = true;
        updateCardIrq();
        if (output_converter) SDL_DestroyAudioStream(output_converter);
        audio_system->destroy_stream(stream);

        delete n6522[0];
        delete n6522[1];
        delete ay_primary;
        delete ay_secondary;
        delete local_irq_control;
    }

    void insert_empty_frame() {
        // Configure from the bound stream's actual destination and start the
        // asynchronous device behind enough silence to cover both its real
        // callback quantum and normal scheduling jitter.
        if (!output_transport_ready) resetAndPrimeOutputTransport();
    }


    void accessModeSwitch(uint32_t addr) {
        modeSwitch(addr);
    }

    void write(uint32_t addr, uint8_t data) {   // this is address & 0xFF
        const uint8_t offset = addr & 0xFF;
        const uint8_t reg = offset & 0x0F;
        const PhasorLogic::ViaHits via_hits =
            PhasorLogic::decodeViaHits(phasor_mode, offset);

        for (uint8_t via = 0; via < 2; ++via) {
            if (!PhasorLogic::viaHit(via_hits, via)) continue;
            n6522[via]->write(reg, data);
            if (PhasorLogic::ayControlPinsChanged(reg)) ayBusCycle(via);
        }

        // SSI decoding is additional to (and may overlap) the VIA decode.
        // A6 selects the primary/right socket and A5 the secondary/left;
        // $60-$7F therefore broadcasts to both devices.
        const PhasorLogic::SsiSelects ssi_selects =
            PhasorLogic::decodeSsiWrites(phasor_mode, offset);
        const uint8_t ssi_reg = SSI263::registerForOffset(offset);
        if (ssi_selects.primary || ssi_selects.secondary) {
            // CPU bus handlers run before their cycle increment, so this is
            // the absolute c14M instant of the write. It preserves the
            // 151-fabric-clock SYNTH_OUT boundary even at 7/14 MHz.
            const uint64_t c14m_now = clock->get_c14m();
            const uint64_t c14m_rate = clock->get_c14m_per_second();
            if (ssi_selects.primary) {
                ssi_primary.writeTimed(
                    ssi_reg, data, c14m_now, c14m_rate);
            }
            if (ssi_selects.secondary) {
                ssi_secondary.writeTimed(
                    ssi_reg, data, c14m_now, c14m_rate);
            }
        }
        updateCardIrq();
    }

    uint8_t read(uint32_t addr, uint8_t floating_bus) {
        const uint8_t offset = addr & 0xFF;

        // Native SSI reads exist only where neither interleaved VIA is
        // selected. D7 overlays the Apple floating bus; when both sockets
        // are selected, the secondary socket owns D7.
        const PhasorLogic::SsiSocket status_socket =
            PhasorLogic::nativeStatusSocket(phasor_mode, offset);
        if (status_socket != PhasorLogic::SsiSocket::None) {
            const bool d7 = status_socket == PhasorLogic::SsiSocket::Secondary
                                ? ssi_secondary.ready()
                                : ssi_primary.ready();
            return PhasorLogic::nativeStatusValue(floating_bus, d7);
        }

        const PhasorLogic::ViaHits via_hits =
            PhasorLogic::decodeViaHits(phasor_mode, offset);
        uint8_t result = 0;
        bool any_hit = false;
        for (uint8_t via = 0; via < 2; ++via) {
            if (!PhasorLogic::viaHit(via_hits, via)) continue;
            result |= PhasorLogic::readVia(phasor_mode, offset,
                                           *n6522[via]);
            any_hit = true;
        }
        return any_hit ? result : floating_bus;
    }

    void generate_frame() {
        static int frames = 0;

        if (max_frame_samples != 0 && speech_frames.size() > max_frame_samples) {
            speech_frames.erase(speech_frames.begin(),
                                speech_frames.end() - max_frame_samples);
        }

        // Use the exact count produced by the shared cycle-to-sample phase.
        // This keeps both SSI streams and both AY banks sample-aligned even
        // when the rational cadence alternates frame sizes.
        const uint32_t samples_this_frame = static_cast<uint32_t>(
            speech_frames.size());

        last_cycle = clock->get_vid_cycles();

        const uint8_t primary_mask = echoPlus() ? 0x02 : 0x03;
        const uint8_t secondary_mask = phasorNative() ? 0x03 :
                                       (echoPlus() ? 0x02 : 0x00);
        ay_primary->generateSamples(samples_this_frame, primary_mask);

        secondary_audio_buffer.clear();
        ay_secondary->generateSamples(samples_this_frame, secondary_mask);

        // Speech samples were produced on their original XCK timeline.
        // Appletini first routes the secondary socket to physical left and
        // the primary socket to physical right, saturates each AY+SSI channel,
        // and applies its fixed +8 warmth network independently. Reproduce
        // that nonlinear card path at full socket level. A parallel AY-only
        // warmth path exposes the post-card speech residual; center that
        // residual afterward so speech reaches both speakers without changing
        // Appletini's socket-level timbre or collapsing the AY stereo image.
        const bool secondary_ay_audible = phasorNative() || echoPlus();
        const size_t frame_count = std::min({
            audio_buffer.size() / 2, secondary_audio_buffer.size() / 2,
            speech_frames.size()});
        for (size_t frame = 0; frame < frame_count; ++frame) {
            const size_t i = frame * 2;
            const SpeechFrame &speech = speech_frames[frame];
            const PhasorLogic::StereoSample physical_input =
                PhasorLogic::mixPhysicalCardSample(
                    audio_buffer[i], audio_buffer[i + 1],
                    secondary_ay_audible ? secondary_audio_buffer[i] : 0.0f,
                    secondary_ay_audible ? secondary_audio_buffer[i + 1] : 0.0f,
                    speech.secondary, speech.primary);
            const PhasorLogic::StereoSample ay_input =
                PhasorLogic::mixPhysicalCardSample(
                    audio_buffer[i], audio_buffer[i + 1],
                    secondary_ay_audible ? secondary_audio_buffer[i] : 0.0f,
                    secondary_ay_audible ? secondary_audio_buffer[i + 1] : 0.0f,
                    0.0f, 0.0f);
            const PhasorAudio::StereoSample physical_shaped =
                physical_card_warmth_filter.process(
                    physical_input.left, physical_input.right,
                    speech.secondary_passes, speech.primary_passes);
            const PhasorAudio::StereoSample ay_shaped =
                ay_only_warmth_filter.process(
                    ay_input.left, ay_input.right,
                    speech.secondary_passes, speech.primary_passes);
            const PhasorLogic::StereoSample centered =
                PhasorLogic::centerPostCardSpeech(
                    {physical_shaped.left, physical_shaped.right},
                    {ay_shaped.left, ay_shaped.right});
            audio_buffer[i] = centered.left;
            audio_buffer[i + 1] = centered.right;
        }
        speech_frames.clear();

        // Clear the audio buffer after each frame to prevent memory buildup
        // Send the generated audio data to the SDL audio stream
        int abs = audio_buffer.size();
        if (abs > 0 && stream) {
            //printf("generate_mockingboard_frame: %zu\n", mb_d->audio_buffer.size());
            convertAndQueueOutput(audio_buffer.data(), audio_buffer.size());
        }
        audio_buffer.clear();

        if (DEBUG(DEBUG_MOCKINGBOARD)) {
            if (frames++ > 60) {
                frames = 0;
                // Get the number of samples in SDL audio stream buffer
                int samples_in_buffer = 0;
                if (stream) {
                    uint32_t queued_frames = 0;
                    if (queuedOutputFrames(queued_frames)) {
                        samples_in_buffer = static_cast<int>(
                            queued_frames * kOutputChannels);
                    }
                }
                printf("MB Status: buffer: %d, audio buffer size: %d, samples_per_frame: %d\n", samples_in_buffer, abs, samples_this_frame);
            }
        }
    }

    void reset(bool cold_start) {
        phasor_mode = PhasorLogic::kModeMockingboard;
        clearAySelections();
        setAyClockRate();
        n6522[0]->reset();
        n6522[1]->reset();
        ay_primary->reset();
        ay_secondary->reset();
        ssi_primary.reset(cold_start);
        ssi_secondary.reset(cold_start);
        if (cold_start) {
            speech_frames.clear();
            speech_sample_phase = vid_cycles_rate - PhasorAY::OUTPUT_SAMPLE_RATE_INT;
            physical_card_warmth_filter.reset();
            ay_only_warmth_filter.reset();
        }
        // Port A pull-ups on the Mockingboard hold the bus high whenever
        // neither the AY nor the VIA is driving. Pre-seed IRA so the CPU
        // sees $FF on the very first ORA read (before any bus cycle).
        n6522[0]->set_ira(0xFF);
        n6522[1]->set_ira(0xFF);
        updateCardIrq();
    }

    DebugFormatter *debug() {
        DebugFormatter *df = new DebugFormatter();
        n6522[0]->debug(df);
        n6522[1]->debug(df);
        df->addLine("Phasor mode: %u", phasor_mode);
        df->addLine("SSI-263 primary: phone=%02X active=%d ready=%d samples=%u",
                    ssi_primary.phoneme(), ssi_primary.active(), ssi_primary.ready(),
                    ssi_primary.samplesRemaining());
        df->addLine("SSI-263 secondary: phone=%02X active=%d ready=%d samples=%u",
                    ssi_secondary.phoneme(), ssi_secondary.active(), ssi_secondary.ready(),
                    ssi_secondary.samplesRemaining());
        // TODO: add AY-8910s debug
        return df;
    }
};

struct PhasorSlot {
    computer_t *computer;
    Phasor card;
};

void write_card(void *context, uint32_t addr, uint8_t data) {
    static_cast<PhasorSlot *>(context)->card.write(addr, data);
}

uint8_t read_card(void *context, uint32_t addr) {
    auto *slot = static_cast<PhasorSlot *>(context);
    return slot->card.read(addr, slot->computer->mmu->floating_bus_read());
}

void write_mode(void *context, uint32_t addr, uint8_t) {
    static_cast<PhasorSlot *>(context)->card.accessModeSwitch(addr);
}

uint8_t read_mode(void *context, uint32_t addr) {
    auto *slot = static_cast<PhasorSlot *>(context);
    const uint8_t bus = slot->computer->mmu->floating_bus_read();
    slot->card.accessModeSwitch(addr);
    return bus;
}

} // namespace

void init_slot_phasor(computer_t *computer, SlotType_t slot) {
    auto *state = new PhasorSlot{
        computer, Phasor(computer->clock, computer->irq_control, computer->audio_system, slot)};
    computer->mmu->map_c1cf_page_write_h(0xC0 + slot, {write_card, state}, "PHASOR_IO");
    computer->mmu->map_c1cf_page_read_h(0xC0 + slot, {read_card, state}, "PHASOR_IO");

    const uint16_t mode_base = PhasorLogic::modeSwitchBase(slot);
    for (uint16_t offset = 0; offset < 0x10; ++offset) {
        computer->mmu->set_C0XX_read_handler(mode_base + offset, {read_mode, state});
        computer->mmu->set_C0XX_write_handler(mode_base + offset, {write_mode, state});
    }

    state->card.insert_empty_frame();
    computer->register_reset_handler([state](bool cold_start) {
        state->card.reset(cold_start);
        return true;
    });
    computer->device_frame_dispatcher->registerHandler([state, computer]() {
        if (computer->execution_mode == EXEC_NORMAL) state->card.generate_frame();
        return true;
    });
    computer->register_shutdown_handler([state]() {
        delete state;
        return true;
    });
    computer->register_debug_display_handler("phasor", DH_PHASOR, [state]() {
        auto *info = state->card.debug();
        state->computer->audio_system->getCurrentAudioFormat(info);
        return info;
    });
}
