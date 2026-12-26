#include "gs2.hpp"
#include "devices/adb/ADB_Micro.hpp"
#include "ui/osk/OnScreenKeyboard.hpp"
#include "util/EventDispatcher.hpp"
#include <cstdio>
#include <vector>

namespace {
// Exercise the production window, SDL queue and controller together without
// booting a guest. Record the wire direction as bit 7 for compact assertions.
struct Fixture {
    osk::OnScreenKeyboard &board;
    ResetController reset;
    KeyGloo kg;
    EventDispatcher dispatcher;
    std::vector<int> transitions;
    bool manual;
    uint64_t elapsedMs = 0;

    Fixture(osk::OnScreenKeyboard &window, bool rom03, bool interactive)
        : board(window), kg(&reset, rom03, false), manual(interactive) {
        keyboard_events::listen(dispatcher, [this](const SDL_Event &input) {
            auto event = input;
            bool down = event.type == keyboard_events::down;
            kg.process_event(event);
            if (manual) {
                std::printf("%s ADB $%02X   latch $%02X\n", down ? "down" : "up  ",
                            event.user.code, kg.read_key_latch());
                if (kg.read_key_latch() & 128) kg.read_key_strobe();
            } else {
                transitions.push_back(event.user.code | (down ? 0 : 128));
            }
            return true;
        });
        board.enableInput([this] {
            keyboard_events::cancel(snapshot(), [this](SDL_Event &event) { dispatcher.dispatch(event); });
        }, [this] { return manual ? SDL_GetTicks() : elapsedMs; });
    }

    ~Fixture() { board.close(); }
    KeyboardState snapshot() { return kg.keyboard_state.snapshot(); }

    void layout(uint8_t language, uint8_t repeat = 0x04) {
        kg.write_cmd_register(6);
        kg.write_cmd_register(0x32);
        kg.write_cmd_register(language);
        kg.write_cmd_register(repeat);
    }

    void route(SDL_Event &event) {
        if (board.consume(event) || dispatcher.dispatch(event)) return;
        if (event.type != SDL_EVENT_KEY_DOWN && event.type != SDL_EVENT_KEY_UP) return;
        auto code = event.key.key;
        if (manual && code >= SDLK_F1 && code <= SDLK_F10) {
            if (event.type == SDL_EVENT_KEY_DOWN) layout(code - SDLK_F1);
            return;
        }
        kg.process_event(event);
    }

    void drain() {
        SDL_Event event;
        // A button event can append user events after SDL's poll sentinel.
        while (SDL_PollEvent(&event)) route(event);
        while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, keyboard_events::down, keyboard_events::up) == 1)
            route(event);
    }

    void button(int id, bool down, int button = SDL_BUTTON_LEFT) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = SDL_GetWindowID(board.window());
        event.button.button = button;
        event.button.down = down;
        event.button.x = event.button.y = -20; // outside
        if (id >= 0) {
            int w, h;
            SDL_GetWindowSize(board.window(), &w, &h);
            auto view = osk::BoardView::fit(w,h);
            for (auto &key : osk::iigs::keys) {
                if (key.id != id) continue;
                auto box = view.pixels(key.body);
                event.button.x = box.x + box.w/2;
                event.button.y = box.y + box.h/2;
                break;
            }
        }
        SDL_PushEvent(&event);
        drain();
    }

    void click(int id) { button(id,true); button(id,false); }
    void host(bool down, SDL_Scancode scan = SDL_SCANCODE_LSHIFT) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.windowID = SDL_GetWindowID(board.window());
        event.key.scancode = scan;
        event.key.down = down;
        route(event);
    }

    bool expect(std::initializer_list<int> expected) {
        bool ok = transitions == std::vector<int>(expected);
        if (!ok) {
            fprintf(stderr, "Unexpected ADB transitions");
            for (int b : transitions) fprintf(stderr, " %02x", b);
            fprintf(stderr, "\n");
        }
        transitions.clear();
        return ok;
    }
};

