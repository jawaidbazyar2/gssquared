#pragma once

#include "devices/displaypp/GsRasterTiming.hpp"
#include "display/shaders/GpuFragmentPass.hpp"

// Convert the packed IIgs RGB raster to 16 output dots per video cycle.
class GsRgbGpu {
public:
    using Timing = GsRasterTiming::RgbTiming;

    // HLSL cbuffer arrays have a 16-byte stride. The final entry pads row 263.
    struct alignas(16) Uniforms {
        uint32_t masks[132][4] = {};
        float shifts[66][4] = {};
        void pack(const Timing &timing);
    };
    static_assert(sizeof(Uniforms) == 3168 && FrameVSG::max_height() == 263);

    bool init(SDL_Renderer *renderer, SDL_GPUDevice *device);
    void shutdown(SDL_GPUDevice *device);
    bool draw(SDL_Texture *src, const Timing &timing, SDL_Texture *target);

private:
    SDL_Renderer *renderer = nullptr;
    GpuFragmentPass pass;
    Uniforms uniforms;
};
