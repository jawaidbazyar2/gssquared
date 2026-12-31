
#include "TextInput.hpp"
#include <algorithm>
#include <cctype>
#include <SDL3/SDL_clipboard.h>
#include "SDL3/SDL_events.h"
#include "SDL3/SDL_timer.h"
#include "UIContext.hpp"

TextInput_t::TextInput_t(UIContext *ctx, const std::string& text, const Style_t& style) : Tile_t(ctx, style) {
    set_text(text);
}

void TextInput_t::set_selection_enabled(bool enabled) {
    selection_enabled = enabled;
    set_cursor_position(cursor_position);
}

void TextInput_t::set_max_length(int length) {
    max_length = length;
    if (max_length > 0 && text.size() > max_length) {
        text.resize(max_length);
        set_cursor_position(cursor_position);
    }
}

void TextInput_t::set_text(const std::string& value) {
    text = value.substr(0, max_length > 0 ? max_length : std::string::npos);
    set_cursor_position(0);
}

std::string TextInput_t::get_text() const {
    return text;
}

void TextInput_t::set_text_renderer(TextRenderer* text_renderer) {
    this->text_renderer = text_renderer;
    font_line_height = text_renderer->get_font_line_height();
    set_cursor_position(0);
}

int TextInput_t::prefix_width(int pos) const {
    if (pos <= 0 || !text_renderer) return 0;
    if (!text_renderer->font) return text_renderer->string_width(text.substr(0, pos));
    int width = 0;
    TTF_GetStringSize(text_renderer->font, text.c_str(), pos, &width, nullptr);
    return width;
}

void TextInput_t::set_cursor_position(int position) {
    drag = Drag::None;
    move_cursor(position, false);
}

void TextInput_t::move_cursor(int position, bool extend) {
    cursor_position = std::clamp(position, 0, static_cast<int>(text.size()));
    if (!extend) anchor = cursor_position;
    reset_cursor_blink();
}

void TextInput_t::set_edit_active(bool active) {
    edit_active = active;
    if (active) {
        reset_cursor_blink();
    } else {
        set_cursor_position(cursor_position);
        scroll_x = 0;
    }
}

void TextInput_t::reset_cursor_blink() {
    cursor_blink_ms = SDL_GetTicks();
    cursor_visible = true;
}

// Word selection uses the character under the pointer. Caret placement
// uses the nearer of its two edges, measured with the same font as render().
int TextInput_t::position_at(float x, bool word_mode) const {
    float pixel = x - tp.x - inset() + scroll_x;
    int lo = 0, hi = static_cast<int>(text.size());
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (prefix_width(mid + 1) <= pixel) lo = mid + 1;
        else hi = mid;
    }
    if (!word_mode && lo < text.size() &&
        pixel >= (prefix_width(lo) + prefix_width(lo + 1)) / 2.0f) ++lo;
    return lo;
}

void TextInput_t::select_word(int pos, bool begin) {
    if (text.empty()) return;
    auto group = [](unsigned char c) {
        if (std::isalnum(c) || c == '_') return 0;
        return std::isspace(c) ? 1 : 2;
    };
    int first = std::min(pos, static_cast<int>(text.size()) - 1);
    int last = first + 1;
    const int kind = group(text[first]);
    while (first > 0 && group(text[first - 1]) == kind) --first;
    while (last < text.size() && group(text[last]) == kind) ++last;
    if (begin) {
        word_start = first;
        word_end = last;
    }
    // Keep the entire original word selected when reversing direction.
    anchor = first < word_start ? word_end : word_start;
    move_cursor(first < word_start ? first : last, true);
}

void TextInput_t::replace_selection(std::string value) {
    const int first = std::min(anchor, cursor_position);
    const int count = std::abs(anchor - cursor_position);
    if (max_length > 0) {
        const size_t available = max_length - (text.size() - count);
        if (value.size() > available) value.resize(available);
    }
    text.replace(first, count, value);
    set_cursor_position(first + value.size());
}

