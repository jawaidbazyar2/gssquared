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

#include "voc.hpp"

#include "Device_ID.hpp"
#include "SlotData.hpp"
#include "NClock.hpp"
#include "cpu.hpp"
#include "display/display.hpp"
#include "mmus/mmu_iigs.hpp"
#include "devices/displaypp/RGBA.hpp"
#include "devices/displaypp/generate/AppleII.hpp"
#include "devices/displaypp/frame/Frames.hpp"
#include "util/DebugHandlerIDs.hpp"
#include "videosystem.hpp"

#include <cmath>
#include <cstdio>
#include <memory>

#if !defined(__EMSCRIPTEN__)
#include <SDL3/SDL_camera.h>
#endif

namespace {

constexpr uint8_t VOC_REG_COUNT = 16;
constexpr uint8_t VOC_RESET_C0B1 = 0x0D;
// Hardware/KEGS reset is $07 (KeyDissolve=7, punch-through). We start at $00
// (100% graphics) so the host camera is idle until guest writes a dissolve.
constexpr uint8_t VOC_RESET_C0B3 = 0x00;
constexpr uint8_t VOC_RESET_C0B4 = 0x00;
constexpr uint8_t VOC_RESET_C0B5 = 0x40;
constexpr uint8_t VOC_RESET_C0B6 = 0x00;

constexpr uint32_t MEGAII_E0_SHR = 0x2000;
constexpr uint32_t MEGAII_E1_SHR = 0x12000;
constexpr uint32_t SHR_WINDOW = 0x8000;

struct voc_data : public SlotData {
    computer_t *computer = nullptr;
    uint8_t reg[VOC_REG_COUNT] = {};
    bool field_parity = false;
    std::unique_ptr<AppleII_View> view;
    std::unique_ptr<Frame640x400> frame;
    uint64_t exclusive_id = 0;
    uint64_t base_id = 0;
#if !defined(__EMSCRIPTEN__)
    SDL_Camera *camera = nullptr;
    SDL_Texture *camera_tex = nullptr;
    int camera_w = 0;
    int camera_h = 0;
    bool camera_subsystem = false;
    bool camera_frame_ok = false;
#endif

    voc_data() {
        id = DEVICE_ID_VOC;
        reset_regs();
    }

    void reset_regs() {
        for (uint8_t i = 0; i < VOC_REG_COUNT; i++) {
            reg[i] = 0;
        }
        reg[1] = VOC_RESET_C0B1;
        reg[3] = VOC_RESET_C0B3;
        reg[4] = VOC_RESET_C0B4;
        reg[5] = VOC_RESET_C0B5;
        reg[6] = VOC_RESET_C0B6;
        field_parity = false;
    }

    bool interlace_enabled() const {
        return (reg[1] & 0x30) == 0x30 && (reg[5] & 0x80) != 0;
    }

    bool genlock_disabled() const {
        return (reg[5] & 0x20) != 0;
    }

