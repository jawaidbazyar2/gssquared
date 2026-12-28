/*
 * The monitors that can be attached to a video card: the window of the signal
 * that each one shows, from the signal's timing, and whether it can lock to
 * it. A card gives its signal as card_monitor::Signal; nothing here reads a chip.
 */
#pragma once

#include "CardMonitorRaster.hpp"
#include "CardMonitorLcd.hpp"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace card_monitor {

// The output blanking in pixels and lines of the frame, from the start of
// the active display.
struct Blanking {
    int hfirst = 0, hlength = 0, vfirst = 0, vlength = 0;
    bool operator==(const Blanking &o) const {
        return hfirst == o.hfirst && hlength == o.hlength && vfirst == o.vfirst && vlength == o.vlength;
    }
};

// The signal at a card's monitor connector. Positions count from the start of
// the active display. A frame has both fields when it is interlaced.
struct Signal {
    int width = 0, height = 0, total_width = 0, total_height = 0;
    bool interlaced = false;
    // In seconds.
    double line_period = 0, frame_period = 0, pixel_period = 0;
    Blanking blank;
    // The color outside the active display, as 0xAARRGGBB.
    uint32_t border = 0;
    bool hsync_negative = false, vsync_negative = false;
    // Both sync pulses are present. Without them the monitor has nothing to
    // lock to, and the four values below stay 0: the leading edges and the
    // widths, HSync in pixels and VSync in lines of a field.
    bool sync = false;
    int hsync = 0, vsync = 0;
    double hsync_width = 0;
    int vsync_width = 0;
    // The composite sync for an RGB monitor is negative.
    bool composite_negative = false;
    // The rise and fall time of the video outputs from 10% to 90%, in seconds.
    double edge_time = 0;
    // The active display has the shape of the IIgs screen: text of 24 rows, or
    // graphics of 192 or 200 lines.
    bool iigs_screen = false;

    int fields() const { return interlaced ? 2 : 1; }
    double line_hz() const { return 1.0 / line_period; }
    double field_hz() const { return fields() / frame_period; }
};

