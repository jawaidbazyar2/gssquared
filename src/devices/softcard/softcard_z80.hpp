/*
 *   Z-80 SoftCard: a Z80 that uses the memory and the I/O of the Apple.
 *
 *   A write to $CN00-$CNFF (N is the slot) starts the Z80: the card takes the
 *   bus with /DMA (Direct Memory Access). The next write there, from the Z80,
 *   gives the bus back to the CPU, and WAIT holds the Z80 until the next start.
 *   A reset stops the card and the Z80 starts again at its address 0. The card
 *   has no memory, no ports and no ROM.
 *
 *   The Z80 has two clocks in each bus cycle. The bus gets an access in each
 *   cycle, also when the Z80 has no use for it: the address of the Z80 stays
 *   on the bus until its next access. In the refresh time of each opcode fetch
 *   (RFSH) the card gives one cycle to the CPU, with RDY low, so the CPU
 *   repeats a read.
 *
 *   The Z80 can also have 4 or 7 clocks in each bus cycle. The bus keeps its
 *   speed, and WAIT holds the Z80 until the bus cycle of its access is
 *   complete. The CPU gets no refresh cycles then. This is the Turbo mode of a
 *   later card, the GGLabs GZ/80 at 7 MHz.
 *
 *   Switches S1-1 to S1-4 are off, their normal position: the card moves the
 *   Z80 addresses, has no part in the DMA chain, and gives the Z80 no
 *   interrupts.
 *
 *   Sources: Z-80 SoftCard manual, "Hardware Details", pp. 2-29 to 2-37
 *   (https://archive.org/details/mscard_software_hardware_details); schematic
 *   (https://archive.org/details/apple_schematics_Softcard); Zilog UM008011
 *   (UM0080), pp. 8-10; GZ/80 description, schematic and measured times
 *   (https://gglabs.us/node/2098).
 */

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "cpus/z180/Z180.hpp"
#include "mmus/mmu.hpp"
#include "util/DebugFormatter.hpp"

class SoftCard {
public:
    // The clock of the Z80: 2.04, 4.08 or 7.16 MHz.
    enum class Speed { MHZ_2, MHZ_4, MHZ_7 };

    SoftCard(MMU *mmu, NClock *clock, SlotType_t slot, Speed speed = Speed::MHZ_2);

    // A write to the card's page in $CN00.
    void select();
    void reset();
    // Between two instructions of the Z80.
    void set_speed(Speed speed);
    Speed speed() const { return z80_speed; }
    // The Z80 has the bus.
    bool on() const { return mmu->dma_asserted(slot); }
    Z80::State state() const { return z80.get_state(); }
    // For the debugger, without a bus cycle: the byte at a Z80 address, and
    // the text of count instructions. pc moves to the next instruction.
    uint8_t peek(uint16_t z80_address) const;
    std::vector<std::string> list(uint16_t &pc, unsigned count) const;
    DebugFormatter *debug() const;

private:
    MMU *mmu;
    NClock *clock;
    SlotType_t slot;
    Speed z80_speed;
    Z80 z80;
    // The start of the Z80 clocks and the bus cycles since the CPU's write.
    uint64_t start_half_clock = 0;
    uint64_t bus_cycle = 0;
    // The Z80 address on the bus, and the byte of the last bus read.
    uint16_t address = 0;
    uint8_t data = 0;
    // The byte of a second write of the instruction that stopped the Z80.
    std::optional<uint8_t> held_write;

    void start();
    void run_instruction();
    uint64_t tick(int half_clocks = 0) const;
    uint64_t begin_access(uint16_t new_address);
    void end_cycle(uint64_t start);
    void read_until(uint64_t cycle);
    void write_until(uint64_t cycle, uint8_t value);
    void write_from(uint64_t cycle, uint8_t value);
    void wait_for(uint64_t cycle);
    // The bus callbacks of the Z80.
    uint8_t read(uint16_t new_address);
    void write(uint16_t new_address, uint8_t value);
    void refresh(uint16_t new_address);
};
