#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include <SDL3/SDL_audio.h>

#include "devices/mockingboard/PhasorAudio.hpp"
#include "devices/mockingboard/PhasorLogic.hpp"

namespace PL = PhasorLogic;

static_assert(PL::modeSwitchBase(4) == 0xC0C0,
              "slot 4 mode switch base must be $C0C0");
static_assert(PL::updateModeLatch(0, 0xC0C5) == PL::kModePhasor,
              "$C0C5 selects native Phasor mode");
static_assert(PL::updateModeLatch(PL::kModePhasor, 0xC0C2) ==
                  PL::kModeEchoPlus,
              "mode bits accumulate when A3 is clear");
static_assert(PL::updateModeLatch(PL::kModeEchoPlus, 0xC0C8) ==
                  PL::kModeMockingboard,
              "A3 resets the mode latch");
static_assert(PL::updateModeLatch(PL::kModeEchoPlus, 0xC0CD) ==
                  PL::kModePhasor,
              "A3 resets before A2..A0 are applied");

namespace {

int failures = 0;

void expect(bool condition, const char *description) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", description);
    ++failures;
}

void expectVia(uint8_t mode, uint8_t offset, bool high, bool low,
               const char *description) {
    const PL::ViaHits hits = PL::decodeViaHits(mode, offset);
    expect(hits.high == high && hits.low == low, description);
    expect(PL::viaHit(hits, PL::kViaHigh) == high,
           "VIA-high indexed lookup agrees with decode");
    expect(PL::viaHit(hits, PL::kViaLow) == low,
           "VIA-low indexed lookup agrees with decode");
}

void expectSsiWrites(uint8_t mode, uint8_t offset, bool primary,
                     bool secondary, const char *description) {
    const PL::SsiSelects selects = PL::decodeSsiWrites(mode, offset);
    expect(selects.primary == primary && selects.secondary == secondary,
           description);
}

void expectSelection(PL::AySelection actual, bool primary, bool secondary,
                     const char *description) {
    expect(actual.primary == primary && actual.secondary == secondary,
           description);
}

void expectRoute(PL::AyRoute route, bool reset, bool primary,
                 bool secondary, bool selected_primary,
                 bool selected_secondary, const char *description) {
    expect(route.reset == reset &&
               route.drive_primary == primary &&
               route.drive_secondary == secondary &&
               route.next_selection.primary == selected_primary &&
               route.next_selection.secondary == selected_secondary,
           description);
}

void testModeLatch() {
    uint8_t mode = PL::kModeMockingboard;
    mode = PL::updateModeLatch(mode, 0xC0C0);
    expect(mode == PL::kModeMockingboard,
           "slot-4 $C0C0 leaves Mockingboard mode selected");
    mode = PL::updateModeLatch(mode, 0xC0C5);
    expect(mode == PL::kModePhasor,
           "slot-4 $C0C5 enters native Phasor mode");
    mode = PL::updateModeLatch(mode, 0xC0C2);
    expect(mode == PL::kModeEchoPlus,
           "slot-4 $C0C2 ORs mode 5 into Echo+ mode 7");
    mode = PL::updateModeLatch(mode, 0xC0CD);
    expect(mode == PL::kModePhasor,
           "slot-4 $C0CD resets and selects native mode 5");
    mode = PL::updateModeLatch(mode, 0xC0CF);
    expect(mode == PL::kModeEchoPlus,
           "slot-4 $C0CF resets and selects Echo+ mode 7");
    mode = PL::updateModeLatch(mode, 0xC0C8);
    expect(mode == PL::kModeMockingboard,
           "slot-4 $C0C8 returns to Mockingboard mode 0");
}

void testViaDecode() {
    expectVia(PL::kModeMockingboard, 0x00, false, true,
              "Mockingboard $Cn00 selects low VIA");
    expectVia(PL::kModeMockingboard, 0x7F, false, true,
              "Mockingboard $Cn7F selects low VIA");
    expectVia(PL::kModeMockingboard, 0x80, true, false,
              "Mockingboard $Cn80 selects high VIA");
    expectVia(PL::kModeMockingboard, 0xFF, true, false,
              "Mockingboard $CnFF selects high VIA");

    expectVia(PL::kModePhasor, 0x00, false, false,
              "native $Cn00 selects neither interleaved VIA");
    expectVia(PL::kModePhasor, 0x10, false, true,
              "native A4 selects low VIA");
    expectVia(PL::kModePhasor, 0x80, true, false,
              "native A7 selects high VIA");
    expectVia(PL::kModePhasor, 0x90, true, true,
              "native A7+A4 selects both VIAs");

    expectVia(PL::kModeEchoPlus, 0x00, true, false,
              "Echo+ aliases low addresses to high VIA");
    expectVia(PL::kModeEchoPlus, 0xFF, true, false,
              "Echo+ aliases high addresses to high VIA");
    expectVia(1, 0x90, false, false,
              "unsupported intermediate mode selects no VIA");
}

