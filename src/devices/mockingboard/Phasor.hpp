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

#pragma once

#include "AY8910-2.hpp"
#include "CardAudio.hpp"
#include "PhasorConfig.hpp"
#include "PhasorLogic.hpp"
#include "PhasorSSI263.hpp"
#include "ViaPair.hpp"

// The VIAs run every video cycle. Audio catches up on accesses, frame
// boundaries and the exact cycle of a possible SSI request.
class Phasor {
    ViaPair vias;
    AY8910 chips[4];
    SSI263 ssi_primary, ssi_secondary;
    uint8_t phasor_mode = PhasorLogic::kModeMockingboard;
    PhasorLogic::AySelection ay_selected[2]{};
    const uint64_t hz;
    uint32_t rate;
    ay::SampleClock samples, speechClock;
    PhasorAudio::SpeechMixer speechMixer;
    PhasorAudio::AyCoupling coupling;
    PhasorAudio::ToneFilter filter;
    PhasorAudio::ToneControls controls;
    struct Pan { float left, right; };
    std::array<Pan, 12> pans;
    PhasorAudio::Stereo previous{}, current{};
    uint32_t requestCountdown = 0;

    void scheduleRequest() {
        const auto a = ssi_primary.clocksUntilRequest();
        const auto b = ssi_secondary.clocksUntilRequest();
        requestCountdown = a && b ? std::min(a, b) : a + b;
    }

    void setAyClockRate() {
        const auto master = PhasorLogic::isPhasorNative(phasor_mode) ? 2 * hz : hz;
        for (auto &chip : chips) chip.setClockRate(master, rate);
    }

    void updateCardIrq() {
        vias.setDirect(PhasorLogic::isPhasorNative(phasor_mode) &&
            ((ssi_primary.ready() && ssi_primary.interruptsEnabled()) ||
             (ssi_secondary.ready() && ssi_secondary.interruptsEnabled())));
    }

    void route(SSI263 &socket, unsigned via) {
        if (PhasorLogic::isMockingboard(phasor_mode) && socket.ready() &&
            socket.interruptsEnabled()) vias[via].signal_ca1_falling_edge();
    }

    // The two sockets use a common 48 kHz reference clock. Interpolate
    // one reference sample behind for other device rates. At 48 kHz the
    // original mixer output goes straight through without interpolation.
    PhasorAudio::Stereo speechAtSample() const {
        if (rate == SSI263::kSampleRate) return current;
        const float weight = float(speechClock.phase) / float(hz);
        const auto interpolate = [weight](float a, float b) { return a + (b - a) * weight; };
        return {interpolate(previous.left, current.left), interpolate(previous.right, current.right)};
    }

    PhasorAudio::Stereo mix(ay::Waveform waveform) {
        const unsigned mask = PhasorLogic::isEchoPlus(phasor_mode) ? 0xa :
                              PhasorLogic::isPhasorNative(phasor_mode) ? 0xf : 0x3;
        float left = 0, right = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const auto channels = chips[i].sample(waveform);
            if (!(mask & (1u << i))) continue;
            for (unsigned ch = 0; ch < 3; ++ch) {
                const auto pan = pans[i * 3 + ch];
                left += channels[ch] * pan.left;
                right += channels[ch] * pan.right;
            }
        }
        const auto psg = coupling.process(left, right);
        const auto speech = speechAtSample();
        return filter.process(psg.left + speech.left, psg.right + speech.right, controls);
    }

    void ayBusCycle(uint8_t via) {
        // The RTL numbers its chips by address half. Map
        // $Cn00/VIA0 to chip 0 and $Cn80/VIA1 to chip 1 even though the
        // legacy N6522 array uses the opposite index order.
        const uint8_t ay_chip = PhasorLogic::ayChipForVia(via);
        const uint8_t ddra = vias[via].get_ddra();
        const uint8_t pa = static_cast<uint8_t>(
            (vias[via].get_ora() & ddra) | static_cast<uint8_t>(~ddra));
        const uint8_t ddrb = vias[via].get_ddrb();
        const uint8_t pb = static_cast<uint8_t>(
            (vias[via].get_orb() & ddrb) | static_cast<uint8_t>(~ddrb));
        // PB2 is a level-connected, active-low reset shared by both AY banks
        // on this VIA. Deliver both assertion and release even when the GAL
        // routes no BDIR/BC1 transfer to a particular bank; otherwise that AY
        // sees reset as a pulse and resumes its generators while PB2 is low.
        const bool ay_reset_asserted = (pb & 0x04) == 0;
        chips[ay_chip].setResetLine(ay_reset_asserted);
        chips[ay_chip + 2].setResetLine(ay_reset_asserted);

        const PhasorLogic::AyRoute route =
            PhasorLogic::decodeAyRoute(phasor_mode, via, pb,
                                       ay_selected[via]);

        if (route.reset) {
            ay_selected[via] = route.next_selection;
            vias[via].set_ira(0xFF);
            return;
        }

        AY8910::BusResult primary_result{false, 0};
        AY8910::BusResult secondary_result{false, 0};
        if (route.drive_primary) {
            primary_result = chips[ay_chip].busCycle(pa, pb);
        }
        if (route.drive_secondary) {
            secondary_result = chips[ay_chip + 2].busCycle(pa, pb);
        }

        vias[via].set_ira(PhasorLogic::combineAyRead(
            primary_result.drove_data, primary_result.data,
            secondary_result.drove_data, secondary_result.data));
        ay_selected[via] = route.next_selection;
    }

