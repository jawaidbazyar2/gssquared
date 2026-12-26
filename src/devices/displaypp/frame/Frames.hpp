#pragma once

#include <memory>
#include "frame.hpp"
#include "devices/displaypp/RGBA.hpp"


// legacy apple ii mode bitstream
using Frame560 = Frame<uint8_t, 192, 560>;
// legacy apple II mode texture
using Frame560RGBA = Frame<RGBA_t, 192, 567, SDLTextureStorage>;
// border texture
using FrameBorder = Frame<RGBA_t, 263, 53, SDLTextureStorage>;
// shr texture
using Frame640 = Frame<RGBA_t, 200, 640, SDLTextureStorage>;
// VOC 640x400 interlaced SHR (progressive composite of E0+E1)
using Frame640x400 = Frame<RGBA_t, 400, 640, SDLTextureStorage>;

// One full scanline, including blanking, at the fastest IIgs dot clock.
// Legacy cycles emit 14 dots and SHR cycles emit 16 into the same row.
// Keep the complete CPU raster across partial drains. Only presentation
// needs a texture, so headless consumers can omit the renderer entirely.
class FrameVSG final : public Frame<RGBA_t, 263, 65 * 16> {
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> output_{nullptr, SDL_DestroyTexture};

public:
    explicit FrameVSG(SDL_Renderer *renderer = nullptr) : Frame(max_width(), max_height()) {
        clear(RGBA_t::make(0, 0, 0));
        set_line(0);
        if (renderer) {
            output_.reset(SDL_CreateTexture(renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_STATIC,
                                            max_width(), max_height()));
            if (!output_ || !SDL_SetTextureBlendMode(output_.get(), SDL_BLENDMODE_NONE))
                throw std::runtime_error(SDL_GetError());
        }
    }

    FrameVSG(const FrameVSG &) = delete;
    FrameVSG &operator=(const FrameVSG &) = delete;

    SDL_Texture *get_texture() const { return output_.get(); }

    // Keep alpha and the scanner's write position intact across VSYNC.
    void darken() {
        for (unsigned y = 0; y < max_height(); ++y) {
            auto *row = line(y);
            for (unsigned x = 0; x < max_width(); ++x) {
                row[x].r >>= 1;
                row[x].g >>= 1;
                row[x].b >>= 1;
            }
        }
    }

    bool upload() {
        return SDL_UpdateTexture(output_.get(), nullptr, data(), max_width() * sizeof(RGBA_t));
    }
};
