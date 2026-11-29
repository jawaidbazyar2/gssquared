#pragma once

#include <cstdint>

#include "NClock.hpp"

struct AppletiniSpeedTransition {
    bool apply = false;
    clock_mode_t mode = CLOCK_1_024MHZ;
    bool restore_cpu_per_14m = false;
    uint32_t cpu_per_14m = 1;
};

/* Appletini implements the TransWarp $C074 speed-control convention:
   $01 locks execution to the Apple II's 1 MHz rate and $00 restores the
   speed that was active before the lock. */
class AppletiniSpeedControl {
public:
    AppletiniSpeedTransition write(uint8_t value,
                                    clock_mode_t current_mode,
                                    uint32_t current_cpu_per_14m) {
        if (value == 0x01) {
            if (!slow_locked_) {
                fast_mode_ = current_mode;
                fast_cpu_per_14m_ = current_cpu_per_14m;
                slow_locked_ = true;
            }
            return {
                true,
                CLOCK_1_024MHZ,
                false,
                1,
            };
        }

        if (value == 0x00 && slow_locked_) {
            slow_locked_ = false;
            return {
                true,
                fast_mode_,
                fast_mode_ == CLOCK_FREE_RUN && fast_cpu_per_14m_ != 0,
                fast_cpu_per_14m_,
            };
        }

        return {};
    }

    bool slow_locked() const { return slow_locked_; }

    // Expand a successful trial by at most 2x. An I/O-bound program can
    // leave the host idle while barely using the extra CPU slots. In that
    // case stop expanding, so the first CPU-bound frame stays responsive.
    static uint32_t next_probe_ceiling(uint32_t current, uint32_t limit,
                                       uint64_t guest_cycles, uint64_t base_cycles_per_frame) {
        if (current >= limit || base_cycles_per_frame == 0 ||
            guest_cycles < uint64_t(current) * base_cycles_per_frame / 2) {
            return current;
        }
        return current <= limit / 2 ? current * 2 : limit;
    }

    clock_mode_t selected_mode(clock_mode_t current) const {
        return slow_locked_ ? fast_mode_ : current;
    }

    // A host selection made during a guest slow lock takes effect on release.
    bool select_while_locked(clock_mode_t mode) {
        if (!slow_locked_) return false;
        if (mode != fast_mode_) {
            fast_mode_ = mode;
            fast_cpu_per_14m_ = 0; // entering TURBO on release requires a fresh probe
        }
        return true;
    }

private:
    bool slow_locked_ = false;
    clock_mode_t fast_mode_ = CLOCK_1_024MHZ;
    uint32_t fast_cpu_per_14m_ = 1;
};
