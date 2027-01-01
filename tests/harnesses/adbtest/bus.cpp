#include "devices/adb/ADB_Keyboard.hpp"
#include "devices/adb/ADB_Mouse.hpp"
#include "devices/adb/ADBFirmwareInput.hpp"
#include "util/KeyboardPaste.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <tuple>
#include <vector>

SystemSettings &SystemSettings::instance() {
    static SystemSettings settings;
    return settings;
}

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    std::exit(1); \
} } while (false)

using Event = ADBBus::Event;
using Driver = ADBBus::Driver;
using Packet = ADBBus::Packet;

static void synthetic() {
    ADBBus bus;
    std::vector<Event> events;
    Packet last;
    bus.trace = [&](uint64_t, Event event, const Packet &packet) {
        events.push_back(event);
        last = packet;
    };
    CHECK(bus.high() && bus.drive(Driver::Host, true, 0));
    CHECK(!bus.drive(Driver::Mouse, true, 20));
    CHECK(!bus.drive(Driver::Host, false, 40) && !bus.high());
    CHECK(bus.drive(Driver::Mouse, false, 60) && bus.high());
    CHECK(events == std::vector<Event>({Event::Low, Event::High}));

    uint64_t t = 100;
    auto pulse = [&](unsigned low, unsigned high) {
        bus.drive(Driver::Host, true, t);
        t += ADBBus::ticks(low);
        bus.drive(Driver::Host, false, t);
        t += ADBBus::ticks(high);
    };
    auto byte = [&](uint8_t data) {
        for (int bit = 7; bit >= 0; --bit) {
            if (data & (1 << bit)) pulse(35, 65);
            else pulse(65, 35);
        }
    };
    auto command = [&](uint8_t data) {
        pulse(800, 70);
        byte(data);
        pulse(65, 200);
    };

    command(0x20);
    CHECK(events.back() == Event::DeviceReset);
    command(0x31);
    CHECK(events.back() == Event::Flush && last.address() == 3);
    command(0x34);
    CHECK(events.back() == Event::Reserved);
    command(0x2F);
    CHECK(events.back() == Event::Talk && last.address() == 2 && last.reg() == 3);
    t += ADBBus::ticks(100);
    bus.advance(t);
    bus.advance(t);
    CHECK(events.back() == Event::NoResponse && bus.stats().timeouts == 1);
    command(0x39);
    pulse(35,65);
    for (int i = 0; i < 8; ++i) byte(0xF0 + i);
    pulse(65,100);
    bus.advance(t);
    CHECK(events.back() == Event::Payload && last.size == 8);
    for (int i = 0; i < 8; ++i) CHECK(last.data[i] == 0xF0 + i);

    pulse(800,70);
    pulse(50,50); // Invalid duty cycle.
    pulse(65,100);
    CHECK(bus.stats().errors == 1);
    command(0x28);
    t += ADBBus::ticks(100);
    bus.advance(t); // Missing Listen payload.
    CHECK(bus.stats().errors == 2);
    command(0x28);
    pulse(35,65);
    byte(0x55);
    pulse(65,100);
    bus.advance(t); // Truncated data packet.
    CHECK(bus.stats().errors == 3);
    command(0x28);
    pulse(35,65);
    byte(0x55);
    bus.drive(Driver::Host,true,t);
    t += ADBBus::ticks(3000);
    bus.advance(t);
    CHECK(events.back() == Event::GlobalReset);
    bus.drive(Driver::Host,false,t);
    CHECK(bus.stats().resets == 1 && bus.stats().errors == 3);
    t += ADBBus::ticks(200);
    command(0x21);
    CHECK(events.back() == Event::Flush);

    ADB_Mouse mouse;
    bus.attach(Driver::Mouse, mouse);
    command(0x3b);
    pulse(35, 65);
    byte(0x25);
    byte(0);
    pulse(65, 100);
    bus.advance(t);
    CHECK(mouse.wire_address() == 5);
    CHECK(mouse.inject_relative_motion(2, 1));
    CHECK(mouse.service_requested());
    command(0x5f);
    // Verify every edge of an identification reply, including start and stop.
    const auto origin = t - ADBBus::ticks(200);
    for (unsigned i = 0; i < 18; ++i) {
        const bool one = (0x24a02 >> (17 - i)) & 1; // 1, $25, $01, 0
        CHECK(bus.next_event() == origin + ADBBus::ticks(200 + i * 100));
        bus.advance(bus.next_event());
        CHECK(!bus.high());
        CHECK(bus.next_event() == origin + ADBBus::ticks(200 + i * 100 + (one ? 35 : 65)));
        bus.advance(bus.next_event());
        CHECK(bus.high());
    }
    CHECK(events.back() == Event::Reply && mouse.service_requested());
    t = origin + ADBBus::ticks(2400);
    command(0x51);
    CHECK(!mouse.service_requested());
    command(0x5f);
    bus.advance(t);
    CHECK(!bus.high());
    pulse(3000, 200); // Reset during the start bit cancels the remaining edges.
    CHECK(mouse.wire_address() == 3 && bus.high() && bus.next_event() == UINT64_MAX);
    CHECK(bus.stats().replies == 1);
}

