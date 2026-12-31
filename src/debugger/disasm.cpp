#include "debugger/disasm.hpp"
#include "cpu.hpp"
#include "mmus/mmu.hpp"

mos65xx::ListingCursor live_listing_cursor(const cpu_state &cpu) {
    if (cpu.cpu_type != PROCESSOR_65816) return {cpu.pc};
    return {cpu.full_pc, {cpu.E != 0, cpu._M != 0, cpu._X != 0}, cpu.C != 0};
}

std::vector<mos65xx::TraceEntry> speculate_memory(MMU &mmu, processor_type model,
                                                   mos65xx::ListingCursor &cursor, std::size_t count) {
    return mos65xx::speculate(model, cursor, count, [&mmu](uint32_t address) {
        return mmu.read_raw(address, 0xEE);
    });
}