public:
    Phasor(NClock *clock, InterruptController &irq, uint8_t slot, uint32_t outputRate,
           const PhasorConfig &config)
        : vias(clock, irq, slot), hz(clock->get_vid_cycles_per_second()), rate(outputRate),
          controls{config.bass, config.mid, config.treble, config.volume,
                   config.warmth, config.soft_limiter} {
        for (size_t i = 0; i < pans.size(); ++i) {
            const auto gain = PhasorAudio::panSample(16, config.ay_pan[i]);
            pans[i] = {gain.left / 16.f, gain.right / 16.f};
        }
        speechMixer.setControls(config.ssi_volume_db, config.ssi_pan[0] | (config.ssi_pan[1] << 4));
        setRate(rate);
        reset(true);
    }

    void setRate(uint32_t outputRate) {
        rate = outputRate;
        coupling.setRate(rate);
        filter.setRate(rate);
        setAyClockRate();
    }

    // True means the caller must catch up now, before the CPU samples IRQ.
    bool tickTimers() {
        vias.tick();
        return requestCountdown && --requestCountdown == 0;
    }

    template<class Emit>
    void advance(uint64_t cycles, ay::Waveform waveform, Emit emit) {
        // Stop at each host or reference sample, preserving both fractional
        // clocks across short register accesses and device rate changes.
        while (cycles) {
            const uint32_t edges = static_cast<uint32_t>(std::min<uint64_t>(cycles,
                std::min(samples.untilNext(hz, rate), speechClock.untilNext(hz, SSI263::kSampleRate))));
            cycles -= edges;
            ssi_primary.clockXck(edges);
            ssi_secondary.clockXck(edges);
            if (speechClock.advance(edges, hz, SSI263::kSampleRate)) {
                previous = current;
                speechMixer.tick();
                speechMixer.setSamples(ssi_secondary.renderSample(), ssi_primary.renderSample());
                current = speechMixer.output();
            }
            if (samples.advance(edges, hz, rate)) emit(mix(waveform));
        }
        const bool primary = ssi_primary.takeCompletion();
        const bool secondary = ssi_secondary.takeCompletion();
        if (primary || secondary) {
            if (primary) route(ssi_primary, PhasorLogic::kViaHigh);
            if (secondary) route(ssi_secondary, PhasorLogic::kViaLow);
            updateCardIrq();
        }
        // An ACK on the boundary can suppress a predicted request.
        if (!requestCountdown) scheduleRequest();
    }

    void accessModeSwitch(uint32_t addr) {
        const auto next = PhasorLogic::updateModeLatch(phasor_mode, addr);
        if (next == phasor_mode) return;
        phasor_mode = next;
        setAyClockRate();
        if (!PhasorLogic::isExtended(next)) ay_selected[0] = ay_selected[1] = {};
        route(ssi_primary, PhasorLogic::kViaHigh);
        route(ssi_secondary, PhasorLogic::kViaLow);
        updateCardIrq();
    }

    void write(uint32_t addr, uint8_t data) {
        const uint8_t offset = addr & 0xFF;
        const uint8_t reg = offset & 0x0F;
        const PhasorLogic::ViaHits via_hits =
            PhasorLogic::decodeViaHits(phasor_mode, offset);

        for (uint8_t via = 0; via < 2; ++via) {
            if (!PhasorLogic::viaHit(via_hits, via)) continue;
            vias[via].write(reg, data);
            if (PhasorLogic::ayControlPinsChanged(reg)) ayBusCycle(via);
        }

        // SSI decoding is additional to (and may overlap) the VIA decode.
        // A6 selects the primary/right socket and A5 the secondary/left;
        // $60-$7F therefore broadcasts to both devices.
        const PhasorLogic::SsiSelects ssi_selects =
            PhasorLogic::decodeSsiWrites(phasor_mode, offset);
        const uint8_t ssi_reg = SSI263::registerForOffset(offset);
        if (ssi_selects.primary) ssi_primary.write(ssi_reg, data);
        if (ssi_selects.secondary) ssi_secondary.write(ssi_reg, data);
        if (ssi_selects.primary || ssi_selects.secondary) scheduleRequest();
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
            result |= PhasorLogic::readVia(phasor_mode, offset, vias[via]);
            any_hit = true;
        }
        return any_hit ? result : floating_bus;
    }

    void reset(bool cold) {
        phasor_mode = PhasorLogic::kModeMockingboard;
        ay_selected[0] = ay_selected[1] = {};
        vias.reset();
        setAyClockRate();
        for (auto &chip : chips) chip.reset();
        coupling.reset();
        ssi_primary.reset(cold);
        ssi_secondary.reset(cold);
        previous = current = {};
        requestCountdown = 0;
        samples = {};
        if (cold) {
            // The reference engine samples on the first XCK edge.
            speechClock.phase = hz - SSI263::kSampleRate;
            speechMixer.reset();
            filter.reset();
        }
    }

    DebugFormatter *debug() {
        DebugFormatter *df = new DebugFormatter();
        vias.debug(df);
        df->addLine("Phasor mode: %u", phasor_mode);
        df->addLine("SSI-263 primary: phone=%02X active=%d ready=%d samples=%u",
                    ssi_primary.phoneme(), ssi_primary.active(), ssi_primary.ready(),
                    ssi_primary.samplesRemaining());
        df->addLine("SSI-263 secondary: phone=%02X active=%d ready=%d samples=%u",
                    ssi_secondary.phoneme(), ssi_secondary.active(), ssi_secondary.ready(),
                    ssi_secondary.samplesRemaining());
        return df;
    }
};