struct TimerProbeVia {
    uint8_t ticks = 0;
    uint8_t read_reg = 0xFF;

    void incr_cycle() { ++ticks; }
    uint8_t read(uint8_t reg) {
        read_reg = reg;
        return ticks;
    }
};

// Appletini serves the read value at serve_en; the extra native-mode tick
// lands with the read strobe at data_en, after it.
void testNativeTimerReadTiming() {
    TimerProbeVia t1;
    expect(PL::readVia(PL::kModePhasor, 0x94, t1) == 0 &&
               t1.ticks == 1 && t1.read_reg == 0x04,
           "native T1C-L read samples the VIA, then advances it");

    TimerProbeVia t2;
    expect(PL::readVia(PL::kModePhasor, 0x98, t2) == 0 &&
               t2.ticks == 1 && t2.read_reg == 0x08,
           "native T2C-L read samples the VIA, then advances it");

    TimerProbeVia high;
    expect(PL::readVia(PL::kModePhasor, 0x95, high) == 0 &&
               high.ticks == 0 && high.read_reg == 0x05,
           "native timer-high read has no extra tick");

    TimerProbeVia compatible;
    expect(PL::readVia(PL::kModeMockingboard, 0x84, compatible) == 0 &&
               compatible.ticks == 0 && compatible.read_reg == 0x04,
           "Mockingboard-mode T1C-L timing remains unchanged");

    TimerProbeVia echo;
    expect(PL::readVia(PL::kModeEchoPlus, 0x08, echo) == 0 &&
               echo.ticks == 0 && echo.read_reg == 0x08,
           "Echo+ T2C-L timing remains unchanged");
}

void testSpeechSampleTimeline() {
    constexpr uint64_t cycle_rate = 1020484;
    constexpr uint64_t sample_rate = PhasorAudio::kSampleRate;
    uint64_t phase = 0;
    uint64_t samples = 0;
    for (uint64_t cycle = 0; cycle < cycle_rate; ++cycle) {
        if (PL::advanceAudioSamplePhase(phase, sample_rate, cycle_rate)) {
            ++samples;
        }
    }
    expect(samples == sample_rate && phase == 0,
           "cycle-timeline speech renderer produces exactly 48k samples per second");
}

void testSpeechFrameContinuity() {
    constexpr uint64_t cycle_rate = 1020484;
    constexpr uint64_t cycles_per_frame = 17030;
    constexpr uint64_t sample_rate = PhasorAudio::kSampleRate;
    constexpr uint64_t frame_count = 600;
    constexpr uint64_t max_frame_samples =
        (cycles_per_frame * sample_rate + cycle_rate - 1) / cycle_rate + 1;

    uint64_t phase = cycle_rate - sample_rate;
    uint64_t generated_id = 0;
    uint64_t submitted_id = 0;
    bool bounded = true;
    bool contiguous = true;
    std::vector<uint64_t> frame;
    frame.reserve(static_cast<size_t>(max_frame_samples));

    for (uint64_t frame_index = 0; frame_index < frame_count;
         ++frame_index) {
        frame.clear();
        for (uint64_t cycle = 0; cycle < cycles_per_frame; ++cycle) {
            if (PL::advanceAudioSamplePhase(phase, sample_rate, cycle_rate)) {
                frame.push_back(generated_id++);
            }
        }
        if (frame.size() > max_frame_samples) bounded = false;
        for (uint64_t id : frame) {
            if (id != submitted_id++) contiguous = false;
        }
    }

    const uint64_t expected =
        ((cycle_rate - sample_rate) +
         frame_count * cycles_per_frame * sample_rate) / cycle_rate;
    expect(bounded,
           "normal video frames never trigger the speech backlog truncation guard");
    expect(contiguous && generated_id == submitted_id &&
               submitted_id == expected,
           "frame chunking preserves every synthesized sample exactly once");
}

struct QueueSimulationResult {
    uint32_t underruns = 0;
    double minimum_depth = 0.0;
    double maximum_depth = 0.0;
    double settled_mean_depth = 0.0;
    double settled_mean_ratio = 0.0;
    double settled_minimum_ratio = 2.0;
    double settled_maximum_ratio = 0.0;
    uint64_t settled_updates = 0;
    bool producer_stall_applied = false;
    bool reset_reprimed = false;
};

