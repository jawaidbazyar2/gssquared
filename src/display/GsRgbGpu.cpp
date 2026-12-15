#include "display/GsRgbGpu.hpp"

void GsRgbGpu::Uniforms::pack(const Timing &timing) {
    for (unsigned y = 0; y < FrameVSG::max_height(); ++y) {
        const uint64_t mask = timing.clock_mask[y];
        auto *words = &masks[y / 2][2 * (y % 2)];
        words[0] = uint32_t(mask);
        words[1] = uint32_t(mask >> 32);
        shifts[y / 4][y % 4] = timing.shift[y];
    }
}

bool GsRgbGpu::init(SDL_Renderer *r, SDL_GPUDevice *device) {
    renderer = r;
    return pass.create(renderer, device, "gsrgb", 1, 1);
}

void GsRgbGpu::shutdown(SDL_GPUDevice *device) {
    pass.destroy(device);
}

bool GsRgbGpu::draw(SDL_Texture *src, const Timing &timing, SDL_Texture *target) {
    if (!pass.ok() || !src || !target || src == target || !timing.complete || !timing.valid)
        return false;

    uniforms.pack(timing);
    if (!SDL_SetGPURenderStateFragmentUniforms(pass.state, 0, &uniforms, sizeof(uniforms)))
        return false;

    SDL_Texture *saved_target = SDL_GetRenderTarget(renderer);
    // Bypass SDL's pixel-art scaling here. The shader performs horizontal
    // linear interpolation itself with two same-row Load calls.
    SDL_ScaleMode saved_scale;
    if (!SDL_GetTextureScaleMode(src, &saved_scale) ||
        !SDL_SetTextureScaleMode(src, SDL_SCALEMODE_NEAREST))
        return false;

    const SDL_FRect dst{0, 0, float(FrameVSG::max_width()), float(FrameVSG::max_height())};
    const bool drawn = SDL_SetRenderTarget(renderer, target) &&
                       SDL_SetRenderGPUState(renderer, pass.state) &&
                       SDL_RenderTexture(renderer, src, nullptr, &dst);
    // Like the other full-frame passes, enter and leave with no custom GPU state.
    const bool cleared = SDL_SetRenderGPUState(renderer, nullptr);
    const bool restored = SDL_SetRenderTarget(renderer, saved_target);
    return SDL_SetTextureScaleMode(src, saved_scale) && restored && cleared && drawn;
}
