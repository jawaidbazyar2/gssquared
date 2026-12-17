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

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <iostream>

#include "Floppy_woz.hpp"
#include "util/DebugFormatter.hpp"
//#include "devices/diskii/diskii_fmt.hpp"
#include "util/SoundEffectKeys.hpp"
#include "util/woz_nibblizer.hpp"

// ───────────────────────────── mount/unmount/writeback ─────────────────────────

bool Floppy_woz::mount(uint64_t key, media_descriptor *media_in) {
    if (is_mounted) {
        unmount(key);
    }

    int rc = 0;
    if (media_in->media_type == MEDIA_WOZ) {
        rc = woz.load(media_in->filename);
    } else {
        auto nibblizer = make_nibblizer(media_in);
        if (!nibblizer) return false;
        rc = nibblizer->import_block_image(woz, media_in);
    }
 //                : woz.import_from_media(media_in);
 
    if (rc != 0) {
        fprintf(stderr, "Floppy_woz: failed to load/import '%s'\n",
                media_in->filename.c_str());
        is_mounted = false;
        return false;
    }

    read_position = 0;
    head_position = 0;
    last_cycle    = get_current_time();
    pending_flux = 0;
    flux_remainder = 0;
    cur_track_ptr = nullptr;

    update_track_ptr();

    if (woz.image().has_flux) media_in->write_protected = true;
    write_protect = media_in->write_protected;
    is_mounted    = true;
    media_d       = media_in;
    modified      = false;

    play_sound(SE_SHUGART_CLOSE);

    advance_per_cycle = head_advance_per_cycle();

    std::cout << "Floppy_woz: mounted " << media_in->filestub << std::endl;
    return true;
}

bool Floppy_woz::unmount(uint64_t key) {
    //(void)key;
    // Reset WOZ image to a clean blank state.
    woz = Woz{};
    cur_track_ptr = nullptr;

    read_position = 0;
    head_position = 0;
    last_cycle    = 0;
    // Recomputed lazily by fast_forward() against the now-blank Woz (whose
    // optimal_bit_timing is the standard default), so an empty spinning
    // drive keeps clocking noise bits at a sane rate.
    advance_per_cycle = 0;

    is_mounted = false;
    media_d    = nullptr;
    modified   = false;

    play_sound(SE_SHUGART_OPEN);
    return true;
}

bool Floppy_woz::writeback() {
    if (!media_d || woz.image().has_flux) return false;

    // MEDIA_NYBBLE means the mount source was a 143K block image
    // (.do/.po/.dsk): decode the in-memory WOZ bit stream back into a raw
    // disk_image_t and rewrite the file in place. For native WOZ images
    // just save as WOZ2.
    // TODO: we should dealloc the nibblizer here on exit
    std::cout << "Floppy_woz: writing back disk image " << media_d->filename
              << " (media_type=" << media_d->media_type << ")" << std::endl;

    if ((media_d->media_type == MEDIA_NYBBLE) || (media_d->media_type == MEDIA_BLK)) {
        auto nibblizer = make_nibblizer(media_d);
        if (!nibblizer) return false;
        std::cout << "Floppy_woz: writing back block disk image" << std::endl;
        int rc = nibblizer->export_block_image(woz, media_d);
        if (rc != 0) {
            fprintf(stderr, "Floppy_woz: block export failed for '%s'\n",
                    media_d->filename.c_str());
            return false;
        }
#if 0
        disk_image_t out{};
        if (woz.export_to_disk_image(out, media_d->interleave) != 0) {
            fprintf(stderr,
                    "Floppy_woz: WOZ->block export had decode errors for '%s'; "
                    "writing partial result\n",
                    media_d->filename.c_str());
            // Fall through and write whatever was recovered, matching
            // Floppy525::writeback()'s always-write behaviour.
        }
        if (!write_disk_image_po_do(media_d, out)) {
            fprintf(stderr, "Floppy_woz: block writeback failed for '%s'\n",
                    media_d->filename.c_str());
            return false;
        }
#endif    
    } else {
        std::cout << "Floppy_woz: writing back WOZ disk image" << std::endl;
        int rc = woz.save(media_d->filename);
        if (rc != 0) {
            fprintf(stderr, "Floppy_woz: writeback failed for '%s'\n",
                    media_d->filename.c_str());
            return false;
        }
    }

    modified = false;
    return true;
}