QueueSimulationResult simulateOutputQueue(double device_rate_error,
                                          bool recovery_enabled,
                                          bool reset_halfway,
                                          uint32_t device_rate =
                                              PhasorAudio::kSampleRate,
                                          uint32_t callback_frames = 1024,
                                          double duration_seconds = 360.0,
                                          double callback_phase = 0.37) {
    constexpr uint64_t cycle_rate = 1020484;
    constexpr uint64_t cycles_per_frame = 17030;
    constexpr uint64_t source_rate = PhasorAudio::kSampleRate;
    constexpr std::array<double, 5> callback_jitter = {
        0.08, -0.08, 0.04, -0.04, 0.0,
    };

    PhasorAudio::OutputClockRecovery recovery(
        device_rate, callback_frames);
    device_rate = recovery.deviceRate();
    callback_frames = recovery.callbackFrames();
    double queued = recovery_enabled
        ? recovery.targetFrames()
        : 802.0;
    if (recovery_enabled) recovery.markPrefilled();

    const double frame_period =
        static_cast<double>(cycles_per_frame) /
        static_cast<double>(cycle_rate);
    const double callback_period = static_cast<double>(callback_frames) /
        (static_cast<double>(device_rate) * (1.0 + device_rate_error));
    size_t jitter_index = 0;
    double next_frame = frame_period;
    double next_callback = callback_period * callback_phase;
    double frequency_ratio = 1.0;
    uint64_t phase = cycle_rate - source_rate;
    const double settled_start = duration_seconds * (2.0 / 3.0);

    QueueSimulationResult result;
    result.minimum_depth = queued;
    result.maximum_depth = queued;

    while ((next_frame < next_callback ? next_frame : next_callback) <
           duration_seconds) {
        if (recovery_enabled && !result.producer_stall_applied &&
            next_frame >= 30.0) {
            // Model one missed scheduling deadline. Synthesis still emits
            // every sample in order when the emulator resumes; only delivery
            // to the asynchronous host device is 25 ms late.
            next_frame += 0.025;
            result.producer_stall_applied = true;
        }

        const double next_event =
            next_frame < next_callback ? next_frame : next_callback;
        if (reset_halfway && !result.reset_reprimed &&
            next_event >= duration_seconds / 2.0) {
            recovery.reset();
            queued = 0.0;
            if (recovery.needsStartupPrefill()) {
                queued =
                    recovery.targetFrames();
                recovery.markPrefilled();
                result.reset_reprimed = true;
            }
        }

        if (next_frame <= next_callback) {
            if (recovery_enabled) {
                frequency_ratio = recovery.update(
                    static_cast<uint32_t>(queued < 0.0 ? 0.0 : queued));
                if (next_frame >= settled_start) {
                    result.settled_mean_depth += queued;
                    result.settled_mean_ratio += frequency_ratio;
                    result.settled_minimum_ratio = std::min(
                        result.settled_minimum_ratio, frequency_ratio);
                    result.settled_maximum_ratio = std::max(
                        result.settled_maximum_ratio, frequency_ratio);
                    ++result.settled_updates;
                }
            }

            const uint64_t accumulated =
                phase + cycles_per_frame * source_rate;
            const double source_frames =
                static_cast<double>(accumulated / cycle_rate);
            queued += source_frames *
                (static_cast<double>(device_rate) /
                 static_cast<double>(source_rate)) / frequency_ratio;
            phase = accumulated % cycle_rate;
            next_frame += frame_period;
        } else {
            const double consumed = static_cast<double>(callback_frames);
            if (queued < consumed) {
                ++result.underruns;
                queued = 0.0;
            } else {
                queued -= consumed;
            }
            next_callback += callback_period *
                (1.0 + callback_jitter[
                    jitter_index++ % callback_jitter.size()]);
        }

        if (queued < result.minimum_depth) result.minimum_depth = queued;
        if (queued > result.maximum_depth) result.maximum_depth = queued;
    }

    if (result.settled_updates != 0) {
        result.settled_mean_depth /=
            static_cast<double>(result.settled_updates);
        result.settled_mean_ratio /=
            static_cast<double>(result.settled_updates);
    }

    return result;
}

bool drainSdlConverter(SDL_AudioStream *converter,
                       std::vector<float> &output) {
    for (;;) {
        const int available = SDL_GetAudioStreamAvailable(converter);
        if (available < 0 ||
            (available % static_cast<int>(sizeof(float) * 2)) != 0) {
            return false;
        }
        if (available == 0) return true;

        const size_t old_values = output.size();
        output.resize(old_values +
                      static_cast<size_t>(available) / sizeof(float));
        const int received = SDL_GetAudioStreamData(
            converter, output.data() + old_values, available);
        if (received <= 0 ||
            (received % static_cast<int>(sizeof(float) * 2)) != 0) {
            return false;
        }
        output.resize(old_values +
                      static_cast<size_t>(received) / sizeof(float));
    }
}

