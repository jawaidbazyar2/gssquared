#include "debugger/disasm.hpp"
#include "mmus/mmu.hpp"

std::vector<system_trace_entry_t> speculate_memory(MMU &mmu, processor_type model,
                                                   mos65xx::ListingCursor &cursor, size_t count) {
    return mos65xx::speculate(model, cursor, count, [&mmu](uint32_t address) {
        return mmu.read_raw(address, 0xEE);
    });
}
