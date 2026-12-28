/*
 *   The Monitor's dump, watch and list commands on the memories of a card
 *   (DebugMemory). The card here has 128 KB of data and a processor that sees
 *   64 KB, whose instructions are all two bytes long.
 */

#include "debugger/Monitor.hpp"
#include "gs2.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#define CHECK(condition) \
    do { if (!(condition)) { std::printf("line %d: %s\n", __LINE__, #condition); std::exit(1); } } while (0)

// The debugger library refers to these globals of the application.
gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

using Lines = std::vector<std::string>;

static bool is_error(const Lines &lines) {
    return lines.size() == 1 && (lines[0].find("Error:") == 0 || lines[0].find("Usage:") == 0);
}

int main() {
    DebugMemory memory;
    memory.add({"data", 0x20000, [](uint32_t start, uint32_t count, uint8_t *out) {
        for (uint32_t i = 0; i < count; ++i) out[i] = uint8_t((start + i) ^ (start + i) >> 16);
    }});
    memory.add({"cpu", 0x10000, [](uint32_t, uint32_t count, uint8_t *out) {
        for (uint32_t i = 0; i < count; ++i) out[i] = 0x41;
    }, [](uint16_t &address, unsigned count) {
        Lines lines;
        for (; count; --count, address += 2) lines.push_back("at " + std::to_string(address));
        return lines;
    }});

    // A read gives the bytes of a range that is inside the memory, and no other.
    std::vector<uint8_t> bytes;
    CHECK(memory.read("data", 0x1fffe, 2, bytes) && bytes == (std::vector<uint8_t>{0xff, 0xfe}));
    CHECK(!memory.read("data", 0x1fffe, 3, bytes) && !memory.read("data", 0x20000, 1, bytes));
    CHECK(!memory.read("data", 0, 0, bytes) && !memory.read("other", 0, 1, bytes));

    Monitor monitor;
    MemoryWatch watches;
    std::vector<std::string> panels;
    monitor.bind(nullptr, &watches, nullptr, nullptr, &panels, nullptr, nullptr, &memory);

    const Lines names = monitor.execute("dump");
    CHECK(names.size() == 3 && names[1] == "\"data\" 00/0000.01/FFFF" && names[2] == "\"cpu\" 00/0000.FFFF");
    const Lines rows = monitor.execute("dump \"data\" 01/0040.0051");
    CHECK(rows.size() == 3 && rows[0] == "data");
    CHECK(rows[1] == "01/0040: 41 40 43 42 45 44 47 46 49 48 4B 4A 4D 4C 4F 4E  A@CBEDGFIHKJMLON");
    CHECK(rows[2].find("01/0050: 51 50  ") == 0 && rows[2].size() == rows[1].size() - 14);
    CHECK(is_error(monitor.execute("dump \"data\" 02/0000")) && is_error(monitor.execute("dump \"other\" 00/0000")));
    CHECK(is_error(monitor.execute("dump \"data\"")));

    monitor.execute("watch \"data\" 01/0400.040F");
    CHECK(watches.size() == 1 && watches.begin()->space == "data");
    CHECK(watches.begin()->start == 0x10400 && watches.begin()->end == 0x1040f);
    monitor.execute("watch 00/0400.040F");
    CHECK(watches.size() == 2 && watches.begin()[1].space.empty());
    const Lines list = monitor.execute("watch");
    CHECK(list.size() == 3 && list[1] == "[1] \"data\" 01/0400.040F" && list[2] == "[2] 00/0400.040F");
    monitor.execute("nowatch 1");
    CHECK(watches.size() == 1 && watches.begin()->id == 2);

    // The list goes on where it stopped.
    const Lines first = monitor.execute("list \"cpu\" 0100"), next = monitor.execute("list \"cpu\"");
    CHECK(first.size() == 31 && first[0] == "cpu" && first[1] == "at 256" && next[1] == "at 316");
    CHECK(is_error(monitor.execute("list \"data\" 0100")) && is_error(monitor.execute("list \"other\"")));
    std::printf("Device memory OK\n");
    return 0;
}
