#pragma once

#include <cstdint>

// Asynchronous IWM output. The CPU can overwrite the pending byte until
// the next transfer. Only a new write session clears a missed transfer.
class IWMWriteShift {
    uint8_t buffer = 0;
    uint8_t shift = 0;
    uint8_t remaining = 0;
    bool pending = false;
    bool shifting = false;
    bool underrun = false;

public:
    uint8_t handshake() const {
        // IIgs Probe 2: D7 = empty, D6 = no underrun, D5..0 read high.
        return 0x3f | (pending ? 0 : 0x80) | (underrun ? 0 : 0x40);
    }

    void load(uint8_t data) {
        buffer = data;
        pending = true;
    }

    template<class Drive>
    void advance(Drive& drive, uint64_t cells) {
        while (cells) {
            if (!remaining) {
                shifting = pending;
                if (!pending) {
                    // The divider keeps running even with no data. Skip idle
                    // cells in bulk, retaining the phase of the next load.
                    underrun = true;
                    remaining = (8 - (cells & 7)) & 7;
                    drive.tick_no_write(cells);
                    return;
                }
                shift = buffer;
                pending = false;
                remaining = 8;
            }
            if (shifting) {
                drive.write_pulse(shift >> 7);
                shift <<= 1;
            } else {
                drive.tick_no_write();
            }
            --remaining;
            --cells;
        }
    }
};
