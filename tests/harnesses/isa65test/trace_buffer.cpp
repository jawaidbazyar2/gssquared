#include "debugger/trace.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

// Frozen offsets shared by legacy files and the debugger protocol.
static_assert(sizeof(system_trace_entry_t) == 40);
static_assert(offsetof(system_trace_entry_t, cycle) == 0);
static_assert(offsetof(system_trace_entry_t, operand) == 8);
static_assert(offsetof(system_trace_entry_t, opcode) == 12);
static_assert(offsetof(system_trace_entry_t, p) == 13);
static_assert(offsetof(system_trace_entry_t, db) == 14);
static_assert(offsetof(system_trace_entry_t, pb) == 15);
static_assert(offsetof(system_trace_entry_t, pc) == 16);
static_assert(offsetof(system_trace_entry_t, a) == 18);
static_assert(offsetof(system_trace_entry_t, x) == 20);
static_assert(offsetof(system_trace_entry_t, y) == 22);
static_assert(offsetof(system_trace_entry_t, sp) == 24);
static_assert(offsetof(system_trace_entry_t, d) == 26);
static_assert(offsetof(system_trace_entry_t, data) == 28);
static_assert(offsetof(system_trace_entry_t, eaddr) == 32);
static_assert(offsetof(system_trace_entry_t, flags) == 36);
static_assert(offsetof(system_trace_entry_t, unused) == 38);

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return false; \
} } while (false)

static bool check_windows(size_t requested, size_t capacity) {
    TraceBuffer<uint16_t> ring(requested);
    CHECK(ring.capacity() == capacity);
    for (size_t written = 0; written <= 3 * capacity; ++written) {
        const size_t retained = std::min(written, capacity);
        CHECK(ring.total_written() == written && ring.count() == retained);
        // Exercise every GET_TRACE window before, at and after wrap.
        for (size_t ago = 0; ago <= retained; ++ago) {
            for (size_t n = 0; n <= retained - ago; ++n) {
                std::vector<uint16_t> values;
                int spans = 0;
                const size_t start = retained - ago - n;
                ring.visit_spans(start, n, [&](const uint16_t *data, size_t count) {
                    ++spans;
                    values.insert(values.end(), data, data + count);
                });
                CHECK(values.size() == n && spans <= 2 && (n || !spans));
                for (size_t i = 0; i < n; ++i) {
                    CHECK(values[i] == written - ago - n + i);
                    CHECK(ring[start + i] == values[i]);
                }
            }
        }
        ring.add_entry(static_cast<uint16_t>(written));
    }
    return true;
}

static bool check_file(const char *path) {
    system_trace_buffer trace(4);
    std::array<system_trace_entry_t, 7> records{};
    for (size_t i = 0; i < records.size(); ++i) {
        auto &entry = records[i];
        entry.cycle = 0x1234567800000000ULL + i;
        entry.pb = 0xE0;
        entry.pc = 0xC074 + i;
        entry.opcode = 0xA9;
        entry.operand = 0x1200 + i;
        entry.f_op_sz = 2;
        trace.add_entry(entry);
    }
    CHECK(save_trace(trace, path));
    std::ifstream file(path, std::ios::binary);
    std::array<char, 4 * 40> bytes;
    CHECK(file.read(bytes.data(), bytes.size()));
    CHECK(file.peek() == EOF);
    CHECK(std::memcmp(bytes.data(), records.data() + 3, bytes.size()) == 0);
    CHECK(trace.total_written() == 7 && trace.count() == 4);
    return true;
}

int main(int argc, char **argv) {
    if (argc != 2) return 1;
    return check_windows(0, 1) && check_windows(1, 1) && check_windows(3, 4) &&
           check_windows(8, 8) && check_file(argv[1]) ? 0 : 1;
}
