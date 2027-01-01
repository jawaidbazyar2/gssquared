#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <SDL3/SDL.h>
#include <functional>
#include <map>
#include "computer.hpp"
#include "util/EventQueue.hpp"
#include "display/types.hpp"
#include "ui/Clipboard.hpp"
#include "ui/ScreenshotWriter.hpp"
#include "devices/displaypp/RGBA.hpp"
#include "display/shaders/GpuFragmentPass.hpp"

enum class CardMonitorView; // util/SystemSettings.hpp
class NtscGpu;
class GsCompositeGpu;
class GsRgbGpu;

// somewhere calculate the window size properly (42+49, and 19+21)
#define BORDER_WIDTH 42
#define BORDER_HEIGHT 20

// Debug builds advertise themselves in the native window title bar.
inline std::string gs2_window_title(const char *title) {
    std::string out = title ? title : "";
#if defined(GS2_DEBUG_BUILD)
    out += " [Debug]";
#endif
    return out;
}

typedef enum {
    DISPLAY_WINDOWED_MODE = 0,
    DISPLAY_FULLSCREEN_MODE = 1,
    NUM_FULLSCREEN_MODES
} display_fullscreen_mode_t;

/** Display Modes */

typedef enum {
    DM_ENGINE_NTSC = 0,
    DM_ENGINE_RGB,
    DM_ENGINE_MONO,
    DM_ENGINE_GSCOMPOSITE,  // IIgs: RGB output through a modeled RGB-to-composite encoder
    DM_NUM_COLOR_ENGINES
} display_color_engine_t;

typedef enum {
    DM_MONO_WHITE = 0,
    DM_MONO_GREEN,
    DM_MONO_AMBER,
    DM_NUM_MONO_MODES
} display_mono_color_t;

typedef enum {
    DM_PIXEL_FUZZ = 0,
    DM_PIXEL_SQUARE,
    DM_NUM_PIXEL_MODES
} display_pixel_mode_t;

enum class video_layer_mode {
    exclusive,
    base,
    overlay
};

struct video_output_t {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_GPUDevice *gpu_device = nullptr;

    SDL_FRect target = { 0.0f, 0.0f, 0.0f, 0.0f };
    // Guest-visible screen area within the render target (excludes bezel borders).
    SDL_FRect content = { 0.0f, 0.0f, 0.0f, 0.0f };

    float aspect_ratio = 0.0f;
    int window_width = 0;
    int window_height = 0;

    SDL_Texture *scene_target = nullptr;
    int scene_target_w = 0;
    int scene_target_h = 0;

    // Per-renderer CRT pass. Bound to this output's gpu_device; not shared.
    GpuFragmentPass crt_pass;
    // VOC chroma-key overlay pass. Created on the primary GPU renderer only.
    GpuFragmentPass voc_pass;
    // Last guest blit. Producer-owned unless it aliases upload_texture.
    SDL_Texture *last_texture = nullptr;
    // Source geometry of the last guest blit, for CRT uniforms and capture.
    SDL_FRect last_srcrect = { 0.0f, 0.0f, 0.0f, 0.0f };
    // Destination of that blit in this output's pixel space (may be inset vs target).
    SDL_FRect last_dstrect = { 0.0f, 0.0f, 0.0f, 0.0f };
    // Capture/clipboard: Apple Mega II duplicates each source row. CRT pitch
    // uses last_srcrect vs last_dstrect, not this flag.
    bool double_scanlines = false;
    // Videosystem-owned streaming texture for render_rgba() on this output.
    SDL_Texture *upload_texture = nullptr;
    int upload_w = 0;
    int upload_h = 0;
    // 1:1 keyed Apple overlay (VOC). Shader writes here; dest blit uses FUZZ/PIXELART.
    SDL_Texture *chroma_keyed = nullptr;
    int chroma_keyed_w = 0;
    int chroma_keyed_h = 0;