// ───────────────────────────── status / reset ─────────────────────────────────

drive_status_t Floppy_woz::status() {
    if (is_mounted) {
        return {is_mounted, media_d->filestub, enable, get_track(), modified,
                media_d->write_protected};
    }
    return {is_mounted, "", enable, get_track(), modified, false};
}

void Floppy_woz::reset() {
    enable = false;
}

// ───────────────────────────── track / bit stream helpers ────────────────────

void Floppy_woz::update_track_ptr() {
    auto *next = woz.get_track_ptr(current_tmap_index());
    if (next == cur_track_ptr) return;

    // Preserve the revolution fraction even when the position units change.
    auto length = [](const woz_track_t *track) -> uint64_t {
        if (track && track->is_flux()) return track->transitions.back();
        return (track && track->bit_count ? track->bit_count : 51200) * POSITION_FP_MUL;
    };
    const uint64_t old_length = length(cur_track_ptr);
    head_position = (__uint128_t(head_position % old_length) * length(next)) / old_length;
    cur_track_ptr = next;
    read_position = head_position;
    pending_flux = 0;
}

unsigned Floppy_woz::advance_flux(uint64_t elapsed) {
    const auto &times = cur_track_ptr->transitions;
    const uint32_t revolution = times.back();
    const uint32_t nominal = woz.image().info.optimal_bit_timing;
    // Flux intervals are measured in 125 ns ticks. Use the machine's
    // base rate even on the CPU rail so accelerated 5.25" drives still
    // follow CPU speed. Carry the fraction across polls and revolutions.
    constexpr uint64_t ticks_per_second = 8'000'000;
    const uint64_t rate = clock->get_vid_cycles_per_second();
    const uint64_t scaled = elapsed * ticks_per_second + flux_remainder;
    const uint64_t ticks = scaled / rate;
    flux_remainder = scaled % rate;
    head_position = (head_position + ticks) % revolution;
    pending_flux = 0;
    if (!ticks) return 0;

    // Work backwards from the head, keeping only the newest 32 samples.
    // This bounds catch-up even after many rotations or inside a long gap.
    uint32_t cursor = head_position ? head_position : revolution;
    auto end = std::lower_bound(times.begin(), times.end(), cursor);
    uint64_t age = 0;
    while (age < ticks) {
        const uint32_t start = end == times.begin() ? 0 : end[-1];
        const uint32_t gap = *end - start;
        const uint32_t cells = std::max<uint64_t>(1, (uint64_t(gap) + nominal / 2) / nominal);
        const uint32_t width = gap / cells;
        const uint32_t extra = gap % cells;
        // The first 'extra' cells get one more tick. The last sample
        // coincides with the transition, including at the index hole.
        const uint32_t offset = cursor - start;
        const uint32_t completed = offset < extra * (width + 1)
            ? offset / (width + 1) : (offset - extra) / width;
        for (uint32_t i = completed; i; --i) {
            const uint32_t sample = start + i * width + std::min(i, extra);
            if (age + cursor - sample >= ticks) return pending_flux;
            flux_samples[pending_flux++] = {sample == revolution ? 0u : sample, uint8_t(i == cells)};
            if (pending_flux == MAX_BITS_TO_SIM) return pending_flux;
        }
        age += cursor - start;
        cursor = start ? start : revolution;
        if (end == times.begin()) end = times.end();
        --end;
    }
    return pending_flux;
}

