/*
 *   Checks Second Sight's copy of the Apple's writes, a reset, a change of the
 *   card's hardware settings, and the time of the card's interrupts to the
 *   Apple.
 *
 *   Sources: ROM_BEEF.asm Reset at https://github.com/jawaidbazyar2/secondsight
 *   ; U7 Lattice chip equations:
 *   https://github.com/Webifi/second-sight-reference,
 *   data/lattice/Lattice_v2.0.ldf.
 */

#include "devices/secondsight/ss_card.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <vector>

int main() {
    std::array<uint8_t, SSCard::ROM_SIZE> rom{};
    // 64 Apple writes to the text page, in slow cycles without a break. Each
    // byte must reach the card's SRAM through the U17 copy controller, both
    // while the Z180 runs (zeros are NOPs) and while it is halted ($76 is
    // HALT).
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
    // A copy to the screen memory sets the flag of its part of the screen (port
    // $A4) while PH0 is high. A read in that time returns 1 and doesn't clear
    // the flag; the first read after PH0 falls clears it (Lattice_v2.0.ldf
    // lines 634-640). A cycle that the card holds sets the flag again.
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
    // SSCapture::uses() refuses accesses that need no work from the card. For
    // each of them, transfer() must also do nothing: no copy, no event, no
    // data, and no change of the soft switches.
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
                assert(!decode.copy && !decode.event && !decode.drive);
                assert(capture.hires == bool(mode & 4) && capture.page2 == bool(mode & 8) &&
                       capture.ramwrt == bool(mode & 16) && capture.store80 == bool(mode & 32));
            }
    SSCard card(rom.data(), 14318180);
    // A change of the hardware settings must not change this EEPROM word.
    auto *display = &card.video();
    auto words = display->serial_eeprom().contents();
    words[7] = 0x1234;
    display->serial_eeprom().set_contents(words);
    slot_bus_transfer_t t{40, 0x400, 0xa5, false};
    card.observe(t);
    card.catch_up(100);
    // An Apple reset keeps the Lattice equations and the SRAM.
    card.reset(100);
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::BE8C);
    assert(card.sram_data()[0x400] == 0xa5);
    // This new ROM starts with HALT ($76) in place of NOP. A hardware change is
    // a power cycle for the card: it clears the SRAM. Display object and EEPROM
    // must stay the same.
    rom[0] = 0x76;
    card.change_hardware(100, rom.data(), SSCapture::LatticeMap::V2, false);
    assert(card.memory_read(0) == 0x76 && card.processor().cycles() == 0);
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::V2);
    assert(card.sram_data()[0x400] == 0 && card.copies == 0);
    assert(&card.video() == display && display->serial_eeprom().contents() == words);
    card.reset(100);
    assert(card.capture_state().lattice_map == SSCapture::LatticeMap::V2 && card.memory_read(0) == 0x76);
    // A Z180 program sets and clears the interrupt to the Apple ($AC, $AD) and
    // answers the Apple's writes ($A0). Until the answer, the Apple's next
    // write is held. Run the card two times: once it catches up at each bus
    // cycle, and once in larger steps, as in the emulator. Interrupts and holds
    // must be the same, and no interrupt more than one step late.
    {
        const uint8_t program[] = {0x06, 0x00, 0x10, 0xfe, 0xd3, 0xac, // LD B,0; DJNZ self; OUT ($AC),A
                                   0x06, 0x40, 0x10, 0xfe, 0xd3, 0xad, // LD B,64; DJNZ self; OUT ($AD),A
                                   0xd3, 0xa0, 0x18, 0xf0};            // OUT ($A0),A; JR to the start
        std::copy(std::begin(program), std::end(program), rom.begin());
        constexpr uint64_t CYCLE = 14, MILLISECOND = 14318, TIME_STEP = 256 * CYCLE;
        struct Edge { uint64_t ticks; bool asserted; };
        auto run = [&](bool exact, std::vector<unsigned> &holds) {
            std::vector<Edge> edges;
            uint64_t now = 0;
            SSCard sender(rom.data(), 14318180);
            sender.irq_handler = [&](bool asserted) { edges.push_back({now, asserted}); };
            for (unsigned cycle = 0; now < 100 * MILLISECOND; ++cycle) {
                slot_bus_transfer_t write{slot_bus_next_fall(now), 0xc0b1, uint8_t(cycle), false};
                if (cycle % 700 < 2) {
                    holds.push_back(0);
                    for (; sender.observe(write); ++holds.back()) {
                        sender.advance(now = write.ticks);
                        write.ticks = slot_bus_next_fall(now);
                    }
                }
                sender.advance(now = write.ticks);
                if (exact) sender.catch_up(now);
            }
            sender.catch_up(now);
            return edges;
        };
        std::vector<unsigned> exact_holds, holds;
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
