#include <algorithm>
#include <cstdint>
#include <cstring>
#include <SDL3/SDL.h>
#include "computer.hpp"
#include "devices/es5503/ensoniq.hpp"
#include "Device_ID.hpp"
#include "Module_ID.hpp"

#include "soundglu.hpp"
#include "util/DebugFormatter.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "device_irq_id.hpp"

#include "NClock.hpp"

//==============================================================================
// Fast-forward / catch-up
//==============================================================================

// Stereo-card path maps even DOC channels → right and odd → left (TN #19).
// Mono software usually parks every voice on one channel (often 0 / right), so
// only one SDL side gets energy. If all non-halted enabled oscillators share the
// same CA0, mirror that side onto both L and R.
//
// Stereo software also has moments when every running oscillator is on one
// side (a rest on the other side, a voice freed). Mirroring those moments
// throws the whole mix to the centre and back, many times a second. So once
// both sides have been seen running, mirroring stays off until
// STEREO_HOLD_SECONDS of emulated time pass with only one side (or nothing)
// running. A real stereo card never mirrors.
static constexpr uint32_t STEREO_HOLD_SECONDS = 5;

static void ensoniq_mirror_mono_to_stereo(ensoniq_state_t *st, int16_t *frame) {
    static_assert(ensoniq_state_t::CHANNELS == 2);

    const int oscs = st->chip->get_oscsenabled();
    int seen = 0;
    int ca0 = 0;
    for (int o = 0; o < oscs; o++) {
        Oscillator *osc = st->chip->get_oscillator(o);
        if (osc->control & 1) {
            continue; // halted
        }
        const int osc_ca0 = (osc->control >> 4) & 1;
        if (seen == 0) {
            ca0 = osc_ca0;
            seen = 1;
        } else if (osc_ca0 != ca0) {
            // true stereo — leave L/R alone, now and for a while
            st->stereo_hold_until_c14m = st->next_slot_c14m
                + STEREO_HOLD_SECONDS * st->clock->get_c14m_per_second();
            return;
        }
    }
    if (st->next_slot_c14m < st->stereo_hold_until_c14m) {
        return; // stereo software between notes on one side
    }
    if (seen == 0) {
        return; // silence
    }

    // Same flip as ES5503::generate_samples: odd→L(0), even→R(1).
    const int live = ca0 ^ 1;
    frame[0] = frame[1] = frame[live];
}