    // KEGS labels bit 6 "0=KeyColor enabled", but Tool 33 writes $4F at
    // startup and VideoMix never calls VDKeyControl, yet its Key slider works
    // on hardware. Bit 6 set = key enabled. Our $C0B3 reset is $00 (not
    // hardware $07) so dissolve stays 100% graphics until guest software mixes.
    bool key_enabled() const {
        return (reg[5] & 0x40) != 0;
    }
};

bool host_shr_enabled(computer_t *computer) {
    auto *ds = static_cast<display_state_t *>(computer->get_module_state(MODULE_DISPLAY));
    return ds && (ds->new_video & 0x80) != 0;
}

bool voc_in_vbl(computer_t *computer) {
    if (!computer->clock) {
        return false;
    }
    VideoScannerII *scanner = computer->clock->get_video_scanner();
    return scanner && scanner->is_vbl();
}

bool voc_camera_permitted(voc_data *d) {
#if defined(__EMSCRIPTEN__)
    (void)d;
    return false;
#else
    if (!d->camera) {
        return false;
    }
    return SDL_GetCameraPermissionState(d->camera) > 0;
#endif
}

// True when any composited pixel would include live video.
bool voc_video_in_mix(voc_data *d) {
    const uint8_t key_d = static_cast<uint8_t>(d->reg[3] & 0x07);
    const uint8_t nonkey_d = static_cast<uint8_t>((d->reg[3] >> 4) & 0x07);
    if (nonkey_d != 0) {
        return true;
    }
    return d->key_enabled() && key_d != 0;
}

bool voc_overlay_wanted(voc_data *d) {
    return voc_camera_permitted(d) && !d->genlock_disabled() && !d->interlace_enabled()
        && voc_video_in_mix(d);
}

#if !defined(__EMSCRIPTEN__)
float voc_camera_spec_score(const SDL_CameraSpec *s) {
    const float dw = (float)s->width - 640.0f;
    const float dh = (float)s->height - 480.0f;
    const float fps = s->framerate_denominator
        ? (float)s->framerate_numerator / (float)s->framerate_denominator
        : 0.0f;
    const float e60 = std::fabs(fps - 60.0f);
    const float e5994 = std::fabs(fps - (60000.0f / 1001.0f));
    const float fps_err = e60 < e5994 ? e60 : e5994;
    return dw * dw + dh * dh + fps_err * fps_err * 400.0f;
}

bool voc_pick_camera_spec(SDL_CameraID id, SDL_CameraSpec *out) {
    int count = 0;
    SDL_CameraSpec **list = SDL_GetCameraSupportedFormats(id, &count);
    if (!list || count <= 0) {
        SDL_free(list);
        return false;
    }
    int best_i = -1;
    float best = 0.0f;
    for (int i = 0; i < count; i++) {
        if (!list[i]) continue;
        const float sc = voc_camera_spec_score(list[i]);
        if (best_i < 0 || sc < best) {
            best = sc;
            best_i = i;
        }
    }
    if (best_i < 0) {
        SDL_free(list);
        return false;
    }
    *out = *list[best_i];
    SDL_free(list);
    return true;
}

void voc_open_camera(voc_data *d) {
    if (!SDL_InitSubSystem(SDL_INIT_CAMERA)) {
        fprintf(stderr, "VOC camera: SDL_INIT_CAMERA failed: %s\n", SDL_GetError());
        return;
    }
    d->camera_subsystem = true;
    int n = 0;
    SDL_CameraID *ids = SDL_GetCameras(&n);
    if (!ids || n <= 0) {
        fprintf(stderr, "VOC camera: no devices\n");
        SDL_free(ids);
        return;
    }
    SDL_CameraSpec spec{};
    const SDL_CameraSpec *use = voc_pick_camera_spec(ids[0], &spec) ? &spec : nullptr;
    d->camera = SDL_OpenCamera(ids[0], use);
    if (!d->camera) {
        fprintf(stderr, "VOC camera: open failed: %s\n", SDL_GetError());
    } else {
        const char *name = SDL_GetCameraName(ids[0]);
        printf("VOC camera: %s", name ? name : "(unnamed)");
        if (use) {
            printf(" %dx%d @ %d/%d", use->width, use->height,
                use->framerate_numerator, use->framerate_denominator);
        }
        printf("\n");
    }
    SDL_free(ids);
}

void voc_close_camera(voc_data *d) {
    if (d->camera_tex) {
        SDL_DestroyTexture(d->camera_tex);
        d->camera_tex = nullptr;
        d->camera_w = 0;
        d->camera_h = 0;
    }
    if (d->camera) {
        SDL_CloseCamera(d->camera);
        d->camera = nullptr;
    }
    d->camera_frame_ok = false;
    if (d->camera_subsystem) {
        SDL_QuitSubSystem(SDL_INIT_CAMERA);
        d->camera_subsystem = false;
    }
}

bool voc_ensure_camera_texture(voc_data *d, video_system_t *vs, int w, int h) {
    if (!vs || !vs->renderer || w <= 0 || h <= 0) {
        return false;
    }
    if (d->camera_tex && d->camera_w == w && d->camera_h == h) {
        return true;
    }
    if (d->camera_tex) {
        SDL_DestroyTexture(d->camera_tex);
        d->camera_tex = nullptr;
    }
    d->camera_tex = SDL_CreateTexture(vs->renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!d->camera_tex) {
        fprintf(stderr, "VOC camera: texture failed: %s\n", SDL_GetError());
        return false;
    }
    d->camera_w = w;
    d->camera_h = h;
    SDL_SetTextureBlendMode(d->camera_tex, SDL_BLENDMODE_NONE);
    return true;
}

bool voc_drain_camera(voc_data *d, video_system_t *vs) {
    if (!d->camera || !voc_camera_permitted(d)) {
        return d->camera_frame_ok;
    }
    SDL_Surface *latest = nullptr;
    for (;;) {
        Uint64 ts = 0;
        SDL_Surface *frame = SDL_AcquireCameraFrame(d->camera, &ts);
        if (!frame) {
            break;
        }
        if (latest) {
            SDL_ReleaseCameraFrame(d->camera, latest);
        }
        latest = frame;
    }
    if (!latest) {
        return d->camera_frame_ok;
    }
    SDL_Surface *converted = latest;
    if (latest->format != PIXEL_FORMAT) {
        converted = SDL_ConvertSurface(latest, PIXEL_FORMAT);
    }
    if (converted && voc_ensure_camera_texture(d, vs, converted->w, converted->h)) {
        if (SDL_UpdateTexture(d->camera_tex, nullptr, converted->pixels, converted->pitch)) {
            d->camera_frame_ok = true;
        }
    }
    if (converted && converted != latest) {
        SDL_DestroySurface(converted);
    }
    SDL_ReleaseCameraFrame(d->camera, latest);
    return d->camera_frame_ok;
}
#endif

void voc_publish_overlay(voc_data *d, video_system_t *vs) {
    const bool overlay = voc_overlay_wanted(d);
    vs->set_base_overlay_active(overlay);
    if (!overlay) {
        vs->set_overlay_chroma_key(false, 0, 0, 0, 7, 0);
        return;
    }
    const uint8_t gb = d->reg[4];
    const uint8_t r5 = d->reg[5];
    vs->set_overlay_chroma_key(
        d->key_enabled(),
        static_cast<uint8_t>(r5 & 0x0F),
        static_cast<uint8_t>((gb >> 4) & 0x0F),
        static_cast<uint8_t>(gb & 0x0F),
        static_cast<uint8_t>(d->reg[3] & 0x07),
        static_cast<uint8_t>((d->reg[3] >> 4) & 0x07));
}

bool voc_camera_base(voc_data *d, bool /*force_full_frame*/) {
    video_system_t *vs = d->computer ? d->computer->video_system : nullptr;
    if (!vs || !vs->base_overlay_active()) {
        return false;
    }
#if defined(__EMSCRIPTEN__)
    return false;
#else
    voc_drain_camera(d, vs);
    if (!d->camera_tex) {
        return false;
    }
    SDL_FRect src = { 0.0f, 0.0f, (float)d->camera_w, (float)d->camera_h };
    static SDL_FRect dstadj = { 0.0f, 0.0f, (float)BORDER_WIDTH, (float)BORDER_HEIGHT };
    vs->render_frame(d->camera_tex, &src, &dstadj);
    return true;
#endif
}

uint8_t voc_read_c0xx(void *context, uint32_t address) {
    auto *d = static_cast<voc_data *>(context);
    const uint8_t off = static_cast<uint8_t>(address & 0x0F);
    switch (off) {
        case 0x00: {
            uint8_t status = 0;
            if (voc_in_vbl(d->computer)) {
                status |= (1u << 2);
            }
            if (voc_camera_permitted(d)) {
                status |= (1u << 3); // VideoDetected
            }
#if !defined(__EMSCRIPTEN__)
            if (d->camera_frame_ok) {
                status |= (1u << 4); // GenLocked
            }
#endif
            if (d->field_parity) {
                status |= (1u << 5);
            }
            return status;
        }
        case 0x01:
        case 0x03:
        case 0x04:
        case 0x05:
        case 0x06:
            return d->reg[off];
        default:
            return 0x00;
    }
}

void voc_write_c0xx(void *context, uint32_t address, uint8_t value) {
    auto *d = static_cast<voc_data *>(context);
    const uint8_t off = static_cast<uint8_t>(address & 0x0F);
    switch (off) {
        case 0x00:
            // Write $00 clears VBL interrupt pending (stub in Phase 1).
            return;
        case 0x01:
        case 0x03:
        case 0x04:
        case 0x05:
        case 0x06:
            d->reg[off] = value;
            return;
        default:
            return;
    }
}

bool voc_frame(voc_data *d, bool /*force_full_frame*/) {
    video_system_t *vs = d->computer ? d->computer->video_system : nullptr;
    if (vs) {
        voc_publish_overlay(d, vs);
    }
    if (!d->interlace_enabled() || !host_shr_enabled(d->computer)) {
        return false;
    }
    if (!d->frame || !d->view || !d->computer->mmu) {
        return false;
    }

    uint8_t *ram = d->computer->mmu->get_memory_base();
    const uint32_t msz = d->computer->mmu->get_memory_size();
    if (!ram || msz < MEGAII_E1_SHR + SHR_WINDOW) {
        return false;
    }

    bool e1_interleave = false;
    if (d->computer->cpu && d->computer->cpu->mmu) {
        auto *gs = dynamic_cast<MMU_IIgs *>(d->computer->cpu->mmu);
        if (gs) {
            e1_interleave = gs->is_aux_linear();
        }
    }

    const uint8_t *e0 = ram + MEGAII_E0_SHR;
    const uint8_t *e1 = ram + MEGAII_E1_SHR;

    d->frame->open();
    d->view->generate_voc400(e1, e0, d->frame.get(), e1_interleave, false);
    d->frame->close();

    SDL_Texture *tex = d->frame->get_texture();
    if (tex && d->computer->video_system) {
        SDL_FRect src = {0.0f, 0.0f, 640.0f, 400.0f};
        static SDL_FRect dstadj = { 0.0f, 0.0f, (float)BORDER_WIDTH, (float)BORDER_HEIGHT };
        d->computer->video_system->render_frame(tex, &src, &dstadj);
    }

    d->field_parity = !d->field_parity;
    return true;
}

} // namespace

