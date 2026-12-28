/*
 *   Checks the picture that the card's original firmware (1.4-BEEF) gives to
 *   the monitor: 40-column text, lores, hires and super hi-res (SHR) of the
 *   Apple, the 640 x 480 mode of picture viewers and an interlaced mode. Each
 *   pixel must be at its place in the scan, and a second drawing must give the
 *   same pixels. cardmonitortest checks the scan itself.
 *
 *   Sources: ROM_BEEF.asm, Apple video handlers and SetMode; Sequential
 *   Systems' VGALOW.ASM for the bytes of the SetMode command; firmware errata:
 *   https://github.com/Webifi/second-sight-reference, docs/reference/errata.md.
 */

#include "devices/secondsight/ss_card.hpp"
#include "display/CardMonitorRaster.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>

// Apple side of the card's bus.
struct Host {
    static constexpr uint64_t rate = 14'318'180;
    SSCard &card;
    uint64_t ticks = 0;
    // bank selects the auxiliary memory. While the card holds RDY, the access
    // waits.
    uint8_t access(uint16_t address, uint8_t value = 0, bool read = false, bool bank = false) {
        slot_bus_transfer_t t{ticks += 14, address, value, read, bank};
        while (card.observe(t)) t.ticks = ticks = slot_bus_next_fall(ticks);
        return t.data;
    }
    // Give the firmware 0.2 seconds to draw.
    void settle() { card.catch_up(ticks += rate / 5); }
    // Read the card's reply port until it has this value.
    void wait(uint8_t expected) {
        for (unsigned i = 0; i < 1000; ++i) {
            if (access(0xc0b8, 0, true) == expected) return;
            // Clearing the screen takes the firmware some time.
            card.catch_up(ticks += rate / 1000);
        }
        assert(false && "card handshake timed out");
    }
    // SetMode command of the firmware: 1, the mode, and 1 to stop the copy of
    // the Apple's screen.
    void mode(uint8_t number) {
        access(0xc0b0, 1);
        wait(1);
        access(0xc0b1, number);
        access(0xc0b1, 1);
        // A reply of $A5 means that the mode is set. Version 1.4 can also send
        // an $A5 too early, before it sets the mode (errata E29). So wait for
        // $A5 and then for the time that the mode needs.
        wait(0xa5);
        settle();
    }
};

// Compare the scan of the firmware's mode with the Oak's picture.
static void check(Host &host, const char *name, int width, int height) {
    host.settle();
    auto &video = host.card.video();
    const auto timing = video.display_timing();
    assert(timing.width == width && timing.height == height);
    std::vector<uint32_t> before(width * height), after(before.size());
    video.render_frame({before.data(), width, height, width});
    const auto &crtc = video.crtc_state();
    // Horizontal blanking is counted in characters, vertical blanking in lines
    // of the CRTC, which can show two times or in two fields.
    const int rows = timing.height / (crtc.vert_disp_end + 1);
    const auto horizontal = CardMonitorRaster::Axis::visible(timing.total_width,
        video.horizontal_blank_first() * timing.total_width / timing.line_characters,
        video.horizontal_blank_length() * timing.total_width / timing.line_characters);
    const auto vertical = CardMonitorRaster::Axis::visible(timing.total_height,
        video.vertical_blank_first() * rows, video.vertical_blank_length() * rows);
    assert(horizontal.count > 0 && vertical.count > 0);
    CardMonitorRaster scan;
    scan.configure(horizontal, vertical, timing.interlaced, video.border_color().value);
    scan.update(before.data(), width, height, 0, height - 1);
    assert(scan.width() == horizontal.count && scan.height() == vertical.count);
    assert(!scan.active_regions().empty());
    for (const auto &region : scan.active_regions()) {
        assert(region.left >= 0 && region.left + region.width <= scan.width());
        assert(region.top >= 0 && region.top + region.height <= scan.height());
        assert(region.source_x >= 0 && region.source_x + region.width <= width);
        assert(region.source_y >= 0 && region.source_y + region.height <= height);
        for (int y = 0; y < region.height; ++y)
            for (int x = 0; x < region.width; ++x)
                assert(scan.pixels()[(region.top + y) * scan.width() + region.left + x] ==
                    before[(region.source_y + y) * width + region.source_x + x]);
    }
    video.render_frame({after.data(), width, height, width});
    assert(before == after);
    std::printf("PASS %s raster=%dx%d scan=%dx%d regions=%zu source_pixels_equal=%zu\n",
        name, width, height, scan.width(), scan.height(), scan.active_regions().size(), before.size());
}

int main(int argc, char **argv) {
    // --viewer runs only the modes set with SetMode.
    assert(argc == 2 || (argc == 3 && std::string(argv[2]) == "--viewer"));
    std::array<uint8_t, SSCard::ROM_SIZE> rom;
    std::ifstream in(argv[1], std::ios::binary);
    in.read(reinterpret_cast<char *>(rom.data()), rom.size());
    assert(in.gcount() == rom.size());
    SSCard card(rom.data(), Host::rate);
    Host host{card};
    host.settle();
    if (argc == 2) {
        // 40-column text, full screen, page 1.
        host.access(0xc00c);
        host.access(0xc051);
        host.access(0xc052);
        host.access(0xc054);
        for (unsigned i = 0; i < 1024; ++i) host.access(0x400 + i, 0xa0 + i % 64);
        check(host, "text40", 360, 384);
        // Lores shows the same bytes as the text page.
        host.access(0xc056);
        host.access(0xc050);
        check(host, "lores", 640, 400);
        host.access(0xc057);
        for (unsigned i = 0; i < 8192; ++i) host.access(0x2000 + i, i);
        check(host, "hires", 320, 400);
        // Scan-line control bytes of SHR (bank $E1) select 640 pixels.
        for (unsigned i = 0; i < 200; ++i) host.access(0x9d00 + i, 0x80, false, true);
        host.access(0xc029, 0x81);
        check(host, "SHR", 640, 400);
    }
    // 640 x 480 in 256 colors, for picture viewers.
    host.mode(0x53);
    check(host, "viewer mode $53", 640, 480);
    // On an RGB monitor, the firmware's mode $61 has two fields of 200 lines.
    card.video().monitor_type_w(1);
    host.mode(0x61);
    assert(card.video().display_interlaced());
    check(host, "RGB mode $61", 640, 400);
    std::puts("PASS selected firmware modes, source pixels unchanged");
}