bool convertWithSdlChunks(const std::vector<float> &source,
                          uint32_t output_rate, float frequency_ratio,
                          const std::vector<size_t> &chunks,
                          std::vector<float> &output) {
    const SDL_AudioSpec source_spec = {
        SDL_AUDIO_F32LE, 2,
        static_cast<int>(PhasorAudio::kSampleRate)
    };
    const SDL_AudioSpec destination_spec = {
        SDL_AUDIO_F32LE, 2, static_cast<int>(output_rate)
    };
    SDL_AudioStream *converter = SDL_CreateAudioStream(
        &source_spec, &destination_spec);
    if (!converter) return false;

    bool ok = SDL_SetAudioStreamFrequencyRatio(
        converter, frequency_ratio);
    output.clear();
    size_t source_frame = 0;
    size_t chunk_index = 0;
    const size_t source_frames = source.size() / 2;
    while (ok && source_frame < source_frames) {
        const size_t requested =
            chunks[chunk_index++ % chunks.size()];
        const size_t frames = std::min(
            requested, source_frames - source_frame);
        ok = SDL_PutAudioStreamData(
            converter, source.data() + source_frame * 2,
            static_cast<int>(frames * 2 * sizeof(float)));
        if (ok) ok = drainSdlConverter(converter, output);
        source_frame += frames;
    }
    SDL_DestroyAudioStream(converter);
    return ok;
}

struct RatioSegment {
    size_t frames;
    float ratio;
};

bool convertWithSdlRatioSegments(
        const std::vector<float> &source, uint32_t output_rate,
        const std::vector<RatioSegment> &segments,
        const std::vector<size_t> &chunks, std::vector<float> &output) {
    const SDL_AudioSpec source_spec = {
        SDL_AUDIO_F32LE, 2,
        static_cast<int>(PhasorAudio::kSampleRate)
    };
    const SDL_AudioSpec destination_spec = {
        SDL_AUDIO_F32LE, 2, static_cast<int>(output_rate)
    };
    SDL_AudioStream *converter = SDL_CreateAudioStream(
        &source_spec, &destination_spec);
    if (!converter) return false;

    bool ok = true;
    output.clear();
    size_t source_frame = 0;
    size_t chunk_index = 0;
    const size_t source_frames = source.size() / 2;
    for (const RatioSegment &segment : segments) {
        if (!ok || source_frame + segment.frames > source_frames) {
            ok = false;
            break;
        }
        ok = SDL_SetAudioStreamFrequencyRatio(converter, segment.ratio);
        size_t remaining = segment.frames;
        while (ok && remaining != 0) {
            const size_t requested =
                chunks[chunk_index++ % chunks.size()];
            const size_t frames = std::min(requested, remaining);
            ok = SDL_PutAudioStreamData(
                converter, source.data() + source_frame * 2,
                static_cast<int>(frames * 2 * sizeof(float)));
            if (ok) ok = drainSdlConverter(converter, output);
            source_frame += frames;
            remaining -= frames;
        }
    }
    ok = ok && source_frame == source_frames;
    SDL_DestroyAudioStream(converter);
    return ok;
}

void testPersistentSdlConverter() {
    constexpr size_t source_frames = 12001;
    constexpr double pi = 3.14159265358979323846;
    std::vector<float> source(source_frames * 2);
    for (size_t frame = 0; frame < source_frames; ++frame) {
        const double t = static_cast<double>(frame) /
                         static_cast<double>(PhasorAudio::kSampleRate);
        source[frame * 2] = static_cast<float>(
            0.55 * std::sin(2.0 * pi * 997.0 * t) +
            0.15 * std::sin(2.0 * pi * 7319.0 * t));
        source[frame * 2 + 1] = static_cast<float>(
            0.45 * std::cos(2.0 * pi * 613.0 * t));
    }

    const std::vector<size_t> contiguous_chunk = {source_frames};
    const std::vector<size_t> video_chunks = {
        1, 2, 17, 799, 3, 1024, 11, 257,
    };
    bool all_equivalent = true;
    for (uint32_t output_rate : {44100u, 48000u, 96000u}) {
        for (float ratio : {0.995f, 1.0f, 1.005f}) {
            std::vector<float> contiguous;
            std::vector<float> chunked;
            if (!convertWithSdlChunks(
                    source, output_rate, ratio, contiguous_chunk,
                    contiguous) ||
                !convertWithSdlChunks(
                    source, output_rate, ratio, video_chunks, chunked) ||
                contiguous.size() != chunked.size()) {
                all_equivalent = false;
                continue;
            }
            for (size_t i = 0; i < contiguous.size(); ++i) {
                if (std::fabs(contiguous[i] - chunked[i]) > 0.000001f) {
                    all_equivalent = false;
                    break;
                }
            }
        }
    }
    expect(all_equivalent,
           "persistent SDL conversion is independent of video-frame chunking");

    const std::vector<RatioSegment> changing_ratio = {
        {3001, 0.9994f},
        {4000, 1.0003f},
        {5000, 0.9988f},
    };
    bool dynamic_equivalent = true;
    for (uint32_t output_rate : {44100u, 48000u, 96000u}) {
        std::vector<float> segmented;
        std::vector<float> chunked;
        if (!convertWithSdlRatioSegments(
                source, output_rate, changing_ratio, contiguous_chunk,
                segmented) ||
            !convertWithSdlRatioSegments(
                source, output_rate, changing_ratio, video_chunks,
                chunked) ||
            segmented.size() != chunked.size()) {
            dynamic_equivalent = false;
            continue;
        }
        for (size_t i = 0; i < segmented.size(); ++i) {
            if (std::fabs(segmented[i] - chunked[i]) > 0.000001f) {
                dynamic_equivalent = false;
                break;
            }
        }
    }
    expect(dynamic_equivalent,
           "persistent SDL conversion preserves dynamic-ratio chunk boundaries");
}

