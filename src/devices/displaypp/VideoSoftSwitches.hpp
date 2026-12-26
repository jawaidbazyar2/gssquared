/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <cstdint>

// Graphics vs Text, C050 / C051
typedef enum {
    TEXT_MODE = 0,
    GRAPHICS_MODE = 1,
} display_mode_t;

// Full screen vs split screen, C052 / C053
typedef enum {
    FULL_SCREEN = 0,
    SPLIT_SCREEN = 1,
} display_split_mode_t;

// Lo-res vs Hi-res, C056 / C057
typedef enum {
    LORES_MODE = 0,
    HIRES_MODE = 1,
} display_graphics_mode_t;

typedef enum {
    DISPLAY_PAGE_1 = 0,
    DISPLAY_PAGE_2,
    NUM_DISPLAY_PAGES
} display_page_number_t;

// Immediate display settings. The scanner applies its own timing delays.
struct VideoSoftSwitches {
    display_mode_t mode = TEXT_MODE;
    display_split_mode_t split = FULL_SCREEN;
    display_graphics_mode_t graphics = LORES_MODE;
    display_page_number_t page = DISPLAY_PAGE_1;

    bool store80 = false;
    bool col80 = false;
    bool altcharset = false;
    bool an3 = true;  // $C05F ON at construction. Pre-IIgs RESET selects $C05E OFF.

    // IIgs
    uint8_t new_video = 0x01;
    uint8_t text_color = 0xF0;
    uint8_t border_color = 0x00;
    uint8_t langsel = 0x00;
    bool monochrome = false;
};
