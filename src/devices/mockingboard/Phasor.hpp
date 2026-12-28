// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

#include "AY8910-2.hpp"
#include "MbSampleClock.hpp"
#include "PhasorConfig.hpp"
#include "PhasorLogic.hpp"
#include "Ssi263.hpp"
#include "W6522.hpp"

// Applied Engineering Phasor. Sides A and B are indexed in address order.
// Each AY8910s holds one chip on each side, with a separate address latch.
// The host adapter clocks this board once per motherboard cycle.
class Phasor {
    NClock& clock_;
    const PhasorConfig config_;
    InterruptController via_irq_;
    N6522 via_[2];
    AY8910s primary_, secondary_;
    std::unique_ptr<Ssi263> speech_[2];
    PhasorLogic::AySelection selected_[2]{};
    uint8_t mode_;
    MbSampleClock samples_;
    float dc_[2]{};

    uint8_t resetMode() const {
        return config_.mode == PhasorConfig::Mode::EchoPlus
            ? PhasorLogic::kModeEchoPlus : PhasorLogic::kModeMockingboard;
    }

    void routeSpeech() {
        for (int i = 0; i < 2; ++i) {
            const bool active = PhasorLogic::isMockingboard(mode_) &&
                                speech_[i] && speech_[i]->request();
            via_[i].set_ca1(!active);
        }
    }

    void setAyClock() {
        const uint8_t rate = PhasorLogic::isPhasorNative(mode_) ? 2 : 1;
        primary_.setClockMultiplier(rate, clock_.get_vid_cycles());
        secondary_.setClockMultiplier(rate, clock_.get_vid_cycles());
    }

    void ayBus(uint8_t side) {
        auto& via = via_[side];
        const uint8_t pa = via.get_ora() | ~via.get_ddra();
        const uint8_t pb = via.get_orb() | ~via.get_ddrb();
        const uint64_t now = clock_.get_vid_cycles();
        const auto route = PhasorLogic::decodeAyRoute(mode_, side, pb, selected_[side]);
        selected_[side] = route.next_selection;
        // PB2 reaches both chips, including the deselected one.
        primary_.setResetLine(side, route.reset, now);
        secondary_.setResetLine(side, route.reset, now);
        AyBusResult first{}, second{};
        if (!route.reset && route.drive_primary) first = primary_.busCycle(side, pa, pb, now);
        if (!route.reset && route.drive_secondary) second = secondary_.busCycle(side, pa, pb, now);
        via.set_ira(PhasorLogic::combineAyRead(first.drove_data, first.data,
                                              second.drove_data, second.data));
    }

public:
    Phasor(NClock& clock, AudioSystem* audio, uint8_t slot, PhasorConfig config)
        : clock_(clock), config_(config),
          via_{{"Phasor A", &clock, &via_irq_, slot, 0},
               {"Phasor B", &clock, &via_irq_, slot, 1}},
          primary_(nullptr, &clock, audio, AY8910s::Model::AY8913),
          secondary_(nullptr, &clock, audio, AY8910s::Model::AY8913),
          mode_(resetMode()) {
        for (int i = 0; i < 2; ++i) {
            if (i == 0 ? config.ssi_a : config.ssi_b) {
                speech_[i] = std::make_unique<Ssi263>(clock_.get_vid_cycles_per_second(),
                    OUTPUT_SAMPLE_RATE_INT, Ssi263::Timing::External);
            }
        }
    }

    void reset() {
        mode_ = resetMode();
        primary_.reset();
        secondary_.reset();
        setAyClock();
        samples_.reset();
        for (int i = 0; i < 2; ++i) {
            selected_[i] = {};
            via_[i].reset();
            via_[i].set_ca1(true);
            if (speech_[i]) speech_[i]->reset(clock_.get_vid_cycles_per_second(), OUTPUT_SAMPLE_RATE_INT);
            dc_[i] = 0;
        }
    }

