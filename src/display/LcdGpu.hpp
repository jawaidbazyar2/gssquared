/*
 *   LCD panel scaler (card_monitor::lcd::Panel) on the GPU. Every output pixel
 *   is a sum of about 5 samples across and 5 down for each color. At 1000 x 750
 *   pixels, that is about 18 million multiplications per frame, too slow for a
 *   browser on a laptop. A fragment shader does it with the same integer
 *   weights as the CPU filter.
 *
 *   Input is one texture: monitor samples in the top rows, weights from
 *   Panel::gpu_tables() below. Output is a texture of the size shown. Both are
 *   SDL_PIXELFORMAT_ABGR8888, so that every SDL renderer gives bytes 0-3 of a
 *   texel as red, green, blue and alpha.
 *
 *   Desktop builds use SDL's GPU renderer with
 *   shaders/lcd.frag.{metal,dxil,spv}. Web builds run a WebGL program in SDL's
 *   own GL context.
 */

#pragma once

#include <SDL3/SDL.h>
#if !defined(__EMSCRIPTEN__)
#include "display/shaders/GpuFragmentPass.hpp"
#endif

class LcdGpu {
public:
    struct Geometry {
        // Samples are in rows 0 to capture_height - 1. Column weights start at
        // row capture_height, row weights gpu_taps rows below.
        int capture_height = 0, out_width = 0, out_height = 0;
    };
    // Create the filter for this renderer. device is SDL's GPU device, null on
    // the web and with the classic renderer.
    bool init(SDL_Renderer *renderer, SDL_GPUDevice *device);
    void shutdown(SDL_GPUDevice *device);
    bool ready() const { return ready_; }
    SDL_Renderer *renderer() const { return renderer_; }
    // Filter source into target, a render target texture of out_width x
    // out_height.
    bool run(SDL_Texture *source, SDL_Texture *target, const Geometry &geometry);

private:
    SDL_Renderer *renderer_ = nullptr;
    bool ready_ = false;
#if defined(__EMSCRIPTEN__)
    unsigned program_ = 0, buffer_ = 0, framebuffer_ = 0;
    int u_source_ = -1, u_size_ = -1, u_tables_ = -1;
#else
    GpuFragmentPass pass_;
#endif
};

// True if this computer can offer the VGA LCD monitor. Web builds need WebGL on
// a hardware GPU. Desktop builds always offer it, because they can also filter
// on the CPU.
bool lcd_gpu_offered();
