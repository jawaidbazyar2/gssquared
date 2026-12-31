#pragma once

#include "cpus/DecodedInstruction.hpp"
#include "cpus/m740/M740Opcodes.hpp"

namespace m740 {

// Derive display metadata from the execution table without enlarging its entries.
struct Instruction {
    const char *mnemonic;
    Mode mode;
    uint8_t size;
    FlowType flow;

    bool valid() const { return mode != Unknown; }
};

class InstructionSet {
public:
    static Instruction lookup(uint8_t code);
};

} // namespace m740
