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

#include "display/display.hpp"
#include "computer.hpp"
#include "display/NtscGpu.hpp"
#include "display/GsCompositeGpu.hpp"
#include "display/GsRgbGpu.hpp"
#include "display/PhosphorPersist.hpp"
#include "devices/displaypp/generate/AppleII.hpp"
#include "devices/displaypp/VideoScanGenerator_Comp.hpp"
#include "devices/displaypp/VideoScannerII.hpp"
#include "mmus/mmu_ii.hpp"

static bool present_apple_frame(display_state_t *ds, SDL_Texture *frame_tex, RGBA_t tint,
                                bool native_shr, bool normalized = false) {
    // Only horizontal geometry changes. Keep the native 192/200-line mouse
    // mapping; monitor phase is a display effect, not guest input motion.
    const bool wide = native_shr || normalized;
    // Legacy active pixels start at (168,35), SHR at (192,35).
    SDL_FRect ii_frame_src = wide ? SDL_FRect{144, 16, 736, 240}
                                 : SDL_FRect{126, 16, 644, ds->is_iigs ? 240.0f : 232.0f};
    ii_frame_src.x += (float)ds->hpos-ds->hsize;
    ii_frame_src.y += (float)ds->vpos-ds->vsize;
    ii_frame_src.w += (float)ds->hsize*2;
    ii_frame_src.h += (float)ds->vsize*2;

    static constexpr SDL_FRect ii_content_inset = { 42.0f, 19.0f, 560.0f, 192.0f };
    static constexpr SDL_FRect shr_content_inset = { 48.0f, 19.0f, 640.0f, 200.0f };
    SDL_FRect content_inset = wide ? shr_content_inset : ii_content_inset;
    if (!native_shr) content_inset.h = ii_content_inset.h;
    content_inset.x += (float)(ds->hsize - ds->hpos);
    content_inset.y += (float)(ds->vsize - ds->vpos);

    SDL_SetTextureColorMod(frame_tex, tint.r, tint.g, tint.b);
    ds->video_system->render_frame(frame_tex, &ii_frame_src, nullptr, true, &content_inset);

    return true;
}

static bool render_live(display_state_t *ds) {
    video_system_t *vs = ds->video_system;

    ScanBuffer *scanbuf = ds->video_scanner->get_frame_scan();

    // Mono renderers write white; the monitor tint is a color multiply on the texture.
    RGBA_t tint = RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF);
    NtscGpu *ntsc_gpu = ds->frame_ntsc ? vs->get_ntsc_gpu() : nullptr;
    GsCompositeGpu *gs_gpu = (ds->frame_ntsc && ds->is_iigs) ? vs->get_gscomposite_gpu() : nullptr;
    bool gpu_decode = false;
    bool gs_decode = false;
    display_color_engine_t engine = vs->display_color_engine;
    // Without the IIgs encoder pass, GS Composite is plain Composite.
    if (engine == DM_ENGINE_GSCOMPOSITE && !gs_gpu) engine = DM_ENGINE_NTSC;
    // VOC chroma-key is RGB444 vs the VGC DAC, not the NTSC/GS-composite decode.
    // Finder 640 / VideoMix white is palette $FFF; composite readback is not.
    const bool voc_overlay = vs->base_overlay_active();
    if (voc_overlay) {
        engine = DM_ENGINE_RGB;
    }
    switch (engine) {
        case DM_ENGINE_MONO:
            tint = vs->get_mono_color();
            if (gs_gpu) {
                ds->vsg = ds->vsgr;
                gs_decode = true;
                break;
            }
            ds->vsg = ds->vsgc;
            gpu_decode = ntsc_gpu != nullptr;
            ds->vsg->set_render(gpu_decode ? (Render *)&ds->mon_packed : &ds->mon_mono);
            break;
        case DM_ENGINE_GSCOMPOSITE:
            ds->vsg = ds->vsgr;
            gs_decode = true;
            break;
        case DM_ENGINE_NTSC:
            ds->vsg = ds->vsgc;
            gpu_decode = ntsc_gpu != nullptr;
            ds->vsg->set_render(gpu_decode ? (Render *)&ds->mon_packed : &ds->mon_ntsc);
            break;
        case DM_ENGINE_RGB:
            ds->vsg = ds->vsgr;
            break;
        default:
            assert(false && "Invalid display color engine");
    }

    ds->vsgr->set_composite_encode(gs_decode);
    // The IIgs RGB generator feeds RGB, GS Composite and GS monochrome.
    const bool iigs_rgb = ds->is_iigs && ds->vsg == ds->vsgr && !voc_overlay;
    GsRgbGpu *rgb_gpu = iigs_rgb && ds->frame_rgb ? vs->get_gsrgb_gpu() : nullptr;
    ds->vsgr->set_pll_enabled(iigs_rgb, rgb_gpu != nullptr);
    ds->vsgr->set_pll_pal((ds->ss.langsel & 0x10) != 0);

    const bool native_shr = (ds->ss.new_video & 0x80) != 0;
    bool normalized = false;
    SDL_Texture *frame_tex;
    if (gpu_decode) {
        ds->vsg->generate_frame(scanbuf);
        uint32_t shift = ds->mon_ntsc.get_shift_enabled() ? 7 : 0;
        ntsc_gpu->decode(*ds->vsgc->get_frame_bits(), ds->frame_ntsc, shift,
                         vs->display_color_engine == DM_ENGINE_MONO);
        frame_tex = ds->frame_ntsc;
    } else {
        ds->frame_vsg->open();
        ds->vsg->generate_frame(scanbuf);
        ds->frame_vsg->close();
        frame_tex = ds->frame_vsg->get_texture();
        if (rgb_gpu) {
            const auto &timing = ds->vsgr->get_rgb_timing();
            if (timing.needs_pass(native_shr) && rgb_gpu->draw(frame_tex, timing, ds->frame_rgb)) {
                frame_tex = ds->frame_rgb;
                normalized = true;
            }
        }
        if (gs_decode) {
            gs_gpu->decode(frame_tex, ds->vsgr->get_line_info(), ds->frame_ntsc,
                           engine == DM_ENGINE_MONO, normalized);
            frame_tex = ds->frame_ntsc;
        }
    }

    if (ds->persist) {
        if (engine == DM_ENGINE_MONO && (gs_decode || gpu_decode) && vs->mono_persistence_enabled) {
            frame_tex = ds->persist->apply(frame_tex, vs->get_mono_persistence());
        } else {
            ds->persist->invalidate();
        }
    }

    return present_apple_frame(ds, frame_tex, tint, native_shr, normalized);
}