bool physical_test(Fixture &f) {
    auto &board = f.board;
    const auto &lights = board.highlights();
    auto refresh = [&] { return board.refresh(f.snapshot()); };
    f.layout(0);
    f.host(true, SDL_SCANCODE_UP);
    f.host(true, SDL_SCANCODE_A);
    if (!refresh() || !lights.pressed(ADB_UP_ARROW) || !lights.pressed(ADB_A))
        return SDL_SetError("Highlight failed for overlapping arrow and letter");
    f.host(false, SDL_SCANCODE_UP);
    if (!refresh() || lights.pressed(ADB_UP_ARROW) || !lights.pressed(ADB_A))
        return SDL_SetError("Highlight failed for independent arrow release");
    f.host(false, SDL_SCANCODE_A);
    f.host(true, SDL_SCANCODE_KP_2);
    if (!refresh() || lights.pressed(ADB_A) || !lights.pressed(ADB_KEYPAD_2) || lights.pressed(ADB_2))
        return SDL_SetError("Highlight failed for duplicate keypad digit");
    f.host(false, SDL_SCANCODE_KP_2);
    f.host(true, SDL_SCANCODE_2);
    if (!refresh() || !lights.pressed(ADB_2) || lights.pressed(ADB_KEYPAD_2))
        return SDL_SetError("Highlight failed for main digit");
    f.host(false, SDL_SCANCODE_2);

    // Pin the translated bytes for variant-independent layout checks.
    KeyboardState s;
    s.language = 4;
    s.modifiers.shift = 1;
    s.physical.set(ADB_EQUAL);
    s.translated[ADB_EQUAL] = {']', s.modifiers};
    if (!board.refresh(s) || !lights.pressed(ADB_2) || lights.pressed(ADB_EQUAL) ||
        lights.suggestShift() || lights.annotation(ADB_2))
        return SDL_SetError("Highlight failed for Spanish Shift+Equals");
    s.modifiers.shift = 0;
    if (!board.refresh(s) || !lights.suggestShift() || lights.annotation(ADB_2) != ']')
        return SDL_SetError("Highlight failed for suggested Shift after release");
    s.physical.set(ADB_3);
    s.translated[ADB_3] = s.translated[ADB_EQUAL];
    if (!board.refresh(s) || !lights.pressed(ADB_2)) return SDL_SetError("two sources on one cap");
    s.physical.reset(ADB_EQUAL);
    if (!board.refresh(s) || !lights.pressed(ADB_2))
        return SDL_SetError("Highlight failed for remaining source on shared cap");
    s.language = 0;
    if (!board.refresh(s) || lights.pressed(ADB_2) || !lights.pressed(ADB_RIGHT_BRACKET))
        return SDL_SetError("Highlight failed for language change while held");
    s.physical.reset();
    if (!board.refresh(s) || lights.pressed(ADB_RIGHT_BRACKET) || lights.suggestShift())
        return SDL_SetError("Highlight failed for final release");

    s.language = 5;
    s.physical.set(ADB_W);
    s.translated[ADB_W] = {'w', {}};
    if (!board.refresh(s) || !lights.pressed(ADB_Z) || lights.pressed(ADB_W))
        return SDL_SetError("Highlight failed for Italian W position");
    s.translated[ADB_W].modifiers.ctrl = 1;
    if (!board.refresh(s) || lights.pressed(ADB_Z) || !lights.pressed(ADB_W))
        return SDL_SetError("Highlight failed for Control chord");
    s.translated[ADB_W] = {};
    if (!board.refresh(s) || !lights.pressed(ADB_W) || lights.unmatched(ADB_W))
        return SDL_SetError("Highlight failed for raw ADB position");
    // A byte outside the IIgs printable repertoire has no original cap.
    s.translated[ADB_W] = {0x80, {}};
    if (!board.refresh(s) || !lights.unmatched(ADB_W))
        return SDL_SetError("Highlight failed for unmatched byte");
    f.drain();
    f.kg.read_key_strobe();
    return refresh() && !lights.pressed(ADB_W) && f.expect({}) && f.snapshot().onscreen.none();
}

