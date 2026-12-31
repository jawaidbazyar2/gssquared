/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "cpus/mos65xx/InstructionSet.hpp"

#include <cassert>
#include <iterator>

namespace mos65xx {
namespace {

struct ModeInfo {
    const char *format;
    uint8_t size;
};

constexpr ModeInfo modes[] = {
    { "???",         1 },  // unknown
    { "A",           1 },  // ACC
    { "$%04X",       3 },  // ABS
    { "$%04X,X",     3 },  // ABS_X
    { "$%04X,Y",     3 },  // ABS_Y
    { "#$%02X",      2 },  // IMM
    { "",            1 },  // IMP
    { "($%04X)",     3 },  // INDIR
    { "($%02X,X)",   2 },  // INDEX_INDIR
    { "($%02X),Y",   2 },  // INDIR_INDEX
    { "$%02X",       2 },  // REL
    { "$%02X",       2 },  // ZP
    { "$%02X,X",     2 },  // ZP_X
    { "$%02X,Y",     2 },  // ZP_Y
    { "($%04X,X)",   3 },  // ABS_IND_X
    { "($%02X)",     2 },  // ZP_IND
    { "$%06X",       4 },  // ABSL
    { "$%06X,X",     4 },  // ABSL_X
    { "[%02X]",      2 },  // IND_LONG
    { "[%02X],Y",    2 },  // IND_Y_LONG
    { "$%02X,S",     2 },  // REL_S
    { "($%02X,S),Y", 2 },  // REL_S_Y
    { "$%04X",       3 },  // REL_L
    { "[$%04X]",     3 },  // ABS_IND_LONG
    { "$%04X",       3 },  // IMM_S
    { "$%02X,$%02X", 3 },  // MOVE
    { "$%02X",       2 },  // IMM_INT
};

static_assert(std::size(modes) == IMM_INT + 1);

struct Definition {
    const char *mnemonic;
    AddressMode mode;
    processor_type introduced;
    FlowType flow = FlowType::Sequential;
    SizeRule size_rule = SizeRule::Fixed;
    StatusChange status_change = StatusChange::None;
};

// One row per byte. Expand the shared definitions into model-specific tables
// at compile time so the debugger never has to filter another CPU's entries.
constexpr Definition definitions[] = {
    /* 00 */ {"BRK", IMM_INT, PROCESSOR_6502, FlowType::Interrupt},
    /* 01 */ {"ORA", INDEX_INDIR, PROCESSOR_6502},
    /* 02 */ {"COP", IMM_INT, PROCESSOR_65816, FlowType::Interrupt},
    /* 03 */ {"ORA", REL_S, PROCESSOR_65816},
    /* 04 */ {"TSB", ZP, PROCESSOR_65C02},
    /* 05 */ {"ORA", ZP, PROCESSOR_6502},
    /* 06 */ {"ASL", ZP, PROCESSOR_6502},
    /* 07 */ {"ORA", IND_LONG, PROCESSOR_65816},
    /* 08 */ {"PHP", IMP, PROCESSOR_6502},
    /* 09 */ {"ORA", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* 0A */ {"ASL", ACC, PROCESSOR_6502},
    /* 0B */ {"PHD", IMP, PROCESSOR_65816},
    /* 0C */ {"TSB", ABS, PROCESSOR_65C02},
    /* 0D */ {"ORA", ABS, PROCESSOR_6502},
    /* 0E */ {"ASL", ABS, PROCESSOR_6502},
    /* 0F */ {"ORA", ABSL, PROCESSOR_65816},

    /* 10 */ {"BPL", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* 11 */ {"ORA", INDIR_INDEX, PROCESSOR_6502},
    /* 12 */ {"ORA", ZP_IND, PROCESSOR_65C02},
    /* 13 */ {"ORA", REL_S_Y, PROCESSOR_65816},
    /* 14 */ {"TRB", ZP, PROCESSOR_65C02},
    /* 15 */ {"ORA", ZP_X, PROCESSOR_6502},
    /* 16 */ {"ASL", ZP_X, PROCESSOR_6502},
    /* 17 */ {"ORA", IND_Y_LONG, PROCESSOR_65816},
    /* 18 */ {"CLC", IMP, PROCESSOR_6502},
    /* 19 */ {"ORA", ABS_Y, PROCESSOR_6502},
    /* 1A */ {"INA", IMP, PROCESSOR_65C02},
    /* 1B */ {"TCS", IMP, PROCESSOR_65816},
    /* 1C */ {"TRB", ABS, PROCESSOR_65C02},
    /* 1D */ {"ORA", ABS_X, PROCESSOR_6502},
    /* 1E */ {"ASL", ABS_X, PROCESSOR_6502},
    /* 1F */ {"ORA", ABSL_X, PROCESSOR_65816},

    /* 20 */ {"JSR", ABS, PROCESSOR_6502, FlowType::Call},
    /* 21 */ {"AND", INDEX_INDIR, PROCESSOR_6502},
    /* 22 */ {"JSL", ABSL, PROCESSOR_65816, FlowType::Call},
    /* 23 */ {"AND", REL_S, PROCESSOR_65816},
    /* 24 */ {"BIT", ZP, PROCESSOR_6502},
    /* 25 */ {"AND", ZP, PROCESSOR_6502},
    /* 26 */ {"ROL", ZP, PROCESSOR_6502},
    /* 27 */ {"AND", IND_LONG, PROCESSOR_65816},
    /* 28 */ {"PLP", IMP, PROCESSOR_6502},
    /* 29 */ {"AND", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* 2A */ {"ROL", ACC, PROCESSOR_6502},
    /* 2B */ {"PLD", IMP, PROCESSOR_65816},
    /* 2C */ {"BIT", ABS, PROCESSOR_6502},
    /* 2D */ {"AND", ABS, PROCESSOR_6502},
    /* 2E */ {"ROL", ABS, PROCESSOR_6502},
    /* 2F */ {"AND", ABSL, PROCESSOR_65816},

    /* 30 */ {"BMI", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* 31 */ {"AND", INDIR_INDEX, PROCESSOR_6502},
    /* 32 */ {"AND", ZP_IND, PROCESSOR_65C02},
    /* 33 */ {"AND", REL_S_Y, PROCESSOR_65816},
    /* 34 */ {"BIT", ZP_X, PROCESSOR_65C02},
    /* 35 */ {"AND", ZP_X, PROCESSOR_6502},
    /* 36 */ {"ROL", ZP_X, PROCESSOR_6502},
    /* 37 */ {"AND", IND_Y_LONG, PROCESSOR_65816},
    /* 38 */ {"SEC", IMP, PROCESSOR_6502},
    /* 39 */ {"AND", ABS_Y, PROCESSOR_6502},
    /* 3A */ {"DEA", IMP, PROCESSOR_65C02},
    /* 3B */ {"TSC", IMP, PROCESSOR_65816},
    /* 3C */ {"BIT", ABS_X, PROCESSOR_65C02},
    /* 3D */ {"AND", ABS_X, PROCESSOR_6502},
    /* 3E */ {"ROL", ABS_X, PROCESSOR_6502},
    /* 3F */ {"AND", ABSL_X, PROCESSOR_65816},

    /* 40 */ {"RTI", IMP, PROCESSOR_6502, FlowType::Return},
    /* 41 */ {"EOR", INDEX_INDIR, PROCESSOR_6502},
    /* 42 */ {"WDM", IMM_INT, PROCESSOR_65816},
    /* 43 */ {"EOR", REL_S, PROCESSOR_65816},
    /* 44 */ {"MVP", MOVE, PROCESSOR_65816},
    /* 45 */ {"EOR", ZP, PROCESSOR_6502},
    /* 46 */ {"LSR", ZP, PROCESSOR_6502},
    /* 47 */ {"EOR", IND_LONG, PROCESSOR_65816},
    /* 48 */ {"PHA", IMP, PROCESSOR_6502},
    /* 49 */ {"EOR", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* 4A */ {"LSR", ACC, PROCESSOR_6502},
    /* 4B */ {"PHK", IMP, PROCESSOR_65816},
    /* 4C */ {"JMP", ABS, PROCESSOR_6502, FlowType::Branch},
    /* 4D */ {"EOR", ABS, PROCESSOR_6502},
    /* 4E */ {"LSR", ABS, PROCESSOR_6502},
    /* 4F */ {"EOR", ABSL, PROCESSOR_65816},

    /* 50 */ {"BVC", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* 51 */ {"EOR", INDIR_INDEX, PROCESSOR_6502},
    /* 52 */ {"EOR", ZP_IND, PROCESSOR_65C02},
    /* 53 */ {"EOR", REL_S_Y, PROCESSOR_65816},
    /* 54 */ {"MVN", MOVE, PROCESSOR_65816},
    /* 55 */ {"EOR", ZP_X, PROCESSOR_6502},
    /* 56 */ {"LSR", ZP_X, PROCESSOR_6502},
    /* 57 */ {"EOR", IND_Y_LONG, PROCESSOR_65816},
    /* 58 */ {"CLI", IMP, PROCESSOR_6502},
    /* 59 */ {"EOR", ABS_Y, PROCESSOR_6502},
    /* 5A */ {"PHY", IMP, PROCESSOR_65C02},
    /* 5B */ {"TCD", IMP, PROCESSOR_65816},
    /* 5C */ {"JML", ABSL, PROCESSOR_65816, FlowType::Branch},
    /* 5D */ {"EOR", ABS_X, PROCESSOR_6502},
    /* 5E */ {"LSR", ABS_X, PROCESSOR_6502},
    /* 5F */ {"EOR", ABSL_X, PROCESSOR_65816},

    /* 60 */ {"RTS", IMP, PROCESSOR_6502, FlowType::Return},
    /* 61 */ {"ADC", INDEX_INDIR, PROCESSOR_6502},
    /* 62 */ {"PER", REL_L, PROCESSOR_65816},
    /* 63 */ {"ADC", REL_S, PROCESSOR_65816},
    /* 64 */ {"STZ", ZP, PROCESSOR_65C02},
    /* 65 */ {"ADC", ZP, PROCESSOR_6502},
    /* 66 */ {"ROR", ZP, PROCESSOR_6502},
    /* 67 */ {"ADC", IND_LONG, PROCESSOR_65816},
    /* 68 */ {"PLA", IMP, PROCESSOR_6502},
    /* 69 */ {"ADC", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* 6A */ {"ROR", ACC, PROCESSOR_6502},
    /* 6B */ {"RTL", IMP, PROCESSOR_65816, FlowType::Return},
    /* 6C */ {"JMP", INDIR, PROCESSOR_6502, FlowType::Branch},
    /* 6D */ {"ADC", ABS, PROCESSOR_6502},
    /* 6E */ {"ROR", ABS, PROCESSOR_6502},
    /* 6F */ {"ADC", ABSL, PROCESSOR_65816},

    /* 70 */ {"BVS", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* 71 */ {"ADC", INDIR_INDEX, PROCESSOR_6502},
    /* 72 */ {"ADC", ZP_IND, PROCESSOR_65C02},
    /* 73 */ {"ADC", REL_S_Y, PROCESSOR_65816},
    /* 74 */ {"STZ", ZP_X, PROCESSOR_65C02},
    /* 75 */ {"ADC", ZP_X, PROCESSOR_6502},
    /* 76 */ {"ROR", ZP_X, PROCESSOR_6502},
    /* 77 */ {"ADC", IND_Y_LONG, PROCESSOR_65816},
    /* 78 */ {"SEI", IMP, PROCESSOR_6502},
    /* 79 */ {"ADC", ABS_Y, PROCESSOR_6502},
    /* 7A */ {"PLY", IMP, PROCESSOR_65C02},
    /* 7B */ {"TDC", IMP, PROCESSOR_65816},
    /* 7C */ {"JMP", ABS_IND_X, PROCESSOR_65C02, FlowType::Branch},
    /* 7D */ {"ADC", ABS_X, PROCESSOR_6502},
    /* 7E */ {"ROR", ABS_X, PROCESSOR_6502},
    /* 7F */ {"ADC", ABSL_X, PROCESSOR_65816},

    /* 80 */ {"BRA", REL, PROCESSOR_65C02, FlowType::Branch},
    /* 81 */ {"STA", INDEX_INDIR, PROCESSOR_6502},
    /* 82 */ {"BRL", REL_L, PROCESSOR_65816, FlowType::Branch},
    /* 83 */ {"STA", REL_S, PROCESSOR_65816},
    /* 84 */ {"STY", ZP, PROCESSOR_6502},
    /* 85 */ {"STA", ZP, PROCESSOR_6502},
    /* 86 */ {"STX", ZP, PROCESSOR_6502},
    /* 87 */ {"STA", IND_LONG, PROCESSOR_65816},
    /* 88 */ {"DEY", IMP, PROCESSOR_6502},
    /* 89 */ {"BIT", IMM, PROCESSOR_65C02, FlowType::Sequential, SizeRule::Accumulator},
    /* 8A */ {"TXA", IMP, PROCESSOR_6502},
    /* 8B */ {"PHB", IMP, PROCESSOR_65816},
    /* 8C */ {"STY", ABS, PROCESSOR_6502},
    /* 8D */ {"STA", ABS, PROCESSOR_6502},
    /* 8E */ {"STX", ABS, PROCESSOR_6502},
    /* 8F */ {"STA", ABSL, PROCESSOR_65816},

    /* 90 */ {"BCC", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* 91 */ {"STA", INDIR_INDEX, PROCESSOR_6502},
    /* 92 */ {"STA", ZP_IND, PROCESSOR_65C02},
    /* 93 */ {"STA", REL_S_Y, PROCESSOR_65816},
    /* 94 */ {"STY", ZP_X, PROCESSOR_6502},
    /* 95 */ {"STA", ZP_X, PROCESSOR_6502},
    /* 96 */ {"STX", ZP_Y, PROCESSOR_6502},
    /* 97 */ {"STA", IND_Y_LONG, PROCESSOR_65816},
    /* 98 */ {"TYA", IMP, PROCESSOR_6502},
    /* 99 */ {"STA", ABS_Y, PROCESSOR_6502},
    /* 9A */ {"TXS", IMP, PROCESSOR_6502},
    /* 9B */ {"TXY", IMP, PROCESSOR_65816},
    /* 9C */ {"STZ", ABS, PROCESSOR_65C02},
    /* 9D */ {"STA", ABS_X, PROCESSOR_6502},
    /* 9E */ {"STZ", ABS_X, PROCESSOR_65C02},
    /* 9F */ {"STA", ABSL_X, PROCESSOR_65816},

    /* A0 */ {"LDY", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Index},
    /* A1 */ {"LDA", INDEX_INDIR, PROCESSOR_6502},
    /* A2 */ {"LDX", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Index},
    /* A3 */ {"LDA", REL_S, PROCESSOR_65816},
    /* A4 */ {"LDY", ZP, PROCESSOR_6502},
    /* A5 */ {"LDA", ZP, PROCESSOR_6502},
    /* A6 */ {"LDX", ZP, PROCESSOR_6502},
    /* A7 */ {"LDA", IND_LONG, PROCESSOR_65816},
    /* A8 */ {"TAY", IMP, PROCESSOR_6502},
    /* A9 */ {"LDA", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* AA */ {"TAX", IMP, PROCESSOR_6502},
    /* AB */ {"PLB", IMP, PROCESSOR_65816},
    /* AC */ {"LDY", ABS, PROCESSOR_6502},
    /* AD */ {"LDA", ABS, PROCESSOR_6502},
    /* AE */ {"LDX", ABS, PROCESSOR_6502},
    /* AF */ {"LDA", ABSL, PROCESSOR_65816},

    /* B0 */ {"BCS", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* B1 */ {"LDA", INDIR_INDEX, PROCESSOR_6502},
    /* B2 */ {"LDA", ZP_IND, PROCESSOR_65C02},
    /* B3 */ {"LDA", REL_S_Y, PROCESSOR_65816},
    /* B4 */ {"LDY", ZP_X, PROCESSOR_6502},
    /* B5 */ {"LDA", ZP_X, PROCESSOR_6502},
    /* B6 */ {"LDX", ZP_Y, PROCESSOR_6502},
    /* B7 */ {"LDA", IND_Y_LONG, PROCESSOR_65816},
    /* B8 */ {"CLV", IMP, PROCESSOR_6502},
    /* B9 */ {"LDA", ABS_Y, PROCESSOR_6502},
    /* BA */ {"TSX", IMP, PROCESSOR_6502},
    /* BB */ {"TYX", IMP, PROCESSOR_65816},
    /* BC */ {"LDY", ABS_X, PROCESSOR_6502},
    /* BD */ {"LDA", ABS_X, PROCESSOR_6502},
    /* BE */ {"LDX", ABS_Y, PROCESSOR_6502},
    /* BF */ {"LDA", ABSL_X, PROCESSOR_65816},

    /* C0 */ {"CPY", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Index},
    /* C1 */ {"CMP", INDEX_INDIR, PROCESSOR_6502},
    /* C2 */ {"REP", IMM, PROCESSOR_65816, FlowType::Sequential, SizeRule::Fixed, StatusChange::Rep},
    /* C3 */ {"CMP", REL_S, PROCESSOR_65816},
    /* C4 */ {"CPY", ZP, PROCESSOR_6502},
    /* C5 */ {"CMP", ZP, PROCESSOR_6502},
    /* C6 */ {"DEC", ZP, PROCESSOR_6502},
    /* C7 */ {"CMP", IND_LONG, PROCESSOR_65816},
    /* C8 */ {"INY", IMP, PROCESSOR_6502},
    /* C9 */ {"CMP", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* CA */ {"DEX", IMP, PROCESSOR_6502},
    /* CB */ {"WAI", IMP, PROCESSOR_65816, FlowType::Wait},
    /* CC */ {"CPY", ABS, PROCESSOR_6502},
    /* CD */ {"CMP", ABS, PROCESSOR_6502},
    /* CE */ {"DEC", ABS, PROCESSOR_6502},
    /* CF */ {"CMP", ABSL, PROCESSOR_65816},

    /* D0 */ {"BNE", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* D1 */ {"CMP", INDIR_INDEX, PROCESSOR_6502},
    /* D2 */ {"CMP", ZP_IND, PROCESSOR_65C02},
    /* D3 */ {"CMP", REL_S_Y, PROCESSOR_65816},
    /* D4 */ {"PEI", ZP, PROCESSOR_65816},
    /* D5 */ {"CMP", ZP_X, PROCESSOR_6502},
    /* D6 */ {"DEC", ZP_X, PROCESSOR_6502},
    /* D7 */ {"CMP", IND_Y_LONG, PROCESSOR_65816},
    /* D8 */ {"CLD", IMP, PROCESSOR_6502},
    /* D9 */ {"CMP", ABS_Y, PROCESSOR_6502},
    /* DA */ {"PHX", IMP, PROCESSOR_65C02},
    /* DB */ {"STP", IMP, PROCESSOR_65816, FlowType::Halt},
    /* DC */ {"JML", ABS_IND_LONG, PROCESSOR_65816, FlowType::Branch},
    /* DD */ {"CMP", ABS_X, PROCESSOR_6502},
    /* DE */ {"DEC", ABS_X, PROCESSOR_6502},
    /* DF */ {"CMP", ABSL_X, PROCESSOR_65816},

    /* E0 */ {"CPX", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Index},
    /* E1 */ {"SBC", INDEX_INDIR, PROCESSOR_6502},
    /* E2 */ {"SEP", IMM, PROCESSOR_65816, FlowType::Sequential, SizeRule::Fixed, StatusChange::Sep},
    /* E3 */ {"SBC", REL_S, PROCESSOR_65816},
    /* E4 */ {"CPX", ZP, PROCESSOR_6502},
    /* E5 */ {"SBC", ZP, PROCESSOR_6502},
    /* E6 */ {"INC", ZP, PROCESSOR_6502},
    /* E7 */ {"SBC", IND_LONG, PROCESSOR_65816},
    /* E8 */ {"INX", IMP, PROCESSOR_6502},
    /* E9 */ {"SBC", IMM, PROCESSOR_6502, FlowType::Sequential, SizeRule::Accumulator},
    /* EA */ {"NOP", IMP, PROCESSOR_6502},
    /* EB */ {"XBA", IMP, PROCESSOR_65816},
    /* EC */ {"CPX", ABS, PROCESSOR_6502},
    /* ED */ {"SBC", ABS, PROCESSOR_6502},
    /* EE */ {"INC", ABS, PROCESSOR_6502},
    /* EF */ {"SBC", ABSL, PROCESSOR_65816},

    /* F0 */ {"BEQ", REL, PROCESSOR_6502, FlowType::ConditionalBranch},
    /* F1 */ {"SBC", INDIR_INDEX, PROCESSOR_6502},
    /* F2 */ {"SBC", ZP_IND, PROCESSOR_65C02},
    /* F3 */ {"SBC", REL_S_Y, PROCESSOR_65816},
    /* F4 */ {"PEA", IMM_S, PROCESSOR_65816},
    /* F5 */ {"SBC", ZP_X, PROCESSOR_6502},
    /* F6 */ {"INC", ZP_X, PROCESSOR_6502},
    /* F7 */ {"SBC", IND_Y_LONG, PROCESSOR_65816},
    /* F8 */ {"SED", IMP, PROCESSOR_6502},
    /* F9 */ {"SBC", ABS_Y, PROCESSOR_6502},
    /* FA */ {"PLX", IMP, PROCESSOR_65C02},
    /* FB */ {"XCE", IMP, PROCESSOR_65816},
    /* FC */ {"JSR", ABS_IND_X, PROCESSOR_65816, FlowType::Call},
    /* FD */ {"SBC", ABS_X, PROCESSOR_6502},
    /* FE */ {"INC", ABS_X, PROCESSOR_6502},
    /* FF */ {"SBC", ABSL_X, PROCESSOR_65816},
};
static_assert(std::size(definitions) == 256);

// Match invalid_nop() in the Apple 65C02 core. It has no Rockwell bit
// instructions. The 6502 core advances only past the unsupported opcode.
constexpr uint8_t invalid_nop_size(uint8_t opcode) {
    switch (opcode) {
        case 0x02: case 0x22: case 0x42: case 0x62: case 0x82: case 0xC2: case 0xE2:
        case 0x44: case 0x54: case 0xD4: case 0xF4:
            return 2;
        case 0x5C: case 0xDC: case 0xFC:
            return 3;
        default:
            return 1;
    }
}

} // namespace

constexpr InstructionSet::InstructionSet(processor_type model) {
    for (unsigned op = 0; op < instructions_.size(); ++op) {
        const auto &def = definitions[op];
        if (model < def.introduced) {
            const uint8_t size = model == PROCESSOR_65C02 ? invalid_nop_size(op) : 1;
            instructions_[op] = {"???", "", NONE, size, SizeRule::Fixed, StatusChange::None};
            continue;
        }
        const auto &mode = modes[def.mode];
        instructions_[op] = {def.mnemonic, mode.format, def.mode, mode.size,
                             model == PROCESSOR_65816 ? def.size_rule : SizeRule::Fixed,
                             def.status_change, def.flow};
    }
}

const InstructionSet &InstructionSet::get(processor_type model) {
    static constexpr InstructionSet sets[] = {
        InstructionSet(PROCESSOR_6502),
        InstructionSet(PROCESSOR_65C02),
        InstructionSet(PROCESSOR_65816),
    };
    static_assert(PROCESSOR_6502 == 0 && PROCESSOR_65C02 == 1 && PROCESSOR_65816 == 2);
    static_assert(std::size(sets) == NUM_PROCESSOR_TYPES);
    assert(model >= PROCESSOR_6502 && model < NUM_PROCESSOR_TYPES);
    return sets[model];
}

} // namespace mos65xx
