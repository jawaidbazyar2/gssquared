/*
 *   Check the monitors that slot cards can have, with signals of known timing
 *   and no card: the retained scan with its border and blanking, the fit in a
 *   window, which signals each type locks to and shows, and the presets that
 *   the VGA LCD's RTD2556 firmware picks for known timings.
 */

#include "display/CardMonitor.hpp"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace card_monitor;

// Compare coordinates at subpixel precision; these are SDL floating rectangles.
static bool near(double a, double b) { return std::abs(a - b) < 0.001; }

// A small invented scan makes every expected coordinate explicit. The active
// image is four pixels by two lines. Overscan is the programmed border color;
// blanking suppresses the signal to black, including inside a monitor window.
// Negative window starts exercise counter wrap. IBM VGA/XGA TRM pp. 2-57/58,
// 2-73 describes blanking counters.
static void check_crt() {
    using Axis = CardMonitorRaster::Axis;
    const auto visible = Axis::visible(8, 6, 4);
    assert(visible.start == 2 && visible.count == 4);
    for (int i = 0; i < 8; ++i) assert(visible.blank(i) == (i < 2 || i >= 6));
    assert(visible.position(0) == 2 && visible.position(3) == 5);
    assert(Axis::visible(8, 3, 8).count == 0);

    const Axis horizontal{8, -1, 8, 5, 2};
    const Axis vertical{6, -1, 6, 3, 2};
    // Window columns visit 7,0,1,2,3,4,5,6; rows visit 5,0,1,2,3,4.
    // -1 denotes overscan and -2 blanking. Other entries index the source.
    const int columns[] = {-1, 0, 1, 2, 3, -1, -2, -2};
    const int rows[] = {-1, 0, 1, -1, -2, -2};
    const std::vector<uint32_t> original = {
        0xff010203, 0xfffefdfc, 0xff112233, 0xff445566,
        0xff778899, 0xffabcdef, 0xff123456, 0xff987654
    };
    for (bool interlaced : {false, true}) {
        // Each scan reads a completed image; no card state is involved here.
        CardMonitorRaster crt;
        auto source = original;
        uint32_t border = 0xff936a25;
        crt.configure(horizontal, vertical, interlaced, border);
        crt.update(source.data(), 4, 2, 0, 1);
        assert(crt.width() == 8 && crt.height() == 6);
        // Compare every output sample, including border and black samples.
        auto check_pixels = [&](bool signal) {
            for (int y = 0; y < 6; ++y) {
                for (int x = 0; x < 8; ++x) {
                    uint32_t expected = border;
                    if (!signal || rows[y] == -2 || columns[x] == -2)
                        expected = 0xff000000;
                    else if (rows[y] >= 0 && columns[x] >= 0)
                        expected = source[rows[y] * 4 + columns[x]];
                    assert(crt.pixels()[y * 8 + x] == expected);
                }
            }
        };
        check_pixels(true);
        // Only this rectangle contains source pixels. Direct texture
        // uploads must not overwrite its surrounding overscan or blanking.
        const auto &regions = crt.active_regions();
        assert(regions.size() == 1);
        const auto &region = regions.front();
        assert(region.left == 1 && region.top == 1 && region.width == 4 && region.height == 2);
        assert(region.source_x == 0 && region.source_y == 0);
        crt.uploaded();
        assert(crt.direct_upload(4, 2));
        const auto *retained = crt.pixels();
        // An empty damage interval means the card produced no changed rows.
        crt.update(source.data(), 4, 2, 2, 1);
        assert(crt.bottom() < crt.top() && crt.pixels() == retained);
        source[5] ^= 0x00ffffff;
        crt.update(source.data(), 4, 2, 1, 1);
        assert(crt.top() == 2 && crt.bottom() == 2);
        check_pixels(true);
        crt.full_upload();
        assert(crt.top() == 0 && crt.bottom() == crt.height() - 1);
        crt.uploaded();
        // A direct GPU upload bypasses the retained CPU image. The
        // next CPU reconstruction must include that earlier change,
        // even when the newly supplied damage interval is empty.
        source[0] ^= 0x00ffffff;
        crt.source_uploaded();
        crt.update(source.data(), 4, 2, 2, 1);
        check_pixels(true);
        assert(crt.top() == 0 && crt.bottom() == crt.height() - 1);
        // Border and signal changes invalidate the whole retained scan.
        border = 0xff123abc;
        crt.configure(horizontal, vertical, interlaced, border);
        crt.update(source.data(), 4, 2, 2, 1);
        check_pixels(true);
        crt.configure(horizontal, vertical, interlaced, border, false);
        crt.update(source.data(), 4, 2, 2, 1);
        check_pixels(false);
        assert(crt.active_regions().empty());
    }
    std::puts("PASS scan wrap, overscan, blanking, damage and retained pixels");
}