// The CRT monitors place the picture by the signal's timing. On the VGA CRT
// the user sets the size and position controls for the best picture of each
// mode: the picture keeps the aspect that the monitor's factory raster,
// below, gives its scan rates, and fills the screen. Both sizes change
// together until the unblanked signal, the active picture and its border,
// covers the screen, and further only where the whole active picture needs
// it. The unblanked signal is centered: border that does not fit is cropped
// evenly, the active picture never; any rest of the window is blanked
// signal. The AppleColor RGB has only V-HEIGHT for this (applecolor_placement).
//
// VGA, a multisync monitor: it keeps its raster a fixed part of the line and
// of the frame. At 31.5 kHz the sync polarities select the IBM vertical size
// for 350, 400 or 480 lines (IBM PS/2 Video Subsystem, Oct 1990, Fig. 103);
// the windows are 656 of 800 dots (Fig. 108) and 362 of 449, 414 of 449 and
// 496 of 525 lines (Figs. 104-106). It locks from the IBM 31.469 kHz and
// 50 Hz (Fig. 6) to the fastest VESA DMT 1.10 timings that the Second Sight's
// 78 MHz clock makes: 1024 x 768 at 75 Hz (60.023 kHz) and 1024 x 768
// interlaced (86.96 Hz fields). Its VGA record $61 runs 1.0% below the IBM
// rates, so each limit has that tolerance.
inline constexpr double vga_line = 25'175'000.0 / 800, vga_tolerance = 0.01;
inline constexpr double vga_window_part = 656.0 / 800.0;
inline constexpr double vga_line_min = vga_line * (1 - vga_tolerance), vga_line_max = 78'750'000.0 / 1312 * (1 + vga_tolerance);
inline constexpr double vga_field_min = 50.0 * (1 - vga_tolerance), vga_field_max = 44'900'000.0 / 1264 / 817 * 2 * (1 + vga_tolerance);
// AppleColor RGB Monitor (Apple TIL01930): its sweep is set at the factory so
// that the IIgs 640 x 200 picture fills 200 x 150 mm of the 11.5-inch
// viewable face. The IIgs line is 65 counts of 14 cycles of the 14.318 MHz
// clock plus 2 for the long count, and 40 counts show (Apple IIe Technical
// Reference, video display), so the face spans that time x 292.1 / 250.
inline constexpr double applecolor_face = 11.5 * 25.4 / 250.0;
inline constexpr double applecolor_window_time = 40 * 14 / 14'318'180.0 * applecolor_face;
inline constexpr double applecolor_window_frame = 200 * (65 * 14 + 2) / 14'318'180.0 * applecolor_face;
// Its lock (A2M6014 schematic and service manual): H-HOLD and V-HOLD are on
// the back panel, so the user turns them for a mode that does not lock at
// their factory settings. No source gives the lock ranges; these are the most
// probable from the parts.
// Horizontal: a Sanyo LA7822 holds the line oscillator to the sync with its
// AFC. The factory sets H-HOLD on the IIgs line. The Second Sight firmware's
// modes, 15.58 to 16.54 kHz, are made to lock at that setting, so the AFC holds at
// least the 844 Hz from the IIgs line to 16.54 kHz; this takes 844 Hz on each
// side. H-HOLD must cancel the LA7822's free-running spread, 750 Hz each side
// (Sanyo No. 1337B), so turned it moves that band 750 Hz further.
// Vertical: a Sanyo LA7824 has a 20 Hz pull-in range (Sanyo No. 1643B). Sync
// can only end a sweep early, so it locks up to 20 Hz above the free-running
// rate. Apple uses Sanyo's sample circuit, V-HOLD 180k plus a 200k control.
// This takes Sanyo's 55 Hz center at the middle of the control and the rate
// inverse to the resistance: 40.5 to 85.6 Hz from end to end. It takes a
// factory rate of 50 Hz: 60 Hz locks with margin, and owners sometimes turn
// V-HOLD for 50 Hz signals.
inline constexpr double iigs_line = 14'318'180.0 / (65 * 14 + 2);
inline constexpr double applecolor_afc = 36'000'000.0 / 4 / 544 - iigs_line, applecolor_h_hold = 750.0;
inline constexpr double applecolor_line_min = iigs_line - applecolor_afc, applecolor_line_max = iigs_line + applecolor_afc;
inline constexpr double applecolor_field_min = 50.0, applecolor_field_max = applecolor_field_min + 20.0;
inline constexpr double applecolor_v_hold_min = 55.0 * 280 / 380, applecolor_v_hold_max = 55.0 * 280 / 180 + 20.0;
// Its factory setup uses the IIgs signal (A2M6014 timing chart, service
// manual): the IIgs's active picture is centered, its middle 34.22 us after
// the middle of HSync, where the AFC locks, and 138 lines after VSync starts.
// Width and centering are inside the case, so every mode keeps that position.
// The beam crosses the middle of the screen half a sweep after its retrace,
// so the middle moves by half of any change in line or field time.
inline constexpr double applecolor_middle_x = (3.911 / 2 + 6.844 + 5.867 + 39.111 / 2) * 1e-6;
inline constexpr double applecolor_middle_y = 138 / iigs_line, iigs_frame_time = 262 / iigs_line;
// V-HEIGHT on the back panel: VR403 (500 ohm over 220 ohm) picks part of the
// yoke current's sense voltage, which R421 (1k) mixes with the full voltage
// through R420 (1.2k) as the vertical feedback. From the middle of the
// control, taken as the factory setting, to an end, it makes the picture 0.81
// to 1.30 times as high. More than half way to an end is a heavy adjustment.
inline constexpr double applecolor_height(double wiper) {
    return (1 / 1.2 + (220 + 500 * 0.5) / 720) / (1 / 1.2 + (220 + 500 * wiper) / 720);
}

// The line and field rates in Hz that each CRT locks to, the AppleColor RGB
// with its hold controls turned as needed. Messages show them.
struct Limits {
    double line_min, line_max, field_min, field_max;
};
inline constexpr Limits vga_limits{vga_line_min, vga_line_max, vga_field_min, vga_field_max};
inline constexpr Limits applecolor_limits{applecolor_line_min - applecolor_h_hold,
                                          applecolor_line_max + applecolor_h_hold, applecolor_v_hold_min,
                                          applecolor_v_hold_max};

// Floor of half a signed difference, so both directions round the same way.
inline int floor_half(int value) {
    return value >= 0 ? value / 2 : -((1 - value) / 2);
}

// The unblanked part of one axis, in pixels or lines from the start of the
// active display: blanking starts at blank_first and lasts blank_length of
// total. start is negative when the unblanked part begins before the active
// display, in the border of the preceding line or frame.
struct Unblanked {
    int start, length;
};
inline Unblanked unblanked(int total, int active, int blank_first, int blank_length) {
    const int length = total - std::clamp(blank_length, 0, total);
    const int end = (blank_first + blank_length) % total;
    return {end < active ? end : end - total, length};
}

// Offset of the active display in a window that is centered on the unblanked
// part. With no unblanked part, center the window on the active display. The
// active display always stays in the window.
inline int active_offset(int window, int active, Unblanked span) {
    const int centered = span.length <= 0 ? floor_half(window - active) : floor_half(window - span.length) - span.start;
    return std::clamp(centered, 0, std::max(0, window - active));
}

// A monitor's window in pixels and lines, and the offset of the active display
// in it.
struct Placement {
    int width, height, left, top;
};

