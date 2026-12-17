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

#include <cstdint>
#include <cstdio>

#include "Floppy35_woz.hpp"
#include "util/woz_nibblizer_35.hpp"

// ─── Mount policy (3.5 = WOZ-only in Phase 1) ──────────────────────────────

bool Floppy35_woz::mount(uint64_t key, media_descriptor *media_in) {
    // Phase 1: only native WOZ images for 3.5 drives. Block/raw
    // containers (.po, .2mg, ...) are a follow-up task.
    if ((media_in->media_type != MEDIA_WOZ) && (media_in->media_type != MEDIA_BLK)) {
        fprintf(stderr,
                "Floppy35_woz: supports only WOZ or BLOCK media '%s' (type=%d)\n",
                media_in->filename.c_str(), (int)media_in->media_type);
        return false;
    }

    if (!Floppy_woz::mount(key, media_in)) return false;

    // after mount (if it was a Woz) make sure is 800k disk type.
    // Sanity-check the WOZ disk_type byte (1 = 5.25", 2 = 3.5").
    // Only warn rather than refuse: some community tools have been known
    // to mis-tag 3.5 images, and the bit stream itself is what matters.
    if ((media_in->media_type == MEDIA_WOZ) && (woz.image().info.disk_type != 2)) {
        // only 800K images are supported.
        fprintf(stderr,
                "Floppy35_woz: warning — WOZ INFO disk_type=%d (expected 2 for 3.5)\n",
                (int)woz.image().info.disk_type);
        is_mounted = false;
        return false;
    }

    disk_in_place = true;
    disk_switched = false;

    // Start at track 0 side 0; angular position irrelevant at mount time.
    // TODO: should not reset track or side here.
    track_num = 0;
    stepping_cycles_end = track0_cycles_end = 0;
    side      = 0;
    track_side_changed();

    refresh_sense();
    return true;
}

bool Floppy35_woz::unmount(uint64_t key) {
    disk_in_place = false;
    motor_on      = false;
    disk_switched = true;

    update_spinning();
    refresh_sense();
    return Floppy_woz::unmount(key);
}

// status is different because there is a separate motor_on status
drive_status_t Floppy35_woz::status() {
    if (is_mounted) {
        return {is_mounted, media_d->filestub, motor_on, get_track(), modified,
                media_d->write_protected};
    }
    return {is_mounted, "", motor_on, get_track(), modified, false};
}

// ─── Phase / HDSEL / LSTRB state plumbing ──────────────────────────────────

void Floppy35_woz::set_phase(uint8_t phase, uint8_t onoff) {
    // IWM2 pushes all four switch lines through set_phase() keyed by
    // the IWM switch index (0 = CA0, 1 = CA1, 2 = CA2, 3 = LSTRB).
    // See IWM_Drive.hpp for the iwm_switch_t enum definition.
    
    //fprintf(dbglog, "[%llu] 3.5 set_phase: %d %d\n", clock->get_vid_cycles(), phase, onoff);

    bool lstrb_rise = false;

    switch (phase) {
        case 0: ca0 = onoff; break;
        case 1: ca1 = onoff; break;
        case 2: ca2 = onoff; break;
        case 3:
            lstrb_rise = ((lstrb == 0) && (onoff == 1));
            lstrb = onoff;
            break;
        default: return;  // ENABLE/SELECT/Q6/Q7 are not our lines
    }

    // Control table is latched on the LSTRB off->on edge. We run the
    // selected function once per rising strobe and ignore the falling
    // edge; the ROM always toggles LSTRB+1 / LSTRB back to off which
    // matches hardware.
    if (lstrb_rise) {
        trigger_control();
    }

    refresh_sense();
}

void Floppy35_woz::motor_off_callback(uint64_t cycles, void *userData) {
    Floppy35_woz *floppy = static_cast<Floppy35_woz *>(userData);
    floppy->motor_on = false;
    floppy->ready_cycles_end = 0;
    floppy->disk_ready = false;
    floppy->stepping_cycles_end = 0;
    floppy->update_spinning();
    floppy->refresh_sense();
}

void Floppy35_woz::schedule_motor_off() {
    clock->c14m.schedule_after(C14mTicks{clock->get_c14m_per_second() / 2},
                               motor_off_callback, instanceID, this);
}

// 60 pulses per revolution makes the pulse frequency in Hz equal to RPM.
// Use the spindle clock even on unformatted tracks. Accumulate fractional
// pulses so neither polling frequency nor a zone change resets the phase.
uint8_t Floppy35_woz::sample_tachometer() {
    if (!motor_on) return 0;
    static constexpr uint16_t rpm[] = {394, 429, 472, 525, 590};
    const uint64_t now = clock->get_vid_cycles();
    const uint64_t rate = clock->get_vid_cycles_per_second();
    tach_phase = (tach_phase + (now - tach_last_cycle) * rpm[track_num / 16]) % rate;
    tach_last_cycle = now;
    return tach_phase * 2 >= rate;
}

// ─── 16-way status decode (CA2|CA1|CA0|SEL) ────────────────────────────────

