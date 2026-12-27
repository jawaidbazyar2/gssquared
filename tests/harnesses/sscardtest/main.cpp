/*
 *   Second Sight copy, reset and component-lifetime check. It first sends
 *   back-to-back Apple text writes with the CPU running and halted. It checks
 *   that the capture chip does not act on the accesses that the card skips. It then
 *   creates a card with a small in-memory ROM, feeds an Apple text-memory write,
 *   and compares warm reset with replacing the firmware and U7 Lattice capture
 *   chip equations.
 *   Assertions produce the result; main returns zero on success. Source: ROM_BEEF.asm
 *   Reset at https://github.com/jawaidbazyar2/secondsight ; keeping the display
 *   and electrically erasable configuration memory (EEPROM) is an application
 *   lifetime contract, not a CPU instruction rule. The last check measures how
 *   late the Apple gets the card's IRQ. Capture equations:
 *   https://github.com/Webifi/second-sight-reference,
 *   data/lattice/Lattice_v2.0.ldf.
 */

// Replacing ROM/U7 Lattice chip at a restart keeps the live display and EEPROM objects.
#include "devices/secondsight/ss_card.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

// Run the independent fixtures below; assertions fail at the violated contract.
// No arguments are used. A normal return means every check completed.
int main() {
    std::array<uint8_t, SSCard::ROM_SIZE> rom{};
    // Apple text writes on consecutive slow cycles each reach SRAM through the
    // U17 copy controller. Zeros run NOPs, so BUSACK follows the next machine
    // cycle; HALT ($76) leaves the copy edges to the scheduler instead.
    for (uint8_t opcode : {0x00, 0x76}) {
        rom[0] = opcode;
        SSCard copier(rom.data(), 14318180);
        for (unsigned i = 0; i < 64; ++i) {
            slot_bus_transfer_t c{40 + 14 * i, uint16_t(0x400 + i), uint8_t(i * 3 + opcode), false};
            copier.observe(c);
        }
        copier.catch_up(40 + 14 * 64 + 100);
        for (unsigned i = 0; i < 64; ++i)
            assert(copier.sram_data()[0x400 + i] == uint8_t(i * 3 + opcode));
        assert(copier.copies == 64);
    }
    rom[0] = 0;
    // A band flag is a level while CAPTURE and PH0 are high. The chip's
    // equation listing, data/lattice/Lattice_v2.0.ldf, lines 634-640:
    // a $A4 read inside the window returns 1 and leaves it set; a
    // read after PH0 falls clears it. A held copy reopens the window.
    {
        SSCapture capture;
        slot_bus_transfer_t const write{0, 0x2000, 0x11, false};
        auto const decode = capture.transfer(write);
        assert(decode.copy && (capture.status(4, 0) & 15) == 0);
        for (int held = 0; held < 2; ++held) {
            capture.phase(write, decode, true, false);
            assert((capture.status(4, 0) & 15) == 1 && (capture.status(4, 0) & 15) == 1);
            capture.phase(write, decode, false, false);
        }
        assert((capture.status(4, 0) & 15) == 1 && (capture.status(4, 0) & 15) == 0);
    }
    // The card takes no time for an access that uses() refuses. In each mode,
    // transfer() must then ask for nothing and keep the switches.
    for (auto map : {SSCapture::LatticeMap::BE8C, SSCapture::LatticeMap::V2})
        for (unsigned mode = 0; mode < 64; ++mode)
            for (unsigned access = 0; access < 0x40000; ++access) {
                slot_bus_transfer_t const t{0, uint16_t(access), 0xff, bool(access & 0x10000), bool(access & 0x20000)};
                if (SSCapture::uses(t)) continue;
                SSCapture capture(map);
                capture.mode_d3 = mode & 1;
                capture.copy_inhibit = mode & 2;
                capture.hires = mode & 4;
                capture.page2 = mode & 8;
                capture.ramwrt = mode & 16;
                capture.store80 = mode & 32;
                auto const decode = capture.transfer(t);
                assert(!decode.copy && !decode.event && !decode.drive && !decode.stall);
                assert(capture.hires == bool(mode & 4) && capture.page2 == bool(mode & 8) &&
                       capture.ramwrt == bool(mode & 16) && capture.store80 == bool(mode & 32));
            }
    SSCard card(rom.data(), 14318180);
    // Borrow the video object, then seed one EEPROM word to detect
    // accidental replacement when only firmware/capture hardware changes.
    auto *display = &card.video();
    auto words = display->serial_eeprom().contents();
    words[7] = 0x1234;
    display->serial_eeprom().set_contents(words);
    // Capture one Apple text byte before the warm reset.
    slot_bus_transfer_t t{40, 0x400, 0xa5, false};
    card.observe(t);
    card.catch_up(100);
    card.reset(100); // Warm reset preserves the installed map and copied SRAM.
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::BE8C);
    assert(card.sram_data()[0x400] == 0xa5);
    // HALT ($76) identifies the replacement image. A power cycle clears
    // SRAM and execution totals but must preserve display identity and EEPROM.
    rom[0] = 0x76;
    card.change_hardware(100, rom.data(), SSCapture::LatticeMap::V2, false);
    assert(card.memory_read(0) == 0x76 && card.processor().cycles() == 0);
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::V2);
    assert(card.sram_data()[0x400] == 0 && card.copies == 0);
    assert(&card.video() == display && display->serial_eeprom().contents() == words);
    card.reset(100);
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::V2 && card.memory_read(0) == 0x76);
    // The card's program sets and clears the Apple IRQ ($AC, $AD), and takes
    // each host write ($A0). One card catches up at each bus cycle, so its edges
    // come at their own time. The other runs as in the machine: its edges and
    // holds must be the same, and no edge more than a time step late.
    {
        const uint8_t program[] = {0x06, 0x00, 0x10, 0xfe, 0xd3, 0xac, // LD B,0; DJNZ self; OUT ($AC),A
                                   0x06, 0x40, 0x10, 0xfe, 0xd3, 0xad, // LD B,64; DJNZ self; OUT ($AD),A
                                   0xd3, 0xa0, 0x18, 0xf0};            // OUT ($A0),A; JR to the start
        std::copy(std::begin(program), std::end(program), rom.begin());
        constexpr uint64_t CYCLE = 14, MILLISECOND = 14318, TIME_STEP = 256 * CYCLE;
        struct Edge { uint64_t ticks; bool asserted; };
        auto run = [&](bool exact, std::vector<uint64_t> &holds) {
            std::vector<Edge> edges;
            uint64_t now = 0;
            SSCard sender(rom.data(), 14318180);
            sender.irq_handler = [&](bool asserted) { edges.push_back({now, asserted}); };
            sender.held_progress = [&](uint64_t ticks) {
                while (now < ticks) sender.advance(now = slot_bus_next_fall(now));
            };
            for (unsigned cycle = 0; now < 100 * MILLISECOND; ++cycle) {
                const uint64_t fall = slot_bus_next_fall(now);
                if (cycle % 700 < 2) {
                    slot_bus_transfer_t write{fall, 0xc0b1, uint8_t(cycle), false};
                    holds.push_back(sender.observe(write));
                    sender.held_progress(fall + holds.back());
                }
                if (now < fall) sender.advance(now = fall);
                if (exact) sender.catch_up(now);
            }
            sender.catch_up(now);
            return edges;
        };
        std::vector<uint64_t> exact_holds, holds;
        const auto exact = run(true, exact_holds), late = run(false, holds);
        assert(holds == exact_holds && *std::max_element(holds.begin(), holds.end()) > 0);
        assert(late.size() == exact.size() && late.size() > 100);
        for (size_t i = 0; i < late.size(); ++i) {
            assert(late[i].asserted == exact[i].asserted && late[i].ticks >= exact[i].ticks);
            assert(late[i].ticks - exact[i].ticks <= TIME_STEP);
        }
    }
    std::puts("PASS unused accesses, hardware replacement, warm-reset retention, SRAM power reset, stable display and EEPROM, IRQ delay");
}
