#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>
#include "util/AudioSystem.hpp"

namespace ay {

// Fractional frames survive register accesses and video frame boundaries.
struct SampleClock {
    uint64_t phase = 0;

    uint64_t advance(uint64_t cycles, uint64_t clock, uint32_t rate) {
        phase += cycles * rate;
        const auto count = phase / clock;
        phase %= clock;
        return count;
    }

    uint32_t untilNext(uint64_t clock, uint32_t rate) const {
        return static_cast<uint32_t>((clock - phase + rate - 1) / rate);
    }

    bool tick(uint64_t clock, uint32_t rate) {
        phase += rate;
        if (phase < clock) return false;
        phase -= clock;
        return true;
    }
};

// Two interleaved stereo blocks, each one PAL frame long. Rotate only
// when the next sample arrives so an exactly full pair can still play.
class CardAudioBuffer {
    std::vector<float> previous, current;
    size_t blockFloats = 0;

public:
    void configure(uint32_t rate) {
        clear();
        blockFloats = 2 * ((rate + 49) / 50);
        previous.reserve(blockFloats);
        current.reserve(blockFloats);
    }

    void clear() {
        previous.clear();
        current.clear();
    }

    bool empty() const { return current.empty(); }

    void push(float left, float right) {
        if (current.size() == blockFloats) {
            previous.swap(current);
            current.clear();
        }
        current.push_back(left);
        current.push_back(right);
    }

    template<class Submit>
    void flush(size_t availableBytes, Submit submit) {
        // Apply the SDL queue limit to the whole batch, as for a single buffer.
        if ((previous.size() + current.size()) * sizeof(float) <= availableBytes) {
            if (!previous.empty()) submit(previous.data(), previous.size() * sizeof(float));
            if (!current.empty()) submit(current.data(), current.size() * sizeof(float));
        }
        clear();
    }
};

// One bound stream per board. Synthesis continues even when SDL cannot
// consume audio. Keep at most 100 ms queued and two PAL frames locally.
class CardAudio {
    AudioSystem &system;
    SDL_AudioStream *stream = nullptr;
    CardAudioBuffer pending;
    std::vector<float> delay;
    size_t cursor = 0;
    uint32_t rate_ = 0;
    static constexpr uint32_t delayReference = 44100;

public:
    explicit CardAudio(AudioSystem &system) : system(system) { configure(); }
    ~CardAudio() { if (stream) system.destroy_stream(stream); }
    CardAudio(const CardAudio &) = delete;
    CardAudio &operator=(const CardAudio &) = delete;

    uint32_t rate() const { return rate_; }
    Waveform waveform() const { return system.get_ay_waveform(); }

    void clear() {
        pending.clear();
        cursor = 0;
        std::fill(delay.begin(), delay.end(), 0.0f);
        if (stream) SDL_ClearAudioStream(stream);
    }

    void configure() {
        rate_ = system.get_device_sample_rate();
        if (stream) system.destroy_stream(stream);
        stream = system.create_stream(rate_, 2, SDL_AUDIO_F32LE, false);
        delay.resize(std::max(1u, (256 * rate_ + delayReference / 2) / delayReference));
        pending.configure(rate_);
        clear();
    }

    void push(float left, float right, float mono = 0) {
        if (system.get_decorrelation()) {
            std::swap(right, delay[cursor]);
            cursor = (cursor + 1) % delay.size();
        }
        pending.push(left + mono, right + mono);
    }

    void flush() {
        if (pending.empty()) return;
        const int bytes = stream ? system.get_stream_queued(stream) : -1;
        const auto limit = rate_ / 10 * 2 * sizeof(float);
        if (bytes == 0) {
            // Restore a scheduling margin at startup or after starvation.
            std::vector<float> silence(2 * (rate_ / 25));
            system.put_stream_data(stream, silence.data(), silence.size() * sizeof(float));
        }
        const size_t available = bytes >= 0 && size_t(bytes) < limit ? limit - bytes : 0;
        pending.flush(available, [this](const float *data, size_t length) {
            system.put_stream_data(stream, data, length);
        });
    }
};
} // namespace ay
