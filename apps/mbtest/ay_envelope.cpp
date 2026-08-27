#include "devices/mockingboard/AY8910-2.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

uint64_t debug_level = 0;

namespace {

int failures = 0;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

uint64_t clocksToNextStep(Ay8910Envelope::State& state) {
    for (uint64_t clocks = 1; clocks <= 600000; ++clocks) {
        if (state.clock()) {
            return clocks;
        }
    }
    return 0;
}

uint64_t countSteps(Ay8910Envelope::State& state, uint64_t master_clocks) {
    uint64_t steps = 0;
    for (uint64_t i = 0; i < master_clocks; ++i) {
        if (state.clock()) {
            ++steps;
        }
    }
    return steps;
}

void testDacTable() {
    constexpr std::array<uint8_t, 32> expected = {
        0x00, 0x00, 0x03, 0x03, 0x04, 0x04, 0x06, 0x06,
        0x0a, 0x0a, 0x0f, 0x0f, 0x15, 0x15, 0x22, 0x22,
        0x28, 0x28, 0x41, 0x41, 0x5b, 0x5b, 0x72, 0x72,
        0x90, 0x90, 0xb5, 0xb5, 0xd7, 0xd7, 0xff, 0xff,
    };
    constexpr std::array<uint8_t, 16> fixed_indices = {
        0, 2, 4, 6, 8, 10, 12, 14, 17, 19, 21, 23, 25, 27, 29, 31,
    };

    expect(Ay8910Envelope::kDacLevels == expected,
           "AY DAC bytes must match Appletini YM2149.sv entries 32..63");
    for (uint8_t level = 0; level < 32; ++level) {
        const float gain = Ay8910Envelope::envelopeVolume(level);
        const float expected_gain =
            static_cast<float>(expected[level]) * 16.0f / 32768.0f;
        expect(gain == expected_gain, "32-step envelope DAC mapping");
        expect(std::isfinite(gain) && gain >= 0.0f &&
                   gain <= 255.0f * 16.0f / 32768.0f,
               "envelope DAC gain remains finite and bounded");
    }
    expect(Ay8910Envelope::envelopeVolume(31) ==
               255.0f * 16.0f / 32768.0f,
           "one full-scale AY voice uses Appletini's DAC-code << 4 PCM gain");
    expect(Ay8910Envelope::envelopeVolume(31) * 3.0f * 2.0f < 0.75f,
           "two full three-voice AY banks retain card-mix headroom");
    for (uint8_t level = 0; level < 16; ++level) {
        expect(Ay8910Envelope::fixedVolume(level) ==
                   Ay8910Envelope::envelopeVolume(fixed_indices[level]),
               "four-bit fixed volume uses RTL {level, level[3]} mapping");
    }
}

void testToneNoiseGate() {
    constexpr float volume = 0.25f;

    for (unsigned bits = 0; bits < 16; ++bits) {
        const bool tone_disabled = (bits & 0x01) != 0;
        const bool tone_output = (bits & 0x02) != 0;
        const bool noise_disabled = (bits & 0x04) != 0;
        const bool noise_output = (bits & 0x08) != 0;
        const bool expected_gate =
            (tone_disabled || tone_output) &&
            (noise_disabled || noise_output);
        const float actual = Ay8910Audio::gatedChannelOutput(
            tone_disabled, tone_output, noise_disabled, noise_output,
            volume);

        expect(actual == (expected_gate ? volume : 0.0f),
               "tone/noise mixer follows Appletini's logical AND gate");
        expect(actual >= 0.0f && actual <= volume,
               "tone and noise can never add above channel volume");
    }

    expect(Ay8910Audio::gatedChannelOutput(
               true, false, true, false, volume) == volume,
           "disabled tone and noise generators are forced open");
    expect(Ay8910Audio::gatedChannelOutput(
               false, true, false, true, volume) == volume,
           "simultaneously high tone and noise emit one channel volume");
    expect(Ay8910Audio::gatedChannelOutput(
               false, true, false, false, volume) == 0.0f,
           "an enabled-low noise gate suppresses a high tone gate");
    expect(Ay8910Audio::gatedChannelOutput(
               false, false, false, true, volume) == 0.0f,
           "an enabled-low tone gate suppresses a high noise gate");
}

std::vector<uint64_t> toneTransitionClocks(
    Ay8910ToneNoise::State& state, unsigned channel,
    uint64_t master_clocks) {
    std::vector<uint64_t> transitions;
    bool previous = state.tone_channels[channel].output;
    for (uint64_t clock = 1; clock <= master_clocks; ++clock) {
        state.clock();
        const bool current = state.tone_channels[channel].output;
        if (current != previous) {
            transitions.push_back(clock);
            previous = current;
        }
    }
    return transitions;
}

void testToneCadence() {
    constexpr std::array<uint16_t, 5> periods = {
        1, 2, 15, 17, 0x0fff,
    };

    for (uint16_t period : periods) {
        Ay8910ToneNoise::State state;
        state.reset();
        state.tone_channels[0].period = period;
        const uint64_t first = 2 + 8 * (static_cast<uint64_t>(period) - 1);
        const uint64_t spacing = 8 * static_cast<uint64_t>(period);
        const std::vector<uint64_t> transitions =
            toneTransitionClocks(state, 0, first + spacing * 2);
        expect(transitions.size() == 3 &&
                   transitions[0] == first &&
                   transitions[1] == first + spacing &&
                   transitions[2] == first + spacing * 2,
               "tone edges follow Appletini's /8 divider and period counter");
    }

    constexpr std::array<uint8_t, 8> raw_masks = {
        0x00, 0x01, 0x02, 0x04, 0x00, 0x00, 0x00, 0x00,
    };
    for (unsigned mixer_bit = 0; mixer_bit < 8; ++mixer_bit) {
        Ay8910ToneNoise::State mapped;
        mapped.reset();
        mapped.mixer_control = static_cast<uint8_t>(1u << mixer_bit);
        toneTransitionClocks(mapped, 0, 2);
        uint8_t actual_raw_mask = 0;
        uint8_t actual_final_tone_gate_mask = 0;
        for (unsigned observed = 0; observed < 3; ++observed) {
            if (mapped.tone_channels[observed].output) {
                actual_raw_mask |= static_cast<uint8_t>(1u << observed);
            }
            if (((mapped.mixer_control >> observed) & 1u) != 0 ||
                mapped.tone_channels[observed].output) {
                actual_final_tone_gate_mask |=
                    static_cast<uint8_t>(1u << observed);
            }
            expect(mapped.tone_channels[observed].counter == 0,
                   "zero-period tone counter remains cleared");
        }
        expect(actual_raw_mask == raw_masks[mixer_bit],
               "zero-period tone follows Appletini's literal one-based RTL mixer index");
        expect(actual_final_tone_gate_mask ==
                   static_cast<uint8_t>(raw_masks[mixer_bit] |
                                        ((1u << mixer_bit) & 0x07u)),
               "zero-period raw output feeds the ordinary zero-based final tone gate");
    }

    std::vector<float> audible_audio;
    AY8910s audible_zero(
        &audible_audio, nullptr, nullptr, nullptr);
    audible_zero.processRegisterChange({0.0, 0, Mixer_Control, 0x0a});
    audible_zero.processRegisterChange({0.0, 0, Ampl_A, 0x0f});
    audible_zero.generateSamples(1, 0x01);
    expect(audible_audio.size() == 2 && audible_audio[0] > 0.0f,
           "zero-period tone output reaches the final mixer without a period override");

    std::vector<float> silent_audio;
    AY8910s silent_zero(&silent_audio, nullptr, nullptr, nullptr);
    silent_zero.processRegisterChange({0.0, 0, Mixer_Control, 0x08});
    silent_zero.processRegisterChange({0.0, 0, Ampl_A, 0x0f});
    silent_zero.generateSamples(1, 0x01);
    expect(silent_audio.size() == 2 && silent_audio[0] == 0.0f,
           "zero-period enabled-low tone still closes the final mixer gate");

    constexpr uint16_t multiplier_period = 17;
    constexpr uint64_t wall_clocks =
        8 * static_cast<uint64_t>(multiplier_period) * 10;
    Ay8910ToneNoise::State normal;
    Ay8910ToneNoise::State native;
    normal.reset();
    native.reset();
    normal.tone_channels[0].period = multiplier_period;
    native.tone_channels[0].period = multiplier_period;
    const size_t normal_edges =
        toneTransitionClocks(normal, 0, wall_clocks).size();
    const size_t native_edges =
        toneTransitionClocks(native, 0, wall_clocks * 2).size();
    expect(normal_edges == 10 && native_edges == 20,
           "2x Phasor master clock produces exactly twice the tone edges");
}

void testNoiseVector() {
    struct NoiseCheckpoint {
        uint64_t clock;
        uint32_t rng;
        bool toggle;
        bool output;
    };
    constexpr std::array<NoiseCheckpoint, 7> expected = {{
        {10,  0x10000, true,  true},
        {26,  0x08000, true,  false},
        {234, 0x00004, true,  false},
        {250, 0x10002, true,  false},
        {266, 0x08001, false, false},
        {282, 0x14000, true,  true},
        {298, 0x0a000, true,  false},
    }};

    Ay8910ToneNoise::State state;
    state.reset();
    state.setNoisePeriod(1);
    size_t checkpoint = 0;
    for (uint64_t clock = 1; clock <= expected.back().clock; ++clock) {
        state.clock();
        if (clock == expected[checkpoint].clock) {
            const NoiseCheckpoint& value = expected[checkpoint];
            expect(state.noise_rng == value.rng &&
                       state.noise_toggle == value.toggle &&
                       state.noise_output == value.output,
                   "noise LFSR/output matches Appletini's fixed RTL vector");
            if (++checkpoint == expected.size()) {
                break;
            }
        }
    }

    Ay8910ToneNoise::State period_two;
    period_two.reset();
    period_two.setNoisePeriod(2);
    toneTransitionClocks(period_two, 0, 10);
    expect(period_two.noise_counter == 1 && period_two.noise_rng == 1,
           "noise period counts /16 enables before advancing the LFSR");
    period_two.resetNoiseCounter();
    expect(period_two.noise_counter == 0 && period_two.noise_rng == 1,
           "register 6 resets only the noise period counter");
}

void testGeneratorEventPriority() {
    std::vector<float> audio;

    AY8910s noise(&audio, nullptr, nullptr, nullptr);
    noise.processRegisterChange({0.0, 0, A_Tone_Low, 1});
    noise.processRegisterChange({0.0, 0, Noise_Period, 1});
    for (int clock = 1; clock <= 9; ++clock) {
        noise.processMasterClock(static_cast<double>(clock));
    }
    noise.queueRegisterChange(10.0, 0, Noise_Period, 1);
    noise.processMasterClock(10.0);
    expect(noise.chips[0].noise_counter == 0 &&
               noise.chips[0].noise_rng == 1 &&
               !noise.chips[0].noise_toggle &&
               noise.chips[0].noise_output,
           "register 6 reset suppresses a coincident pending noise enable");
    expect(!noise.chips[0].tone_channels[0].output,
           "noise reset does not suppress a coincident tone edge");

    AY8910s envelope(&audio, nullptr, nullptr, nullptr);
    envelope.processRegisterChange({0.0, 0, Envelope_Period_Low, 1});
    envelope.processRegisterChange({0.0, 0, Envelope_Shape, 0x08});
    envelope.processMasterClock(1.0);
    envelope.processMasterClock(2.0);
    envelope.queueRegisterChange(3.0, 0, Envelope_Shape, 0x0c);
    envelope.processMasterClock(3.0);
    expect(envelope.chips[0].envelope_output == 0,
           "register 13 reset suppresses a coincident pending envelope step");
    for (int clock = 4; clock <= 10; ++clock) {
        envelope.processMasterClock(static_cast<double>(clock));
    }
    expect(envelope.chips[0].envelope_output == 0,
           "envelope reset retains the shared divider phase");
    envelope.processMasterClock(11.0);
    expect(envelope.chips[0].envelope_output == 1,
           "envelope resumes on the next source-derived registered enable");

    AY8910s tone(&audio, nullptr, nullptr, nullptr);
    tone.processMasterClock(1.0);
    tone.queueRegisterChange(2.0, 0, A_Tone_Low, 1);
    tone.processMasterClock(2.0);
    expect(tone.chips[0].tone_channels[0].output,
           "timestamped tone write is visible on its first eligible master CE");
}

void testPeriodCadence() {
    constexpr std::array<uint16_t, 8> periods = {
        0, 1, 2, 15, 16, 17, 0x3000, 0xffff,
    };

    for (uint16_t period : periods) {
        Ay8910Envelope::State state;
        state.reset();
        state.envelope_period = period;
        state.writeShape(0x08);

        const uint64_t effective_period = period == 0 ? 1 : period;
        const uint64_t first_expected = 3 + 8 * (effective_period - 1);
        const uint64_t subsequent_expected = 8 * effective_period;
        expect(clocksToNextStep(state) == first_expected,
               "first envelope step follows RTL /8 divider and registered enable");
        expect(clocksToNextStep(state) == subsequent_expected,
               "subsequent envelope steps use the full 16-bit period");
    }

    Ay8910Envelope::State zero_period;
    Ay8910Envelope::State one_period;
    zero_period.reset();
    one_period.reset();
    zero_period.envelope_period = 0;
    one_period.envelope_period = 1;
    zero_period.writeShape(0x0c);
    one_period.writeShape(0x0c);
    for (int i = 0; i < 1024; ++i) {
        zero_period.clock();
        one_period.clock();
        expect(zero_period.envelope_output == one_period.envelope_output &&
                   zero_period.envelope_hold == one_period.envelope_hold &&
                   zero_period.envelope_increment == one_period.envelope_increment,
               "period zero is exactly period one");
    }
}

void testAllShapes() {
    constexpr std::array<uint64_t, 10> checkpoints = {
        0, 1, 30, 31, 32, 33, 62, 63, 64, 65,
    };
    constexpr std::array<std::array<uint8_t, 10>, 16> expected = {{
        {{31, 30, 1, 0, 0, 0, 0, 0, 0, 0}},
        {{31, 30, 1, 0, 0, 0, 0, 0, 0, 0}},
        {{31, 30, 1, 0, 0, 0, 0, 0, 0, 0}},
        {{31, 30, 1, 0, 0, 0, 0, 0, 0, 0}},
        {{0, 1, 30, 31, 0, 0, 0, 0, 0, 0}},
        {{0, 1, 30, 31, 0, 0, 0, 0, 0, 0}},
        {{0, 1, 30, 31, 0, 0, 0, 0, 0, 0}},
        {{0, 1, 30, 31, 0, 0, 0, 0, 0, 0}},
        {{31, 30, 1, 0, 31, 30, 1, 0, 31, 30}},
        {{31, 30, 1, 0, 0, 0, 0, 0, 0, 0}},
        {{31, 30, 1, 0, 0, 1, 30, 31, 31, 30}},
        {{31, 30, 1, 0, 31, 31, 31, 31, 31, 31}},
        {{0, 1, 30, 31, 0, 1, 30, 31, 0, 1}},
        {{0, 1, 30, 31, 31, 31, 31, 31, 31, 31}},
        {{0, 1, 30, 31, 31, 30, 1, 0, 0, 1}},
        {{0, 1, 30, 31, 0, 0, 0, 0, 0, 0}},
    }};

    for (uint8_t shape = 0; shape < 16; ++shape) {
        Ay8910Envelope::State state;
        state.reset();
        state.envelope_period = 1;
        state.writeShape(shape);

        size_t checkpoint = 0;
        for (uint64_t step = 0; step <= checkpoints.back(); ++step) {
            if (step == checkpoints[checkpoint]) {
                expect(state.envelope_output == expected[shape][checkpoint],
                       "shape " + std::to_string(shape) +
                           " output at step " + std::to_string(step));
                if (++checkpoint == checkpoints.size()) {
                    break;
                }
            }
            expect(clocksToNextStep(state) != 0,
                   "shape state machine continues to receive envelope enables");
            expect(state.envelope_output <= 31,
                   "all shape outputs remain five-bit bounded");
            expect(std::isfinite(Ay8910Envelope::envelopeVolume(state.envelope_output)),
                   "all shape gains remain finite");
        }
    }
}

void testClockMultiplierAndIndependence() {
    constexpr uint16_t period = 17;
    constexpr uint64_t clocks_per_step = 8 * period;

    Ay8910Envelope::State normal;
    Ay8910Envelope::State native;
    normal.reset();
    native.reset();
    normal.envelope_period = period;
    native.envelope_period = period;
    normal.writeShape(0x08);
    native.writeShape(0x08);
    expect(clocksToNextStep(normal) == clocksToNextStep(native),
           "normal and native clocks start from identical envelope state");
    expect(countSteps(normal, clocks_per_step * 10) == 10,
           "1x master clock produces expected envelope steps");
    expect(countSteps(native, clocks_per_step * 20) == 20,
           "2x Phasor clock produces twice the envelope steps per wall-time window");

    Ay8910Envelope::State held;
    Ay8910Envelope::State running;
    held.reset();
    running.reset();
    held.envelope_period = 1;
    running.envelope_period = 2;
    held.writeShape(0x09);
    running.writeShape(0x0c);
    countSteps(held, 2048);
    const uint64_t running_steps = countSteps(running, 2048);
    expect(held.envelope_hold && held.envelope_output == 0,
           "held chip reaches its terminal level");
    expect(running_steps > 32 && !running.envelope_hold,
           "a held peer cannot stop the other chip's envelope");
}

void testResetState() {
    Ay8910Envelope::State state;
    state.reset();
    state.envelope_period = 2;
    state.writeShape(0x0e);
    countSteps(state, 1000);
    state.reset();

    expect(state.envelope_period == 0 && state.envelope_shape == 0,
           "reset clears envelope registers");
    expect(state.envelope_counter == 0 && state.envelope_output == 31,
           "reset restores RTL counter and decay start level");
    expect(!state.envelope_hold && !state.envelope_increment,
           "reset restores RTL hold and direction state");
    expect(clocksToNextStep(state) == 3,
           "reset clears divider and registered enable state");
}

void testAyResetIntegration() {
    std::vector<float> audio;
    AY8910s ay(&audio, nullptr, nullptr, nullptr);

    ay.processRegisterChange({0.0, 0, A_Tone_Low, 0x34});
    ay.processRegisterChange({0.0, 0, A_Tone_High, 0x02});
    ay.processRegisterChange({0.0, 0, Noise_Period, 7});
    ay.processRegisterChange({0.0, 0, Ampl_A, 0x10});
    ay.processRegisterChange({0.0, 0, Envelope_Period_Low, 3});
    ay.processRegisterChange({0.0, 0, Envelope_Shape, 0x0e});
    ay.queueRegisterChange(0.0, 1, A_Tone_Low, 0x55);
    ay.reset();

    for (int chip = 0; chip < 2; ++chip) {
        for (int reg = 0; reg < AY_8913_REGISTER_COUNT; ++reg) {
            expect(ay.chips[chip].registers[reg] == 0,
                   "machine reset clears playback registers");
            expect(ay.chips[chip].live_registers[reg] == 0,
                   "machine reset clears CPU-visible registers");
        }
        for (const auto& tone : ay.chips[chip].tone_channels) {
            expect(tone.period == 0 && tone.counter == 0 && !tone.output &&
                       tone.volume == 0.0f && !tone.use_envelope,
                   "machine reset clears tone oscillator state");
        }
        expect(ay.chips[chip].noise_period == 1 &&
                   ay.chips[chip].noise_counter == 0 &&
                   ay.chips[chip].noise_rng == 1 &&
                   !ay.chips[chip].noise_toggle &&
                   ay.chips[chip].noise_output,
               "machine reset clears noise counter and LFSR state");
        expect(ay.chips[chip].envelope_period == 0 &&
                   ay.chips[chip].envelope_shape == 0 &&
                   ay.chips[chip].envelope_counter == 0 &&
                   ay.chips[chip].envelope_output == 31 &&
                   !ay.chips[chip].envelope_hold &&
                   !ay.chips[chip].envelope_increment,
               "machine reset clears envelope divider and FSM state");
    }
    ay.generateSamples(2);
    expect(ay.chips[1].registers[A_Tone_Low] == 0,
           "machine reset discards stale pending register writes");

    ay.processRegisterChange({0.0, 0, A_Tone_Low, 1});
    ay.processRegisterChange({0.0, 0, Noise_Period, 1});
    ay.processRegisterChange({0.0, 0, Envelope_Period_Low, 1});
    ay.processRegisterChange({0.0, 0, Envelope_Shape, 0x0c});
    ay.processRegisterChange({0.0, 1, A_Tone_Low, 1});
    ay.processRegisterChange({0.0, 1, Noise_Period, 1});

    ay.busCycle(0, 0, 0, 1.0);
    expect(ay.read_register(0, A_Tone_Low) == 0,
           "PB2 assertion immediately clears CPU-visible registers");
    ay.processMasterClock(1.0);

    for (int clock = 2; clock <= 66; ++clock) {
        // Repeated bus activity while PB2 remains low must not turn the held
        // level into a series of reset pulses.
        if (clock == 20) {
            ay.busCycle(0, 0, 0, static_cast<double>(clock));
        }
        ay.processMasterClock(static_cast<double>(clock));
    }

    expect(ay.chips[0].registers[A_Tone_Low] == 0 &&
               ay.chips[0].tone_channels[0].period == 0 &&
               !ay.chips[0].tone_channels[0].output &&
               ay.chips[0].noise_rng == 1 &&
               ay.chips[0].noise_counter == 0 &&
               ay.chips[0].envelope_output == 31 &&
               ay.chips[0].envelope_counter == 0,
           "PB2 held low continuously holds divider, tone, noise, and envelope in reset");
    expect(ay.chips[1].noise_rng != 1,
           "one AY reset line does not freeze the peer chip");

    // Release RESET and program period 1 at that timestamp. The release CE is
    // the first /8 divider clock; the tone transition occurs exactly one CE
    // later from reset phase, regardless of how long RESET was held.
    ay.busCycle(0, 0, 0x04, 67.0);
    ay.queueRegisterChange(67.0, 0, A_Tone_Low, 1);
    expect(ay.read_register(0, A_Tone_Low) == 1,
           "write after PB2 release is immediately CPU-visible");
    ay.processMasterClock(67.0);
    expect(!ay.chips[0].tone_channels[0].output,
           "RESET release begins from the cleared divider phase");
    ay.processMasterClock(68.0);
    expect(ay.chips[0].tone_channels[0].output,
           "held RESET releases to Appletini's first period-one tone edge");
}

} // namespace

int main() {
    testDacTable();
    testToneNoiseGate();
    testToneCadence();
    testNoiseVector();
    testGeneratorEventPriority();
    testPeriodCadence();
    testAllShapes();
    testClockMultiplierAndIndependence();
    testResetState();
    testAyResetIntegration();

    if (failures != 0) {
        std::cerr << failures << " AY envelope regression(s) failed\n";
        return 1;
    }
    std::cout << "AY envelope RTL vectors passed\n";
    return 0;
}
