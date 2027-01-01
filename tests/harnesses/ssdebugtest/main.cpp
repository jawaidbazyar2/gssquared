/*
 *   Checks that the debugger shows Second Sight and doesn't change it. Two
 *   cards run the original firmware (1.4-BEEF) for one second. For one of them,
 *   the debugger's panels are open, and its memories are read at each frame and
 *   after each Apple access. Both cards must run the same instructions and have
 *   the same memories and the same reply to the Apple.
 *
 *   This reply comes from the firmware's GetStatus command: write 0 to $C0B0,
 *   wait for $C0B8, then read $C0B2 (ROM_BEEF.asm).
 */

#include "debugger/Monitor.hpp"
#include "devices/secondsight/ss_card.hpp"
#include "devices/secondsight/ss_debug.hpp"
#include "gs2.hpp"
#include "util/DebugFormatter.hpp"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <memory>
#include <tuple>

// Variables of gs2.cpp that the debugger library needs.
gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

static bool same(const Z180::State &a, const Z180::State &b) {
    auto fields = [](const Z180::State &s) {
        return std::tie(s.pc, s.sp, s.af, s.bc, s.de, s.hl, s.ix, s.iy, s.af2, s.bc2, s.de2, s.hl2, s.r, s.i, s.im, s.iff1,
                        s.iff2, s.halt, s.tstates);
    };
    return fields(a) == fields(b);
}

static std::string text(DebugFormatter *panel) {
    std::unique_ptr<DebugFormatter> owner(panel);
    std::string all;
    for (const auto &line : panel->getLines()) all += line + "\n";
    return all;
}

static void open_panels(SSCard &card, const DebugMemory &memory) {
    assert(text(secondsight_debug_board(card, "1.4-BEEF", false)).find("1.4-BEEF Lattice chip: Original (BE8C)") != std::string::npos);
    char pc[16];
    std::snprintf(pc, sizeof(pc), "PC: %04X", card.processor().get_state().pc);
    assert(text(secondsight_debug_z180(card)).find(pc) != std::string::npos);
    assert(text(secondsight_debug_oti087(card)).find("OTI-087X") == 0);
    assert(text(secondsight_debug_bt481(card)).find("\nF8:") != std::string::npos);
    std::vector<uint8_t> bytes;
    assert(memory.read("ssram", 0x400, 32, bytes) && bytes[5] == card.sram_data()[0x405]);
    assert(memory.read("ssvram", 0x80000, 32, bytes));
    const uint16_t address = card.processor().get_state().pc;
    assert(memory.read("z180", address, 1, bytes) && bytes[0] == card.peek_memory(card.processor().physical_address(address)));
}

static void check_commands(DebugMemory &memory) {
    TraceDisplayOptions display;
    Monitor monitor(display);
    MemoryWatch watches;
    std::vector<std::string> panels;
    monitor.bind(nullptr, &watches, nullptr, &panels, PROCESSOR_6502, nullptr, nullptr, &memory);
    assert(monitor.execute("dump").size() == 4);
    assert(monitor.execute("dump \"ssram\" 00/0400.041F").size() == 3);
    assert(monitor.execute("dump \"ssvram\" 08/0000.001F").size() == 3);
    monitor.execute("watch \"ssram\" 00/0400.040F");
    monitor.execute("watch \"ssvram\" 08/0000.000F");
    assert(watches.size() == 2 && watches.begin()->space == "ssram");
    assert(monitor.execute("watch").size() == 3);
    monitor.execute("nowatch 1");
    monitor.execute("nowatch 2");
    assert(watches.size() == 0);
    assert(monitor.execute("dump \"ssram\" 02/0000").front().find("Error:") == 0);
    // A list without an address goes on after the last one.
    const auto first = monitor.execute("list \"z180\" 0000"), next = monitor.execute("list \"z180\"");
    assert(first.size() == 31 && next.size() == 31 && first[1].find("0000  ") == 0 && next[1] > first[30]);
    assert(monitor.execute("list \"ssram\" 0000").front().find("Error:") == 0);
    assert(monitor.execute("dump \"absent\" 00/0000").front().find("Error:") == 0);
}

struct Result {
    std::vector<Z180::State> trace;
    std::vector<uint8_t> status, sram, vram;
};

static Result run(const uint8_t *rom, bool debugger) {
    constexpr uint64_t rate = 14'318'180;
    SSCard card(rom, rate);
    Result result;
    card.processor().trace = [&](const Z180::State &s) { result.trace.push_back(s); };
    DebugMemory memory;
    secondsight_debug_memory([&]() -> SSCard & { return card; }, memory);
    uint64_t ticks = 0;
    auto access = [&](uint16_t address, bool read, uint8_t value = 0) {
        ticks += 14;
        slot_bus_transfer_t transfer{ticks, address, value, read};
        while (card.observe(transfer)) transfer.ticks = ticks = slot_bus_next_fall(ticks);
        if (debugger) open_panels(card, memory);
        return transfer.data;
    };
    for (unsigned frame = 1; frame <= 60; ++frame) {
        ticks = std::max(ticks, rate * frame / 60);
        access(uint16_t(0x400 + frame), false, uint8_t(frame));
        card.catch_up(ticks);
        if (debugger) open_panels(card, memory);
    }
    if (debugger) check_commands(memory);
    access(0xc0b0, false, 0);
    unsigned polls = 0;
    while (!(access(0xc0b8, true) & 1)) assert(++polls < 100000);
    access(0xc0b2, true);
    for (int i = 0; i < 12; ++i) result.status.push_back(access(0xc0b2, true));
    card.catch_up(ticks + rate / 60);
    if (debugger) open_panels(card, memory);
    assert(memory.read("ssram", 0, SSCard::SRAM_SIZE, result.sram));
    assert(memory.read("ssvram", 0, OTI087::VRAM_SIZE, result.vram));
    return result;
}

int main(int argc, char **argv) {
    assert(argc == 2);
    std::vector<uint8_t> rom(SSCard::ROM_SIZE);
    std::ifstream in(argv[1], std::ios::binary);
    in.read(reinterpret_cast<char *>(rom.data()), rom.size());
    assert(size_t(in.gcount()) == rom.size());
    const Result plain = run(rom.data(), false), shown = run(rom.data(), true);
    assert(plain.trace.size() > 100000 && plain.trace.size() == shown.trace.size());
    for (size_t i = 0; i < plain.trace.size(); ++i) assert(same(plain.trace[i], shown.trace[i]));
    assert(std::string(plain.status.begin(), plain.status.begin() + 5) == "GSVGA");
    assert(plain.status == shown.status && plain.sram == shown.sram && plain.vram == shown.vram);
    std::printf("PASS: %zu instructions are the same with the debugger open\n", plain.trace.size());
}