    std::function<void()> on_close;
    // Guest layers on this output. Exclusive: first true wins, highest z first.
    // Base then overlay run only when no exclusive claimed (back to front, lower z first).
    struct layer_t {
        uint64_t id = 0;
        video_layer_mode mode = video_layer_mode::exclusive;
        std::function<bool(bool)> handler;
    };
    std::multimap<int, layer_t, std::greater<int>> exclusives;
    std::multimap<int, layer_t> bases;
    std::multimap<int, layer_t> overlays;
    bool primary = false;
    // Web only: this output has no window of its own. It is part of the
    // primary's canvas and uses its window and renderer.
    bool beside = false;
    // Used only with beside: a mouse button was pressed on this picture and is
    // still down.
    bool mouse_down = false;
};


struct video_system_t {
    using FrameHandler = std::function<bool(bool)>;
    using HostOverlayHandler = std::function<void()>;

    std::vector<HostOverlayHandler> host_overlays;
    // Output 0 is always the primary Apple window; additional outputs are
    // registered via add_output() / remove_output() (card-monitor extra, later VOC).
    std::vector<std::unique_ptr<video_output_t>> outputs;

    // Compatibility aliases mirroring outputs[0] (the primary Apple window).
    SDL_Window *window = nullptr; // primary emulated display window
    SDL_Renderer* renderer = nullptr;
    // Non-null when the renderer is the SDL GPU-backed renderer (required for
    // custom fragment-shader post-processing). Null means we fell back to the
    // classic renderer and shader effects are unavailable.
    SDL_GPUDevice *gpu_device = nullptr;
    // Alias of outputs[0]->crt_pass. Only created when the primary GPU device is non-null.
    GpuFragmentPass crt_pass;
    // GPU NTSC / monochrome decoder for the composite path. Null when unavailable
    // (classic renderer, no shader for this backend, or --ntsc-cpu).
    NtscGpu *ntsc_gpu = nullptr;
    GsCompositeGpu *gscomposite_gpu = nullptr;
    // RGB normalization is independent of the composite decoder selection.
    GsRgbGpu *gsrgb_gpu = nullptr;
    // Offscreen render target the emulator frame is drawn into when the CRT
    // shader is active; it is then blitted to the swapchain through the shader.
    // Sized to the renderer's pixel output and recreated on resize.
    SDL_Texture *scene_target = nullptr;
    int scene_target_w = 0;
    int scene_target_h = 0;
    // User toggle for the CRT post-process shader. Only takes effect when the
    // GPU renderer + shader are available (crt_pass.ok()).
    bool crt_shader_enabled = false;

    display_fullscreen_mode_t display_fullscreen_mode = DISPLAY_WINDOWED_MODE;
    display_color_engine_t display_color_engine = DM_ENGINE_NTSC;
    // Set by the display for IIgs platforms; F2 skips GS Composite otherwise.
    bool gscomposite_allowed = false;
    display_mono_color_t display_mono_color = DM_MONO_GREEN;
    display_pixel_mode_t display_pixel_mode = DM_PIXEL_FUZZ;
    bool mono_persistence_enabled = true;

    SDL_FRect target = { 0.0f, 0.0f, 0.0f, 0.0f };
    // Guest-visible screen area within the render target (excludes bezel borders).
    SDL_FRect content = { 0.0f, 0.0f, 0.0f, 0.0f };

    int border_width = BORDER_WIDTH;
    int border_height = BORDER_HEIGHT;
    float aspect_ratio = 0.0;
    /* float scale_x = 2.0f;
    float scale_y = 4.0f; */
    int window_width = 0;
    int window_height = 0;

    EventQueue *event_queue = nullptr;

    ClipboardImage *clip = nullptr;
    ScreenshotWriter *screenshot_writer = nullptr;

    bool mouse_captured = false;
    bool old_mouse_captured = false;
    // True while the OSD control panel or a modal dialog needs the host cursor visible.
    bool osd_control_panel_open = false;

