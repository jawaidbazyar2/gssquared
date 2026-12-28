#pragma once

#include <cstdint>

namespace m740 {

// M50740/1 instruction encodings per https://llx.com/Neil/a2/adb.html
enum Mode {
    Implied, Acc, Immediate, Zp, ZpX, ZpY, Abs, AbsX, AbsY, IndX, IndY,
    IndAbs, IndZp, Special, Relative, BitA, BitZp, BranchA, BranchZp, LoadMem, Unknown
};

enum class Op {
    ADC, AND, ASL, BBC, BBS, BCC, BCS, BEQ, BIT, BMI, BNE, BPL,
    BRA, BRK, BVC, BVS, CLB, CLC, CLD, CLI, CLT, CLV, CMP, COM,
    CPX, CPY, DEC, DEX, DEY, EOR, FST, INC, INX, INY, JMP, JSR,
    LDA, LDM, LDX, LDY, LSR, NOP, ORA, PHA, PHP, PLA, PLP, ROL,
    ROR, RRF, RTI, RTS, SBC, SEB, SEC, SED, SEI, SET, SLW, STA,
    STP, STX, STY, TAX, TAY, TST, TSX, TXA, TXS, TYA, Invalid
};

struct Opcode {
    Op operation;
    uint8_t cycles;
    Mode mode = Implied;

