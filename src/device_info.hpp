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
 * Extra key allowed in a card's [[cards]] entry (.gs2 file). values lists the
 * accepted text, default first. Without values, any text is accepted and only
 * the card checks it.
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
 * model_of is the ID of the first model, set on the second model of a card.
 * Both use the same I/O addresses, so multipleInstances counts them as one.
 * properties lists the card's extra keys and ends with a null key.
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

/** Lookup by card type and key. Returns nullptr if the card type has no such property. */
const CardProperty_t *get_card_property(device_id id, const std::string& key);
