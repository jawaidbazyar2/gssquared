#include <cstdio>
#include <initializer_list>
#include <string_view>

#include "cpus/mos65xx/Disassembler.hpp"

namespace {
using namespace mos65xx;

int failures = 0;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++failures; \
} } while (false)

void check_widths() {
    const Disassembler gs(PROCESSOR_65816);
    const uint8_t lda[] = {0xA9, 0x34, 0x12};
    const uint8_t ldx[] = {0xA2, 0x78, 0x56};
    for (bool e : {false, true}) {
        for (bool m : {false, true}) {
            for (bool x : {false, true}) {
                const DecodeContext flags{e, m, x};
                const auto a = gs.decode(0x12FFFF, lda, sizeof(lda), flags);
                const auto b = gs.decode(0x12FFFF, ldx, sizeof(ldx), flags);
                CHECK(a.operands == (e || m ? "#$34" : "#$1234"));
                CHECK(b.operands == (e || x ? "#$78" : "#$5678"));
                CHECK(a.next_address == (e || m ? 0x120001u : 0x120002u));
                CHECK(b.next_address == (e || x ? 0x120001u : 0x120002u));
                CHECK(gs.instruction_size(0xC2, flags) == 2);
                CHECK(gs.instruction_size(0xE2, flags) == 2);
            }
        }
    }
    for (auto model : {PROCESSOR_6502, PROCESSOR_65C02}) {
        const Disassembler cpu(model);
        const auto d = cpu.decode(0xFFFF, lda, sizeof(lda), {false, false, false});
        CHECK(d.next_address == 1 && d.operands == "#$34");
    }
}

void check_bounds() {
    for (auto model : {PROCESSOR_6502, PROCESSOR_65C02, PROCESSOR_65816}) {
        const Disassembler cpu(model);
        CHECK(cpu.decode(0, nullptr, 0).status == DecodeStatus::Incomplete);
        for (unsigned op = 0; op < 256; ++op) {
            const uint8_t bytes[] = {uint8_t(op), 0x12, 0x34, 0x56};
            const auto &insn = InstructionSet::get(model).lookup(op);
            for (unsigned count = 0; count <= sizeof(bytes); ++count) {
                const auto d = cpu.decode(0x4000, bytes, count);
                const auto expected = count < insn.size ? DecodeStatus::Incomplete :
                    insn.valid() ? DecodeStatus::Complete : DecodeStatus::Unsupported;
                CHECK(d.status == expected);
                CHECK(d.size == (count < insn.size ? count : insn.size));
                CHECK(d.address == 0x4000 && d.next_address == 0x4000u + d.size);
                for (unsigned i = 0; i < d.bytes.size(); ++i) {
                    CHECK(d.bytes[i] == (i < d.size ? bytes[i] : 0));
                }
                if (expected != DecodeStatus::Complete) {
                    CHECK(!d.control_target() && d.operands.empty());
                }
            }
        }
    }
}

void check_syntax_and_flow() {
    const Disassembler cpu(PROCESSOR_65816);
    const auto decode = [&](std::initializer_list<uint8_t> bytes, uint32_t pc = 0x341000) {
        return cpu.decode(pc, bytes.begin(), bytes.size());
    };
    const auto bne = decode({0xD0, 0xFC}, 0x340000);
    CHECK(bne.flow == FlowType::ConditionalBranch && bne.control_target() == 0x34FFFE);
    CHECK(bne.operands == "$FFFE" && bne.next_address == 0x340002);
    const auto brl = decode({0x82, 0xFE, 0xFF}, 0x34FFFF);
    CHECK(brl.flow == FlowType::Branch && brl.control_target() == 0x340000);
    CHECK(decode({0x80, 0x02}, 0x34FFFD).control_target() == 0x340001);
    const auto per = decode({0x62, 0xFC, 0xFF});
    CHECK(per.flow == FlowType::Sequential && per.operands == "$0FFF" && !per.control_target());
    CHECK(per.referenced_address == 0x340FFF);
    CHECK(decode({0x20, 0x34, 0x12}).control_target() == 0x341234);
    const auto jsl = decode({0x22, 0x56, 0x34, 0x12});
    CHECK(jsl.control_target() == 0x123456 && jsl.flow == FlowType::Call && jsl.operands == "$123456");
    const auto indirect = decode({0xFC, 0x34, 0x12});
    CHECK(!indirect.control_target() && indirect.flow == FlowType::Call && indirect.operands == "($1234,X)");
    CHECK(!decode({0x6C, 0x34, 0x12}).control_target());
    CHECK(decode({0x60}).flow == FlowType::Return);
    CHECK(decode({0x00, 0x42}).flow == FlowType::Interrupt);
    CHECK(decode({0xCB}).flow == FlowType::Wait);
    CHECK(decode({0xDB}).flow == FlowType::Halt);
    CHECK(decode({0x54, 0x34, 0x12}).operands == "$12,$34");
    CHECK(decode({0x11, 0x34}).operands == "($34),Y");
    CHECK(decode({0xB3, 0x12}).operands == "($12,S),Y");
    CHECK(decode({0xBF, 0x01, 0x02, 0x03}).operands == "$030201,X");
    CHECK(decode({0x0A}).operands == "A");
    CHECK(std::string_view(decode({0xEA}).mnemonic) == "NOP");
}
} // namespace

int main() {
    check_widths();
    check_bounds();
    check_syntax_and_flow();
    return failures ? 1 : 0;
}