static void wiring() {
    // LDM enables the output, SEB drives low, CLB releases it.
    std::array<uint8_t,4096> image{};
    image[0xFFF] = 0xF0;
    const uint8_t code[] = {0x3C,8,0xE9, 0x6F,0xE8, 0x7F,0xE8, 0x42};
    std::copy(std::begin(code), std::end(code), image.begin());
    ADBFirmware firmware;
    CHECK(firmware.load(image.data(), image.size(), 0));
    const auto &cpu = firmware.controller();
    firmware.sync(9*16 - 1);
    CHECK(cpu.cycles() == 9 && firmware.adb_bus().high());
    CHECK(cpu.read(0xE4) == 0xA0 && !(cpu.read(0xFE) & 0x80));
    firmware.sync(9*16);
    CHECK(!firmware.adb_bus().high() && cpu.read(0xE4) == 0x20);
    CHECK(cpu.read(0xFE) & 0x80);
    firmware.sync(14*16);
    CHECK(firmware.adb_bus().high() && cpu.read(0xE4) == 0xA0);
    CHECK(cpu.read(0xFE) & 0x80);

    // Drive P2.5 low, drive high, then low again and release via DDR.
    const uint8_t reset_code[] = {
        0x3C,0x20,0xE5, 0x3C,0x20,0xE4, 0x3C,0,0xE4, 0x3C,0,0xE5
    };
    std::copy(std::begin(reset_code), std::end(reset_code), image.begin());
    CHECK(firmware.load(image.data(), image.size(), 0));
    for (unsigned i = 1; i <= 4; ++i) {
        firmware.sync(i * 4 * 16 - 1);
        CHECK(firmware.reset_asserted() == (i % 2 == 0));
        firmware.sync(i * 4 * 16);
        CHECK(firmware.reset_asserted() == (i % 2 != 0));
    }
    firmware.reset(true, 256);
    firmware.sync(320);
    CHECK(firmware.reset_asserted());
    firmware.reset(true, 320);
    CHECK(!firmware.reset_asserted());
}

using Capture = std::vector<std::tuple<uint64_t, Event, uint8_t, std::array<uint8_t,8>, unsigned>>;

static Capture capture(const std::vector<uint8_t> &image, uint64_t quantum) {
    ADBFirmware firmware;
    constexpr uint64_t epoch = 101;
    CHECK(firmware.load(image.data(), image.size(), epoch));
    Capture trace;
    firmware.set_trace([&](uint64_t tick, Event event, const Packet &p) {
        trace.emplace_back(tick, event, p.command, p.data, p.size);
    });
    constexpr uint64_t end = epoch + 2200000 * 16;
    for (auto now = epoch; now < end; now += quantum) firmware.sync(now);
    firmware.sync(end);
    const auto &stats = firmware.adb_bus().stats();
    CHECK(stats.resets == 1 && stats.commands > 5 && stats.errors == 0);
    CHECK(stats.timeouts == stats.commands - 2);
    CHECK(firmware.adb_bus().high());
    CHECK(firmware.controller().read(0xE4) & 0x80);
    CHECK(firmware.controller().read(0xFE) & 0x80); // /CNTR falling edge latched.
    return trace;
}

