#include "debugger/TraceFormatter.hpp"
#include <cstdio>
#include <string>

#include "debugger/Monitor.hpp"

gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

static std::vector<std::string> listing(MMU &mmu, processor_type model, mos65xx::ListingCursor cursor) {
    const TraceFormatter formatter(model, true);
    line_buffer row;
    std::vector<std::string> lines;
    for (const auto &record : speculate_memory(mmu, model, cursor, 2)) {
        lines.push_back(formatter.format_row(record, RowKind::Speculative, row));
    }
    return lines;
}

static bool check(MMU &mmu, processor_type model, const char *next_pc) {
    const auto lines = listing(mmu, model, {0x2000});
    if (lines.size() != 2 || lines[1].find(next_pc) == std::string::npos ||
        lines[1].find("NOP") == std::string::npos) {
        std::fprintf(stderr, "model %d: expected NOP at %s after $22\n", int(model), next_pc);
        return false;
    }

    // The execution core skips invalid NOP operands without saving them.
    // Only JSL has a recorded operand for this opcode.
    const TraceFormatter formatter(model, true);
    line_buffer row;
    system_trace_entry_t entry{};
    entry.pc = 0x2000;
    entry.opcode = 0x22;
    entry.operand = 0xABCDEF;
    const std::string line = formatter.format_row(entry, RowKind::Completed, row);
    const bool correct = model == PROCESSOR_65816
        ? line.find("22 EF CD AB") != std::string::npos && line.find("JSL") != std::string::npos
        : line.find("???") != std::string::npos && line.find("EF") == std::string::npos;
    if (!correct) std::fprintf(stderr, "model %d: unexpected trace: %s\n", int(model), line.c_str());
    return correct;
}

static bool check_65816(MMU &mmu, uint8_t *ram) {
    const TraceFormatter formatter(PROCESSOR_65816, true);
    line_buffer row;
    system_trace_entry_t entry{};
    for (uint8_t opcode : {0x44, 0x54}) {
        ram[0xFFFF] = opcode;
        ram[0] = 0x34;
        ram[1] = 0x12;
        ram[2] = 0xEA;
        const auto lines = listing(mmu, PROCESSOR_65816, {0xFFFF});
        entry.opcode = opcode;
        entry.operand = 0x3412;  // The core stores source in the low byte.
        const std::string completed = formatter.format_row(entry, RowKind::Completed, row);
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
        const auto lines = listing(mmu, PROCESSOR_65816, {0, {emulation, true, true}});
        if ((lines[1].find("#$1234") != std::string::npos) == emulation) return false;
        // A saved row carries its own width, independent of the current listing.
        entry.opcode = 0xA9;
        entry.operand = 0x1234;
        entry.f_op_sz = emulation ? 2 : 1;
        const std::string line = formatter.format_row(entry, RowKind::Completed, row);
        if (line.find(emulation ? "#$1234" : "#$34") == std::string::npos) return false;
    }
    return true;
}

static bool check_monitor(MMU &mmu, uint8_t *ram) {
    system_trace_buffer trace(8);
    TraceDisplayOptions display;
    Monitor monitor(display);
    monitor.bind(&mmu, nullptr, nullptr, nullptr, PROCESSOR_65816, &trace);
    // REP is the last of 30 rows. A continuation must retain its width.
    for (int i = 0; i < 29; ++i) ram[0x800 + i] = 0xEA;
    ram[0x81D] = 0xC2;
    ram[0x81E] = 0x20;
    ram[0x81F] = 0xA9;
    ram[0x820] = 0x34;
    ram[0x821] = 0x12;
    monitor.execute("l 0800");
    const auto &continued = monitor.execute("l");
    if (continued.size() != 31 || continued[1].find("#$1234") == std::string::npos) return false;
    display.show_opbytes = true;
    display.labels[0x81F] = "restart";
    // Listing and symbol lookup are independent of retained history.
    monitor.bind(&mmu, nullptr, nullptr, nullptr, PROCESSOR_65816, nullptr);
    const auto &symbol = monitor.execute("slookup 081F");
    if (symbol.empty() || symbol.front().find("restart") == std::string::npos) return false;
    const auto &fresh = monitor.execute("l 081F");
    return fresh.size() == 31 && fresh[1].find("00/081F: A9 34") == 0 &&
           fresh[1].find("#$34") != std::string::npos &&
           fresh[1].find("restart") != std::string::npos && trace.total_written() == 0;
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
           check_65816(mmu, ram) && check_monitor(mmu, ram) ? 0 : 1;
}
