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

#include "gs2.hpp"
#include "cpu.hpp"
#include "computer.hpp"

// TODO: get these from the display subsystem. Maybe even query the window.
#define WINDOW_WIDTH 1120
#define WINDOW_HEIGHT 768

#define GAME_STROBE  0xC040
#define GAME_SWITCH_0 0xC061
#define GAME_SWITCH_1 0xC062
#define GAME_SWITCH_2 0xC063
#define GAME_ANALOG_0 0xC064
#define GAME_ANALOG_1 0xC065
#define GAME_ANALOG_2 0xC066
#define GAME_ANALOG_3 0xC067
#define GAME_ANALOG_RESET 0xC070

#define GAME_AN0_OFF 0xC058
#define GAME_AN0_ON  0xC059
#define GAME_AN1_OFF 0xC05A
#define GAME_AN1_ON  0xC05B
#define GAME_AN2_OFF 0xC05C
#define GAME_AN2_ON  0xC05D
#define GAME_AN3_OFF 0xC05E
#define GAME_AN3_ON  0xC05F

#define MAX_GAMEPAD_COUNT 2

struct computer_t;

typedef struct gamepad_state {
    SDL_JoystickID id;
    SDL_Gamepad *gamepad;    
} gamepad_state_t;


/**
 * @struct JoystickValues
 * @brief Structure to hold joystick coordinate values
 */
 struct JoystickValues {
    int x;
    int y;
};

typedef enum joystick_mode {
    JOYSTICK_APPLE_GAMEPAD = 0,
    JOYSTICK_APPLE_MOUSE,
    JOYSTICK_ATARI_DPAD,
    //JOYSTICK_ATARI_KEYPAD,
    //PADDLES_XXXX,
    NUM_JOYSTICK_MODES
} joystick_mode_t;

// Sirius Joyport physical Controller Select switch.
typedef enum joyport_select {
    JOYPORT_SELECT_LEFT = 0,
    JOYPORT_SELECT_CENTER,
    JOYPORT_SELECT_RIGHT,
} joyport_select_t;

typedef struct gamec_state_t {
    joystick_mode_t joystick_mode = JOYSTICK_APPLE_GAMEPAD;

    int game_switch[3];

    uint64_t game_input_trigger[4];

    // CPU cycles after last_reset before Joyport polarity/mux is enabled.
    // ~100ms @ 1MHz on II/IIe; ~200ms @ 2.8MHz on IIgs (ROM self-test is slower).
    uint64_t joyport_suspend_cycles = 100000;

    int mouse_paddle_x = 128, mouse_paddle_y = 128;
    int mouse_wheel_pos_0; // only one wheel per mouse.
    int paddle_flip_01;

    gamepad_state gps[MAX_GAMEPAD_COUNT];   

    uint8_t annunciators[4] = {0, 0, 0, 0};

    int is_ii_or_iiplus = 0;
    int is_ii_or_iiplus_or_iie = 0;

    EventQueue *event_queue;
    MMU_II *mmu;
    NClock *clock;
    computer_t *computer;

    JoystickValues last_jv = {0, 0};
} gamec_state_t;

void init_mb_game_controller(computer_t *computer, SlotType_t slot);

void set_joystick_mode(gamec_state_t *gp_d, joystick_mode_t mode);
joystick_mode_t get_joystick_mode(gamec_state_t *gp_d);

void set_joyport_select(gamec_state_t *gp_d, joyport_select_t select);
joyport_select_t get_joyport_select();
const char *get_joyport_select_name(joyport_select_t select);
