/*
 *   Copyright (c) 2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <cstdint>

// Pure Phasor GAL and AY-bus equations.  Keeping these definitions free of
// emulator state makes the production decoder directly testable.
namespace PhasorLogic {

inline constexpr uint8_t kModeMockingboard = 0;
inline constexpr uint8_t kModePhasor = 5;
inline constexpr uint8_t kModeEchoPlus = 7;

// Index 0 is side A ($Cn10), index 1 is side B ($Cn80).
inline constexpr uint8_t kViaLow = 0;
inline constexpr uint8_t kViaHigh = 1;

constexpr bool isMockingboard(uint8_t mode) {
    return mode == kModeMockingboard;
}

constexpr bool isPhasorNative(uint8_t mode) {
    return mode == kModePhasor;
}

constexpr bool isEchoPlus(uint8_t mode) {
    return mode == kModeEchoPlus;
}

constexpr bool isExtended(uint8_t mode) {
    return isPhasorNative(mode) || isEchoPlus(mode);
}

constexpr bool ssiVisible(uint8_t mode) {
    return isMockingboard(mode) || isPhasorNative(mode);
}

constexpr uint16_t modeSwitchBase(uint8_t slot) {
    return static_cast<uint16_t>(0xC080u +
                                 static_cast<uint16_t>(slot) * 0x10u);
}

// A3 clears the mode latch before A2..A0 are ORed into it.
constexpr uint8_t updateModeLatch(uint8_t current, uint16_t address) {
    const uint8_t low_nibble = static_cast<uint8_t>(address & 0x0F);
    const uint8_t retained = (low_nibble & 0x08) ? 0 : current;
    return static_cast<uint8_t>(retained | (low_nibble & 0x07));
}

struct ViaHits {
    bool high;
    bool low;
};

constexpr ViaHits decodeViaHits(uint8_t mode, uint8_t offset) {
    if (isMockingboard(mode)) {
        return {(offset & 0x80) != 0, (offset & 0x80) == 0};
    }
    if (isPhasorNative(mode)) {
        return {(offset & 0x80) != 0, (offset & 0x10) != 0};
    }
    if (isEchoPlus(mode)) {
        return {true, false};
    }
    return {false, false};
}

constexpr bool viaHit(ViaHits hits, uint8_t via) {
    return via == kViaHigh ? hits.high : hits.low;
}

struct SsiSelects {
    bool primary;
    bool secondary;
};

constexpr SsiSelects decodeSsiWrites(uint8_t mode, uint8_t offset) {
    if (!ssiVisible(mode)) return {false, false};
    return {(offset & 0x40) != 0, (offset & 0x20) != 0};
}

// VIA ORB is register 0 and DDRB is register 2. Either write can change the
// effective PB control pins because input-configured bits are pulled high.
// In particular, changing DDRB alone can assert or release active-low PB2.
constexpr bool ayControlPinsChanged(uint8_t via_register) {
    return via_register == 0x00 || via_register == 0x02;
}

struct AySelection {
    bool primary;
    bool secondary;
};

struct AyRoute {
    bool reset;
    bool drive_primary;
    bool drive_secondary;
    AySelection next_selection;
};

// The second address strobe loads both address latches. The first alone
// drops the secondary selection. See AppleWin issue 1192, tests A-F.
constexpr AyRoute decodeAyRoute(uint8_t mode, uint8_t via, uint8_t pb,
                                AySelection selection) {
    const bool reset = (pb & 0x04) == 0;
    const bool latch = (pb & 0x07) == 0x07;
    const bool transfer = (pb & 0x04) != 0 &&
                          ((((pb >> 1) ^ pb) & 0x01) != 0);
    const bool primary_cs = (pb & 0x10) == 0;
    const bool secondary_cs = (pb & 0x08) == 0;

    if (reset) return {true, true, true, {false, false}};

    bool drive_primary = false;
    bool drive_secondary = false;
    if (isMockingboard(mode)) {
        // A plain Mockingboard has one AY per VIA and no chip-select GAL.
        drive_primary = true;
    } else if (isPhasorNative(mode)) {
        drive_primary = latch ? (primary_cs || secondary_cs)
                              : (transfer && primary_cs && selection.primary);
        drive_secondary = latch ? secondary_cs
                                : (transfer &&
                                   (primary_cs || secondary_cs) &&
                                   selection.secondary);
    } else if (isEchoPlus(mode) && via == kViaHigh) {
        drive_primary = latch ? (primary_cs || secondary_cs) : primary_cs;
        drive_secondary = latch ? secondary_cs
                                : (transfer &&
                                   (secondary_cs ||
                                    (primary_cs && selection.secondary)));
    }

    AySelection next = selection;
    if (isExtended(mode) && latch) {
        if (secondary_cs) {
            // The secondary-select latch command is observed by both AYs.
            next = {true, true};
        } else if (primary_cs) {
            next = {true, false};
        }
    }

    return {false, drive_primary, drive_secondary, next};
}

constexpr uint8_t combineAyRead(bool primary_drove, uint8_t primary_data,
                                bool secondary_drove, uint8_t secondary_data) {
    if (!primary_drove && !secondary_drove) return 0xFF;
    return static_cast<uint8_t>((primary_drove ? primary_data : 0) |
                                (secondary_drove ? secondary_data : 0));
}

} // namespace PhasorLogic
