/*
 *   Monitors for the video output of a card. For each type, a function takes
 *   the timing of the card's signal (card_monitor::Signal) and works out which
 *   part the screen shows and whether the monitor can lock. Nothing here
 *   depends on one card.
 */
#pragma once

#include "CardMonitorRaster.hpp"
#include "CardMonitorLcd.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace card_monitor {

// Blanking at the card's output, in pixels and lines from the first pixel of
// the active display.
struct Blanking {
    int hfirst = 0, hlength = 0, vfirst = 0, vlength = 0;
    bool operator==(const Blanking &o) const {
        return hfirst == o.hfirst && hlength == o.hlength && vfirst == o.vfirst && vlength == o.vlength;
    }
};

// Signal at a card's monitor connector. Active display means the card's picture
// without its border; all positions count from its first pixel. An interlaced
// frame has two fields.
struct Signal {
    int width = 0, height = 0, total_width = 0, total_height = 0;
    bool interlaced = false;
    // In seconds.
    double line_period = 0, frame_period = 0, pixel_period = 0;
    Blanking blank;
    // Color outside the active display, 0xAARRGGBB.
    uint32_t border = 0;
    bool hsync_negative = false, vsync_negative = false;
    // True if the card sends both sync pulses. Without them no monitor can
    // lock, and the four values below are 0. hsync and vsync are where the
    // pulses start, in pixels and field lines; widths use the same units.
    bool sync = false;
    int hsync = 0, vsync = 0;
    double hsync_width = 0;
    int vsync_width = 0;
    // True if composite sync, used by RGB monitors, is negative.
    bool composite_negative = false;
    // Rise and fall time of the video outputs from 10% to 90%, in seconds.
    double edge_time = 0;
    // True if the active display has the shape of the IIgs screen: 24 text
    // rows, or 192 or 200 lines of graphics (see iigs_frame()).
    bool iigs_screen = false;

    int fields() const { return interlaced ? 2 : 1; }
    double line_hz() const { return 1.0 / line_period; }
    double field_hz() const { return fields() / frame_period; }
};

