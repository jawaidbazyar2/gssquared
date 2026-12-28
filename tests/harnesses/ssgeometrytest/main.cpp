/*
 *   Check Second Sight presentation geometry without opening a window or
 *   writing frame dumps. The original 1.4-BEEF firmware and BE8C Lattice chip
 *   set each mode through captured Apple switches or the SetMode byte protocol
 *   in Sequential Systems' VGALOW.ASM. Oak timing defines the scan window.
 *
 *   One run visits text40, lores, hires, IIgs super-high-resolution (SHR), and
 *   the 640x480 mode used by picture viewers. It compares all native pixels
 *   before/after scan presentation. cardmonitortest checks the scan itself.
 *   Source: ROM_BEEF.asm Apple video handlers and SetMode. Firmware errata:
 *   https://github.com/Webifi/second-sight-reference,
 *   docs/reference/errata.md.
 */

#include "devices/secondsight/ss_card.hpp"
#include "display/CardMonitorRaster.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <string>

// This bus source borrows the card owned by main(). RDY (Ready)
// holds make the Apple wait; charge them to the same 14.31818 MHz host clock
// as subsequent transfers. A bounded poll prevents an unending firmware wait.
struct Host {
    static constexpr uint64_t rate = 14'318'180;
    SSCard &card;
    uint64_t ticks = 0;
    // Present a slow Apple transfer and return the byte driven on reads.
    // bank selects the auxiliary bank; charge any card wait before proceeding.
    uint8_t access(uint16_t address, uint8_t value = 0, bool read = false, bool bank = false) {
        slot_bus_transfer_t t{ticks += 14, address, value, read, bank};
        while (card.observe(t)) t.ticks = ticks = slot_bus_next_fall(ticks);
        return t.data;
    }
    // Allow one fifth of a host second for firmware work after soft switches.
    void settle() { card.catch_up(ticks += rate / 5); }
    // Poll the card reply port for expected, failing after a bounded wait.
    void wait(uint8_t expected) {
        for (unsigned i = 0; i < 1000; ++i) {
            if (access(0xc0b8, 0, true) == expected) return;
            // Poll at millisecond intervals while the firmware performs
            // its potentially long screen clear; do not assume it is finished
            // after the fixed settling interval used for Apple soft switches.
            card.catch_up(ticks += rate / 1000);
        }
        assert(false && "card handshake timed out");
    }
    // Command 1, mode byte, native-video flag: the public viewer SetMode call.
    void mode(uint8_t number) {
        access(0xc0b0, 1);
        wait(1);
        access(0xc0b1, number);
        access(0xc0b1, 1);
        // The reply is 0, then $A5 when the mode is set. ROM 1.4's main loop
        // reads its mode-change flag before its reply flag ($1A3B, $1E32), so a
        // SetMode between those reads gets an early $A5 within microseconds and
        // the real one after the mode set's delay loop (second-sight-reference
        // docs/reference/errata.md, E29, fixed in firmware 1.5). Wait for $A5,
        // then past the second.
        wait(0xa5);
        settle();
    }
};

// Feed each real firmware raster through an unblanked scan window. This checks
// active-region copying and source preservation. It does not check monitor
// calibration or SDL texture submission.
static void check(Host &host, const char *name, int width, int height) {
    host.settle();
    auto &video = host.card.video();
    const auto timing = video.display_timing();
    assert(timing.width == width && timing.height == height);
    std::vector<uint32_t> before(width * height), after(before.size());
    video.render_frame({before.data(), width, height, width});
    const auto &crtc = video.crtc_state();
    // CRTC means cathode-ray tube controller. Horizontal blank counts are in
    // characters; vertical counts include scan repetition and both fields.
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

// Read the supplied original firmware image.
int main(int argc, char **argv) {
    // The optional selection permits a failed viewer handshake to be checked
    // without repeating the already completed Apple-mode cases.
    assert(argc == 2 || (argc == 3 && std::string(argv[2]) == "--viewer"));
    std::array<uint8_t, SSCard::ROM_SIZE> rom;
    std::ifstream in(argv[1], std::ios::binary);
    in.read(reinterpret_cast<char *>(rom.data()), rom.size());
    assert(in.gcount() == rom.size());
    SSCard card(rom.data(), Host::rate);
    Host host{card};
    host.settle();
    if (argc == 2) {
        host.access(0xc00c); // 40-column text, full screen, page 1.
        host.access(0xc051);
        host.access(0xc052);
        host.access(0xc054);
        for (unsigned i = 0; i < 1024; ++i) host.access(0x400 + i, 0xa0 + i % 64);
        check(host, "text40", 360, 384);
        host.access(0xc056); // Lores and hires use the same captured page bytes.
        host.access(0xc050);
        check(host, "lores", 640, 400);
        host.access(0xc057);
        for (unsigned i = 0; i < 8192; ++i) host.access(0x2000 + i, i);
        check(host, "hires", 320, 400);
        // SHR scan-line controls request 640 pixels. Bank is sampled before mapping.
        for (unsigned i = 0; i < 200; ++i) host.access(0x9d00 + i, 0x80, false, true);
        host.access(0xc029, 0x81);
        check(host, "SHR", 640, 400);
    }
    host.mode(0x53); // 640x480 indexed-color mode used by the picture viewers.
    check(host, "viewer mode $53", 640, 480);
    // Original firmware RGB mode $61 uses two 200-line fields. Select it through
    // the documented SetMode handshake to exercise a real interlaced Oak scan.
    card.video().monitor_type_w(1);
    host.mode(0x61);
    assert(card.video().display_interlaced());
    check(host, "RGB mode $61", 640, 400);
    std::puts("PASS selected firmware modes, source pixels unchanged");
}