void Floppy35_woz::refresh_sense() {
    // Status semantics mirror NeilA235Floppy.md lines 386..434 but use
    // the natural CA2|CA1|CA0|SEL ordering instead of the scrambled
    // SEL35 "Param" encoding. Bit 0 = 1 generally means the negative
    // condition (drive empty / motor off / not at track 0 / ...), as
    // documented at the foot of the status table.
    uint8_t out = 0;
    const uint64_t now = clock->get_vid_cycles();
    update_timers(now);
    switch (select_index()) {
        case 0b0000:  // step direction: 0 = inward, 1 = outward
            out = step_dir ? 1 : 0;
            break;
        case 0b0001:  // disk-in-place: 0 = present, 1 = empty
            out = disk_in_place ? 0 : 1;
            break;
        case 0b0010:  // STEP pulse: 0 = active, 1 = done
            out = now >= stepping_cycles_end;
            break;
        case 0b0011:  // write-protect: 0 = WP, 1 = writable
            out = write_protect ? 0 : 1;
            break;
        case 0b0100:  // motor on: 0 = spinning, 1 = off
            out = motor_on ? 0 : 1;
            break;
        case 0b0101:  // at track 0: 0 = at T0, 1 = elsewhere
            out = track_num != 0 || now < track0_cycles_end;
            break;
        case 0b0110:  // disk-switched: 0 = user ejected, 1 = not ejected
        // TODO: the documentation may be wrong here. This is "normal sense" and it seems to be working..
            out = disk_switched ? 1 : 0; // reversed sense.
            break;
        case 0b0111:  // tachometer
            out = sample_tachometer();
            break;
        case 0b1000:  // instantaneous lower-head data: reading also
                   // latches side = 0 per the Neil Parker note that
                   // sampling this selector configures the active head.
            if (side != 0) {
                side = 0;
                track_side_changed();
            }
            out = 0;  // raw track bit unavailable at status-read time
            break;
        case 0b1001:  // instantaneous upper-head data: latches side = 1
            if (side != 1) {
                side = 1;
                track_side_changed();
            }
            out = 0;
            break;
        case 0b1100:  // number of sides: 0 = SS, 1 = DS
            out = double_sided ? 1 : 0;
            break;
        case 0b1101:  // disk-ready-for-reading. Stubbed to 0 = ready so
                   // firmware's READYT wait loop returns immediately.
           
            out = disk_ready ? 0 : 1;
            break;
        case 0b1111:  // drive installed: 0 = connected
            out = 0;
            break;
        default:
            // Reserved / undocumented selector — ground it.
            out = 0;
            break;
    }
    //fprintf(dbglog, "[%llu] 3.5 sense_out: %X (%s) = %d\n", clock->get_vid_cycles(), select_index(), statusNames[select_index()], out);
    sense_out = out;
}

// ─── 16-way control-strobe decode (CA2|CA1|CA0|SEL) ────────────────────────

void Floppy35_woz::trigger_control() {
    // Control semantics mirror NeilA235Floppy.md lines 460..475 but use
    // the natural CA2|CA1|CA0|SEL ordering.
    if (enable == false) return;

    switch (select_index()) {
        // CA2 CA1 CA0 SEL
        case 0b0000:  // set step direction inward (toward higher tracks)
            step_dir = 0;
            break;
        case 0b1000:  // set step direction outward (toward lower tracks)
            step_dir = 1;
            break;
        case 0b1001:  // reset disk-switched flag (firmware clears the
                      // "user ejected while mounted" latch here)
            disk_switched = false;
            break;
        case 0b0010: {  // step one track in the current direction
            int new_track = track_num + (step_dir ? -1 : +1);
            if (new_track < 0)  new_track = 0;
            if (new_track > 79) new_track = 79;
            if (new_track != track_num) {
                const uint64_t now = clock->get_vid_cycles();
                const bool zone_change = new_track / 16 != track_num / 16;
                if (zone_change) sample_tachometer(); // finish the old speed interval
                ready_cycles_end = now + (zone_change ? 5000 : 1000);
                disk_ready = false;

                // Approximate video ticks from IWMTest 04 and 0A. The STEP
                // pulse ends well before the track-zero sensor asserts.
                // Repeated outward strobes at zero must not restart the delay.
                stepping_cycles_end = now + 32;
                if (new_track == 0) track0_cycles_end = now + 6000;
                track_num = new_track;
                track_side_changed();
            }
            break;
        }
        case 0b0100: { // spindle motor on
            if (!motor_on) {
                last_cycle = get_current_time();
                tach_last_cycle = last_cycle;
                tach_phase = 0;
            }
            motor_on = true;
            clock->c14m.cancel(instanceID); // cancel any pending motor off event
            update_spinning();
            ready_cycles_end = clock->get_vid_cycles() + 5000; disk_ready = false;
        }
            break;
        case 0b1100: { // spindle motor off
            motor_on = false;
            update_spinning();
            ready_cycles_end = 0;
            disk_ready = false;
        }
            break;
        case 0b1110:  // eject disk: Phase 1 flags only, no auto-unmount
            disk_in_place = false;
            disk_switched = true;
            break;
        default:
            // Unknown / reserved control selector — ignore.
            break;
    }
    //fprintf(dbglog, "[%llu] 3.5 control_out: %X (%s)\n", clock->get_vid_cycles(), select_index(), controlNames[select_index()]);
    refresh_sense();
}

// ─── Track/side/spin helpers ───────────────────────────────────────────────

void Floppy35_woz::track_side_changed() {
    // Delegates to the base class, which handles the angular-preserving
    // re-wrap needed for 3.5's variable-length zones.
    update_track_ptr();
}

// TODO: eliminate this, it literally does nothing.
void Floppy35_woz::update_spinning() {
    
    /* const bool should_spin = enable && motor_on && disk_in_place;
    // Go through the base Floppy_woz::set_enable() so the cycle baseline
    // is reset on spin-up — otherwise the first fast_forward() would
    // replay a huge idle gap as random bits.
    Floppy_woz::set_enable(should_spin); */
}


Woz_Nibblizer* Floppy35_woz::make_nibblizer(media_descriptor *media) {
    return new Woz_Nibblizer_35();
}