void Floppy_woz::debug_position(DebugFormatter *f) {
    if (on_flux()) {
        f->addLine("Flux ticks: Head %llu  Read %llu  Revolution %u",
                   (unsigned long long)head_position, (unsigned long long)read_position,
                   cur_track_ptr->transitions.back());
        return;
    }
    f->addLine("Track Bits: %u", cur_track_ptr ? cur_track_ptr->bit_count : 0);
    Position head = get_pos_head(), read = get_pos_read();
    f->addLine("Head Position: %llu.%llu", head.pos, head.fract);
    f->addLine("Read Position: %llu.%llu", read.pos, read.fract);
}

uint64_t Floppy_woz::fast_forward(/* uint64_t now */) {
    uint64_t now = get_current_time(); // use our own clock.
    uint64_t elapsed = now - last_cycle;
    last_cycle = now;

    if (!lss_disk_spinning()) {
        return 0;  // disk is not spinning
    }

    if (on_flux()) return advance_flux(elapsed);

    // Bound LSS catch-up work. While the motor is on but no IWM register
    // accesses are happening, head_position keeps advancing but read_position
    // is frozen (only read_pulse/write_pulse move it). When the CPU finally
    // pokes the IWM, the lag can be tens of thousands of bits, and we'd
    // burn that many LSS iterations on output nobody will ever see. The
    // LSS only has a few bits of effective state (data_register=8,
    // internal_data_register=8, sequencer_state=1, windowBits' 4-zero
    // detector=4, async_shift_reg=8); once we've fed it more than ~16
    // bits, all prior history is gone. So when the lag exceeds this cap
    // we snap read_position forward to leave a warm-up window in front
    // of the head and discard the rest. The IWM2 fast_forward_impl loop
    // drives one bit per iteration, so after MAX_BITS_TO_SIM iterations
    // read_position catches up to the current bit cell.

    // advance_per_cycle is normally (re)computed at mount time, but a drive
    // can spin with NO media mounted — a real spindle turns regardless, and
    // the read chain sees noise (the no-track branch below synthesizes
    // random bits). Left at its initial 0, an empty drive's head would never
    // advance, the LSS would never clock, and firmware that runs the IWM
    // write-handshake protocol against an empty drive (the IIgs ROM03 POST
    // disk self-test does exactly this) polls a handshake bit that can never
    // update. A fresh/blank Woz's optimal_bit_timing defaults to the
    // standard 5.25 value (32), so the subclass hook is safe to call while
    // unmounted.
    if (advance_per_cycle == 0) {
        advance_per_cycle = head_advance_per_cycle();
    }

    // Always advance head_position so angular position stays consistent,
    // including across no-track periods. update_track_ptr() rescales /
    // modulos head_position when a track later becomes available.
    head_position += (elapsed * advance_per_cycle);

    if (!cur_track_ptr || cur_track_ptr->bit_count == 0) {
        // No track under the head: read_pulse() will synthesize random
        // bits for the LSS. read_position doesn't wrap in this state
        // (read_pulse skips the modulo when bit_count==0), so we just
        // measure raw lag and apply the same cap.
        uint64_t bits_to_sim = (head_position >> POSITION_FP_SHIFT) - (read_position >> POSITION_FP_SHIFT);
        if (bits_to_sim > MAX_BITS_TO_SIM) {
            read_position = ((head_position >> POSITION_FP_SHIFT) - MAX_BITS_TO_SIM) * POSITION_FP_MUL;
            bits_to_sim = MAX_BITS_TO_SIM;
        }
        return bits_to_sim;
    }

    uint64_t track_bits = cur_track_ptr->bit_count;

    // Derive the number of whole bit cells to simulate from the fractional
    // positions already accumulated. Using (head_fp >> 3) - (read_fp >> 3)
    // is critical: head_position may be mid-cell, and naive elapsed/4 would
    // permanently skip bits on a straddling boundary. The modulo collapses
    // multi-rotation lag (LSS state can't tell the difference).
    uint64_t bits_to_sim =
        ((head_position >> POSITION_FP_SHIFT) - (read_position >> POSITION_FP_SHIFT)) % track_bits;

    if (bits_to_sim > MAX_BITS_TO_SIM) {
        uint64_t head_bit = (head_position >> POSITION_FP_SHIFT) % track_bits;
        uint64_t snap_bit =
            (head_bit + track_bits - MAX_BITS_TO_SIM) % track_bits;
        read_position = snap_bit * POSITION_FP_MUL;
        bits_to_sim = MAX_BITS_TO_SIM;
    }
    return bits_to_sim;
}