static Capture responses(const std::vector<uint8_t> &rom, uint64_t quantum) {
    ADB_Keyboard keyboard;
    ADB_Mouse mouse;
    ADBFirmware f;
    CHECK(f.load(rom.data(), rom.size(), 0));
    f.attach(Driver::Keyboard, keyboard);
    f.attach(Driver::Mouse, mouse);
    Capture trace;
    f.set_trace([&](uint64_t tick, Event event, const Packet &p) {
        trace.emplace_back(tick, event, p.command, p.data, p.size);
    });
    uint64_t t = 0;
    auto advance = [&](uint64_t duration) {
        const auto end = t + duration;
        while (t < end) {
            t = std::min(t + quantum, end);
            f.sync(t);
        }
    };
    advance(16 * 2200000);
    auto poll = [&](int mask, int value) {
        for (int i = 0; i < 5000; ++i) {
            advance(1600);
            if ((f.read(0xc027, t) & mask) == value) return true;
        }
        return false;
    };
    // Host Talk register 3 returns a length/status byte, then low byte first.
    for (int cmd : {0xf2, 0xf3}) {
        f.write(0xc026, cmd, t);
        CHECK(poll(1, 0));
        for (int expected : {0x81, 1, cmd == 0xf2 ? 0x22 : 0x03}) {
            CHECK(poll(32, 32));
            CHECK(f.read(0xc026, t) == expected);
        }
    }
    f.read(0xc024, t); // Drain the startup mouse pair.
    f.read(0xc024, t);
    SDL_Event ev{};
    ev.type = SDL_EVENT_KEY_DOWN;
    ev.key.scancode = SDL_SCANCODE_A;
    CHECK(keyboard.process_event(ev));
    CHECK(mouse.inject_relative_motion(5, -3));
    CHECK(keyboard.service_requested() && !mouse.service_requested());
    advance(200000);
    CHECK(poll(8, 8));
    CHECK(f.read(0xc000, t) == 0xe1);
    CHECK(poll(128, 128));
    CHECK(f.read(0xc024, t) == 0x85);
    CHECK(f.read(0xc024, t) == 0xfd);
    CHECK(!keyboard.service_requested());
    CHECK(f.adb_bus().stats().errors == 0);
    CHECK(f.adb_bus().stats().requests == 1);
    std::vector<unsigned> replies;
    uint64_t request = 0;
    for (const auto &[tick, event, command, data, size] : trace) {
        if (event == Event::ServiceRequest) {
            CHECK(command == 0x3c);
            request = tick;
        } else if (event == Event::High && request) {
            CHECK(tick == request + ADBBus::ticks(200));
            request = 0;
        } else if (event == Event::Reply) {
            CHECK(size == 2);
            replies.push_back((command << 16) | (data[0] << 8) | data[1]);
        }
    }
    CHECK(replies == std::vector<unsigned>({0x2effff, 0x2f2201, 0x3f0301, 0x3cfd85, 0x2c00ff}));
    return trace;
}

static void control_reset(const std::vector<uint8_t> &rom) {
    ADB_Keyboard keyboard;
    ADBFirmware f;
    CHECK(f.load(rom.data(), rom.size(), 0));
    f.attach(Driver::Keyboard, keyboard);
    uint64_t t = 2200000 * 16;
    f.sync(t);
    CHECK(!f.reset_asserted());
    auto key = [&](SDL_Scancode scan, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scan;
        CHECK(keyboard.process_event(event));
    };
    auto run = [&](unsigned lines, bool expected) {
        for (unsigned i = 0; i < lines; ++i) {
            f.sync(t += 912);
            CHECK(f.reset_asserted() == expected);
        }
    };
    const auto power = SDL_Scancode(KEY_RESET & (SDL_SCANCODE_COUNT - 1));
    key(power, true);
    run(1000, false);
    key(power, false);
    run(1000, false);
    key(SDL_SCANCODE_LCTRL, true);
    key(power, true);
    for (int i = 0; i < 1000 && !f.reset_asserted(); ++i) f.sync(t += 912);
    CHECK(f.reset_asserted());
    f.reset(false, t);
    run(1000, true);
    key(power, false);
    for (int i = 0; i < 1000 && f.reset_asserted(); ++i) f.sync(t += 912);
    CHECK(!f.reset_asserted());
    // The motherboard re-synchronizes the MCU after a warm reset. Keep
    // Control down through the bus reset, keyboard Flush and next Power.
    auto send = [&](uint8_t byte) {
        f.write(0xc026, byte, t);
        for (int i = 0; i < 2000 && (f.read(0xc027, t) & 1); ++i) t += 912;
        CHECK(!(f.read(0xc027, t) & 1));
    };
    for (int byte : {7, 0, 0x32, 0, 0x24}) send(byte);
    if (rom.size() == 4096) for (int i = 0; i < 4; ++i) send(0);
    run(1000, false);
    key(power, true);
    for (int i = 0; i < 1000 && !f.reset_asserted(); ++i) f.sync(t += 912);
    CHECK(f.reset_asserted());
    key(power, false);
    key(SDL_SCANCODE_LCTRL, false);
    for (int i = 0; i < 1000 && f.reset_asserted(); ++i) f.sync(t += 912);
    run(1000, false);
}

