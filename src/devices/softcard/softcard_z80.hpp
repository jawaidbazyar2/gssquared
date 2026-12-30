/*
 *   Z-80 SoftCard: a Z80 that uses the Apple's memory and I/O.
 *
 *   Writing $CN00-$CNFF, where N is the slot, starts the Z80: the card takes
 *   the bus from the CPU with /DMA (Direct Memory Access). When the Z80 writes
 *   to that page, the card gives the bus back, and WAIT holds the Z80 until the
 *   next start. A reset also stops the card, and the Z80 then starts at its
 *   address 0. A SoftCard has no memory, ports or ROM of its own.
 *
 *   A Z80 clock is half a bus cycle, about 2 MHz. Every bus cycle is an access,
 *   even if the Z80 doesn't need one, because its last address stays on the
 *   bus. A 6502 loses its registers if its clock stops for too long, so the
 *   card gives the CPU one bus cycle after each opcode fetch, with RDY low,
 *   which makes the CPU repeat a read.
 *
 *   Speed::MHZ_4 and MHZ_7 are not modes of the original card. They follow the
 *   Turbo mode of a later card, the GGLabs GZ/80 at 7 MHz: 4 or 7 Z80 clocks
 *   per bus cycle, normal bus speed, and WAIT holds the Z80 until the bus cycle
 *   of its access is complete. No bus cycles go to the CPU while the Z80 runs.
 *
 *   Switches S1-1 to S1-4 are off, their normal position. S1-1 off: Z80
 *   addresses are translated (apple_address()). S1-2 off: no other card can
 *   take the bus from the SoftCard. S1-3 and S1-4 off: no interrupts for the
 *   Z80.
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
    // Z80 clock: 2.04, 4.08 or 7.16 MHz.
    enum class Speed { MHZ_2, MHZ_4, MHZ_7 };

    SoftCard(MMU *mmu, NClock *clock, SlotType_t slot, Speed speed = Speed::MHZ_2);

    // Called when the CPU or the Z80 writes to the card's page, $CN00-$CNFF.
    void select();
    void reset();
    // Only call this between two Z80 instructions.
    void set_speed(Speed speed);
    Speed speed() const { return z80_speed; }
    // True while the Z80 has the bus.
    bool on() const { return mmu->dma_asserted(slot); }
    Z80::State state() const { return z80.get_state(); }
    // For the debugger, without bus cycles: byte at a Z80 address, and
    // disassembly of the next count instructions. list() moves pc past them.
    uint8_t peek(uint16_t z80_address) const;
    std::vector<std::string> list(uint16_t &pc, unsigned count) const;
    DebugFormatter *debug() const;

private:
    MMU *mmu;
    NClock *clock;
    SlotType_t slot;
    Speed z80_speed;
    Z80 z80;
    // start_half_clock is the Z80 clock, in half clocks, where tick() is zero.
    // bus_cycle counts bus cycles since start().
    uint64_t start_half_clock = 0;
    uint64_t bus_cycle = 0;
    // Z80 address on the bus, and the byte of the last bus cycle that read.
    uint16_t address = 0;
    uint8_t data = 0;
    // Some instructions write two bytes, for example LD (nn),HL. If the first
    // one stops the Z80, WAIT holds it in the second write, and this is that
    // byte.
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
    // Z80 bus callbacks.
    uint8_t read(uint16_t new_address);
    void write(uint16_t new_address, uint8_t value);
    void refresh(uint16_t new_address);
};
