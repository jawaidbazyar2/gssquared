// SPDX-License-Identifier: GPL-3.0-only
// Adapted from Henri Asseily's Appletini-One F1.3.11 reference renderer,
// scripts/ssi263_host/native_control.{h,cpp}, d225b7512e7b1fdf7162a1d90a55e4ef2927ad9d.
// https://github.com/hasseily/appletini-one

#pragma once

#include <array>
#include <cstdint>

namespace PhasorSpeech {

// Native SSI-263A parameter ROM. Each 64-bit row contains selector bytes
// 7..0. These are the active first 512 bytes of the verified SC-02 dump
// (SHA-256 101d129a5f104e6190f2eca518bbf9ef65bf4ff92684d29eba56d9641aa02b0).
constexpr std::array<uint64_t, 64> kSsi263ParameterRom = {
    0x00000000C00A9070ULL, 0x0000C000E00EE120ULL,
    0x0000A000D00EE150ULL, 0x0000B000E00ED110ULL,
    0x00006000B00EC120ULL, 0x0000C000E00EE130ULL,
    0x00009000F00EF110ULL, 0x00008000C00EA150ULL,
    0x00008000B00EB160ULL, 0x00008000A00E9160ULL,
    0x00008000B00E8190ULL, 0x00008000B00E91A0ULL,
    0x00006000B00E91D0ULL, 0x00006000B00E71F0ULL,
    0x00006000B00E31F0ULL, 0x00007000B00E41F0ULL,
    0x00006000A00E21D0ULL, 0x00008000B00E1170ULL,
    0x00009000B00E1150ULL, 0x00008000A00E2180ULL,
    0x0000A000A00E6130ULL, 0x00009000A00E4140ULL,
    0x0000A000800E1130ULL, 0x0000A000700E0110ULL,
    0x0000A000B00E4180ULL, 0x00008000B00E31A0ULL,
    0x00006000B00E31C0ULL, 0x00007000B00E51C0ULL,
    0x00008000300E4160ULL, 0x00008000100E1130ULL,
    0x00008000400E3120ULL, 0x00006000900E6170ULL,
    0x00007000E00E3130ULL, 0x0000F000F00E5110ULL,
    0x00009000E00E1150ULL, 0x00008000900E0130ULL,
    0x00008000C00C3110ULL, 0x00008000E00C9110ULL,
    0x0000A000800EA130ULL, 0x00F00000800C2041ULL,
    0x00F00000E0049041ULL, 0x00400000800CA031ULL,
    0x00006000C00A9170ULL, 0x0000F000C0089170ULL,
    0x00800000C00A9071ULL, 0x00800000C0089071ULL,
    0x00004000C03A9170ULL, 0x00F02000D0062030ULL,
    0x00F00000C0067001ULL, 0x00F02000E00EB020ULL,
    0x00900000E00EB021ULL, 0x00806000900E3020ULL,
    0x00800000900E3021ULL, 0x00402000E0067030ULL,
    0x00600000A0068051ULL, 0x0000F000903E3100ULL,
    0x0000F000D03E8100ULL, 0x00008000E03EC120ULL,
    0x00008000A00E9170ULL, 0x00006000900E8120ULL,
    0x0000A000900E7110ULL, 0x0000A000A00E9100ULL,
    0x00007000A00E7160ULL, 0x0000F000E00E1110ULL,
};

// A held latch uses -1 until its value is known, with RTL three-valued gates.
inline int bit_and(int a, int b) {
    return a == 0 || b == 0 ? 0 : a < 0 || b < 0 ? -1 : 1;
}
inline int bit_or(int a, int b) {
    return a == 1 || b == 1 ? 1 : a < 0 || b < 0 ? -1 : 0;
}
inline int held_load(int old, int enable, int value) {
    return enable == 1 ? value : enable == 0 || old == value ? old : -1;
}

// Four-bit digital differential analyzer from the SC-02 transition RAM.
struct NativeDda {
    int a{}, b{}, c{8}, target{};
    bool upward{true};
    void retarget(int value) {
        target = value;
        b = (target - a) & 15;
        c = 8;
        upward = target >= a;
    }

