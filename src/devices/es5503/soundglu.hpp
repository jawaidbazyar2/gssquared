#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util/AudioSystem.hpp"
#include "doc_bus.hpp"
#include "util/InterruptController.hpp"

class NClockII;

// Legacy structure for compatibility
struct ensoniq_state_t {
    ES5503 *chip = nullptr;
    uint8_t *doc_ram = nullptr;  // 64KB DOC RAM
    DocBus bus;
    int16_t *audio_buffer = nullptr;
    // Interleaved DOC frames (L,R,...) accumulate here; flushed to SDL once per
    // video frame after resampling to the device rate (avoids SDL chunk-
    // resampling 27117→48k).
    int16_t *sdl_staging = nullptr;
    uint32_t sdl_staging_count = 0;  // staged DOC frames (not int16 samples)
    uint32_t sdl_staging_rate = 0;   // output rate of the staged frames, in Hz
    uint64_t stereo_hold_until_c14m = 0; // no mono mirroring before this (soundglu.cpp)
    static constexpr int CHANNELS = 2; // TN #19 stereo card (odd=L, even=R)
    static constexpr uint32_t SDL_STAGING_CAP = 16384; // frames; >1 frame even at max DOC rate
    int16_t *sdl_resample_buf = nullptr;
    uint32_t sdl_device_rate = 48000;
    // Browser audio consumes a complete ScriptProcessor buffer per callback.
    uint32_t sdl_callback_frames = 0;
    double resample_pos = 0.0;       // fractional DOC-frame index carried across frames
    AudioSystem *audio_system = nullptr;
    SDL_AudioStream *stream = nullptr;
    double frame_rate = 59.9227;  // Apple II frame rate
    float samples_per_frame = 0.0f;
    float samples_accumulated = 0.0f;
    computer_t *computer = nullptr;  // For IRQ handling
    InterruptController *irq_control = nullptr;
    NClockII *clock = nullptr;
    uint64_t next_slot_c14m = 0;
    uint64_t irq_due_c14m = 0;
    bool cycle_handler_active = false;
    bool irq_level = false;
    bool rom03 = false;
};

void sync_ensoniq(ensoniq_state_t *st);
void init_ensoniq_slot(computer_t *computer, SlotType_t slot);

/** Pack Ensoniq STATE_GET v1 blob (784 bytes). Returns false on error. */
bool pack_ensoniq_state(ensoniq_state_t *st, std::vector<uint8_t> &out, std::string &err);
