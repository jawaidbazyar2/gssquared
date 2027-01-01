#pragma once

#include "cpus/m740/InstructionSet.hpp"
#include <cstddef>

namespace m740 {

class Disassembler {
public:
    uint8_t instruction_size(uint8_t code) const { return InstructionSet::lookup(code).size; }
    DecodedInstruction decode(uint32_t pc, const uint8_t *bytes, std::size_t available) const;
};

} // namespace m740
