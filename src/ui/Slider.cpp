/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "Slider.hpp"

#include <algorithm>
#include <cmath>

namespace {

constexpr uint32_t kTrackFill = 0x1A1A1AFF;
constexpr uint32_t kTickColor = 0xD8D8D8FF;
constexpr uint32_t kThumbFill = 0xF2F2F2FF;
constexpr uint32_t kThumbOutline = 0x0A0A0AFF;

}  // namespace

Slider_t::Slider_t(UIContext *ctx, const Style_t &style,
                   double min, double max, double reset, double quantum,
                   SliderAxis axis)
    : Tile_t(ctx, style), min_(min), quantum_(quantum), axis_(axis) {
    set_padding(0);

    if (min < max && quantum > 0.0) {
        tick_max_ = static_cast<int>(std::floor((max - min) / quantum));
        if (tick_max_ < 0) {
            tick_max_ = 0;
        }
        quantum_ = quantum;
    } else {
        tick_max_ = 0;
        quantum_ = (quantum > 0.0) ? quantum : 1.0;
    }

    reset_index_ = snap_index(reset);
    index_ = reset_index_;
}

double Slider_t::amount() const {
    return min_ + static_cast<double>(index_) * quantum_;
}

void Slider_t::set_amount(double v) {
    apply_index(snap_index(v), false);
}

void Slider_t::reset() {
    apply_index(reset_index_, true);
}

void Slider_t::nudge(int steps) {
    if (!gestures_ok() || steps == 0) {
        return;
    }
    apply_index(index_ + steps, true);
}

void Slider_t::set_thumb_size(float along, float across) {
    thumb_along_ = std::max(kMinThumb, along);
    thumb_across_ = std::max(kMinThumb, across);
}

float Slider_t::thumb_radius() const {
    const float smaller = std::min(thumb_along_, thumb_across_);
    return std::max(1.0f, smaller * 0.3f);
}

float Slider_t::tick_across() const {
    return std::max(kTickAcross, thumb_across_);
}

float Slider_t::label_band() const {
    if (label_.empty() || !ctx || !ctx->text_render) {
        return 0.0f;
    }
    return static_cast<float>(ctx->text_render->get_font_line_height()) + kLabelGap;
}

void Slider_t::track_bounds(float &x, float &y, float &w, float &h) const {
    x = tp.x;
    y = tp.y;
    w = tp.w;
    h = tp.h;
    const float band = label_band();
    if (band <= 0.0f) {
        return;
    }
    if (axis_ == SliderAxis::Horizontal) {
        y += band;
        h -= band;
    } else {
        h -= band;
    }
    if (h < 0.0f) {
        h = 0.0f;
    }
}

int Slider_t::snap_index(double v) const {
    if (tick_max_ <= 0 || quantum_ <= 0.0) {
        return 0;
    }
    const double raw = (v - min_) / quantum_;
    return clamp_index(static_cast<int>(std::lround(raw)));
}

int Slider_t::clamp_index(int index) const {
    if (index < 0) {
        return 0;
    }
    if (index > tick_max_) {
        return tick_max_;
    }
    return index;
}

void Slider_t::apply_index(int index, bool notify) {
    const int clamped = clamp_index(index);
    if (clamped == index_) {
        return;
    }
    index_ = clamped;
    if (notify && change_cb_) {
        change_cb_(amount());
    }
}

bool Slider_t::point_in_tile(float x, float y) const {
    return x >= tp.x && x <= tp.x + tp.w && y >= tp.y && y <= tp.y + tp.h;
}

void Slider_t::track_span(float &origin, float &travel) const {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    track_bounds(x, y, w, h);
    const float half = thumb_along_ * 0.5f;
    if (axis_ == SliderAxis::Horizontal) {
        origin = x + half;
        travel = w - thumb_along_;
    } else {
        origin = y + h - half;
        travel = h - thumb_along_;
    }
    if (travel < 0.0f) {
        travel = 0.0f;
    }
}

int Slider_t::index_from_point(float x, float y) const {
    if (tick_max_ <= 0) {
        return 0;
    }
    float origin = 0.0f;
    float travel = 0.0f;
    track_span(origin, travel);
    if (travel <= 0.0f) {
        return 0;
    }
    float t;
    if (axis_ == SliderAxis::Horizontal) {
        t = (x - origin) / travel;
    } else {
        t = (origin - y) / travel;
    }
    if (t < 0.0f) {
        t = 0.0f;
    }
    if (t > 1.0f) {
        t = 1.0f;
    }
    return clamp_index(static_cast<int>(std::lround(t * static_cast<float>(tick_max_))));
}

void Slider_t::tick_center(int index, float &cx, float &cy) const {
    float origin = 0.0f;
    float travel = 0.0f;
    track_span(origin, travel);
    const float t = (tick_max_ > 0) ? (static_cast<float>(index) / static_cast<float>(tick_max_)) : 0.0f;
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    track_bounds(x, y, w, h);
    if (axis_ == SliderAxis::Horizontal) {
        cx = origin + t * travel;
        cy = y + h * 0.5f;
    } else {
        cx = x + w * 0.5f;
        cy = origin - t * travel;
    }
}

