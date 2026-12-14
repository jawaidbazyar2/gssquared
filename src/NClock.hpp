/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <cstdint>
#include "ui/MainAtlas.hpp" 
#include "devices/displaypp/VideoScannerII.hpp"
#include "PlatformIDs.hpp"
#include "util/ClockRail.hpp"
#include "util/DebugFormatter.hpp"
#include <functional>

// Max CPU cycles per 14M tick in ludicrous (auto) mode (~229 MHz).
static constexpr uint32_t LUDICROUS_CPU_PER_14M_MAX = 20;
static constexpr uint32_t LUDICROUS_CPU_PER_14M_MIN = 2;

typedef enum {
    CLOCK_FREE_RUN = 0,
    CLOCK_1_024MHZ,
    CLOCK_2_8MHZ,
    CLOCK_7_159MHZ,
    CLOCK_14_3MHZ,
    NUM_CLOCK_MODES,
    INVALID_CLOCK_MODE = -1
} clock_mode_t;

enum clock_set_t {
    CLOCK_SET_US = 0,
    CLOCK_SET_PAL,
    NUM_CLOCK_SETS
};

enum cycle_type_t {
    CYCLE_TYPE_SYNC = 0,
    CYCLE_TYPE_FAST_ROM = 1,
    CYCLE_TYPE_FAST = 2,
    CYCLE_TYPE_REFRESH = 3,
};

class NClock {
 
protected:

    typedef struct {
        uint64_t hz_rate;                   // really just informational
        uint64_t c14M_per_second;           // primarily used by sound systems, the precise 14M clock rate.
        uint64_t cycles_per_frame;          // for VideoScanner, Mouse - precise number of CPU cycles per frame.
        uint64_t c_14M_per_cpu_cycle;       // helps tie CPU clock to 14M clock.
        uint64_t extra_per_scanline;        // this is the "stretched" cycle to keep video scanner in sync with CRT horizontal scan freq.
        uint64_t cycles_per_scanline;       // number CPU cycles per scanline.
        uint64_t c14M_per_frame;            // either 238944 (US) or 284544 (PAL)
        uint64_t us_per_frame_even;         // nanoseconds per frame (historical name)
        uint64_t us_per_frame_odd;          // nanoseconds per frame (historical name)
        uint64_t vid_cycles_per_frame;      // number of video cycles per frame.
        uint64_t vid_cycles_per_second;     // number of video cycles per second.

    } clock_mode_info_t;

    clock_mode_info_t us_clock_mode_info[NUM_CLOCK_MODES] = {
        { 14'318'180, 14318180, 238420, 1, 0, 912, 238944, 16688154, 16688155, 17030, 1020484 }, // cycle times here are fake.
        { 1'020'484, 14318180, 17030, 14, 2, 65, 238944, 16688154, 16688155, 17030, 1020484 },
        { 2'857'370, 14318180,  47684, 5, 2, 182, 238944, 16688154, 16688155, 17030, 1020484 },
        { 7'143'390, 14318180, 119210, 2, 2, 455, 238944, 16688154, 16688155, 17030, 1020484 },
        { 14'286'780, 14318180, 238420, 1, 2, 912, 238944, 16688154, 16688155, 17030, 1020484 }
    };
    
    clock_mode_info_t pal_clock_mode_info[NUM_CLOCK_MODES] = {
        { 14'250'450, 14250450, 283920, 1, 0, 912, 284544, 19967369, 19967370, 20280, 1015657 }, // cycle times here are fake.
        { 1'015'657, 14250450,  20280, 14, 2, 65, 284544, 19967369, 19967370, 20280, 1015657 },
        { 2'857'370, 14250450,  56784, 5, 2, 182, 284544, 19967369, 19967370, 20280, 1015657 },
        { 7'143'390,14250450,  141960, 2, 2, 455, 284544, 19967369, 19967370, 20280, 1015657 },
        { 14'250'450, 14250450, 283920, 1, 2, 910, 284544, 19967369, 19967370, 20280, 1015657 }
        //     { 14'250'450,14250450,  284232, 1, 0, 912, 284544, 19967369, 19967370, 14'219'199 } // it was this which didn't work..
    };
    const char *clock_mode_names[NUM_CLOCK_MODES] = {
        "Ludicrous Speed",
        "1.0205 MHz",
        "2.8 MHz",
        "7.1435 MHz",
        "14.318 MHz"
    };