// VGA CRT: a multisync monitor whose screen shows a fixed part of each line and
// frame, at any rate. At 31.5 kHz, sync polarity selects the height for 350,
// 400 or 480 lines (IBM PS/2 Video Subsystem, Oct 1990, Fig. 103). Visible are
// 656 of 800 dots (Fig. 108) and 362 of 449, 414 of 449 or 496 of 525 lines
// (Figs. 104-106).
//
// Size and position controls are set for each mode as a user would: active
// display and border fill the screen, in the proportions that the visible parts
// above give the mode. Border that doesn't fit is cropped equally at opposite
// sides; the active display is always complete.
//
// Lock range is IBM's 31.469 kHz and 50 Hz (Fig. 6) up to the fastest VESA
// timings (DMT 1.10) that the Second Sight can make with its 78 MHz clock: 1024
// x 768 at 75 Hz (60.023 kHz) and 1024 x 768 interlaced (86.96 Hz fields). A 1%
// tolerance is added because the Second Sight's VGA mode $61 is 1.0% slower
// than IBM's timing.
inline constexpr double vga_line = 25'175'000.0 / 800, vga_tolerance = 0.01;
inline constexpr double vga_window_part = 656.0 / 800.0;
inline constexpr double vga_line_min = vga_line * (1 - vga_tolerance), vga_line_max = 78'750'000.0 / 1312 * (1 + vga_tolerance);
inline constexpr double vga_field_min = 50.0 * (1 - vga_tolerance), vga_field_max = 44'900'000.0 / 1264 / 817 * 2 * (1 + vga_tolerance);
// AppleColor RGB: shows a fixed time of each line and frame. Its factory
// setting makes the 640 x 200 IIgs picture 200 x 150 mm on an 11.5 inch screen
// (Apple TIL01930). With diagonals of 250 mm and 292.1 mm, the screen shows
// 292.1 / 250 of the picture time. A IIgs line has 65 cycles of 14 clocks at
// 14.318 MHz, plus 2 clocks in the long cycle; 40 cycles show the picture
// (Apple IIe Technical Reference, video display).
inline constexpr double applecolor_face = 11.5 * 25.4 / 250.0;
inline constexpr double applecolor_window_time = 40 * 14 / 14'318'180.0 * applecolor_face;
inline constexpr double applecolor_window_frame = 200 * (65 * 14 + 2) / 14'318'180.0 * applecolor_face;
// Rates at which the AppleColor RGB locks (A2M6014 schematic and service
// manual). For a mode outside the factory setting, the user turns H-HOLD or
// V-HOLD on the back.
// Guess: these ranges, which decide if a mode needs a turn of a control. They
// are the most probable values from the parts:
// - Lines: a Sanyo LA7822 keeps the line oscillator at the sync rate. H-HOLD is
//   factory-set for the IIgs line. Second Sight firmware has modes from 15.58
//   to 16.54 kHz that must lock at this setting, so the range is at least the
//   844 Hz from the IIgs line to 16.54 kHz. This model uses 844 Hz on each
//   side. H-HOLD must also correct the LA7822's own tolerance of 750 Hz on each
//   side (Sanyo No. 1337B), so it can shift the range by 750 Hz.
// - Fields: a Sanyo LA7824 locks up to 20 Hz above its free-running rate (Sanyo
//   No. 1643B) and not below it, because sync can only end a field early.
//   V-HOLD, a 180k resistor plus a 200k control as in Sanyo's sample circuit,
//   sets the free-running rate. This model puts Sanyo's 55 Hz at the middle of
//   the control, with the rate inverse to resistance: 40.5 to 85.6 Hz from end
//   to end. Factory rate is taken as 50 Hz: 60 Hz then locks with some margin,
//   and owners do sometimes turn V-HOLD for 50 Hz signals.
inline constexpr double iigs_line = 14'318'180.0 / (65 * 14 + 2);
inline constexpr double applecolor_afc = 36'000'000.0 / 4 / 544 - iigs_line, applecolor_h_hold = 750.0;
inline constexpr double applecolor_line_min = iigs_line - applecolor_afc, applecolor_line_max = iigs_line + applecolor_afc;
inline constexpr double applecolor_field_min = 50.0, applecolor_field_max = applecolor_field_min + 20.0;
inline constexpr double applecolor_v_hold_min = 55.0 * 280 / 380, applecolor_v_hold_max = 55.0 * 280 / 180 + 20.0;
// Picture position on the AppleColor RGB. IIgs pictures are factory-centered:
// 34.22 us after the middle of HSync and 138 lines after VSync starts (timing
// chart in the A2M6014 service manual). Width and position controls are inside
// the case, so they stay the same for all modes. At the middle of the screen,
// the beam is halfway through its sweep, so in a mode with a longer line or
// field that moment comes later by half the difference.
inline constexpr double applecolor_middle_x = (3.911 / 2 + 6.844 + 5.867 + 39.111 / 2) * 1e-6;
inline constexpr double applecolor_middle_y = 138 / iigs_line, iigs_frame_time = 262 / iigs_line;
// V-HEIGHT, a control on the back of the AppleColor RGB, makes the picture 0.81
// to 1.30 times the factory height. Values come from the schematic: VR403 (500
// ohm, in series with 220 ohm) taps the voltage that measures the yoke current.
// R421 (1k) and R420 (1.2k) mix this with the full voltage for vertical
// feedback. wiper is the control position, 0 to 1.
// Guess: the factory setting is the middle. Another one only changes how far
// the user can turn the control in each direction.
inline constexpr double applecolor_height(double wiper) {
    return (1 / 1.2 + (220 + 500 * 0.5) / 720) / (1 / 1.2 + (220 + 500 * wiper) / 720);
}

// Line and field rates in Hz at which each CRT can lock, shown in the out of
// range message. AppleColor RGB rates include the H-HOLD and V-HOLD ranges.
struct Limits {
    double line_min, line_max, field_min, field_max;
};
inline constexpr Limits vga_limits{vga_line_min, vga_line_max, vga_field_min, vga_field_max};
inline constexpr Limits applecolor_limits{applecolor_line_min - applecolor_h_hold,
                                          applecolor_line_max + applecolor_h_hold, applecolor_v_hold_min,
                                          applecolor_v_hold_max};