// On the AppleColor RGB, a mode with the shape of the IIgs screen mirrors that
// screen. The user sets the monitor to show it as GSSquared shows the IIgs
// screen (ii_frame_src in AppleVideo.cpp): the 19 lines above the picture and
// 240 lines in all, the lines with border in the IIgs RGB signal (Apple
// A2M6014 RGB Monitor timing chart), and 3/40 of the width at each side. The
// whole frame is border color, also where the signal blanks.
inline Placement iigs_frame(int active_width, int active_height) {
    const int side = (active_width * 3 + 20) / 40;
    return {side + active_width + side, std::max(240, active_height + 19), side, 19};
}

// The part of the signal that the monitor shows, and whether the monitor
// locks to it.
struct Scan {
    CardMonitorRaster::Axis horizontal, vertical;
    bool locked;
    // The lock needs H-HOLD or V-HOLD turned away from its factory setting, or
    // the picture V-HEIGHT.
    bool h_hold = false, v_hold = false, v_height = false;
    // The composite sync does not have the polarity that the monitor takes.
    bool bad_sync = false;
};

// The scan of a CRT that shows this window. blanked: the picture is black
// where the signal blanks.
inline Scan crt_scan(const Signal &signal, const Placement &window, bool locked, bool blanked = true) {
    const auto &blank = signal.blank;
    return {{signal.total_width, (signal.total_width - window.left) % signal.total_width, window.width,
             blank.hfirst, blanked ? blank.hlength : 0},
            {signal.total_height, (signal.total_height - window.top) % signal.total_height, window.height,
             blank.vfirst, blanked ? blank.vlength : 0},
            locked};
}
// No picture, as on a monitor that cannot lock.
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

// The VGA CRT.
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

// The AppleColor RGB's window at the factory position. V-HEIGHT is set as the
// user would, within its range: the unblanked signal fills the screen height,
// unless the active display needs more. heavy: that is a heavy adjustment.
inline Placement applecolor_placement(const Signal &signal, bool &heavy) {
    const auto vspan = unblanked_lines(signal);
    const int fields = signal.fields(), lines = signal.total_height / fields;
    const int active = (signal.height + fields - 1) / fields;
    const double line = signal.line_period, pixel = signal.pixel_period;
    // The middle of the screen, in pixels from the start of the active display
    // and in lines of a field from its first line, nearest the active middle.
    const auto nearest = [](double value, double size, int period) {
        return value - period * std::round((value - size / 2) / period);
    };
    const double x = nearest(signal.hsync + 0.5 * signal.hsync_width +
        (applecolor_middle_x + (line - 1 / iigs_line) / 2) / pixel, signal.width, signal.total_width);
    const double y = nearest(signal.vsync + (applecolor_middle_y + (lines * line - iigs_frame_time) / 2) / line, active, lines);
    // Half heights in lines: the active display's need, the unblanked signal's
    // fill and the screen's at the factory height.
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

// The AppleColor RGB.
inline Scan applecolor_scan(const Signal &signal) {
    const double line_hz = signal.line_hz(), field_hz = signal.field_hz();
    // A firmware mode on a band edge locks despite rounding.
    constexpr double rounding = 1e-6;
    const auto within = [](double value, double min, double max) {
        return value >= min * (1 - rounding) && value <= max * (1 + rounding);
    };
    // It takes a negative composite sync (TIL01930).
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

// The sync as the LCD monitor's controller measures it. False when it finds
// no signal.
inline bool lcd_measure(const Signal &signal, lcd::Timing &timing) {
    return signal.sync && lcd::measure(signal.line_hz(), signal.total_height / signal.fields(),
        signal.hsync_width * signal.pixel_period, signal.vsync_width, !signal.hsync_negative, !signal.vsync_negative,
        signal.interlaced, timing);
}

// The window of the LCD monitor: the capture of the preset its controller
// picks, sampled with the preset's ADC clock and phase. An interlaced signal
// shows both fields woven.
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

// What sets the LCD picture's shape: the active display, the blanking, the
// border's brightness and the sync leading edges.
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
inline bool lcd_lit(uint32_t color) {
    return ((color >> 16) & 255) > 0x40 || ((color >> 8) & 255) > 0x40 || (color & 255) > 0x40;
}
inline LcdShape lcd_shape(const Signal &signal) {
    return {signal.width, signal.height, signal.total_width, signal.total_height, signal.blank,
            lcd_lit(signal.border), signal.hsync, signal.vsync};
}

// The screen that the user runs Auto on, one field: the finest detail that
// the mode can show, white and black columns one pixel wide with white at both
// ends of the active display, the border in its color, and black where the
// card blanks. Auto finds a sharp clock only on a screen with detail; on a
// plain screen the clock it finds depends on the edges of the signal.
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
