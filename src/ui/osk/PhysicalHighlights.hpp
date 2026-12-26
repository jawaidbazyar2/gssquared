#pragma once
#include "mbus/KeyboardState.hpp"
#include <vector>

namespace osk {

// Derived visual state only. Several physical presses can light one cap.
class PhysicalHighlights {
public:
    // Recompute from the complete held set, including releases and remaps.
    bool update(const KeyboardState &state);
    bool pressed(uint8_t code) const { return held[code]; }
    bool unmatched(uint8_t code) const { return fallback[code]; }
    bool suggestShift() const { return suggest; }
    uint8_t annotation(uint8_t code) const { return extra[code]; }

private:
    struct Match { uint8_t code; bool shift; };
    std::array<std::vector<Match>,128> lookup;
    int language = -1;
    KeyboardState previous{};
    std::bitset<128> held, fallback;
    std::array<uint8_t,128> extra{};
    bool suggest = false;
    void rebuild(uint8_t lang);
    void highlight(uint8_t position, KeyboardState::Translation press, adb_mod_key_t live);
};
}
