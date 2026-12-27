/*
 *   Present the Second Sight monitor using pixels from its Oak OTI-087X
 *   video controller. The card has its own screen, even when the Apple's own
 *   display shows something different. SSCard offers a stopped scan;
 *   video_system_t then calls this adapter to upload and draw it.
 *
 *   video_system_t owns the windows and presents them. This adapter is the
 *   card picture that Display > Card Monitor places in the main window or in
 *   a second one. A browser has one canvas, so it shows both side by side.
 *   All methods run on the main thread; render owns stopped Oak state before
 *   reading it, or reuses its last texture. Input from either monitor feeds
 *   the same emulated Apple.
 *   Source: Second Sight manual, monitor installation; Oak OTI-087 databook
 *   pp. 39-40 describes the screen timing extensions. Window layout and input mapping
 *   are application choices, not card registers.
 */

#include "ss_display.hpp"
#include "ss_monitor.hpp"
#include "ss_card.hpp"
#include "oti087.hpp"
#include "computer.hpp"
#include "videosystem.hpp"
#include "display/display.hpp"
#include "platform-specific/menu.h"
#include "util/TextRenderer.hpp"
#include <algorithm>
#include <cmath>
#include <vector>
#include <string>
#include <utility>

// Attach card rendering and input routing to the existing video system.
SecondSightDisplay::SecondSightDisplay(computer_t *computer, SSCard &card, SSSettings &settings)
    : computer(computer), card(card), settings(settings), video(card.video()) {
    computer->video_system->register_card_picture(1, "GSSquared - Second Sight",
        [this](bool force_full_frame) { return render(force_full_frame); });
    // F11 cycles the views: Apple, card, both. Eat the key-down so the Apple
    // keyboard does not get it.
    computer->sys_event->registerHandler(SDL_EVENT_KEY_DOWN, [](const SDL_Event &event) {
        return event.key.key == SDLK_F11;
    });
    computer->sys_event->registerHandler(SDL_EVENT_KEY_UP, [this](const SDL_Event &event) {
        if (event.key.key != SDLK_F11) return false;
        // The constructor's argument hides the member of the same name.
        this->settings.set_view((this->settings.view() + 1) % SSSettings::VIEW_COUNT);
        return true;
    });
    computer->sys_event->registerHandler(
        {SDL_EVENT_MOUSE_MOTION, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP},
        [this](const SDL_Event &event) { return handle_mouse(event); });
}

// The video system closes a second window with its renderer and textures.
SecondSightDisplay::~SecondSightDisplay() {
    auto *vs = computer->video_system;
    vs->unregister_card_picture();
    release(main_texture);
    lcd_gpu.shutdown(vs->gpu_device);
}

// Destroy the textures of the main window's renderer. A screenshot can borrow
// the shown one.
void SecondSightDisplay::release(Texture &texture) {
    auto &out = *computer->video_system->outputs[0];
    if (out.last_texture && out.last_texture == texture.value) out.last_texture = nullptr;
    if (texture.value) SDL_DestroyTexture(texture.value);
    if (texture.lcd_source) SDL_DestroyTexture(texture.lcd_source);
    texture = Texture();
}

