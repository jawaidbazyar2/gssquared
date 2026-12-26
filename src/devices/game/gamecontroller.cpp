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

/**
 * "Game Controller" or "Game Input"
 * 
 */
#include "util/KeyboardEvents.hpp"
#include <cmath>
#include <algorithm>

#include <SDL3/SDL.h>
#include "SDL3/SDL_keyboard.h"
#include "SDL3/SDL_keycode.h"
#include "gs2.hpp"
#include "cpu.hpp"
#include "debug.hpp"
#include "devices/game/gamecontroller.hpp"
#include "devices/game/mousewheel.hpp"
#include "util/applekeys.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "util/DebugFormatter.hpp"
#include "util/printf_helper.hpp"
#include "util/SystemSettings.hpp"

#include <cstdint>

/**
 * this is a relatively naive implementation of game controller,
 * translating mouse position inside the emulator window, to the paddle/joystick
 * inputs. This may not be the easiest thing to control.
 */

/**
 * Paddle axes are NE558 one-shots (Apple IIe Tech Note #6; MAME PR 8504).
 * A $C070 strobe restarts an axis only after that axis has expired.
 * A running axis is left alone. Each axis is independent, so a second
 * read of a longer axis can return early.
 *
 * game_input_trigger[] is the 14 MHz cycle when the axis expires.
 * Bit 7 of $C064–$C067 stays set until then. Full scale is ~3 ms.
 */

// and scaled for 14M cycles
#define GAME_INPUT_DECAY_TIME (2805*14)

namespace {

// SW0 / SW2 (pad0 / pad1): EAST, NORTH, LEFT_SHOULDER
constexpr SDL_GamepadButton kApplePadButtons0[] = {
    SDL_GAMEPAD_BUTTON_EAST,
    SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER,
};
// SW1 (pad0): SOUTH, WEST, RIGHT_SHOULDER
constexpr SDL_GamepadButton kApplePadButtons1[] = {
    SDL_GAMEPAD_BUTTON_SOUTH,
    SDL_GAMEPAD_BUTTON_WEST,
    SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
};

inline bool paddles_report_disconnected(const gamec_state_t *ds) {
    return ds->joystick_mode == JOYSTICK_APPLE_GAMEPAD
        && ds->gps[0].gamepad == nullptr
        && SystemSettings::instance().disconnected_when_no_gamepad();
}

inline uint64_t paddle_trigger_at(gamec_state_t *ds, int apple_0_255) {
    return ds->clock->get_c14m()
         + (GAME_INPUT_DECAY_TIME * apple_0_255) / 255;
}

// Restart one axis. A finite timer still running is not retriggerable.
// UINT64_MAX is the open-input sentinel (no pot), not a timing cycle, so a
// later real position — or another open strobe — may replace it.
inline void arm_paddle_axis(gamec_state_t *ds, int axis, uint64_t trigger_at) {
    uint64_t current = ds->game_input_trigger[axis];
    if (current == UINT64_MAX || current <= ds->clock->get_c14m()) {
        ds->game_input_trigger[axis] = trigger_at;
    }
}

inline uint8_t bit7_with_float(gamec_state_t *ds, bool pressed) {
    return (pressed ? 0x80 : 0x00) | (ds->mmu->floating_bus_read() & 0x7F);
}

// Real Joyport holds PB0/PB1 active after reset and trips self-test; suspend mux until past that window.
inline bool joyport_active(const gamec_state_t *ds) {
    return ds->joystick_mode == JOYSTICK_ATARI_DPAD
        && ds->clock->get_cycles() > ds->computer->last_reset + ds->joyport_suspend_cycles;
}

// Controller Select: Left=JS1, Right=JS2, Center=AN0 (on=JS1, off=JS2).
// Missing gps[1] falls back to gps[0] so one host pad mirrors onto both ports.
inline int joyport_selected_index(const gamec_state_t *ds) {
    int idx;
    switch (get_joyport_select()) {
        case JOYPORT_SELECT_LEFT:
            idx = 0;
            break;
        case JOYPORT_SELECT_RIGHT:
            idx = 1;
            break;
        case JOYPORT_SELECT_CENTER:
        default:
            idx = ds->annunciators[0] ? 0 : 1;
            break;
    }
    if (ds->gps[idx].gamepad) {
        return idx;
    }
    return 0;
}

inline SDL_Gamepad *joyport_selected_pad(const gamec_state_t *ds) {
    return ds->gps[joyport_selected_index(ds)].gamepad;
}

template <size_t N>
bool gamepad_any_button(SDL_Gamepad *pad, const SDL_GamepadButton (&buttons)[N]) {
    for (size_t i = 0; i < N; i++) {
        if (SDL_GetGamepadButton(pad, buttons[i])) {
            return true;
        }
    }
    return false;
}

template <size_t N>
int sample_apple_gamepad_switch(gamec_state_t *ds, int pad_index,
                                const SDL_GamepadButton (&buttons)[N],
                                int absent_value) {
    if (ds->gps[pad_index].gamepad == nullptr) {
        return absent_value;
    }
    return gamepad_any_button(ds->gps[pad_index].gamepad, buttons) ? 1 : 0;
}

}  // namespace

