/*
 *   A monitor on the video output of a slot card. Each card has its own object,
 *   so a machine can have any number of monitors, of the same type or not.
 *
 *   The card registers a card picture with video_system_t, which owns the
 *   windows, places the picture (Display > Card Monitor) and presents it. The
 *   card's handler gives draw() its signal and the pixels of its active
 *   display. The monitor locks to that signal or shows why it cannot, adds the
 *   border and blanking that its type shows, and draws into the output that
 *   the video system composes.
 *
 *   A new type of monitor is a scan function in CardMonitorModels.hpp, a value
 *   of Type, and a case in CardMonitor::scan().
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
    // The largest active display, in pixels and lines.
    static constexpr int MAX_DIMENSION = 4096;

    // One completed frame of the card.
    struct Frame {
        card_monitor::Signal signal;
        // Counts the card's frames. A lock changes after its timing holds for
        // a whole frame.
        uint64_t number = 0;
        // The card has programmed its timing. Without it, as after reset, the
        // signal gives nothing to lock to or reject.
        bool programmed = true;
        // An interlaced signal: the odd field's sync phase in pixels, and
        // whether the odd field is the one that the card sends now.
        int field_phase = 0;
        bool odd_field = false;
        // signal.width x signal.height pixels, 0xFFRRGGBB. Null: no picture.
        const uint32_t *pixels = nullptr;
        // The rows that changed since the last frame that draw() took;
        // bottom < top: none.
        int top = 0, bottom = -1;
        // Changes of the border color inside the frame, or null.
        const std::vector<CardMonitorRaster::BorderChange> *border_changes = nullptr;
    };

    // name is the card's name, as the monitor's messages show it.
    CardMonitor(video_system_t *video_system, const char *name);
    // The card's picture is unregistered first, so no handler uses the monitor.
    ~CardMonitor();
    CardMonitor(const CardMonitor &) = delete;
    CardMonitor &operator=(const CardMonitor &) = delete;

    // Draw the frame on the output that the video system composes. True: the
    // monitor took the changed rows. False: give them again with the next frame.
    bool draw(Type type, const Frame &frame);
    // Show text for a few seconds, over the picture.
    void show_notice(const std::string &text);
    // Whether this computer can show the type: the web build needs a hardware
    // GPU for the LCD.
    static bool offered(Type type) { return type != VGA_LCD || lcd_gpu_offered(); }

    // Match video_system_t::calculate_target_rect: one centered aspect fit for
    // the complete monitor window. Sampling/cropping belongs to the scan, so
    // active video and its overscan can never receive different scale factors.
    static SDL_FRect frame_rect(const SDL_FRect &target, float aspect) {
        float w = target.w, h = w / aspect;
        if (h > target.h) { h = target.h; w = h * aspect; }
        return {target.x + (target.w - w) * 0.5f, target.y + (target.h - h) * 0.5f, w, h};
    }
    // Where the monitor shows its picture: an LCD panel at its own aspect with
    // black edges, on whole pixels so that its scaled picture is not filtered
    // again; any other monitor (aspect 0) in the whole area.
    static SDL_FRect picture_rect(const SDL_FRect &area, float aspect) {
        if (aspect <= 0) return area;
        const SDL_FRect fit = frame_rect(area, aspect);
        return {std::round(fit.x), std::round(fit.y), std::round(fit.w), std::round(fit.h)};
    }

private:
    // The monitor's picture on one window. Each renderer needs its own copy
    // because SDL textures cannot cross renderers.
    struct Texture {
        SDL_Texture *value = nullptr;
        int width = 0, height = 0;
        CardMonitorRaster raster;
        // The picture's aspect on an LCD panel; 0 fills the monitor frame.
        float aspect = 0;
        // The LCD panel's picture at the size it is shown, which the texture
        // holds on that monitor.
        card_monitor::lcd::Panel panel;
        // With the GPU filter: its input, the samples and the panel's tap
        // tables. The filter draws into value, which is then a render target.
        SDL_Texture *lcd_source = nullptr;
        int lcd_source_width = 0, lcd_source_height = 0;
        // The tap rows: 0 still to write, 1 written, -1 more taps than the
        // shader reads, so this size filters on the CPU.
        int lcd_tables = 0;
        bool lcd_gpu = false;
        bool lcd_samples_changed = false;
    };
    video_system_t *video_system;
    std::string name;
    // By window. The video system closes a window with its renderer and
    // textures, and SDL never uses a window ID again.
    std::map<SDL_WindowID, Texture> textures;
    // The one that was drawn last; the others are behind and need a full upload.
    SDL_WindowID shown_window = 0;
    // The LCD filter on the GPU, for the main window's renderer only. An extra
    // window, or a renderer without the pass, filters on the CPU.
    LcdGpu lcd_gpu;
    bool lcd_gpu_tried = false;
    bool use_lcd_gpu(SDL_Renderer *dest);
    bool prepare_lcd_source(SDL_Renderer *dest, Texture &texture, bool &full);
    // The monitor cannot lock to the current signal and shows no picture.
    // A changed lock takes effect after its timing holds for a whole card
    // frame: lock_since is the card frame of the change.
    bool out_of_range = false, lock_candidate = true;
    uint64_t lock_since = 0;
    // The monitor's own messages, drawn over the picture, as a real monitor
    // shows "out of range". The steady one stays while its condition lasts; a
    // notice ends at notice_until (ns).
    std::string steady_message, notice;
    uint64_t notice_until = 0;
    std::unique_ptr<TextRenderer> text; // its font follows the picture size
    void draw_screen_messages(SDL_Renderer *dest, const SDL_FRect &area);
    void draw_message_box(SDL_Renderer *dest, const std::string &message, const SDL_FRect &area, bool centered);
    // A mode that needs a back-panel control turned gets one short notice:
    // hold_line and hold_field are its rates, 0 for no such mode.
    double hold_line = 0, hold_field = 0;
    uint64_t hold_since = 0;
    bool hold_shown = false;
    // The LCD monitor's controller and the picture shape of its last Auto.
    // lcd_signal: the controller measures a signal.
    card_monitor::lcd::Monitor lcd;
    card_monitor::LcdShape lcd_shape;
    bool lcd_signal = false;

    // The part of the signal that this type of monitor shows.
    card_monitor::Scan scan(Type type, const card_monitor::Signal &signal);
    // Take the monitor's lock and its messages from the current signal.
    void follow_signal(Type type, const Frame &frame, const card_monitor::Scan &scan);
    // Update texture for dest; return it or null if geometry/upload/allocation fails.
    // area is the monitor's area in output pixels; full: send every row.
    SDL_Texture *prepare_texture(SDL_Renderer *dest, Texture &texture, const SDL_FRect &area, Type type,
                                 const Frame &frame, bool full);
    bool upload(Texture &texture, const Frame &frame, bool full);
};
