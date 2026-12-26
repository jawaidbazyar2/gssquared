#pragma once
#include "IIgsKeyboard.hpp"
#include "PhysicalHighlights.hpp"
#include <functional>
#include <vector>
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

namespace osk {

// Output pixels, with a uniform margin around the board.
struct BoardView {
    float x, y, unit;
    static BoardView fit(int width, int height);
    SDL_FRect pixels(Rect rect) const;
    const Key *hit(float px, float py) const;
};

class OnScreenKeyboard {
public:
    OnScreenKeyboard() = default;
    OnScreenKeyboard(const OnScreenKeyboard &) = delete;
    OnScreenKeyboard &operator=(const OnScreenKeyboard &) = delete;
    ~OnScreenKeyboard() { close(); }
    bool open(const std::string &preferences = {});
    // Normal presses go through SDL. The owner reconciles delivered presses
    // synchronously when queued events cannot be relied on.
    void enableInput(std::function<void()> reconcile, std::function<uint64_t()> guestMillis);
    void cancelInput();
    void close();
    SDL_Window *window() const { return win; }
    const PhysicalHighlights &highlights() const { return physical; }
    bool consume(const SDL_Event &event);
    const Key *hit(float windowX, float windowY) const;
    bool refresh(const KeyboardState &state, const char *capture = nullptr);

private:
    SDL_Window *win = nullptr;
    SDL_Renderer *renderer = nullptr;
    TTF_Font *font = nullptr;
    std::string prefs;
    bool dirty = true;
    uint8_t language = 0;
    adb_mod_key_t mods{};
    BoardView view{};
    PhysicalHighlights physical;
    std::function<void()> reconcile;
    std::function<uint64_t()> guestMillis;
    std::vector<uint8_t> latched;
    std::vector<uint8_t> resetChord;
    uint64_t releaseAt = 0;
    const Key *held = nullptr;
    SDL_MouseID pointer = 0;
    bool checkFocus = false;
    bool captured = false;
    bool captureRequested = false;
    void press(const SDL_MouseButtonEvent &event);
    void release();
    void releaseModifiers(std::vector<uint8_t> &keys);
    void endCapture();
    bool send(uint8_t code, bool down);
    void drawKey(const Key &key);
    void text(const std::string &label, SDL_FRect box, float size, SDL_Color ink);
};
}
