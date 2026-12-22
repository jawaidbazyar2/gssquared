#include "gs2.hpp"
#include "util/EventDispatcher.hpp"
#include "devices/adb/ADB_Micro.hpp"
#include "mbus/MessageBus.hpp"

gs2_app_t gs2_app_values;

int test_input() {
    if (!SDL_Init(SDL_INIT_EVENTS) || !keyboard_events::initialize()) return 1;
    int failures = 0;
    auto check = [&](bool ok, const char *what) {
        if (!ok) {
            fprintf(stderr, "Input failed: %s\n", what);
            ++failures;
        }
    };
    ResetController reset;
    KeyGloo kg(&reset, false, false);
    MessageBus bus;
    bus.send(&kg.keyboard_state);
    auto snapshot = [&] {
        return static_cast<KeyboardStateMessage *>(bus.read(MESSAGE_TYPE_KEYBOARD_STATE))->snapshot();
    };
    auto command = [&](std::initializer_list<uint8_t> bytes) {
        for (auto b : bytes) kg.write_cmd_register(b);
    };
    keyboard_events::source = 42;
    EventDispatcher dispatcher;
    keyboard_events::listen(dispatcher, [&](const SDL_Event &event) {
        auto copy = event;
        kg.process_event(copy);
        return true;
    });
    auto key = [&](Uint8 code, bool down) {
        check(keyboard_events::push(42, code, down), "push native event");
        SDL_Event event{};
        int count = 0;
        while (SDL_PollEvent(&event)) {
            if (dispatcher.dispatch(event)) ++count;
        }
        check(count == 1, "one transition through SDL");
    };
    auto host = [&](SDL_Scancode scan, bool down) {
        SDL_Event event{};
        event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
        event.key.scancode = scan;
        kg.process_event(event);
    };
    command({6, 0x32, 0x44, 0x44});
    check(snapshot().language == 4, "Spanish configuration");
    check(!keyboard_events::push(41, ADB_A, true) && !keyboard_events::push(42, 128, true), "invalid source/code");
    key(ADB_LEFT_SHIFT, true);
    key(ADB_2, true);
    check(snapshot().onscreen[ADB_2] && snapshot().modifiers.shift, "held Shift+2");
    check(kg.read_key_latch() == 0xdd, "native Spanish inverted question mark");
    kg.read_key_strobe();
    key(ADB_2, false);
    host(SDL_SCANCODE_LSHIFT, true);
    key(ADB_LEFT_SHIFT, false);
    check(snapshot().modifiers.shift && snapshot().physical[ADB_LEFT_SHIFT], "physical owner survives");
    host(SDL_SCANCODE_EQUALS, true);
    auto state = snapshot();
    check(state.translated[ADB_EQUAL].byte == 0x5d && state.translated[ADB_EQUAL].modifiers.shift, "physical translation");
    check(kg.read_key_latch() == 0xdd, "modern Spanish Shift+Equals and non-consuming snapshot");
    kg.read_key_strobe();
    host(SDL_SCANCODE_EQUALS, false);
    check(snapshot().translated[ADB_EQUAL].byte == 0xff, "release clears translation");
    command({4, 0x11});
    key(ADB_2, true);
    command({5, 1});
    host(SDL_SCANCODE_EQUALS, true);
    check(kg.read_key_latch() == 0xdd, "mixed report native byte");
    kg.read_key_strobe();
    check(kg.read_key_latch() == 0xdd, "mixed report physical byte");
    kg.read_key_strobe();
    key(ADB_2, false);
    host(SDL_SCANCODE_EQUALS, false);
    host(SDL_SCANCODE_LSHIFT, false);
    command({4, 1});
    key(ADB_2, true);
    key(ADB_2, false);
    check((kg.read_data_register() & 8) != 0, "service request");
    command({0xc2});
    check(kg.read_data_register() == ADB_2 && kg.read_data_register() == (ADB_2 | 128), "native direct Talk pair");
    check(!(kg.read_key_latch() & 128), "direct Talk bypasses latch");
    command({5, 0x11});
    command({6, 0x32, 0x44, 0x04});
    key(ADB_LEFT_SHIFT, true);
    host(SDL_SCANCODE_RSHIFT, true);
    key(ADB_2, true);
    kg.read_key_strobe();
    for (int i = 0; i < 14; ++i) kg.frame_handler();
    check(!(kg.read_key_latch() & 128), "no early repeat");
    kg.frame_handler();
    check(kg.read_key_latch() == 0xdd, "guest repeat after 15 frames");
    kg.read_key_strobe();
    keyboard_events::push(42, ADB_X, true);
    keyboard_events::cancel(snapshot(), [&](SDL_Event &event) { kg.process_event(event); });
    check(snapshot().onscreen.none() && snapshot().modifiers.shift &&
          !SDL_HasEvent(keyboard_events::down), "cancel virtual presses and discard queued input");
    host(SDL_SCANCODE_RSHIFT, false);
    for (int i = 0; i < 30; ++i) kg.frame_handler();
    check(!(kg.read_key_latch() & 128) && !snapshot().modifiers.shift, "release stops repeat");
    key(ADB_CONTROL, true);
    key(ADB_POWER, true);
    check(reset.any_reset_asserted(), "Control-Power");
    key(ADB_POWER, false);
    key(ADB_CONTROL, false);
    check(!reset.any_reset_asserted(), "Power release");
    key(ADB_CAPS_LOCK, true);
    check(!snapshot().modifiers.caps, "Caps Lock waits for release");
    key(ADB_CAPS_LOCK, false);
    check(snapshot().modifiers.caps, "Caps Lock toggles once");
    key(ADB_CAPS_LOCK, true);
    key(ADB_CAPS_LOCK, false);
    command({6, 0x32, 0x22, 0x44});
    key(ADB_GRAVE, true);
    check(kg.read_key_latch() == ('<' | 128), "French original position");
    kg.read_key_strobe();
    key(ADB_GRAVE, false);
    host(SDL_SCANCODE_GRAVE, true);
    check(kg.read_key_latch() == ('@' | 128), "French host grave preserved");
    kg.read_key_strobe();
    host(SDL_SCANCODE_GRAVE, false);
    // SendInfo uses original IIgs positions even when the host mapping differs.
    command({0x11, ADB_LEFT_SHIFT});
    check(kg.read_key_latch() == '@' && snapshot().modifiers.shift, "SendInfo Shift preserves latch");
    command({0x11, ADB_GRAVE});
    check(kg.read_key_latch() == ('>' | 128), "SendInfo shifted French original position");
    kg.read_key_strobe();
    command({0x11, ADB_GRAVE | 128});
    command({0x11, ADB_LEFT_SHIFT | 128});
    check(kg.read_key_latch() == '>' && !snapshot().modifiers.shift && !(kg.read_key_strobe() & 128),
          "SendInfo releases clear held keys without restrobing");
    key(ADB_LEFT_SHIFT, true);
    key(ADB_KEYPAD_MINUS, true);
    check(kg.read_key_latch() == ('-' | 128), "native shifted keypad minus");
    kg.read_key_strobe();
    key(ADB_KEYPAD_MINUS, false);
    key(ADB_KEYPAD_PERIOD, true);
    check(kg.read_key_latch() == ('.' | 128), "native shifted French decimal");
    kg.read_key_strobe();
    key(ADB_KEYPAD_PERIOD, false);
    key(ADB_LEFT_SHIFT, false);
    keyboard_events::source = 0;
    SDL_Quit();
    return failures;
}