static void srq_reset(const std::vector<uint8_t> &rom, unsigned quantum) {
    ADB_Keyboard keyboard;
    ADB_Mouse mouse;
    ADBFirmware f;
    CHECK(f.load(rom.data(), rom.size(), 0));
    f.attach(Driver::Keyboard, keyboard);
    f.attach(Driver::Mouse, mouse);
    uint64_t t = 2200000 * 16;
    f.sync(t);
    f.read(0xc024, t);
    f.read(0xc024, t);
    auto wait = [&](auto ready) {
        const auto limit = t + 1600000;
        while (!ready()) {
            CHECK(t < limit);
            f.sync(t += quantum);
        }
    };
    auto send = [&](uint8_t byte) {
        f.write(0xc026, byte, t);
        wait([&] { return !(f.read(0xc027, t) & 1); });
    };
    auto receive = [&] {
        wait([&] { return f.read(0xc027, t) & 0x20; });
        return f.read(0xc026, t);
    };
    // With keyboard autopoll disabled the host services SRQ, fetches
    // register 0 and selectively forwards key transitions via SendInfo.
    send(4);
    send(1);
    auto report = [&](SDL_Scancode scan, uint8_t first, uint8_t second) {
        SDL_Event event{};
        event.type = SDL_EVENT_KEY_DOWN;
        event.key.scancode = scan;
        CHECK(keyboard.process_event(event));
        CHECK(receive() & 8);
        send(0xc2);
        CHECK(receive() == 0x81);
        CHECK(receive() == second);
        CHECK(receive() == first);
    };
    report(SDL_SCANCODE_LCTRL, 0x36, 0xff);
    send(0x11);
    send(0x36);
    const auto power = SDL_Scancode(KEY_RESET & (SDL_SCANCODE_COUNT - 1));
    report(power, 0x7f, 0x7f);
    CHECK(!f.reset_asserted());
    send(0x10); // ResetSys issues a timed pulse even without a key release.
    wait([&] { return f.reset_asserted(); });
    f.reset(false, t);
    SDL_Event event{};
    event.type = SDL_EVENT_KEY_UP;
    event.key.scancode = power;
    CHECK(keyboard.process_event(event));
    wait([&] { return !f.reset_asserted(); });
    // A queued release can signal SRQ before the motherboard sends Sync.
    CHECK(receive() == 0x08);
    const bool rom03 = rom.size() == 4096;
    for (int byte : {7, 0, 0x32, 0, rom03 ? 0x25 : 0x24}) send(byte);
    if (rom03) for (int byte : {0x20, 0x26, 0x2d, 0x2d}) send(byte);
    send(0x0d);
    CHECK(receive() == (rom03 ? 0xf6 : 0xf5));
    CHECK(!f.reset_asserted());
}