void testOutputClockRecovery() {
    using Recovery = PhasorAudio::OutputClockRecovery;
    constexpr float epsilon = 0.000001f;

    auto expect_case = [](bool condition, const char *description,
                          uint32_t rate, uint32_t callback, double drift) {
        if (condition) return;
        std::fprintf(stderr,
                     "FAIL: %s (rate=%u callback=%u drift=%+.0fppm)\n",
                     description, rate, callback, drift * 1000000.0);
        ++failures;
    };

    Recovery recovery(48000, 1024);
    expect(recovery.prefillFrames() == 2400 &&
               recovery.targetFrames() == 3424,
           "Phasor queue margins include the real callback quantum");
    expect(recovery.needsStartupPrefill() && !recovery.primed(),
           "new output-clock PLL requests one startup prefill");
    recovery.markPrefilled();
    expect(!recovery.needsStartupPrefill(),
           "prefilled output-clock PLL is ready");
    expect(std::fabs(recovery.update(recovery.targetFrames()) - 1.0f) <
               epsilon,
           "target queue depth leaves converter ratio exact");
    const float first_shallow_update = recovery.update(
        recovery.targetFrames() - recovery.callbackFrames());
    expect(first_shallow_update < 1.0f &&
               1.0f - first_shallow_update <=
                   Recovery::kMaximumRatioSlew + epsilon,
           "one callback-sized queue drop stays inside the ratio slew bound");
    recovery.reset();
    expect(recovery.needsStartupPrefill() && !recovery.primed() &&
               recovery.frequencyRatio() == 1.0f &&
               recovery.filteredError() == 0.0f &&
               recovery.integralCorrection() == 0.0f,
           "device reset clears all PLL history and requests a clean prefill");

    Recovery defaulted(0, 0);
    expect(defaulted.deviceRate() == PhasorAudio::kSampleRate &&
               defaulted.callbackFrames() ==
                   Recovery::kMinimumCallbackFrames,
           "zero-valued output format uses bounded safe defaults");
    Recovery capped(~uint32_t{0}, ~uint32_t{0});
    expect(capped.deviceRate() == Recovery::kMaximumDeviceRate &&
               capped.callbackFrames() ==
                   Recovery::kMaximumCallbackFrames &&
               capped.prefillFrames() ==
                   Recovery::kMaximumPrefillFrames &&
               capped.targetFrames() == Recovery::kMaximumTargetFrames,
           "untrusted output format cannot imply an unbounded allocation");

    Recovery shallow(48000, 1024);
    shallow.markPrefilled();
    for (int i = 0; i < 1200; ++i) shallow.update(0);
    const float shallow_integral = shallow.integralCorrection();
    const float shallow_ratio = shallow.frequencyRatio();
    for (int i = 0; i < 2000; ++i) {
        shallow.update(shallow.targetFrames() * 2);
    }
    const bool saturation_reverses =
        shallow_ratio >= 1.0f -
            Recovery::kMaximumRatioAdjustment - epsilon &&
        shallow_ratio < 1.0f &&
        shallow.frequencyRatio() <= 1.0f +
            Recovery::kMaximumRatioAdjustment + epsilon &&
        shallow.frequencyRatio() > 1.0f &&
        std::fabs(shallow_integral) < 0.00005f &&
        std::fabs(shallow.integralCorrection()) < 0.00005f;
    if (!saturation_reverses) {
        std::fprintf(stderr,
                     "FAIL: amplitude and slew saturation reverse without "
                     "integral windup (low_ratio=%.9f low_i=%.9f "
                     "high_ratio=%.9f high_i=%.9f)\n",
                     shallow_ratio, shallow_integral,
                     shallow.frequencyRatio(), shallow.integralCorrection());
        ++failures;
    }

    shallow.reset();
    shallow.markPrefilled();
    expect(std::fabs(shallow.update(shallow.targetFrames()) - 1.0f) <
               epsilon,
           "starvation reset can restart exactly at a target-depth prefill");

    Recovery migration(44100, 128);
    migration.markPrefilled();
    for (int i = 0; i < 100; ++i) migration.update(0);
    migration.reset(96000, 4096);
    expect(migration.deviceRate() == 96000 &&
               migration.callbackFrames() == 4096 &&
               migration.prefillFrames() == 8192 &&
               migration.targetFrames() == 12288 &&
               migration.needsStartupPrefill() &&
               migration.frequencyRatio() == 1.0f &&
               migration.filteredError() == 0.0f &&
               migration.integralCorrection() == 0.0f,
           "device migration replaces queue geometry and clears PLL state");
    migration.markPrefilled();
    expect(std::fabs(migration.update(migration.targetFrames()) - 1.0f) <
               epsilon,
           "migrated output restarts at its new target without a pitch step");

    struct MarginCase {
        uint32_t rate;
        uint32_t callback;
        uint32_t prefill;
        uint32_t target;
    };
    constexpr std::array<MarginCase, 18> margin_cases = {{
        {44100,  128, 2205,  2646},
        {44100,  256, 2205,  2646},
        {44100,  512, 2205,  2717},
        {44100, 1024, 2205,  3229},
        {44100, 2048, 4096,  6144},
        {44100, 4096, 8192, 12288},
        {48000,  128, 2400,  2880},
        {48000,  256, 2400,  2880},
        {48000,  512, 2400,  2912},
        {48000, 1024, 2400,  3424},
        {48000, 2048, 4096,  6144},
        {48000, 4096, 8192, 12288},
        {96000,  128, 4800,  5760},
        {96000,  256, 4800,  5760},
        {96000,  512, 4800,  5760},
        {96000, 1024, 4800,  5824},
        {96000, 2048, 4800,  6848},
        {96000, 4096, 8192, 12288},
    }};

    bool exact_margins = true;
    for (const MarginCase &entry : margin_cases) {
        Recovery margin(entry.rate, entry.callback);
        exact_margins = exact_margins &&
            margin.prefillFrames() == entry.prefill &&
            margin.targetFrames() == entry.target &&
            margin.prefillFrames() >= entry.callback * 2 &&
            margin.targetFrames() >=
                margin.prefillFrames() + entry.callback;
    }
    expect(exact_margins,
           "queue margins cover every supported test rate and callback quantum");

    for (const MarginCase &entry : margin_cases) {
        Recovery rate_probe(entry.rate, entry.callback);
        for (double drift : {-0.0005, 0.0, 0.0005}) {
            const QueueSimulationResult simulation =
                simulateOutputQueue(drift, true, false, entry.rate,
                                    entry.callback);
            const double expected_ratio = 1.0 / (1.0 + drift);
            const double settled_ratio_span =
                simulation.settled_maximum_ratio -
                simulation.settled_minimum_ratio;
            expect_case(simulation.underruns == 0,
                        "PLL survives callback jitter, a 25ms stall, and drift",
                        entry.rate, entry.callback, drift);
            expect_case(simulation.minimum_depth >= entry.callback &&
                            simulation.maximum_depth <
                                rate_probe.targetFrames() * 2.0,
                        "queue remains inside its callback-normalized safety window",
                        entry.rate, entry.callback, drift);
            expect_case(simulation.producer_stall_applied &&
                            simulation.settled_updates != 0,
                        "simulation applies its stall and reaches the measurement window",
                        entry.rate, entry.callback, drift);
            expect_case(std::fabs(simulation.settled_mean_depth -
                                  rate_probe.targetFrames()) <
                            rate_probe.targetFrames() * 0.02,
                        "settled mean queue is within two percent of target",
                        entry.rate, entry.callback, drift);
            expect_case(std::fabs(simulation.settled_mean_ratio -
                                  expected_ratio) < 0.00005,
                        "settled mean ratio is within 50ppm of clock equilibrium",
                        entry.rate, entry.callback, drift);
            if (settled_ratio_span >= 0.0004) {
                std::fprintf(stderr,
                    "FAIL: settled ratio modulation exceeds 400ppm "
                    "peak-to-peak (rate=%u callback=%u drift=%+.0fppm "
                    "span=%.1fppm)\n",
                    entry.rate, entry.callback, drift * 1000000.0,
                    settled_ratio_span * 1000000.0);
                ++failures;
            }
        }
    }

    const QueueSimulationResult reset_simulation =
        simulateOutputQueue(0.0005, true, true, 48000, 1024);
    expect(reset_simulation.underruns == 0 &&
               reset_simulation.reset_reprimed,
           "controller reset re-primes to target without an underrun");

    const QueueSimulationResult legacy =
        simulateOutputQueue(0.0005, false, false);
    expect(legacy.underruns != 0,
           "one-frame prefill is insufficient for a 500ppm-fast host clock");
}

