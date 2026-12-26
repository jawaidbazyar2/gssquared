#pragma once

#include <algorithm>
#include <cmath>
#include <SDL3/SDL.h>

// Draw directly over the displayed raster. The persistent pixels, screenshot
// texture and monitor tint must never pick up the debugger marks.
inline void draw_scanner_indicators(SDL_Renderer *renderer, const SDL_FRect &frame,
                                    const SDL_FRect &picture, unsigned slot, unsigned row,
                                    bool shr) {
    // The first picture fetch is slot 12 on row 35 in both raster formats.
    // One cycle spans 7 legacy or 8 SHR pixels (14 or 16 framebuffer dots).
    const float cycle = picture.w / 40.f;
    const float line = picture.h / (shr ? 200.f : 192.f);
    if (cycle <= 0 || line <= 0) return;

    const float left = std::round(frame.x), right = std::round(frame.x + frame.w);
    const float top = std::round(frame.y), bottom = std::round(frame.y + frame.h);
    const float width = std::max(3.f, std::round(cycle));
    const float height = std::max(1.f, std::round(line));
    const float edge = std::max(1.f, std::round(line * 0.5f));
    if (right - left < width || bottom - top < height + 2 * edge) return;

    // Pin each axis to the nearest visible edge during offscreen blanking.
    const float x = std::clamp(std::round(picture.x + (float(slot) - 12) * cycle),
                               left, right - width);
    const float y = std::clamp(std::round(picture.y + (float(row) - 35) * line),
                               top + edge, bottom - height - edge);
    const float x0 = std::round(picture.x), x1 = std::round(picture.x + picture.w);
    const float y0 = std::round(picture.y), y1 = std::round(picture.y + picture.h);
    const SDL_FRect marks[] = {
        {x, top, width, y0 - top},
        {x, y1, width, bottom - y1},
        {left, y - edge, x0 - left, height + 2 * edge},
        {x1, y - edge, right - x1, height + 2 * edge},
    };

    SDL_Color saved;
    SDL_GetRenderDrawColor(renderer, &saved.r, &saved.g, &saved.b, &saved.a);
    // A white core and opaque black outline stay distinct even when a
    // border changes color under the marker partway through a scanline.
    for (const auto &mark : marks) {
        if (mark.w <= 2 * edge || mark.h <= 2 * edge) continue;
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderFillRect(renderer, &mark);
        const SDL_FRect core{mark.x + edge, mark.y + edge, mark.w - 2 * edge, mark.h - 2 * edge};
        SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
        SDL_RenderFillRect(renderer, &core);
    }
    SDL_SetRenderDrawColor(renderer, saved.r, saved.g, saved.b, saved.a);
}