// Resample staged DOC stereo frames to the host device rate and hand them to SDL
// in a single Put (normally once per video frame). Feeding SDL small chunks at
// the raw DOC rate (e.g. 27117 Hz) made SDL's internal chunk resampler glitch
// audibly, so the stream runs 1:1 at the device rate and we do the rate
// conversion here. Staging/resample counts are in frames; buffers are interleaved
// [L,R,L,R,...].
static void ensoniq_flush_sdl_staging(ensoniq_state_t *st) {
    if (!st->stream || !st->sdl_staging || st->sdl_staging_count == 0) {
        return;
    }

    constexpr int ch = ensoniq_state_t::CHANNELS;
    const uint32_t src_n = st->sdl_staging_count; // DOC frames
    const uint32_t src_rate = st->sdl_staging_rate;
    const uint32_t dst_rate = st->sdl_device_rate ? st->sdl_device_rate : 48000;
    if (src_rate == 0 || dst_rate == 0 || !st->sdl_resample_buf) {
        st->sdl_staging_count = 0;
        return;
    }

    const int queued_now = SDL_GetAudioStreamQueued(st->stream);

    // During a macOS window resize the host queue stops draining while the
    // tracking timer keeps generating a frame of DOC audio. The ±0.5% trim
    // below cannot absorb a full extra frame every tick, so the queue grows
    // for the whole drag and playback stays late after the mouse is released.
    // Once the host is already holding ~100ms, drop this frame. Oscillator
    // state was already advanced in catch-up. Same idea as the speaker
    // MAX_QUEUE skip.
    // On the web one callback can take 43 ms or more. A cap of at least three
    // callback buffers leaves room for the normal queue.
    const int callback_bytes = (int)(st->sdl_callback_frames * ch * sizeof(int16_t));
    const int cap_bytes = std::max((int)((uint64_t)dst_rate * (uint32_t)ch * sizeof(int16_t) * 100 / 1000),
                                   3 * callback_bytes);
    if (cap_bytes > 0 && queued_now > cap_bytes) {
        st->sdl_staging_count = 0;
        st->resample_pos = 0.0;
        return;
    }

    // Keep ~60ms queued. The device callback pulls a whole buffer at once (e.g.
    // 1024 frames); if the queue dips below that, the callback pads with silence,
    // which is an audible dropout. Prefill on (re)start, then trim the resample
    // ratio ±0.5% to hold the target depth.
    // On the web the callback runs on the video frame thread, so it can't drain
    // the queue during a long frame. One callback buffer plus one video frame is
    // enough there.
    const uint32_t web_frames = st->sdl_callback_frames ? st->sdl_callback_frames + dst_rate / 60 : 0;
    const int target_bytes = (int)((web_frames ? web_frames : dst_rate * 60 / 1000) * ch * sizeof(int16_t));
    if (queued_now == 0) {
        uint32_t pre = web_frames ? web_frames : dst_rate / 20; // Startup reserve, in frames.
        if (pre > ensoniq_state_t::SDL_STAGING_CAP) pre = ensoniq_state_t::SDL_STAGING_CAP;
        std::memset(st->sdl_resample_buf, 0, pre * ch * sizeof(int16_t));
        SDL_PutAudioStreamData(st->stream, st->sdl_resample_buf, (int)(pre * ch * sizeof(int16_t)));
    }
    double err = (double)(target_bytes - queued_now) / (double)target_bytes;
    if (err > 1.0) err = 1.0;
    if (err < -1.0) err = -1.0;
    const double ratio = 1.0 + 0.005 * err;

    // Linear resample DOC→device; fractional read position carries across frames.
    const double step = (double)src_rate / ((double)dst_rate * ratio);
    uint32_t out_n = 0; // output frames
    const uint32_t out_cap = ensoniq_state_t::SDL_STAGING_CAP;
    double pos = st->resample_pos;

    while (out_n < out_cap && pos < (double)src_n) {
        const uint32_t i0 = (uint32_t)pos;
        const double frac = pos - (double)i0;
        const uint32_t i1 = (i0 + 1 < src_n) ? i0 + 1 : i0;
        for (int c = 0; c < ch; c++) {
            const int16_t s0 = st->sdl_staging[i0 * ch + c];
            const int16_t s1 = st->sdl_staging[i1 * ch + c];
            st->sdl_resample_buf[out_n * ch + c] =
                (int16_t)((double)s0 + ((double)s1 - (double)s0) * frac);
        }
        out_n++;
        pos += step;
    }
    st->resample_pos = pos - (double)src_n;
    if (st->resample_pos < 0.0) {
        st->resample_pos = 0.0;
    }

    if (out_n > 0) {
        SDL_PutAudioStreamData(st->stream, st->sdl_resample_buf,
                               (int)(out_n * ch * sizeof(int16_t)));
    }
    st->sdl_staging_count = 0;
}

// The request register and the IRQ pin change at different times. A scan
// presentation reaches the pin 21 master clocks later, an $E0 answer after
// 24. Round the half tick up on the 14M rail. Both delays fit within one
// DOC slot, so at most one transition can be pending.
static constexpr uint64_t DOC_IRQ_EVENT = 0x444f4349; // DOCI

static void drive_doc_irq(uint64_t, void *user) {
    auto *st = static_cast<ensoniq_state_t *>(user);
    st->irq_due_c14m = 0;
    st->irq_control->set_irq(IRQ_ID_SOUNDGLU, st->irq_level);
}