bool SDLCALL reject_release(void *, SDL_Event *event) {
    return event->type != keyboard_events::up;
}
}

bool pointer_test(osk::OnScreenKeyboard &board, bool rom03) {
    Fixture f(board, rom03, false);
    f.layout(4);
    f.drain();
    auto &kg = f.kg;
    auto check = [rom03](bool ok, const char *what) {
        if (!ok) fprintf(stderr, "ROM %s pointer test failed: %s\n", rom03 ? "03" : "01", what);
        return ok;
    };
    if (!check(physical_test(f), "physical key highlighting and release")) return false;
    f.layout(4);
    f.click(-1);
    f.button(ADB_A,true,SDL_BUTTON_RIGHT);
    f.button(ADB_A,false,SDL_BUTTON_RIGHT);
    if (!check(f.expect({}), "outside and secondary clicks")) return false;

    f.click(ADB_RIGHT_SHIFT);
    if (!check(f.snapshot().modifiers.shift && board.refresh(f.snapshot()), "latched Shift")) return false;
    kg.write_status_register(4);
    f.button(ADB_2,true);
    f.button(ADB_3,true); // secondary down while held
    if (!check(kg.read_key_latch() == 0xdd && kg.interrupt_status(), "Spanish Shift+2 IRQ")) return false;
    kg.read_key_strobe();
    if (!check(!kg.interrupt_status(), "acknowledge IRQ")) return false;
    for (int i=0; i<15; ++i) kg.frame_handler();
    if (!check(kg.read_key_latch() == 0xdd && kg.interrupt_status(), "guest repeat")) return false;
    kg.read_key_strobe();
    f.button(-1,false);
    f.button(ADB_3,false);
    for (int i=0; i<60; ++i) kg.frame_handler();
    if (!check(f.expect({ADB_LEFT_SHIFT, ADB_2, ADB_2|128, ADB_LEFT_SHIFT|128}) &&
        !kg.interrupt_status() && !f.snapshot().modifiers.shift, "drag-out release and unlatch")) return false;

    f.click(ADB_LEFT_SHIFT);
    f.click(ADB_RIGHT_SHIFT);
    if (!check(f.expect({ADB_LEFT_SHIFT,ADB_LEFT_SHIFT|128}) && !f.snapshot().modifiers.shift,
               "second Shift click cancels")) return false;
    f.click(ADB_CONTROL);
    f.click(ADB_COMMAND);
    f.click(ADB_ESCAPE);
    if (!check(f.expect({ADB_CONTROL,ADB_COMMAND,ADB_ESCAPE,ADB_ESCAPE|128,ADB_COMMAND|128,ADB_CONTROL|128})
        && (kg.read_data_register() & 0x20), "Control-Open Apple-Escape")) return false;
    f.click(ADB_CONTROL);
    f.button(ADB_POWER,true);
    if (!check(f.reset.any_reset_asserted(), "Power down")) return false;
    f.button(ADB_A,false);
    if (!check(!f.reset.any_reset_asserted() && !f.snapshot().modifiers.ctrl, "Power release")) return false;
    if (!check(f.expect({ADB_CONTROL,ADB_POWER,ADB_POWER|128,ADB_CONTROL|128}), "plain reset order")) return false;
    f.click(ADB_CONTROL);
    f.click(ADB_COMMAND);
    f.button(ADB_POWER,true);
    f.elapsedMs = 1000;
    f.button(ADB_POWER,false);
    if (!check(!f.reset.any_reset_asserted() && f.expect({ADB_CONTROL,ADB_COMMAND,ADB_POWER,ADB_POWER|128}),
               "reboot releases only Power immediately")) return false;
    for (auto ms : {1000,1000,1198,1362,1499}) {
        f.elapsedMs = ms;
        if (!board.refresh(f.snapshot())) return false;
        f.drain();
        if (!check((kg.read_mod_latch() & 0x82) == 0x82 && f.snapshot().onscreen[ADB_COMMAND] &&
                   f.expect({}), "modifiers held during ROM checks")) return false;
    }
    f.elapsedMs = 1500;
    if (!board.refresh(f.snapshot())) return false;
    f.drain();
    if (!check(f.snapshot().onscreen.none() && f.expect({ADB_COMMAND|128,ADB_CONTROL|128}),
               "reboot modifiers released in reverse order")) return false;
    f.click(ADB_CONTROL);
    f.click(ADB_COMMAND);
    f.click(ADB_POWER);
    board.cancelInput();
    f.transitions.clear();
    f.elapsedMs += 600;
    if (!board.refresh(f.snapshot())) return false;
    f.drain();
    if (!check(f.snapshot().onscreen.none() && f.expect({}), "cancel pending reboot release")) return false;
    f.click(ADB_LEFT_SHIFT);
    f.host(true,SDL_SCANCODE_A);
    f.host(false,SDL_SCANCODE_A);
    if (!check(kg.read_key_latch() == ('A'|128) && f.snapshot().modifiers.shift,
               "host typing preserves OSK latch")) return false;
    kg.read_key_strobe();
    f.button(ADB_CAPS_LOCK,true);
    if (!check(!f.snapshot().modifiers.caps, "Caps down")) return false;
    f.button(ADB_CAPS_LOCK,false);
    if (!check(f.snapshot().modifiers.caps && f.snapshot().modifiers.shift,
               "Caps up preserves pending Shift")) return false;
    f.click(ADB_LEFT_SHIFT);
    f.click(ADB_CAPS_LOCK);
    f.layout(4,0x44);
    f.host(true);
    f.click(ADB_LEFT_SHIFT);
    f.button(ADB_2,true);
    kg.read_key_strobe();
    for (int i=0; i<90; ++i) kg.frame_handler();
    if (!check(!(kg.read_key_latch() & 128), "disabled repeat")) return false;
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST;
    lost.window.windowID = SDL_GetWindowID(board.window());
    f.route(lost);
    if (!check(f.snapshot().onscreen.none() && f.snapshot().modifiers.shift, "focus loss preserves host")) return false;
    f.host(false);
    f.click(ADB_COMMAND);
    SDL_Event background{};
    background.type = SDL_EVENT_WILL_ENTER_BACKGROUND;
    board.consume(background);
    if (!check(f.snapshot().onscreen.none() && !f.snapshot().modifiers.open,
               "deactivation clears latches")) return false;
    f.click(ADB_OPTION);
    f.button(ADB_A,true);
    SDL_SetEventFilter(reject_release,nullptr);
    f.button(ADB_A,false);
    SDL_SetEventFilter(nullptr,nullptr);
    if (!check(f.snapshot().onscreen.none() && !f.snapshot().modifiers.closed, "failed push cleanup")) return false;
    f.click(ADB_CONTROL);
    f.button(ADB_POWER,true);
    board.close();
    return check(!keyboard_events::source && !f.reset.any_reset_asserted() &&
                 f.snapshot().onscreen.none(), "close while held");
}

bool interactive(osk::OnScreenKeyboard &board) {
    Fixture f(board,false,true);
    f.layout(0);
    std::puts("Select keyboard layouts 0-9 with F1-F10. F5 selects Spanish.");
    SDL_Event event{};
    constexpr Uint64 frame = SDL_NS_PER_SECOND / 60;
    Uint64 next = SDL_GetTicksNS() + frame;
    while (board.refresh(f.snapshot())) {
        if (SDL_GetTicksNS() >= next) {
            next = SDL_GetTicksNS() + frame;
            f.kg.frame_handler();
            if (f.kg.read_key_latch() & 128) {
                std::printf("latch $%02X\n", f.kg.read_key_latch());
                f.kg.read_key_strobe();
            }
        }
        if (!SDL_WaitEventTimeout(&event, 8)) continue;
        if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) return true;
        f.route(event);
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            auto state = f.snapshot();
            auto key = board.hit(event.motion.x,event.motion.y);
            std::string title = "IIgs Keyboard";
            if (key) title += "  /  " + osk::iigs::legend(*key,state.language,state.modifiers);
            SDL_SetWindowTitle(board.window(),title.c_str());
        }
    }
    return false;
}
