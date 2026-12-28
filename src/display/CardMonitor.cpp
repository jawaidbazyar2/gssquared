#include "CardMonitor.hpp"
#include "computer.hpp"
#include "display/display.hpp"
#include "platform-specific/menu.h"
#include "util/TextRenderer.hpp"
#include "videosystem.hpp"
#include <algorithm>
#include <utility>

using namespace card_monitor;

CardMonitor::CardMonitor(video_system_t *video_system, const char *name)
    : video_system(video_system), name(name) {}

CardMonitor::~CardMonitor() {
    for (auto &[window, texture] : textures) {
        video_output_t *out = video_system->find_output_by_window_id(window);
        if (!out) continue; // the closed window took its textures with it.
        // A screenshot can borrow the shown one.
        if (out->last_texture == texture.value) out->last_texture = nullptr;
        if (texture.value) SDL_DestroyTexture(texture.value);
        if (texture.lcd_source) SDL_DestroyTexture(texture.lcd_source);
    }
    lcd_gpu.shutdown(video_system->gpu_device);
}

bool CardMonitor::draw(Type type, const Frame &frame) {
    video_output_t &out = *video_system->active_compose_output();
    SDL_FRect area = out.target;
#if defined(__linux__) || defined(__EMSCRIPTEN__)
    // The menu bar is part of the main window; keep the picture below it.
    const float menu = menuBarHeight() * SDL_GetWindowPixelDensity(video_system->window);
    if (out.primary && area.y < menu)
        area = frame_rect({area.x, menu, area.w, area.y + area.h - menu}, area.w / area.h);
#endif
    const SDL_WindowID window = SDL_GetWindowID(out.window);
    if (!textures.count(window)) {
        for (auto it = textures.begin(); it != textures.end();)
            it = video_system->find_output_by_window_id(it->first) ? std::next(it) : textures.erase(it);
    }
    Texture &texture = textures[window];
#if defined(__EMSCRIPTEN__)
    // The web build shows the LCD only with its GPU filter; the CPU filter is
    // too slow for a browser.
    if (type == VGA_LCD && !use_lcd_gpu(out.renderer)) type = VGA_CRT;
#endif
    SDL_Texture *picture = nullptr;
    if (frame.pixels) picture = prepare_texture(out.renderer, texture, area, type, frame, shown_window != window);
    if (picture) {
        shown_window = window;
        const SDL_FRect source = {0, 0, float(texture.width), float(texture.height)};
        const SDL_FRect shown = picture_rect(area, texture.aspect);
        SDL_RenderTexture(out.renderer, picture, &source, &shown);
        // The video system's Shadow Mask and screen copy use these.
        out.last_texture = picture;
        out.last_srcrect = source;
        out.last_dstrect = shown;
        out.double_scanlines = false;
        // The active display, which the mouse follows.
        const auto &h = texture.raster.horizontal(), &v = texture.raster.vertical();
        const float x = shown.w / h.count, y = shown.h / v.count;
        out.content = {shown.x + float(h.origin()) * x, shown.y + float(v.origin()) * y,
                       float(frame.signal.width * h.step()) * x, float(frame.signal.height * v.step()) * y};
        if (out.primary) video_system->content = out.content;
    }
    draw_screen_messages(out.renderer, area);
    return picture != nullptr;
}

Scan CardMonitor::scan(Type type, const Signal &signal) {
    lcd::Timing measured;
    lcd_signal = type == VGA_LCD && lcd_measure(signal, measured);
    lcd.follow(lcd_signal, measured);
    switch (type) {
    case VGA_LCD: {
        const auto shape = card_monitor::lcd_shape(signal);
        if (lcd.needs_picture() || !(shape == lcd_shape)) {
            lcd_shape = shape;
            lcd.picture(lcd_picture(signal));
        }
        return lcd_scan(signal, lcd);
    }
    case VGA_CRT: return vga_scan(signal);
    default: return applecolor_scan(signal);
    }
}

