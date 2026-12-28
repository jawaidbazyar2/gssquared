/*
 *   Monitor on the video output of a slot card. Each card has its own object,
 *   so a machine can have any number of monitors of any type.
 *
 *   A card registers a picture with video_system_t, which owns the windows and
 *   places the picture (Display > Card Monitor). Its handler passes signal
 *   timing and pixels to draw(). A monitor then locks to the signal, or shows a
 *   message with the reason why it can't, and draws the active display with
 *   border and blanking as its type would show them.
 *
 *   To add a monitor type: add a value to Type, a scan function to
 *   CardMonitorModels.hpp and a case to CardMonitor::scan().
 */

#pragma once

#include <SDL3/SDL.h>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>
#include "display/CardMonitorLcd.hpp"
#include "display/CardMonitorModels.hpp"
#include "display/CardMonitorRaster.hpp"
#include "display/LcdGpu.hpp"

struct video_system_t;
struct TextRenderer;
struct video_output_t;

class CardMonitor {
public:
    enum Type { APPLECOLOR_RGB, VGA_CRT, VGA_LCD };
    // Largest active display accepted, in pixels and lines.
    static constexpr int MAX_DIMENSION = 4096;

    // One completed frame from the card.
    struct Frame {
        card_monitor::Signal signal;
        // Frame number. Used to change lock only after new timing has lasted a
        // full frame.
        uint64_t number = 0;
        // False until the card's timing is programmed, for example after a
        // reset. Lock then stays as it was, without a message.
        bool programmed = true;
        // Interlaced only: pixel of the line where the odd field's VSync
        // starts, and whether the odd field is the newer one.
        int field_phase = 0;
        bool odd_field = false;
        // signal.width x signal.height pixels, 0xFFRRGGBB. Null if the card has
        // no picture.
        const uint32_t *pixels = nullptr;
        // Rows changed since draw() last returned true. None if bottom < top.
        int top = 0, bottom = -1;
        // Border colors, if the border changed color during the frame;
        // otherwise null.
        const std::vector<CardMonitorRaster::BorderChange> *border_changes = nullptr;
    };

    // name is the card name shown in messages.
    CardMonitor(video_system_t *video_system, const char *name);
    // Unregister the card's picture before destroying this object, because the
    // picture handler uses it.
    ~CardMonitor();
    CardMonitor(const CardMonitor &) = delete;
    CardMonitor &operator=(const CardMonitor &) = delete;

    // Draw a frame on the output that the video system is drawing. Returns true
    // if the changed rows are now in the picture; if false, report them again
    // with the next frame.
    bool draw(Type type, const Frame &frame);
    // Show text over the picture for a few seconds.
    void show_notice(const std::string &text);
    // True if this computer can show the type. On the web, the LCD needs a
    // hardware GPU.
    static bool offered(Type type) { return type != VGA_LCD || lcd_gpu_offered(); }

    // Largest centered rectangle with this aspect, same as
    // video_system_t::calculate_target_rect().
    static SDL_FRect frame_rect(const SDL_FRect &target, float aspect) {
        float w = target.w, h = w / aspect;
        if (h > target.h) { h = target.h; w = h * aspect; }
        return {target.x + (target.w - w) * 0.5f, target.y + (target.h - h) * 0.5f, w, h};
    }
    // Picture position in the monitor area. With aspect 0 it fills the area. An
    // LCD panel keeps its aspect, with black at the sides, and is aligned to
    // whole pixels, because it is already scaled and must not be filtered
    // again.
    static SDL_FRect picture_rect(const SDL_FRect &area, float aspect) {
        if (aspect <= 0) return area;
        const SDL_FRect fit = frame_rect(area, aspect);
        return {std::round(fit.x), std::round(fit.y), std::round(fit.w), std::round(fit.h)};
    }

private:
    // Picture for one window. SDL textures belong to one renderer, so each
    // window needs its own.
    struct Texture {
        SDL_Texture *value = nullptr;
        int width = 0, height = 0;
        CardMonitorRaster raster;
        // LCD panel aspect, or 0 if the picture fills the area.
        float aspect = 0;
        // LCD panel scaler. Its output, at the size shown, goes into value.
        card_monitor::lcd::Panel panel;
        // GPU filter input: samples and weights. Filter output goes into value.
        SDL_Texture *lcd_source = nullptr;
        int lcd_source_width = 0, lcd_source_height = 0;
        // State of the weights in lcd_source: 0 not written, 1 written, -1 more
        // than the shader can read, so use the CPU filter at this size.
        int lcd_tables = 0;
        bool lcd_gpu = false;
        bool lcd_samples_changed = false;
    };
    video_system_t *video_system;
    std::string name;
    // One entry per window. A closed window takes its renderer and textures
    // with it, and SDL never reuses window IDs.
    std::map<SDL_WindowID, Texture> textures;
    // Window drawn last. Other windows have older textures, so switching
    // windows needs all rows.
    SDL_WindowID shown_window = 0;
    // GPU filter for the LCD. Only works with the main window's renderer; other
    // windows use the CPU filter.
    LcdGpu lcd_gpu;
    bool lcd_gpu_tried = false;
    bool use_lcd_gpu(SDL_Renderer *dest);
    bool prepare_lcd_source(SDL_Renderer *dest, Texture &texture, bool &full);
    // out_of_range: not locked, no picture. Follows lock_candidate, the lock
    // state of the newest frame, once that has lasted a full frame since frame
    // lock_since.
    bool out_of_range = false, lock_candidate = true;
    uint64_t lock_since = 0;
    // Messages drawn over the picture. steady_message stays until the monitor
    // locks again. notice disappears at notice_until (ns).
    std::string steady_message, notice;
    uint64_t notice_until = 0;
    // Draws messages in a font size that follows the monitor height.
    std::unique_ptr<TextRenderer> text;
    void draw_screen_messages(SDL_Renderer *dest, const SDL_FRect &area);
    void draw_message_box(SDL_Renderer *dest, const std::string &message, const SDL_FRect &area, bool centered);
    // Show one notice per mode that needs a control on the back of the monitor
    // turned. hold_line and hold_field are that mode's rates, or 0.
    double hold_line = 0, hold_field = 0;
    uint64_t hold_since = 0;
    bool hold_shown = false;
    // LCD monitor controller, the picture shape Auto last ran for, and whether
    // the controller finds a signal.
    card_monitor::lcd::Monitor lcd;
    card_monitor::LcdShape lcd_shape;
    bool lcd_signal = false;

    // Part of the signal that this type of monitor shows.
    card_monitor::Scan scan(Type type, const card_monitor::Signal &signal);
    // Update lock and messages from this frame.
    void follow_signal(Type type, const Frame &frame, const card_monitor::Scan &scan);
    // Returns the texture to show, or null for no picture. area is the monitor
    // area in output pixels. full: send all rows.
    SDL_Texture *prepare_texture(SDL_Renderer *dest, Texture &texture, const SDL_FRect &area, Type type,
                                 const Frame &frame, bool full);
    bool upload(Texture &texture, const Frame &frame, bool full);
};