    void step() {
        if (a == target) return;
        const int sum = b + c;
        c = sum & 15;
        const bool carry = sum >= 16;
        if (upward && carry) ++a;
        if (!upward && !carry) --a;
    }
};

class NativeControl {
public:
    NativeControl() { restart_duration(); }
    void write(int reg, int value) {
        const int old = regs_[reg];
        regs_[reg] = value;
        if (reg == 0) {
            phone_valid_ = true;
            pw0_ = pw1_ = 0;
            phone_setup_pending_ = true;
            // A DURPHON write starts a full duration interval. The scanner
            // and the current articulation continue from their existing state.
            duration_phase_ = 0;
            duration_left_ = duration_period_ticks();
            duration_pending_ = duration_window_ = false;
        } else if (reg == 3) {
            control_setup_pending_ = true;
            active_ = (value & 0x80) == 0;
            if ((old & 0x80) && active_) restart_duration();
        }
    }

    void warmReset() {
        auto retained = regs_;
        retained[3] = 0x80;
        *this = NativeControl{};
        regs_ = retained;
        phone_valid_ = phone_setup_pending_ = true;
        restart_duration();
        filter_left_ = 256 - regs_[4];
    }

    void tick(int ampct_zero) {
        ampct_zero_ = ampct_zero;
        filter_phase_edge_ = false;
        const int previous_u20 = u20_;
        if (active_ && phone_valid_) {
            if (--duration_left_ == 0) {
                duration_left_ = duration_period_ticks();
                duration_phase_ = (duration_phase_ + 1) & 15;
                duration_pending_ = true;
            }
            if (--articulation_left_ == 0) {
                articulation_left_ = articulation_period_ticks();
                articulation_pending_ = true;
            }
            if (--amplitude_left_ == 0) {
                amplitude_left_ = amplitude_period_ticks();
                amplitude_pending_ = true;
            }
        }

        // Event r names the settled ripple-counter state after this XCK edge.
        // WRITE rises at r=2; LATCH rises at r=10; the selector changes at r=0.
        scan_phase_ = (scan_phase_ + 1) & 15;
        if (scan_phase_ == 0) {
            const int old_selector = selector_;
            selector_ = (selector_ + 1) & 7;
            if (old_selector == 3) {
                phone_setup_window_ = phone_setup_pending_;
                control_setup_window_ = control_setup_pending_;
                articulation_window_ = articulation_pending_;
                amplitude_window_ = amplitude_pending_;
                duration_window_ = duration_pending_;
                phone_setup_pending_ = control_setup_pending_ = false;
                articulation_pending_ = amplitude_pending_ = duration_pending_ = false;
            }
        }
        if (scan_phase_ == 2) parameter_write();
        if (scan_phase_ == 10 || scan_phase_ == 11)
            parameter_latch(scan_phase_ == 10);

        // FILFREQ reloads the half-period divider at its terminal count.
        if (--filter_left_ == 0) {
            filter_left_ = 256 - regs_[4];
            filter_phase_ = !filter_phase_;
            filter_phase_edge_ = true;
            // A simultaneous selector-2 latch and positive Phi0 captures old
            // U20 before it changes on this effective clock.
            if (!filter_phase_) fric2_ = previous_u20 < 0 ? -1 : 1 - previous_u20;
        }
        if (filter_phase_) fric1_ = u20_;
    }

    const std::array<uint8_t, 5>& registers() const { return regs_; }

    // Selector order: F1, F2, F2Q, shared F3/F4, host amplitude, VA, FA, unused.
    // These are the first parameter latches, before analog phase-latch masking.
    const std::array<int, 8>& parameter_codes() const { return codes_; }
    int selector() const { return selector_; }
    int phone() const { return regs_[0] & 63; }
    int pw3() const { return pw3_; }
    int fric1_sw() const { return fric1_; }
    int fric2_sw() const { return fric2_; }
    bool filter_phase() const { return filter_phase_; }
    bool filter_phase_edge() const { return filter_phase_edge_; }
    bool latched_ctrl() const { return (regs_[3] & 0x80) != 0; }

private:
    int articulation_period_ticks() const {
        // F1.3.11 fixes the articulation reference RATE at 8.
        return 256 * 8 * (8 - ((regs_[3] >> 4) & 7));
    }

    int duration_period_ticks() const {
        return 256 * (16 - (regs_[2] >> 4)) * (4 - (regs_[0] >> 6));
    }

    void restart_duration() {
        duration_phase_ = 0;
        duration_left_ = duration_period_ticks();
        articulation_left_ = articulation_period_ticks();
        amplitude_left_ = amplitude_period_ticks();
        duration_pending_ = duration_window_ = false;
        articulation_pending_ = articulation_window_ = false;
        amplitude_pending_ = amplitude_window_ = false;
    }

