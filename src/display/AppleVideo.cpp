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

#include <algorithm>
#include "display/display.hpp"
#include "computer.hpp"
#include "display/NtscGpu.hpp"
#include "display/GsCompositeGpu.hpp"
#include "display/GsRgbGpu.hpp"
#include "display/PhosphorPersist.hpp"
#include "display/ScannerIndicator.hpp"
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

// GS composite and tinted GS mono use the RGB raster when the encoder is available.
static bool uses_rgb_generator(const display_state_t *ds) {
    const auto *vs = ds->video_system;
    const auto engine = vs->display_color_engine;
    if (vs->base_overlay_active() || engine == DM_ENGINE_RGB) return true;
    return (engine == DM_ENGINE_GSCOMPOSITE || engine == DM_ENGINE_MONO) &&
           ds->is_iigs && ds->frame_ntsc && vs->get_gscomposite_gpu();
}

bool apple_scanner_available(const display_state_t *ds) {
    // The legacy one-bit composite stream has no SHR decoder.
    return !(ds->ss.new_video & 0x80) || uses_rgb_generator(ds);
}

static void select_generator(display_state_t *ds, ScanBuffer *samples, bool stepping, bool rgb) {
    auto *previous = ds->vsg;
    if (rgb == (previous == ds->vsgr)) return;

    // While stepping, finish only through the first real VSYNC. A single
    // request can include samples for both the old and new generators.
    if (ds->scanner_partial) {
        if (!stepping) return; // RUN will present the completed frame first.
        unsigned i = 0;
        while (i < samples->get_count() && samples->get(i).mode != VM_VSYNC) ++i;
        if (i == samples->get_count()) return;
        previous->generate_frame(samples);
        ds->scanner_partial = false;
    }

    auto &frame = *ds->frame_vsg;
    if (stepping && previous->has_completed_frame()) {
        // The last RUN frame can still be in packed GPU input format.
        if (previous == ds->vsgc)
            ds->mon_ntsc.render(*ds->vsgc->get_frame_bits(), &frame);
        if (ds->scanner_dimming) frame.darken();
    }
    ds->scanner_texture_current = false;
    if (rgb) {
        ds->vsg = ds->vsgr;
    } else {
        ds->vsg = ds->vsgc;
        // Composite never writes the GS borders. Preserve the last picture
        // for stepping, but clear the pixels around it.
        const auto black = RGBA_t::make(0, 0, 0);
        for (unsigned y = 0; y < FrameVSG::max_height(); ++y) {
            auto *row = frame.line(y);
            if (y < 35 || y >= 227) {
                std::fill_n(row, FrameVSG::max_width(), black);
            } else {
                std::fill_n(row, 168, black);
                std::fill(row + 728, row + FrameVSG::max_width(), black);
            }
        }
    }
    ds->vsg->continue_after_vsync(*previous);
    ds->vsg->set_char_set((ds->ss.langsel >> 5) & 7);
    ds->vsg->set_dhgr_mono_mode(ds->ss.new_video & 0x20);
    ds->vsg->set_mono_mode(ds->ss.monochrome);
}

