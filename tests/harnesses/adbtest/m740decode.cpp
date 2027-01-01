#include "cpus/m740/M740Disassembler.hpp"

#include <cstdio>
#include <initializer_list>
#include <string_view>

namespace {

int failures = 0;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "line %d: %s\n", __LINE__, #expr); ++failures; \
} } while (false)

const m740::Disassembler decoder;

void check_bounds() {
    for (unsigned code = 0; code < 256; ++code) {
        const uint8_t bytes[] = {uint8_t(code), 0x12, 0x34, 0x56};
        const auto &op = m740::opcodes[code];
        const unsigned size = op.size();
        CHECK(decoder.instruction_size(code) == size);
        for (unsigned n = 0; n <= sizeof(bytes); ++n) {
            const auto ins = decoder.decode(0xFFFF, n ? bytes : nullptr, n);
            const auto status = n < size ? DecodeStatus::Incomplete :
                op.operation == m740::Op::Invalid ? DecodeStatus::Unsupported : DecodeStatus::Complete;
            CHECK(ins.status == status);
            CHECK(ins.size == (n < size ? n : size));
            CHECK(ins.address == 0xFFFF && ins.next_address == uint16_t(0xFFFF + ins.size));
            for (unsigned i = 0; i < ins.bytes.size(); ++i)
                CHECK(ins.bytes[i] == (i < ins.size ? bytes[i] : 0));
            if (status != DecodeStatus::Complete) {
                CHECK(ins.operands.empty() && !ins.control_target && !ins.data_reference);
                CHECK(!ins.falls_through());
            }
        }
    }
}

DecodedInstruction decode(std::initializer_list<uint8_t> bytes, uint16_t pc = 0x1400) {
    return decoder.decode(pc, bytes.begin(), bytes.size());
}

void check_flow() {
    const auto bbs = decode({0xE7, 0x00, 0xFE}, 0xFFFF);
    CHECK(std::string_view(bbs.mnemonic) == "BBS" && bbs.operands == "7,$00,$0000");
    CHECK(bbs.flow == FlowType::ConditionalBranch && bbs.falls_through());
    CHECK(bbs.control_target == 0 && bbs.data_reference == 0 && bbs.next_address == 2);
    const auto bbc = decode({0x17, 0x47, 0x80});
    CHECK(bbc.operands == "0,$47,$1383" && bbc.data_reference == 0x47 && bbc.control_target == 0x1383);
    const auto acc = decode({0x03, 0x7F});
    CHECK(acc.operands == "0,A,$1481" && !acc.data_reference && acc.control_target == 0x1481);

    const auto special = decode({0x22, 0x3A});
    CHECK(special.flow == FlowType::Call && special.falls_through());
    CHECK(special.operands == "\\1F3A" && special.control_target == 0x1F3A);
    const auto call = decode({0x02, 0x40});
    CHECK(call.flow == FlowType::Call && !call.control_target && call.data_reference == 0x40);
    const auto jump = decode({0x6C, 0x34, 0x12});
    CHECK(jump.flow == FlowType::Branch && !jump.control_target && jump.data_reference == 0x1234);
    CHECK(!jump.falls_through());
    CHECK(decode({0x4C, 0x34, 0x12}).control_target == 0x1234);
    CHECK(decode({0x80, 0xFE}).control_target == 0x1400);
    CHECK(!decode({0x80, 0xFE}).falls_through());
    CHECK(decode({0x00}).flow == FlowType::Interrupt);
    CHECK(decode({0x42}).flow == FlowType::Halt);
    CHECK(decode({0x40}).flow == FlowType::Return && decode({0x60}).flow == FlowType::Return);
    const auto ldm = decode({0x3C, 0x42, 0x47});
    CHECK(ldm.operands == "#$42,$47" && ldm.data_reference == 0x47 && !ldm.control_target);
}

} // namespace

int main() {
    check_bounds();
    check_flow();
    return failures ? 1 : 0;
}
