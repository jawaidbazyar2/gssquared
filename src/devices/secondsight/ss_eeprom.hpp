/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Aaron Giles.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Second Sight's 93C46 serial EEPROM: 64 words of 16 bits, where the firmware
 *   keeps the card's settings. Its pins are driven by the firmware through Oak
 *   registers. ss_z180.cpp saves the words in the system config.
 *
 *   Sources: Oak OTI-087 databook pp. 23, 41 for the connection; the firmware's
 *   accesses in ROM_BEEF.asm at https://github.com/jawaidbazyar2/secondsight ;
 *   the 93C46 instruction set, 16-bit organization, for the serial commands.
 */

#pragma once
#include <array>
#include <cstdint>
#include <limits>

class SerialEEPROM93C46 {
public:
    // An erased chip has $FFFF in every word.
    SerialEEPROM93C46() { words.fill(0xffff); }
    // Set the input pins: data (di), chip select (cs) and clock. now: time in
    // absolute emulated seconds. Each rising clock edge takes one bit.
    void drive(bool di, bool cs, bool clock, double now);
    // Data output pin. In a read it is the data bit. While the chip waits for a
    // command, it is low as long as a write or erase still runs.
    bool output(double now) const { return state == State::Start ? now >= busy_until : data_out; }
    // Time when the current write or erase ends, or infinity if there is none.
    double deadline(double now) const {
        return busy_until > now ? busy_until : std::numeric_limits<double>::infinity();
    }
    // Stored words, without the serial interface, for the system config.
    const std::array<uint16_t, 64> &contents() const { return words; }
    void set_contents(const std::array<uint16_t, 64> &data) { words = data; }

private:
    // Start waits for the start bit. Reset and Done wait for the next change of
    // the chip select.
    enum class State { Reset, Start, Command, Read, Write, Done };
    State state = State::Reset;
    std::array<uint16_t, 64> words;
    uint32_t shift = 0;
    unsigned bits = 0, address = 0, opcode = 0;
    bool selected = false, last_clock = false, locked = true, data_out = true;
    double selected_at = 0, busy_until = 0;
    void command(double now);
};