void TextInput_t::clipboard_action(SDL_Keycode key) {
    if (key == SDLK_A) {
        anchor = 0;
        move_cursor(text.size(), true);
    } else if (key == SDLK_V) {
        char *raw = SDL_GetClipboardText();
        if (!raw) return;
        // Like keyboard input, accept printable ASCII on one line only.
        std::string value;
        for (const char *c = raw; *c && *c != '\r' && *c != '\n'; ++c) {
            if (*c >= 32 && *c <= 126) value += *c;
            if (max_length > 0 && value.size() >= max_length) break;
        }
        SDL_free(raw);
        if (!value.empty()) replace_selection(value);
    } else if (anchor != cursor_position) {
        auto selected = text.substr(std::min(anchor, cursor_position), std::abs(anchor - cursor_position));
        if (SDL_SetClipboardText(selected.c_str()) && key == SDLK_X) replace_selection("");
    }
}

void TextInput_t::set_enter_handler(EventHandler handler) {
    enter_handler = handler;
}

uint32_t TextInput_t::dim(uint32_t color, float level) {
    float r = (color & 0xFF000000) >> 24;
    float g = (color & 0x00FF0000) >> 16;
    float b = (color & 0x0000FF00) >> 8;
    float a = (color & 0x000000FF);

    r *= level;
    g *= level;
    b *= level;

    return ((int)r << 24) | ((int)g << 16) | ((int)b << 8) | (int)a;
}

uint32_t TextInput_t::cursor_color() const {
    // Contrast against field background (white cursor was invisible on light fields).
    const uint32_t bg = edit_active ? style.background_color : dim(style.background_color, 0.7f);
    const int r = (bg >> 24) & 0xFF;
    const int g = (bg >> 16) & 0xFF;
    const int b = (bg >> 8) & 0xFF;
    if (r + g + b > 380) {
        return 0x000000FF;
    }
    return 0xFFFFFFFF;
}

void TextInput_t::update() {
    if (!edit_active) return;
    const Uint64 now = SDL_GetTicks();
    const bool visible = ((now - cursor_blink_ms) / (kCursorBlinkPeriodMs / 2)) % 2 == 0;
    cursor_visible = visible;
}

void TextInput_t::render() {
    if (text_renderer == nullptr) {
        return;
    }

    // Advance blink even if the host only calls render() (e.g. debug window).
    update();

    uint32_t bgcolor = edit_active ? style.background_color : dim(style.background_color, 0.7f);

    SDL_FRect eb = {tp.x, tp.y, tp.w, tp.h};
    if (style.corner_radius > 0.0f) {
        ctx->fill_rounded_rect(eb, style.corner_radius, bgcolor);
        if (style.border_width > 0) {
            ctx->draw_rounded_rect(eb, style.corner_radius, style.border_color,
                                   static_cast<float>(style.border_width));
        }
    } else {
        ctx->fill_rect(eb, bgcolor);
        if (style.border_width > 0) {
            ctx->draw_rect(eb, style.border_color);
        }
    }

    SDL_Rect content = {int(tp.x) + inset(), int(tp.y + style.border_width),
                        int(tp.w) - 2 * inset(), int(tp.h) - 2 * int(style.border_width)};
    if (content.w <= 0 || content.h <= 0) return;
    SDL_Rect previous, clip = content;
    bool clipped = SDL_RenderClipEnabled(ctx->renderer);
    if (clipped) {
        SDL_GetRenderClipRect(ctx->renderer, &previous);
        if (!SDL_GetRectIntersection(&previous, &content, &clip)) return;
    }
    SDL_SetRenderClipRect(ctx->renderer, &clip);

    const int caret = prefix_width(cursor_position);
    if (edit_active) {
        scroll_x = std::clamp(scroll_x, std::max(0, caret - content.w + 1), caret);
        if (scroll_x > 0)
            scroll_x = std::min(scroll_x, std::max(0, prefix_width(text.size()) - content.w + 1));
    }
    const int eff_x = content.x - scroll_x;
    const int y = tp.y + style.padding;
    if (edit_active && anchor != cursor_position) {
        const int other = prefix_width(anchor);
        SDL_FRect highlight = {float(eff_x + std::min(caret, other)), float(y),
                               float(std::abs(caret - other)), float(font_line_height)};
        ctx->fill_rect(highlight, cursor_color() == 0xFFFFFFFF ? 0x286EBBFF : 0xA6D2FFFF);
    }

    text_renderer->set_color(
        (style.text_color >> 24) & 0xFF,
        (style.text_color >> 16) & 0xFF,
        (style.text_color >> 8) & 0xFF,
        style.text_color & 0xFF);
    text_renderer->render(text, eff_x, tp.y + style.padding);

    if (cursor_visible && edit_active && anchor == cursor_position) {
        ctx->line(eff_x + caret, y, eff_x + caret, y + font_line_height, cursor_color());
    }
    SDL_SetRenderClipRect(ctx->renderer, clipped ? &previous : nullptr);
}

