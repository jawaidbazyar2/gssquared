// SPDX-License-Identifier: GPL-3.0-or-later
// Drive the same card, chip and bus paths used by the IIe, without SDL I/O.
#include "devices/mockingboard/Phasor.hpp"
#include <cstdlib>

uint64_t debug_level = 0;

static void check(bool ok, const char* test) {
    if (!ok) {
        std::printf("FAIL %s\n", test);
        std::exit(1);
    }
}

struct Board {
    struct TestClock : NClock { using NClock::tick_vid; } clock;
    Phasor card;
    std::array<float, 2> sample{};

    explicit Board(PhasorConfig config = {}) : card(clock, nullptr, 4, config) {}

    void advance(int ticks) {
        for (int i = 0; i < ticks; ++i) {
            clock.tick_vid();
            card.tick(sample);
        }
    }

    void ay(uint8_t port, uint8_t select, uint8_t reg, uint8_t value) {
        card.write(port + 3, 0xff);
        card.write(port + 2, 0x1f);
        card.write(port + 1, reg);
        card.write(port, select | 7);
        card.write(port, select | 4);
        card.write(port + 1, value);
        card.write(port, select | 6);
        card.write(port, select | 4);
    }

    uint8_t readAy(uint8_t select) {
        card.write(0x13, 0);
        card.write(0x10, select | 5);
        const uint8_t value = card.read(0x11, 0);
        card.write(0x10, select | 4);
        return value;
    }
};

static void decode() {
    Board b;
    auto& p = b.card;
    p.write(0x06, 0x5a);
    check(p.read(0x16, 0) == 0x5a, "power-up Mockingboard aliases");
    p.select(0xc0c1);
    p.select(0xc0c4);
    p.write(0x06, 0xa5);
    check(p.read(0x06, 0x37) == 0x37 && p.read(0x16, 0) == 0x5a, "native non-alias");
    p.write(0x86, 0x81);
    check(p.read(0x96, 0) == 0xdb, "dual VIA OR");
    p.write(0x96, 0x42);
    check(p.read(0x16, 0) == 0x42 && p.read(0x86, 0) == 0x42, "both VIAs written");
    p.write(0x16, 0x18);
    p.select(0xc0c2);
    p.select(0xc0c5);
    check(p.read(0x16, 0) == 0x42, "mode latch accumulates until cleared");
    p.select(0xc0cd);
    check(p.read(0x16, 0) == 0x18, "bit 3 clears before OR");
    p.reset();
    check(p.read(0x06, 0) == 0x18, "reset selects Mockingboard, retains VIA latch");

    Board echo({PhasorConfig::Mode::EchoPlus});
    Board mb({PhasorConfig::Mode::Mockingboard});
    for (auto* fixed : {&echo.card, &mb.card}) {
        fixed->write(0x86, 0x50);
        fixed->write(0x06, 0x40);
        fixed->reset();
        fixed->select(0xc0cd);
        check(fixed->read(0x06, 0) == 0x40, "hardware lock ignores device select");
        check(fixed->read(0x86, 0) == (fixed == &echo.card ? 0x40 : 0x50), "locked VIA map");
    }
}

static void ayRouting() {
    Board b;
    b.card.select(0xc0cd);
    b.ay(0x10, 8, 0, 0x0f);
    b.ay(0x10, 16, 0, 0x20);
    check(b.readAy(16) == 0x20 && b.readAy(8) == 0x2f, "secondary latch and combined read");
    b.ay(0x10, 8, 0, 0x39);
    check(b.readAy(16) == 0xff && b.readAy(8) == 0x39, "primary drops secondary");
    b.card.write(0x10, 0x18);
    b.card.write(0x10, 4);
    check(b.readAy(0) == 0xff, "PB2 resets deselected chips");

    // Volume codes with both gates disabled produce a signal on just the
    // selected side. Check each chip independently before DC removal settles.
    for (int side : {0, 1}) {
        for (int select : {8, 16}) {
            Board s;
            s.card.select(0xc0cd);
            int base = side ? 0x80 : 0x10;
            s.ay(base, select, 7, 63);
            s.ay(base, select, 8, 15);
            s.advance(24);
            check(s.sample[side] > 0.12f && s.sample[side] < 0.13f &&
                  s.sample[1 - side] == 0, "one AY chip per jack and bank");
        }
    }
    Board echo;
    echo.card.select(0xc0cf);
    echo.ay(0, 8, 7, 63);
    echo.ay(0, 8, 8, 15);
    echo.advance(24);
    check(echo.sample[0] > 0 && echo.sample[0] == echo.sample[1], "Echo+ feeds both jacks");
}

static void speechAndTimers() {
    Board single;
    single.card.select(0xc0cd);
    check(single.card.read(0x20, 0xad) == 0xad && single.card.read(0x40, 0xad) == 0x2d,
          "empty A floats, factory B drives only D7");

    Board b({PhasorConfig::Mode::Software, true, true});
    auto& p = b.card;
    p.select(0xc0cd);
    p.write(0x63, 0x80);
    p.write(0x62, 0xf0);
    p.write(0x60, 0xc1);
    p.write(0x63, 0x0f);
    b.advance(4095);
    check(!p.irq() && p.read(0x20, 0x91) == 0x11, "no early D7 or IRQ");
    b.advance(1);
    check(p.irq() && p.read(0x20, 1) == 0x81 && p.read(0x40, 3) == 0x83, "native dual D7");
    check(!(p.read(0x9d, 0) & 2), "native completion bypasses CA1");
    p.write(0x31, 0x55);
    check(p.irq() && !p.read(0x20, 0) && p.read(0x40, 0) == 0x80, "one socket still pending");
    p.write(0x13, 0xff);
    check(p.read(0x11, 0) == 0x55, "SSI write also hit VIA A");
    p.select(0xc0c8);
    check(!p.irq() && (p.read(0x8d, 0) & 2), "pending request routed to CA1");
    p.write(0x8e, 0x82);
    check(p.irq(), "CA1 IRQ enabled");
    p.read(0x81, 0);
    check(!p.irq(), "VIA handshake clears CA1 IRQ");
    p.select(0xc0cd);
    check(p.irq(), "SSI still requesting");
    p.write(0x42, 0x00);
    check(!p.irq(), "acknowledge last socket");

    p.write(0x1e, 0xc0);
    p.write(0x14, 94);
    p.write(0x15, 0);
    p.select(0xc0cf);
    b.advance(96);
    check(p.irq(), "unmapped VIA can interrupt in Echo+");
    p.select(0xc0cd);
    p.write(0x1d, 0x40);
    check(!p.irq(), "timer acknowledgement");
}

int main() {
    decode();
    ayRouting();
    speechAndTimers();
    std::puts("PASS Phasor card");
}
