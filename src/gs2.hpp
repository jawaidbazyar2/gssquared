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
#include <string>

/* Address types */
typedef uint8_t zpaddr_t;
typedef uint16_t absaddr_t;

/* Data bus types */
typedef uint8_t byte_t;
typedef uint16_t word_t;
typedef uint8_t opcode_t;

typedef struct gs2_app_t {
    std::string pref_path;
    bool console_mode = false;
   /*  bool disk_accelerator = false; */
    bool sleep_mode = false;
    // When true, enable the CRT post-process shader when guest emulation starts
    // (same effect as pressing F7 with the shader off).
    bool crt_shader_at_boot = false;
    bool hdr = false; // experimental macOS AppleColor EDR presentation
    /** Decode composite/monochrome video on the CPU even when the GPU NTSC shader is available. */
    bool ntsc_cpu = false;
    bool right_mouse_accelerate = true;
    /** Skip QuitModal / dirty-disk prompts on SDL_EVENT_QUIT (tests / --no-quit-confirm). */
    bool no_quit_confirm = false;
    /** After HLT_USER / shutdown, exit the process instead of returning to the selector. */
    bool force_app_exit = false;
    uint32_t menu_event_type = 0;
    bool modal_tracking = false;  // true while macOS menu/resize modal loop owns the run loop
} gs2_app_t;

extern gs2_app_t gs2_app_values;

typedef enum {
    SLOT_NONE = -1,
    SLOT_0 = 0,
    SLOT_1 = 1,
    SLOT_2 = 2,
    SLOT_3 = 3,
    SLOT_4 = 4,
    SLOT_5 = 5,
    SLOT_6 = 6,
    SLOT_7 = 7,
    NUM_SLOTS = 8
} SlotType_t;
