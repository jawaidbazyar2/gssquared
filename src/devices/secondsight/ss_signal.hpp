/*
 *   Signal at the Second Sight card's monitor connector, from the registers of
 *   its Oak OTI-087X and Bt481. Monitors for this signal are in
 *   display/CardMonitorModels.hpp.
 */
#pragma once

#include "oti087.hpp"
#include "display/CardMonitorModels.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ss_signal {

// Length of the HSync pulse in characters and of the VSync pulse in CRTC lines;
// 0 for a pulse that never ends.
inline int hsync_length(const OTI087 &video) {
    const auto &crtc = video.crtc_state();
    return OTI087::retrace_length(crtc.horz_retrace_start, crtc.horz_retrace_end & 31, 31,
        int(video.display_timing().line_characters));
}
inline int vsync_length(const OTI087 &video) {
    const auto &crtc = video.crtc_state();
    return OTI087::retrace_length(crtc.vert_retrace_start, crtc.vert_retrace_end & 15, 15, crtc.vert_total + 2);
}

// True if the card sends both sync pulses: a pulse that never starts or never
// ends gives no sync edge.
inline bool sync_present(const OTI087 &video) {
    const auto &crtc = video.crtc_state();
    if (!crtc.sync_en || !crtc.horz_total || !crtc.horz_disp_end || !crtc.vert_disp_end) return false;
    return crtc.horz_retrace_start < int(video.display_timing().line_characters) &&
        crtc.vert_retrace_start < crtc.vert_total + 2 && hsync_length(video) && vsync_length(video);
}

inline card_monitor::Blanking blanking(const OTI087 &video) {
    const auto &timing = video.display_timing();
    const int rows = timing.height / (video.crtc_state().vert_disp_end + 1);
    return {int(video.horizontal_blank_first() * timing.total_width / timing.line_characters) % timing.total_width,
            std::min(timing.total_width,
                int(video.horizontal_blank_length() * timing.total_width / timing.line_characters)),
            int(video.vertical_blank_first()) * rows % timing.total_height,
            std::min(timing.total_height, int(video.vertical_blank_length()) * rows)};
}

// Leading edge of HSYNC at the VGA connector, in pixels from the start of the
// displayed line. Pixels reach the connector some time after the CRTC counts
// them, but HSYNC goes there directly from the Oak. So its place in the picture
// is the CRTC position minus the two delays of the pixels:
// - In the Oak: 2 characters in graphics, and 3 in text, which also reads the
//   character generator. No source gives the Oak's delay. These are the delays
//   of IBM's VGA, whose HSYNC starts one border and one front porch after the
//   display (VGA/XGA TRM pp. 4-4, 4-5, timing set 1). Both the Oak's BIOS and
//   the card's firmware program IBM's horizontal values unchanged, so this
//   model gives the Oak the same delays.
// - In the DAC: IBM's delays contain 3 dot clocks of IBM's DAC (TRM Fig. 2-97,
//   T8). For the Bt481, pipeline_clocks() replaces these 3.
//
// Clock input of the Bt481 is the Oak's clock input (VCLK), because the board
// uses the Type 0 color-chip interface (OTI-087 data book p. 37). Composite
// sync for an AppleColor RGB comes from the same HSYNC.
inline int connector_hsync(const OTI087 &video) {
    const auto &timing = video.display_timing();
    const auto &crtc = video.crtc_state();
    const int characters = int(timing.line_characters), pixels = timing.total_width;
    const int delay = (video.gc_read(6) & 1) ? 2 : 3;
    const int start = ((crtc.horz_retrace_start + crtc.horz_retrace_skew - delay) % characters + characters) %
        characters;
    // For an AppleColor RGB, the U12 RGB timing logic halves that clock.
    const double clock = double(timing.oscillator_clock) / (timing.board_half_clock ? 2 : 1);
    const int dac = int(std::lround((int(video.dac().pipeline_clocks()) - 3) / (clock * timing.pixel_period())));
    return ((start * pixels / characters - dac) % pixels + pixels) % pixels;
}

// True if the picture has the shape of the Apple's screen: 192 or 200 lines, or
// 24 rows of text.
inline bool iigs_screen(const OTI087 &video) {
    const auto &timing = video.display_timing();
    if (timing.interlaced) return false;
    if (video.gc_read(6) & 1) return timing.height == 192 || timing.height == 200;
    const int row = video.crtc_state().maximum_scan_line;
    return row > 0 && timing.height == 24 * row;
}

// Signal of the mode that the Oak shows now.
inline card_monitor::Signal read(const OTI087 &video) {
    const auto &timing = video.display_timing();
    card_monitor::Signal signal;
    signal.width = timing.width;
    signal.height = timing.height;
    signal.total_width = timing.total_width;
    signal.total_height = timing.total_height;
    signal.interlaced = timing.interlaced;
    signal.line_period = timing.line_period();
    signal.frame_period = timing.frame_period();
    signal.pixel_period = timing.pixel_period();
    signal.blank = blanking(video);
    signal.border = video.border_color().value;
    signal.hsync_negative = video.hsync_negative();
    signal.vsync_negative = video.vsync_negative();
    signal.sync = sync_present(video);
    if (signal.sync) {
        const auto &crtc = video.crtc_state();
        const int divisor = crtc.sldiv ? 2 : 1;
        signal.hsync = connector_hsync(video);
        signal.hsync_width = double(hsync_length(video)) * timing.total_width / int(timing.line_characters);
        signal.vsync = crtc.vert_retrace_start * divisor;
        signal.vsync_width = vsync_length(video) * divisor;
    }
    // An AppleColor RGB needs a negative composite sync. On the card, the U12
    // RGB timing logic makes it from HSYNC and VSYNC, but its equation is not
    // known. In each RGB mode the firmware sets HSYNC negative and VSYNC
    // positive, so those two must work. HSYNC XOR VSYNC and HSYNC AND NOT VSYNC
    // both agree with that, and neither gives a good sync if the polarities are
    // equal. XOR is used here, which also accepts HSYNC positive with VSYNC
    // negative (second-sight-reference docs/07-glue-logic.md, "U12: AppleColor
    // RGB timing").
    signal.composite_negative = signal.hsync_negative != signal.vsync_negative;
    // Rise and fall time of the Bt481's outputs (L481A_C Table 13).
    signal.edge_time = 3e-9;
    signal.iigs_screen = iigs_screen(video);
    return signal;
}

} // namespace ss_signal
