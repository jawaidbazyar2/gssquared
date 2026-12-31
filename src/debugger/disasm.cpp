#include "debugger/disasm.hpp"
#include "debugger/trace_format.hpp"
#include "mmus/mmu.hpp"

std::vector<system_trace_entry_t> speculate_memory(MMU &mmu, processor_type model,
                                                   mos65xx::ListingCursor &cursor, size_t count) {
    return mos65xx::speculate(model, cursor, count, [&mmu](uint32_t address) {
        return mmu.read_raw(address, 0xEE);
    });
}

std::string format_speculative(const system_trace_entry_t &entry, processor_type model,
                               const trace_column_layout &layout, bool show_bytes) {
    line_buffer buffer;
    emit_instruction(buffer, layout, model == PROCESSOR_65816, show_bytes,
                     decode_record(model, entry, RowKind::Speculative));
    return buffer.get();
}