// Half of value, rounded down even if negative.
inline int floor_half(int value) {
    return value >= 0 ? value / 2 : -((1 - value) / 2);
}

// Part of a line or frame that is not blanked: active display plus border.
// Counts from the start of the active display, so start is negative if there is
// border before it.
struct Unblanked {
    int start, length;
};
inline Unblanked unblanked(int total, int active, int blank_first, int blank_length) {
    const int length = total - std::clamp(blank_length, 0, total);
    const int end = (blank_first + blank_length) % total;
    return {end < active ? end : end - total, length};
}

// Where the active display starts in a window centered on the unblanked part,
// or on the active display if everything is blanked. Keeps the active display
// inside the window.
inline int active_offset(int window, int active, Unblanked span) {
    const int centered = span.length <= 0 ? floor_half(window - active) : floor_half(window - span.length) - span.start;
    return std::clamp(centered, 0, std::max(0, window - active));
}

// Part of the signal that a monitor shows (its window), in pixels and lines,
// and where the active display starts in it.
struct Placement {
    int width, height, left, top;
};

// On the AppleColor RGB, a picture shaped like the IIgs screen matches
// GSSquared's own IIgs screen (ii_frame_src in AppleVideo.cpp): 19 lines of
// border above, 240 lines in total, and 3/40 of the width at each side. A IIgs
// outputs border in all of these 240 lines (Apple A2M6014 RGB Monitor timing
// chart), so border color also fills the places where the card blanks its
// signal.
inline Placement iigs_frame(int active_width, int active_height) {
    const int side = (active_width * 3 + 20) / 40;
    return {side + active_width + side, std::max(240, active_height + 19), side, 19};
}

// Monitor window, and whether the monitor locks.
struct Scan {
    CardMonitorRaster::Axis horizontal, vertical;
    bool locked;
    // Mode needs H-HOLD or V-HOLD off the factory setting, or V-HEIGHT far from
    // it.
    bool h_hold = false, v_hold = false, v_height = false;
    // Composite sync is positive but the monitor needs negative.
    bool bad_sync = false;
};

// blanked: show black where the card blanks its signal; otherwise border color.
inline Scan crt_scan(const Signal &signal, const Placement &window, bool locked, bool blanked = true) {
    const auto &blank = signal.blank;
    return {{signal.total_width, (signal.total_width - window.left) % signal.total_width, window.width,
             blank.hfirst, blanked ? blank.hlength : 0},
            {signal.total_height, (signal.total_height - window.top) % signal.total_height, window.height,
             blank.vfirst, blanked ? blank.vlength : 0},
            locked};
}
// Scan for a monitor that is not locked. CardMonitor shows it as black.
inline Scan unlocked_scan(const Signal &signal) {
    const int width = std::clamp(signal.width, 1, signal.total_width);
    const int height = std::clamp(signal.height, 1, signal.total_height);
    return crt_scan(signal, {width, height, floor_half(width - signal.width), floor_half(height - signal.height)}, false);
}
inline Unblanked unblanked_pixels(const Signal &signal) {
    return unblanked(signal.total_width, signal.width, signal.blank.hfirst, signal.blank.hlength);
}
inline Unblanked unblanked_lines(const Signal &signal) {
    return unblanked(signal.total_height, signal.height, signal.blank.vfirst, signal.blank.vlength);
}

inline Scan vga_scan(const Signal &signal) {
    const double line_hz = signal.line_hz(), field_hz = signal.field_hz();
    if (!signal.sync || !(line_hz >= vga_limits.line_min && line_hz <= vga_limits.line_max &&
                          field_hz >= vga_limits.field_min && field_hz <= vga_limits.field_max))
        return unlocked_scan(signal);
    double part = 496.0 / 525.0;
    if (std::abs(line_hz / vga_line - 1.0) <= vga_tolerance && signal.hsync_negative != signal.vsync_negative)
        part = (signal.vsync_negative ? 362.0 : 414.0) / 449.0;
    const auto hspan = unblanked_pixels(signal), vspan = unblanked_lines(signal);
    const double width = signal.total_width * vga_window_part, height = signal.total_height * part;
    const double scale = std::max({std::min((hspan.length > 0 ? hspan.length : signal.width) / width,
                                            (vspan.length > 0 ? vspan.length : signal.height) / height),
                                   signal.width / width, signal.height / height});
    Placement window;
    window.width = std::clamp(int(width * scale + 0.5), 1, signal.total_width);
    window.height = std::clamp(int(height * scale + 0.5), 1, signal.total_height);
    window.left = active_offset(window.width, signal.width, hspan);
    window.top = active_offset(window.height, signal.height, vspan);
    return crt_scan(signal, window, true);
}

