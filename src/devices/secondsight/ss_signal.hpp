/*
 * The Second Sight card's signal at its monitor connector, from the registers
 * of its Oak OTI-087X and Bt481. CardMonitorModels.hpp has the monitors that show it.
 */
#pragma once

#include "oti087.hpp"
#include "display/CardMonitorModels.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ss_signal {

// The length of the HSync pulse in characters and of the VSync pulse in CRTC
// lines; 0 for a pulse that never ends.
inline int hsync_length(const OTI087 &video) {
    const auto &crtc = video.crtc_state();
    return OTI087::retrace_length(crtc.horz_retrace_start, crtc.horz_retrace_end & 31, 31,
        int(video.display_timing().line_characters));
}
inline int vsync_length(const OTI087 &video) {
    const auto &crtc = video.crtc_state();
    return OTI087::retrace_length(crtc.vert_retrace_start, crtc.vert_retrace_end & 15, 15, crtc.vert_total + 2);
}

// Whether the card sends both sync pulses: a pulse that never starts or never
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

// The HSYNC leading edge at the card's VGA connector, in pixels from the
// start of the active display there; U12 makes the RGB connector's composite
// sync from the same HSYNC. HSYNC and VSYNC go from the Oak to the VGA
// connector through 22 ohm resistors only; the pixels and blanking go through
// the Bt481, which the Oak's PCLK clocks. PCLK passes VCLK through on this
// board's Type 0 color-chip interface (OTI-087 data book p. 37).
// IBM's VGA, with the registers that IBM programs, starts HSync one border
// and one front porch after the active display (VGA/XGA TRM pp. 4-4, 4-5,
// timing set 1): its video leaves 2 characters after the CRTC count in
// graphics and 3 in text, which also reads the character generator. 3 dot
// clocks of that are IBM's DAC (TRM Fig. 2-97, T8). No source gives the
// Oak's own delay; this takes IBM's, because the Oak BIOS and the card's
// firmware program IBM's horizontal values unchanged. The Bt481 takes
// pipeline_clocks().
inline int connector_hsync(const OTI087 &video) {
    const auto &timing = video.display_timing();
    const auto &crtc = video.crtc_state();
    const int characters = int(timing.line_characters), pixels = timing.total_width;
    const int delay = (video.gc_read(6) & 1) ? 2 : 3;
    const int start = ((crtc.horz_retrace_start + crtc.horz_retrace_skew - delay) % characters + characters) %
        characters;
    // The Bt481 runs on the Oak's clock input, which U12 halves on the RGB path.
    const double clock = double(timing.oscillator_clock) / (timing.board_half_clock ? 2 : 1);
    const int dac = int(std::lround((int(video.dac().pipeline_clocks()) - 3) / (clock * timing.pixel_period())));
    return ((start * pixels / characters - dac) % pixels + pixels) % pixels;
}

// Whether the picture has the shape of the IIgs screen.
inline bool iigs_screen(const OTI087 &video) {
    const auto &timing = video.display_timing();
    if (timing.interlaced) return false;
    if (video.gc_read(6) & 1) return timing.height == 192 || timing.height == 200;
    const int row = video.crtc_state().maximum_scan_line;
    return row > 0 && timing.height == 24 * row;
}

// Read the signal from the present Oak state.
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
    // U12 makes the RGB monitor's composite sync from HSync and VSync. Only
    // HSync negative with VSync positive, as every firmware RGB mode sets, is
    // sure to give a negative one. Both negative or both positive give no
    // usable sync with either equation that fits the firmware. U12's equation
    // is not recovered: this takes XOR, which also passes HSync positive with
    // VSync negative.
    signal.composite_negative = signal.hsync_negative != signal.vsync_negative;
    // The Bt481's outputs take 3 ns (L481A_C Table 13).
    signal.edge_time = 3e-9;
    signal.iigs_screen = iigs_screen(video);
    return signal;
}

} // namespace ss_signal
