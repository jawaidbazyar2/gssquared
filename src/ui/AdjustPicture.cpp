/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar
 *
 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.
 *
 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.
 *
 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "AdjustPicture.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

#include "computer.hpp"
#include "videosystem.hpp"
#include "util/MonitorControls.hpp"

namespace {

constexpr float kPad = 8.0f;
constexpr float kGap = 10.0f;
constexpr float kTrackH = 110.0f;
constexpr float kTrackV = 130.0f;
constexpr float kResetW = 70.0f;
constexpr float kResetH = 28.0f;
constexpr float kBtnGap = 6.0f;

float label_reserve(const Slider_t *slider, TextRenderer *tr) {
    if (!slider || slider->label().empty() || !tr) {
        return 0.0f;
    }
    return static_cast<float>(tr->get_font_line_height()) + 4.0f;
}

bool point_in_slider(Slider_t *s, float x, float y) {
    if (!s || !s->is_visible()) {
        return false;
    }
    float tx = 0.0f;
    float ty = 0.0f;
    float tw = 0.0f;
    float th = 0.0f;
    s->get_tile_position(tx, ty);
    s->get_tile_size(&tw, &th);
    return x >= tx && x <= tx + tw && y >= ty && y <= ty + th;
}

}  // namespace

AdjustPicture::AdjustPicture(UIContext *ctx, computer_t *computer)
    : Container_t(ctx, Style_t{}), computer_(computer), mi_(getMenuInterface()) {
    style.background_color = 0x00000000;
    style.border_width = 0;
    style.padding = 0;

    Style_t slider_style;
    slider_style.hover_color = 0x4C8CFFFF;
    slider_style.text_color = 0x000000FF;
    slider_style.padding = 0;
    slider_style.border_width = 0;

    hue_ = new Slider_t(ctx, slider_style,
                        MonitorControls::kHueMin, MonitorControls::kHueMax,
                        MonitorControls::kHueReset, MonitorControls::kHueQuantum,
                        SliderAxis::Horizontal);
    hue_->set_label("Hue");
    hue_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) { c.hue = static_cast<float>(v); }, amount);
    });

    sat_ = new Slider_t(ctx, slider_style,
                        MonitorControls::kSatMin, MonitorControls::kSatMax,
                        MonitorControls::kSatReset, MonitorControls::kSatQuantum,
                        SliderAxis::Horizontal);
    sat_->set_label("Saturation");
    sat_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) { c.saturation = static_cast<float>(v); }, amount);
    });

    hpos_ = new Slider_t(ctx, slider_style,
                         MonitorControls::kHGeomMin, MonitorControls::kHGeomMax,
                         0.0, MonitorControls::kGeomQuantum,
                         SliderAxis::Horizontal);
    hpos_->set_label("H pos");
    hpos_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) {
            c.hpos = -static_cast<int32_t>(std::lround(v));
        }, amount);
    });

    hsize_ = new Slider_t(ctx, slider_style,
                          MonitorControls::kHGeomMin, MonitorControls::kHGeomMax,
                          0.0, MonitorControls::kGeomQuantum,
                          SliderAxis::Horizontal);
    hsize_->set_label("H size");
    hsize_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) {
            c.hsize = -static_cast<int32_t>(std::lround(v));
        }, amount);
    });

    vpos_ = new Slider_t(ctx, slider_style,
                         MonitorControls::kVGeomMin, MonitorControls::kVGeomMax,
                         0.0, MonitorControls::kGeomQuantum,
                         SliderAxis::Vertical);
    vpos_->set_label("V pos");
    vpos_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) {
            c.vpos = static_cast<int32_t>(std::lround(v));
        }, amount);
    });

    vsize_ = new Slider_t(ctx, slider_style,
                          MonitorControls::kVGeomMin, MonitorControls::kVGeomMax,
                          0.0, MonitorControls::kGeomQuantum,
                          SliderAxis::Vertical);
    vsize_->set_label("V size");
    vsize_->on_change([this](double amount) {
        apply_field([](MonitorControls &c, double v) {
            c.vsize = static_cast<int32_t>(std::lround(v));
        }, amount);
    });

    Style_t btn;
    btn.background_color = 0xE0E0FFFF;
    btn.text_color = 0x000000FF;
    btn.border_width = 1;
    btn.border_color = 0x000000FF;
    btn.padding = 2;
    reset_ = new Button_t(ctx, "Reset", btn);
    reset_->size(kResetW, kResetH);
    reset_->on_click([this](const SDL_Event &) -> bool {
        Slider_t *all[] = {hue_, sat_, hpos_, hsize_, vpos_, vsize_};
        for (Slider_t *s : all) {
            if (s && s->is_visible()) {
                s->reset();
            }
        }
        return true;
    });

    close_btn_ = new Button_t(ctx, "Close", btn);
    close_btn_->size(kResetW, kResetH);
    close_btn_->on_click([this](const SDL_Event &) -> bool {
        close();
        return true;
    });

    add(hue_);
    add(sat_);
    add(hpos_);
    add(hsize_);
    add(vpos_);
    add(vsize_);
    add(reset_);
    add(close_btn_);
    set_visible(false);
}