    RGBA_t mono_color_table[DM_NUM_MONO_MODES] = {
        RGBA_t::make(0xFF, 0xFF, 0xFF), // white
        RGBA_t::make(0x00, 0xFF, 0x4A), // green (was 55) chosen from measuring @ 549nm
        RGBA_t::make(0xFF, 0xBF, 0x00)  // amber
    };
    // GPU mono phosphor persistence: fraction of light (linear) kept per emulated frame.
    float mono_persistence_table[DM_NUM_MONO_MODES] = {
        0.0256f,     // white
        0.31640625f, // green
        0.1296f      // amber
    };

protected:
    bool init_output(video_output_t &out, const char *title, int nom_w, int nom_h, float aspect, bool is_primary);
    void destroy_output(video_output_t &out);
    void sync_primary_aliases();
    // Focused video window, or primary if none (debugger is not a video output).
    video_output_t *focused_video_output() const;
    void calculate_target_rect(video_output_t &out, int new_w, int new_h);
    void calculate_target_rect(int new_w, int new_h);
    // Create the CRT fragment shader and its GPU render state on this output.
    // No-op (returns false) when the GPU renderer is not in use.
    bool init_crt_shader(video_output_t &out);
    bool init_voc_shader(video_output_t &out);
    // Create the GPU NTSC decoder when the backend has an ntsc shader and --ntsc-cpu is not set.
    bool init_ntsc_gpu();
    bool init_gscomposite_gpu();
    bool init_gsrgb_gpu();
    // Create/recreate an output's offscreen scene_target to match (w x h) pixels.
    // No-op when GPU CRT is unavailable for that output. Called at init and on resize.
    void ensure_scene_target(video_output_t &out, int w, int h);
    void ensure_scene_target(int w, int h);
    void show_crt_shader_unavailable();
    // GPU readback of this output's last guest blit. Caller owns the surface.
    SDL_Surface *capture_output_surface(video_output_t &out);
    // When the CRT shader is active, blit this output's scene_target onto its
    // swapchain (through that output's shader). No-op otherwise.
    void present_output(video_output_t &out);
    // Primary-only wrapper: present_output(*outputs[0]). Called by frame() after
    // guest composition and before host overlays are drawn.
    void present_scene();
    // Put each card's picture where Display > Card Monitor says.
    void sync_card_monitor_outputs();
    bool ensure_upload_texture(video_output_t &out, int w, int h);
    // Clear, run this output's layers, restore the swapchain target.
    void compose_output(video_output_t &out, bool force_full_frame);
    uint64_t add_exclusive(video_output_t &out, int weight, FrameHandler handler);
    void remove_exclusive(video_output_t &out, uint64_t id);
    // Picture of one card (see register_card_picture). bound is the output that
    // has its layers now, or null.
    struct card_picture_t {
        uint64_t id = 0;
        int weight = 1;
        std::string name;
        FrameHandler handler;
        FrameHandler base;
        FrameHandler overlay;
        bool own_monitor = false;
        video_output_t *bound = nullptr;
        uint64_t exclusive_id = 0;
        uint64_t base_id = 0;
        uint64_t overlay_id = 0;
        // output is the card's own output in Separate view, or null. closed:
        // the user closed that output's window.
        video_output_t *output = nullptr;
        bool closed = false;
    };
    void bind_card_layers(card_picture_t &card, video_output_t *out);
    CardMonitorView card_view() const;
    // Store the choice. Reopens card windows that the user closed.
    void set_card_view(CardMonitorView view, const std::string &card);
    // Index of the card shown in Primary: the user's choice, or the last one
    // registered.
    size_t primary_card() const;

public:
    video_system_t(computer_t *computer);
    ~video_system_t();
    video_output_t *find_output_by_window_id(SDL_WindowID id) const;
    // Secondary video output registry (returns nullptr on failure). On the web
    // the output is a cell beside the Apple picture on the one canvas.
    video_output_t *add_output(const char *title, int nom_w, int nom_h, std::function<void()> on_close = {});
    void remove_output(video_output_t *output);
    bool any_video_output_focused() const;
    void set_window_title(const char *title);
    void window_resize(const SDL_Event &event);
    // Recompute the target rect from the renderer's real pixel output size
    // (not window points), so the emulator image is sized for the high-DPI backbuffer.
    void update_target_from_output(video_output_t &out);
    void update_target_from_output();
    void toggle_fullscreen();
    void set_window_fullscreen(display_fullscreen_mode_t mode);
    display_fullscreen_mode_t get_window_fullscreen();
    void sync_window();
    void render_frame(video_output_t &out, SDL_Texture *texture, SDL_FRect *srcrect, SDL_FRect *dstadj,
        bool respect_mode = true, const SDL_FRect *content_inset_src = nullptr, bool double_scanlines = true);
    void render_frame(SDL_Texture *texture, SDL_FRect *srcrect, SDL_FRect *dstadj, bool respect_mode = true,
        const SDL_FRect *content_inset_src = nullptr);
    // Present a framebuffer with no baked-in bezel (Second Sight VGA, GPU, text).
    // Fills the Apple II border area and blits src into the same content hole
    // Mega II modes use (BASE_WIDTH x BASE_HEIGHT inside the 644x232 canvas).
    void render_frame_vga(SDL_Texture *texture, SDL_FRect *srcrect,
        uint8_t border_r, uint8_t border_g, uint8_t border_b, bool respect_mode = true);
    void clear();
    void present();
    // The letterboxed display dest (`target`) expressed in window points, so
    // overlay UI (ImGui menu) can sit immediately above it instead of in the
    // unused bars that SDL paints black at present().
    SDL_FRect target_rect_in_window_points() const;
    bool display_capture_mouse(bool capture);
    bool display_capture_mouse_message(bool capture);
    bool is_mouse_captured();
    void raise();
    void raise(SDL_Window *window);
    void hide(SDL_Window *window);
    void show(SDL_Window *window);
    void send_engine_message();
    void toggle_display_engine();
    void set_display_engine(display_color_engine_t mode);
    void set_display_mono_color(display_mono_color_t mode);
    void copy_screen();
    void save_screenshot();
    bool primary_png(std::vector<uint8_t> &png);
    void flip_display_scale_mode();
    void set_display_pixel_mode(display_pixel_mode_t mode);
    void set_mono_persistence(bool enabled);
    // Persistence needs a GPU decoder (Apple II composite or IIgs GS composite).
    bool mono_persistence_available() const { return ntsc_gpu || gscomposite_gpu; }
    // True when the CRT post-process shader is available to be used.
    bool crt_shader_available() const { return crt_pass.ok(); }
    NtscGpu *get_ntsc_gpu() const { return ntsc_gpu; }
    GsCompositeGpu *get_gscomposite_gpu() const { return gscomposite_gpu; }
    GsRgbGpu *get_gsrgb_gpu() const { return gsrgb_gpu; }
    bool get_crt_shader_enabled() const { return crt_shader_enabled; }
    void set_crt_shader_enabled(bool enabled, bool show_message = false);
    void toggle_crt_shader();
    // Guest layer on an output. Exclusive z is today's weight (higher first).
    uint64_t add_layer(video_output_t &out, video_layer_mode mode, int z, FrameHandler handler);
    void remove_layer(video_output_t &out, uint64_t id);
    // Output currently being composed (output 0 if none).
    video_output_t *active_compose_output();
    // Register a host UI overlay (e.g. OSD) drawn last on the primary window
    // in window-point coordinates, after guest composition and Shadow Mask.
    void register_host_overlay(HostOverlayHandler handler);
    void clear_host_overlays();
    // Full video frame: compose guest layers, apply Shadow Mask (if active),
    // draw registered host overlays, and present.
    void frame(bool force_full_frame = false);
    // Compose guest layers only (no Shadow Mask blit, host overlays, or present).
    void update_display(bool force_full_frame = false);
    void push_mouse_capture(bool capture);
    void pop_mouse_capture();
    RGBA_t get_mono_color() { return mono_color_table[display_mono_color]; };
    float get_mono_persistence() { return mono_persistence_table[display_mono_color]; };