// Take the monitor's lock and its messages from the current signal.
void SecondSightDisplay::follow_signal(const ss_monitor::Scan &scan, bool on_lcd, bool present) {
    const auto &timing = video.display_timing();
    const double line_hz = 1.0 / timing.line_period();
    const int fields = timing.interlaced ? 2 : 1;
    // A monitor locks to timing that holds for a whole frame. The states that
    // pass while a mode is programmed never reach the screen. A CRTC with no
    // programmed totals, as after reset, gives no timing to lock to or reject.
    const auto &crtc = video.crtc_state();
    if (crtc.horz_total && crtc.horz_disp_end && crtc.vert_disp_end && scan.locked != lock_candidate) {
        lock_candidate = scan.locked;
        lock_since = video.frame_number();
    }
    const double field_hz = fields / timing.frame_period();
    char message[128];
    if (lock_candidate == out_of_range && video.frame_number() >= lock_since + 2) {
        out_of_range = !lock_candidate;
        if (out_of_range) {
            const char *name = on_lcd ? "VGA LCD" : video.vga_monitor() ? "VGA CRT" : "AppleColor RGB";
            if (on_lcd && !present) {
                snprintf(message, sizeof message, "Second Sight %s: no signal", name);
            } else if (scan.no_sync) {
                snprintf(message, sizeof message, "Second Sight %s: no sync, the card sends no sync pulses", name);
            } else if (scan.bad_sync) {
                snprintf(message, sizeof message, "Second Sight %s: no sync, %s", name,
                    (video.misc_output() & 0x40) ? "VSync must be positive" : "HSync must be negative");
            } else if (on_lcd) {
                snprintf(message, sizeof message, "Second Sight %s: out of range (%.2f kHz, %.2f Hz)", name,
                    line_hz / 1000.0, field_hz);
            } else {
                // Name the rate the monitor cannot follow, with the range it takes.
                const auto &limits = video.vga_monitor() ? ss_monitor::vga_limits : ss_monitor::applecolor_limits;
                const bool line_out = line_hz < limits.line_min || line_hz > limits.line_max;
                const bool field_out = field_hz < limits.field_min || field_hz > limits.field_max;
                char line[48] = "", field[48] = "";
                if (line_out || !field_out)
                    snprintf(line, sizeof line, "lines %.2f kHz (%.2f-%.2f)", line_hz / 1000.0,
                        limits.line_min / 1000.0, limits.line_max / 1000.0);
                if (field_out || !line_out)
                    snprintf(field, sizeof field, "fields %.1f Hz (%.1f-%.1f)", field_hz, limits.field_min,
                        limits.field_max);
                snprintf(message, sizeof message, "Second Sight %s: out of range, %s%s%s", name, line,
                    *line && *field ? ", " : "", field);
            }
            fprintf(stderr, "%s\n", message);
            steady_message = message;
        } else {
            steady_message.clear();
        }
    }
    if (!scan.h_hold && !scan.v_hold && !scan.v_height) {
        hold_line = hold_field = 0;
    } else if (line_hz != hold_line || field_hz != hold_field) {
        hold_line = line_hz;
        hold_field = field_hz;
        hold_since = video.frame_number();
        hold_shown = false;
    }
    if (hold_line && !hold_shown && !out_of_range && video.frame_number() >= hold_since + 2) {
        hold_shown = true;
        std::string controls;
        for (const auto &[turned, name] : {std::pair{scan.h_hold, "H-HOLD"}, {scan.v_hold, "V-HOLD"},
                 {scan.v_height, "V-HEIGHT"}})
            if (turned) controls += (controls.empty() ? "" : ", ") + std::string(name);
        char notice[128];
        snprintf(notice, sizeof notice, "Second Sight AppleColor RGB: this mode needs %s adjusted (%.2f kHz, %.2f Hz)",
            controls.c_str(), line_hz / 1000.0, field_hz);
        fprintf(stderr, "%s\n", notice);
        show_notice(notice);
    }
}