/**
 * @brief Converts modern circular joystick values to Apple II square joystick range
 * @param x Raw X input from modern joystick (-32767 to 32767)
 * @param y Raw Y input from modern joystick (-32767 to 32767)
 * @return JoystickValues Apple II compatible values {x: 0-255, y: 0-255}
 */
JoystickValues convertJoystickValues(int32_t x, int32_t y) {
    // was told to ignore very small values as on some joysticks center can be off and there can be noise.
    if (std::abs(x) < 1000) {
        x = 0;
    }
    if (std::abs(y) < 1000) {
        y = 0;
    }
    // Normalize input values to range [-1, 1]
    double xNorm = static_cast<double>(x) / 32767.0;
    double yNorm = static_cast<double>(y) / 32767.0;
    
    // Calculate the length of the vector (distance from center)
    double length = std::sqrt(xNorm * xNorm + yNorm * yNorm);
    
    // If length is 0 or very small, return center position
    if (length < 0.0001) {
        return {128, 128}; // Center of Apple II range
    }
    
    // Normalize to unit vector
    double xUnit = xNorm / length;
    double yUnit = yNorm / length;
    
    double xSquare, ySquare;
    
    // Find the maximum scale factor to map to a square
    // The maximum scale is determined by which component (x or y) will hit the boundary first
    double scale = 1.0 / std::max(std::abs(xUnit), std::abs(yUnit));
    
    // Scale the unit vector by our scale factor and by the original length
    // This maintains the proportional distance from center
    xSquare = xUnit * scale * std::min(length, 1.0);
    ySquare = yUnit * scale * std::min(length, 1.0);
    
    // Scale and shift to Apple II range (0-255)
    int xApple = static_cast<int>(std::round((xSquare + 1.0) * 128));
    int yApple = static_cast<int>(std::round((ySquare + 1.0) * 128));
    
    // Clamp values to ensure they're within 0-255 range
    return {
        std::clamp(xApple, 0, 255),
        std::clamp(yApple, 0, 255)
    };
}

