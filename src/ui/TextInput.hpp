#pragma once

#include "Tile.hpp"


class TextInput_t : public Tile_t {
public:
    TextInput_t(UIContext *ctx, const std::string& text, const Style_t& style = Style_t());
    void render() override;
    void update() override;
    static uint32_t dim(uint32_t color, float level);
    void set_text_renderer(TextRenderer* text_renderer);
    void set_text(const std::string& text);
    std::string get_text() const;
    void set_cursor_position(int position);
    void set_selection_enabled(bool enabled);
    void set_max_length(int max_length);
    bool handle_mouse_event(const SDL_Event& event) override;
    void set_edit_active(bool active);
    bool is_edit_active() const { return edit_active; }
    void set_enter_handler(EventHandler handler);
    void clear_edit();
    /** True while editing (hosts that skip idle frames should keep redrawing for blink). */
    bool needs_redraw() const { return edit_active; }

protected:
    using EventHandler = std::function<bool(const SDL_Event&)>;

    int prefix_width(int pos) const;
    int position_at(float x, bool word_mode) const;
    void move_cursor(int position, bool extend);
    void select_word(int pos, bool begin);
    void replace_selection(std::string value);
    void clipboard_action(SDL_Keycode key);
    int inset() const { return style.padding + style.border_width; }
    enum class Drag { None, Character, Word };
    Drag drag = Drag::None;
    bool selection_enabled = true;
    int anchor = 0;
    int word_start = 0, word_end = 0;
    int scroll_x = 0;
    void reset_cursor_blink();
    uint32_t cursor_color() const;

    std::string text;
    int cursor_position = 0;
    bool cursor_visible = true;
    Uint64 cursor_blink_ms = 0;
    static constexpr Uint64 kCursorBlinkPeriodMs = 530;
    TextRenderer* text_renderer = nullptr;
    int font_line_height = 0;
    int max_length = 0; // 0 default means no limit
    bool edit_active = false;
    EventHandler enter_handler = nullptr;
};
