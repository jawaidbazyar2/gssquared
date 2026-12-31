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

static bool check_65816(MMU &mmu, uint8_t *ram) {
    Disassembler listing(&mmu, PROCESSOR_65816);
    system_trace_buffer trace(8, PROCESSOR_65816);
    trace.decode_opts.show_opbytes = true;
    system_trace_entry_t entry{};
    for (uint8_t opcode : {0x44, 0x54}) {
        ram[0xFFFF] = opcode;
        ram[0] = 0x34;
        ram[1] = 0x12;
        ram[2] = 0xEA;
        listing.setAddress(0xFFFF);
        const auto lines = listing.disassemble(2);
        entry.opcode = opcode;
        entry.operand = 0x3412;  // The core stores source in the low byte.
        const std::string completed = trace.decode_trace_entry(&entry);
        for (const auto *line : {&lines[0], &completed}) {
            if (line->find("34 12") == std::string::npos ||
                line->find("$12,$34") == std::string::npos) {
                std::fprintf(stderr, "wrong block move byte order: %s\n", line->c_str());
                return false;
            }
        }
        if (lines[1].find("00/0002: EA") == std::string::npos) return false;
    }

    // REP cannot widen the accumulator in emulation mode.
    ram[0] = 0xC2;
    ram[1] = 0x20;
    ram[2] = 0xA9;
    ram[3] = 0x34;
    ram[4] = 0x12;
    for (bool emulation : {false, true}) {
        listing.setAddress(0);
        listing.set_mx(true, true, emulation);
        const auto lines = listing.disassemble(2);
        if ((lines[1].find("#$1234") != std::string::npos) == emulation) return false;
        // A saved row carries its own width, independent of the current listing.
        entry.opcode = 0xA9;
        entry.operand = 0x1234;
        entry.f_op_sz = emulation ? 2 : 1;
        const std::string line = trace.decode_trace_entry(&entry);
        if (line.find(emulation ? "#$1234" : "#$34") == std::string::npos) return false;
    }
    return true;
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
           check(mmu, PROCESSOR_65816, "00/2004:") &&
           check_65816(mmu, ram) ? 0 : 1;
}
