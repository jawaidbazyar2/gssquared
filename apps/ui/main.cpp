#include "gs2.hpp"

#include "ui/Style.hpp"
#include "ui/Tile.hpp"
#include "ui/Button.hpp"
#include "ui/Slider.hpp"

#include <algorithm>
#include <cstdio>

gs2_app_t gs2_app_values;

namespace {

constexpr float kPlatePad = 8.0f;
constexpr uint32_t kPlateFill = 0x404040E0;
constexpr float kTrackLenH = 280.0f;
constexpr float kTrackLenV = 220.0f;

SDL_FRect plate_around(const Slider_t &slider) {
    float x = 0.0f;
    float y = 0.0f;
    float w = 0.0f;
    float h = 0.0f;
    slider.get_tile_position(x, y);
    slider.get_tile_size(&w, &h);
    return {x - kPlatePad, y - kPlatePad, w + kPlatePad * 2.0f, h + kPlatePad * 2.0f};
}

float label_reserve(const Slider_t &slider, TextRenderer *tr) {
    if (slider.label().empty() || !tr) {
        return 0.0f;
    }
    return static_cast<float>(tr->get_font_line_height()) + 4.0f;
}

void layout_horizontal(Slider_t &slider, float x, float y, TextRenderer *tr) {
    const float h = label_reserve(slider, tr) + slider.thumb_across() + 12.0f;
    slider.set_position(x, y);
    slider.size(kTrackLenH, std::max(h, 28.0f));
}

void layout_vertical(Slider_t &slider, float x, float y, TextRenderer *tr) {
    const float w = std::max(36.0f, slider.thumb_across() + 16.0f);
    const float h = kTrackLenV + label_reserve(slider, tr);
    slider.set_position(x, y);
    slider.size(w, h);
}

}  // namespace

int main(int argc, char **argv) {
    printf("Starting UI test...\n");

    SDL_Init(SDL_INIT_VIDEO);
    SDL_Window *window = SDL_CreateWindow("UI Test", 640, 480, SDL_WINDOW_RESIZABLE);
    if (!window) {
        printf("Failed to create window\n");
        return 1;
    }
    SDL_Renderer *renderer = SDL_CreateRenderer(window, NULL);
    if (!renderer) {
        printf("Failed to create renderer\n");
        return 1;
    }

    Style_t style;
    style.background_color = 0xFFFFFFFF;
    style.border_color     = 0x0000FFFF;
    style.hover_color      = 0xFFFF00FF;
    style.text_color       = 0x000000FF;
    style.padding = 10;
    style.border_width = 3;

    TextRenderer *tr = new TextRenderer(renderer, "assets/fonts/OpenSans-Regular.ttf", 20);
    if (!tr) {
        printf("Failed to load font\n");
        return 1;
    }

    UIContext ui_ctx = { renderer, window, tr, nullptr, nullptr };

    Tile_t tile(&ui_ctx, style);
    tile.set_position(100, 40);
    tile.size(100, 50);

    Button_t button(&ui_ctx, "Button1", style);
    button.set_position(220, 40);
    button.size(100, 50);
    button.print();

    Button_t button2(&ui_ctx, "Button2", style);
    button2.set_position(340, 40);
    button2.size(100, 50);
    button2.print();

    Style_t slider_style;
    slider_style.hover_color = 0x4C8CFFFF;
    slider_style.text_color = 0xF2F2F2FF;
    slider_style.padding = 0;
    slider_style.border_width = 0;

    Slider_t hue(&ui_ctx, slider_style, -0.3, 0.3, 0.05, 0.025, SliderAxis::Horizontal);
    hue.set_label("Hue");
    hue.on_change([](double amount) {
        printf("hue: %g\n", amount);
    });

    Slider_t vpos(&ui_ctx, slider_style, -20.0, 20.0, 0.0, 2.0, SliderAxis::Vertical);
    vpos.set_label("V pos");
    vpos.on_change([](double amount) {
        printf("vpos: %g\n", amount);
    });

    Slider_t thumb(&ui_ctx, slider_style, 6.0, 28.0, 10.0, 1.0, SliderAxis::Horizontal);
    thumb.set_label("Thumb");

    Slider_t fontsz(&ui_ctx, slider_style, 10.0, 36.0, 20.0, 1.0, SliderAxis::Horizontal);
    fontsz.set_label("Font");
    fontsz.on_change([tr](double amount) {
        tr->set_font_size(static_cast<float>(amount));
        printf("font: %g\n", amount);
    });

    auto apply_thumb = [&](double amount) {
        const float along = static_cast<float>(amount);
        const float across = along + 2.0f;
        hue.set_thumb_size(along, across);
        vpos.set_thumb_size(along, across);
        thumb.set_thumb_size(along, across);
        fontsz.set_thumb_size(along, across);
        printf("thumb: along %g across %g\n", along, across);
    };
    thumb.on_change(apply_thumb);
    apply_thumb(thumb.amount());

    Slider_t *focused = &hue;
    Slider_t *sliders[] = {&hue, &vpos, &thumb, &fontsz};

    auto layout = [&]() {
        float y = 200.0f;
        layout_horizontal(fontsz, 80.0f, y, tr);
        float w = 0.0f;
        float h = 0.0f;
        fontsz.get_tile_size(&w, &h);
        y += h + 16.0f;
        layout_horizontal(thumb, 80.0f, y, tr);
        thumb.get_tile_size(&w, &h);
        y += h + 16.0f;
        layout_horizontal(hue, 80.0f, y, tr);
        layout_vertical(vpos, 520.0f, 120.0f, tr);
    };
    layout();

    while (true) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT) {
                return 0;
            }

            if (event.type == SDL_EVENT_KEY_DOWN && focused) {
                int steps = 0;
                const SDL_Keycode key = event.key.key;
                if (focused->axis() == SliderAxis::Horizontal) {
                    if (key == SDLK_LEFT) {
                        steps = -1;
                    } else if (key == SDLK_RIGHT) {
                        steps = 1;
                    }
                } else {
                    if (key == SDLK_DOWN) {
                        steps = -1;
                    } else if (key == SDLK_UP) {
                        steps = 1;
                    }
                }
                if (steps != 0) {
                    if (event.key.mod & SDL_KMOD_SHIFT) {
                        steps *= 10;
                    }
                    focused->nudge(steps);
                    continue;
                }
            }

            tile.handle_mouse_event(event);
            button.handle_mouse_event(event);
            button2.handle_mouse_event(event);

            for (Slider_t *s : sliders) {
                if (s->handle_mouse_event(event) &&
                    event.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                    event.button.button == SDL_BUTTON_LEFT) {
                    focused = s;
                }
            }
        }

        layout();

        SDL_SetRenderDrawColor(renderer, 255, 204, 0, 0xFF);
        SDL_RenderClear(renderer);

        tile.render();
        button.render();
        button2.render();

        SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
        ui_ctx.fill_rect(plate_around(hue), kPlateFill);
        ui_ctx.fill_rect(plate_around(vpos), kPlateFill);
        ui_ctx.fill_rect(plate_around(thumb), kPlateFill);
        ui_ctx.fill_rect(plate_around(fontsz), kPlateFill);

        hue.render();
        vpos.render();
        thumb.render();
        fontsz.render();

        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }
    return 0;
}
