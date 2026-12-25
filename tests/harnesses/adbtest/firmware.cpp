#include "devices/adb/ADBFirmware.hpp"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <vector>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #expr); \
    std::exit(1); \
} } while (false)

static void latches() {
    KeyGLU g;
    g.host_write(0xC027, 0xFF);
    CHECK(g.status() == 0x54);
    g.host_write(0xC026, 0x09);
    CHECK(g.micro_read(1) == 9 && g.status() == 0x55);
    CHECK(g.micro_read(4) == 0x40 && g.micro_read(1) == 9 && g.status() == 0x54);
    g.micro_write(7, 0x53);
    CHECK(g.data_irq() && g.host_read(0xC026) == 0x53 && g.data_irq());
    CHECK(g.host_read(0xC027) == 0x74);
    g.micro_write(7, 0x42); // Earlier status read cannot acknowledge a new byte.
    CHECK(g.host_read(0xC026) == 0x42 && g.data_irq());
    CHECK(g.host_read(0xC027) == 0x74 && g.host_read(0xC026) == 0x42 && !g.data_irq());

    g.micro_write(5, 0x80);
    g.micro_write(6, 0x41);
    g.micro_write(0, 0x61);
    CHECK(g.micro_read(4) == 0x11 && g.input_irq());
    CHECK(g.host_read(0xC00F) == 0xE1 && g.host_read(0xC025) == 0x41);
    CHECK(g.host_read(0xC010) == 0xE1 && !g.input_irq());
    CHECK(g.host_read(0xC000) == 0x61);
    g.micro_write(5, 0);
    CHECK(g.micro_read(4) == 0);
    g.micro_write(3, 0x37);
    g.micro_write(2, 0x21);
    CHECK(!g.input_irq() && g.status() == 0xD4);
    g.set_vbl(true);
    CHECK(g.input_irq() && g.host_read(0xC024) == 0x21);
    CHECK(g.input_irq() && g.status() == 0xD6);
    CHECK(g.host_read(0xC024) == 0x37 && !g.input_irq() && g.status() == 0x54);
}

static void boundary() {
    std::array<uint8_t,4096> rom{};
    rom[0xFFF] = 0xF0;
    const uint8_t code[] = {
        0x3C,0x17,0xE4, 0x3C,0x1F,0xE5, // Select data register
        0x3C,0xAB,0xE0, 0x3C,0xFF,0xE1, // Drive byte
        0x9F,0xE4, 0x42                 // Falling strobe at cycle 21
    };
    std::copy(std::begin(code), std::end(code), rom.begin());
    ADBFirmware f;
    CHECK(f.load(rom.data(), rom.size(), 101));
    constexpr uint64_t edge = 101 + 21*16;
    CHECK(f.read(0xC027, edge-1) == 0);
    CHECK(f.controller().cycles() == 21);
    CHECK(f.read(0xC027, edge-1) == 0);
    CHECK(f.read(0xC027, edge) == 0x20);
    CHECK(f.read(0xC026, edge) == 0xAB && !f.registers().status());

    // A deferred read must sample the command at the edge, including a
    // host write that occurred while the MCU was executing the strobe.
    const uint8_t read_code[] = {
        0x3C,0x11,0xE4, 0x3C,0x1F,0xE5, 0x9F,0xE4, 0xA5,0xE0, 0x42
    };
    std::copy(std::begin(read_code), std::end(read_code), rom.begin());
    CHECK(f.load(rom.data(), rom.size(), 0));
    f.write(0xC026, 0x67, 13*16 - 1);
    CHECK(f.controller().cycles() == 13);
    f.sync(16*16);
    CHECK(f.controller().regs().a == 0x67);
}

static void exercise(const std::vector<uint8_t> &image, unsigned quantum) {
    const bool rom03 = image.size() == 4096;
    ADBFirmware f;
    uint64_t now = 123;
    CHECK(f.load(image.data(), image.size(), now));
    auto wait = [&](uint8_t mask, uint8_t expected) {
        auto limit = now + 16*100000;
        while ((f.read(0xC027, now) & mask) != expected) {
            CHECK(now < limit);
            now += quantum;
        }
    };
    auto send = [&](std::initializer_list<uint8_t> bytes) {
        for (auto byte : bytes) {
            f.write(0xC026, byte, now);
            CHECK(f.read(0xC027, now) & 1);
            wait(1, 0);
        }
    };
    auto receive = [&]() {
        wait(0x20, 0x20);
        CHECK(f.registers().data_irq());
        auto value = f.read(0xC026, now);
        CHECK(!f.registers().data_irq());
        return value;
    };
    send({7, 0, 0x32, 0, 0x24}); // Synchronize during the startup polling loop.
    if (rom03) send({0, 0, 0, 0});
    f.write(0xC027, 0x14, now);
    send({0x0D});
    CHECK(receive() == (rom03 ? 0xF6 : 0xF5));
    send({8,0x51,0xA5});
    send({9,0x51,0});
    CHECK(receive() == 0xA5);
    send({9,0,uint8_t(rom03 ? 0x10 : 0x14)});
    CHECK(receive() == image.front());
    send({0x11,0}); // SendInfo: A key down.
    wait(8,8);
    CHECK(f.read(0xC000, now) == 0xE1 && f.registers().input_irq());
    CHECK(f.read(0xC025, now) == 0);
    f.write(0xC010,0,now);
    CHECK(!f.registers().input_irq() && f.read(0xC000,now) == 0x61);
    const auto cycles = f.controller().cycles();
    f.reset(false, now);
    CHECK(f.controller().cycles() == cycles);
    f.write(0xC027, 0x10, now);
    send({9,0x51,0});
    CHECK(receive() == 0xA5);
    f.reset(true,now);
    CHECK(f.controller().cycles() == 0 && f.controller().read(0x51) == 0);
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    latches();
    boundary();
    std::ifstream input(argv[1], std::ios::binary);
    std::vector<uint8_t> image(std::istreambuf_iterator<char>(input), {});
    for (unsigned quantum : {16, 113, 912}) exercise(image, quantum);
}
