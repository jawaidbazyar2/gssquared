#pragma once

#include <cstdint>

namespace mos65xx {

// Frozen 65xx trace file and debugger protocol layout (Docs/DebugProtocol.md).
struct TraceEntry {
    uint64_t cycle;

    uint32_t operand; // up to 3 bytes per opcode for 65816.
    uint8_t opcode;
    uint8_t p;
    uint8_t db;

    uint8_t pb;
    uint16_t pc;

    uint16_t a;
    uint16_t x;
    uint16_t y;
    uint16_t sp;
    uint16_t d;
    uint16_t data; // data read or written

    uint32_t eaddr; // the effective memory address used.
    union {
        struct {
            uint8_t f_irq: 1;
            uint8_t f_op_sz : 2; // 0 = 0 byte (implied), otherwise # bytes of operand.
            uint8_t f_data_sz : 1; // 0 = 8bit, 1 = 16bit
            uint8_t f_write : 1; // 1 = last operand access was a write (for DATA/IO breakpoints)
        };
        uint16_t flags;
    };
    uint16_t unused;
};
static_assert(sizeof(TraceEntry) == 40);

} // namespace mos65xx
