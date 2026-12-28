/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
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
#include <string>

#include "Device_ID.hpp"
#include "PlatformIDs.hpp"

/**
 * A property that a card type adds to its [[cards]] entry. It takes one of
 * values, and the first is the default. A property without values holds text
 * that only the card reads.
 */
struct CardProperty_t {
    const char *key;
    const char *values[4];

    /** Index of value in values, or -1. */
    int index_of(const std::string& value) const;
};

/**
 * Placement / identity metadata for a device.
 * slots_allowed == 0 means motherboard / non-slot (not assignable via [[cards]]).
 * Otherwise bit N set means slot N is allowed.
 * model_of names the card that this device is another model of. The two answer
 * the same ports, so multipleInstances counts them as one card.
 * properties ends with an empty key.
 */
struct DeviceInfo_t {
    device_id id;
    const char *name;
    bool multipleInstances;
    uint8_t slots_allowed;
    PlatformFlags_t platform_flags;
    device_id model_of = DEVICE_ID_NONE;
    const CardProperty_t *properties = nullptr;
};

/** Lookup by device_id. Returns nullptr for DEVICE_ID_NONE / out of range. */
const DeviceInfo_t *get_device_info(device_id id);

/** Lookup by card type and key. Returns nullptr when the card type has no such property. */
const CardProperty_t *get_card_property(device_id id, const std::string& key);
