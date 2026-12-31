#include <cstdio>
#include <string>

#include "debugger/disasm.hpp"

gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

static bool check(MMU &mmu, processor_type model, const char *next_pc) {
    Disassembler listing(&mmu, model);
    listing.setAddress(0x2000);
    const auto lines = listing.disassemble(2);
    if (lines.size() != 2 || lines[1].find(next_pc) == std::string::npos ||
        lines[1].find("NOP") == std::string::npos) {
        std::fprintf(stderr, "model %d: expected NOP at %s after $22\n", int(model), next_pc);
        return false;
    }

    // The execution core skips invalid NOP operands without saving them.
    // Only JSL has a recorded operand for this opcode.
    system_trace_buffer trace(8, model);
    trace.decode_opts.show_opbytes = true;
    system_trace_entry_t entry{};
    entry.pc = 0x2000;
    entry.opcode = 0x22;
    entry.operand = 0xABCDEF;
    const std::string line = trace.decode_trace_entry(&entry);
    const bool correct = model == PROCESSOR_65816
        ? line.find("22 EF CD AB") != std::string::npos && line.find("JSL") != std::string::npos
        : line.find("???") != std::string::npos && line.find("EF") == std::string::npos;
    if (!correct) std::fprintf(stderr, "model %d: unexpected trace: %s\n", int(model), line.c_str());
    return correct;
}

int main() {
    static uint8_t ram[65536];
    MMU mmu(256, GS2_PAGE_SIZE);
    for (int page = 0; page < 256; ++page) {
        mmu.map_page_both(page, ram + page * GS2_PAGE_SIZE, "TEST RAM");
    }
    // Place a NOP at every possible next PC.
    ram[0x2000] = 0x22;
    ram[0x2001] = ram[0x2002] = ram[0x2003] = ram[0x2004] = 0xEA;
    return check(mmu, PROCESSOR_6502, "2001:") &&
           check(mmu, PROCESSOR_65C02, "2002:") &&
           check(mmu, PROCESSOR_65816, "00/2004:") ? 0 : 1;
}
