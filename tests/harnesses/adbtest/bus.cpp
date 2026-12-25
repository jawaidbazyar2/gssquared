#include "devices/adb/ADBFirmware.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <tuple>
#include <vector>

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

int main(int argc, char **argv) {
    synthetic();
    wiring();
    CHECK(argc == 2);
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> rom(std::istreambuf_iterator<char>(input), {});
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