// Independent, per-clock model of the three Q12 poles in F1.3.11
// mockingboard_audio_mix.sv, using the menu's +8 warmth and flat EQ.
void testAppletiniWarmth() {
    PhasorAudio::ToneFilter filter;
    int32_t state[3]{};
    const unsigned shift[] = {15,13,12};
    uint32_t phase = 1203220;
    bool half = false;
    int worst = 0;
    uint32_t rng = 7;
    for (unsigned i = 0; i < 8192; ++i) {
        rng = rng * 1664525u + 1013904223u;
        const int input = int(rng >> 16) - 32768;
        const unsigned period = ~phase / 1546188u + 1;
        phase += period * 1546188u;
        const unsigned clocks = (period + !half) / 2;
        if (period & 1) half = !half;
        for (unsigned n = 0; n < clocks; ++n) {
            for (unsigned j = 0; j < 3; ++j) {
                state[j] += (input * 4096 - state[j]) >> shift[j];
            }
        }
        const int warm_band = std::clamp((state[1] >> 12) - (state[0] >> 12), -32768, 32767);
        const int high_band = std::clamp(input - (state[2] >> 12), -32768, 32767);
        int expected = input + warm_band + ((-high_band) >> 2);
        if (std::abs(expected) > 20480) {
            const int excess = std::abs(expected) - 20480;
            const int magnitude = 20480 + excess / 2 + excess / 8;
            expected = expected < 0 ? -magnitude : magnitude;
        }
        expected = std::clamp(expected, -32768, 32767);
        const auto actual = filter.process(static_cast<int16_t>(input), 0, {});
        worst = std::max(worst, std::abs(actual.left - expected));
        if (actual.right != 0) {
            expect(false, "left tone impulse leaked into the right channel");
            break;
        }
    }
    expect(worst <= 4, "sample-domain warmth tracks the F1.3.11 clocked poles within 4 PCM counts");

    // A settled DC signal exercises bass/volume gains and the nonlinear
    // boost scale. Warm and high bands vanish when the input falls onto zero.
    auto settled = [](PhasorAudio::ToneControls controls) {
        PhasorAudio::ToneFilter tone;
        PhasorAudio::WideStereo out{};
        for (int i = 0; i < 2048; ++i) out = tone.process(-1000, 0, controls);
        return out.left;
    };
    expect(settled({8,0,0,0}) == -4000 && settled({-8,0,0,0}) == 0,
           "bass boost x4 and full bass cut at DC");
    expect(settled({0,0,0,8}) == -2000 && settled({0,0,0,-8}) == 0,
           "master volume uses one eighth per step");
}