    void parameter_write() {
        if (!phone_valid_ || selector_ == 7) return;
        const bool setup = (phone_setup_window_ && selector_ != 4) ||
                           (control_setup_window_ && selector_ >= 4 && selector_ <= 6 &&
                            (selector_ != 4 || (regs_[3] & 15) != 0));
        if (setup) {
            dda_[selector_].retarget(target(selector_));
        } else if (!phone_setup_pending_ && active_ && transition_permit(selector_)) {
            dda_[selector_].step();
        }
    }

    void parameter_latch(bool rising) {
        if (!phone_valid_) return;
        if (selector_ < 7) codes_[selector_] = dda_[selector_].a;
        const int flags = rom_byte(selector_) & 15;
        if (selector_ < 2 && duration_phase_ == ((flags & 1) ? 2 : 6)) {
            (selector_ == 0 ? pw0_ : pw1_) = 1;
        } else if (selector_ == 2) {
            // U34/PW3 and the first parameter latches remain transparent through
            // r10 and r11. U20 and PW2/PW5 below are edge-qualified separately.
            pw3_ = held_load(pw3_, pw1_, ((regs_[3] & 0x80) || !(flags & 2)) ? 1 : 0);
            if (!rising) return;
            // The transparent slot can open its gate after TPARM2 rises.
            // U20 samples the pre-edge PW2 and the source's U68 amplitude state.
            const int tparm2 = (flags >> 2) & 1;
            const int settled = bit_or(bit_and(bit_and(pw0_, pw1_), ampct_zero_), codes_[6] == 0 ? 1 : 0);
            const int route_enable = bit_and(bit_and(pw1_, bit_or(pw2_, tparm2)), settled);
            u20_ = held_load(u20_, route_enable, (flags >> 3) & 1);
            pw2_ = tparm2;
            pw5_ = 1 - tparm2;
        }
    }

    int rom_byte(int selector) const {
        return (kSsi263ParameterRom[phone()] >> (8 * selector)) & 255;
    }

    int target(int selector) const {
        if (selector == 4) return regs_[3] & 15;
        if ((selector == 5 || selector == 6) && (regs_[3] & 15) == 0) return 0;
        return (rom_byte(selector) >> 4) & 15;
    }

    int amplitude_period_ticks() const {
        // D7 selects the RATECLK or RATECLK/2 amplitude counter.
        return 128 * (16 - (regs_[2] >> 4)) * ((regs_[0] & 0x80) ? 1 : 2);
    }

    bool transition_permit(int selector) const {
        switch (selector) {
        case 0:
        case 1:
        case 3: {
            const int blocked = bit_and(pw5_, ((phone() & 32) || codes_[5] || codes_[6]) ? 1 : 0);
            return articulation_window_ && blocked == 0;
        }
        case 2: return articulation_window_;
        case 4:
            // AMP=0 silences VA/FA while preserving the stored filter amplitude.
            // The remaining duration permit still approximates prototype U166B.
            return duration_window_ && (regs_[3] & 15) != 0;
        case 5: return amplitude_window_ && pw0_ == 1;
        case 6: return amplitude_window_ && pw1_ == 1;
        default: return false;
        }
    }

    std::array<uint8_t, 5> regs_{{0xC0, 0, 0, 0x80, 0}};
    std::array<NativeDda, 8> dda_{};
    std::array<int, 8> codes_{};
    int selector_{}, scan_phase_{}, duration_phase_{};
    int duration_left_{}, articulation_left_{}, amplitude_left_{};
    bool active_{}, phone_valid_{};
    bool phone_setup_pending_{}, phone_setup_window_{};
    bool control_setup_pending_{}, control_setup_window_{};
    bool articulation_pending_{}, articulation_window_{};
    bool amplitude_pending_{}, amplitude_window_{};
    bool duration_pending_{}, duration_window_{};
    int pw0_{-1}, pw1_{-1}, pw2_{-1}, pw3_{-1}, pw5_{-1};
    int ampct_zero_{}, u20_{-1}, fric1_{-1}, fric2_{-1};
    int filter_left_{1};
    bool filter_phase_{};
    bool filter_phase_edge_{};
};

} // namespace PhasorSpeech
