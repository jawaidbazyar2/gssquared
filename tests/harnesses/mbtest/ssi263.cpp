#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <utility>
#include <vector>

#include "devices/mockingboard/PhasorSSI263.hpp"
#include "devices/mockingboard/W6522.hpp"

uint64_t debug_level = 0;

namespace {

constexpr std::array<uint64_t, 64> kExpectedNativeRows = {
    0x00000000C00A9070ULL, 0x0000C000E00EE120ULL,
    0x0000A000D00EE150ULL, 0x0000B000E00ED110ULL,
    0x00006000B00EC120ULL, 0x0000C000E00EE130ULL,
    0x00009000F00EF110ULL, 0x00008000C00EA150ULL,
    0x00008000B00EB160ULL, 0x00008000A00E9160ULL,
    0x00008000B00E8190ULL, 0x00008000B00E91A0ULL,
    0x00006000B00E91D0ULL, 0x00006000B00E71F0ULL,
    0x00006000B00E31F0ULL, 0x00007000B00E41F0ULL,
    0x00006000A00E21D0ULL, 0x00008000B00E1170ULL,
    0x00009000B00E1150ULL, 0x00008000A00E2180ULL,
    0x0000A000A00E6130ULL, 0x00009000A00E4140ULL,
    0x0000A000800E1130ULL, 0x0000A000700E0110ULL,
    0x0000A000B00E4180ULL, 0x00008000B00E31A0ULL,
    0x00006000B00E31C0ULL, 0x00007000B00E51C0ULL,
    0x00008000300E4160ULL, 0x00008000100E1130ULL,
    0x00008000400E3120ULL, 0x00006000900E6170ULL,
    0x00007000E00E3130ULL, 0x0000F000F00E5110ULL,
    0x00009000E00E1150ULL, 0x00008000900E0130ULL,
    0x00008000C00C3110ULL, 0x00008000E00C9110ULL,
    0x0000A000800EA130ULL, 0x00F00000800C2041ULL,
    0x00F00000E0049041ULL, 0x00400000800CA031ULL,
    0x00006000C00A9170ULL, 0x0000F000C0089170ULL,
    0x00800000C00A9071ULL, 0x00800000C0089071ULL,
    0x00004000C03A9170ULL, 0x00F02000D0062030ULL,
    0x00F00000C0067001ULL, 0x00F02000E00EB020ULL,
    0x00900000E00EB021ULL, 0x00806000900E3020ULL,
    0x00800000900E3021ULL, 0x00402000E0067030ULL,
    0x00600000A0068051ULL, 0x0000F000903E3100ULL,
    0x0000F000D03E8100ULL, 0x00008000E03EC120ULL,
    0x00008000A00E9170ULL, 0x00006000900E8120ULL,
    0x0000A000900E7110ULL, 0x0000A000A00E9100ULL,
    0x00007000A00E7160ULL, 0x0000F000E00E1110ULL,
};

int16_t pcm16(float sample) {
    return static_cast<int16_t>(sample * 32768.0f);
}

void clockTicks(SSI263 &speech, uint64_t ticks) {
    for (uint64_t tick = 0; tick < ticks; ++tick) {
        speech.clockXck();
    }
}

// Captured from the F1.3.11 bus wrapper at d225b75. Both voices use the
// 48 kHz sample after a coincident effective XCK. Hash signed PCM16 in
// little-endian order for identical fixtures on every host.
bool checkNativePcm(uint8_t phone, uint32_t expected_hash) {
    SSI263 speech;
    speech.write(0, 0xC0 | phone);
    speech.write(1, 0x58);
    speech.write(2, 0xF0);
    speech.write(4, 231);
    speech.write(3, 0x0F);
    constexpr uint32_t effective_hz = 1020484;
    uint32_t phase = 0;
    uint32_t samples = 0;
    uint32_t hash = 2166136261u;
    for (int tick = 0; tick < 32000; ++tick) {
        speech.clockXck();
        phase += SSI263::kSampleRate;
        if (phase < effective_hz) continue;
        phase -= effective_hz;
        const uint16_t pcm = static_cast<uint16_t>(pcm16(speech.renderSample()));
        hash = (hash ^ (pcm & 255)) * 16777619u;
        hash = (hash ^ (pcm >> 8)) * 16777619u;
        ++samples;
    }
    if (samples == 1505 && hash == expected_hash) return true;
    std::fprintf(stderr, "SSI-263 F1.3.11 phone %02X: %u samples, FNV-1a %08X, expected %08X\n",
                 phone, samples, hash, expected_hash);
    return false;
}

bool hasAudibleSamples(const std::vector<float> &samples) {
    return std::any_of(samples.begin(), samples.end(), [](float sample) {
        return std::fabs(sample) > 0.00001f;
    });
}

bool allSamplesInRange(const std::vector<float> &samples) {
    return std::all_of(samples.begin(), samples.end(), [](float sample) {
        return std::isfinite(sample) && sample >= -1.0f && sample <= 1.0f;
    });
}

float sampleEnergy(const std::vector<float> &samples) {
    float energy = 0.0f;
    for (float sample : samples) {
        energy += std::fabs(sample);
    }
    return energy;
}

float peakSample(const std::vector<float> &samples) {
    float peak = 0.0f;
    for (float sample : samples) {
        peak = std::max(peak, std::fabs(sample));
    }
    return peak;
}

float waveformDifference(const std::vector<float> &a,
                         const std::vector<float> &b) {
    const size_t count = std::min(a.size(), b.size());
    double difference = 0.0;
    for (size_t i = 0; i < count; ++i) {
        difference += std::fabs(static_cast<double>(a[i]) - b[i]);
    }
    return static_cast<float>(difference);
}

void configureSpeech(SSI263 &speech, uint8_t duration_phone, uint8_t inflection,
                     uint8_t rate_inflection, uint8_t control,
                     uint8_t filter = 0xE8) {
    speech.write(3, 0x80);
    speech.write(0, duration_phone);
    speech.write(1, inflection);
    speech.write(2, rate_inflection);
    speech.write(3, control);
    speech.write(4, filter);
}

// Compare the production batch path with the original edge-by-edge model.
// Uneven reads split the scanner, pitch divider and output filter at different
// points. Subsequent phones expose any latent phase errors after silence.
bool checkBatchedSpeech() {
    SSI263 reference, batched;
    uint32_t hash = 2166136261u;
    auto compare = [&](uint32_t edges) {
        clockTicks(reference, edges);
        batched.clockXck(edges);
        const float sampleValue = reference.renderSample();
        const uint16_t pcm = static_cast<uint16_t>(pcm16(sampleValue));
        hash = (hash ^ (pcm & 255)) * 16777619u;
        hash = (hash ^ (pcm >> 8)) * 16777619u;
        return sampleValue == batched.renderSample() &&
               reference.activePitchHz() == batched.activePitchHz() &&
               reference.samplesRemaining() == batched.samplesRemaining() &&
               reference.ready() == batched.ready() &&
               reference.clocksUntilRequest() == batched.clocksUntilRequest() &&
               reference.takeCompletion() == batched.takeCompletion();
    };
    if (!compare(1) || !compare(1020484 + 37)) return false;
    constexpr uint8_t filters[] = {229, 254, 0, 243, 255, 128, 233, 239};
    uint32_t rng = 13;
    for (unsigned phone = 0; phone < 64; ++phone) {
        for (auto *chip : {&reference, &batched}) {
            configureSpeech(*chip, ((phone % 3 + 1) << 6) | phone, phone * 7,
                            0xf0 | (phone & 15), 0x0f, filters[(phone + phone / 8) % 8]);
        }
        for (unsigned sample = 0; sample < 1024; ++sample) {
            rng = rng * 1664525u + 1013904223u;
            if (sample == 300 || sample == 600) {
                const unsigned reg = sample == 300 ? 2 : 1;
                reference.write(reg, rng >> 24);
                batched.write(reg, rng >> 24);
            }
            if (!compare(1 + (rng >> 27))) {
                std::fprintf(stderr, "SSI batch mismatch at phone %u sample %u\n", phone, sample);
                return false;
            }
        }
        if (phone % 8 == 7) {
            reference.reset(false);
            batched.reset(false);
            // Let retained parameter setup finish, then cross many silent
            // pitch and filter transitions before programming the next phone.
            if (!compare(257) || !compare(16385)) return false;
        }
    }
    // Captured from the original per-plate model before table optimization.
    if (hash != 0x858AB97Fu) {
        std::fprintf(stderr, "SSI-263 all-phone PCM mismatch: %08X\n", hash);
        return false;
    }
    return true;
}

void advanceXckForSamples(SSI263 &speech, uint32_t sample_count,
                          uint64_t &xck_phase) {
    xck_phase += static_cast<uint64_t>(sample_count) * SSI263::kXckRate;
    const uint64_t ticks = xck_phase / SSI263::kSampleRate;
    xck_phase %= SSI263::kSampleRate;
    for (uint64_t tick = 0; tick < ticks; ++tick) {
        speech.clockXck();
    }
}

void mixClocked(SSI263 &speech, std::vector<float> &audio,
                uint32_t sample_count, uint64_t &xck_phase) {
    const size_t required = static_cast<size_t>(sample_count) * 2;
    if (audio.size() < required) {
        audio.resize(required, 0.0f);
    }

    std::vector<float> part(2, 0.0f);
    for (uint32_t rendered = 0; rendered < sample_count; ++rendered) {
        part[0] = part[1] = 0.0f;
        speech.mixSamples(part, 1);
        const size_t destination = static_cast<size_t>(rendered) * 2;
        audio[destination] = std::clamp(audio[destination] + part[0],
                                         -1.0f, 1.0f);
        audio[destination + 1] = std::clamp(
            audio[destination + 1] + part[1], -1.0f, 1.0f);
        advanceXckForSamples(speech, 1, xck_phase);
    }
}

void mixClocked(SSI263 &speech, std::vector<float> &audio,
                uint32_t sample_count) {
    uint64_t xck_phase = 0;
    mixClocked(speech, audio, sample_count, xck_phase);
}

bool finishPhoneme(SSI263 &speech, N6522 *completion_via = nullptr) {
    std::vector<float> audio(256 * 2, 0.0f);
    uint32_t generated = 0;
    uint64_t xck_phase = 0;
    while (!speech.ready() && generated < SSI263::kSampleRate * 2) {
        std::fill(audio.begin(), audio.end(), 0.0f);
        mixClocked(speech, audio, 256, xck_phase);
        generated += 256;
        if (speech.takeCompletion() && speech.interruptsEnabled() && completion_via) {
            completion_via->signal_ca1_falling_edge();
        }
    }
    return speech.ready();
}

} // namespace