void testSsiDecode() {
    expectSsiWrites(PL::kModeMockingboard, 0x40, true, false,
                    "Mockingboard A6 selects primary SSI");
    expectSsiWrites(PL::kModeMockingboard, 0x20, false, true,
                    "Mockingboard A5 selects secondary SSI");
    expectSsiWrites(PL::kModeMockingboard, 0x60, true, true,
                    "Mockingboard A6+A5 broadcasts to both SSIs");
    expectSsiWrites(PL::kModePhasor, 0x60, true, true,
                    "native A6+A5 broadcasts to both SSIs");
    expectSsiWrites(PL::kModeMockingboard, 0x00, false, false,
                    "SSI sockets are idle without A6 or A5");
    expectSsiWrites(PL::kModeEchoPlus, 0x60, false, false,
                    "Echo+ hides both SSI sockets");

    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x40) ==
               PL::SsiSocket::Primary,
           "native A6 reads primary SSI D7");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x20) ==
               PL::SsiSocket::Secondary,
           "native A5 reads secondary SSI D7");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x60) ==
               PL::SsiSocket::Secondary,
           "secondary SSI has native D7 priority on A6+A5");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0x50) ==
               PL::SsiSocket::None,
           "native A4 VIA select suppresses SSI status reads");
    expect(PL::nativeStatusSocket(PL::kModePhasor, 0xC0) ==
               PL::SsiSocket::None,
           "native A7 VIA select suppresses SSI status reads");
    expect(PL::nativeStatusSocket(PL::kModeMockingboard, 0x40) ==
               PL::SsiSocket::None,
           "Mockingboard mode has no native D7 readback");
    expect(PL::nativeStatusSocket(PL::kModeEchoPlus, 0x40) ==
               PL::SsiSocket::None,
           "Echo+ mode has no SSI D7 readback");

    expect(PL::nativeStatusValue(0xD5, false) == 0x55,
           "not-ready status clears D7 and preserves floating low bits");
    expect(PL::nativeStatusValue(0x55, true) == 0xD5,
           "ready status sets D7 and preserves floating low bits");
}

