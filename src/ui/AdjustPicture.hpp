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
#pragma once

#include <SDL3/SDL.h>

#include "Button.hpp"
#include "Container.hpp"
#include "Slider.hpp"
#include "util/MenuInterface.h"

struct computer_t;

/**
 * Bezel overlay for hue, saturation, and H/V size and position.
 * Lives on OSD's ncontainers list (window overlay, not the Control Panel).
 */
class AdjustPicture : public Container_t {
public:
    AdjustPicture(UIContext *ctx, computer_t *computer);
    ~AdjustPicture() override;

    bool is_open() const { return is_visible(); }
    void open();
    void close();
    void toggle();

    void update() override;
    void render() override;
    void layout() override;
    bool handle_mouse_event(const SDL_Event &event) override;

private:
    void sync_from_store();
    void update_color_visibility();
    bool color_engine() const;
    void apply_field(void (*write)(MonitorControls &, double), double amount);
    Slider_t *slider_at(float x, float y);
    bool handle_keys(const SDL_Event &event);
    void hold_capture();
    void release_capture();
    void refresh_geometry();

    computer_t *computer_ = nullptr;
    MenuInterface *mi_ = nullptr;
    bool capture_held_ = false;
    int window_w_ = 0;
    int window_h_ = 0;
    uint32_t plate_color_ = 0x404040E0;
    bool color_visible_ = true;

    Slider_t *hue_ = nullptr;
    Slider_t *sat_ = nullptr;
    Slider_t *hpos_ = nullptr;
    Slider_t *hsize_ = nullptr;
    Slider_t *vpos_ = nullptr;
    Slider_t *vsize_ = nullptr;
    Button_t *reset_ = nullptr;
    Button_t *close_btn_ = nullptr;
    Slider_t *focused_ = nullptr;

    SDL_FRect right_plate_{};
    SDL_FRect bottom_plate_{};
};
