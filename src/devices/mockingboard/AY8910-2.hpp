#pragma once

#include <array>
#include <cstdint>
#include "AyPhase.hpp"

// One AY-3-8913. The board advances audio to the bus timestamp before
// changing a register, so reads and synthesis use the same register file.
class AY8910 {
public:
    struct BusResult {
        bool drove_data = false;
        uint8_t data = 0;
    };

    void setClockRate(uint64_t master, uint32_t rate) {
        for (auto &osc : tones) osc.setClockRate(master, rate);
        noise.setClockRate(master, rate);
        envelope.setClockRate(master, rate);
    }

    void reset() {
        held = false;
        address = 0xff;
        regs.fill(0);
        for (auto &osc : tones) {
            osc.resetPhase();
            osc.setPeriod(0);
        }
        noise.resetPhase();
        noise.setPeriod(1);
        envelope.resetPhase();
        envelope.setEnvelopePeriod(0);
        level = 0;
        rising = false;
        stopped = false;
    }

    void setResetLine(bool asserted) {
        if (asserted && !held) reset();
        held = asserted;
    }

    BusResult busCycle(uint8_t pa, uint8_t pb) {
        setResetLine(!(pb & 4));
        if (held) return {};
        switch (pb & 3) {
            case 3: address = pa; break;
            case 2: if (address < regs.size()) write(pa); break;
            case 1:
                if (address < regs.size()) return {true, regs[address]};
                // The 8913 has no I/O ports. R14/R15 read back the latched address.
                if (address == 14 || address == 15) return {true, address};
                break;
        }
        return {};
    }

    std::array<float, 3> sample(ay::Waveform waveform) {
        std::array<float, 3> out{};
        if (held) return out;
        const bool noiseHigh = noise.step();
        for (uint32_t steps = envelope.step(); steps; --steps) stepEnvelope();
        for (unsigned i = 0; i < 3; ++i) {
            const float tone = tones[i].step(waveform);
            const bool toneOff = regs[7] & (1 << i);
            const bool noiseOff = regs[7] & (8 << i);
            if (noiseHigh || noiseOff) {
                const uint8_t volume = regs[8 + i];
                out[i] = (toneOff ? 1.0f : tone) * levels[(volume & 16) ? level : (volume & 15)];
            }
        }
        return out;
    }

private:
    void write(uint8_t value) {
        value &= registerMasks[address];
        regs[address] = value;
        if (address < 6) {
            const unsigned i = address / 2;
            tones[i].setPeriod(regs[2*i] | ((regs[2*i+1] & 15) << 8));
        } else if (address == 6) {
            noise.setPeriod(value & 31);
        } else if (address == 11 || address == 12) {
            envelope.setEnvelopePeriod(regs[11] | (regs[12] << 8));
        } else if (address == 13) {
            envelope.resetPhase();
            rising = value & 4;
            level = rising ? 0 : 15;
            stopped = false;
        }
    }

    void stepEnvelope() {
        if (stopped) return;
        if (rising ? level < 15 : level > 0) {
            level += rising ? 1 : -1;
            return;
        }
        const uint8_t shape = regs[13];
        if (!(shape & 8)) {
            level = 0;
            stopped = true;
        } else if (shape & 1) {
            if (shape & 2) level = 15 - level;
            stopped = true;
        } else if (shape & 2) {
            rising = !rising;
        } else {
            level = rising ? 0 : 15;
        }
    }

    static constexpr std::array<uint8_t, 14> registerMasks{
        0xff, 0x0f, 0xff, 0x0f, 0xff, 0x0f, 0x1f, 0x3f,
        0x1f, 0x1f, 0x1f, 0xff, 0xff, 0x0f
    };
    std::array<uint8_t, registerMasks.size()> regs{};
    uint8_t address = 0xff;
    bool held = false;
    ay::ToneOscillator tones[3];
    ay::NoiseOscillator noise;
    ay::EnvelopeGenerator envelope;
    uint8_t level = 0;
    bool rising = false;
    bool stopped = false;

    // Mockingboard DAC scale, one voice peaks at 0.25.
    static constexpr float levels[16] = {
        0x0000 / 65535.0f * 0.25f, 0x0385 / 65535.0f * 0.25f, 0x053D / 65535.0f * 0.25f, 0x0770 / 65535.0f * 0.25f,
        0x0AD7 / 65535.0f * 0.25f, 0x0FD5 / 65535.0f * 0.25f, 0x15B0 / 65535.0f * 0.25f, 0x230C / 65535.0f * 0.25f,
        0x2B4C / 65535.0f * 0.25f, 0x43C1 / 65535.0f * 0.25f, 0x5A4B / 65535.0f * 0.25f, 0x732F / 65535.0f * 0.25f,
        0x9204 / 65535.0f * 0.25f, 0xAFF1 / 65535.0f * 0.25f, 0xD921 / 65535.0f * 0.25f, 0xFFFF / 65535.0f * 0.25f
    };
};
