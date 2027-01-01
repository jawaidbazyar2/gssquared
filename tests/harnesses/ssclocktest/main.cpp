/*
 *   Checks Second Sight's clock and the order of events on its bus, with small
 *   Z180 programs.
 *
 *   Each run of the card ends with a complete machine cycle of the Z180, so it
 *   can go up to 17 half-cycles of PHI (the Z180's clock) past the time that
 *   the test asked for. Most checks use a host clock of 18 MHz, the frequency
 *   of PHI, for simple numbers.
 *
 *   Sources: Zilog UM005004-0918 pp. 16-30 (bus edges), 34-41 (clock control),
 *   73-90 (interrupts), 95-113 (DMA), and ROM_BEEF.asm ClearScreen at
 *   https://github.com/jawaidbazyar2/secondsight .
 */

#include "devices/secondsight/ss_card.hpp"
#include <array>
#include <cassert>
#include <cstdio>
#include <limits>

int main() {
    // ClearScreen in the firmware fills memory with a DMA transfer from a fixed
    // address. Such a transfer runs only while the Z180's pin 50 (/DREQ0) is
    // low, which this card connects to ground.
    for (bool warm : {false, true}) {
        std::array<uint8_t, 0x20000> rom{};
        rom[0] = 0x76;
        SSCard card(rom.data(), 18'000'000);
        if (warm) card.reset(1800);
        auto &z = card.processor();
        // No programmed waits (DCNTL, $32) and no refresh (RCR, $36), so that
        // only the program and the DMA take time.
        z.write_register(0x32, 0);
        z.write_register(0x36, 0);
        card.memory_write(0x20100, 0x5a);
        for (unsigned a = 0x201ff; a <= 0x20204; ++a)
            card.memory_write(a, 0xcc);
        // DMA source $20100, destination $20200, length four bytes ($20-$27).
        // Bytes around the destination must stay $CC.
        const uint8_t registers[] = {0, 1, 2, 0, 2, 2, 4, 0};
        for (unsigned i = 0; i < sizeof(registers); ++i)
            z.write_register(0x20 + i, registers[i]);
        // DMODE: the source stays, the destination goes up, no cycles for the
        // CPU between the bytes.
        z.write_register(0x31, 0x0a);
        z.write_register(0x30, 0x41);
        card.catch_up(warm ? 3600 : 1800);
        assert(z.read_register(0x26) == 0 && z.read_register(0x27) == 0);
        assert(!(z.read_register(0x30) & 0x40));
        assert(card.sram_data()[0x1ff] == 0xcc && card.sram_data()[0x204] == 0xcc);
        for (unsigned a = 0x200; a < 0x204; ++a)
            assert(card.sram_data()[a] == 0x5a);
    }
    std::puts("PASS grounded DREQ0: fixed-source DMA fill and terminal count after cold/warm reset");
    // A program changes the Z180's clock (CCR, $1F; bit 7 set is two times as
    // fast). At any clock, the card must stop at the same host time.
    for (bool slow : {false, true}) {
        std::array<uint8_t, 0x20000> rom{};
        // LD A,n; OUT0 (CCR),A; HALT.
        const uint8_t code[] = {0x3e, uint8_t(slow ? 0 : 0x80), 0xed, 0x39, 0x1f, 0x76};
        std::copy(std::begin(code), std::end(code), rom.begin());
        SSCard card(rom.data(), 18'000'000);
        card.processor().write_register(0x32, 0);
        if (slow)
            card.processor().write_register(0x1f, 0x80);
        // PH0 falls at this time (slot_bus.hpp), and the program has ended.
        const uint64_t deadline = 2 * 912;
        card.catch_up(deadline);
        const auto cycles = card.processor().cycles();
        assert(card.processor().halted());
        if (slow)
            assert(cycles >= deadline && cycles < deadline + 50);
        else
            assert(cycles > 2 * deadline - 100 && cycles < 2 * deadline + 9);
        card.catch_up(2 * deadline);
        const auto delta = card.processor().cycles() - cycles, expected = slow ? deadline : 2 * deadline;
        assert(delta > expected - 9 && delta < expected + 9);
    }
    // A time in seconds must round up. If it rounded down, a picture event
    // would come too early. Infinity means that there is no event.
    assert(Z180Time::from_seconds(std::numeric_limits<double>::infinity()).is_never());
    assert(Z180Time::from_seconds(0.58568769442804524683) > Z180Time::from_ticks(21084757, 36'000'000));
    std::array<uint8_t, 0x20000> halted_rom{};
    halted_rom[0] = 0x76;
    SSCard idle(halted_rom.data(), 18'000'000);
    idle.processor().write_register(0x36, 0);
    idle.catch_up(18'000'000);
    // At the last fall of PH0 before the time, the card stops.
    assert(idle.processor().cycles() > 18'000'000 - 16);
    // What a read gives when nothing drives the card's data bus: the last byte
    // that was on it. Reading a register inside the Z180, or a port that no
    // chip answers, doesn't put $FF there.
    std::array<uint8_t, 0x20000> bus_rom{};
    bus_rom[0] = 0xed;
    bus_rom[1] = 0x38;
    bus_rom[2] = 0x30; // IN0 A,(DSTAT)
    bus_rom[3] = 0xed;
    bus_rom[4] = 0x39;
    bus_rom[5] = 6; // OUT0 (TDR0),A
    SSCard bus_card(bus_rom.data(), 18'000'000);
    assert(!bus_card.data_bus_driven() && bus_card.interrupt_bus_byte() == 0xff);
    assert(bus_card.io_read(0x30) == 0xff && !bus_card.data_bus_driven());
    bus_card.processor().write_register(0x32, 0);
    bus_card.processor().write_register(0x36, 0);
    // Edge 6 comes at the end of each instruction. IN0 leaves its own last byte
    // ($30) on the bus, and OUT0 the byte that it writes, also to a register
    // inside the Z180.
    unsigned retired = 0;
    auto &bz = bus_card.processor();
    bz.set_cycle_observer([&](uint64_t, uint8_t, uint8_t edge, uint32_t, uint8_t) {
        if (edge != 6)
            return;
        auto state = bz.get_state();
        if (retired == 0) {
            assert(state.af >> 8 == 0x32);
            assert(bus_card.data_bus_driven() && bus_card.interrupt_bus_byte() == 0x30);
            state.af = 0x9900;
            bz.set_state(state);
        } else if (retired == 1)
            assert(bus_card.interrupt_bus_byte() == 0x99);
        ++retired;
    });
    bus_card.catch_up(100);
    assert(retired >= 2);
    bz.set_cycle_observer({});
    // No chip answers at this port, so the Z180's byte is on the bus.
    bus_card.io_write(0x1234, 0x99);
    assert(bus_card.io_read(0x30) == 0x99);
    // A write to the ROM also leaves its byte on the bus. Reading the
    // half-select latch ($40000) drives no data, so it gives that byte.
    bus_card.memory_write(0x60000, 0x42);
    assert(bus_card.memory_read(0x40000) == 0x42);
    bus_card.reset(0);
    assert(bus_card.data_bus_driven() && bus_card.interrupt_bus_byte() == 0x42);
    // Interrupt mode 0 executes the byte that is on the data bus, here NOP or
    // RST $38. It doesn't move the PC past an instruction.
    for (uint8_t byte : {uint8_t(0), uint8_t(0xff)}) {
        std::array<uint8_t, 0x20000> irq_rom{};
        SSCard irq_card(irq_rom.data(), 18'000'000);
        auto &z = irq_card.processor();
        z.write_register(0x32, 0);
        z.write_register(0x36, 0);
        auto st = z.get_state();
        st.iff1 = 1;
        st.sp = 0x4000;
        z.set_state(st);
        z.set_input(Z180::Input::INT0, true);
        // After the NOP comes the interrupt. Its byte must be on the bus before
        // then.
        unsigned count = 0;
        z.set_cycle_observer([&](uint64_t, uint8_t, uint8_t edge, uint32_t, uint8_t) {
            if (edge != 6)
                return;
            if (count == 0)
                irq_card.memory_write(0x60000, byte);
            else if (count == 1) {
                assert(z.get_state().pc == (byte ? 0x38 : 1));
                assert(z.get_state().sp == (byte ? 0x3ffe : 0x4000));
            }
            ++count;
        });
        irq_card.catch_up(100);
        assert(count >= 2);
    }
    // Z180 accesses to the port that exchanges data with the Apple ($A0). When
    // the Z180 selects the port, the card tells the Apple that it is done, but
    // the byte goes into the U3 Apple data-out latch only at the end of the
    // write. If the Apple accesses the card between the two, it must read the
    // new byte, and its own new byte must not change the one in the U2 Apple
    // data-in latch that the Z180 is reading.
    //
    // OMCR bit 5 (IOC) moves the select edge, so both settings are used. In a
    // third case the Z180's own registers are at $A0: a write then also goes to
    // the pins of the card. A read there doesn't take the byte from the latch,
    // so it is left out (UM0050 p. 44).
    for (bool read : {false, true})
    for (bool early : {false, true})
    for (bool internal : {false, true}) {
        if (read && internal)
            continue;
        std::array<uint8_t, 0x20000> rom{};
        const uint8_t code[] = {0x3e, 0x5a, 0xed, uint8_t(read ? 0x38 : 0x39), 0xa0, 0x76};
        std::copy(std::begin(code), std::end(code), rom.begin());
        // Find the time of the select edge in the first run. In the second one,
        // the Apple's access comes right after it.
        uint64_t select_half = 0, fall = 0;
        for (bool deliver : {false, true}) {
            // One host tick is one half-cycle of PHI.
            SSCard card(rom.data(), 36'000'000);
            auto &z = card.processor();
            z.write_register(0x32, 0);
            z.write_register(0x36, 0);
            z.write_register(0x3e, 0xc0 | (early ? 0x20 : 0));
            if (internal)
                z.write_register(0x3f, 0x80);
            card.io_write(0xa0, 0xa5);
            slot_bus_transfer_t command{0, 0xc0b0, 0x35, false};
            card.observe(command);
            assert(card.capture_state().pending);
            unsigned select = 0, data = 0;
            uint64_t data_half = 0;
            z.set_cycle_observer([&](uint64_t half, uint8_t, uint8_t edge, uint32_t address, uint8_t value) {
                if (address != 0xa0)
                    return;
                if (edge == (early ? 1 : 2)) {
                    ++select;
                    select_half = half;
                    assert(data == 0);
                    assert(card.output_latch() == 0xa5);
                }
                if (edge == 4) {
                    ++data;
                    data_half = half;
                    assert(value == (read ? 0x35 : 0x5a));
                    assert(card.output_latch() == (read ? 0xa5 : 0x5a));
                }
            });
            if (!deliver) {
                card.catch_up(100);
                assert(select == 1 && data == 1);
                assert(!card.capture_state().pending);
                fall = ((select_half + 13) / 14) * 14;
                continue;
            }
            // While the Z180 reads a byte, the Apple writes the next one. While
            // it writes, the Apple reads.
            slot_bus_transfer_t next{fall, 0xc0b2, 0x99, !read};
            assert(!card.observe(next));
            card.catch_up(fall);
            assert(select == 1 && data == 1);
            // At the PH0 fall the Apple reads the bus (Apple IIgs Technical
            // Note 68, Fig. 2). Here this is after the end of the Z180's write
            // (Zilog UM0050, Figs. 7-8).
            assert(data_half <= fall && z.half_cycles() >= fall && z.half_cycles() < fall + 17);
            // Make sure that the Apple's new access is not lost.
            assert(card.capture_state().pending);
            if (read)
                assert(card.capture_state().host_input == 0x99);
            else
                assert(next.driven && next.data == 0x5a);
        }
    }
    std::puts("PASS A0 select/data edges, Apple data latch handoff, next event and relocated internal writes in both IOC modes");
    std::puts("PASS HD cold FF, direct-fetch drive, internal I/O, warm reset and held-byte IM0");
    std::puts("PASS CCR speed-up/slow-down, instruction-boundary yield and HALT deadlines");
}