// The complete monitor window has one host-selected aspect. Active pixels and
// overscan share that fit; source raster dimensions do not select another fit.
// Explicit rectangles cover native, offset browser, tall and widescreen views.
static void check_rectangles() {
    auto check = [](SDL_FRect target, float aspect, SDL_FRect expected) {
        const auto actual = CardMonitor::frame_rect(target, aspect);
        assert(near(actual.x, expected.x) && near(actual.y, expected.y));
        assert(near(actual.w, expected.w) && near(actual.h, expected.h));
    };
    check({0, 0, 640, 480}, 4.0f / 3, {0, 0, 640, 480});
    check({700, 20, 700, 480}, 4.0f / 3, {730, 20, 640, 480});
    check({0, 0, 320, 480}, 4.0f / 3, {0, 120, 320, 240});
    check({0, 0, 640, 480}, 16.0f / 9, {0, 60, 640, 360});
    std::puts("PASS native/browser complete-window aspect fit");
}

// A signal from its pixel clock and, for each axis, the active display, front
// porch, sync and total, with no border: it blanks outside the active display.
struct AxisTiming { int active, front, sync, total; };
static Signal signal(double clock, AxisTiming h, AxisTiming v, bool hp, bool vp) {
    Signal s;
    s.width = h.active; s.height = v.active;
    s.total_width = h.total; s.total_height = v.total;
    s.pixel_period = 1 / clock;
    s.line_period = h.total / clock;
    s.frame_period = s.line_period * v.total;
    s.blank = {h.active, h.total - h.active, v.active, v.total - v.active};
    s.border = 0xff000000;
    s.hsync_negative = !hp; s.vsync_negative = !vp;
    s.sync = true;
    s.hsync = h.active + h.front; s.hsync_width = h.sync;
    s.vsync = v.active + v.front; s.vsync_width = v.sync;
    s.composite_negative = s.hsync_negative != s.vsync_negative;
    s.edge_time = 3e-9;
    return s;
}
// The offset where the active display starts must be the one that shows its
// first position, to one sample. It can be before the first sample, by the
// phase of the sample clock.
static void check_origin(const CardMonitorRaster::Axis &axis) {
    const int at = int(std::lround(axis.origin()));
    assert(axis.origin() > -1 && at < axis.count);
    const int position = axis.position(at);
    assert(std::min(position, axis.total - position) * axis.step() <= 1);
}
// Whether the monitor locks and shows the whole active display.
static bool shows(const Scan &scan, const Signal &s) {
    auto whole = [](const CardMonitorRaster::Axis &axis, int active) {
        std::vector<bool> seen(active);
        for (int i = 0; i < axis.count; ++i)
            if (axis.position(i) < active) seen[axis.position(i)] = true;
        for (const bool one : seen) if (!one) return false;
        check_origin(axis);
        return true;
    };
    return scan.locked && whole(scan.horizontal, s.width) && whole(scan.vertical, s.height);
}