static void schedule_doc_irq(ensoniq_state_t *st, bool level) {
    st->irq_level = level;
    st->irq_due_c14m = st->next_slot_c14m + (level ? 11 : 12);
    if (st->irq_due_c14m <= st->clock->get_c14m()) {
        drive_doc_irq(DOC_IRQ_EVENT, st);
    } else {
        st->clock->c14m.schedule(C14mTicks{st->irq_due_c14m}, drive_doc_irq, DOC_IRQ_EVENT, st);
    }
}

// DOC clock is 7M/8. Do not round down to whole audio frames here:
// CPU transfers, oscillator visits and interrupt presentation interleave.
static void ensoniq_catch_up(ensoniq_state_t *st, uint64_t now_c14m) {
    if (!st->chip) return;

    // An event scheduled by a video cycle inside a running CPU batch may
    // precede the batch's original deadline. Deliver it before the next slot.
    if (st->irq_due_c14m && now_c14m >= st->irq_due_c14m) {
        st->clock->c14m.cancel(DOC_IRQ_EVENT);
        drive_doc_irq(DOC_IRQ_EVENT, st);
    }
    constexpr int ch = ensoniq_state_t::CHANNELS;
    while (now_c14m >= st->next_slot_c14m) {
        const uint8_t sysvol = st->audio_system ? st->audio_system->get_volume() : 6;
        const bool output = st->stream && st->computer->execution_mode == EXEC_NORMAL;
        uint32_t n = 0;
        auto advance_slot = [&](bool clock_bus) {
            auto *frame = st->audio_buffer + n * ch;
            const bool complete = st->chip->clock_slot(frame, sysvol);
            if (clock_bus) st->bus.clock_slot(*st->chip, st->doc_ram, st->next_slot_c14m);
            // Voices may start or stop inside a batch. Use the channel state
            // at this sample's slot, not the state at the end of the batch.
            if (complete) {
                if (output) ensoniq_mirror_mono_to_stereo(st, frame);
                ++n;
            }
            st->next_slot_c14m += 16;
        };
        // Drain the one in-flight transfer and any delayed increment. The CPU
        // cannot queue another transaction during the rest of this catch-up.
        while (st->bus.needs_clock() && now_c14m >= st->next_slot_c14m && n < 256)
            advance_slot(true);
        // A partial scan may still contain audio from before a halt. Finish
        // it normally, then batch complete scans. Leave short runs
        // (including the IRQ-driven one-slot path) in the ordinary loop.
        constexpr uint64_t max_scan_ticks = 34 * 16;
        if (now_c14m >= st->next_slot_c14m + 4 * max_scan_ticks && n < 256) {
            const uint32_t before = n;
            while (n == before) advance_slot(false);
            const uint64_t scan_ticks = (st->chip->get_oscsenabled() + 2) * 16;
            const uint64_t available = now_c14m + 16 - st->next_slot_c14m;
            const uint32_t frames = std::min<uint64_t>(256 - n, available / scan_ticks);
            if (st->chip->advance_halted_frames(st->audio_buffer + n * ch, frames, sysvol)) {
                st->next_slot_c14m += frames * scan_ticks;
                n += frames;
            } else if (st->chip->can_batch_scans()) {
                for (uint32_t i = 0; i < frames; ++i) {
                    auto *frame = st->audio_buffer + n * ch;
                    st->chip->clock_scan(frame, sysvol);
                    // Channel mirroring observes the final refresh slot.
                    st->next_slot_c14m += scan_ticks - 16;
                    if (output) ensoniq_mirror_mono_to_stereo(st, frame);
                    st->next_slot_c14m += 16;
                    ++n;
                }
            }
        }
        while (now_c14m >= st->next_slot_c14m && n < 256)
            advance_slot(false);
        if (!n || !output) continue;

        // Queue DOC frames only — SDL is fed once per frame in generate_ensoniq_frame.
        if (st->sdl_staging) {
            // Output rate depends on the number of enabled oscillators. Flush
            // staged frames when it changes: frames made with 1 oscillator would
            // play 11 times too long at the rate for 32.
            const uint32_t rate = st->chip->calculate_output_rate();
            if (rate != st->sdl_staging_rate) {
                ensoniq_flush_sdl_staging(st);
                st->sdl_staging_rate = rate;
            }
            uint32_t off = 0; // frames into audio_buffer
            while (off < n) {
                uint32_t space = ensoniq_state_t::SDL_STAGING_CAP - st->sdl_staging_count;
                if (space == 0) {
                    // Pathological: more than one max-rate frame queued. Flush rather
                    // than drop (should not happen at 60Hz with 16k staging).
                    ensoniq_flush_sdl_staging(st);
                    space = ensoniq_state_t::SDL_STAGING_CAP;
                }
                uint32_t take = n - off;
                if (take > space) take = space;
                std::memcpy(st->sdl_staging + st->sdl_staging_count * ch,
                            st->audio_buffer + off * ch, take * ch * sizeof(int16_t));
                st->sdl_staging_count += take;
                off += take;
            }
        } else {
            SDL_PutAudioStreamData(st->stream, st->audio_buffer,
                                   (int)(n * ch * sizeof(int16_t)));
        }
    }
}