uint8_t strobe_game_inputs(void *context, uint32_t address) {
    gamec_state_t *ds = (gamec_state_t *)context;

    if (ds->joystick_mode == JOYSTICK_APPLE_MOUSE) {
        // Keep the last guest position while the pointer is over the OSK.
        if (!keyboard_events::has_mouse_focus()) {
            float mouse_x, mouse_y;
            SDL_GetMouseState(&mouse_x, &mouse_y);
            ds->mouse_paddle_x = std::clamp(static_cast<int>(std::round(mouse_x / WINDOW_WIDTH * 255)), 0, 255);
            ds->mouse_paddle_y = std::clamp(static_cast<int>(std::round(mouse_y / WINDOW_HEIGHT * 255)), 0, 255);
        }
        int x = ds->mouse_paddle_x, y = ds->mouse_paddle_y;
        if (ds->paddle_flip_01) {
            arm_paddle_axis(ds, 0, paddle_trigger_at(ds, 255 - y));
            arm_paddle_axis(ds, 1, paddle_trigger_at(ds, 255 - x));
        } else {
            arm_paddle_axis(ds, 0, paddle_trigger_at(ds, x));
            arm_paddle_axis(ds, 1, paddle_trigger_at(ds, y));
        }
        if (DEBUG(DEBUG_GAME)) fprintf(stdout, "Strobe game inputs: %d, %d: %llu, %llu\n", x, y, u64_t(ds->game_input_trigger[0]), u64_t(ds->game_input_trigger[1]));
    } else if (ds->joystick_mode == JOYSTICK_APPLE_GAMEPAD /* ds->gps[0].game_type == GAME_INPUT_TYPE_GAMEPAD */) {
        JoystickValues jv;
        if (ds->gps[0].gamepad == nullptr) {
            if (SystemSettings::instance().disconnected_when_no_gamepad()) {
                // Open input: an expired axis never times out (bit 7 stays set).
                // An axis still running keeps its original expiry.
                for (int i = 0; i < 4; i++) {
                    arm_paddle_axis(ds, i, UINT64_MAX);
                }
                ds->last_jv = {0, 0};
                return ds->mmu->floating_bus_read();
            }
            // Default: fake a centered stick so software (e.g. Total Replay) still
            // treats a joystick as present when no gamepad is attached.
            jv = {128, 128};
        } else {
            // Scale the axes larger, to get the corners to full extent
            int32_t axis0 = SDL_GetGamepadAxis(ds->gps[0].gamepad, SDL_GAMEPAD_AXIS_LEFTX);
            int32_t axis1 = SDL_GetGamepadAxis(ds->gps[0].gamepad, SDL_GAMEPAD_AXIS_LEFTY);
            jv = convertJoystickValues(axis0, axis1);
        }

        ds->last_jv = jv;
        arm_paddle_axis(ds, 0, paddle_trigger_at(ds, jv.x));
        arm_paddle_axis(ds, 1, paddle_trigger_at(ds, jv.y));
    }
    return ds->mmu->floating_bus_read();
}

void strobe_game_inputs_w(void *context, uint32_t address, uint8_t value) {
    strobe_game_inputs(context, address);
}

uint8_t read_game_input(void *context, uint32_t address) {
    gamec_state_t *ds = (gamec_state_t *)context;
    int n = address & 3;  // C064..C067 (and C06C..C06F mirrors)
    return bit7_with_float(ds,
        paddles_report_disconnected(ds)
        || ds->game_input_trigger[n] > ds->clock->get_c14m());
}

// IIgs firmware samples the Apple keys through the game port during reset.
// SDL_GetModState only includes physical host modifiers.
static bool apple_pressed(gamec_state_t *ds, uint8_t code) {
    if (SDL_GetModState() & (code == ADB_COMMAND ? open_apple_mod() : closed_apple_mod())) return true;
    if (!keyboard_events::source) return false;
    auto *message = static_cast<KeyboardStateMessage *>(
        ds->computer->mbus->read(MESSAGE_TYPE_KEYBOARD_STATE));
    return message && message->snapshot().onscreen[code];
}

uint8_t read_game_switch_0(void *context, uint32_t address) {
    gamec_state_t *ds = (gamec_state_t *)context;
    
    if (joyport_active(ds)) { // reverse polarity for atari
        SDL_Gamepad *pad = joyport_selected_pad(ds);
        // Xbox A (SOUTH) or B (EAST); either face button is the Atari fire button.
        bool val = pad && (SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_EAST)
                        || SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_SOUTH));
        return bit7_with_float(ds, !val);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_GAMEPAD) {
        ds->game_switch[0] = sample_apple_gamepad_switch(
            ds, 0, kApplePadButtons0, ds->is_ii_or_iiplus);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_MOUSE) {
        ds->game_switch[0] = !keyboard_events::has_mouse_focus() && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_MASK(SDL_BUTTON_LEFT)) != 0;
    } else {
        ds->game_switch[0] = 0;
    }

    if (apple_pressed(ds, ADB_COMMAND)) { // TODO: restrict to Apple IIe and up
        ds->game_switch[0] = 1;
    }
    return bit7_with_float(ds, ds->game_switch[0]);
}