SDL_FRect Slider_t::thumb_rect() const {
    float cx = 0.0f;
    float cy = 0.0f;
    tick_center(index_, cx, cy);
    if (axis_ == SliderAxis::Horizontal) {
        return {cx - thumb_along_ * 0.5f, cy - thumb_across_ * 0.5f, thumb_along_, thumb_across_};
    }
    return {cx - thumb_across_ * 0.5f, cy - thumb_along_ * 0.5f, thumb_across_, thumb_along_};
}

SDL_FRect Slider_t::track_rect() const {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    track_bounds(x, y, w, h);
    if (axis_ == SliderAxis::Horizontal) {
        const float ty = y + (h - kTrackThickness) * 0.5f;
        return {x + kTrackPad, ty, w - kTrackPad * 2.0f, kTrackThickness};
    }
    const float tx = x + (w - kTrackThickness) * 0.5f;
    return {tx, y + kTrackPad, kTrackThickness, h - kTrackPad * 2.0f};
}

void Slider_t::render() {
    if (!visible) {
        return;
    }

    const SDL_FRect track = track_rect();
    ctx->fill_rounded_rect(track, kTrackThickness * 0.5f, opaque(kTrackFill));

    if (tick_max_ > 0) {
        float rx = 0.0f;
        float ry = 0.0f;
        tick_center(reset_index_, rx, ry);
        const float tick = tick_across();
        if (axis_ == SliderAxis::Horizontal) {
            ctx->fill_rect({rx, ry - tick * 0.5f, 1.0f, tick}, opaque(kTickColor));
        } else {
            ctx->fill_rect({rx - tick * 0.5f, ry, tick, 1.0f}, opaque(kTickColor));
        }
    }

    const SDL_FRect thumb = thumb_rect();
    const uint32_t fill = (is_hovering || dragging_) ? style.hover_color : kThumbFill;
    const float radius = thumb_radius();
    ctx->fill_rounded_rect(thumb, radius, opaque(fill));
    ctx->draw_rounded_rect(thumb, radius, opaque(kThumbOutline), 1.0f);

    if (!label_.empty() && ctx->text_render) {
        TextRenderer *tr = ctx->text_render;
        tr->set_color(
            static_cast<uint8_t>(style.text_color >> 24),
            static_cast<uint8_t>(style.text_color >> 16),
            static_cast<uint8_t>(style.text_color >> 8),
            static_cast<uint8_t>(style.text_color));
        const int line_h = tr->get_font_line_height();
        if (axis_ == SliderAxis::Horizontal) {
            tr->render(label_, static_cast<int>(tp.x), static_cast<int>(tp.y));
        } else {
            tr->render(label_, static_cast<int>(tp.x + tp.w * 0.5f),
                       static_cast<int>(tp.y + tp.h - static_cast<float>(line_h)),
                       TEXT_ALIGN_CENTER);
        }
    }
}

bool Slider_t::handle_mouse_event(const SDL_Event &event) {
    if (!visible) {
        return false;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_LEFT) {
        if (dragging_) {
            dragging_ = false;
            return true;
        }
        return false;
    }

    if (event.type == SDL_EVENT_MOUSE_MOTION) {
        const float mx = event.motion.x;
        const float my = event.motion.y;
        const bool inside = point_in_tile(mx, my);
        if (is_hovering != inside) {
            is_hovering = inside;
            on_hover_changed(is_hovering);
        }
        if (dragging_) {
            apply_index(index_from_point(mx, my), true);
            return true;
        }
        return false;
    }

    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN && event.button.button == SDL_BUTTON_LEFT) {
        const float mx = static_cast<float>(event.button.x);
        const float my = static_cast<float>(event.button.y);
        if (!point_in_tile(mx, my)) {
            return false;
        }
        if (event.button.clicks >= 2) {
            dragging_ = false;
            reset();
            return true;
        }
        apply_index(index_from_point(mx, my), true);
        dragging_ = gestures_ok();
        return true;
    }

    if (event.type == SDL_EVENT_MOUSE_WHEEL) {
        const float mx = event.wheel.mouse_x;
        const float my = event.wheel.mouse_y;
        if (!point_in_tile(mx, my) && !is_hovering) {
            return false;
        }
        if (!gestures_ok()) {
            return true;
        }
        int steps = static_cast<int>(std::lround(event.wheel.y));
        if (steps == 0) {
            if (event.wheel.y > 0.0f) {
                steps = 1;
            } else if (event.wheel.y < 0.0f) {
                steps = -1;
            } else if (event.wheel.x > 0.0f) {
                steps = 1;
            } else if (event.wheel.x < 0.0f) {
                steps = -1;
            }
        }
        if (steps != 0) {
            nudge(steps);
        }
        return true;
    }

    if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE) {
        if (is_hovering) {
            is_hovering = false;
            on_hover_changed(false);
        }
        dragging_ = false;
    }

    return false;
}
