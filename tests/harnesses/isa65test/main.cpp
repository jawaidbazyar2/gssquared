#include <cstdio>
#include <string_view>

#include "cpus/mos65xx/InstructionSet.hpp"
#include "cpus/mos65xx/opcodes.hpp"

namespace {
using namespace mos65xx;

// Expected lengths by opcode nibble for the three cores. Lowercase a/b/c
// denote unsupported encodings consuming 1/2/3 bytes. M and X indicate
// two-byte instructions that gain a byte when that width bit is clear.
struct Row {
    char nmos[17];
    char cmos[17];
    char gs[17];
};

constexpr Row rows[16] = {
    // 0123456789ABCDEF    0123456789ABCDEF    0123456789ABCDEF
    {"22aaa22a121aa33a", "22ba222a121a333a", "222222221M113334"}, // 0
    {"22aaa22a13aaa33a", "222a222a131a333a", "2222222213113334"}, // 1
    {"32aa222a121a333a", "32ba222a121a333a", "324222221M113334"}, // 2
    {"22aaa22a13aaa33a", "222a222a131a333a", "2222222213113334"}, // 3
    {"12aaa22a121a333a", "12bab22a121a333a", "122232221M113334"}, // 4
    {"22aaa22a13aaa33a", "222ab22a131ac33a", "2222322213114334"}, // 5
    {"12aaa22a121a333a", "12ba222a121a333a", "123222221M113334"}, // 6
    {"22aaa22a13aaa33a", "222a222a131a333a", "2222222213113334"}, // 7
    {"a2aa222a1a1a333a", "22ba222a121a333a", "223222221M113334"}, // 8
    {"22aa222a131aa3aa", "222a222a131a333a", "2222222213113334"}, // 9
    {"222a222a121a333a", "222a222a121a333a", "X2X222221M113334"}, // A
    {"22aa222a131a333a", "222a222a131a333a", "2222222213113334"}, // B
    {"22aa222a121a333a", "22ba222a121a333a", "X22222221M113334"}, // C
    {"22aaa22a13aaa33a", "222ab22a131ac33a", "2222222213113334"}, // D
    {"22aa222a121a333a", "22ba222a121a333a", "X22222221M113334"}, // E
    {"22aaa22a13aaa33a", "222ab22a131ac33a", "2222322213113334"}, // F
};

bool check(processor_type model, unsigned opcode, char expected) {
    const auto &insn = InstructionSet::get(model).lookup(opcode);
    const bool valid = expected < 'a';
    const auto rule = expected == 'M' ? SizeRule::Accumulator :
                      expected == 'X' ? SizeRule::Index : SizeRule::Fixed;
    const int size = !valid ? expected - 'a' + 1 :
                     rule == SizeRule::Fixed ? expected - '0' : 2;
    auto change = StatusChange::None;
    if (model == PROCESSOR_65816 && opcode == 0xC2) change = StatusChange::Rep;
    if (model == PROCESSOR_65816 && opcode == 0xE2) change = StatusChange::Sep;
    if (insn.valid() == valid && insn.size == size && insn.size_rule == rule &&
        insn.status_change == change && (std::string_view(insn.mnemonic) != "???") == valid) {
        return true;
    }
    std::fprintf(stderr, "model %d opcode $%02X: expected %c, got %s size %u rule %d change %d\n",
                 int(model), opcode, expected, insn.mnemonic, unsigned(insn.size),
                 int(insn.size_rule), int(insn.status_change));
    return false;
}
} // namespace

int main() {
    bool ok = true;
    for (unsigned op = 0; op < 256; ++op) {
        const auto &row = rows[op >> 4];
        ok &= check(PROCESSOR_6502, op, row.nmos[op & 15]);
        ok &= check(PROCESSOR_65C02, op, row.cmos[op & 15]);
        ok &= check(PROCESSOR_65816, op, row.gs[op & 15]);
    }
    for (auto model : {PROCESSOR_6502, PROCESSOR_65C02, PROCESSOR_65816}) {
        const auto &isa = mos65xx::InstructionSet::get(model);
        if (isa.lookup(OP_ORA_IND_X).mode != mos65xx::INDEX_INDIR ||
            isa.lookup(OP_ORA_IND_Y).mode != mos65xx::INDIR_INDEX) {
            std::fprintf(stderr, "model %d: wrong ORA indexed indirect modes\n", int(model));
            ok = false;
        }
    }
    const auto &jsl = mos65xx::InstructionSet::get(PROCESSOR_65816).lookup(0x22);
    if (std::string_view(jsl.mnemonic) != "JSL" || jsl.mode != mos65xx::ABSL) {
        std::fprintf(stderr, "expected $22 to be JSL absolute long on 65816\n");
        ok = false;
    }
    return ok ? 0 : 1;
}
