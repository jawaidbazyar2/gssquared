#pragma once

#include <cstdint>

// The AY and SSI render in different-sized batches. Count complete output
// samples on the guest's video clock, even across a burst of slot accesses.
// Both rates are positive, with at least one video cycle per sample.
class MbSampleClock {
    uint64_t phase_ = 0; // fractional sample, in units of 1 / vid_per_sec

public:
    void reset() { phase_ = 0; }

    uint64_t advance(uint64_t cycles, uint64_t vid_per_sec, uint32_t sample_rate) {
        phase_ += cycles * sample_rate;
        if (phase_ < vid_per_sec) return 0;
        const uint64_t samples = phase_ / vid_per_sec;
        phase_ %= vid_per_sec;
        return samples;
    }

    // The AY applies register writes at the first sample boundary at or
    // after their timestamp. Round up so we never emit a partial sample.
    uint64_t cyclesUntilSample(uint64_t vid_per_sec, uint32_t sample_rate) const {
        return (vid_per_sec - phase_ + sample_rate - 1) / sample_rate;
    }
};
