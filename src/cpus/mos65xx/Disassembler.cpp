#include "cpus/mos65xx/Disassembler.hpp"

#include <algorithm>
#include <cstdio>

namespace mos65xx {

uint8_t Disassembler::instruction_size(uint8_t opcode, DecodeContext context) const {
    const auto &insn = isa_.lookup(opcode);
    if (!context.emulation) {
        if (insn.size_rule == SizeRule::Accumulator && !context.m_8bit) return 3;
        if (insn.size_rule == SizeRule::Index && !context.x_8bit) return 3;
    }
    return insn.size;
}

uint32_t Disassembler::advance(uint32_t pc, int offset) const {
    const auto bank = banked_ ? pc & 0xFF0000u : 0;
    return bank | ((pc + offset) & 0xFFFFu);
}

DecodedInstruction Disassembler::decode(uint32_t pc, const uint8_t *bytes, std::size_t available,
                                         DecodeContext context) const {
    DecodedInstruction out;
    out.address = out.next_address = advance(pc, 0);
    if (!available) return out;

    const uint8_t size = instruction_size(bytes[0], context);
    out.size = std::min<std::size_t>(size, available);
    std::copy_n(bytes, out.size, out.bytes.begin());
    out.next_address = advance(pc, out.size);
    if (out.size < size) return out;
    const auto &insn = isa_.lookup(bytes[0]);
    if (!insn.valid()) {
        out.status = DecodeStatus::Unsupported;
        return out;
    }

    out.status = DecodeStatus::Complete;
    out.mnemonic = insn.mnemonic;
    out.flow = insn.flow;
    const unsigned operand = out.bytes[1] | (out.bytes[2] << 8) | (out.bytes[3] << 16);
    char text[24];
    switch (insn.mode) {
        case REL:
        case REL_L: {
            const int offset = insn.mode == REL ? static_cast<int8_t>(operand)
                                                : static_cast<int16_t>(operand);
            const auto address = advance(out.next_address, offset);
            if (out.flow == FlowType::Sequential) out.data_reference = address;  // PER
            else out.control_target = address;
            std::snprintf(text, sizeof(text), "$%04X", address & 0xFFFFu);
            break;
        }
        case MOVE:
            // Memory holds destination, source. Assembly uses source, destination.
            std::snprintf(text, sizeof(text), insn.operand_format, unsigned(out.bytes[2]),
                          unsigned(out.bytes[1]));
            break;
        case IMM:
            std::snprintf(text, sizeof(text), size == 3 ? "#$%04X" : "#$%02X", operand);
            break;
        case ACC:
        case IMP:
            out.operands = insn.operand_format;
            return out;
        default:
            if (out.flow == FlowType::Call || out.flow == FlowType::Branch) {
                if (insn.mode == ABS) out.control_target = (out.address & 0xFF0000u) | operand;
                if (insn.mode == ABSL) out.control_target = operand;
            }
            std::snprintf(text, sizeof(text), insn.operand_format, operand);
            break;
    }
    out.operands = text;
    return out;
}

} // namespace mos65xx