uint8_t read_game_switch_1(void *context, uint32_t address) {
    gamec_state_t *ds = (gamec_state_t *)context;

    if (joyport_active(ds)) {
        bool val = false;

        bool anc_1 = ds->annunciators[1];
        SDL_Gamepad *pad = joyport_selected_pad(ds);
        if (pad) {
            if (anc_1) { // up
                val = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_UP);
            } else { // left
                val = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
            }
        }
        if (apple_pressed(ds, ADB_OPTION)) { // TODO: restrict to Apple IIe
            val = true;
        }
        return bit7_with_float(ds, !val);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_GAMEPAD) {
        ds->game_switch[1] = sample_apple_gamepad_switch(
            ds, 0, kApplePadButtons1, ds->is_ii_or_iiplus);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_MOUSE) {
        ds->game_switch[1] = !keyboard_events::has_mouse_focus() && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_MASK(SDL_BUTTON_RIGHT)) != 0;
    } else {
        ds->game_switch[1] = 0;
    }
    
    if (apple_pressed(ds, ADB_OPTION)) { // TODO: restrict to Apple IIe
        ds->game_switch[1] = 1;
    }
    return bit7_with_float(ds, ds->game_switch[1]);
}

uint8_t read_game_switch_2(void *context, uint32_t address) {
    gamec_state_t *ds = (gamec_state_t *)context;

    if (joyport_active(ds)) {
        bool val = false;

        bool anc_1 = ds->annunciators[1];
        SDL_Gamepad *pad = joyport_selected_pad(ds);
        if (pad) {
            if (anc_1) { // down
                val = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_DOWN);
            } else { // right
                val = SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_DPAD_RIGHT);
            }
        }
        return bit7_with_float(ds, !val);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_GAMEPAD) {
        // on all platforms, SW2 will float when pad1 is absent.
        ds->game_switch[2] = sample_apple_gamepad_switch(
            ds, 1, kApplePadButtons0, 1);
    } else if (ds->joystick_mode == JOYSTICK_APPLE_MOUSE) {
        ds->game_switch[2] = !keyboard_events::has_mouse_focus() && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_MASK(SDL_BUTTON_RIGHT)) != 0;
    } else {
        ds->game_switch[2] = 0;
    }
    return bit7_with_float(ds, ds->game_switch[2]);
}

/**
 * SDL3 handles joysticks / other controllers, by generating "add" events. I.e., 
 * once the controller comes online and connects into the engine, there will be
 * a "add" event.
 * 
 * We can use this to detect when a joystick is connected, and open it.
 * Same for Joystick removal in reverse.
 * 
 * So when a JS comes online, we automatically switch logic to use the joystick;
 * and when it goes offline, we switch back to mouse.
 * TODO: detect a 2nd joystick and wire that into game inputs 2/3 also.
 * Support up to 2 gamepads. ensure we load gamepad1 first, and then gamepad2.
 */

