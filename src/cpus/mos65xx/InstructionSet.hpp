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

#pragma once

#include <array>
#include <cstdint>

#include "cpus/DecodedInstruction.hpp"
#include "cpus/processor_type.hpp"

namespace mos65xx {

enum AddressMode : uint8_t {
    NONE = 0,
    ACC = 1,
    ABS = 2,
    ABS_X = 3,
    ABS_Y = 4,
    IMM = 5,
    IMP = 6,
    INDIR = 7,
    INDEX_INDIR = 8,
    INDIR_INDEX = 9,
    REL = 10,
    ZP = 11,
    ZP_X = 12,
    ZP_Y = 13,
    ABS_IND_X = 14, // 65c02
    ZP_IND = 15, // 65c02
    ABSL = 16, // 65816
    ABSL_X = 17, // 65816
    IND_LONG = 18, // 65816
    IND_Y_LONG = 19, // 65816
    REL_S = 20, // 65816
    REL_S_Y = 21, // 65816
    REL_L = 22, // 65816
    ABS_IND_LONG = 23, // 65816
    IMM_S = 24, // 65816
    MOVE = 25, // 65816
    IMM_INT = 26, // 65816
};

enum class SizeRule : uint8_t { Fixed, Accumulator, Index };
enum class StatusChange : uint8_t { None, Sep, Rep };

struct Instruction {
    const char *mnemonic;
    const char *operand_format;
    AddressMode mode;
    uint8_t size;  // Encoded bytes with 8-bit registers, including the opcode.
    SizeRule size_rule;
    StatusChange status_change;
    FlowType flow = FlowType::Sequential;

    bool valid() const { return mode != NONE; }
};

class InstructionSet {
public:
    static const InstructionSet &get(processor_type model);
    const Instruction &lookup(uint8_t opcode) const { return instructions_[opcode]; }

private:
    constexpr explicit InstructionSet(processor_type model);
    std::array<Instruction, 256> instructions_{};
};

} // namespace mos65xx
