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

#include "ViaPair.hpp"
#include "AY8910-2.hpp"
#include "CardAudio.hpp"
#include "PhasorSSI263.hpp"

// Use the same board and cycle callback with SDL playback or a headless sink.
template<class Audio>
class MockingboardCard {
    NClock &clock;
    ViaPair vias;
    AY8910 chips[2];
    Audio audio;
    SSI263 speech;
    ay::SampleClock samples, speechClock;
    uint64_t lastCycle;
    uint32_t requestCountdown = 0;
    float previous = 0, current = 0;

    void updateRequest() {
        vias[0].set_ca1(!(speech.ready() && speech.interruptsEnabled()));
        requestCountdown = speech.clocksUntilRequest();
    }

    void setRates() {
        for (auto &chip : chips)
            chip.setClockRate(clock.get_vid_cycles_per_second(), audio.rate());
    }

    // Stop exactly at each bus access. A partial sample is carried forward
    // so polling a register cannot advance speech or pitch ahead of time.
    void catchUp() {
        const auto now = clock.get_vid_cycles();
        if (now <= lastCycle) return;
        const auto hz = clock.get_vid_cycles_per_second();
        auto cycles = now - lastCycle;
        lastCycle = now;
        const auto waveform = audio.waveform();
        const auto rate = audio.rate();
        while (cycles) {
            const auto edges = static_cast<uint32_t>(std::min<uint64_t>(cycles,
                std::min(samples.untilNext(hz, rate), speechClock.untilNext(hz, SSI263::kSampleRate))));
            cycles -= edges;
            speech.clockXck(edges);
            if (speechClock.advance(edges, hz, SSI263::kSampleRate)) {
                previous = current;
                current = speech.renderSample();
            }
            if (!samples.advance(edges, hz, rate)) continue;

            const auto left = chips[0].sample(waveform);
            const auto right = chips[1].sample(waveform);
            const float voice = rate == SSI263::kSampleRate ? current :
                previous + (current - previous) * (float(speechClock.phase) / float(hz));
            audio.push(left[0] + left[1] + left[2], right[0] + right[1] + right[2],
                       std::clamp(0.85f * voice, -1.f, 1.f));
        }
        if (speech.takeCompletion() || !requestCountdown) updateRequest();
    }

public:
    template<class AudioConfig>
    MockingboardCard(NClock &clock, InterruptController &irq, uint8_t slot, AudioConfig &config)
        : clock(clock), vias(&clock, irq, slot), audio(config), lastCycle(clock.get_vid_cycles()) {
        setRates();
        speechClock.phase = clock.get_vid_cycles_per_second() - SSI263::kSampleRate;
        clock.set_cycle_handler([this]() {
            vias.tick();
            // Drive CA1 before the CPU samples IRQ, even without register traffic.
            if (requestCountdown && --requestCountdown == 0) catchUp();
        });
    }

    void write(uint32_t addr, uint8_t data) {
        catchUp();
        const auto index = (addr & 0x80) ? 0 : 1;
        auto &via = vias[index];
        const auto reg = addr & 15;
        via.write(reg, data);
        if (reg == MB_6522_ORB) {
            const auto bus = chips[index].busCycle(via.get_ora() & via.get_ddra(),
                                                   via.get_orb() & via.get_ddrb());
            via.set_ira(bus.drove_data ? bus.data : 0xff);
        }
        if (addr & 0x40) {
            speech.write(addr & 7, data);
            updateRequest();
        }
    }

    uint8_t read(uint32_t addr) {
        catchUp();
        return vias[(addr & 0x80) ? 0 : 1].read(addr & 15);
    }

    void frame(bool playing) {
        catchUp();
        if (playing) audio.flush();
    }

    void deviceChanged() {
        catchUp();
        audio.configure();
        setRates();
    }

    void reset(bool cold) {
        vias.reset();
        for (auto &chip : chips) chip.reset();
        speech.reset(cold);
        requestCountdown = 0;
        previous = current = 0;
        if (cold) speechClock.phase = clock.get_vid_cycles_per_second() - SSI263::kSampleRate;
        samples = {};
        lastCycle = clock.get_vid_cycles();
        audio.clear();
    }

    // Observe the pin without triggering bus access or advancing synthesis.
    bool ca1High() const { return vias[0].get_ca1(); }

    DebugFormatter *debug() {
        catchUp();
        auto *df = new DebugFormatter();
        vias.debug(df);
        df->addLine("====== SSI-263 (primary $Cn40) ======");
        df->addLine("R0: %02X  R1: %02X  R2: %02X  R3: %02X  A/R: %d  CA1 pin: %d",
                    speech.reg(0), speech.reg(1), speech.reg(2), speech.reg(3),
                    int(speech.ready()), int(ca1High()));
        return df;
    }
};