    // Card pictures (Videx, VOC). Exclusive claims the VOC/Videx picture;
    // optional base/overlay run when exclusive returns false (VOC camera + Mega
    // II key). Display > Card Monitor places those layers on the Apple window
    // (Primary, one card) or an extra output for each card (Separate). Closing
    // the last extra window restores Primary. own_monitor: handler always
    // claims the output, so in Primary the card would hide the Apple picture.
    // Any such card makes Separate the default. Returns the ID for
    // unregister_card_picture().
    uint64_t register_card_picture(int weight, const char *name, FrameHandler handler,
        FrameHandler base = {}, FrameHandler overlay = {}, bool own_monitor = false);
    void unregister_card_picture(uint64_t id);
    bool has_card_output() const { return !card_pictures.empty(); }
    // Choices in Display > Card Monitor: Off, Primary for each card, Separate.
    std::vector<std::string> card_monitor_views() const;
    int card_monitor_view() const;
    void set_card_monitor_view(int view);
    // Map a mouse event on a card's extra output to the same place in the Apple
    // picture, which is where the guest's mouse is. Returns false if the event
    // is anything else.
    bool map_card_mouse(SDL_Event &event);
    // True while composing a non-primary output (Videx AN0+TEXT is Primary-only).
    bool composing_extra_output() const { return composing != nullptr && !composing->primary; }
    // Upload CPU pixels onto the output currently being composed (card extra
    // in Separate, primary otherwise). Tint is SDL color-mod (Videx phosphor).
    // srcrect/content_inset crop the uploaded buffer like render_frame.
    // pitch_bytes 0 means width * sizeof(RGBA_t).
    void render_rgba(const void *pixels, int width, int height, SDL_FRect *dstadj,
        bool double_scanlines, RGBA_t tint = RGBA_t::make(0xFF, 0xFF, 0xFF),
        const SDL_FRect *srcrect = nullptr, const SDL_FRect *content_inset_src = nullptr,
        int pitch_bytes = 0);