    uint32_t clock_mode_asset_ids[NUM_CLOCK_MODES] = {
        MHzInfinityButton,
        MHz1_0Button,
        MHz2_8Button,
        MHz7_159Button,
        MHz14_318Button
    };

    clock_mode_info_t *system_clock_mode_info = us_clock_mode_info;
    clock_mode_info_t current = us_clock_mode_info[CLOCK_1_024MHZ];

    clock_mode_t clock_mode = INVALID_CLOCK_MODE;

    // tight integration aka cross-dependency here.
    uint64_t video_cycle_14M_count = 0;  // 14MHz cycles since last video cycle
    uint64_t scanline_14M_count = 0;  // 14MHz cycles since last scanline

    uint64_t frame_start_c14M = 0;
    uint64_t frame_end_c14M = 0;
    uint64_t frame_count = 0;

    // Ludicrous (CLOCK_FREE_RUN): N CPU fast-cycles per one 14M tick.
    // Other modes keep this at 1. Calibrator on computer_t sets N.
    uint32_t cpu_per_14m = 1;
    uint32_t cpu_div = 0;

    VideoScannerII *video_scanner = nullptr;
    // have a predefined vector of max 8 cycle handlers.
    std::vector<std::function<void()>> cycle_handlers;

    inline void add_cpu(uint64_t n = 1) { cpu.add(n); }
    inline void add_c14m(uint64_t n) { c14m.add(n); }
    inline void tick_vid() { vid.tick(); }

public:
    CpuRail cpu;
    VidRail vid;
    C14mRail c14m;

    
    NClock(clock_set_t clock_set = CLOCK_SET_US, clock_mode_t clock_mode = CLOCK_1_024MHZ) {
        select_system_clock(clock_set);
        set_clock_mode(clock_mode);
        video_cycle_14M_count = 0;
        scanline_14M_count = 0;

        // initialize frame counters.
        frame_start_c14M = 0;
        frame_end_c14M = current.c14M_per_frame;
        frame_count = 0;
        
        // preallocate max size of 8
        cycle_handlers.reserve(8);
    }
    void set_cycle_handler(std::function<void()> cycle_handler) {
        cycle_handlers.push_back(cycle_handler);
    }
    inline uint64_t get_cycles() { return cpu.now().v; } // this should make accessing cycles fast still.
    inline uint64_t get_c14m() { return c14m.now().v; }
    inline uint64_t get_vid_cycles() { return vid.now().v; }
    inline void process_due() {
        c14m.process_due();
        vid.process_due();
        cpu.process_due();
    }
    inline uint64_t get_hz_rate() {
        if (clock_mode == CLOCK_FREE_RUN) {
            return current.c14M_per_second * (uint64_t)cpu_per_14m;
        }
        return current.hz_rate;
    }
    inline uint32_t get_cpu_per_14m() const { return cpu_per_14m; }
    inline uint32_t get_cpu_div() const { return cpu_div; }
    inline void set_cpu_per_14m(uint32_t n) {
        if (n < 1) n = 1;
        if (n > LUDICROUS_CPU_PER_14M_MAX) n = LUDICROUS_CPU_PER_14M_MAX;
        cpu_per_14m = n;
        cpu_div = 0;
    }
    inline uint64_t get_c14m_per_cpu_cycle() { return current.c_14M_per_cpu_cycle; }
    inline uint64_t get_c14m_per_second() { return current.c14M_per_second; }
    inline uint64_t get_c14m_per_frame() { return current.c14M_per_frame; }
    inline uint64_t get_c14m_per_scanline() { return 912; } // hardcoded, all modes are the same.
    inline uint64_t get_us_per_frame_even() { return current.us_per_frame_even; }
    inline uint64_t get_us_per_frame_odd() { return current.us_per_frame_odd; }
    inline const char *get_clock_mode_name() { return clock_mode_names[clock_mode]; } // return current mode name
    inline const char *get_clock_mode_name(clock_mode_t cm) { return clock_mode_names[cm]; } // return specified mode name
    inline uint32_t get_clock_mode_asset_id(clock_mode_t mode) { return clock_mode_asset_ids[mode]; }
    inline uint32_t get_current_mode_asset_id() { return clock_mode_asset_ids[clock_mode]; }
    inline uint64_t get_video_cycle_14M_count() { return video_cycle_14M_count; }
    inline uint64_t get_scanline_14M_count() { return scanline_14M_count; }
    inline uint64_t get_cycles_per_scanline() { return current.cycles_per_scanline; }
    inline uint64_t get_cycles_per_frame() { return current.cycles_per_frame; }
    inline uint64_t get_vid_cycles_per_frame() { return current.vid_cycles_per_frame; }
    inline uint64_t get_vid_cycles_per_second() { return current.vid_cycles_per_second; }
    inline VideoScannerII *get_video_scanner() { return video_scanner; }
    inline void adjust_c14m(uint64_t amount) { c14m.add(amount); }
    inline uint64_t get_frame_start_c14M() { return frame_start_c14M; }
    inline uint64_t get_frame_end_c14M() { return frame_end_c14M; }
    virtual void next_frame() {
        frame_start_c14M = frame_end_c14M;
        frame_end_c14M += current.c14M_per_frame;
        frame_count++;
    }