// Recreate the texture when Oak changes geometry; force a full upload when
// switching renderers because each texture has its own retained pixels.
// refresh requires ownership of stopped Oak state. Otherwise return the last
// shown texture without reading the card. Null means no drawable texture.
SDL_Texture *SecondSightDisplay::prepare_texture(SDL_Renderer *dest, Texture &texture, bool refresh, const SDL_FRect &area) {
    // Retained SDL textures are host-owned. Reusing one must not inspect Oak,
    // including its dimensions, current field or dirty-line bookkeeping.
    if (!refresh) return texture.shown;
    texture.shown = nullptr;
    // dest owns this texture; its dimensions come from the programmed card
    // raster. Reject incomplete or excessive modes before allocating pixels.
    const auto &timing = video.display_timing();
    texture.timing = timing;
    if (timing.width < 1 || timing.height < 1 || timing.width > OTI087::MAX_FRAME_DIMENSION || timing.height > OTI087::MAX_FRAME_DIMENSION)
        return nullptr;
    bool full = shown_texture != &texture;
    // The web build shows the LCD only with its GPU filter; the CPU filter is
    // too slow for a browser.
    bool on_lcd = video.vga_monitor() && settings.monitor == SSSettings::MONITOR_VGA_LCD && ss_lcd_offered();
#if defined(__EMSCRIPTEN__)
    on_lcd = on_lcd && use_lcd_gpu(dest);
#endif
    const auto signal = on_lcd ? ss_monitor::lcd_signal(video) : ss_monitor::LcdSignal{};
    lcd.follow(signal.present, signal.timing);
    if (on_lcd) {
        const auto shape = ss_monitor::lcd_shape(video, signal);
        if (lcd.needs_picture() || !(shape == lcd_shape)) {
            lcd_shape = shape;
            lcd.picture(ss_monitor::lcd_picture(video, signal));
        }
    }
    const auto scan = on_lcd ? ss_monitor::lcd_scan(video, lcd, signal) : ss_monitor::scan(video);
    texture.aspect = on_lcd ? ss_lcd::aspect : 0;
    follow_signal(scan, on_lcd, signal.present);
    const auto &horizontal = scan.horizontal, &vertical = scan.vertical;
    const int phase = timing.interlaced ? video.odd_field_sync_phase() : 0;
    const bool odd = timing.interlaced && video.vpos() >= timing.total_height / 2;
    texture.crt.configure(horizontal, vertical, timing.interlaced, video.border_color().value, !out_of_range,
        phase, int(timing.total_width), odd, timing.interlaced && !on_lcd);
    // On the LCD the texture holds the panel's picture at the size it is
    // shown, or at the panel's own size when it is shown larger, filtered from
    // the monitor's samples: on the GPU when it can, else on the CPU as each
    // changed row arrives.
    bool gpu = false;
    if (on_lcd) {
        const SDL_FRect content = picture_rect(area, texture.aspect);
        if (texture.panel.configure(texture.crt.width(), texture.crt.height(), int(content.w), int(content.h))) {
            texture.lcd_tables = 0;
            full = true;
        }
        gpu = use_lcd_gpu(dest) && prepare_lcd_source(dest, texture, full);
    }
    if (gpu) {
        texture.crt.sink = [&texture](const uint32_t *pixels, int top, int bottom) {
            const int width = texture.crt.width();
            const SDL_Rect rows = {0, top, width, bottom - top + 1};
            texture.lcd_samples_changed = true;
            return SDL_UpdateTexture(texture.lcd_source, &rows, pixels + size_t(top) * width,
                width * int(sizeof(uint32_t)));
        };
    } else if (on_lcd) {
        texture.crt.sink = [&texture](const uint32_t *pixels, int top, int bottom) {
            const auto [first, last] = texture.panel.update(pixels, top, bottom);
            if (last < first) return true;
            const int width = texture.panel.width();
            const SDL_Rect rows = {0, first, width, last - first + 1};
            return SDL_UpdateTexture(texture.value, &rows, texture.panel.pixels() + size_t(first) * width,
                width * int(sizeof(uint32_t)));
        };
    } else {
        texture.crt.sink = nullptr;
    }
    const int width = on_lcd ? texture.panel.width() : texture.crt.width();
    const int height = on_lcd ? texture.panel.height() : texture.crt.height();
    if (width < 1 || height < 1 || width > OTI087::MAX_FRAME_DIMENSION * 2 || height > OTI087::MAX_FRAME_DIMENSION * 2)
        return nullptr;
    if (!texture.value || texture.width != width || texture.height != height || texture.lcd_gpu != gpu) {
        for (auto &out : computer->video_system->outputs)
            if (out->last_texture == texture.value) out->last_texture = nullptr;
        if (texture.value) SDL_DestroyTexture(texture.value);
        texture.width = width;
        texture.height = height;
        texture.lcd_gpu = gpu;
        // The GPU filter draws into the texture, in the byte order it reads.
        texture.value = SDL_CreateTexture(dest, gpu ? SDL_PIXELFORMAT_ABGR8888 : SDL_PIXELFORMAT_XRGB8888,
            gpu ? SDL_TEXTUREACCESS_TARGET : SDL_TEXTUREACCESS_STREAMING, texture.width, texture.height);
        if (!texture.value) return nullptr;
        SDL_SetTextureBlendMode(texture.value, SDL_BLENDMODE_NONE);
        full = true;
    }
    SDL_SetTextureScaleMode(texture.value, computer->video_system->display_pixel_mode == DM_PIXEL_FUZZ
        ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART);
    if (!video.upload_frame(texture.value, full, &texture.crt)) return nullptr;
    if (gpu && texture.lcd_samples_changed) {
        texture.lcd_samples_changed = false;
        if (!lcd_gpu.run(texture.lcd_source, texture.value, {texture.crt.height(), width, height})) return nullptr;
    }
    shown_texture = &texture;
    return texture.shown = texture.value;
}

