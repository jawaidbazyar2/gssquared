#pragma once

#include "display/shaders/GpuFragmentPass.hpp"

// Compare native horizontal filtering with 2x supersampling. The caller
// supplies an opaque base frame, before the CRT mask and host overlays.
struct Supersample {
    enum Filter { Box, Tent, Gaussian, Lanczos2, Mitchell, HorizontalLight, HorizontalFull, HorizontalAdaptive, Count };
    static constexpr const char *names[Count] = {
        "2x Box", "2x Tent", "2x Gaussian", "2x Lanczos-2", "2x Mitchell-Netravali",
        "Horizontal light", "Horizontal full", "Horizontal adaptive"
    };
    Filter filter = Box;
    GpuFragmentPass pass;

    GpuFragmentPass horizontal;
    SDL_Texture *native = nullptr;

    bool prepare(SDL_Renderer *renderer, SDL_GPUDevice *device) {
        if (horizontal.status == GpuFragmentPass::NOT_CREATED)
            horizontal.create(renderer, device, "horizontal", 1, 1);
        if (pass.status == GpuFragmentPass::NOT_CREATED)
            pass.create(renderer, device, "downsample", 1, 1);
        return pass.ok() || horizontal.ok();
    }

    void next() {
        do {
            filter = static_cast<Filter>((filter + 1) % Count);
        } while (filter != Box && !(filter >= HorizontalLight ? horizontal.ok() : pass.ok()));
        reset();
    }

    void destroy(SDL_GPUDevice *device) {
        reset();
        pass.destroy(device);
        horizontal.destroy(device);
    }

    SDL_Texture *target = nullptr;
    int width = 0, height = 0;

    void reset() {
        if (native) SDL_DestroyTexture(native);
        native = nullptr;
        if (target) SDL_DestroyTexture(target);
        target = nullptr;
        width = height = 0;
    }

    bool resolve(SDL_Renderer *renderer) {
        if (filter == Box)
            return SDL_RenderTexture(renderer, target, nullptr, nullptr);
        if (!pass.ok()) return false;

        // Positive half of each symmetric kernel at .25, .75, 1.25, 1.75
        // output pixels. Normalize and fold adjacent taps into one lookup.
        static constexpr float taps[HorizontalLight][4] = {
            {1, 0, 0, 0}, // Box uses the single native linear sample above.
            {.75f, .25f, 0, 0},
            {.92311635f, .48675226f, .13533528f, .01984109f}, // sigma .625
            {.87735407f, .23534668f, -.08472480f, -.01790519f},
            {.78211806f, .25607639f, -.02343750f, -.01475694f} // B=C=1/3
        };
        const auto &k = taps[filter];
        const float inner = k[0]+k[1], outer = k[2]+k[3];
        const float norm = .5f/(inner+outer);
        const float uniforms[8] = {
            .5f/width, .5f/height,
            .5f+k[1]/inner, outer ? 2.5f+k[3]/outer : 2.5f,
            inner*norm, outer*norm, 0, 0
        };
        if (!SDL_SetGPURenderStateFragmentUniforms(pass.state, 0, uniforms, sizeof uniforms) ||
            !SDL_SetGPURenderState(renderer, pass.state)) return false;
        const bool drawn = SDL_RenderTexture(renderer, target, nullptr, nullptr);
        return SDL_SetGPURenderState(renderer, nullptr) && drawn;
    }

    // Filter on the source grid, then let SDL scale the result exactly once.
    bool draw_horizontal(SDL_Renderer *renderer, SDL_Texture *frame,
                         const SDL_FRect &src, const SDL_FRect &dst) {
        const int w = int(src.w), h = int(src.h);
        if (!horizontal.ok() || w <= 0 || h <= 0 || src.x < 0 || src.y < 0 ||
            src.x + src.w > frame->w || src.y + src.h > frame->h) return false;
        if (native && (native->w != w || native->h != h)) reset();
        if (!native) {
            native = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
            if (!native || !SDL_SetTextureBlendMode(native, SDL_BLENDMODE_NONE) ||
                !SDL_SetTextureScaleMode(native, SDL_SCALEMODE_PIXELART)) {
                reset();
                return false;
            }
        }
        struct { Sint32 x, y, width, mode; } uniforms{
            int(src.x), int(src.y), w, filter - HorizontalLight
        };
        SDL_Texture *saved = SDL_GetRenderTarget(renderer);
        if (!SDL_SetGPURenderStateFragmentUniforms(horizontal.state, 0, &uniforms, sizeof uniforms) ||
            !SDL_SetRenderTarget(renderer, native)) return false;
        const bool drawn = SDL_SetGPURenderState(renderer, horizontal.state) &&
                           SDL_RenderTexture(renderer, frame, &src, nullptr);
        const bool cleared = SDL_SetGPURenderState(renderer, nullptr);
        return SDL_SetRenderTarget(renderer, saved) && cleared && drawn &&
               SDL_RenderTexture(renderer, native, nullptr, &dst);
    }

    bool draw(SDL_Renderer *renderer, SDL_Texture *frame, const SDL_FRect &src,
              const SDL_FRect &dst) {
        if (filter >= HorizontalLight) return draw_horizontal(renderer, frame, src, dst);
        int w, h;
        if (!SDL_GetCurrentRenderOutputSize(renderer, &w, &h) || w <= 0 || h <= 0)
            return false;
        const bool resized = w != width || h != height;
        if (resized) {
            reset();
            // Cache failed sizes too, to avoid retrying allocations every frame.
            width = w;
            height = h;
            const auto limit = SDL_GetNumberProperty(SDL_GetRendererProperties(renderer),
                SDL_PROP_RENDERER_MAX_TEXTURE_SIZE_NUMBER, 0);
            if (limit > 0 && (w > limit / 2 || h > limit / 2)) {
                SDL_Log("2x supersampling exceeds texture limit at %dx%d", w, h);
                return false;
            }
            target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_TARGET, 2*w, 2*h);
            if (!target || !SDL_SetTextureScaleMode(target, SDL_SCALEMODE_LINEAR) ||
                !SDL_SetTextureBlendMode(target, SDL_BLENDMODE_NONE)) {
                SDL_Log("2x supersampling unavailable: %s", SDL_GetError());
                if (target) SDL_DestroyTexture(target);
                target = nullptr;
            }
        }
        if (!target) return false;

        SDL_Texture *saved = SDL_GetRenderTarget(renderer);
        if (!SDL_SetRenderTarget(renderer, target)) return false;
        const SDL_FRect scaled{2*dst.x, 2*dst.y, 2*dst.w, 2*dst.h};
        Uint8 r, g, b, a;
        SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a);
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        const bool drawn = SDL_RenderClear(renderer) &&
                           SDL_RenderTexture(renderer, frame, &src, &scaled);
        SDL_SetRenderDrawColor(renderer, r, g, b, a);
        if (!SDL_SetRenderTarget(renderer, saved) || !drawn ||
            !resolve(renderer)) return false;
        if (resized) {
            SDL_Log("2x supersampling: %.0fx%.0f via %dx%d to %dx%d",
                    src.w, src.h, 2*w, 2*h, w, h);
        }
        return true;
    }
};
