#pragma once
#include "mbus/KeyboardState.hpp"
#include <SDL3/SDL.h>

namespace keyboard_events {
inline Uint32 down = 0, up = 0;
inline SDL_WindowID source = 0;

inline bool has_mouse_focus() {
    return source && SDL_GetMouseFocus() == SDL_GetWindowFromID(source);
}

inline bool initialize() {
    if (down) return true;
    down = SDL_RegisterEvents(2);
    if (!down) return false;
    up = down + 1;
    return true;
}

inline bool accepts(const SDL_Event &event) {
    return down && (event.type == down || event.type == up) &&
           source && event.user.windowID == source &&
           event.user.code >= 0 && event.user.code <= 127 &&
           !event.user.data1 && !event.user.data2;
}

inline bool push(SDL_WindowID window, Uint8 code, bool pressed) {
    SDL_Event event{};
    event.type = pressed ? down : up;
    event.user.windowID = window;
    event.user.code = code;
    return accepts(event) && SDL_PushEvent(&event);
}

// Register the same validated adapter in the application and test harness.
template<class Dispatcher, class Handler>
void listen(Dispatcher &dispatcher, Handler handle) {
    if (!down) return;
    for (auto type : {down, up}) {
        dispatcher.registerHandler(type, [handle](const SDL_Event &event) {
            return accepts(event) && handle(event);
        });
    }
}

// During shutdown the SDL queue may no longer be serviced. Deliver final
// releases synchronously, retaining modifiers through ordinary key-up.

template<class Dispatch>
void cancel(const KeyboardState &state, Dispatch dispatch) {
    if (!source) return;
    SDL_FlushEvents(down, up);
    for (bool modifiers : {false, true}) {
        for (int code = 0; code < 128; ++code) {
            if (!state.onscreen[code]) continue;
            bool modifier = code == ADB_LEFT_SHIFT || code == ADB_CONTROL ||
                code == ADB_COMMAND || code == ADB_OPTION || code == ADB_CAPS_LOCK;
            if (modifier != modifiers) continue;
            SDL_Event event{};
            event.type = up;
            event.user.windowID = source;
            event.user.code = code;
            dispatch(event);
        }
    }
}
}
