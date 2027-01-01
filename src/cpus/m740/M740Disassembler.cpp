#include "cpus/m740/M740Disassembler.hpp"

#include <algorithm>
#include <cstdio>

namespace m740 {

DecodedInstruction Disassembler::decode(uint32_t pc, const uint8_t *bytes, std::size_t available) const {
    DecodedInstruction out;
    out.address = out.next_address = static_cast<uint16_t>(pc);
    if (!available) return out;

    const auto insn = InstructionSet::lookup(bytes[0]);
    out.size = std::min<std::size_t>(insn.size, available);
    std::copy_n(bytes, out.size, out.bytes.begin());
    out.next_address = static_cast<uint16_t>(pc + out.size);
    if (out.size < insn.size) return out;
    if (!insn.valid()) {
        out.status = DecodeStatus::Unsupported;
        return out;
    }

    out.status = DecodeStatus::Complete;
    out.mnemonic = insn.mnemonic;
    out.flow = insn.flow;
    const unsigned bit = out.bytes[0] >> 5;
    const unsigned lo = out.bytes[1], hi = out.bytes[2];
    const unsigned word = lo | (hi << 8);
    char arg[32] = {};
    switch (insn.mode) {
        case Unknown: case Implied: break;
        case Acc: out.operands = "A"; return out;
        case Immediate: std::snprintf(arg, sizeof arg, "#$%02X", lo); break;
        case Zp: case ZpX: case ZpY:
            out.data_reference = lo;
            std::snprintf(arg, sizeof arg, "$%02X%s", lo,
                          insn.mode == Zp ? "" : insn.mode == ZpX ? ",X" : ",Y");
            break;
        case Abs: case AbsX: case AbsY:
            if (out.flow == FlowType::Call || out.flow == FlowType::Branch) out.control_target = word;
            else out.data_reference = word;
            std::snprintf(arg, sizeof arg, "$%04X%s", word,
                          insn.mode == Abs ? "" : insn.mode == AbsX ? ",X" : ",Y");
            break;
        case IndX: case IndY: case IndZp:
            out.data_reference = lo;
            std::snprintf(arg, sizeof arg, insn.mode == IndX ? "($%02X,X)" :
                          insn.mode == IndY ? "($%02X),Y" : "($%02X)", lo);
            break;
        case IndAbs:
            out.data_reference = word;
            std::snprintf(arg, sizeof arg, "($%04X)", word);
            break;
        case Special:
            out.control_target = 0x1F00 | lo;
            std::snprintf(arg, sizeof arg, "\\1F%02X", lo);
            break;
        case Relative: case BranchA: case BranchZp: {
            const int offset = static_cast<int8_t>(insn.mode == BranchZp ? hi : lo);
            const unsigned target = static_cast<uint16_t>(out.next_address + offset);
            out.control_target = target;
            if (insn.mode == BranchZp) {
                out.data_reference = lo;
                std::snprintf(arg, sizeof arg, "%u,$%02X,$%04X", bit, lo, target);
            } else if (insn.mode == BranchA) {
                std::snprintf(arg, sizeof arg, "%u,A,$%04X", bit, target);
            } else {
                std::snprintf(arg, sizeof arg, "$%04X", target);
            }
            break;
        }
        case BitA: std::snprintf(arg, sizeof arg, "%u,A", bit); break;
        case BitZp:
            out.data_reference = lo;
            std::snprintf(arg, sizeof arg, "%u,$%02X", bit, lo);
            break;
        case LoadMem:
            out.data_reference = hi;
            std::snprintf(arg, sizeof arg, "#$%02X,$%02X", lo, hi);
            break;
    }
    out.operands = arg;
    return out;
}

} // namespace m740