    constexpr int size() const {
        switch (mode) {
            case Implied: case Acc: case BitA: case Unknown: return 1;
            case Abs: case AbsX: case AbsY: case IndAbs: case BranchZp: case LoadMem: return 3;
            default: return 2;
        }
    }
};

// Branches add two cycles when taken, including BRA. T-mode costs are additional.
inline constexpr Opcode opcodes[256] = {
    // 0x
    {Op::BRK, 7}, {Op::ORA, 6, IndX}, {Op::JSR, 7, IndZp}, {Op::BBS, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::ORA, 3, Zp}, {Op::ASL, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::PHP, 3}, {Op::ORA, 2, Immediate}, {Op::ASL, 2, Acc}, {Op::SEB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::ORA, 4, Abs}, {Op::ASL, 6, Abs}, {Op::SEB, 5, BitZp},
    // 1x
    {Op::BPL, 2, Relative}, {Op::ORA, 6, IndY}, {Op::CLT, 2}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::ORA, 4, ZpX}, {Op::ASL, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::CLC, 2}, {Op::ORA, 5, AbsY}, {Op::DEC, 2, Acc}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::ORA, 5, AbsX}, {Op::ASL, 7, AbsX}, {Op::CLB, 5, BitZp},
    // 2x
    {Op::JSR, 6, Abs}, {Op::AND, 6, IndX}, {Op::JSR, 5, Special}, {Op::BBS, 4, BranchA},
    {Op::BIT, 3, Zp}, {Op::AND, 3, Zp}, {Op::ROL, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::PLP, 4}, {Op::AND, 2, Immediate}, {Op::ROL, 2, Acc}, {Op::SEB, 2, BitA},
    {Op::BIT, 4, Abs}, {Op::AND, 4, Abs}, {Op::ROL, 6, Abs}, {Op::SEB, 5, BitZp},
    // 3x
    {Op::BMI, 2, Relative}, {Op::AND, 6, IndY}, {Op::SET, 2}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::AND, 4, ZpX}, {Op::ROL, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::SEC, 2}, {Op::AND, 5, AbsY}, {Op::INC, 2, Acc}, {Op::CLB, 2, BitA},
    {Op::LDM, 4, LoadMem}, {Op::AND, 5, AbsX}, {Op::ROL, 7, AbsX}, {Op::CLB, 5, BitZp},
    // 4x
    {Op::RTI, 6}, {Op::EOR, 6, IndX}, {Op::STP, 2}, {Op::BBS, 4, BranchA},
    {Op::COM, 5, Zp}, {Op::EOR, 3, Zp}, {Op::LSR, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::PHA, 3}, {Op::EOR, 2, Immediate}, {Op::LSR, 2, Acc}, {Op::SEB, 2, BitA},
    {Op::JMP, 3, Abs}, {Op::EOR, 4, Abs}, {Op::LSR, 6, Abs}, {Op::SEB, 5, BitZp},
    // 5x
    {Op::BVC, 2, Relative}, {Op::EOR, 6, IndY}, {Op::Invalid, 0, Unknown}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::EOR, 4, ZpX}, {Op::LSR, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::CLI, 2}, {Op::EOR, 5, AbsY}, {Op::Invalid, 0, Unknown}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::EOR, 5, AbsX}, {Op::LSR, 7, AbsX}, {Op::CLB, 5, BitZp},
    // 6x
    {Op::RTS, 6}, {Op::ADC, 6, IndX}, {Op::Invalid, 0, Unknown}, {Op::BBS, 4, BranchA},
    {Op::TST, 3, Zp}, {Op::ADC, 3, Zp}, {Op::ROR, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::PLA, 4}, {Op::ADC, 2, Immediate}, {Op::ROR, 2, Acc}, {Op::SEB, 2, BitA},
    {Op::JMP, 5, IndAbs}, {Op::ADC, 4, Abs}, {Op::ROR, 6, Abs}, {Op::SEB, 5, BitZp},
    // 7x
    {Op::BVS, 2, Relative}, {Op::ADC, 6, IndY}, {Op::Invalid, 0, Unknown}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::ADC, 4, ZpX}, {Op::ROR, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::SEI, 2}, {Op::ADC, 5, AbsY}, {Op::Invalid, 0, Unknown}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::ADC, 5, AbsX}, {Op::ROR, 7, AbsX}, {Op::CLB, 5, BitZp},
    // 8x
    {Op::BRA, 2, Relative}, {Op::STA, 7, IndX}, {Op::RRF, 8, Zp}, {Op::BBS, 4, BranchA},
    {Op::STY, 4, Zp}, {Op::STA, 4, Zp}, {Op::STX, 4, Zp}, {Op::BBS, 5, BranchZp},
    {Op::DEY, 2}, {Op::Invalid, 0, Unknown}, {Op::TXA, 2}, {Op::SEB, 2, BitA},
    {Op::STY, 5, Abs}, {Op::STA, 5, Abs}, {Op::STX, 5, Abs}, {Op::SEB, 5, BitZp},
    // 9x
    {Op::BCC, 2, Relative}, {Op::STA, 7, IndY}, {Op::Invalid, 0, Unknown}, {Op::BBC, 4, BranchA},
    {Op::STY, 5, ZpX}, {Op::STA, 5, ZpX}, {Op::STX, 5, ZpY}, {Op::BBC, 5, BranchZp},
    {Op::TYA, 2}, {Op::STA, 6, AbsY}, {Op::TXS, 2}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::STA, 6, AbsX}, {Op::Invalid, 0, Unknown}, {Op::CLB, 5, BitZp},
    // Ax
    {Op::LDY, 2, Immediate}, {Op::LDA, 6, IndX}, {Op::LDX, 2, Immediate}, {Op::BBS, 4, BranchA},
    {Op::LDY, 3, Zp}, {Op::LDA, 3, Zp}, {Op::LDX, 3, Zp}, {Op::BBS, 5, BranchZp},
    {Op::TAY, 2}, {Op::LDA, 2, Immediate}, {Op::TAX, 2}, {Op::SEB, 2, BitA},
    {Op::LDY, 4, Abs}, {Op::LDA, 4, Abs}, {Op::LDX, 4, Abs}, {Op::SEB, 5, BitZp},
    // Bx
    {Op::BCS, 2, Relative}, {Op::LDA, 6, IndY}, {Op::JMP, 4, IndZp}, {Op::BBC, 4, BranchA},
    {Op::LDY, 4, ZpX}, {Op::LDA, 4, ZpX}, {Op::LDX, 4, ZpY}, {Op::BBC, 5, BranchZp},
    {Op::CLV, 2}, {Op::LDA, 5, AbsY}, {Op::TSX, 2}, {Op::CLB, 2, BitA},
    {Op::LDY, 5, AbsX}, {Op::LDA, 5, AbsX}, {Op::LDX, 5, AbsY}, {Op::CLB, 5, BitZp},
    // Cx
    {Op::CPY, 2, Immediate}, {Op::CMP, 6, IndX}, {Op::SLW, 2}, {Op::BBS, 4, BranchA},
    {Op::CPY, 3, Zp}, {Op::CMP, 3, Zp}, {Op::DEC, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::INY, 2}, {Op::CMP, 2, Immediate}, {Op::DEX, 2}, {Op::SEB, 2, BitA},
    {Op::CPY, 4, Abs}, {Op::CMP, 4, Abs}, {Op::DEC, 6, Abs}, {Op::SEB, 5, BitZp},
    // Dx
    {Op::BNE, 2, Relative}, {Op::CMP, 6, IndY}, {Op::Invalid, 0, Unknown}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::CMP, 4, ZpX}, {Op::DEC, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::CLD, 2}, {Op::CMP, 5, AbsY}, {Op::Invalid, 0, Unknown}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::CMP, 5, AbsX}, {Op::DEC, 7, AbsX}, {Op::CLB, 5, BitZp},
    // Ex
    {Op::CPX, 2, Immediate}, {Op::SBC, 6, IndX}, {Op::FST, 2}, {Op::BBS, 4, BranchA},
    {Op::CPX, 3, Zp}, {Op::SBC, 3, Zp}, {Op::INC, 5, Zp}, {Op::BBS, 5, BranchZp},
    {Op::INX, 2}, {Op::SBC, 2, Immediate}, {Op::NOP, 2}, {Op::SEB, 2, BitA},
    {Op::CPX, 4, Abs}, {Op::SBC, 4, Abs}, {Op::INC, 6, Abs}, {Op::SEB, 5, BitZp},
    // Fx
    {Op::BEQ, 2, Relative}, {Op::SBC, 6, IndY}, {Op::Invalid, 0, Unknown}, {Op::BBC, 4, BranchA},
    {Op::Invalid, 0, Unknown}, {Op::SBC, 4, ZpX}, {Op::INC, 6, ZpX}, {Op::BBC, 5, BranchZp},
    {Op::SED, 2}, {Op::SBC, 5, AbsY}, {Op::Invalid, 0, Unknown}, {Op::CLB, 2, BitA},
    {Op::Invalid, 0, Unknown}, {Op::SBC, 5, AbsX}, {Op::INC, 7, AbsX}, {Op::CLB, 5, BitZp},

};

} // namespace m740