static void host_input(const std::vector<uint8_t> &rom) {
    ADBFirmware f;
    ADBFirmwareInput input(f);
    CHECK(f.load(rom.data(), rom.size(), 0));
    uint64_t t = 2200000 * 16;
    f.sync(t);
    constexpr int lines = 262;
    constexpr int ticks = 912;
    int line = 0;
    auto scanline = [&] {
        f.set_vbl(line >= 212, t += ticks);
        input.paste_scanline(lines * ticks, ticks);
        line = (line + 1) % lines;
    };
    auto frame = [&] {
        for (int i = 0; i < lines; ++i) scanline();
    };
    auto wait = [&](uint8_t flag) {
        for (int i = 0; i < 90; ++i) {
            if (f.read(0xc027, t) & flag) return true;
            frame();
        }
        return false;
    };
    auto read_key = [&] {
        CHECK(wait(8));
        auto key = f.read(0xc000, t);
        f.read(0xc010, t);
        return key;
    };
    f.read(0xc024, t);
    f.read(0xc024, t);
    SDL_Event event{};
    event.button.button = SDL_BUTTON_LEFT;
    event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    input.mouse.wire_event(event);
    event.type = SDL_EVENT_MOUSE_BUTTON_UP;
    input.mouse.wire_event(event);
    for (int y : {0, 0x80}) {
        CHECK(wait(0x80));
        CHECK(f.read(0xc024, t) == 0x80);
        CHECK(f.read(0xc024, t) == y);
    }
    event = {};
    event.type = SDL_EVENT_MOUSE_MOTION;
    event.motion.xrel = 10;
    event.motion.yrel = -10;
    input.mouse.wire_event(event);
    input.mouse.wire_event(event);
    CHECK(wait(0x80));
    CHECK(f.read(0xc024, t) == 0x86);
    CHECK(f.read(0xc024, t) == 0xfa);
    CHECK(!input.mouse.wire_busy());

    input.start_paste(normalize_keyboard_paste("aA!\r\nb\n\nc\rd"));
    CHECK(wait(8));
    frame();
    frame();
    for (auto byte : std::string("aA!\rb\r\rc\rd")) {
        CHECK(read_key() == (byte | 0x80));
    }
    // A prompt reader should receive more than one character per frame.
    // The delayed reader above must still see every character in order.
    std::string expected;
    for (int i = 0; i < 6; ++i) expected += "abc ABC!123\r";
    input.start_paste(expected);
    std::string received;
    for (int i = 0; i < 60 * lines; ++i) {
        scanline();
        if (f.read(0xc027, t) & 8) {
            received += static_cast<char>(f.read(0xc000, t) & 0x7f);
            f.read(0xc010, t);
        }
    }
    CHECK(received == expected);

    keyboard_events::down = SDL_EVENT_USER;
    keyboard_events::up = SDL_EVENT_USER+1;
    keyboard_events::source = 1;
    auto osk = [&](int code, bool down) {
        SDL_Event key{};
        key.type = down ? keyboard_events::down : keyboard_events::up;
        key.user.windowID = keyboard_events::source;
        key.user.code = code;
        input.key_event(key);
        CHECK(input.keyboard_state.snapshot().onscreen[code] == down);
    };
    for (bool locked : {true, false}) {
        osk(ADB_CAPS_LOCK, true);
        frame();
        CHECK(input.keyboard_state.snapshot().modifiers.caps != locked);
        osk(ADB_CAPS_LOCK, false);
        for (int i = 0; i < 3; ++i) frame();
        CHECK(input.keyboard_state.snapshot().modifiers.caps == locked);
        osk(ADB_A, true);
        osk(ADB_A, false);
        CHECK(read_key() == (locked ? 0xc1 : 0xe1));
    }
    osk(ADB_LEFT_SHIFT, true);
    osk(ADB_A, true);
    CHECK(read_key() == 0xc1);
    CHECK(input.keyboard_state.snapshot().modifiers.shift);
    CHECK(read_key() == 0xc1);
    osk(ADB_A, false);
    osk(ADB_LEFT_SHIFT, false);
    for (int i = 0; i < 5; ++i) frame();
    CHECK(!(f.registers().status() & 8));
    CHECK(!input.keyboard_state.snapshot().modifiers.shift);

    input.control_panel();
    CHECK(wait(0x20));
    CHECK(f.read(0xc026, t) == 0x20);
    frame();
    CHECK(!(input.keyboard_state.snapshot().modifiers.value & 0x82));

    osk(ADB_CONTROL, true);
    input.control_panel();
    CHECK(wait(0x20));
    CHECK(f.read(0xc026, t) == 0x20);
    frame();
    CHECK(input.keyboard_state.snapshot().modifiers.ctrl);
    osk(ADB_CONTROL, false);
    frame();
    CHECK(!input.keyboard_state.snapshot().modifiers.ctrl);
    keyboard_events::source = keyboard_events::down = keyboard_events::up = 0;

    // Set French keyboard layout. Pasting A requires a different position.
    for (int byte : {6, 0x32, 2, 0x24}) {
        f.write(0xc026, byte, t);
        for (int i = 0; i < 2000 && (f.read(0xc027, t) & 1); ++i) t += 912;
        CHECK(!(f.read(0xc027, t) & 1));
    }
    frame();
    CHECK(input.keyboard_state.snapshot().language == 2);
    input.start_paste("a");
    CHECK(read_key() == 0xe1);
}

