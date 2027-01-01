#include "cpus/m740/InstructionSet.hpp"

namespace m740 {
namespace {

constexpr const char *mnemonics[] = {
    "ADC", "AND", "ASL", "BBC", "BBS", "BCC", "BCS", "BEQ", "BIT", "BMI",
    "BNE", "BPL", "BRA", "BRK", "BVC", "BVS", "CLB", "CLC", "CLD", "CLI",
    "CLT", "CLV", "CMP", "COM", "CPX", "CPY", "DEC", "DEX", "DEY", "EOR",
    "FST", "INC", "INX", "INY", "JMP", "JSR", "LDA", "LDM", "LDX", "LDY",
    "LSR", "NOP", "ORA", "PHA", "PHP", "PLA", "PLP", "ROL", "ROR", "RRF",
    "RTI", "RTS", "SBC", "SEB", "SEC", "SED", "SEI", "SET", "SLW", "STA",
    "STP", "STX", "STY", "TAX", "TAY", "TST", "TSX", "TXA", "TXS", "TYA", "???"
};

static_assert(sizeof(mnemonics) / sizeof(*mnemonics) == unsigned(Op::Invalid) + 1);

FlowType flow_type(const Opcode &op) {
    switch (op.operation) {
        case Op::BRK: return FlowType::Interrupt;
        case Op::RTI: case Op::RTS: return FlowType::Return;
        case Op::JSR: return FlowType::Call;
        case Op::BRA: case Op::JMP: return FlowType::Branch;
        case Op::STP: return FlowType::Halt;
        default:
            if (op.mode == Relative || op.mode == BranchA || op.mode == BranchZp)
                return FlowType::ConditionalBranch;
            return FlowType::Sequential;
    }
}

} // namespace

Instruction InstructionSet::lookup(uint8_t code) {
    const auto &op = opcodes[code];
    return {mnemonics[static_cast<unsigned>(op.operation)], op.mode,
            static_cast<uint8_t>(op.size()), flow_type(op)};
}

} // namespace m740
