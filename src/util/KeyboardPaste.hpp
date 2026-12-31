#pragma once

#include <string>

// One guest Return per host line break. Keep consecutive blank lines.
inline std::string normalize_keyboard_paste(std::string text) {
    size_t out = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') ++i;
        text[out++] = c == '\n' ? '\r' : c;
    }
    text.resize(out);
    return text;
}