static bool render_live(display_state_t *ds, bool stepping, bool present = true) {
    video_system_t *vs = ds->video_system;
    ScanBuffer *scanbuf = ds->video_scanner->get_frame_scan();
    // VOC chroma-key compares RGB444 against the VGC DAC.
    const bool voc_overlay = vs->base_overlay_active();
    const bool requested_rgb = uses_rgb_generator(ds);
    select_generator(ds, scanbuf, stepping, requested_rgb);
    const bool rgb = ds->vsg == ds->vsgr;
    const auto engine = rgb != requested_rgb ? (rgb ? DM_ENGINE_RGB : DM_ENGINE_NTSC)
                      : voc_overlay ? DM_ENGINE_RGB : vs->display_color_engine;
    const bool mono = engine == DM_ENGINE_MONO;
    const auto tint = mono ? vs->get_mono_color() : RGBA_t::make(255, 255, 255);
    NtscGpu *ntsc_gpu = ds->frame_ntsc ? vs->get_ntsc_gpu() : nullptr;
    // RUN can decode a complete packed frame on the GPU. A step updates
    // just the scanned prefix of the persistent CPU raster.
    const bool gpu_decode = !stepping && !rgb && ntsc_gpu;
    const bool gs_decode = rgb && engine != DM_ENGINE_RGB;
    ScanlineRenderer *decoder = &ds->mon_ntsc;
    if (mono) decoder = &ds->mon_mono;
    if (!rgb) ds->vsg->set_render(gpu_decode ? static_cast<Render *>(&ds->mon_packed) : decoder);
    ds->vsgr->set_composite_encode(gs_decode);
    // The IIgs RGB generator feeds RGB, GS Composite and GS monochrome.
    const bool iigs_rgb = ds->is_iigs && ds->vsg == ds->vsgr && !voc_overlay;
    GsRgbGpu *rgb_gpu = iigs_rgb && ds->frame_rgb ? vs->get_gsrgb_gpu() : nullptr;
    ds->vsgr->set_pll_enabled(iigs_rgb, rgb_gpu != nullptr);
    ds->vsgr->set_pll_pal((ds->ss.langsel & 0x10) != 0);

    if (stepping) {
        const bool changed = rgb ? ds->vsgr->generate_step(scanbuf, ds->scanner_dimming)
                                 : ds->vsgc->generate_step(scanbuf, *decoder, ds->scanner_dimming);
        if (changed) {
            ds->scanner_texture_current = false;
            ds->scanner_partial = true;
        }
    } else {
        ds->scanner_texture_current = false;
        if (ds->vsg->generate_frame(scanbuf) == ScanResult::VSYNC_REACHED)
            ds->scanner_partial = false;
    }
    if (!present) return true;

    const bool native_shr = (ds->ss.new_video & 0x80) != 0;
    bool normalized = false;
    SDL_Texture *frame_tex;
    if (gpu_decode) {
        uint32_t shift = ds->mon_ntsc.get_shift_enabled() ? 7 : 0;
        ntsc_gpu->decode(*ds->vsgc->get_frame_bits(), ds->frame_ntsc, shift, mono);
        frame_tex = ds->frame_ntsc;
    } else {
        if (!ds->scanner_texture_current && !ds->frame_vsg->upload()) return false;
        ds->scanner_texture_current = stepping;
        frame_tex = ds->frame_vsg->get_texture();
        if (rgb_gpu && !stepping) {
            const auto &timing = ds->vsgr->get_rgb_timing();
            if (timing.needs_pass(native_shr) && rgb_gpu->draw(frame_tex, timing, ds->frame_rgb)) {
                frame_tex = ds->frame_rgb;
                normalized = true;
            }
        }
        if (gs_decode) {
            vs->get_gscomposite_gpu()->decode(frame_tex, ds->vsgr->get_line_info(), ds->frame_ntsc,
                                              mono, normalized);
            frame_tex = ds->frame_ntsc;
        }
    }

    if (ds->persist) {
        if (!stepping && mono && (gs_decode || gpu_decode) && vs->mono_persistence_enabled) {
            frame_tex = ds->persist->apply(frame_tex, vs->get_mono_persistence());
        } else {
            ds->persist->invalidate();
        }
    }

    if (!present_apple_frame(ds, frame_tex, tint, native_shr, normalized)) return false;
    if (stepping) {
        if (auto *out = vs->active_compose_output()) {
            draw_scanner_indicators(out->renderer, out->last_dstrect, out->content,
                                    ds->vsg->get_h(), ds->vsg->get_v(), native_shr);
        }
    }
    return true;
}

// Only called at a real emulated frame boundary during a STEP batch. Let the
// active generator consume the stream and retain its sync, flash and PLL state.
void drain_apple_video(display_state_t *ds) {
    if (!ds->video_scanner->get_frame_scan()->get_count()) return;
    const bool scanner = ds->step_scanner && apple_scanner_available(ds);
    render_live(ds, scanner, false);
}

static bool render_snapshot(display_state_t *ds) {
    using RenderMode = video_render_mode_t;
    auto *vs = ds->video_system;
    if (!ds->step_frame) {
        ds->step_view = std::make_unique<AppleII_View>(ds->char_rom, ds->computer->platform->id);
        ds->step_frame = std::make_unique<FrameVSG>(vs->renderer);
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
    const bool ok = ds->step_view->generate_frame(ss, ds->video_scanner_type, mode,
                                                  main, aux, *ds->step_frame);
    if (!ok || !ds->step_frame->upload()) return false;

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

bool render_apple_video(display_state_t *ds, bool stepping) {
    if (stepping && !(ds->step_scanner && apple_scanner_available(ds)))
        return render_snapshot(ds);
    return render_live(ds, stepping);
}
