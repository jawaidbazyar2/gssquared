/*
 *   Checks the VGA LCD monitor with Second Sight's signal, in two modes set by
 *   the card's original firmware (1.4-BEEF). In both, the monitor's Auto
 *   function must find the complete picture. cardmonitortest checks the monitor
 *   alone.
 */

#include "devices/secondsight/ss_card.hpp"
#include "devices/secondsight/ss_signal.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>

// Apple side of the card's bus, as in ssgeometrytest.
struct Host {
    static constexpr uint64_t rate = 14'318'180;
    SSCard &card;
    uint64_t ticks = 0;
    uint8_t access(uint16_t address, uint8_t value = 0, bool read = false) {
        slot_bus_transfer_t t{ticks += 14, address, value, read, false};
        while (card.observe(t)) t.ticks = ticks = slot_bus_next_fall(ticks);
        return t.data;
    }
    void settle() { card.catch_up(ticks += rate / 5); }
    void wait(uint8_t expected) {
        for (unsigned i = 0; i < 1000; ++i) {
            if (access(0xc0b8, 0, true) == expected) return;
            card.catch_up(ticks += rate / 1000);
        }
        assert(false && "card handshake timed out");
    }
    // SetMode command of the firmware: 1, the mode, and 1 to stop the copy of
    // the Apple's screen. When the mode is set the firmware replies $A5, but
    // version 1.4 can also send an $A5 too early (second-sight-reference
    // docs/reference/errata.md, E29). So wait for $A5 and then 0.2 seconds
    // more.
    void mode(uint8_t number) {
        access(0xc0b0, 1);
        wait(1);
        access(0xc0b1, number);
        access(0xc0b1, 1);
        wait(0xa5);
        settle();
    }
};

int main(int argc, char **argv) {
    // Each sample of the monitor must be one pixel of the picture. For 640 x
    // 400, the monitor has two presets with the same timing, 640 and 720 pixels
    // wide. This model must use the first one.
    std::array<uint8_t, SSCard::ROM_SIZE> rom;
    std::ifstream in(argv[1], std::ios::binary);
    assert(argc == 2 && in.read(reinterpret_cast<char *>(rom.data()), rom.size()));
    SSCard card(rom.data(), Host::rate);
    card.video().monitor_type_w(false);
    Host host{card};
    host.settle();
    struct Case { uint8_t mode; int index, samples; };
    for (const Case c : {Case{0x53, 9, 800}, Case{0x61, 5, 808}}) {
        host.mode(c.mode);
        auto &video = card.video();
        const auto &timing = video.display_timing();
        card_monitor::lcd::Monitor lcd;
        const auto signal = ss_signal::read(video);
        card_monitor::lcd::Timing measured;
        assert(card_monitor::lcd_measure(signal, measured));
        assert(lcd.follow(true, measured) && lcd.supported() && lcd.needs_picture());
        lcd.picture(card_monitor::lcd_picture(signal));
        const auto &capture = lcd.capture();
        const auto scan = card_monitor::lcd_scan(signal, lcd);
        std::printf("SetMode $%02X: preset %d, %d samples, start %d,%d\n", c.mode, capture.index, capture.samples,
                    capture.hstart, capture.vstart);
        assert(capture.index == c.index && capture.samples == c.samples);
        assert(scan.horizontal.position(0) == 0 && scan.horizontal.count == timing.width);
        assert(scan.vertical.position(0) == 0 && scan.vertical.position(capture.height - 1) == timing.height - 1);
    }
    std::puts("sslcdtest passed");
    return 0;
}