// The GPU filter works on the main window's renderer. Set it up on first use.
bool SecondSightDisplay::use_lcd_gpu(SDL_Renderer *dest) {
    auto *vs = computer->video_system;
    if (dest != vs->renderer) return false;
    if (!lcd_gpu_tried) {
        lcd_gpu_tried = true;
        lcd_gpu.init(vs->renderer, vs->gpu_device);
    }
    return lcd_gpu.ready();
}

// Size the GPU filter's input for this capture and these taps: the samples in
// the top rows, the tap tables below. Writes the tables when they changed and
// sets full when every sample row must be sent again. False when this size
// needs more taps than the shader reads, so the CPU filters it.
bool SecondSightDisplay::prepare_lcd_source(SDL_Renderer *dest, Texture &texture, bool &full) {
    if (texture.lcd_tables < 0) return false;
    constexpr int taps = ss_lcd::Panel::gpu_taps;
    const int width = std::max({texture.crt.width(), texture.panel.width(), texture.panel.height()});
    const int height = texture.crt.height() + 2 * taps;
    if (!texture.lcd_source || texture.lcd_source_width != width || texture.lcd_source_height != height) {
        if (texture.lcd_source) SDL_DestroyTexture(texture.lcd_source);
        texture.lcd_source = SDL_CreateTexture(dest, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STREAMING,
            width, height);
        if (!texture.lcd_source) return false;
        SDL_SetTextureBlendMode(texture.lcd_source, SDL_BLENDMODE_NONE);
        SDL_SetTextureScaleMode(texture.lcd_source, SDL_SCALEMODE_NEAREST);
        texture.lcd_source_width = width;
        texture.lcd_source_height = height;
        texture.lcd_tables = 0;
        full = true;
    }
    if (texture.lcd_tables == 0) {
        std::vector<uint32_t> rows(size_t(2 * taps) * width);
        if (!texture.panel.gpu_tables(rows.data(), width)) {
            texture.lcd_tables = -1;
            return false;
        }
        const SDL_Rect area = {0, texture.crt.height(), width, 2 * taps};
        if (!SDL_UpdateTexture(texture.lcd_source, &area, rows.data(), width * int(sizeof(uint32_t)))) return false;
        texture.lcd_tables = 1;
    }
    return true;
}