AdjustPicture::~AdjustPicture() {
    close();
}

void AdjustPicture::apply_field(void (*write)(MonitorControls &, double), double amount) {
    if (!mi_ || !write) {
        return;
    }
    MonitorControls c = mi_->getMonitorControls();
    write(c, amount);
    mi_->setMonitorControls(c);
}

bool AdjustPicture::color_engine() const {
    if (!mi_) {
        return false;
    }
    const int mon = mi_->getCurrentMonitor();
    return mon == MONITOR_COMPOSITE || mon == MONITOR_GS_COMPOSITE;
}

void AdjustPicture::update_color_visibility() {
    const bool color = color_engine();
    hue_->set_visible(color);
    sat_->set_visible(color);
    if (color_visible_ != color) {
        color_visible_ = color;
        if (focused_ && !focused_->is_visible()) {
            focused_ = hpos_;
        }
        if (is_visible()) {
            layout();
        }
    }
}

void AdjustPicture::sync_from_store() {
    if (!mi_) {
        return;
    }
    const MonitorControls c = mi_->getMonitorControls();
    hue_->set_amount(c.hue);
    sat_->set_amount(c.saturation);
    hpos_->set_amount(-c.hpos);
    hsize_->set_amount(-c.hsize);
    vpos_->set_amount(c.vpos);
    vsize_->set_amount(c.vsize);
}

void AdjustPicture::hold_capture() {
    if (capture_held_ || !computer_ || !computer_->video_system) {
        return;
    }
    computer_->video_system->push_mouse_capture(false);
    capture_held_ = true;
}

void AdjustPicture::release_capture() {
    if (!capture_held_ || !computer_ || !computer_->video_system) {
        return;
    }
    computer_->video_system->pop_mouse_capture();
    capture_held_ = false;
}

void AdjustPicture::open() {
    if (is_visible()) {
        return;
    }
    set_visible(true);
    color_visible_ = !color_engine();
    update_color_visibility();
    sync_from_store();
    focused_ = color_visible_ ? hue_ : hpos_;
    refresh_geometry();
    layout();
    hold_capture();
}

void AdjustPicture::close() {
    if (!is_visible() && !capture_held_) {
        return;
    }
    if (is_visible()) {
        set_visible(false);
        focused_ = nullptr;
        if (mi_) {
            mi_->persistMonitorControls();
        }
    }
    release_capture();
}

void AdjustPicture::toggle() {
    if (is_open()) {
        close();
    } else {
        open();
    }
}

void AdjustPicture::refresh_geometry() {
    if (!ctx || !ctx->window) {
        return;
    }
    int w = 0;
    int h = 0;
    SDL_GetWindowSize(ctx->window, &w, &h);
    window_w_ = w;
    window_h_ = h;
    plate_color_ = 0x404040E0;
    if (computer_ && computer_->platform) {
        plate_color_ = (computer_->platform->case_color & 0xFFFFFF00) | 0xE0;
    }
}

void AdjustPicture::update() {
    if (!is_visible()) {
        return;
    }
    update_color_visibility();
    const int prev_w = window_w_;
    const int prev_h = window_h_;
    refresh_geometry();
    if (prev_w != window_w_ || prev_h != window_h_) {
        layout();
    }
}