// AppleColor RGB window. V-HEIGHT is set as a user would: active display and
// border fill the screen height, but the active display must stay complete.
// heavy: V-HEIGHT is more than halfway from the factory setting to either end.
inline Placement applecolor_placement(const Signal &signal, bool &heavy) {
    const auto vspan = unblanked_lines(signal);
    const int fields = signal.fields(), lines = signal.total_height / fields;
    const int active = (signal.height + fields - 1) / fields;
    const double line = signal.line_period, pixel = signal.pixel_period;
    // Middle of the screen, in pixels and field lines from the start of the
    // active display. As the signal repeats, take the position nearest to the
    // middle of the active display.
    const auto nearest = [](double value, double size, int period) {
        return value - period * std::round((value - size / 2) / period);
    };
    const double x = nearest(signal.hsync + 0.5 * signal.hsync_width +
        (applecolor_middle_x + (line - 1 / iigs_line) / 2) / pixel, signal.width, signal.total_width);
    const double y = nearest(signal.vsync + (applecolor_middle_y + (lines * line - iigs_frame_time) / 2) / line, active, lines);
    // Half heights in lines: needed for the active display, needed with its
    // border, and shown at the factory setting.
    const double need = std::max(y, active - y);
    const double fill = vspan.length > 0 ?
        std::min(y - double(vspan.start) / fields, double(vspan.start + vspan.length) / fields - y) : need;
    const double screen = applecolor_window_frame / line / 2;
    const double gain = std::clamp(screen / std::max(need, fill), applecolor_height(1), applecolor_height(0));
    const double half = screen / gain, width = applecolor_window_time / pixel;
    heavy = gain < applecolor_height(0.75) || gain > applecolor_height(0.25);
    return {std::clamp(int(std::lround(width)), 1, signal.total_width),
            std::clamp(int(std::lround(2 * half * fields)), 1, signal.total_height),
            int(std::lround(width / 2 - x)), int(std::lround((half - y) * fields))};
}

inline Scan applecolor_scan(const Signal &signal) {
    const double line_hz = signal.line_hz(), field_hz = signal.field_hz();
    // A mode exactly at a limit must lock, even after rounding.
    constexpr double rounding = 1e-6;
    const auto within = [](double value, double min, double max) {
        return value >= min * (1 - rounding) && value <= max * (1 + rounding);
    };
    // Monitor needs negative composite sync (Apple TIL01930).
    const bool bad_sync = !signal.composite_negative;
    const bool in_range = !bad_sync && within(line_hz, applecolor_limits.line_min, applecolor_limits.line_max) &&
        within(field_hz, applecolor_limits.field_min, applecolor_limits.field_max);
    const bool locked = in_range && signal.sync;
    Scan scan;
    if (locked && signal.iigs_screen) {
        auto frame = iigs_frame(signal.width, signal.height);
        frame.width = std::min(frame.width, signal.total_width);
        frame.height = std::min(frame.height, signal.total_height);
        scan = crt_scan(signal, frame, true, false);
    } else if (locked) {
        bool heavy;
        const auto window = applecolor_placement(signal, heavy);
        scan = crt_scan(signal, window, true);
        scan.v_height = heavy;
    } else {
        scan = unlocked_scan(signal);
    }
    scan.h_hold = in_range && !within(line_hz, applecolor_line_min, applecolor_line_max);
    scan.v_hold = in_range && !within(field_hz, applecolor_field_min, applecolor_field_max);
    scan.bad_sync = bad_sync;
    return scan;
}

