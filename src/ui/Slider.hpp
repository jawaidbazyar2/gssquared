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
#pragma once

#include <functional>
#include <string>

#include "Tile.hpp"

enum class SliderAxis { Horizontal, Vertical };

/**
 * A knob on a track. Amount is a double at the boundary; the stored
 * position is an integer tick index: amount = min + index * quantum.
 *
 * Tile_t::value() is unused (button identity). Geometry uses Tile_t::set_position.
 */
class Slider_t : public Tile_t {
public:
    using ChangeHandler = std::function<void(double amount)>;

    Slider_t(UIContext *ctx, const Style_t &style,
             double min, double max, double reset, double quantum,
             SliderAxis axis);

    double amount() const;
    /** Snaps onto a tick. Does not call on_change. */
    void set_amount(double v);
    /** Snaps to the reset tick and notifies if the index changes. */
    void reset();
    void on_change(ChangeHandler cb) { change_cb_ = std::move(cb); }

    /** Move by `steps` ticks (positive toward max: right / up). */
    void nudge(int steps);

    /** Thumb size in points: along the track, and across it. Clamped to at least 4. */
    void set_thumb_size(float along, float across);
    float thumb_along() const { return thumb_along_; }
    float thumb_across() const { return thumb_across_; }

    /** Caption drawn with the UI font: above a horizontal track, under a vertical one. */
    void set_label(const std::string &text) { label_ = text; }
    const std::string &label() const { return label_; }

    SliderAxis axis() const { return axis_; }

    void render() override;
    bool handle_mouse_event(const SDL_Event &event) override;

private:
    static constexpr float kTrackThickness = 4.0f;
    static constexpr float kTickAcross = 10.0f;
    static constexpr float kTrackPad = 2.0f;
    static constexpr float kMinThumb = 4.0f;
    static constexpr float kLabelGap = 4.0f;

    int snap_index(double v) const;
    int clamp_index(int index) const;
    void apply_index(int index, bool notify);

    bool gestures_ok() const { return tick_max_ > 0; }
    bool point_in_tile(float x, float y) const;

    /** Origin is the min end (left or bottom center). Travel is min→max. */
    void track_span(float &origin, float &travel) const;
    int index_from_point(float x, float y) const;
    SDL_FRect thumb_rect() const;
    SDL_FRect track_rect() const;
    void tick_center(int index, float &cx, float &cy) const;
    float thumb_radius() const;
    float tick_across() const;
    float label_band() const;
    void track_bounds(float &x, float &y, float &w, float &h) const;

    double min_ = 0.0;
    double quantum_ = 1.0;
    int tick_max_ = 0;
    int reset_index_ = 0;
    int index_ = 0;
    SliderAxis axis_ = SliderAxis::Horizontal;
    float thumb_along_ = 10.0f;
    float thumb_across_ = 12.0f;
    std::string label_;

    bool dragging_ = false;

    ChangeHandler change_cb_;
};