// Draw the card's monitor on the output that the video system composes. Return
// false to leave the main window to the Apple's own picture.
bool SecondSightDisplay::render(bool force_full_frame) {
    // Claim the requested scan without joining its host-frame deadline. A
    // paused machine, the first texture and a missed whole frame still fence.
    // Every return releases ownership, including a hidden/failed monitor.
    struct Release {
        SSCard &card;
        ~Release() { card.end_presentation(); }
    } release_scan{card};
    auto *vs = computer->video_system;
    video_output_t &out = *vs->active_compose_output();
    const SDL_WindowID id = SDL_GetWindowID(out.window);
    // A closed window took its textures with it.
    if (!out.primary && window_id != id) window_texture = Texture();
    window_id = out.primary ? 0 : id;
    const int view = settings.view();
    if (view == SSSettings::VIEW_APPLE) return false;

    Texture &texture = out.primary ? main_texture : window_texture;
    // A stopped card sends no picture; its monitor goes black and says why.
    if (card.failed()) {
        texture.shown = nullptr;
        if (!failure_shown) {
            failure_shown = true;
            steady_message = "Second Sight stopped: " + card.failure() + ". Start the machine again.";
        }
    }
    const bool exact = !texture.value || missed_frame || computer->execution_mode != EXEC_NORMAL;
    const bool refresh = card.begin_presentation(computer->clock->get_c14m(), exact);
    missed_frame = !refresh;

    SDL_FRect area = out.target;
#if defined(__linux__) || defined(__EMSCRIPTEN__)
    // The menu bar is part of the main window; keep the picture below it.
    const float menu = menuBarHeight() * SDL_GetWindowPixelDensity(vs->window);
    if (out.primary && area.y < menu)
        area = frame_rect({area.x, menu, area.w, area.y + area.h - menu}, area.w / area.h);
#endif
    beside = false;
#if defined(__EMSCRIPTEN__)
    // A browser has no second window: the Apple's own picture gets the left
    // half of the area, and the card's monitor the right half.
    if (view == SSSettings::VIEW_BOTH) {
        beside = true;
        const SDL_FRect full = out.target;
        area = {full.x, full.y + full.h * 0.25f, full.w * 0.5f, full.h * 0.5f};
        out.target = vs->target = area;
        render_apple_video((display_state_t *)computer->get_module_state(MODULE_DISPLAY), force_full_frame);
        out.target = vs->target = full;
        area.x += area.w;
    }
#endif
    // Only card pixels go in this monitor, even before its firmware sets a mode.
    card_content = {};
    if (auto *picture = prepare_texture(out.renderer, texture, refresh, area)) {
        card_content = picture_rect(area, texture.aspect);
        const SDL_FRect source = {0, 0, float(texture.width), float(texture.height)};
        SDL_RenderTexture(out.renderer, picture, &source, &card_content);
        if (!beside) {
            // The video system's Shadow Mask and screen copy use these.
            out.last_texture = picture;
            out.last_srcrect = source;
            out.last_dstrect = card_content;
            out.double_scanlines = false;
            out.content = card_content;
            if (out.primary) vs->content = card_content;
        }
    }
    draw_screen_messages(out.renderer, area);
    if (!out.primary || beside) return true;
    // The Apple's own picture is not drawn, so nothing else empties its scan.
    if (!force_full_frame) computer->clock->get_video_scanner()->get_frame_scan()->clear();
    return true;
}

// Give a pointer event on the card's own picture to the Apple mouse, which
// knows only the Apple picture's area of the main window.
bool SecondSightDisplay::handle_mouse(const SDL_Event &event) {
    auto *vs = computer->video_system;
#if defined(__EMSCRIPTEN__)
    if (!beside) return false;
#else
    if (!window_id || event.window.windowID != window_id) return false;
#endif
    SDL_Window *source = SDL_GetWindowFromEvent(&event);
    int w, h, pw, ph;
    if (!source || card_content.w <= 0 || card_content.h <= 0 || !SDL_GetWindowSize(source, &w, &h) ||
        !SDL_GetWindowSizeInPixels(source, &pw, &ph) || w < 1 || h < 1)
        return false;
    SDL_Event guest = event;
    const bool motion = event.type == SDL_EVENT_MOUSE_MOTION;
    float &x = motion ? guest.motion.x : guest.button.x;
    float &y = motion ? guest.motion.y : guest.button.y;
    // SDL events use window units; rendering uses physical pixels on high-
    // density screens. Convert to pixels before testing the card rectangle.
    const SDL_FPoint point = {x * pw / w, y * ph / h};
#if defined(__EMSCRIPTEN__)
    // Once a drag starts in the card image, deliver its release there even if
    // the pointer leaves it. Otherwise the guest button sticks.
    if (!SDL_PointInRectFloat(&point, &card_content) && !card_mouse_down) return false;
#endif
    if (!motion) card_mouse_down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
    if (!SDL_GetWindowSize(vs->window, &w, &h) || !SDL_GetWindowSizeInPixels(vs->window, &pw, &ph) || pw < 1 || ph < 1)
        return false;
    x = (vs->content.x + (point.x - card_content.x) * vs->content.w / card_content.w) * w / pw;
    y = (vs->content.y + (point.y - card_content.y) * vs->content.h / card_content.h) * h / ph;
    computer->dispatch->dispatch(guest);
    return true;
}