void sync_ensoniq(ensoniq_state_t *st) {
    ensoniq_catch_up(st, st->clock->get_c14m());
}

// Only change registrations outside clock dispatch. A queued register write
// can enable interrupts on its transfer slot, before the CPU next touches DOC.
static void update_cycle_handler(ensoniq_state_t *st) {
    const bool needed = st->irq_due_c14m || st->bus.can_arm_irq()
                     || !st->chip->can_defer();
    if (needed == st->cycle_handler_active) return;
    if (needed) {
        st->clock->set_cycle_handler([st]() { sync_ensoniq(st); }, st);
    } else {
        st->clock->remove_cycle_handler(st);
    }
    st->cycle_handler_active = needed;
}

//==============================================================================
// Apple IIgs Interface (C03C-C03F)
//==============================================================================

static uint8_t ensoniq_read_C0xx(void *context, uint32_t address) {
    auto *st = static_cast<ensoniq_state_t *>(context);
    const uint64_t now = st->clock->get_c14m();
    ensoniq_catch_up(st, now);
    return st->bus.read(address & 3, now, st->next_slot_c14m);
}

static void ensoniq_write_C0xx(void *context, uint32_t address, uint8_t data) {
    auto *st = static_cast<ensoniq_state_t *>(context);
    const uint64_t now = st->clock->get_c14m();
    ensoniq_catch_up(st, now);
    st->bus.write(address & 3, data, now, st->next_slot_c14m);
    if (address == 0xc03c) st->audio_system->set_volume(data & 15);
    update_cycle_handler(st);
}

void generate_ensoniq_frame(ensoniq_state_t *st) {
    // IRQ-free scans can run a whole video frame between CPU observations.
    sync_ensoniq(st);
    update_cycle_handler(st);
    ensoniq_flush_sdl_staging(st);
}