bool recompute_gamepads(gamec_state_t *gp_d) {
    int gpcount;
    SDL_JoystickID *gpid = SDL_GetGamepads(&gpcount);
    //printf("Gamepad count: %d\n", gpcount);

    for (int i = 0; i < gpcount; i++) {
        const char *nm = SDL_GetGamepadNameForID(gpid[i]);
        printf("Gamepad ID: %d, name: %s\n", gpid[i], nm);
    }
    if (gpcount > 0) {
        gp_d->event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Gamepad connected"));
    } else {
        gp_d->event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "No gamepads connected"));
    }

    // if there is only one, connect to it.
    if (gpcount == 0) {
        gp_d->gps[0].gamepad = nullptr;
        gp_d->gps[1].gamepad = nullptr;
        gp_d->gps[0].id = -1;
        gp_d->gps[1].id = -1;
    }
    if (gpcount >= 1) {
        gp_d->gps[0].gamepad = SDL_OpenGamepad(gpid[0]);
        if (gp_d->gps[0].gamepad== NULL) {
            printf("Error opening gamepad: %s\n", SDL_GetError());
            return false;
        }
        gp_d->gps[0].id = gpid[0];
        // zero out second gamepad info
        gp_d->gps[1].gamepad = nullptr;
        gp_d->gps[1].id = -1;
    }
    if (gpcount >= 2) {
        gp_d->gps[1].gamepad = SDL_OpenGamepad(gpid[1]);
        if (gp_d->gps[1].gamepad== NULL) {
            printf("Error opening gamepad: %s\n", SDL_GetError());
            return false;
        }
        gp_d->gps[1].id = gpid[1];
    }
    return true;
}

bool add_gamepad(gamec_state_t *gp_d, const SDL_Event &event) {
    printf("add_gamepad: %d\n", event.type);

    return recompute_gamepads(gp_d);
}

bool remove_gamepad(gamec_state_t *gp_d, const SDL_Event &event) {
    printf("remove_gamepad: %d\n", event.type);

    return recompute_gamepads(gp_d);
}

void set_joystick_mode(gamec_state_t *gp_d, joystick_mode_t mode) {
    gp_d->joystick_mode = mode;
}

joystick_mode_t get_joystick_mode(gamec_state_t *gp_d) {
    return gp_d->joystick_mode;
}

const char *get_joyport_select_name(joyport_select_t select) {
    switch (select) {
        case JOYPORT_SELECT_LEFT:   return "Left";
        case JOYPORT_SELECT_RIGHT:  return "Right";
        case JOYPORT_SELECT_CENTER:
        default:                    return "Center";
    }
}

joyport_select_t get_joyport_select() {
    int v = SystemSettings::instance().joyport_select();
    if (v == JOYPORT_SELECT_LEFT || v == JOYPORT_SELECT_RIGHT) {
        return (joyport_select_t)v;
    }
    return JOYPORT_SELECT_CENTER;
}

void set_joyport_select(gamec_state_t *gp_d, joyport_select_t select) {
    SystemSettings::instance().set_joyport_select((int)select);
    if (gp_d && gp_d->event_queue) {
        static char buffer[256];
        snprintf(buffer, sizeof(buffer), "Joyport Controller Select: %s",
                 get_joyport_select_name(select));
        gp_d->event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, buffer));
    }
}

const char *get_mode_name(joystick_mode_t mode) {
    const char *mode_names[] = {
        "Apple Joystick (Gamepad)",
        "Apple Joystick (Mouse)",
        "Atari Joysticks (Joyport)"
    };
    return mode_names[mode];
}

void toggle_joystick_mode(gamec_state_t *gp_d) {
    
    int new_mode = gp_d->joystick_mode + 1;
    if (new_mode >= NUM_JOYSTICK_MODES) {
        new_mode = 0;
    }
    gp_d->joystick_mode = (joystick_mode_t)new_mode;

    static char buffer[256];
    snprintf(buffer, sizeof(buffer), "Joystick mode set to %s", get_mode_name(gp_d->joystick_mode));
    gp_d->event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, buffer));
}

