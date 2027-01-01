#pragma once

#include <cstddef>

#include "cpus/DecodedInstruction.hpp"
#include "cpus/mos65xx/InstructionSet.hpp"

namespace mos65xx {

struct DecodeContext {
    bool emulation = false;
    bool m_8bit = true;
    bool x_8bit = true;
};

class Disassembler {
public:
    explicit Disassembler(processor_type model)
        : isa_(InstructionSet::get(model)), banked_(model == PROCESSOR_65816) {}

    // Allow a memory-backed reader to fetch only the bytes this opcode needs.
    uint8_t instruction_size(uint8_t opcode, DecodeContext context) const;
    uint32_t advance(uint32_t pc, int offset) const;

    // A short input consumes the available prefix and returns Incomplete.
    // Empty input consumes nothing. Stop a sequential walk in either case.
    DecodedInstruction decode(uint32_t pc, const uint8_t *bytes, std::size_t available,
                              DecodeContext context = {}) const;

private:
    const InstructionSet &isa_;
    bool banked_;
};

} // namespace mos65xx
