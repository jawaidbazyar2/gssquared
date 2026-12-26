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

/** Host monitor calibration. Geometry fields match the crop in display.cpp. */
struct MonitorControls {
    static constexpr float kHueMin = -0.3f;
    static constexpr float kHueMax = 0.3f;
    static constexpr float kHueReset = 0.05f;
    static constexpr float kHueQuantum = 0.025f;

    static constexpr float kSatMin = 0.0f;
    static constexpr float kSatMax = 2.0f;
    static constexpr float kSatReset = 1.0f;
    static constexpr float kSatQuantum = 0.1f;

    static constexpr int32_t kHGeomMin = -40;
    static constexpr int32_t kHGeomMax = 40;
    static constexpr int32_t kVGeomMin = -16;
    static constexpr int32_t kVGeomMax = 16;
    static constexpr int32_t kGeomQuantum = 2;

    float hue = kHueReset;
    float saturation = kSatReset;
    int32_t hpos = 0;
    int32_t vpos = 0;
    int32_t hsize = 0;
    int32_t vsize = 0;
};
