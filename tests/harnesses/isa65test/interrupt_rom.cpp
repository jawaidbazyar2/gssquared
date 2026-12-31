#include "debugger/TraceFormatter.hpp"
#include "cpu.hpp"
#include "cpus/cpu_implementations.hpp"
#include "debugger/Monitor.hpp"
#include "mmus/mmu_iigs.hpp"

#include <cstdio>
#include <fstream>

gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "%s line %d: %s\n", path, __LINE__, #expr); return false; \
} } while (false)

static bool check_rom(const char *path, bool rom03) {
    std::vector<uint8_t> rom(rom03 ? 0x40000 : 0x20000);
    std::ifstream file(path, std::ios::binary);
    CHECK(file.read(reinterpret_cast<char *>(rom.data()), rom.size()));
    NClockIIgs clock;
    MMU_IIe2 mega(256, 128 * 1024, rom.data() + rom.size() - 0x4000, false);
    MMU_IIgs mmu(256, 256 * 1024, rom.size(), rom.data(), &mega);
    mmu.init_map();
    mmu.set_clock(&clock);
    cpu_state cpu(PROCESSOR_65816, 8);
    CHECK(cpu.cpu_type == PROCESSOR_65816);
    cpu.cpun = createCPU(PROCESSOR_65816, &clock);
    cpu.core = cpu.cpun.get();
    cpu.set_mmu(&mmu);
    cpu.reset();
    cpu.core->execute_next(&cpu); // reset vector
    auto &trace = *cpu.trace_buffer;
    TraceDisplayOptions display;
    display.show_opbytes = true;
    const TraceFormatter formatter(cpu.cpu_type, display);
    line_buffer row;
    const auto vector = mmu.vp_read(0xFFFE) | (mmu.vp_read(0xFFFF) << 8);
    CHECK(vector == 0xC074);
    cpu.full_pc = vector;
    const auto head = trace.total_written();
    const auto now = clock.get_c14m();
    const auto cycle = clock.cycle_type;
    const auto slot = mega.get_C8xx_slot();

    for (uint32_t bank : {0x00, 0x01, 0xE0, 0xE1}) {
        const auto base = bank << 16;
        mos65xx::ListingCursor cursor{base | uint32_t(vector)};
        const auto rows = speculate_memory(mmu, PROCESSOR_65816, cursor, 2);
        CHECK(rows.size() == 2 && rows[0].opcode == 0xB8 && rows[1].opcode == 0x5C);
        CHECK(rows[1].pb == bank && rows[1].pc == 0xC075 && rows[1].operand == 0xE10010);
        CHECK(cursor.address == base + 0xC079);
        const std::string line = formatter.format_row(rows[1], RowKind::Speculative, row);
        CHECK(line.find("5C 10 00 E1") != std::string::npos && line.find("JML  $E10010") != std::string::npos);
        CHECK(mmu.read_raw(base | 0xC072) == 0x40);
    }
    Monitor monitor(display);
    monitor.bind(&mmu, nullptr, nullptr, nullptr, PROCESSOR_65816, &trace);
    const auto &output = monitor.execute("l 00/C074");
    CHECK(output.size() == 31 && output[1].find("CLV") != std::string::npos);
    CHECK(output[2].find("JML  $E10010") != std::string::npos);
    CHECK(cpu.full_pc == vector && trace.total_written() == head && clock.get_c14m() == now && clock.cycle_type == cycle);
    CHECK(mega.get_C8xx_slot() == slot);

    // Compare the preview with the actual instruction fetches through the FPI.
    auto live = live_listing_cursor(cpu);
    CHECK(live.address == vector && live.context.emulation);
    CHECK(live.context.m_8bit && live.context.x_8bit && live.carry == bool(cpu.C));
    const auto preview = speculate_memory(mmu, PROCESSOR_65816, live, 2);
    for (const auto &entry : preview) {
        CHECK(cpu.full_pc == entry.pc);
        cpu.core->execute_next(&cpu);
        if constexpr (TraceRequested::trace_enabled) {
            CHECK(cpu.trace_entry.opcode == entry.opcode && cpu.trace_entry.pc == entry.pc);
            if (entry.f_op_sz) CHECK(cpu.trace_entry.operand == entry.operand);
        }
    }
    CHECK(cpu.full_pc == 0xE10010);

    // A preview takes a snapshot. Later register changes cannot alter its walk.
    cpu.E = 0;
    cpu._M = 0;
    cpu._X = 1;
    cpu.C = 0;
    auto native = live_listing_cursor(cpu);
    cpu._M = 1;
    cpu._X = 0;
    cpu.C = 1;
    CHECK(native.address == 0xE10010 && !native.context.emulation);
    CHECK(!native.context.m_8bit && native.context.x_8bit && native.carry == false);
    const auto next = live_listing_cursor(cpu);
    CHECK(next.context.m_8bit && !next.context.x_8bit && next.carry == true);

    // $C070 is still I/O. Do not strobe paddles, toggle ROMBANK or select a slot.
    unsigned calls = 0;
    mega.set_C0XX_read_handler(0xC070, {[](void *p, uint32_t) -> uint8_t {
        ++*static_cast<unsigned *>(p);
        return 0;
    }, &calls});
    mega.set_floating_bus(0x11);
    for (uint32_t addr : {0xC070, 0xC028, 0xC080, 0xC0FF}) {
        mos65xx::ListingCursor cursor{addr};
        CHECK(speculate_memory(mmu, PROCESSOR_65816, cursor, 1).front().opcode == 0xEE);
    }
    CHECK(calls == 0 && mmu.read_raw(0xC074) == 0xB8);
    CHECK(mmu.read_raw(0xC400) == mmu.read_raw(0xFFC400));
    CHECK(mega.get_C8xx_slot() == slot);

    mmu.toggle_rombank();
    CHECK(mmu.read_raw(0xC074) == (rom03 ? 0xB8 : 0x10));
    CHECK(mmu.read_raw(0xFFC074) == 0xB8);
    mmu.set_shadow_register(SHADOW_INH_IOLC);
    mmu.get_memory_base()[0xC074] = 0xEA;
    CHECK(mmu.read_raw(0x00C074) == 0xEA);
    CHECK(mmu.read_raw(0xE0C074) == (rom03 ? 0xB8 : 0x10));
    return true;
}

int main() {
    return check_rom("assets/roms/apple2gs/main.rom", false) &&
           check_rom("assets/roms/apple2gs_rom3/main.rom", true) ? 0 : 1;
}
