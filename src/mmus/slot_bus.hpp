/*
 *   Slot bus of the Apple II, IIe and IIgs, and functions for the times of its
 *   cycles. A slot card that watches the bus (MMU::add_bus_observer) gets a
 *   slot_bus_transfer_t for every bus cycle.
 *
 *   On an Apple II or IIe, every CPU access is a slot bus cycle. On a IIgs,
 *   only accesses to the slow Mega II bus are, with /M2SEL low. Source: Apple
 *   IIgs Technical Note 68, "The Mega II Select Signal", "The Mega II Bank 0
 *   Signal" and "Using the Ready Signal".
 */

#pragma once

#include <cstdint>

// PH0 is the slot bus clock. Times are in 14.31818 MHz ticks, and a line starts
// at every multiple of 912 ticks. A line has 65 bus cycles: 64 of 14 ticks,
// then one of 16 (Apple IIgs Hardware Reference, 2nd ed., pp. 13-15, Fig. 2-2).
// So PH0 falls at 0, 14, ... 896 in a line.
//
// Next PH0 fall after fall, which is itself the tick of a PH0 fall.
inline uint64_t slot_bus_next_fall(uint64_t fall) {
    return fall + (fall % 912 == 896 ? 16 : 14);
}

// First PH0 fall at or after this tick.
inline uint64_t slot_bus_fall_at_or_after(uint64_t ticks) {
    const uint64_t line = ticks - ticks % 912;
    const uint64_t position = ticks % 912;
    return line + (position > 896 ? 912 : ((position + 13) / 14) * 14);
}

// PH0 fall that ends the bus cycle of a CPU access started at this tick. Bus
// cycles start at a PH0 fall, so a fast CPU first waits for one, as the FPI
// (Fast Processor Interface) of a IIgs does for slow cycles.
inline uint64_t slot_bus_cycle_end(uint64_t start) {
    return slot_bus_next_fall(slot_bus_fall_at_or_after(start));
}

struct slot_bus_transfer_t {
    // PH0 fall that ends this cycle, in 14.31818 MHz ticks of the machine's
    // clock.
    uint64_t ticks = 0;
    uint16_t address = 0;
    // Byte of a write. For a read, the floating bus byte, or the byte of
    // another card that answered; the Apple's own memory byte is not known yet.
    uint8_t data = 0;
    bool read = true;
    // M2B0, bit 16 of the CPU address: 1 for bank $01 or $E1, even if a soft
    // switch selects the other RAM. False if the machine or slot lacks this
    // signal (MMU::slot_has_m2b0).
    bool m2b0 = false;
    // Set by a card to answer instead of the Apple. For a read, the card also
    // puts its byte in data. A write then doesn't reach the Apple's memory, as
    // with /INH, but still reaches I/O at $C000-$CFFF.
    bool driven = false;
    // Access made by a card with DMA, not by the CPU.
    bool dma = false;
    // Debugger read, not a bus cycle. A card can supply its byte but must not
    // change state.
    bool inspect = false;
};
