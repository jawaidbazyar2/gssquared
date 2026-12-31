#pragma once

#include "ensoniq.hpp"

// IIgs Sound GLU CPU port. All times are 14M ticks. The CPU can change
// address, mode, and even direction while a transfer is in flight.
class DocBus {
public:
    uint8_t control = 0;
    uint8_t data = 0;       // byte fetched by the previous accepted read
    uint16_t address = 0;

    uint8_t read(unsigned port, uint64_t now, uint64_t next_slot) {
        settle(now);
        switch (port) {
            case 0: return control | 0x1f | (busy(now) ? 0x80 : 0);
            case 1:
                if (request(false, 0, now, next_slot)) cpu_data = data;
                return cpu_data;
            case 2: return address;
            default: return address >> 8;
        }
    }

    void write(unsigned port, uint8_t value, uint64_t now, uint64_t next_slot) {
        settle(now);
        switch (port) {
            case 0:
                if (pending && ((control ^ value) & 0x40)) {
                    // Dropping RAM enable during the write strobe can
                    // leave the byte in neither address space.
                    const auto left = edge - now;
                    if (writing && (control & 0x40) && left >= 2 && left <= 4) lost = true;
                    if (left >= 3) mode = value;
                }
                control = value & 0x7f;
                break;
            case 1:
                request(true, value, now, next_slot);
                break;
            case 2:
                // The low byte samples two 14M ticks before the high byte.
                // A later write cancels the pending increment, including carry.
                if (pending && edge - now >= 3) {
                    low = value;
                } else {
                    increment_at = 0;
                }
                address = (address & 0xff00) | value;
                break;
            case 3:
                address = (address & 0xff) | (value << 8);
                break;
        }
    }

    // Recheck after each CPU write: a mode change can redirect an in-flight
    // RAM write to the register file, including oscillator control or E1.
    bool can_arm_irq() const {
        if (!pending || !writing || (mode & 0x40) || lost) return false;
        const uint8_t reg = register_at(edge);
        return reg == 0xe1 || ((reg & 0xe0) == 0xa0 && (payload & 8));
    }

    bool busy(uint64_t now) const { return pending && now + 6 < edge; }

    // The address increment can outlive the transfer by three 14M ticks.
    // Once both have settled, only another CPU access can start work.
    bool needs_clock() const { return pending || increment_at != 0; }

    // Called after the DOC fetch for this slot, before the next oscillator.
    void clock_slot(ES5503 &chip, uint8_t *ram, uint64_t now) {
        settle(now);
        if (!pending || now < edge) return;
        pending = false;
        if (lost) {
            increment_at = 0;
            return;
        }
        const uint16_t addr = (address & 0xff00) | low;
        const uint8_t reg = register_at(now);
        if (writing) {
            if (capture_fetch) data = chip.bus_fetch();
            if (mode & 0x40) {
                ram[addr] = payload;
            } else {
                chip.write(reg, payload);
                last_register_write = now;
                last_register = reg;
            }
        } else if (mode & 0x40) {
            data = ram[addr];
        } else {
            data = chip.read(reg);
            // In the very next slot both the held register and the
            // oscillator fetch drive the bus. A zero on either wins.
            if (register_held(now)) data &= chip.bus_fetch();
        }
    }

private:
    uint64_t edge = 0;
    uint64_t increment_at = 0;
    uint64_t last_register_write = 0;
    uint8_t last_register = 0;
    uint8_t low = 0, mode = 0, payload = 0, cpu_data = 0;
    bool pending = false, writing = false;
    bool capture_fetch = false, lost = false;

    bool register_held(uint64_t now) const {
        return last_register_write && now - last_register_write == 16;
    }

    uint8_t register_at(uint64_t now) const {
        return register_held(now) ? last_register : low;
    }

    void settle(uint64_t now) {
        if (increment_at && now >= increment_at) {
            ++address;
            increment_at = 0;
        }
    }

    bool request(bool write, uint8_t value, uint64_t now, uint64_t next_slot) {
        // The slot's address strobe precedes its final data edge by 7 ticks.
        // Auto-increment and re-arm occur 20 master clocks (10 ticks) after
        // that strobe. A second access cannot enqueue another transfer.
        if (pending) {
            const auto left = edge - now;
            if (write && left >= 3) {
                capture_fetch = !writing && left <= 7;
                writing = true;
                payload = value;
            } else if (!write && writing) {
                // RAM holds its write enable one 7M cycle longer.
                if (left >= ((mode & 0x40) ? 3 : 5)) {
                    writing = false;
                    return true;
                }
            }
            return false;
        }
        if (edge && now < edge + 3) return false;
        edge = next_slot;
        if (edge < now + 8) edge += 16;
        pending = true;
        writing = write;
        payload = value;
        mode = control;
        low = address;
        increment_at = (control & 0x20) ? edge + 3 : 0;
        capture_fetch = lost = false;
        return true;
    }
};