    void set_video_scanner(VideoScannerII *video_scanner) {
        this->video_scanner = video_scanner;
    }

    void select_system_clock(clock_set_t clock_set) {
        if (clock_set == CLOCK_SET_US) {
            system_clock_mode_info = us_clock_mode_info;
        } else if (clock_set == CLOCK_SET_PAL) {
            system_clock_mode_info = pal_clock_mode_info;
        }
    }

    clock_mode_t get_clock_mode() { return clock_mode; }

    void set_clock_mode(clock_mode_t mode) {
        clock_mode = mode;
        if (mode == CLOCK_FREE_RUN) {
            // Same 14.3 physics; cpu_per_14m is owned by the calibrator.
            current = system_clock_mode_info[CLOCK_14_3MHZ];
        } else {
            current = system_clock_mode_info[mode];
            cpu_per_14m = 1;
            cpu_div = 0;
        }
    }

    // I forget who uses this.
    inline clock_mode_info_t *get_clock_line() {
        return &current;
    }

    clock_mode_t toggle(int direction) {
        int new_mode = (int)clock_mode + direction;
        
        if (new_mode < 0) {
            new_mode = (NUM_CLOCK_MODES - 1);
        } else if (new_mode >= NUM_CLOCK_MODES) {
            new_mode = 0;
        }
        fprintf(stdout, "Clock mode: %d\n", new_mode);
        return (clock_mode_t)new_mode;
    }

    inline virtual void slow_incr_cycles() {
        cpu.add(1);
    }
    
    inline void incr_cycles() {
        slow_incr_cycles();
    }

    virtual DebugFormatter *debug() {
        DebugFormatter *f = new DebugFormatter();
        f->addLine("Clock Mode: %s", get_clock_mode_name());
        f->addLine("CPU Expected Rate: %llu", (unsigned long long)get_hz_rate());
        if (clock_mode == CLOCK_FREE_RUN) {
            f->addLine("CPU per 14M: %u (div %u)", cpu_per_14m, cpu_div);
        }
        f->addLine("CPU Cycle: %12llu", get_cycles());
        f->addLine("Vid Cycle: %12llu", get_vid_cycles());
        f->addLine("14M Cycle: %12llu", get_c14m());
        return f;
    }
};

class NClockII : public NClock {
protected:
    bool slow_mode = false;

public:
    NClockII(clock_set_t clock_set = CLOCK_SET_US, clock_mode_t clock_mode = CLOCK_1_024MHZ) : NClock(clock_set, clock_mode) {
        clock_mode = CLOCK_1_024MHZ;
    }

