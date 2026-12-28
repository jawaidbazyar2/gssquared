/*
 *   Second Sight's U7 Lattice ispLSI1016 chip, which watches the Apple bus. A
 *   write to video memory becomes a copy (CATCH). An access to a display soft
 *   switch or to a command register of the card becomes an event for the
 *   firmware. All other accesses are ignored.
 *
 *   SSCard calls transfer() to decode an Apple access, and phase() at each edge
 *   of PH0 and of the Z180's acknowledgement (ACK). A write's byte goes into
 *   the U2 Apple data-in latch. From there the U17 copy controller writes it to
 *   the card's SRAM, or the firmware reads it as the byte of an event. U7 also
 *   keeps the low address byte of an event for the firmware (ports $A6 and
 *   $A7).
 *
 *   This model has no delays inside the chip, because the equations don't give
 *   them.
 *
 *   Sources: Apple IIgs Technical Note 68, Mega II Select/Bank 0 sections;
 *   Second Sight manual and Jawaid Bazyar's ROM_BEEF.asm Reset and event
 *   handlers, https://github.com/jawaidbazyar2/secondsight . Capture equations
 *   and analysis: https://github.com/Webifi/second-sight-reference,
 *   data/lattice/Lattice_original-BE8C.ldf, data/lattice/Lattice_v2.0.ldf and
 *   docs/04-capture-logic.md.
 */

#pragma once

#include <cstdint>
#include "mmus/slot_bus.hpp"

struct ss_capture_result_t {
    bool copy = false;  // Copy this write's byte to the card's SRAM.
    bool bank = false;  // SRAM bank of the copy: false main, true auxiliary.
    bool event = false; // Tell the firmware about this access.
    bool drive = false; // Answer this Apple read from the U3 Apple data-out latch.
};

class SSCapture {
public:
    // Versions of the chip's equations. BE8C is the original. V2 is version 2.0
    // (BBB1), which corrects the bank of some copies and adds an event for the
    // IIgs border color ($C034).
    enum class LatticeMap { BE8C, V2 };
    LatticeMap lattice_map;
    explicit SSCapture(LatticeMap map = LatticeMap::BE8C) : lattice_map(map) {}

    // Set by the firmware at port $A1. mode_d3 (bit 3): the Apple is a IIgs, so
    // use its bank signal M2B0, its soft switches and the complete Super Hi-Res
    // screen. copy_inhibit (bit 2): copy no writes.
    bool mode_d3 = false;
    bool copy_inhibit = false;
    // M2B0 of the current access. Because the Apple drives M2B0 only at the
    // start of a cycle, the chip keeps it until the end.
    bool bank_held = false;
    // Apple soft switches HIRES, PAGE2, RAMWRT and 80STORE, as the chip last
    // saw them.
    bool hires = false;
    bool page2 = false;
    bool ramwrt = false;
    bool store80 = false;
    // IRQ_PENDING: an event waits for the firmware.
    bool pending = false;
    // One bit for each 4 KiB of $2000-$9FFF: the Apple has written there since
    // the firmware last read the bit (ports $A4 and $A5). Only these parts of
    // the Super Hi-Res screen are drawn again by the firmware.
    uint8_t bands = 0;
    // Bit in bands for the write that is on the bus now. It is set for as long
    // as PH0 is high, so a read of $A4 or $A5 in that time can't clear it
    // (data/lattice/Lattice_v2.0.ldf, lines 576-582 and 634-640).
    uint8_t window_bands = 0;
    // Low address byte of the last event, and the byte in the U2 Apple data-in
    // latch.
    uint8_t event_address = 0;
    uint8_t host_input = 0;

    // How the chip holds the Apple while an event waits for the firmware.
    // Another copy or event ends run, and that sets stall: RDY is low. After
    // the firmware's ACK, run comes back while PH0 is low and stall ends while
    // PH0 is high. At the next PH0 fall the Apple's access ends. event_latch is
    // set from the event to the ACK. Both versions have the same equations
    // here: data/lattice/Lattice_original-BE8C.ldf, lines 424-445, and
    // data/lattice/Lattice_v2.0.ldf, lines 479-500.
    bool run = true, stall = false, event_latch = false;
    // True while ADIN or CATCH, the two latch signals of phase(), is active.
    bool data_in_active = false, catch_active = false;