    void select(uint16_t address) {
        if (config_.mode != PhasorConfig::Mode::Software) return;
        const uint8_t next = PhasorLogic::updateModeLatch(mode_, address);
        if (next == mode_) return;
        mode_ = next;
        setAyClock();
        if (!PhasorLogic::isExtended(mode_)) selected_[0] = selected_[1] = {};
        routeSpeech();
    }

    bool irq() const {
        return via_irq_.any_irq_asserted() ||
            (PhasorLogic::isPhasorNative(mode_) &&
             ((speech_[0] && speech_[0]->request()) || (speech_[1] && speech_[1]->request())));
    }

    void write(uint8_t offset, uint8_t data) {
        const auto hits = PhasorLogic::decodeViaHits(mode_, offset);
        const uint8_t reg = offset & 15;
        for (uint8_t i = 0; i < 2; ++i) {
            if (!PhasorLogic::viaHit(hits, i)) continue;
            via_[i].write(reg, data);
            if (PhasorLogic::ayControlPinsChanged(reg)) ayBus(i);
        }
        // A5 and A6 are independent of the VIA selects. An alias may write
        // a VIA and both speech sockets on the same bus cycle.
        const auto sockets = PhasorLogic::decodeSsiWrites(mode_, offset);
        if (sockets.secondary && speech_[0]) speech_[0]->write(offset & 7, data);
        if (sockets.primary && speech_[1]) speech_[1]->write(offset & 7, data);
        routeSpeech();
    }

    uint8_t read(uint8_t offset, uint8_t bus) {
        const auto hits = PhasorLogic::decodeViaHits(mode_, offset);
        if (hits.low || hits.high) {
            uint8_t value = 0;
            if (hits.low) value |= via_[0].read(offset & 15);
            if (hits.high) value |= via_[1].read(offset & 15);
            return value;
        }
        if (PhasorLogic::isPhasorNative(mode_)) {
            // Only D7 is driven. Socket A takes precedence on a dual select.
            const auto* ssi = (offset & 0x20) && speech_[0] ? speech_[0].get() :
                              (offset & 0x40) ? speech_[1].get() : nullptr;
            if (ssi) return (bus & 0x7f) | (ssi->ready() ? 0x80 : 0);
        }
        return bus;
    }

    // An unmapped VIA still counts and can interrupt in Echo+ mode. Neither
    // speech requests nor timer delivery depend on draining an audio stream.
    bool tick(std::array<float, 2>& out) {
        for (int i = 0; i < 2; ++i) {
            via_[i].incr_cycle();
            if (speech_[i]) speech_[i]->clockXck();
        }
        routeSpeech();
        if (!samples_.advance(1, clock_.get_vid_cycles_per_second(), OUTPUT_SAMPLE_RATE_INT))
            return false;

        const uint64_t now = clock_.get_vid_cycles();
        const auto first = primary_.sampleAt(now);
        const auto second = secondary_.sampleAt(now);
        for (int i = 0; i < 2; ++i) {
            // Both chips on a side feed the same jack. Echo+ fans the B
            // pair out to both outputs. A playing SSI continues independently.
            const int side = PhasorLogic::isEchoPlus(mode_) ? 1 : i;
            float speech = 0;
            if (speech_[i]) speech_[i]->run(1, &speech);
            // Six AY channels can sum to 1.5. Leave headroom for speech,
            // and AC-couple the unipolar DAC outputs (~20 Hz at 44.1 kHz).
            const float ay = first[side] + second[side];
            dc_[i] += 0.00285f * (ay - dc_[i]);
            out[i] = std::clamp(0.5f * (ay - dc_[i] + 0.85f * speech), -1.0f, 1.0f);
        }
        return true;
    }

    void debug(DebugFormatter* df) {
        df->addLine("Phasor mode %u, IRQ %u", mode_, unsigned(irq()));
        for (int i = 0; i < 2; ++i) {
            via_[i].debug(df);
            if (speech_[i]) {
                df->addLine("SSI %c R0=%02X D7=%d IRQ=%d", 'A'+i, speech_[i]->reg(0),
                            speech_[i]->ready(), speech_[i]->request());
            }
        }
    }
};