// Sync as measured by the LCD controller. Returns false if it finds no signal.
inline bool lcd_measure(const Signal &signal, lcd::Timing &timing) {
    return signal.sync && lcd::measure(signal.line_hz(), signal.total_height / signal.fields(),
        signal.hsync_width * signal.pixel_period, signal.vsync_width, !signal.hsync_negative, !signal.vsync_negative,
        signal.interlaced, timing);
}

// LCD monitor window: the samples its controller captures. Interlaced signals
// show the lines of both fields.
inline Scan lcd_scan(const Signal &signal, const lcd::Monitor &lcd) {
    const auto &capture = lcd.capture();
    const int total_width = signal.total_width, total_height = signal.total_height;
    if (!lcd.supported())
        return {CardMonitorRaster::Axis::visible(total_width, signal.width, total_width - signal.width),
                CardMonitorRaster::Axis::visible(total_height, signal.height, total_height - signal.height), false};
    return {{total_width, signal.hsync % total_width, capture.width, signal.blank.hfirst, signal.blank.hlength,
             capture.samples, capture.hstart, capture.phase},
            {total_height, (signal.vsync + capture.vstart + 1) * signal.fields() % total_height,
             capture.height * signal.fields(), signal.blank.vfirst, signal.blank.vlength},
            true};
}

// Everything that can change the result of the LCD monitor's Auto function.
// Rerun Auto if any of it changes.
struct LcdShape {
    int width = 0, height = 0, total_width = 0, total_height = 0;
    Blanking blank;
    bool border = false;
    int hsync = 0, vsync = 0;
    bool operator==(const LcdShape &o) const {
        return width == o.width && height == o.height && total_width == o.total_width &&
            total_height == o.total_height && blank == o.blank && border == o.border && hsync == o.hsync &&
            vsync == o.vsync;
    }
};
// True if Auto counts this color as picture (above lcd::noise_margin).
inline bool lcd_lit(uint32_t color) {
    return ((color >> 16) & 255) > 0x40 || ((color >> 8) & 255) > 0x40 || (color & 255) > 0x40;
}
inline LcdShape lcd_shape(const Signal &signal) {
    return {signal.width, signal.height, signal.total_width, signal.total_height, signal.blank,
            lcd_lit(signal.border), signal.hsync, signal.vsync};
}

// Test picture for the LCD monitor's Auto function, one field: alternating
// white and black columns of one pixel, white at both ends of the active
// display. Auto can only find the exact clock with detail this fine. Border
// keeps its color, blanking is black.
inline lcd::Picture lcd_picture(const Signal &signal) {
    const auto [hfirst, hlength, vfirst, vlength] = signal.blank;
    const int fields = signal.fields();
    lcd::Picture picture;
    picture.width = signal.total_width;
    picture.lines = signal.total_height / fields;
    picture.hsync = signal.hsync;
    picture.vsync = signal.vsync;
    picture.edge = signal.edge_time / 0.8 / signal.pixel_period;
    picture.active_width = signal.width;
    picture.active_lines = (signal.height + fields - 1) / fields;
    picture.level.assign(size_t(picture.width) * picture.lines, 0);
    picture.blue.assign(size_t(picture.width) * picture.lines, 0);
    const uint32_t border = signal.border;
    const uint8_t border_level = std::max({uint8_t(border >> 16), uint8_t(border >> 8), uint8_t(border)});
    for (int line = 0; line < picture.lines; ++line) {
        const int y = line * fields;
        if ((y + signal.total_height - vfirst) % signal.total_height < vlength) continue;
        uint8_t *level = picture.level.data() + size_t(line) * picture.width;
        uint8_t *blue = picture.blue.data() + size_t(line) * picture.width;
        for (int x = 0; x < picture.width; ++x) {
            if ((x + signal.total_width - hfirst) % signal.total_width < hlength) continue;
            if (x < signal.width && y < signal.height) {
                level[x] = blue[x] = (x % 2 == 0 || x == signal.width - 1) ? 255 : 0;
            } else {
                level[x] = border_level;
                blue[x] = uint8_t(border);
            }
        }
    }
    return picture;
}

} // namespace card_monitor
