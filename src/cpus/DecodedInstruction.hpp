#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>

enum class DecodeStatus { Complete, Unsupported, Incomplete };
enum class FlowType : uint8_t {
    Sequential, ConditionalBranch, Branch, Call, Return, Interrupt, Wait, Halt
};

// A display-time value, independent of the CPU's trace storage and opcode tables.
struct DecodedInstruction {
    uint32_t address = 0;
    uint32_t next_address = 0;  // Sequential PC, even for a taken branch.
    std::array<uint8_t, 4> bytes{};  // In memory order. Expand for longer encodings.
    uint8_t size = 0;                // Number of bytes actually consumed.
    DecodeStatus status = DecodeStatus::Incomplete;
    const char *mnemonic = "???";    // Static ISA string.
    std::string operands;
    FlowType flow = FlowType::Sequential;
    // An M740 bit branch has both. An indirect jump has a pointer but no known target.
    std::optional<uint32_t> control_target;
    std::optional<uint32_t> data_reference;  // Encoded address or base, before indexing/indirection.

    // Whether a static listing should also follow the sequential PC.
    bool falls_through() const {
        if (status != DecodeStatus::Complete) return false;
        return flow == FlowType::Sequential || flow == FlowType::ConditionalBranch ||
               flow == FlowType::Call || flow == FlowType::Wait;
    }
};