void TextInput_t::clear_edit() {
    set_text("");
}

bool TextInput_t::handle_mouse_event(const SDL_Event& event) {
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
        const auto &b = event.button;
        const bool inside = b.x >= tp.x && b.x <= tp.x + tp.w && b.y >= tp.y && b.y <= tp.y + tp.h;
        set_edit_active(inside);
        if (!inside) return false;
        if (selection_enabled && b.clicks == 2) {
            drag = Drag::Word;
            select_word(position_at(b.x, true), true);
        } else {
            set_cursor_position(position_at(b.x, false));
            if (selection_enabled) drag = Drag::Character;
        }
        return true;
    }
    if (!edit_active) return false;
    if (drag != Drag::None) {
        if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
            drag = Drag::None;
            return true;
        }
        if (event.type == SDL_EVENT_MOUSE_MOTION) {
            if (!(event.motion.state & SDL_BUTTON_LMASK)) {
                drag = Drag::None;
                return false;
            }
            if (drag == Drag::Word) select_word(position_at(event.motion.x, true), false);
            else move_cursor(position_at(event.motion.x, false), true);
            return true;
        }
    }
    if (event.type != SDL_EVENT_KEY_DOWN) return false;
    drag = Drag::None;
    const auto key = event.key.key;
    if ((event.key.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) &&
        (key == SDLK_A || key == SDLK_X || key == SDLK_C || key == SDLK_V)) {
        if (selection_enabled && !event.key.repeat) clipboard_action(key);
        return true;
    }
    if (key == SDLK_LEFT || key == SDLK_RIGHT) {
        const bool extend = selection_enabled && (event.key.mod & SDL_KMOD_SHIFT);
        if (!extend && anchor != cursor_position) {
            set_cursor_position(key == SDLK_LEFT ? std::min(anchor, cursor_position)
                                                 : std::max(anchor, cursor_position));
        } else {
            move_cursor(cursor_position + (key == SDLK_LEFT ? -1 : 1), extend);
        }
        return true;
    }
    if (key == SDLK_BACKSPACE || key == SDLK_DELETE) {
        if (anchor == cursor_position) {
            move_cursor(cursor_position + (key == SDLK_BACKSPACE ? -1 : 1), true);
        }
        replace_selection("");
        return true;
    }
    if (key == SDLK_RETURN) {
        if (enter_handler) enter_handler(event);
        return true;
    }
    SDL_Keycode mapped = SDL_GetKeyFromScancode(event.key.scancode, event.key.mod, false);
    if (mapped >= 32 && mapped <= 126) {
        replace_selection(std::string(1, static_cast<char>(mapped)));
        return true;
    }
    return false;
}