// Exercise the ROM 03 shortcuts through SDL scancodes and guest-visible registers.
static void accessibility(const std::vector<uint8_t> &rom) {
    ADBFirmware f;
    ADBFirmwareInput input(f);
    CHECK(f.load(rom.data(), rom.size(), 0));
    uint64_t t = 2200000 * 16;
    f.sync(t);
    // ROM 03 Sync includes the Mouse Keys speed and acceleration settings.
    for (int byte : {7, 0, 0x32, 0, 0x25, 0x20, 0x26, 0x2d, 0x2d}) {
        f.write(0xc026, byte, t);
        for (int i = 0; i < 2000 && (f.read(0xc027, t) & 1); ++i) t += 912;
        CHECK(!(f.read(0xc027, t) & 1));
    }
    auto frames = [&](int count) {
        while (count--) {
            f.set_vbl(true, t += 45800);
            f.set_vbl(false, t += 193144);
        }
    };
    frames(40);
    f.read(0xc024, t);
    f.read(0xc024, t);
    auto key = [&](SDL_Scancode scan, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scan;
        input.key_event(event);
        frames(5);
    };
    auto tap = [&](SDL_Scancode scan) {
        key(scan, true);
        key(scan, false);
    };

    for (int i = 0; i < 5; ++i) tap(SDL_SCANCODE_LSHIFT);
    tap(SDL_SCANCODE_LSHIFT);
    CHECK(f.read(0xc025, t) & 1);
    for (int expected : {0xc1, 0xe1}) {
        tap(SDL_SCANCODE_A);
        CHECK(f.read(0xc000, t) == expected);
        f.read(0xc010, t);
    }
    for (int i = 0; i < 5; ++i) tap(SDL_SCANCODE_LSHIFT);
    tap(SDL_SCANCODE_LSHIFT);
    CHECK(!(f.read(0xc025, t) & 1));

    auto apple = (open_apple_mod() & SDL_KMOD_LGUI) ? SDL_SCANCODE_LGUI : SDL_SCANCODE_LALT;
    key(SDL_SCANCODE_LSHIFT, true);
    key(apple, true);
    tap(SDL_SCANCODE_NUMLOCKCLEAR);
    key(apple, false);
    key(SDL_SCANCODE_LSHIFT, false);
    tap(SDL_SCANCODE_KP_6);
    CHECK((f.read(0xc027, t) & 0x88) == 0x80);
    CHECK(f.read(0xc024, t) == 0x81);
    CHECK(f.read(0xc024, t) == 0x80);
}

int main(int argc, char **argv) {
    synthetic();
    wiring();
    CHECK(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> rom(std::istreambuf_iterator<char>(input), {});
    for (unsigned quantum : {16, 113, 912}) srq_reset(rom, quantum);
    if (rom.size() == 4096) accessibility(rom);
    host_input(rom);
    control_reset(rom);
    auto attached = responses(rom, 912);
    CHECK(attached == responses(rom, 16));
    CHECK(attached == responses(rom, 113));
    CHECK(attached == responses(rom, 40000000));
    auto trace = capture(rom, 912);
    CHECK(trace == capture(rom, 113));
    CHECK(trace == capture(rom, 40000000));
    unsigned index = 0;
    uint64_t previous = 0;
    for (const auto &[tick, event, command, data, size] : trace) {
        CHECK(tick >= previous);
        previous = tick;
        if (event == Event::Low || event == Event::High) continue;
        switch (index) {
            case 0: CHECK(event == Event::GlobalReset); break;
            case 1: CHECK(event == Event::Flush && command == 0x21); break;
            case 2: CHECK(event == Event::Listen && command == 0x3B); break;
            case 3: CHECK(event == Event::Payload && size == 2 && data[0] == 3 && data[1] == 0); break;
            default:
                CHECK(command == (index < 6 ? 0x2E : 0x2C));
                CHECK(event == (index % 2 == 0 ? Event::Talk : Event::NoResponse));
        }
        ++index;
    }
    CHECK(index > 8);
}
