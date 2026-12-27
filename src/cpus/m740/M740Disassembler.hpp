#pragma once

#include "M740Opcodes.hpp"
#include <cstdio>
#include <string>

namespace m740 {

inline constexpr const char *mnemonics[] = {
    "ADC", "AND", "ASL", "BBC", "BBS", "BCC", "BCS", "BEQ", "BIT", "BMI",
    "BNE", "BPL", "BRA", "BRK", "BVC", "BVS", "CLB", "CLC", "CLD", "CLI",
    "CLT", "CLV", "CMP", "COM", "CPX", "CPY", "DEC", "DEX", "DEY", "EOR",
    "FST", "INC", "INX", "INY", "JMP", "JSR", "LDA", "LDM", "LDX", "LDY",
    "LSR", "NOP", "ORA", "PHA", "PHP", "PLA", "PLP", "ROL", "ROR", "RRF",
    "RTI", "RTS", "SBC", "SEB", "SEC", "SED", "SEI", "SET", "SLW", "STA",
    "STP", "STX", "STY", "TAX", "TAY", "TST", "TSX", "TXA", "TXS", "TYA", "???"
};

struct Instruction {
    Opcode opcode;
    std::string text;
    int target = -1; // Static branch or call destination, if known.
    int reg = -1;    // Direct zero-page operand, if any.
};

// Caller supplies the next two bytes, ignoring unused operands.
inline Instruction decode(uint16_t pc, uint8_t code, uint8_t lo, uint8_t hi) {
    const Opcode op = opcodes[code];
    Instruction result{op, mnemonics[static_cast<unsigned>(op.operation)]};
    const int bit = code >> 5;
    const int word = lo | (hi << 8);
    char arg[32] = {};
    switch (op.mode) {
        case Unknown: return result;
        case Implied: break;
        case Acc: std::snprintf(arg, sizeof arg, " A"); break;
        case Immediate: std::snprintf(arg, sizeof arg, " #$%02X", lo); break;
        case Zp: result.reg = lo; std::snprintf(arg, sizeof arg, " $%02X", lo); break;
        case ZpX: std::snprintf(arg, sizeof arg, " $%02X,X", lo); break;
        case ZpY: std::snprintf(arg, sizeof arg, " $%02X,Y", lo); break;
        case Abs:
            if (code == 0x20 || code == 0x4C) result.target = word;
            std::snprintf(arg, sizeof arg, " $%04X", word);
            break;
        case AbsX: std::snprintf(arg, sizeof arg, " $%04X,X", word); break;
        case AbsY: std::snprintf(arg, sizeof arg, " $%04X,Y", word); break;
        case IndX: std::snprintf(arg, sizeof arg, " ($%02X,X)", lo); break;
        case IndY: std::snprintf(arg, sizeof arg, " ($%02X),Y", lo); break;
        case IndAbs: std::snprintf(arg, sizeof arg, " ($%04X)", word); break;
        case IndZp: std::snprintf(arg, sizeof arg, " ($%02X)", lo); break;
        case Special:
            result.target = 0x1F00 | lo;
            std::snprintf(arg, sizeof arg, " \\1F%02X", lo);
            break;
        case Relative: case BranchA: case BranchZp: {
            int offset = op.mode == BranchZp ? hi : lo;
            if (offset >= 128) offset -= 256;
            result.target = uint16_t(pc + op.size() + offset);
            if (op.mode == BranchZp) {
                result.reg = lo;
                std::snprintf(arg, sizeof arg, " %d,$%02X,$%04X", bit, lo, result.target);
            } else if (op.mode == BranchA)
                std::snprintf(arg, sizeof arg, " %d,A,$%04X", bit, result.target);
            else
                std::snprintf(arg, sizeof arg, " $%04X", result.target);
            break;
        }
        case BitA: std::snprintf(arg, sizeof arg, " %d,A", bit); break;
        case BitZp:
            result.reg = lo;
            std::snprintf(arg, sizeof arg, " %d,$%02X", bit, lo);
            break;
        case LoadMem:
            result.reg = hi;
            std::snprintf(arg, sizeof arg, " #$%02X,$%02X", lo, hi);
            break;
    }
    result.text += arg;
    return result;
}

} // namespace m740