int main() {
    if (!checkBatchedSpeech()) return 1;
    if (!checkNativePcm(0x31, 0x18F3E59Du) ||
        !checkNativePcm(0x30, 0xE894EE60u)) {
        return 1;
    }
    SSI263 speech;

    if (speech.active() || speech.ready() || speech.read(0) != 0x00) {
        std::fprintf(stderr, "SSI-263 reset state is incorrect\n");
        return 1;
    }

    // Use the same staged-start sequence as the Appletini showcase software.
    configureSpeech(speech, 0xC1, 0x40, 0xA8, 0x5A);

    if (!speech.active() || speech.ready() || speech.phoneme() != 0x01 ||
        !speech.interruptsEnabled()) {
        std::fprintf(stderr, "SSI-263 did not start the staged phoneme\n");
        return 1;
    }

    std::vector<float> audio(2048 * 2, 0.0f);
    uint64_t main_xck_phase = 0;
    mixClocked(speech, audio, 2048, main_xck_phase);
    if (!hasAudibleSamples(audio) || !allSamplesInRange(audio)) {
        std::fprintf(stderr,
            "SSI-263 did not produce valid audible samples (energy=%g peak=%g)\n",
            sampleEnergy(audio), peakSample(audio));
        return 1;
    }

    unsigned generated = 2048;
    while (!speech.ready() && generated < SSI263::kSampleRate) {
        std::fill(audio.begin(), audio.end(), 0.0f);
        mixClocked(speech, audio, 2048, main_xck_phase);
        generated += 2048;
    }
    if (!speech.ready() || !speech.active() || speech.read(0) != 0x80) {
        std::fprintf(stderr, "SSI-263 did not assert D7 after completion\n");
        return 1;
    }

    // Writing a new duration/phoneme clears ready and starts immediately when
    // the control bit is low.
    speech.write(0, 0xF0); // S
    if (!speech.active() || speech.ready() || speech.read(0) != 0x00 ||
        speech.phoneme() != 0x30) {
        std::fprintf(stderr, "SSI-263 immediate start/ready clear failed\n");
        return 1;
    }

    std::fill(audio.begin(), audio.end(), 0.0f);
    mixClocked(speech, audio, 2048);
    if (!hasAudibleSamples(audio) || !allSamplesInRange(audio)) {
        std::fprintf(stderr, "SSI-263 fricative synthesis failed\n");
        return 1;
    }

    // CTL masks the source drive but preserves the analog reconstruction
    // register until the next effective XCK. A hardware reset clears it.
    const float held = speech.renderSample();
    speech.write(3, 0xDA);
    if (speech.renderSample() != held || speech.ready()) {
        std::fprintf(stderr, "SSI-263 CTL changed held output between XCK edges\n");
        return 1;
    }
    speech.reset(false);
    if (speech.active() || speech.ready() || speech.renderSample() != 0.0f) {
        std::fprintf(stderr, "SSI-263AP warm reset did not clear the datapath\n");
        return 1;
    }

    // Mockingboard write decode is A6 plus A2..A0. It must cover the entire
    // $40-$7F region, not just the five canonical register spellings.
    for (unsigned offset = 0; offset <= 0xFF; ++offset) {
        const bool expected = offset >= 0x40 && offset <= 0x7F;
        if (SSI263::isMockingboardWriteOffset(static_cast<uint8_t>(offset)) != expected) {
            std::fprintf(stderr, "SSI-263 Mockingboard decode failed at $%02X\n", offset);
            return 1;
        }
        if (expected && SSI263::registerForOffset(static_cast<uint8_t>(offset)) !=
                            (offset & 0x07)) {
            std::fprintf(stderr, "SSI-263 register alias failed at $%02X\n", offset);
            return 1;
        }
    }

    // The native SSI table is data, not a lossy inverse SC-01 phone map.
    for (size_t phone = 0; phone < kExpectedNativeRows.size(); ++phone) {
        if (SSI263::nativeParameterRow(static_cast<uint8_t>(phone)) !=
            kExpectedNativeRows[phone]) {
            std::fprintf(stderr,
                "SSI-263 native parameter row mismatch at $%02zX\n", phone);
            return 1;
        }
    }

    // Every public response mode and RATE value uses exact effective-XCK
    // counts. D7 is a request boundary: ACK clears it without stopping or
    // restarting the phone, and the next full interval asserts it again.
    for (uint8_t mode = 1; mode <= 3; ++mode) {
        for (uint8_t rate = 0; rate <= 15; ++rate) {
            SSI263 timed;
            timed.write(3, 0x80);
            timed.write(0, static_cast<uint8_t>((mode << 6) | 0x0B));
            timed.write(2, static_cast<uint8_t>(rate << 4));
            timed.write(3, 0x0F);

            const uint64_t frame_ticks = 4096ULL * (16U - rate);
            const uint64_t expected = mode == 1 ? frame_ticks :
                static_cast<uint64_t>(4U - mode) * frame_ticks;
            if (timed.clocksUntilRequest() != expected) {
                std::fprintf(stderr, "wrong SSI deadline for mode %u rate %u\n", mode, rate);
                return 1;
            }
            timed.clockXck(expected - 1);
            if (timed.ready() || timed.clocksUntilRequest() != 1) {
                std::fprintf(stderr,
                    "SSI-263 D7 was early (DR=%u RATE=%u)\n", mode, rate);
                return 1;
            }
            timed.clockXck();
            if (!timed.ready() || !timed.active() ||
                !timed.takeCompletion() || timed.takeCompletion()) {
                std::fprintf(stderr,
                    "SSI-263 D7 boundary failed (DR=%u RATE=%u)\n", mode, rate);
                return 1;
            }

            timed.write(1, 0x40);
            if (timed.ready() || !timed.active()) {
                std::fprintf(stderr,
                    "SSI-263 ACK restarted/stopped the phone (DR=%u RATE=%u)\n",
                    mode, rate);
                return 1;
            }
            if (timed.clocksUntilRequest() != expected) {
                std::fprintf(stderr, "wrong SSI deadline for mode %u rate %u\n", mode, rate);
                return 1;
            }
            timed.clockXck(expected - 1);
            if (timed.ready() || timed.clocksUntilRequest() != 1) {
                std::fprintf(stderr,
                    "SSI-263 repeating D7 was early (DR=%u RATE=%u)\n",
                    mode, rate);
                return 1;
            }
            timed.clockXck();
            if (!timed.ready() || !timed.takeCompletion()) {
                std::fprintf(stderr,
                    "SSI-263 phone did not repeat (DR=%u RATE=%u)\n",
                    mode, rate);
                return 1;
            }
        }
    }

    // DR=00 masks the external request while retaining the prior response
    // function. D7 still records the retained mode-3 duration boundary.
    for (uint8_t rate = 0; rate <= 15; ++rate) {
        SSI263 disabled;
        configureSpeech(disabled, 0xCB, 0x40,
                        static_cast<uint8_t>(rate << 4), 0x0F);
        disabled.write(3, 0x80);
        disabled.write(0, 0x0B);
        disabled.write(3, 0x0F);
        const uint64_t expected = 4ULL * 4096ULL * (16U - rate);
        clockTicks(disabled, expected - 1);
        if (disabled.ready()) {
            std::fprintf(stderr, "SSI-263 DR00 D7 was early at RATE=%u\n", rate);
            return 1;
        }
        disabled.clockXck();
        if (!disabled.ready() || disabled.interruptsEnabled() ||
            !disabled.takeCompletion()) {
            std::fprintf(stderr,
                "SSI-263 DR00 retained response failed at RATE=%u\n", rate);
            return 1;
        }
    }

    // Phasor Rev E PAL-01: change the phone about 100 ms into a masked
    // mode-2 response. The first D7 still arrives at the original boundary.
    SSI263 overlap;
    configureSpeech(overlap, 0x80, 0x40, 0x80, 0x0F);
    configureSpeech(overlap, 0, 0x40, 0x80, 0x0F);
    constexpr unsigned frame = 4096 * 8;
    constexpr unsigned elapsed = 102048;
    overlap.clockXck(elapsed);
    overlap.write(0, 0x05);
    if (overlap.reg(0) != 5 || overlap.clocksUntilRequest() != 4 * frame - elapsed) {
        std::fprintf(stderr, "SSI-263 overlapping R0 restarted the response divider\n");
        return 1;
    }
    overlap.clockXck(4 * frame - elapsed - 1);
    if (overlap.ready()) {
        std::fprintf(stderr, "SSI-263 overlapping R0 raised D7 early\n");
        return 1;
    }
    overlap.clockXck();
    if (!overlap.ready() || overlap.interruptsEnabled()) {
        std::fprintf(stderr, "SSI-263 overlapping R0 missed masked D7 boundary\n");
        return 1;
    }
    // Once D7 is high, a delayed R0 ACK starts a full new interval.
    overlap.clockXck(1234);
    overlap.write(0, 0xc0);
    if (overlap.ready() || overlap.clocksUntilRequest() != frame) {
        std::fprintf(stderr, "SSI-263 R0 after completion did not restart timing\n");
        return 1;
    }

    // A pending D7 is level state. Repeated boundaries do not manufacture
    // another completion edge, and an ACK coincident with a boundary wins.
    SSI263 edge_speech;
    configureSpeech(edge_speech, 0xCB, 0x40, 0xF0, 0x0F);
    constexpr uint64_t fastest_phone_ticks = 4096;
    clockTicks(edge_speech, fastest_phone_ticks);
    if (!edge_speech.takeCompletion()) {
        std::fprintf(stderr, "SSI-263 first completion edge was missing\n");
        return 1;
    }
    clockTicks(edge_speech, fastest_phone_ticks);
    if (!edge_speech.ready() || edge_speech.takeCompletion()) {
        std::fprintf(stderr, "SSI-263 duplicated a pending D7 edge\n");
        return 1;
    }
    edge_speech.write(1, 0x40);
    clockTicks(edge_speech, fastest_phone_ticks - 1);
    edge_speech.write(2, 0xF0);
    edge_speech.clockXck();
    if (edge_speech.ready() || edge_speech.takeCompletion()) {
        std::fprintf(stderr, "SSI-263 coincident ACK did not win\n");
        return 1;
    }
    clockTicks(edge_speech, fastest_phone_ticks);
    if (!edge_speech.ready() || !edge_speech.takeCompletion()) {
        std::fprintf(stderr, "SSI-263 response did not recover after ACK\n");
        return 1;
    }

    // RATE becomes live only when the current 1/16-frame slot reloads.
    SSI263 live_rate;
    configureSpeech(live_rate, 0x4B, 0x40, 0xF0, 0x0F);
    clockTicks(live_rate, 128);
    live_rate.write(2, 0xE0);
    constexpr uint64_t changed_rate_boundary = 256 + 15 * 512;
    clockTicks(live_rate, changed_rate_boundary - 128 - 1);
    if (live_rate.ready()) {
        std::fprintf(stderr, "SSI-263 live RATE rewrote the active slot\n");
        return 1;
    }
    live_rate.clockXck();
    if (!live_rate.ready()) {
        std::fprintf(stderr, "SSI-263 live RATE missed the next slot reload\n");
        return 1;
    }

    // A CTL stop masks the phone (its timing runs on, as in Appletini, but
    // raises no request) and retains registers. Waiting while stopped cannot
    // shorten the first response after CTL falls again: that restarts the
    // phone with a full interval.
    SSI263 stopped;
    configureSpeech(stopped, 0xCB, 0x55, 0xF3, 0x0F, 0xE7);
    clockTicks(stopped, 1000);
    stopped.write(3, 0x80);
    clockTicks(stopped, 9000);
    if (!stopped.active() || stopped.ready() ||
        std::fabs(stopped.pitchHz() - SSI263::kXckRate / (8.0f * (4096 - 683))) > 0.001f) {
        std::fprintf(stderr, "SSI-263 CTL power-down did not retain registers\n");
        return 1;
    }
    stopped.write(3, 0x0F);
    clockTicks(stopped, fastest_phone_ticks - 1);
    if (stopped.ready()) {
        std::fprintf(stderr, "SSI-263 stopped phase leaked into restart\n");
        return 1;
    }
    stopped.clockXck();
    if (!stopped.ready()) {
        std::fprintf(stderr, "SSI-263 restart did not get a full interval\n");
        return 1;
    }

    // RATEINF[7:4] controls playback rate while the low nibble participates in
    // pitch. Keep the low nibble fixed and require a higher RATE to finish
    // sooner without changing the target pitch.
    SSI263 rate_slow;
    SSI263 rate_fast;
    configureSpeech(rate_slow, 0x81, 0x40, 0x08, 0x5A);
    configureSpeech(rate_fast, 0x81, 0x40, 0xF8, 0x5A);
    if (rate_fast.samplesTotal() >= rate_slow.samplesTotal() ||
        std::fabs(rate_fast.pitchHz() - rate_slow.pitchHz()) > 0.001f) {
        std::fprintf(stderr, "SSI-263 RATE high-nibble control is incorrect\n");
        return 1;
    }

    // With the high nibble held constant, RATEINF bit 3 changes the top bit of
    // the 12-bit inflection word. It must change pitch but not duration.
    SSI263 pitch_low;
    SSI263 pitch_high;
    configureSpeech(pitch_low, 0x81, 0x40, 0xA0, 0x5A);
    configureSpeech(pitch_high, 0x81, 0x40, 0xA8, 0x5A);
    if (pitch_low.samplesTotal() != pitch_high.samplesTotal() ||
        pitch_high.pitchHz() <= pitch_low.pitchHz() * 1.5f) {
        std::fprintf(stderr, "SSI-263 12-bit inflection composition is incorrect\n");
        return 1;
    }

    // CTL gating and the amplitude control determine whether the divider
    // reaches the voiced output. Its programmed pitch uses a full toggle pair.
    for (uint16_t inflection : {0x000, 0x293, 0x800, 0x9FA, 0xFFF}) {
        SSI263 probe;
        probe.write(1, (inflection >> 3) & 255);
        probe.write(2, ((inflection >> 8) & 8) | (inflection & 7));
        const float expected = SSI263::kXckRate / (8.0f * (4096 - inflection));
        if (std::fabs(probe.pitchHz() - expected) > 0.001f) {
            std::fprintf(stderr, "SSI-263 native pitch divider mismatch at %d\n", inflection);
            return 1;
        }
    }

    // The first transitioned start seeds the otherwise uninitialized counter.
    // Later starts retain its transitioned field across both phones and a warm
    // reset; only a cold reset permits another first-start seed.
    SSI263 transition;
    configureSpeech(transition, 0xC1, 0x50, 0x08, 0x5F);
    if (std::fabs(transition.activePitchHz() - transition.pitchHz()) > 0.001f) {
        std::fprintf(stderr, "SSI-263 first transitioned pitch was not seeded\n");
        return 1;
    }
    transition.write(1, 0xE0);
    transition.write(2, 0x07);
    transition.write(0, 0xC1);
    if (std::fabs(transition.activePitchHz() - transition.pitchHz()) < 0.001f) {
        std::fprintf(stderr, "SSI-263 transitioned pitch reseeded per phone\n");
        return 1;
    }
    transition.reset(false);
    transition.write(0, 0xC1);
    transition.write(1, 0xFF);
    transition.write(2, 0x0F);
    transition.write(3, 0x5F);
    if (std::fabs(transition.activePitchHz() - transition.pitchHz()) < 0.001f) {
        std::fprintf(stderr, "SSI-263 warm reset lost transitioned history\n");
        return 1;
    }
    transition.reset(true);
    configureSpeech(transition, 0xC1, 0xF8, 0x0F, 0x5F);
    if (std::fabs(transition.activePitchHz() - transition.pitchHz()) > 0.001f) {
        std::fprintf(stderr, "SSI-263 cold reset did not clear pitch history\n");
        return 1;
    }

    // Registers 4..7 alias the same FILFREQ latch.
    SSI263 filter_alias;
    filter_alias.write(7, 0xE7);
    filter_alias.write(2, 0xA8);
    filter_alias.write(1, 0x40);
    filter_alias.write(0, 0x08);
    filter_alias.write(3, 0x5A);
    std::vector<float> alias_audio(4096 * 2, 0.0f);
    mixClocked(filter_alias, alias_audio, 4096);
    SSI263 filter_direct;
    filter_direct.write(4, 0xE7);
    filter_direct.write(2, 0xA8);
    filter_direct.write(1, 0x40);
    filter_direct.write(0, 0x08);
    filter_direct.write(3, 0x5A);
    std::vector<float> direct_audio(4096 * 2, 0.0f);
    mixClocked(filter_direct, direct_audio, 4096);
    if (!filter_alias.active() || !hasAudibleSamples(alias_audio) ||
        !allSamplesInRange(alias_audio) ||
        waveformDifference(alias_audio, direct_audio) != 0.0f) {
        std::fprintf(stderr, "SSI-263 filter-register alias failed\n");
        return 1;
    }

    // The synthesizer must retain exact state across host audio chunk
    // boundaries. Render the same phone as one buffer and as irregular chunks.
    SSI263 contiguous_speech;
    SSI263 chunked_speech;
    configureSpeech(contiguous_speech, 0x08, 0xC0, 0xA8, 0x7F);
    configureSpeech(chunked_speech, 0x08, 0xC0, 0xA8, 0x7F);
    std::vector<float> contiguous(8192 * 2, 0.0f);
    std::vector<float> chunked;
    uint64_t contiguous_phase = 0;
    uint64_t chunked_phase = 0;
    mixClocked(contiguous_speech, contiguous, 8192, contiguous_phase);
    uint32_t rendered = 0;
    while (rendered < 8192) {
        const uint32_t count = std::min<uint32_t>(257, 8192 - rendered);
        std::vector<float> part(static_cast<size_t>(count) * 2, 0.0f);
        mixClocked(chunked_speech, part, count, chunked_phase);
        chunked.insert(chunked.end(), part.begin(), part.end());
        rendered += count;
    }
    if (waveformDifference(contiguous, chunked) != 0.0f) {
        std::fprintf(stderr, "SSI-263 synthesis changes at host chunk boundaries\n");
        return 1;
    }

    // The public mono primitive is exactly the sample source used by the
    // stereo mixer; it must not advance the independent XCK response clock.
    SSI263 single_sample_speech;
    SSI263 mixed_sample_speech;
    configureSpeech(single_sample_speech, 0x08, 0xC0, 0xA8, 0x7F);
    configureSpeech(mixed_sample_speech, 0x08, 0xC0, 0xA8, 0x7F);
    std::vector<float> single_sample_audio(4096 * 2, 0.0f);
    std::vector<float> mixed_sample_audio(4096 * 2, 0.0f);
    uint64_t single_sample_phase = 0;
    for (uint32_t i = 0; i < 4096; ++i) {
        const float sample = single_sample_speech.renderSample();
        single_sample_audio[static_cast<size_t>(i) * 2] = sample;
        single_sample_audio[static_cast<size_t>(i) * 2 + 1] = sample;
        advanceXckForSamples(single_sample_speech, 1, single_sample_phase);
    }
    uint64_t mixed_sample_phase = 0;
    mixClocked(mixed_sample_speech, mixed_sample_audio, 4096,
               mixed_sample_phase);
    if (waveformDifference(single_sample_audio, mixed_sample_audio) != 0.0f) {
        std::fprintf(stderr,
            "SSI-263 renderSample and mixSamples outputs differ\n");
        return 1;
    }

    // Completion from the primary SSI socket feeds CA1 of the $Cx80 VIA.
    // IFR must latch without IER, IER then gates IRQ, and PCR rising-edge mode
    // must suppress a falling completion edge.
    NClock clock;
    InterruptController irq_controller;
    N6522 via("SSI completion VIA", &clock, &irq_controller, 4, 0);
    via.write(MB_6522_PCR, 0x00);
    via.signal_ca1_falling_edge();
    if ((via.read(MB_6522_IFR) & 0x02) == 0 ||
        irq_controller.get_irq(IRQ_SLOT_0)) {
        std::fprintf(stderr, "6522 CA1 did not latch independently of IER\n");
        return 1;
    }
    via.write(MB_6522_IFR, 0x02);
    via.write(MB_6522_IER, 0x82);

    SSI263 irq_speech;
    configureSpeech(irq_speech, 0xC1, 0x40, 0xA8, 0x5A);
    if (!finishPhoneme(irq_speech, &via) ||
        (via.read(MB_6522_IFR) & 0x82) != 0x82 ||
        !irq_controller.get_irq(IRQ_SLOT_0)) {
        std::fprintf(stderr, "SSI-263 completion did not assert VIA CA1 IRQ\n");
        return 1;
    }

    (void)via.read(MB_6522_ORA_NH);
    via.write(MB_6522_ORA_NH, 0x5A);
    if ((via.read(MB_6522_IFR) & 0x82) != 0x82 ||
        !irq_controller.get_irq(IRQ_SLOT_0)) {
        std::fprintf(stderr, "6522 no-handshake Port A access cleared CA1 IRQ\n");
        return 1;
    }

    (void)via.read(MB_6522_ORA);
    if ((via.read(MB_6522_IFR) & 0x02) != 0 ||
        irq_controller.get_irq(IRQ_SLOT_0)) {
        std::fprintf(stderr, "6522 Port A access did not clear CA1 IRQ\n");
        return 1;
    }
    irq_speech.write(1, 0x41); // ready clear repeats the completed phoneme
    if (!finishPhoneme(irq_speech, &via) ||
        (via.read(MB_6522_IFR) & 0x82) != 0x82) {
        std::fprintf(stderr, "SSI-263 repeated completion did not reassert CA1\n");
        return 1;
    }

    via.write(MB_6522_IFR, 0x02);
    via.write(MB_6522_PCR, 0x01);
    irq_speech.write(2, 0xA8);
    if (!finishPhoneme(irq_speech, &via) ||
        (via.read(MB_6522_IFR) & 0x02) != 0 ||
        irq_controller.get_irq(IRQ_SLOT_0)) {
        std::fprintf(stderr, "6522 PCR did not reject SSI falling-edge IRQ\n");
        return 1;
    }

    std::puts("PASS: SSI-263 decode, controls, audio, D7, and CA1 IRQ checks passed");
    return 0;
}
