#include "cpus/mos65xx/Speculation.hpp"

#include <cstdio>
#include <initializer_list>

using namespace mos65xx;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return 1; \
} } while (false)

int main() {
    // Leave emulation, widen A and X, then narrow only A across batch boundaries.
    const uint8_t bytes[] = {
        0x18, 0xFB, 0xC2, 0x30, 0xA9, 0x34, 0x12, 0xE2, 0x20,
        0xA9, 0x56, 0xA2, 0x78, 0x56, 0x38, 0xFB, 0xC2, 0x30, 0xA2, 0x99, 0x22
    };
    size_t reads = 0;
    const auto peek = [&](uint32_t address) -> std::optional<uint8_t> {
        ++reads;
        if (address >= sizeof(bytes)) return std::nullopt;
        return bytes[address];
    };
    ListingCursor cursor{0, {true, true, true}};
    CHECK(speculate(PROCESSOR_65816, cursor, 0, peek).empty() && reads == 0);
    auto records = speculate(PROCESSOR_65816, cursor, 3, peek);
    CHECK(records.size() == 3 && reads == 4 && cursor.address == 4);
    CHECK(!cursor.context.emulation && !cursor.context.m_8bit && !cursor.context.x_8bit);
    records = speculate(PROCESSOR_65816, cursor, 4, peek);
    CHECK(records.size() == 4 && cursor.address == 14 && reads == 14);
    CHECK(records[0].pc == 4 && records[0].operand == 0x1234 && records[0].f_op_sz == 2);
    CHECK(records[2].operand == 0x56 && records[2].f_op_sz == 1);
    CHECK(records[3].operand == 0x5678 && records[3].f_op_sz == 2);
    CHECK(records[3].cycle == 0 && records[3].eaddr == 0 && records[3].data == 0);
    records = speculate(PROCESSOR_65816, cursor, 6, peek);
    CHECK(records.size() == 4 && cursor.address == 20); // truncated JSL
    CHECK(cursor.context.emulation && cursor.context.m_8bit && cursor.context.x_8bit);
    CHECK(records.back().operand == 0x99 && records.back().f_op_sz == 1);

    // A branch advances linearly, retaining PB across the bank boundary.
    cursor = {0x12FFFF};
    records = speculate(PROCESSOR_65816, cursor, 2, [](uint32_t address) -> std::optional<uint8_t> {
        if (address == 0x12FFFF) return 0x80;
        if (address == 0x120000) return 0xFE;
        if (address == 0x120001) return 0xEA;
        return std::nullopt;
    });
    CHECK(records.size() == 2 && cursor.address == 0x120002);
    CHECK(records[1].pb == 0x12 && records[1].pc == 1 && records[1].opcode == 0xEA);

    for (auto model : {PROCESSOR_6502, PROCESSOR_65C02, PROCESSOR_65816}) {
        cursor = {0};
        records = speculate(model, cursor, 1, [](uint32_t addr) { return addr == 0 ? 0x22 : 0xAB; });
        CHECK(records.size() == 1);
        const unsigned n = model == PROCESSOR_6502 ? 1 : model == PROCESSOR_65C02 ? 2 : 4;
        CHECK(cursor.address == n && records[0].f_op_sz == n - 1);
        CHECK(records[0].operand == (n == 1 ? 0 : n == 2 ? 0xAB : 0xABABAB));
    }
    return 0;
}
