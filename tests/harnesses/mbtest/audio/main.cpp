// Compare frame rendering with sample accounting at each slot access.
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <vector>
#include "devices/mockingboard/AY8910-2.hpp"
#include "devices/mockingboard/MbSampleClock.hpp"

uint64_t debug_level = 0;

static bool sampleCounts(clock_set_t region, uint64_t stride) {
    NClock clock(region);
    const uint64_t hz = clock.get_vid_cycles_per_second();
    const uint64_t frame = clock.get_vid_cycles_per_frame();
    std::vector<float> audio;
    AY8910s ay(&audio, &clock, nullptr);
    MbSampleClock speech;
    uint64_t rendered = 0;
    uint64_t next_access = stride;
    uint64_t next_frame = frame;
    uint64_t now = 0;
    while (now < hz) {
        const uint64_t end = std::min({next_access, next_frame, hz});
        rendered += speech.advance(end - now, hz, OUTPUT_SAMPLE_RATE_INT);
        if (rendered != end * OUTPUT_SAMPLE_RATE_INT / hz) return false;
        now = end;
        if (now == next_access) next_access += stride;
        if (now == next_frame || now == hz) {
            ay.generateSamples(now);
            if (audio.size() != 2 * rendered) return false;
            next_frame += frame;
        }
    }
    return rendered == OUTPUT_SAMPLE_RATE_INT;
}

static bool zeroTone() {
    NClock clock;
    std::vector<float> audio;
    AY8910s ay(&audio, &clock, nullptr);
    for (int chip = 0; chip < 2; ++chip) {
        ay.queueRegisterChange(0, chip, Mixer_Control, 0x3e);
        ay.queueRegisterChange(0, chip, A_Tone_Low, chip); // compare periods 0 and 1
        ay.queueRegisterChange(0, chip, Ampl_A, 15);
    }
    ay.generateSamples(clock.get_vid_cycles_per_frame());
    bool high = false, low = false;
    for (size_t i = 0; i < audio.size(); i += 2) {
        if (audio[i] != audio[i + 1]) return false;
        high |= audio[i] > 0;
        low |= audio[i] == 0;
    }
    return high && low;
}

static bool envelope() {
    // Pick an integral ratio for exact step counts, then double the AY clock.
    for (unsigned scale : {1u, 2u}) {
        for (unsigned period : {0u, 1u, 2u, 16u}) {
            ay::EnvelopeGenerator env;
            env.setClockRate(1'024'000 * scale, 64'000);
            env.setEnvelopePeriod(period);
            unsigned steps = 0;
            for (int sample = 0; sample < 256; ++sample) steps += env.step();
            if (steps != scale * (period ? 256 / period : 512)) return false;
        }
    }
    return true;
}

int main() {
    for (clock_set_t region : {CLOCK_SET_US, CLOCK_SET_PAL}) {
        const uint64_t frame = NClock(region).get_vid_cycles_per_frame();
        for (uint64_t stride : {frame, uint64_t(96), uint64_t(12)}) {
            if (!sampleCounts(region, stride)) {
                std::printf("FAIL sample count for region %d stride %llu\n",
                            int(region), (unsigned long long)stride);
                return 1;
            }
        }
    }
    if (!zeroTone()) { std::puts("FAIL tone period zero"); return 1; }
    if (!envelope()) { std::puts("FAIL envelope rate"); return 1; }
    std::puts("PASS Mockingboard audio timing");
}