DebugFormatter *debug_gamecontroller(gamec_state_t *ds) {
    DebugFormatter *df = new DebugFormatter();
    df->addLine("Joystick mode: %s", get_mode_name(ds->joystick_mode));
    df->addLine("Joyport Select: %s  AN0: %d  AN1: %d  Active pad: %d",
                get_joyport_select_name(get_joyport_select()),
                ds->annunciators[0], ds->annunciators[1],
                joyport_selected_index(ds));
    df->addLine("Last Read");
    df->addLine("  Button 0: %d  Button 1: %d  Button 2: %d", ds->game_switch[0], ds->game_switch[1], ds->game_switch[2]);
    df->addLine("  Values  : %d, %d", ds->last_jv.x, ds->last_jv.y);
    df->addLine("OpenApple: %d  ClosedApple: %d", apple_pressed(ds, ADB_COMMAND), apple_pressed(ds, ADB_OPTION));
     
    for (int i = 0; i < MAX_GAMEPAD_COUNT; i++) {
        if (ds->gps[i].id == -1) {
            df->addLine("GamePad %d (Disconnected)", i);
            continue;
        }
        const char *name = SDL_GetGamepadNameForID(ds->gps[i].id);
        df->addLine("GamePad %d (%s)", i, name);

        int32_t axis0 = SDL_GetGamepadAxis(ds->gps[i].gamepad, SDL_GAMEPAD_AXIS_LEFTX);
        int32_t axis1 = SDL_GetGamepadAxis(ds->gps[i].gamepad, SDL_GAMEPAD_AXIS_LEFTY);
        df->addLine("  Axis LX: %d  Axis LY: %d", axis0, axis1);
        int b0 = SDL_GetGamepadButton(ds->gps[i].gamepad, SDL_GAMEPAD_BUTTON_EAST);
        int b1 = SDL_GetGamepadButton(ds->gps[i].gamepad, SDL_GAMEPAD_BUTTON_SOUTH);
        df->addLine("  Button N: %d  Button W: %d", b0, b1);
    }
    return df;
}


uint8_t annunciator_read_C0xx_anc0(void *context, uint32_t addr) {
    gamec_state_t *ds = (gamec_state_t *)context;
    
    uint8_t anc_id = (addr & 0x7) >> 1;
    uint8_t anc_state = (addr & 0x1);
    ds->annunciators[anc_id] = anc_state;
    if (DEBUG(DEBUG_VIDEX)) fprintf(stdout, "videx_read_C0xx_anc0: %04X %d\n", addr, ds->annunciators[anc_id]);
    return ds->mmu->floating_bus_read(); // TODO: return floating bus.
}

void annunciator_write_C0xx_anc0(void *context, uint32_t addr, uint8_t data) {
    gamec_state_t *ds = (gamec_state_t *)context;
    
    uint8_t anc_id = (addr & 0x7) >> 1;
    uint8_t anc_state = (addr & 0x1);
    ds->annunciators[anc_id] = anc_state;
    if (DEBUG(DEBUG_VIDEX)) fprintf(stdout, "videx_write_C0xx_anc0: %04X %d\n", addr, ds->annunciators[anc_id]);
}


