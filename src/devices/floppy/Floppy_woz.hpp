/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "util/woz.hpp"
#include "util/SoundEffect.hpp"
#include "NClock.hpp"
#include "util/media.hpp"
#include "util/mount.hpp"


class EventTimer;
class Woz_Nibblizer;

// Abstract base for floppy drives backed by a WOZ in-memory bit stream.
//
// The WOZ bit-stream model, the angular head position, read/write-pulse
// plumbing, and the mount/unmount/writeback/status path are all identical
// for 5.25 and 3.5 drives. Subclasses differ in:
//
//   - how set_phase()/set_hdsel() affects the drive (5.25 stepper detent
//     vs. 3.5 CA0-2/SEL/LSTRB 16-way status/control selector);
//   - the clock source (CPU cycles on 5.25, video cycles on 3.5);
//   - which WOZ TMAP slot corresponds to the current head position
//     (current_tmap_index(), quarter-track vs. track*2+side).
class Floppy_woz /* : public FloppyDrive */ {

protected:

    static constexpr uint64_t POSITION_FP_SHIFT = 3+4;
    static constexpr uint64_t POSITION_FP_MUL = 8*16;
    static constexpr uint64_t POSITION_FP_MASK = POSITION_FP_MUL - 1;

    struct Position {
        uint64_t pos;
        uint64_t fract;
    };

    SoundEffect *sound_effect;
    NClockII *clock;

    Woz woz;
    // Bit stream for the currently-selected track; nullptr = empty track.
    // Non-const because write_pulse() mutates bits in place.
    woz_track_t *cur_track_ptr = nullptr;

    // Positions use 1/128 cells for bitstreams and 125 ns ticks for flux.
    uint64_t last_cycle = 0;
    uint64_t last_c14m = 0;
    unsigned write_remainder = 0;
    uint64_t read_position = 0;  // where the LSS has consumed bits to
    uint64_t head_position = 0;  // true simulated angular head position
    uint64_t bitstream_remainder = 0; // denominator: base rate × ticks per cell

    static constexpr unsigned MAX_BITS_TO_SIM = 32;
    struct FluxSample { uint32_t tick; uint8_t bit; };
    FluxSample flux_samples[MAX_BITS_TO_SIM];
    unsigned pending_flux = 0;
    uint64_t flux_remainder = 0; // fractional tick numerator, denominator is the base clock rate
    bool on_flux() const { return cur_track_ptr && cur_track_ptr->is_flux(); }
    unsigned advance_flux(uint64_t elapsed);
    void debug_position(DebugFormatter *f);

    bool     enable        = false;  // IWM drive selected (ENABLE'). On 5.25 this
                                     // doubles as motor-on; on 3.5 the spindle is
                                     // separate — see lss_disk_spinning().
    uint8_t  write_protect = 0;

    bool is_mounted = false;
    bool modified   = false;
    media_descriptor *media_d = nullptr;

    uint64_t random_bits = 0x5FCB9E767DC3523A;
    uint32_t windowBits  = 0;

    EventTimer *event_timer = nullptr;
    FILE       *dbglog      = nullptr;

    virtual uint64_t get_current_time() { return clock->get_cycles(); }

    // Angular-preserving track switch. Looks up the new track via
    // current_tmap_index() and rescales the angular head position so disk
    // rotation continues naturally when the new track has a different
    // bit_count (critical for 3.5 variable-length zones; a no-op when
    // lengths match, as they do on 5.25).
    void update_track_ptr();

    // RNG used when four zero bits in a row trip the "fake bit" shim,
    // mirroring real WOZ-unclean track behaviour.
    uint8_t get_random_bit();

    // Hook: which WOZ TMAP slot (0..159) identifies the track currently
    // under the head. 5.25 returns the quarter-track index; 3.5 returns
    // (track_num << 1) | side.
    virtual int current_tmap_index() const = 0;