    // What changed at an edge. copy: CATCH ended, so the U17 copy controller
    // must write a byte. event: a new event. interrupt: pending changed, and
    // with it the Z180's INT1 and DREQ1 inputs.
    struct Edge {
        bool copy = false;
        bool event = false;
        bool interrupt = false;
    };

    // Calculate the chip's outputs after an edge of PH0 or ACK. t: access on
    // the slot. decode: result of transfer() for it.
    Edge phase(const slot_bus_transfer_t &t, const ss_capture_result_t &decode, bool ph0, bool ack) {
        const bool old_event = event_latch, old_pending = pending;
        // Each equation can use the results of others, so calculate all of them
        // from the same state, again and again, until none changes.
        for (;;) {
            const bool next_run = (!pending && !ack && !ph0) || (!pending && run) ||
                                  (!decode.event && run && !decode.copy) || (run && !decode.copy && !ph0);
            const bool next_pending = (!ack && pending) || (!ack && !ph0 && event_latch);
            const bool next_stall = !run || (!ph0 && stall);
            const bool next_event = (event_latch && !ack && !ph0) || (event_latch && !pending && !ack) ||
                                    (!pending && run && ph0 && decode.event);
            if (next_run == run && next_pending == pending && next_stall == stall && next_event == event_latch)
                break;
            run = next_run;
            pending = next_pending;
            stall = next_stall;
            event_latch = next_event;
        }
        // When ADIN (data_in) ends, the U2 Apple data-in latch loads. When
        // CATCH (copy) ends, a copy starts. CATCH also comes while run is
        // false, but ADIN doesn't: a write that RDY holds can thus copy the
        // byte that is still in the latch. In the equations both pins are
        // active low (data/lattice/Lattice_original-BE8C.ldf, blocks A7/A2).
        //
        // CATCH also needs M2B0 low while PH0 is high. At that time the Apple
        // doesn't drive M2B0 (Apple IIgs Technical Note 68, Fig. 1), and it is
        // not known what pulls it low on the card (second-sight-reference
        // docs/04-capture-logic.md, "Copying video writes"). This model takes
        // it as low.
        const bool data_in = ph0 && ((decode.copy && run) || (!t.read && event_latch));
        const bool copy = ph0 && decode.copy;
        if (data_in_active && !data_in) host_input = t.data;
        Edge edge{catch_active && !copy, !old_event && event_latch, old_pending != pending};
        if (edge.event) event_address = t.address;
        window_bands = copy ? band_bit(t.address) : 0;
        bands |= window_bands;
        data_in_active = data_in;
        catch_active = copy;
        return edge;
    }

    void power_on() { *this = SSCapture(lattice_map); }
    // Called when the firmware writes data to port $A1.
    void configure(uint8_t data) {
        copy_inhibit = data & 4;
        mode_d3 = data & 8;
        if (!mode_d3)
            bank_held = false;
    }

    // True if transfer() can do anything with an access, in any mode. SSCard
    // skips all other accesses: they would only change bank_held, and the next
    // access sets that again.
    static bool uses(const slot_bus_transfer_t &t) {
        const uint16_t a = t.address;
        if ((a & 0xff00) != 0xc000)
            return !t.read && ((a >= 0x0400 && a < 0x0c00) || (a >= 0x2000 && a < 0xa000));
        switch (a & 0xff) {
        case 0x00: case 0x01: case 0x04: case 0x05:
        case 0x0c: case 0x0d: case 0x0e: case 0x0f:
        case 0x22: case 0x29: case 0x2b: case 0x34:
        case 0x7e: case 0x7f:
            return !t.read;
        case 0x50: case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57:
        case 0x5e: case 0x5f: case 0x68:
            return true;
        default:
            return (a & 0xf0) == 0xb0;
        }
    }