void CardMonitor::follow_signal(Type type, const Frame &frame, const Scan &scan) {
    const Signal &signal = frame.signal;
    const double line_hz = signal.line_hz(), field_hz = signal.field_hz();
    // A monitor locks to timing that holds for a whole frame. The states that
    // pass while a mode is programmed never reach the screen.
    if (frame.programmed && scan.locked != lock_candidate) {
        lock_candidate = scan.locked;
        lock_since = frame.number;
    }
    char message[160];
    if (lock_candidate == out_of_range && frame.number >= lock_since + 2) {
        out_of_range = !lock_candidate;
        if (out_of_range) {
            const bool on_lcd = type == VGA_LCD;
            const std::string monitor = name + (on_lcd ? " VGA LCD" : type == VGA_CRT ? " VGA CRT" : " AppleColor RGB");
            if (on_lcd && !lcd_signal) {
                snprintf(message, sizeof message, "%s: no signal", monitor.c_str());
            } else if (!signal.sync) {
                snprintf(message, sizeof message, "%s: no sync, the card sends no sync pulses", monitor.c_str());
            } else if (scan.bad_sync) {
                snprintf(message, sizeof message, "%s: no sync, %s", monitor.c_str(),
                    signal.hsync_negative ? "VSync must be positive" : "HSync must be negative");
            } else if (on_lcd) {
                snprintf(message, sizeof message, "%s: out of range (%.2f kHz, %.2f Hz)", monitor.c_str(),
                    line_hz / 1000.0, field_hz);
            } else {
                // Name the rate the monitor cannot follow, with the range it takes.
                const auto &limits = type == VGA_CRT ? vga_limits : applecolor_limits;
                const bool line_out = line_hz < limits.line_min || line_hz > limits.line_max;
                const bool field_out = field_hz < limits.field_min || field_hz > limits.field_max;
                char line[48] = "", field[48] = "";
                if (line_out || !field_out)
                    snprintf(line, sizeof line, "lines %.2f kHz (%.2f-%.2f)", line_hz / 1000.0,
                        limits.line_min / 1000.0, limits.line_max / 1000.0);
                if (field_out || !line_out)
                    snprintf(field, sizeof field, "fields %.1f Hz (%.1f-%.1f)", field_hz, limits.field_min,
                        limits.field_max);
                snprintf(message, sizeof message, "%s: out of range, %s%s%s", monitor.c_str(), line,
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
        hold_since = frame.number;
        hold_shown = false;
    }
    if (hold_line && !hold_shown && !out_of_range && frame.number >= hold_since + 2) {
        hold_shown = true;
        std::string controls;
        for (const auto &[turned, control] : {std::pair{scan.h_hold, "H-HOLD"}, {scan.v_hold, "V-HOLD"},
                 {scan.v_height, "V-HEIGHT"}})
            if (turned) controls += std::string(controls.empty() ? "" : ", ") + control;
        snprintf(message, sizeof message, "%s AppleColor RGB: this mode needs %s adjusted (%.2f kHz, %.2f Hz)",
            name.c_str(), controls.c_str(), line_hz / 1000.0, field_hz);
        fprintf(stderr, "%s\n", message);
        show_notice(message);
    }
}

// Recreate the texture when the card changes geometry; force a full upload
// when switching windows because each texture has its own retained pixels.
// Null means no drawable texture.
SDL_Texture *CardMonitor::prepare_texture(SDL_Renderer *dest, Texture &texture, const SDL_FRect &area, Type type,
                                          const Frame &frame, bool full) {
    // Reject incomplete or excessive modes before allocating pixels.
    const Signal &signal = frame.signal;
    if (signal.width < 1 || signal.height < 1 || signal.width > MAX_DIMENSION || signal.height > MAX_DIMENSION)
        return nullptr;
    const auto shown = scan(type, signal);
    const bool on_lcd = type == VGA_LCD;
    texture.aspect = on_lcd ? lcd::aspect : 0;
    follow_signal(type, frame, shown);
    texture.raster.configure(shown.horizontal, shown.vertical, signal.interlaced, signal.border, !out_of_range,
        frame.field_phase, signal.total_width, frame.odd_field, signal.interlaced && !on_lcd);
    // On the LCD the texture holds the panel's picture at the size it is
    // shown, or at the panel's own size when it is shown larger, filtered from
    // the monitor's samples: on the GPU when it can, else on the CPU as each
    // changed row arrives.
    bool gpu = false;
    if (on_lcd) {
        const SDL_FRect content = picture_rect(area, texture.aspect);
        if (texture.panel.configure(texture.raster.width(), texture.raster.height(), int(content.w), int(content.h))) {
            texture.lcd_tables = 0;
            full = true;
        }
        gpu = use_lcd_gpu(dest) && prepare_lcd_source(dest, texture, full);
    }
    if (gpu) {
        texture.raster.sink = [&texture](const uint32_t *pixels, int top, int bottom) {
            const int width = texture.raster.width();
            const SDL_Rect rows = {0, top, width, bottom - top + 1};
            texture.lcd_samples_changed = true;
            return SDL_UpdateTexture(texture.lcd_source, &rows, pixels + size_t(top) * width,
                width * int(sizeof(uint32_t)));
        };
    } else if (on_lcd) {
        texture.raster.sink = [&texture](const uint32_t *pixels, int top, int bottom) {
            const auto [first, last] = texture.panel.update(pixels, top, bottom);
            if (last < first) return true;
            const int width = texture.panel.width();
            const SDL_Rect rows = {0, first, width, last - first + 1};
            return SDL_UpdateTexture(texture.value, &rows, texture.panel.pixels() + size_t(first) * width,
                width * int(sizeof(uint32_t)));
        };
    } else {
        texture.raster.sink = nullptr;
    }
    const int width = on_lcd ? texture.panel.width() : texture.raster.width();
    const int height = on_lcd ? texture.panel.height() : texture.raster.height();
    if (width < 1 || height < 1 || width > MAX_DIMENSION * 2 || height > MAX_DIMENSION * 2)
        return nullptr;
    if (!texture.value || texture.width != width || texture.height != height || texture.lcd_gpu != gpu) {
        for (auto &out : video_system->outputs)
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
    SDL_SetTextureScaleMode(texture.value, video_system->display_pixel_mode == DM_PIXEL_FUZZ
        ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_PIXELART);
    if (!upload(texture, frame, full)) return nullptr;
    if (gpu && texture.lcd_samples_changed) {
        texture.lcd_samples_changed = false;
        if (!lcd_gpu.run(texture.lcd_source, texture.value, {texture.raster.height(), width, height})) return nullptr;
    }
    return texture.value;
}

// Give the raster the changed rows and send the part of the scan that they
// change. False keeps the raster's rows for the next frame.
bool CardMonitor::upload(Texture &texture, const Frame &frame, bool full) {
    auto &raster = texture.raster;
    const int width = frame.signal.width, height = frame.signal.height;
    const int top = full ? 0 : std::max(0, frame.top), bottom = full ? height - 1 : std::min(height - 1, frame.bottom);
    if (!full && !raster.sink && !frame.border_changes && raster.direct_upload(width, height)) {
        // The scan texture already contains the border and blanking. Upload
        // changed active pixels at their exact scan coordinates with the native
        // pitch; the usual full-width region needs no SDL row repacking either.
        for (const auto &region : raster.active_regions()) {
            const int first = std::max(top, region.source_y);
            const int last = std::min(bottom + 1, region.source_y + region.height);
            if (last <= first) continue;
            const SDL_Rect damage = {region.left, region.top + first - region.source_y, region.width, last - first};
            if (!SDL_UpdateTexture(texture.value, &damage, frame.pixels + size_t(first) * width + region.source_x,
                width * int(sizeof(uint32_t)))) return false;
            raster.source_uploaded();
        }
        return true;
    }
    // A renderer switch or recreated texture cannot borrow its old GPU
    // contents, including rows previously uploaded without a staging copy.
    if (full) raster.invalidate();
    raster.update(frame.pixels, width, height, top, bottom, frame.border_changes);
    if (full) raster.full_upload();
    if (raster.bottom() >= raster.top()) {
        if (raster.sink) {
            if (!raster.sink(raster.pixels(), raster.top(), raster.bottom())) return false;
        } else {
            const SDL_Rect damage = {0, raster.top(), raster.width(), raster.bottom() - raster.top() + 1};
            if (!SDL_UpdateTexture(texture.value, &damage, raster.pixels() + size_t(damage.y) * raster.width(),
                raster.width() * int(sizeof(uint32_t)))) return false;
        }
    }
    raster.uploaded();
    return true;
}

// The GPU filter works on the main window's renderer. Set it up on first use.
bool CardMonitor::use_lcd_gpu(SDL_Renderer *dest) {
    if (dest != video_system->renderer) return false;
    if (!lcd_gpu_tried) {
        lcd_gpu_tried = true;
        lcd_gpu.init(dest, video_system->gpu_device);
    }
    return lcd_gpu.ready();
}

// Size the GPU filter's input for this capture and these taps: the samples in
// the top rows, the tap tables below. Writes the tables when they changed and
// sets full when every sample row must be sent again. False when this size
// needs more taps than the shader reads, so the CPU filters it.
bool CardMonitor::prepare_lcd_source(SDL_Renderer *dest, Texture &texture, bool &full) {
    if (texture.lcd_tables < 0) return false;
    constexpr int taps = lcd::Panel::gpu_taps;
    const int width = std::max({texture.raster.width(), texture.panel.width(), texture.panel.height()});
    const int height = texture.raster.height() + 2 * taps;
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
        const SDL_Rect area = {0, texture.raster.height(), width, 2 * taps};
        if (!SDL_UpdateTexture(texture.lcd_source, &area, rows.data(), width * int(sizeof(uint32_t)))) return false;
        texture.lcd_tables = 1;
    }
    return true;
}

// A notice lasts 4 s, over the picture or over a steady message.
void CardMonitor::show_notice(const std::string &text) {
    notice = text;
    notice_until = SDL_GetTicksNS() + 4'000'000'000ull;
}

// The steady message is centered: the monitor has no picture then. A notice
// sits near the top, over a picture. The font follows the monitor height in
// output pixels.
void CardMonitor::draw_screen_messages(SDL_Renderer *dest, const SDL_FRect &area) {
    if (!notice.empty() && SDL_GetTicksNS() >= notice_until) notice.clear();
    if ((steady_message.empty() && notice.empty()) || area.w < 1 || area.h < 1) return;
    const float size = std::clamp(std::round(area.h / 22.0f), 12.0f, 44.0f);
    if (!text) {
        text = std::make_unique<TextRenderer>(video_system->renderer, "fonts/OpenSans-Regular.ttf", size);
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
void CardMonitor::draw_message_box(SDL_Renderer *dest, const std::string &message, const SDL_FRect &area,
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