// Only called at a real emulated frame boundary during a STEP batch. Let the
// active generator consume the stream and retain its sync, flash and PLL state.
void drain_apple_video(display_state_t *ds) {
    auto *samples = ds->video_scanner->get_frame_scan();
    if (!samples->get_count()) return;
    ds->frame_vsg->open();
    ds->vsg->generate_frame(samples);
    ds->frame_vsg->close();
}

static bool render_snapshot(display_state_t *ds) {
    using RenderMode = video_render_mode_t;
    auto *vs = ds->video_system;
    if (!ds->step_frame) {
        ds->step_view = std::make_unique<AppleII_View>(ds->char_rom, ds->computer->platform->id);
        ds->step_frame = std::make_unique<FrameVSG>(FrameVSG::max_width(), FrameVSG::max_height(),
                                                    vs->renderer, PIXEL_FORMAT);
        SDL_SetTextureBlendMode(ds->step_frame->get_texture(), SDL_BLENDMODE_NONE);
    }

    // Match the live VOC key and IIgs composite/mono paths without borrowing
    // the live generator's texture, raster timing or scan buffer.
    const auto engine = vs->base_overlay_active() ? DM_ENGINE_RGB : vs->display_color_engine;
    const bool mono = engine == DM_ENGINE_MONO;
    auto *encoder = ds->is_iigs && ds->frame_ntsc && (mono || engine == DM_ENGINE_GSCOMPOSITE)
                    ? vs->get_gscomposite_gpu() : nullptr;
    const auto mode = encoder || engine == DM_ENGINE_RGB ? RenderMode::RGB
                    : mono ? RenderMode::MONO : RenderMode::NTSC;
    const auto *main = ds->mmu->get_memory_base();
    const auto *aux = main && ds->mmu->get_memory_size() >= 0x20000 ? main + 0x10000 : nullptr;
    auto ss = ds->ss;
    if (encoder) ss.monochrome = false; // The encoder suppresses burst for MONOCOLOR.
    ds->step_frame->open();
    const bool ok = ds->step_view->generate_frame(ss, ds->video_scanner_type, mode,
                                                  main, aux, *ds->step_frame);
    ds->step_frame->close();
    if (!ok) return false;

    const bool shr = ds->is_iigs && (ss.new_video & 0x80);
    SDL_Texture *texture = ds->step_frame->get_texture();
    if (encoder) {
        VideoScanGenerator_RGB::LineInfo lines[FrameVSG::max_height()] = {};
        for (int y = 0; y < (shr ? 200 : 192); ++y) {
            const bool graphics = shr || (ss.mode == GRAPHICS_MODE &&
                                          (ss.split == FULL_SCREEN || y < 160));
            lines[35 + y].burst = graphics && !ds->ss.monochrome;
            lines[35 + y].clock16 = shr;
        }
        encoder->decode(texture, lines, ds->frame_ntsc, mono);
        texture = ds->frame_ntsc;
    }
    const auto tint = mono ? vs->get_mono_color() : RGBA_t::make(255, 255, 255);
    return present_apple_frame(ds, texture, tint, shr);
}

bool render_apple_video(display_state_t *ds, bool static_frame) {
    return static_frame ? render_snapshot(ds) : render_live(ds);
}
