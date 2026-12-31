#include "debugger/TraceFormatter.hpp"

#include <cstdio>
#include <string>

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); return false; \
} } while (false)

static bool check_layout(processor_type model, bool bytes) {
    const bool banked = model == PROCESSOR_65816;
    const uint32_t bank = banked ? 0xAB0000 : 0;
    TraceDisplayOptions display;
    display.show_opbytes = bytes;
    display.labels = {{0, "zero"}, {bank | 0x2000, "start"}, {bank | 0x2004, "target"}};
    const TraceFormatter formatter(model, display);
    const auto &cols = formatter.layout();
    line_buffer row;
    const std::string header = formatter.format_header(row);
    CHECK(header.substr(cols.pc, banked ? 5 : 2) == (banked ? "PB/PC" : "PC"));
    CHECK((header.find("Bytes") != std::string::npos) == bytes);
    CHECK(header.substr(cols.opcode, 2) == "Op" && header.substr(cols.label) == "Label");

    mos65xx::TraceEntry entry{};
    entry.pb = bank >> 16;
    entry.pc = 0x2000;
    entry.opcode = 0xAD;
    entry.operand = 0x1234;
    entry.f_op_sz = 2;
    const std::string history = formatter.format_row(entry, RowKind::Completed, row);
    const std::string preview = formatter.format_row(entry, RowKind::Speculative, row);
    std::string instruction = banked ? "AB/2000: " : "2000: ";
    if (bytes) instruction += "AD 34 12    ";
    instruction += "LDA  $1234";
    CHECK(preview.substr(0, cols.pc) == std::string(cols.pc, ' '));
    CHECK(preview.substr(cols.pc, instruction.size()) == instruction);
    CHECK(history.substr(cols.pc, cols.eaddr - cols.pc) == preview.substr(cols.pc, cols.eaddr - cols.pc));
    CHECK(history[0] == '0' && history.substr(cols.a, 2) == "00");
    CHECK(history.substr(cols.eaddr, banked ? 11 : 8) == (banked ? "00/0000> 00" : "0000> 00"));
    CHECK(history.substr(cols.label) == "zero");
    CHECK(preview.substr(cols.eaddr, cols.label - cols.eaddr) == std::string(cols.label - cols.eaddr, ' '));
    CHECK(preview.substr(cols.label) == "start");

    entry.pc = 0x2006;
    entry.opcode = 0xD0;
    entry.operand = 0xFC;
    entry.f_op_sz = 1;
    for (auto kind : {RowKind::Completed, RowKind::Speculative}) {
        const std::string branch = formatter.format_row(entry, kind, row);
        CHECK(branch.substr(cols.opcode, 10) == "BNE  $2004");
        CHECK(branch.substr(cols.label) == "target");
    }
    entry.f_irq = 1;
    const std::string irq = formatter.format_row(entry, RowKind::Completed, row);
    CHECK(irq.substr(cols.opcode) == "IRQ");
    return true;
}

static bool check_widths() {
    const TraceFormatter formatter(PROCESSOR_65816);
    mos65xx::TraceEntry wide{};
    wide.opcode = 0xA9;
    wide.operand = 0x1234;
    wide.f_op_sz = 2;
    auto narrow = wide;
    narrow.f_op_sz = 1;
    line_buffer row;
    for (const auto &entry : {wide, narrow, wide}) {
        const std::string line = formatter.format_row(entry, RowKind::Completed, row);
        CHECK(line.substr(formatter.layout().operand) == (entry.f_op_sz == 2 ? "#$1234" : "#$34"));
    }
    return true;
}

int main() {
    for (auto model : {PROCESSOR_6502, PROCESSOR_65C02, PROCESSOR_65816}) {
        for (bool bytes : {false, true}) {
            if (!check_layout(model, bytes)) return 1;
        }
    }
    return check_widths() ? 0 : 1;
}