    // II, II+, IIe
    // When cpu_per_14m > 1 (ludicrous): N CPU cycles share one 14M tick / scanner step.
    inline virtual void slow_incr_cycles() override {
        cpu.add(1);
        if (cpu_per_14m > 1) {
            if (++cpu_div < cpu_per_14m) {
                return;
            }
            cpu_div = 0;
        }

        c14m.add(current.c_14M_per_cpu_cycle);
        
        if (video_scanner) {
            video_cycle_14M_count += current.c_14M_per_cpu_cycle;
            scanline_14M_count += current.c_14M_per_cpu_cycle;

            if (video_cycle_14M_count >= 14) {
                video_cycle_14M_count -= 14;
                video_scanner->video_cycle();
                vid.tick();
                
                for (auto &cycle_handler : cycle_handlers) {
                    cycle_handler();
                }
            }
            if (scanline_14M_count >= 910) {  // end of scanline
                c14m.add(current.extra_per_scanline);
                scanline_14M_count = 0;
            }
        }
    }

    inline void set_slow_mode(bool value) { slow_mode = value; }
    inline bool get_slow_mode() { return slow_mode; }


    virtual DebugFormatter *debug() override {
        DebugFormatter *f = NClock::debug();
        f->addLine("CPU Slow Mode: %d", get_slow_mode());

        return f;
    }

};

class NClockIIgs : public NClockII {
protected:
    static constexpr uint64_t RAM_REFRESH_PERIOD_14M = 50;
    uint64_t ram_refresh_cycles = 0;
    uint64_t vidlinecycles = 0;
    uint64_t video_c14m = 0;
    clock_mode_info_t iigs_pal[NUM_CLOCK_MODES];

    public:
    NClockIIgs(clock_set_t clock_set = CLOCK_SET_US, clock_mode_t clock_mode = CLOCK_2_8MHZ) : NClockII(clock_set, clock_mode) {
        // LANGSEL changes only the vertical preset, not the crystal, CPU,
        // refresh or audio rates. The IIe PAL clock set is different.
        for (int i = 0; i < NUM_CLOCK_MODES; ++i) {
            auto &line = iigs_pal[i];
            line = us_clock_mode_info[i];
            line.cycles_per_frame = line.cycles_per_frame * PAL_FRAME_CYCLES / line.vid_cycles_per_frame;
            line.vid_cycles_per_frame = PAL_FRAME_CYCLES;
            line.c14M_per_frame = (PAL_FRAME_CYCLES / 65) * get_c14m_per_scanline();
            line.us_per_frame_even = line.c14M_per_frame * 1'000'000'000 / line.c14M_per_second;
            line.us_per_frame_odd = line.us_per_frame_even + 1;
        }
    }

    void sync_video_timing() {
        // A CPU instruction can straddle the deadline. Never extend a frame
        // already completed; next_frame() will pick up the new setting.
        if (!video_scanner || get_c14m() >= frame_end_c14M) return;
        const auto cycles = video_scanner->get_frame_cycles();
        if (current.vid_cycles_per_frame == cycles) return;
        system_clock_mode_info = cycles == PAL_FRAME_CYCLES ? iigs_pal : us_clock_mode_info;
        current = system_clock_mode_info[clock_mode == CLOCK_FREE_RUN ? CLOCK_14_3MHZ : clock_mode];
        frame_end_c14M = frame_start_c14M + current.c14M_per_frame;
    }

    void next_frame() override {
        NClock::next_frame();
        // A LANGSEL write after the preset takes effect only in the next frame.
        sync_video_timing();
    }

    cycle_type_t cycle_type = CYCLE_TYPE_FAST;

    /* set the next cycle type. This is called by the MMU when it knows what kind of cycle it's doing. */
    inline void set_next_cycle_type(cycle_type_t type) { cycle_type = type; }

    // A slow access starting partway through PH0 waits for the next slot.
    bool needs_slow_sync() const { return video_cycle_14M_count != 0; }