    // VOC overlay: Mega II exclusive yields; camera is base; Mega II is overlay.
    void set_base_overlay_active(bool active) { overlay_active = active; }
    bool base_overlay_active() const { return overlay_active; }
    // Key the Apple overlay (4-bit RGB nibbles, dissolve 0..7). key_on false
    // uses nonkey_dissolve for every pixel.
    void set_overlay_chroma_key(bool key_on, uint8_t r4, uint8_t g4, uint8_t b4,
        uint8_t key_dissolve, uint8_t nonkey_dissolve);

private:
    bool overlay_chroma_blit(video_output_t &out, SDL_Texture *texture, SDL_FRect *srcrect,
        const SDL_FRect &adj_target, bool respect_mode);
    // Extra outputs can't sample another window's SDL textures. Copy into this
    // output's upload_texture (read_texture() on the primary's renderer).
    SDL_Texture *adopt_texture(video_output_t &out, SDL_Texture *texture);
    std::vector<std::unique_ptr<card_picture_t>> card_pictures;
    uint64_t next_layer_id = 1;
    // Output currently inside compose_output(); nullptr between composes.
    video_output_t *composing = nullptr;
    bool overlay_active = false;
    bool blending_overlay = false;
    bool chroma_key_on = false;
    uint8_t chroma_r4 = 0;
    uint8_t chroma_g4 = 0;
    uint8_t chroma_b4 = 0;
    uint8_t chroma_key_dissolve = 7;
    uint8_t chroma_nonkey_dissolve = 0;
};