void AdjustPicture::layout() {
    if (!ctx || window_w_ <= 0 || window_h_ <= 0) {
        return;
    }
    TextRenderer *tr = ctx->text_render;

    auto layout_h = [&](Slider_t *s, float x, float y) {
        const float h = label_reserve(s, tr) + s->thumb_across() + 12.0f;
        s->set_position(x, y);
        s->size(kTrackH, std::max(h, 28.0f));
    };
    auto layout_v = [&](Slider_t *s, float x, float y) {
        const float w = std::max(36.0f, s->thumb_across() + 16.0f);
        s->set_position(x, y);
        s->size(w, kTrackV + label_reserve(s, tr));
    };

    layout_v(vpos_, 0.0f, 0.0f);
    layout_v(vsize_, 0.0f, 0.0f);
    float vw1 = 0.0f, vh1 = 0.0f, vw2 = 0.0f, vh2 = 0.0f;
    vpos_->get_tile_size(&vw1, &vh1);
    vsize_->get_tile_size(&vw2, &vh2);
    const float v_w = std::max(vw1, vw2);
    const float v_h = std::max(vh1, vh2);

    std::vector<Slider_t *> bottom;
    if (hue_->is_visible()) {
        bottom.push_back(hue_);
    }
    if (sat_->is_visible()) {
        bottom.push_back(sat_);
    }
    bottom.push_back(hpos_);
    bottom.push_back(hsize_);

    float row_w = 0.0f;
    float row_h = 0.0f;
    for (Slider_t *s : bottom) {
        layout_h(s, 0.0f, 0.0f);
        float w = 0.0f, h = 0.0f;
        s->get_tile_size(&w, &h);
        row_w += w + kGap;
        row_h = std::max(row_h, h);
    }
    row_w += kResetW;
    const float btn_stack_h = kResetH * 2.0f + kBtnGap;
    row_h = std::max(row_h, btn_stack_h);

    bottom_plate_.w = row_w + kPad * 2.0f;
    bottom_plate_.h = row_h + kPad * 2.0f;
    bottom_plate_.x = std::max(kPad, (static_cast<float>(window_w_) - bottom_plate_.w) * 0.5f);
    bottom_plate_.y = static_cast<float>(window_h_) - kPad - bottom_plate_.h;
    if (bottom_plate_.y < kPad) {
        bottom_plate_.y = kPad;
    }

    float x = bottom_plate_.x + kPad;
    const float y_row = bottom_plate_.y + kPad;
    for (Slider_t *s : bottom) {
        float w = 0.0f, h = 0.0f;
        s->get_tile_size(&w, &h);
        s->set_position(x, y_row + (row_h - h) * 0.5f);
        x += w + kGap;
    }
    const float btn_y = y_row + (row_h - btn_stack_h) * 0.5f;
    reset_->set_position(x, btn_y);
    close_btn_->set_position(x, btn_y + kResetH + kBtnGap);

    right_plate_.w = v_w * 2.0f + kGap + kPad * 2.0f;
    right_plate_.h = v_h + kPad * 2.0f;
    right_plate_.x = static_cast<float>(window_w_) - kPad - right_plate_.w;
    right_plate_.y = bottom_plate_.y - kGap - right_plate_.h;
    if (right_plate_.y < kPad) {
        right_plate_.y = kPad;
    }
    if (right_plate_.x < kPad) {
        right_plate_.x = kPad;
    }

    vpos_->set_position(right_plate_.x + kPad, right_plate_.y + kPad);
    vsize_->set_position(right_plate_.x + kPad + v_w + kGap, right_plate_.y + kPad);
}

void AdjustPicture::render() {
    if (!is_visible() || !ctx) {
        return;
    }
    update_color_visibility();
    refresh_geometry();
    layout();

    SDL_SetRenderDrawBlendMode(ctx->renderer, SDL_BLENDMODE_BLEND);
    ctx->fill_rect(right_plate_, plate_color_);
    ctx->fill_rect(bottom_plate_, plate_color_);

    for (Tile_t *tile : tiles) {
        if (tile && tile->is_visible()) {
            tile->render();
        }
    }
}

Slider_t *AdjustPicture::slider_at(float x, float y) {
    Slider_t *all[] = {hue_, sat_, hpos_, hsize_, vpos_, vsize_};
    for (Slider_t *s : all) {
        if (point_in_slider(s, x, y)) {
            return s;
        }
    }
    return nullptr;
}

bool AdjustPicture::handle_keys(const SDL_Event &event) {
    const bool down = event.type == SDL_EVENT_KEY_DOWN;
    const bool up = event.type == SDL_EVENT_KEY_UP;
    if (!down && !up) {
        return false;
    }
    const SDL_Keycode key = event.key.key;
    if (key == SDLK_F4) {
        return false;
    }
    if (key == SDLK_ESCAPE) {
        if (down) {
            close();
        }
        return true;
    }
    const bool arrow = key == SDLK_LEFT || key == SDLK_RIGHT || key == SDLK_UP || key == SDLK_DOWN;
    if (!arrow) {
        return true;
    }
    if (!down) {
        return true;
    }
    if (!focused_ || !focused_->is_visible()) {
        focused_ = hpos_;
    }
    const int steps = (event.key.mod & SDL_KMOD_SHIFT) ? 10 : 1;
    if (focused_->axis() == SliderAxis::Horizontal) {
        if (key == SDLK_RIGHT) {
            focused_->nudge(steps);
        } else if (key == SDLK_LEFT) {
            focused_->nudge(-steps);
        }
    } else {
        if (key == SDLK_UP) {
            focused_->nudge(steps);
        } else if (key == SDLK_DOWN) {
            focused_->nudge(-steps);
        }
    }
    return true;
}

bool AdjustPicture::handle_mouse_event(const SDL_Event &event) {
    if (!is_visible()) {
        return false;
    }
    update_color_visibility();

    if (handle_keys(event)) {
        return true;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
        Slider_t *hit = slider_at(static_cast<float>(event.button.x),
                                  static_cast<float>(event.button.y));
        if (hit) {
            focused_ = hit;
        }
    }

    for (Tile_t *tile : tiles) {
        if (tile && tile->is_visible() && tile->handle_mouse_event(event)) {
            return true;
        }
    }
    return false;
}