// VESA DMT and IBM VGA timings, and an RGB signal with the IIgs line and frame.
static void check_types() {
    const Signal vga480 = signal(25'175'000, {640, 16, 96, 800}, {480, 10, 2, 525}, false, false);
    const Signal vga400 = signal(28'322'000, {720, 18, 108, 900}, {400, 12, 2, 449}, false, true);
    const Signal xga = signal(65'000'000, {1024, 24, 136, 1344}, {768, 3, 6, 806}, false, false);
    Signal rgb = signal(iigs_line * 912, {640, 76, 56, 912}, {200, 19, 3, 262}, false, true);
    rgb.iigs_screen = true;
    for (const Signal &s : {vga480, vga400, xga}) {
        assert(shows(vga_scan(s), s));
        assert(!applecolor_scan(s).locked);
        lcd::Timing measured;
        lcd::Monitor lcd;
        assert(lcd_measure(s, measured) && lcd.follow(true, measured) && lcd.supported() && lcd.needs_picture());
        lcd.picture(lcd_picture(s));
        assert(shows(lcd_scan(s, lcd), s));
    }
    // The AppleColor RGB shows the IIgs screen with its border: 19 lines above
    // the picture and 240 in all.
    const Scan iigs = applecolor_scan(rgb);
    assert(shows(iigs, rgb) && iigs.vertical.count == 240 && iigs.vertical.position(19) == 0);
    assert(!iigs.h_hold && !iigs.v_hold && !iigs.v_height);
    assert(!vga_scan(rgb).locked);
    // It takes a negative composite sync only, and no monitor locks without sync.
    Signal bad = rgb;
    bad.composite_negative = false;
    assert(applecolor_scan(bad).bad_sync && !applecolor_scan(bad).locked);
    Signal none = vga480;
    none.sync = false;
    lcd::Timing measured;
    assert(!vga_scan(none).locked && !applecolor_scan(none).locked && !lcd_measure(none, measured));
    std::puts("PASS each monitor type locks to its signals and shows the active display");
}

// The preset for a timing: pixel clock, pixels and lines per frame, sync
// widths in pixels and lines, sync polarities.
static int preset(double clock, int pixels, int lines, int hsync, int vsync, bool hp, bool vp) {
    lcd::Timing t;
    if (!lcd::measure(clock / pixels, lines, hsync / clock, vsync, hp, vp, false, t)) return -2;
    const int index = lcd::search(t);
    return index >= 0 && lcd::supports(t, index, lcd::presets[index].samples) ? index : -1;
}

static void check_presets() {
    // VGA 640 x 480 and 720 x 400; 640 x 350 has HSync positive and VSync negative.
    assert(preset(25'175'000, 800, 525, 96, 2, false, false) == 9);
    assert(preset(28'322'000, 900, 449, 108, 2, false, true) == 4);
    assert(preset(25'175'000, 800, 449, 96, 2, true, false) == 0);
    // 640 x 480 with a VSync of 5 lines becomes 720 x 480.
    assert(preset(25'175'000, 800, 525, 96, 5, false, false) == 15);
    assert(preset(25'175'000, 800, 525, 96, 5, true, true) == 119);
    // VESA 800 x 600 at 60 Hz. A 640-line mode at 38.17 kHz gets the same
    // preset: of the presets near its rates, the controller
    // picks the one nearest its estimate of the active lines.
    assert(preset(40'000'000, 1056, 628, 128, 4, true, true) == 19);
    assert(preset(38'170.0 * 1056, 1056, 640, 115, 3, false, false) == 19);
    // Out of range: a 9 kHz line, and fields slower than the 60 ms VSync wait.
    assert(preset(9'000.0 * 800, 800, 300, 64, 2, false, false) == -1);
    assert(preset(31'469.0 * 800, 800, 2200, 96, 2, false, false) == -2);
    std::puts("PASS VGA LCD presets and limits");
}

int main() {
    check_crt();
    check_rectangles();
    check_types();
    check_presets();
}
