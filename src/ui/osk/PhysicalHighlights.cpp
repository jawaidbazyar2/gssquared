#include "PhysicalHighlights.hpp"
#include "IIgsKeyboard.hpp"
#include "devices/adb/ADB_ASCII.hpp"

namespace osk {
namespace {
bool keypad(uint8_t code) {
    return code >= ADB_KEYPAD_PERIOD && code <= ADB_KEYPAD_9;
}

bool samePresses(const KeyboardState &a, const KeyboardState &b) {
    if (a.physical != b.physical) return false;
    if (a.physical.none()) return true;
    for (size_t i = 0; i < a.physical.size(); ++i) {
        if (!a.physical[i]) continue;
        if (a.translated[i].byte != b.translated[i].byte ||
            a.translated[i].modifiers.value != b.translated[i].modifiers.value) return false;
    }
    return true;
}
}

void PhysicalHighlights::rebuild(uint8_t lang) {
    language = lang;
    for (auto &matches : lookup) matches.clear();
    for (const auto &key : iigs::keys) {
        if (!key.label.empty()) continue;
        for (bool shift : {false, true}) {
            adb_mod_key_t mods{};
            mods.shift = shift;
            auto byte = adb_ascii::original_key(lang, key.code, mods);
            if (byte >= 0x21 && byte < 0x7f)
                lookup[byte].push_back({key.code, shift});
        }
    }
}

void PhysicalHighlights::highlight(uint8_t position, KeyboardState::Translation press,
                                   adb_mod_key_t live) {
    // The modern ISO extra key has no separate cap on the original board.
    const uint8_t native = position == ADB_ISO_102 ? uint8_t(ADB_GRAVE) : position;
    if (press.modifiers.ctrl || press.byte < 0x21 || press.byte == 0x7f || press.byte == 0xff) {
        held.set(native);
        return;
    }
    if (press.byte >= lookup.size() || lookup[press.byte].empty()) {
        held.set(native);
        fallback.set(native);
        return;
    }

    // Candidates are already in geometry order, unshifted first.
    const auto &matches = lookup[press.byte];
    auto best = matches.front();
    for (const auto &match : matches) {
        if (match.code == native) {
            best = match;
            break;
        }
        if (keypad(best.code) != keypad(native) && keypad(match.code) == keypad(native))
            best = match;
    }
    held.set(best.code);
    live.ctrl = 0; // Same readable legend policy as the window.
    if (adb_ascii::original_key(language, best.code, live) != press.byte) {
        extra[best.code] = press.byte;
        if (best.shift && !live.shift) suggest = true;
    }
}

bool PhysicalHighlights::update(const KeyboardState &state) {
    if (language != state.language) rebuild(state.language);
    else if (previous.modifiers.value == state.modifiers.value && samePresses(previous, state))
        return false;
    previous = state;
    held.reset();
    fallback.reset();
    extra.fill(0);
    suggest = false;
    for (size_t i = 0; i < state.physical.size(); ++i) {
        if (state.physical[i]) highlight(i, state.translated[i], state.modifiers);
    }
    return true;
}
}