void testAyDecode() {
    constexpr PL::AySelection none{false, false};
    constexpr PL::AySelection primary_only{true, false};
    constexpr PL::AySelection both{true, true};

    expect(PL::ayControlPinsChanged(0x00),
           "ORB writes update AY control and RESET pins");
    expect(PL::ayControlPinsChanged(0x02),
           "DDRB writes can assert or release AY RESET");
    expect(!PL::ayControlPinsChanged(0x01) &&
               !PL::ayControlPinsChanged(0x03),
           "Port A writes do not change AY control pins");

    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x03, both),
                true, true, true, false, false,
                "AY reset drives both banks and clears selection");
    expectRoute(PL::decodeAyRoute(PL::kModeMockingboard, PL::kViaLow,
                                  0x1F, none),
                false, true, false, false, false,
                "Mockingboard ignores Phasor chip-select pins");

    const PL::AyRoute latch_primary =
        PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow, 0x0F, none);
    expectRoute(latch_primary, false, true, false, true, false,
                "native primary latch drives and selects primary AY");
    const PL::AyRoute latch_secondary =
        PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow, 0x17, none);
    expectRoute(latch_secondary, false, true, true, true, true,
                "native secondary latch is observed by both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x07, none),
                false, true, true, true, true,
                "native latch with both selects drives both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x1F, both),
                false, false, false, true, true,
                "native latch with neither select preserves selection");

    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0D, primary_only),
                false, true, false, true, false,
                "native primary transfer reaches selected primary AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x15, both),
                false, false, true, true, true,
                "native secondary transfer reaches selected secondary AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x05, both),
                false, true, true, true, true,
                "native transfer with both selects broadcasts to both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0D, both),
                false, true, true, true, true,
                "selected secondary AY follows a primary transfer");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x1D, both),
                false, false, false, true, true,
                "native transfer with neither chip select drives no AY");
    expectRoute(PL::decodeAyRoute(PL::kModePhasor, PL::kViaLow,
                                  0x0C, both),
                false, false, false, true, true,
                "native inactive bus command drives no AY");

    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaLow,
                                  0x17, none),
                false, false, false, true, true,
                "Echo+ low VIA has no AY route");
    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaHigh,
                                  0x17, none),
                false, true, true, true, true,
                "Echo+ high VIA secondary latch reaches both AYs");
    expectRoute(PL::decodeAyRoute(PL::kModeEchoPlus, PL::kViaHigh,
                                  0x0D, both),
                false, true, true, true, true,
                "Echo+ primary transfer can broadcast to selected secondary");

    expect(PL::combineAyRead(false, 0x12, false, 0x34) == 0xFF,
           "undriven AY read returns pull-ups");
    expect(PL::combineAyRead(true, 0x12, false, 0x34) == 0x12,
           "primary-only AY read returns primary data");
    expect(PL::combineAyRead(false, 0x12, true, 0x34) == 0x34,
           "secondary-only AY read returns secondary data");
    expect(PL::combineAyRead(true, 0x12, true, 0x81) == 0x93,
           "dual AY read wire-ORs both data sources");

    expectSelection(latch_primary.next_selection, true, false,
                    "primary latch selection is retained for transfers");
    expectSelection(latch_secondary.next_selection, true, true,
                    "secondary latch selection is retained for transfers");
}

void testAudioMixer() {
    using namespace PhasorAudio;
    SpeechMixer mixer;
    mixer.setSamples(10000, -20000);
    expect(mixer.output().left == 10000 && mixer.output().right == -20000,
           "SSI0 is secondary/left and SSI1 is primary/right at reset");
    mixer.setPrimary(124);
    expect(mixer.output().left == 10000, "primary arrival holds the secondary sample");

    mixer.setSamples(16384, 0);
    mixer.setControls(0, 0x88);
    expect(mixer.output().right == 0, "control changes wait for an audio tick");
    mixer.tick();
    expect(mixer.output().right == 64, "first pan step is 64 Q14 units");
    for (int i = 1; i < 256; ++i) mixer.tick();
    expect(mixer.output().left == 16384 && mixer.output().right == 16384,
           "center pan gives full gain on both channels");
    mixer.setControls(5, 0x88);
    for (int i = 0; i < 512; ++i) mixer.tick();
    mixer.setSamples(32767, 32767);
    expect(mixer.output().left == 116536 && mixer.output().right == 116536,
           "full-level centered sockets retain the 18-bit gain sum");
    mixer.setSamples(-32768, -32768);
    expect(mixer.output().left == -116540, "negative PCM endpoint rounds symmetrically");
    mixer.reset();
    mixer.setSamples(-1234, 5678);
    expect(mixer.output().left == -1234 && mixer.output().right == 5678,
           "reset discards gain ramps and holds");

    // F1.3.11 mixer_compare.cpp test vectors. AY is the sum of 8-bit
    // panned DAC codes; no intermediate saturation may destroy cancellation.
    expect(mixCardPcm(2500,-20000) == 20000, "negative speech cancels a loud four-chip AY chord");
    expect(mixCardPcm(2047,0) == 32752 && mixCardPcm(3060,0) == 32767,
           "AY output x16 scale and positive clip");
    expect(mixCardPcm(0,-116540) == -32768, "combined negative clip");
    expect(panSample(255,11).left == 142 && panSample(255,11).right == 255 &&
           panSample(255,5).left == 255 && panSample(255,5).right == 158,
           "AY pans 11 and 5 truncate per shifted term");
}

} // namespace

int main() {
    testModeLatch();
    testViaDecode();
    testNativeTimerReadTiming();
    testSpeechSampleTimeline();
    testSpeechFrameContinuity();
    testPersistentSdlConverter();
    testOutputClockRecovery();
    testAppletiniWarmth();
    testSsiDecode();
    testAyDecode();
    testAudioMixer();

    if (failures != 0) {
        std::fprintf(stderr, "%d Phasor decoder test(s) failed\n", failures);
        return 1;
    }
    std::puts("Phasor decoder tests passed");
    return 0;
}