DebugFormatter * debug_ensoniq(ensoniq_state_t *st) {
    sync_ensoniq(st);
    DebugFormatter *df = new DebugFormatter();
    ES5503 *chip = st->chip;

    df->addLine("Control: %02X Address: %04X  E0: %02X   E1: %02X", 
        st->bus.control,
        st->bus.address,
        chip->get_rege0(), 
        chip->get_rege1()
    );
    //df->addLine("  Sound Data: %02X", st->bus.data);
    //df->addLine("E0: %02X   E1: %02X   E2: %02X", chip->get_rege0(), chip->get_rege1(), 0  /* , chip->get_adc_callback() */ );
    df->addLine("  Queue: %d", SDL_GetAudioStreamQueued(st->stream));

    uint32_t es5503_output_rate = st->chip->calculate_output_rate();
    int numosc = chip->get_oscsenabled();
    df->addLine("OutRate: %u Hz  OSCs: %d", es5503_output_rate, numosc);

    df->addLine("Osc Freq WtSize Ctrl Vol Data WtPtr WtSize Res Acc       Irq");
    for (int o = 0; o < numosc; o++) {
        Oscillator *osc = chip->get_oscillator(o);
        df->addLine(" %2d %04X   %04X  %02X  %02X  %02X   %04X  %02X    %02X  %08X %02X", 
            o, osc->freq, osc->wtsize, osc->control, osc->vol, 
            osc->data, osc->wavetblpointer, osc->wavetblsize, osc->resolution, 
            osc->accumulator, osc->irqpend);
    }
    return df;
}

bool pack_ensoniq_state(ensoniq_state_t *st, std::vector<uint8_t> &out, std::string &err) {
    if (!st || !st->chip) {
        err = "no ensoniq";
        return false;
    }
    sync_ensoniq(st);
    constexpr uint32_t kVersion = 1;
    constexpr size_t kHeaderSize = 16;
    constexpr size_t kOscSize = 24;
    constexpr size_t kBlobSize = kHeaderSize + 32 * kOscSize;
    out.assign(kBlobSize, 0);

    ES5503 *chip = st->chip;
    const uint32_t output_rate = chip->calculate_output_rate();
    std::memcpy(out.data() + 0, &kVersion, 4);
    out[4] = st->bus.control | (st->bus.busy(st->clock->get_c14m()) ? 0x80 : 0);
    out[5] = st->bus.data;
    out[6] = st->bus.address & 0xff;
    out[7] = st->bus.address >> 8;
    out[8] = chip->get_rege0();
    out[9] = chip->get_rege1();
    out[10] = chip->get_oscsenabled();
    out[11] = 0;
    std::memcpy(out.data() + 12, &output_rate, 4);

    for (int o = 0; o < 32; ++o) {
        Oscillator *osc = chip->get_oscillator(o);
        uint8_t *rec = out.data() + kHeaderSize + static_cast<size_t>(o) * kOscSize;
        std::memcpy(rec + 0, &osc->freq, 2);
        std::memcpy(rec + 2, &osc->wtsize, 2);
        rec[4] = osc->control;
        rec[5] = osc->vol;
        rec[6] = osc->data;
        rec[7] = 0;
        std::memcpy(rec + 8, &osc->wavetblpointer, 4);
        rec[12] = osc->wavetblsize;
        rec[13] = osc->resolution;
        rec[14] = osc->irqpend || chip->get_rege0() == (0x41 | (o << 1));
        rec[15] = 0;
        std::memcpy(rec + 16, &osc->accumulator, 4);
        // bytes 20–23 already zero
    }
    return true;
}

