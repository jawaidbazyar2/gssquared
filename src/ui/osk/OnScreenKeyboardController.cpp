#include "OnScreenKeyboardController.hpp"

#include "computer.hpp"
#include "NClock.hpp"
#include "paths.hpp"
#include "util/KeyboardEvents.hpp"
#include "util/ResetController.hpp"
#include "videosystem.hpp"

namespace osk {

void OnScreenKeyboardController::initialize() {
    if (!keyboard_events::initialize()) SDL_Log("IIgs keyboard unavailable: %s", SDL_GetError());
}

bool OnScreenKeyboardController::hasFocus() {
    return keyboard_events::source && SDL_GetKeyboardFocus() == SDL_GetWindowFromID(keyboard_events::source);
}

void OnScreenKeyboardController::attach(computer_t &machine) {
    computer = &machine;
    machine.register_reset_handler([this](bool cold) {
        if (!keyboard.window()) return true;
        // Control-Power asserts reset synchronously on key-down. Leave it
        // asserted until the original mouse-up or cancellation.
        const auto *state = message();
        if (!cold && state && state->snapshot().onscreen[ADB_POWER] &&
            computer->reset_control->get_reset(RST_ID_KEYMICRO)) return true;
        keyboard.cancelInput();
        return true;
    });
}

void OnScreenKeyboardController::detach() {
    keyboard.close();
    computer = nullptr;
}

const KeyboardStateMessage *OnScreenKeyboardController::message() const {
    if (!computer || !computer->mbus) return nullptr;
    return static_cast<KeyboardStateMessage *>(computer->mbus->read(MESSAGE_TYPE_KEYBOARD_STATE));
}

void OnScreenKeyboardController::releaseInput() {
    if (auto *state = message()) {
        keyboard_events::cancel(state->snapshot(), [this](SDL_Event &event) {
            computer->dispatch->dispatch(event);
        });
    }
}

void OnScreenKeyboardController::toggle() {
    if (keyboard.window()) return keyboard.close();
    const auto *state = message();
    if (!state || !keyboard_events::down) return;

    std::string preferences;
    Paths::calc_pref(preferences, "keyboard-window.txt");
    if (!keyboard.open(preferences)) return;
    keyboard.enableInput([this] { releaseInput(); }, [this] {
        auto *clock = computer->clock;
        return clock->get_c14m() / (clock->get_c14m_per_second() / 1000);
    });
    auto *video = computer->video_system;
    if (SDL_GetWindowRelativeMouseMode(video->window)) video->display_capture_mouse(false);
    keyboard.refresh(state->snapshot());
}

bool OnScreenKeyboardController::handleEvent(const SDL_Event &event) {
    if (!keyboard.window()) return false;
    if (keyboard.consume(event)) {
        if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) keyboard.close();
        return true;
    }
    if (!keyboard_events::accepts(event)) return false;
    computer->dispatch->dispatch(event);
    return true;
}

void OnScreenKeyboardController::refresh() {
    if (!keyboard.window()) return;
    if (auto *state = message()) keyboard.refresh(state->snapshot());
}

} // namespace osk