uint8_t Floppy_woz::get_random_bit() {
    random_bits = (random_bits << 1) | (random_bits >> 63);
    return random_bits & 1;
}

uint8_t Floppy_woz::read_pulse() {
    uint8_t bit;
    if (!lss_disk_spinning() || !cur_track_ptr || cur_track_ptr->bit_count == 0) {
        bit = 0;  // Randomized below via the 4-zero-bit window check.
    } else if (on_flux()) {
        bit = pending_flux ? flux_samples[pending_flux - 1].bit : 0;
    } else {
        uint64_t track_bits  = cur_track_ptr->bit_count;
        uint64_t bi          = (read_position >> POSITION_FP_SHIFT) % track_bits;
        uint64_t byte_idx    = bi >> 3;
        uint64_t bit_in_byte = bi & 7;
        size_t   need_bytes  = (static_cast<size_t>(track_bits) + 7) / 8;
        //uint16_t track_size = cur_track_ptr->bits.size();
        /* if (byte_idx < cur_track_ptr->bits.size() &&
            cur_track_ptr->bits.size() >= need_bytes) { */
        if (bi < cur_track_ptr->bit_count) {
            bit = (cur_track_ptr->bits[byte_idx] >> (7 - static_cast<int>(bit_in_byte))) & 1;
        } else {
            bit = 0;  // WOZ metadata vs. buffer inconsistency: synthesize.
        }
    }

    windowBits = (windowBits << 1) | bit;
    if ((windowBits & 0x0F) == 0) {
        // Four consecutive zeros: hand the LSS a random fake bit.
        bit = get_random_bit();
    }
    tick_no_write();
    return bit;
}

void Floppy_woz::write_pulse(uint8_t bit) {
    if (!write_protect && lss_disk_spinning() && cur_track_ptr && cur_track_ptr->bit_count > 0) {
        uint64_t track_bits  = cur_track_ptr->bit_count;
        uint64_t bi          = (read_position >> POSITION_FP_SHIFT) % track_bits;
        uint64_t byte_idx    = bi >> 3;
        uint64_t bit_in_byte = bi & 7;
        size_t   need_bytes  = (static_cast<size_t>(track_bits) + 7) / 8;
        /* if (byte_idx < cur_track_ptr->bits.size() &&
            cur_track_ptr->bits.size() >= need_bytes) { */
        if (bi < cur_track_ptr->bit_count) { // WOZ metadata vs. buffer inconsistency, disregard.
            uint8_t mask = static_cast<uint8_t>(1u << (7 - static_cast<int>(bit_in_byte)));
            if (bit & 1) cur_track_ptr->bits[byte_idx] |= mask;
            else         cur_track_ptr->bits[byte_idx] &= static_cast<uint8_t>(~mask);
            modified = true;
        }
    }
    tick_no_write();
}

// ───────────────────────────── unused cmd shims ──────────────────────────────

/* uint8_t Floppy_woz::read_cmd(uint16_t address) {
    (void)address;
    assert(false && "Floppy_woz::read_cmd is not used in the IWM/LSS path");
    return 0;
}

void Floppy_woz::write_cmd(uint16_t address, uint8_t data) {
    (void)address;
    (void)data;
    assert(false && "Floppy_woz::write_cmd is not used in the IWM/LSS path");
} */