    // Decode an Apple access and update the soft switches that the chip
    // follows. Its copy or event comes later, with the PH0 edges in phase().
    ss_capture_result_t transfer(const slot_bus_transfer_t &t) {
        // Value from the start of the cycle, because the Apple doesn't drive
        // M2B0 while PH0 is high (Apple IIgs Technical Note 68, Fig. 1).
        bank_held = mode_d3 && t.m2b0;
        const uint16_t a = t.address;
        const bool c0 = (a & 0xff00) == 0xc000;
        ss_capture_result_t result;
        // Text pages and hires pages. On a IIgs also $6000-$9FFF of bank $E1,
        // the rest of the Super Hi-Res screen. BE8C doesn't copy that part
        // while RAMWRT is on.
        result.copy = !t.read && !copy_inhibit &&
                      ((a >= 0x0400 && a < 0x0c00) || (a >= 0x2000 && a < 0x6000) ||
                       (a >= 0x2000 && a < 0xa000 && mode_d3 &&
                        (lattice_map == LatticeMap::V2 ? (bank_held || ramwrt) : (bank_held != ramwrt))));
        // $C00C-$C00F 80-column text and font, $C050-$C057 graphics, mixed,
        // page and resolution, $C05E/$C05F double resolution, $C07E/$C07F
        // IOUDIS, $C0B0-$C0B7 card commands. On a IIgs also $C022 text color,
        // $C029 video mode, $C02B monochrome and, only in V2, $C034 border
        // color. With 80STORE on, $C054/$C055 select memory and not the page on
        // the screen.
        result.event =
            c0 && ((a >= 0xc050 && a <= 0xc053) || (a >= 0xc054 && a <= 0xc055 && !store80) ||
                   (a >= 0xc056 && a <= 0xc057) || (a >= 0xc05e && a <= 0xc05f) || (a >= 0xc0b0 && a <= 0xc0b7) ||
                   (!t.read &&
                    ((a >= 0xc00c && a <= 0xc00f) || a == 0xc07e || a == 0xc07f ||
                     (mode_d3 && (a == 0xc022 || a == 0xc029 || a == 0xc02b || (lattice_map == LatticeMap::V2 && a == 0xc034))))));
        result.drive = c0 && t.read && (a & 0xf0) == 0xb0;
        // $C068, the IIgs State Register, sets PAGE2 and RAMWRT together (Apple
        // IIgs Technical Note 68).
        if (c0) {
            if (a == 0xc056 || a == 0xc057)
                hires = a & 1;
            if (a == 0xc054 || a == 0xc055)
                page2 = a & 1;
            if (!t.read && (a == 0xc004 || a == 0xc005))
                ramwrt = a & 1;
            if (!t.read && (a == 0xc000 || a == 0xc001))
                store80 = a & 1;
            if (a == 0xc068) {
                page2 = t.data & 0x40;
                ramwrt = t.data & 0x10;
            }
        }
        if (lattice_map == LatticeMap::V2) {
            // Same rule as in the Apple. With 80STORE on, PAGE2 selects the
            // bank of text page 1 and, with HIRES on, of hires page 1. RAMWRT
            // selects the bank of all other addresses.
            const bool page1 = (a >= 0x0400 && a < 0x0800) || (hires && a >= 0x2000 && a < 0x4000);
            result.bank = bank_held || (store80 && page1 ? page2 : ramwrt);
        } else {
            // BE8C doesn't look at the address, so some copies go to the wrong
            // bank (second-sight-reference docs/04-capture-logic.md, "Bank
            // tracking").
            result.bank = (bank_held && mode_d3 && !ramwrt) || (!bank_held && page2 && store80) ||
                          (!bank_held && ramwrt && !store80) || (!bank_held && mode_d3 && ramwrt && !hires);
        }
        return result;
    }

    // What the firmware reads at ports $A4-$A7. $A4 and $A5 give the low and
    // high four bits of bands and clear them. $A6 and $A7 give the low and high
    // four bits of event_address. Only data bits 0-3 are driven by the chip;
    // the others keep the last byte on the bus.
    uint8_t status(unsigned port, uint8_t bus) {
        uint8_t nibble = 0;
        switch (port & 7) {
        case 4:
            nibble = bands & 15;
            bands &= 0xf0 | window_bands;
            break;
        case 5:
            nibble = bands >> 4;
            bands &= 0x0f | window_bands;
            break;
        case 6:
            nibble = event_address & 15;
            break;
        case 7:
            nibble = event_address >> 4;
            break;
        }
        return (bus & 0xf0) | nibble;
    }

private:
    // Bit in bands for a write to address; 0 outside $2000-$9FFF.
    static uint8_t band_bit(uint16_t address) {
        return address >= 0x2000 && address < 0xa000 ? uint8_t(1 << ((address - 0x2000) >> 12)) : 0;
    }
};
