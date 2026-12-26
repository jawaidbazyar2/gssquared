#pragma once

#include "OnScreenKeyboard.hpp"

struct computer_t;
struct KeyboardStateMessage;

namespace osk {

// Lives in the application state across machine changes. The window and its
// callbacks must be closed while the current computer can still receive key-ups.
class OnScreenKeyboardController {
public:
    static void initialize();
    static bool hasFocus();

    void attach(computer_t &machine);
    void detach();
    void toggle();
    bool handleEvent(const SDL_Event &event);
    void refresh();

private:
    computer_t *computer = nullptr;
    OnScreenKeyboard keyboard;

    const KeyboardStateMessage *message() const;
    void releaseInput();
};

} // namespace osk