void init_voc(computer_t *computer, SlotType_t slot) {
    voc_data *d = new voc_data();
    d->computer = computer;
    d->_slot = slot;
    d->view = std::make_unique<AppleII_View>(nullptr);

    video_system_t *vs = computer->video_system;
    d->frame = std::make_unique<Frame640x400>(640, 400, vs->renderer, PIXEL_FORMAT);
    if (SDL_Texture *t = d->frame->get_texture()) {
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
    }

    const uint16_t slot_base = static_cast<uint16_t>(0xC080 + (slot * 0x10));
    for (uint16_t off = 0; off < VOC_REG_COUNT; off++) {
        computer->mmu->set_C0XX_read_handler(slot_base + off, {voc_read_c0xx, d});
        computer->mmu->set_C0XX_write_handler(slot_base + off, {voc_write_c0xx, d});
    }

    if (!vs->outputs.empty() && vs->outputs[0]) {
        d->exclusive_id = vs->add_layer(*vs->outputs[0], video_layer_mode::exclusive, 1,
            [d, computer](bool force_full_frame) -> bool {
                bool ret = voc_frame(d, force_full_frame);
                if (ret && computer->clock && computer->clock->get_video_scanner()) {
                    computer->clock->get_video_scanner()->get_frame_scan()->clear();
                }
                return ret;
            });
        d->base_id = vs->add_layer(*vs->outputs[0], video_layer_mode::base, 0,
            [d](bool force_full_frame) -> bool {
                return voc_camera_base(d, force_full_frame);
            });
    }

#if !defined(__EMSCRIPTEN__)
    voc_open_camera(d);
#endif

    computer->register_reset_handler([d](bool /*cold_start*/) {
        d->reset_regs();
        return true;
    });

    computer->register_shutdown_handler([d]() {
        if (d->computer && d->computer->video_system) {
            video_system_t *vs = d->computer->video_system;
            vs->set_base_overlay_active(false);
            if (!vs->outputs.empty() && vs->outputs[0]) {
                if (d->exclusive_id) {
                    vs->remove_layer(*vs->outputs[0], d->exclusive_id);
                }
                if (d->base_id) {
                    vs->remove_layer(*vs->outputs[0], d->base_id);
                }
            }
            d->exclusive_id = 0;
            d->base_id = 0;
        }
#if !defined(__EMSCRIPTEN__)
        voc_close_camera(d);
#endif
        delete d;
        return true;
    });

    computer->register_debug_display_handler("voc", DH_VOC, [d]() -> DebugFormatter * {
        DebugFormatter *df = new DebugFormatter();
        df->addLine("VOC slot %d", (int)d->_slot);
        df->addLine("  C0B1 Mode     %02X  GGBus=%d MainPageLin=%d SHRSource=%d",
                    d->reg[1],
                    (d->reg[1] & 0x01) != 0,
                    (d->reg[1] & 0x08) != 0,
                    (d->reg[1] >> 4) & 0x03);
        df->addLine("  C0B3 Dissolve %02X", d->reg[3]);
        df->addLine("  C0B4 Key GB   %02X", d->reg[4]);
        df->addLine("  C0B5 Key R    %02X  InterlaceEnable=%d GenLockDisable=%d KeyEnable=%d",
                    d->reg[5],
                    (d->reg[5] & 0x80) != 0,
                    d->genlock_disabled() ? 1 : 0,
                    d->key_enabled() ? 1 : 0);
        df->addLine("  C0B6 Hue/Sat  %02X", d->reg[6]);
        df->addLine("  Interlace 640x400: %s  Field: %d  Overlay: %s",
                    d->interlace_enabled() ? "ON" : "OFF",
                    d->field_parity ? 1 : 0,
                    voc_overlay_wanted(d) ? "ON" : "OFF");
#if !defined(__EMSCRIPTEN__)
        df->addLine("  Camera: %s  permitted=%d  frame=%d  %dx%d",
                    d->camera ? "open" : "none",
                    voc_camera_permitted(d) ? 1 : 0,
                    d->camera_frame_ok ? 1 : 0,
                    d->camera_w, d->camera_h);
#endif
        return df;
    });
}
