/*
 *   SPDX-License-Identifier: BSD-3-Clause
 *   Copyright holders: Aaron Giles.
 *   See secondsight-video.LICENSE for the BSD-3-Clause terms.
 *
 *   Serial commands of the 93C46. Sources are in ss_eeprom.hpp.
 */

#include "ss_eeprom.hpp"

// How long the chip is busy.
// Guess: cards have chips of different makers, and each has its own times. A
// program must test the data output and not wait for a fixed time.
static constexpr double ERASE_SECONDS = 0.001;
static constexpr double WRITE_SECONDS = 0.00175;
static constexpr double BULK_SECONDS = 0.008;

void SerialEEPROM93C46::command(double now) {
    // After the start bit: 10=READ, 01=WRITE, 11=ERASE. Opcode 00 uses address
    // bits 5:4: 00=EWDS (disable writes), 01=WRAL (write all), 10=ERAL (erase
    // all), 11=EWEN (enable writes). Writes and erases need EWEN after
    // power-on.
    address = shift & 63;
    opcode = shift >> 6;
    bits = 0;
    shift = 0;
    if (opcode == 2) {
        state = State::Read;
        data_out = false; // dummy bit before the first data clock
    } else if (opcode == 1 || (opcode == 0 && (address >> 4) == 1)) {
        state = State::Write;
    } else if (opcode == 3 || (opcode == 0 && (address >> 4) == 2)) {
        state = locked ? State::Reset : State::Done;
        if (!locked) {
            if (opcode == 3)
                words[address] = 0xffff;
            else
                words.fill(0xffff);
            busy_until = now + (opcode == 3 ? ERASE_SECONDS : BULK_SECONDS);
        }
    } else {
        locked = (address >> 4) != 3;
        state = State::Reset;
    }
}

void SerialEEPROM93C46::drive(bool di, bool cs, bool clock, double now) {
    // A change of the chip select drops a command that is not complete. A clock
    // edge at the same time as the selection is not a start bit.
    if (cs != selected) {
        selected = cs;
        state = cs ? State::Start : State::Reset;
        data_out = true;
        if (cs)
            selected_at = now;
    }
    bool rising = clock && !last_clock;
    last_clock = clock;
    if (!cs || !rising)
        return;
    switch (state) {
        case State::Start:
            if (di && now >= busy_until && now > selected_at) {
                bits = 0;
                shift = 0;
                state = State::Command;
            }
            break;
        case State::Command:
            shift = (shift << 1) | di;
            if (++bits == 8)
                command(now);
            break;
        // A read starts with a zero bit, set by command(). Then each clock
        // gives one bit of the word, most significant bit first.
        case State::Read:
            if (bits == 0)
                shift = uint32_t(words[address]) << 16;
            else
                shift = (shift << 1) | 1;
            bits++;
            data_out = shift >> 31;
            break;
        case State::Write:
            shift = (shift << 1) | di;
            if (++bits == 16) {
                state = locked ? State::Reset : State::Done;
                if (!locked) {
                    if (opcode == 1)
                        words[address] = shift;
                    else
                        // In this model WRAL can only clear bits, so the words
                        // must be erased first.
                        for (auto &word : words)
                            word &= shift;
                    busy_until = now + (opcode == 1 ? WRITE_SECONDS : BULK_SECONDS);
                }
                data_out = true;
            }
            break;
        default:
            break;
    }
}
