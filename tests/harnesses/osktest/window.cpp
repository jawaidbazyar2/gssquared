#include "ui/osk/OnScreenKeyboard.hpp"
#include "util/KeyboardEvents.hpp"
#include <cstdio>
#include <cmath>

namespace {
bool check_aspect(SDL_Window *window) {
    float minimum, maximum;
    int w, h;
    if (!SDL_GetWindowAspectRatio(window, &minimum, &maximum) ||
        !SDL_GetWindowSize(window, &w, &h)) return false;
    // The case is 20.8 by 7.05 key units. Allow whole-pixel rounding.
    constexpr float expected = 20.8f / 7.05f;
    if (minimum != maximum || std::abs(minimum - expected) > .0001f ||
        std::abs(h - w / expected) > 1.f) {
        std::fprintf(stderr, "Unexpected keyboard size %dx%d, aspect limits %f to %f\n",
                     w, h, minimum, maximum);
        return false;
    }
    return true;
}

bool exercise(osk::OnScreenKeyboard &board, const char *capture) {
    KeyboardState state;
    for (int i = 0; i < 10; ++i) {
        state.language = i;
        for (int mods : {0, 1, 4, 0xc2}) {
            state.modifiers.value = mods;
            const bool spanish = i == 4 && mods == 1;
            state.physical.set(ADB_EQUAL, spanish);
            if (spanish) state.translated[ADB_EQUAL] = {']', state.modifiers};
            if (!board.refresh(state, spanish ? capture : nullptr)) return false;
        }
    }
    if (!check_aspect(board.window())) return false;
    // Request both narrower and wider windows than the fixed aspect permits.
    for (int w : {520, 640, 1000, 1520}) {
        int h = 360;
        if (!SDL_SetWindowSize(board.window(),w,h)) return false;
        SDL_SyncWindow(board.window());
        SDL_Event event;
        while (SDL_PollEvent(&event)) board.consume(event);
        if (!check_aspect(board.window()) || !board.refresh(state)) return false;
        SDL_GetWindowSize(board.window(),&w,&h);
        auto view = osk::BoardView::fit(w,h);
        auto retina = osk::BoardView::fit(2*w,2*h);
        for (const auto &key : osk::iigs::keys) {
            for (auto rect : {key.body,key.extension}) {
                if (!rect.width) continue;
                auto box = view.pixels(rect);
                float x = box.x+box.w/2, y = box.y+box.h/2;
                if (board.hit(x,y) != &key || retina.hit(2*x,2*y) != &key) return false;
            }
        }
        if (board.hit(0,0)) return false;
    }
    SDL_Event e{};
    e.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
    e.button.windowID = SDL_GetWindowID(board.window());
    if (!board.consume(e)) return false;
    e.type = SDL_EVENT_KEY_DOWN;
    e.key.windowID = SDL_GetWindowID(board.window());
    if (board.consume(e)) return false;
    board.close();
    return board.open() && check_aspect(board.window()) && board.refresh(state);
}

}

bool interactive(osk::OnScreenKeyboard &board);
bool pointer_test(osk::OnScreenKeyboard &board, bool rom03);

int window_test(bool manual, const char *capture) {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr,"%s\n",SDL_GetError());
        return 1;
    }
    osk::OnScreenKeyboard board;
    bool ok = keyboard_events::initialize() && board.open();
    if (ok && manual) ok = interactive(board);
    else if (ok) {
        ok = exercise(board,capture) && pointer_test(board,false) &&
             board.open() && board.refresh({}) && pointer_test(board,true);
    }
    if (!ok) fprintf(stderr,"Window test failed: %s\n",SDL_GetError());
    board.close();
    SDL_Quit();
    return !ok;
}