// A notice lasts 4 s, over the picture or over a steady message.
void SecondSightDisplay::show_notice(const std::string &text) {
    notice = text;
    notice_until = SDL_GetTicksNS() + 4'000'000'000ull;
}

// The steady message is centered: the monitor has no picture then. A notice
// sits near the top, over a picture. The font follows the monitor height in
// output pixels.
void SecondSightDisplay::draw_screen_messages(SDL_Renderer *dest, const SDL_FRect &area) {
    if (!notice.empty() && SDL_GetTicksNS() >= notice_until) notice.clear();
    if ((steady_message.empty() && notice.empty()) || area.w < 1 || area.h < 1) return;
    const float size = std::clamp(std::round(area.h / 22.0f), 12.0f, 44.0f);
    if (!text) {
        text = std::make_unique<TextRenderer>(computer->video_system->renderer, "fonts/OpenSans-Regular.ttf", size);
        text->font_size = size;
    } else if (text->font && text->font_size != size && TTF_SetFontSize(text->font, size)) {
        text->font_size = size;
        text->font_line_height = TTF_GetFontHeight(text->font);
    }
    Uint8 r, g, b, a;
    SDL_BlendMode blend;
    SDL_GetRenderDrawColor(dest, &r, &g, &b, &a);
    SDL_GetRenderDrawBlendMode(dest, &blend);
    SDL_SetRenderDrawBlendMode(dest, SDL_BLENDMODE_BLEND);
    if (!steady_message.empty()) draw_message_box(dest, steady_message, area, true);
    if (!notice.empty()) draw_message_box(dest, notice, area, false);
    SDL_SetRenderDrawColor(dest, r, g, b, a);
    SDL_SetRenderDrawBlendMode(dest, blend);
}

// One message in a dark box. A message wider than 90% of the monitor breaks
// after its first colon (monitor name, then the problem), then at spaces.
void SecondSightDisplay::draw_message_box(SDL_Renderer *dest, const std::string &message, const SDL_FRect &area,
                                          bool centered) {
    const float limit = area.w * 0.9f;
    std::vector<std::string> parts{message}, lines;
    const size_t colon = message.find(": ");
    if (colon != std::string::npos && text->string_width(message) > limit)
        parts = {message.substr(0, colon + 1), message.substr(colon + 2)};
    for (const auto &part : parts) {
        std::string line;
        size_t start = 0;
        while (start < part.size()) {
            size_t end = part.find(' ', start);
            if (end == std::string::npos) end = part.size();
            const std::string word = part.substr(start, end - start);
            const std::string wider = line.empty() ? word : line + " " + word;
            if (!line.empty() && text->string_width(wider) > limit) {
                lines.push_back(line);
                line = word;
            } else {
                line = wider;
            }
            start = end + 1;
        }
        if (!line.empty()) lines.push_back(line);
    }
    float width = 0;
    for (const auto &l : lines) width = std::max(width, float(text->string_width(l)));
    const float pad = std::round(text->font_size * 0.6f), line_height = float(text->get_font_line_height());
    SDL_FRect box = {std::round(area.x + (area.w - width) * 0.5f - pad), 0, width + 2 * pad,
                     lines.size() * line_height + 2 * pad};
    box.y = std::round(centered ? area.y + (area.h - box.h) * 0.5f : area.y + area.h * 0.06f);
    SDL_SetRenderDrawColor(dest, 0, 0, 0, 200);
    SDL_RenderFillRect(dest, &box);
    // The font's own renderer is the main window's; a surface draws on each.
    for (size_t i = 0; i < lines.size(); ++i) {
        SDL_Surface *surface = TTF_RenderText_Blended(text->font, lines[i].c_str(), 0, {255, 255, 255, 255});
        SDL_Texture *line = surface ? SDL_CreateTextureFromSurface(dest, surface) : nullptr;
        if (line) {
            const SDL_FRect at = {std::round(area.x + (area.w - surface->w) * 0.5f),
                                  std::round(box.y + pad + i * line_height), float(surface->w), float(surface->h)};
            SDL_RenderTexture(dest, line, nullptr, &at);
        }
        SDL_DestroyTexture(line);
        SDL_DestroySurface(surface);
    }
}