    // True while the LSS should advance the bit stream (fast_forward /
    // read_pulse / write_pulse). 5.25: same as enable. 3.5: enable plus
    // spindle command and media present.
    virtual bool lss_disk_spinning() const { return enable; }

    void note_spinning_inputs_changed(bool was_spinning) {
        if (!was_spinning && lss_disk_spinning()) {
            last_cycle = get_current_time();
            last_c14m = clock->get_c14m();
        }
    }

public:
    Floppy_woz(SoundEffect *sound_effect, NClockII *clock, EventTimer *event_timer)
        : sound_effect(sound_effect), clock(clock), event_timer(event_timer) {}
    virtual ~Floppy_woz() = default;

    virtual Woz_Nibblizer* make_nibblizer(media_descriptor *media) { return nullptr; };

    // ── FloppyDrive contract: shared across 5.25 and 3.5 ─────────────────
    // Implemented in Floppy_woz.cpp; subclasses override only when behavior
    // differs (e.g. Floppy35_woz mount/status/unmount).
    virtual bool mount(uint64_t key, media_descriptor *media);
    virtual bool unmount(uint64_t key);
    virtual bool writeback();
    virtual drive_status_t status();
    virtual void reset();

    virtual uint8_t read_pulse();
    virtual void    write_pulse(uint8_t bit);

    virtual void set_phase(uint8_t phase, uint8_t onoff) = 0;

    virtual int get_track() = 0;

    virtual bool get_enable() { return enable; }
    virtual void set_enable(bool on) {
        const bool was_spinning = lss_disk_spinning();
        enable = on;
        note_spinning_inputs_changed(was_spinning);
    }

    // Another drive takes over while the controller still asserts /ENBL.
    virtual void deselect_for_other_drive() { set_enable(false); }

    virtual bool is_bitstream_spinning() const { return lss_disk_spinning(); }

    // Advance the head based on elapsed cycles since the previous call;
    // returns how many whole bit cells the LSS should clock through.
    // Nonzero write_cell_ticks selects asynchronous output in C14M ticks.
    virtual uint64_t fast_forward(bool sync_write = false, unsigned write_cell_ticks = 0);

    inline uint8_t get_write_protect() { return write_protect; }

    // 3.5 SEL line (DISKREG bit 7). Base is a no-op so 5.25 can ignore it.
    virtual void set_hdsel(bool on) { (void)on; }

    // Legacy nybble API: unused in the WOZ/LSS path but required by the
    // FloppyDrive interface.
    //virtual void    write_nybble(uint8_t nybble) override { (void)nybble; }
    //virtual uint8_t read_nybble() override { return 0; }

    virtual uint8_t read_sense() = 0;

    // Legacy command-reg shims: intentionally asserts — Floppy_woz drives
    // are always driven through the LSS path in IWM/diskii_controller.
    //uint8_t read_cmd(uint16_t address) override;
    //void    write_cmd(uint16_t address, uint8_t data) override;

    void set_dbglog(FILE *f) { dbglog = f; }

    // Accessors for debugging
    virtual bool get_motor_on() { return enable; }

    virtual int get_side() = 0;

    virtual void debug(DebugFormatter *f) = 0;

    void tick_no_write(uint64_t cells = 1) {
        if (on_flux()) {
            if (pending_flux && cells) {
                pending_flux -= std::min<uint64_t>(pending_flux, cells);
                read_position = flux_samples[pending_flux].tick;
            }
            return;
        }
        read_position += cells * POSITION_FP_MUL;
        if (cur_track_ptr && cur_track_ptr->bit_count > 0) {
            read_position %= cur_track_ptr->bit_count * POSITION_FP_MUL;
        }
    }

    virtual void play_sound(uint64_t sound_effect_id) {
        sound_effect->play(sound_effect_id);
    }

    virtual Position get_pos_head() {
        return {head_position >> POSITION_FP_SHIFT, head_position & POSITION_FP_MASK};
    }

    virtual Position get_pos_read() {
        return {read_position >> POSITION_FP_SHIFT, read_position & POSITION_FP_MASK};
    }

};