void init_mb_game_controller(computer_t *computer, SlotType_t slot) {
    
    SDL_InitSubSystem(SDL_INIT_GAMEPAD);
    // alloc and init display state
    gamec_state_t *ds = new gamec_state_t;
    ds->event_queue = computer->event_queue;
    ds->mmu = computer->mmu;
    ds->clock = computer->clock;
    ds->computer = computer;

    ds->joystick_mode = JOYSTICK_APPLE_GAMEPAD;
    for (int i = 0; i < 3; i++) {
        ds->game_switch[i] = 0;
    }
    for (int i = 0; i < 4; i++) {
        ds->game_input_trigger[i] = 0;
    }
    ds->mouse_wheel_pos_0 = 0;
    ds->paddle_flip_01 = 0; // to swap the mouse axes so Y is paddle 0
    ds->gps[0].gamepad = nullptr;
    ds->gps[1].gamepad = nullptr;
    ds->gps[0].id = -1;
    ds->gps[1].id = -1;

    ds->annunciators[0] = 0;
    ds->annunciators[1] = 0;
    ds->annunciators[2] = 0;
    ds->annunciators[3] = 0;

    if (DEBUG(DEBUG_GAME)) fprintf(stdout, "Initializing game controller\n");

    // register the I/O ports
    for (int i = 0; i <= 8; i+=8) { // in II+ and //e appears at C061 etc AND C069 etc.
        for (int n = 0; n < 4; n++) {
            computer->mmu->set_C0XX_read_handler(GAME_ANALOG_0 + n + i, { read_game_input, ds });
        }
        computer->mmu->set_C0XX_read_handler(GAME_SWITCH_0 + i, { read_game_switch_0, ds });
        computer->mmu->set_C0XX_read_handler(GAME_SWITCH_1 + i, { read_game_switch_1, ds });
        computer->mmu->set_C0XX_read_handler(GAME_SWITCH_2 + i, { read_game_switch_2, ds }); 
    }
    // the reset strobe apparently responds at 0xC070-7F.
    for (int i = 0x00; i <= (platform_is_iigs(computer->platform->id) ? 0x00 : 0x0F); i++) { // GS only at $C070
        computer->mmu->set_C0XX_read_handler(GAME_ANALOG_RESET + i, { strobe_game_inputs, ds });
        computer->mmu->set_C0XX_write_handler(GAME_ANALOG_RESET + i, { strobe_game_inputs_w, ds });
    }

    // annunciators
    for (int i = 0; i < 3; i++) { // we'll handle annunciators 0-2 here. display will handle 3.
        computer->mmu->set_C0XX_read_handler(0xC058 + i*2, { annunciator_read_C0xx_anc0, ds });
        computer->mmu->set_C0XX_read_handler(0xC058 + i*2 + 1, { annunciator_read_C0xx_anc0, ds });
        computer->mmu->set_C0XX_write_handler(0xC058 + i*2, { annunciator_write_C0xx_anc0, ds });
        computer->mmu->set_C0XX_write_handler(0xC058 + i*2 + 1, { annunciator_write_C0xx_anc0, ds });
    }

    // we need to compute on init! Otherwise we will only catch changes after boot.
    recompute_gamepads(ds);

    computer->dispatch->registerHandler(SDL_EVENT_GAMEPAD_REMOVED, [ds](const SDL_Event &event) {
        remove_gamepad(ds, event);
        return true;
    });
    computer->dispatch->registerHandler(SDL_EVENT_GAMEPAD_ADDED, [ds](const SDL_Event &event) {
        add_gamepad(ds, event);
        return true;
    });
    computer->dispatch->registerHandler(SDL_EVENT_MOUSE_WHEEL, [ds](const SDL_Event &event) {
        handle_mouse_wheel(ds, event);
        return true;
    });
    computer->sys_event->registerHandler(SDL_EVENT_KEY_DOWN, [ds, computer](const SDL_Event &event) {
        int key = event.key.key;
        if (key == SDLK_F6) {
            return true;
        }
        return false;
    });
    computer->sys_event->registerHandler(SDL_EVENT_KEY_UP, [ds, computer](const SDL_Event &event) {
        int key = event.key.key;
        if (key == SDLK_F6) {
            toggle_joystick_mode(ds);
            return true;
        }
        return false;
    });

    computer->register_debug_display_handler(
        "game",
        DH_GAMECONTROLLER, // unique ID for this, need to have in a header.
        [ds]() -> DebugFormatter * {
            return debug_gamecontroller(ds);
        }
    );

    computer->register_reset_handler(
        [ds](bool cold_start) {
            // Joyport suspend window is timed from computer->last_reset (assert/deassert).
            for (int i = 0; i < 4; i++) {
                ds->annunciators[i] = 0;
            }

            return true;
        });

    computer->set_module_state(MODULE_GAMECONTROLLER, ds);

    ds->is_ii_or_iiplus = (computer->platform->id == PLATFORM_APPLE_II || computer->platform->id == PLATFORM_APPLE_II_PLUS) ? 1 : 0;
    ds->is_ii_or_iiplus_or_iie = (computer->platform->id == PLATFORM_APPLE_II || computer->platform->id == PLATFORM_APPLE_II_PLUS || computer->platform->id == PLATFORM_APPLE_IIE) ? 1 : 0;
    // GS ROM checks buttons later; 200ms @ 2.8MHz. II/IIe keep ~100ms @ 1MHz.
    ds->joyport_suspend_cycles = platform_is_iigs(computer->platform->id) ? 560000 : 100000;

}