    // IIgs
    // Fast path: N CPU cycles per 14M when ludicrous. SYNC / slow / 1 MHz ignore N.
    inline void slow_incr_cycles() override {
        cpu.add(1);
        if (slow_mode) cycle_type = CYCLE_TYPE_SYNC;
        if (current.hz_rate == 1020484) cycle_type = CYCLE_TYPE_SYNC; // also get refresh for "free" here.

        const bool sync_cycle = (cycle_type == CYCLE_TYPE_SYNC);
        if (sync_cycle) {
            // Slow accesses stay 1 MHz; do not apply ludicrous multiplier.
            cpu_div = 0;
        } else if (cpu_per_14m > 1) {
            if (++cpu_div < cpu_per_14m) {
                cycle_type = CYCLE_TYPE_FAST;
                return;
            }
            cpu_div = 0;
        }
        
        // Sample refresh at PH2 start. A request arriving during this cycle
        // stays pending for the next one, even if this is a long SYNC.
        const bool refresh_pending = ram_refresh_cycles >= RAM_REFRESH_PERIOD_14M;
        if (refresh_pending) ram_refresh_cycles -= RAM_REFRESH_PERIOD_14M;

        uint64_t c14m_this_cycle = current.c_14M_per_cpu_cycle;
        if (sync_cycle) {
            // Wait for PH0 alignment, then occupy one full PH0 cycle.
            c14m_this_cycle = 14;
            if (needs_slow_sync()) c14m_this_cycle += 14 - video_cycle_14M_count;
        } else if (refresh_pending && cycle_type != CYCLE_TYPE_FAST_ROM) {
            c14m_this_cycle += 5; // Only fast RAM stalls; ROM and SYNC hide refresh.
        }
        ram_refresh_cycles += c14m_this_cycle;
        c14m.add(c14m_this_cycle);
    
        // if a slow cycle we can use 14-video_accum (or, 16-video_accum for h=64) to get the number of 14Ms to add to
        // c_14M to sync.
    
        if (video_scanner) {
            // Here we need to update the video clock to match with the CPU clock.
            // the previous video clock is video_c14m.
    
            // delta between previous video clock and current CPU clock.
            uint64_t delta = c14m.now().v - video_c14m;
            video_cycle_14M_count += delta;
            //scanline_14M += delta;
    
            video_c14m = c14m.now().v; // this is now caught up
    
            while (video_cycle_14M_count >= 14) {
                video_cycle_14M_count -= 14;
                // Do-video-cycle here
                
                video_scanner->video_cycle();
                vid.tick();
                
                for (auto &cycle_handler : cycle_handlers) {
                    cycle_handler();
                }
                
                vidlinecycles++;
            }
            if (vidlinecycles >= 65) {  // end of scanline
                vidlinecycles -= 65;
                c14m.add(current.extra_per_scanline);
                video_c14m += current.extra_per_scanline;
                ram_refresh_cycles += current.extra_per_scanline;
            }
        }
        cycle_type = CYCLE_TYPE_FAST; // reset here so MMU doesn't have to set for all possible addresses
    }

    virtual DebugFormatter *debug() override {
        DebugFormatter *f = NClockII::debug();
        f->addLine("RAM Refresh Cntr: %12llu", ram_refresh_cycles);
        return f;
    }
};

class NClockFactory {
    public:
    static NClockII *create_clock(PlatformId_t platform, clock_set_t clock_set,
                                 clock_mode_t clock_mode) {
        switch (platform) {
            case PLATFORM_APPLE_II:
            case PLATFORM_APPLE_II_PLUS:
            case PLATFORM_APPLE_IIE:
            case PLATFORM_APPLE_IIE_ENHANCED:
            case PLATFORM_APPLE_IIE_65816:
                return new NClockII(clock_set, clock_mode);
            case PLATFORM_APPLE_IIGS:
            case PLATFORM_APPLE_IIGS_ROM3:
                return new NClockIIgs(clock_set, clock_mode);
            default:
                assert(false && "Unknown platform in NClockFactory::create_clock");
                return nullptr;    
        }
    }
};