void init_ensoniq_slot(computer_t *computer, SlotType_t slot) {
    ensoniq_state_t *st = new ensoniq_state_t();
    
    // Allocate 64KB DOC RAM
    st->doc_ram = new uint8_t[0x10000];
    std::memset(st->doc_ram, 0, 0x10000);

    computer->set_module_state(MODULE_ENSONIQ, st);

    st->audio_system = computer->audio_system;

    // Allocate buffers for interleaved stereo frames (L,R). Cap is in frames;
    // max DOC rate ~298kHz at 59.92 fps ≈ 4972 frames/frame, with headroom.
    constexpr int ch = ensoniq_state_t::CHANNELS;
    st->audio_buffer = new int16_t[16384 * ch];
    st->sdl_staging = new int16_t[ensoniq_state_t::SDL_STAGING_CAP * ch];
    st->sdl_resample_buf = new int16_t[ensoniq_state_t::SDL_STAGING_CAP * ch];
    st->sdl_staging_count = 0;
    st->resample_pos = 0.0;
    
    // Create and initialize ES5503 chip (2 host channels = TN #19 stereo card)
    st->rom03 = computer->platform->id == PLATFORM_APPLE_IIGS_ROM3;
    // Typical cold $E0 values measured on ROM 01 ($F5) and ROM 03 ($FF).
    st->chip = new ES5503(st->rom03 ? 31 : 26);
    st->chip->init(7159090, ch);
    st->chip->set_wave_memory(st->doc_ram);
    st->computer = computer;
    st->clock = computer->clock;
    st->irq_control = computer->irq_control;

    st->chip->set_irq_callback([st](bool state) { schedule_doc_irq(st, state); });
    
    // Register I/O handlers for C03C-C03F
    for (uint32_t i = 0xC03C; i <= 0xC03F; i++) {
        computer->mmu->set_C0XX_write_handler(i, { ensoniq_write_C0xx, st });
        computer->mmu->set_C0XX_read_handler(i, { ensoniq_read_C0xx, st });
    }

    // Calculate frame rate
    st->frame_rate = (double)computer->clock->get_c14m_per_second() / (double)computer->clock->get_c14m_per_frame();
    
    // SDL stream at host device rate; we resample DOC→device once per frame.
    st->sdl_device_rate = st->audio_system->get_device_sample_rate();
#ifdef __EMSCRIPTEN__
    // Query the opened device, not a nominal sample rate: Chrome may choose
    // 16 kHz, where SDL's 1024-frame callback lasts 64 ms.
    SDL_AudioSpec device_spec;
    int callback_frames = 0;
    if (SDL_GetAudioDeviceFormat(st->audio_system->get_audio_device_id(), &device_spec, &callback_frames))
        st->sdl_callback_frames = std::max(0, callback_frames);
#endif
    uint32_t es5503_output_rate = st->chip->calculate_output_rate();
    st->samples_per_frame = (float)es5503_output_rate / st->frame_rate;
    st->samples_accumulated = 0.0f;
    // apply_volume=false: $C03C only divides the DOC mix inside generate_samples,
    // before the int16 clamp. SDL stream gain is a second control and is not used.
    st->stream = st->audio_system->create_stream(st->sdl_device_rate, ch, SDL_AUDIO_S16LE, false);

    // W1 inverts 7M on ROM 00/01. Half a 7M cycle is one 14M tick.
    st->next_slot_c14m = (st->clock->get_c14m() | 15u) + (st->rom03 ? 1 : 0);

    computer->device_frame_dispatcher->registerHandler([st]() {
        generate_ensoniq_frame(st);
        return true;
    });

    computer->register_debug_display_handler(
        "es5503",
        DH_ES5503, // unique ID for this, need to have in a header.
        [st]() -> DebugFormatter * {
            return debug_ensoniq(st);
        }
    );

    computer->register_device_debug(DEVICE_ID_ENSONIQ,
        [st](uint32_t op, const std::vector<uint8_t> & /*req*/,
             std::vector<uint8_t> &reply, std::string &err) {
            if (op != DEVOP_STATE_GET) {
                err = "unsupported op";
                return false;
            }
            return pack_ensoniq_state(st, reply, err);
        });

    computer->register_reset_handler([st](bool) {
        st->chip->reset();
        st->clock->c14m.cancel(DOC_IRQ_EVENT);
        st->irq_due_c14m = 0;
        st->irq_level = false;
        st->irq_control->set_irq(IRQ_ID_SOUNDGLU, false);
        st->stereo_hold_until_c14m = 0;
        st->sdl_staging_count = 0;
        st->resample_pos = 0; // reset clears the stereo hold
        // Re-base the catch-up time so we don't render a backlog after reset.
        st->bus = {};
        update_cycle_handler(st);
        st->next_slot_c14m = (st->clock->get_c14m() | 15u) + (st->rom03 ? 1 : 0);
        return true;
    });
}
