#include "gs2.hpp"
#include "SDL3/SDL_events.h"
#include "SDL3/SDL_mouse.h"
#include "computer.hpp"
#include "videosystem.hpp"
#include "display/shaders/AppleColor.hpp"
#ifdef SDL_PLATFORM_MACOS
#include "platform-specific/macos/edr.hpp"
#endif
#include "display/display.hpp"
#include "ui/Clipboard.hpp"
#include "ui/ScreenshotWriter.hpp"
#include <SDL3_image/SDL_image.h>
#include "paths.hpp"
#include "util/Event.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include "util/dialog.hpp"
#include "util/SystemSettings.hpp"
#include "display/NtscGpu.hpp"
#include "display/GsCompositeGpu.hpp"
#include "display/GsRgbGpu.hpp"
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#endif

#ifdef SDL_PLATFORM_MACOS
static void update_edr(video_output_t &out) {
    if (!out.linear_output) return;
    const Uint64 now = SDL_GetTicks();
    if (now < out.edr_next_check) return;
    const auto limits = display_edr(out.window);
    const float headroom = std::isfinite(limits.current)
        ? std::clamp(limits.current, 1.0f, 4.0f) : 1.0f;
    if (!out.edr_next_check || std::abs(out.edr_headroom - headroom) > .01f) {
        printf("AppleColor EDR: current %.2fx, potential %.2fx, limit %.2fx\n",
               limits.current, limits.potential, headroom);
    }
    out.edr_headroom = headroom;
    out.edr_next_check = now + 250;
}
#endif

// Create one video output's window, renderer, and CRT pass.
// GPU renderer when possible; classic fallback leaves crt_pass unused.
bool video_system_t::init_output(video_output_t &out, const char *title, int nom_w, int nom_h, float aspect, bool is_primary) {
    out.window_width = nom_w;
    out.window_height = nom_h;
    out.aspect_ratio = aspect;
    out.primary = is_primary;
    out.double_scanlines = is_primary;

    const std::string decorated = gs2_window_title(title);
    out.window = SDL_CreateWindow(
        decorated.c_str(),
        nom_w,
        nom_h,
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY
    );

    if (!out.window) {
        fprintf(stderr, "Window could not be created! SDL_Error: %s\n", SDL_GetError());
        return false;
    }

    // Set minimum window size to half nominal dimensions.
    SDL_SetWindowMinimumSize(out.window, std::max(1, nom_w / 2), std::max(1, nom_h / 2));

    // Pin the window's aspect ratio to the monitor aspect.
    // Not on the web: the "window" is the <canvas>, whose size the page stylesheet
    // owns, and SDL enforces this by writing the canvas CSS size itself.
#if !defined(__EMSCRIPTEN__)
    if (aspect > 0.0f) {
        SDL_SetWindowAspectRatio(out.window, aspect, aspect);
    }
#endif

    // Prefer the SDL GPU-backed renderer so we can attach custom fragment
    // shaders (CRT post-processing). macOS uses Metal/MSL; Windows uses
    // D3D12/DXIL; Linux uses Vulkan/SPIR-V. If none of those backends is
    // available, fall back to the classic renderer; gpu_device stays null
    // and CRT shader effects are disabled.
    // SDL 3.4 dropped the format-flags argument. The shader booleans are what
    // used to select a backend that can load our MSL / DXIL / SPIR-V blobs.
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, out.window);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN, true);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
#ifdef SDL_PLATFORM_MACOS
    if (is_primary && gs2_app_values.hdr) {
        SDL_SetNumberProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER,
                              SDL_COLORSPACE_SRGB_LINEAR);
        out.renderer = SDL_CreateRendererWithProperties(props);
        auto *device = out.renderer ? SDL_GetGPURendererDevice(out.renderer) : nullptr;
        // The renderer can survive a rejected swapchain change. Verify the
        // actual output before committing to a linear texture pipeline.
        if (device && SDL_GetGPUSwapchainTextureFormat(device, out.window) ==
                          SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT) {
            out.linear_output = true;
            out.edr_enabled = true;
            printf("AppleColor EDR: linear RGBA16F swapchain\n");
            update_edr(out);
        } else {
            printf("AppleColor EDR unavailable, retrying SDR (%s)\n", SDL_GetError());
            if (out.renderer) SDL_DestroyRenderer(out.renderer);
            out.renderer = nullptr;
            SDL_ClearProperty(props, SDL_PROP_RENDERER_CREATE_OUTPUT_COLORSPACE_NUMBER);
        }
    }
#endif
    if (!out.renderer) out.renderer = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    out.gpu_device = out.renderer ? SDL_GetGPURendererDevice(out.renderer) : nullptr;
    if (!out.renderer) {
        printf("GPU renderer unavailable (%s); falling back to classic renderer\n", SDL_GetError());
        out.gpu_device = nullptr;
    }
    if (!out.renderer) {
        out.renderer = SDL_CreateRenderer(out.window, NULL);
    }

    if (!out.renderer) {
        fprintf(stderr, "Error creating renderer: %s\n", SDL_GetError());
        if (!is_primary) {
            SDL_DestroyWindow(out.window);
            out.window = nullptr;
        }
        return false;
    }

    const char *rname = SDL_GetRendererName(out.renderer);
    printf("Renderer (%s): %s (GPU device: %s)\n",
        is_primary ? "primary" : "secondary", rname, out.gpu_device ? "yes" : "no");

    init_crt_shader(out);
    init_voc_shader(out);

    // Start the window cleared to black.
    SDL_SetRenderDrawColor(out.renderer, 0, 0, 0, 255);
    SDL_RenderClear(out.renderer);
    SDL_RenderPresent(out.renderer);
    return true;
}

// Tear down one output. GPU fragment passes must die before the renderer/device
// they are bound to; scene_target likewise before the renderer that created it.
void video_system_t::destroy_output(video_output_t &out) {
    if (out.scene_target) {
        SDL_DestroyTexture(out.scene_target);
        out.scene_target = nullptr;
        out.scene_target_w = 0;
        out.scene_target_h = 0;
    }
    out.last_texture = nullptr;
    out.exclusives.clear();
    out.bases.clear();
    out.overlays.clear();
    if (out.upload_texture) {
        SDL_DestroyTexture(out.upload_texture);
        out.upload_texture = nullptr;
        out.upload_w = 0;
        out.upload_h = 0;
    }
    if (out.chroma_keyed) {
        SDL_DestroyTexture(out.chroma_keyed);
        out.chroma_keyed = nullptr;
        out.chroma_keyed_w = 0;
        out.chroma_keyed_h = 0;
    }
    out.voc_pass.destroy(out.gpu_device);
    out.applecolor_pass.destroy(out.gpu_device);
    out.crt_pass.destroy(out.gpu_device);
    if (out.renderer) {
        SDL_DestroyRenderer(out.renderer);
        out.renderer = nullptr;
        out.gpu_device = nullptr;
    }
    if (out.window) {
        SDL_DestroyWindow(out.window);
        out.window = nullptr;
    }
}

// Copy outputs[0] into the legacy window/renderer/target/crt_pass members.
// crt_pass is a shallow copy of GPU pointers; only destroy_output() frees them.
void video_system_t::sync_primary_aliases() {
    if (outputs.empty() || !outputs[0]) {
        window = nullptr;
        renderer = nullptr;
        gpu_device = nullptr;
        scene_target = nullptr;
        scene_target_w = 0;
        scene_target_h = 0;
        crt_pass = GpuFragmentPass{};
        return;
    }
    const video_output_t &primary = *outputs[0];
    window = primary.window;
    renderer = primary.renderer;
    gpu_device = primary.gpu_device;
    target = primary.target;
    aspect_ratio = primary.aspect_ratio;
    window_width = primary.window_width;
    window_height = primary.window_height;
    scene_target = primary.scene_target;
    scene_target_w = primary.scene_target_w;
    scene_target_h = primary.scene_target_h;
    crt_pass = primary.crt_pass;
}

// Map an SDL window event onto the output that owns that window (primary or extra).
video_output_t *video_system_t::find_output_by_window_id(SDL_WindowID id) const {
    if (id == 0) {
        return nullptr;
    }
    for (const auto &out : outputs) {
        if (out && out->window && SDL_GetWindowID(out->window) == id) {
            return out.get();
        }
    }
    return nullptr;
}

// Focused video window, or primary if none (debugger is not a video output).
video_output_t *video_system_t::focused_video_output() const {
    for (const auto &out : outputs) {
        if (out && out->window && (SDL_GetWindowFlags(out->window) & SDL_WINDOW_INPUT_FOCUS) != 0) {
            return out.get();
        }
    }
    if (!outputs.empty()) {
        return outputs[0].get();
    }
    return nullptr;
}

// Register a secondary guest-video window (native only). Same 4:3 pin as primary.
// Caller owns lifetime (on_close / remove_output); videosystem presents it.
video_output_t *video_system_t::add_output(const char *title, int nom_w, int nom_h, std::function<void()> on_close) {
#if defined(__EMSCRIPTEN__)
    (void)title;
    (void)nom_w;
    (void)nom_h;
    (void)on_close;
    return nullptr;
#else
    if (nom_w <= 0 || nom_h <= 0 || outputs.empty() || !outputs[0]) {
        return nullptr;
    }
    auto out = std::make_unique<video_output_t>();
    // All retro monitor outputs use the same aspect pin as the primary window.
    const float out_aspect = aspect_ratio > 0.0f ? aspect_ratio : ((float)nom_w / (float)nom_h);
    if (!init_output(*out, title, nom_w, nom_h, out_aspect, false)) {
        return nullptr;
    }
    out->on_close = std::move(on_close);

    // Place beside the primary window, clamped to the display's usable bounds
    // so the title bar stays reachable and the two windows do not stack.
    if (window) {
        int px = 0, py = 0, pw = 0, ph = 0;
        SDL_GetWindowPosition(window, &px, &py);
        SDL_GetWindowSize(window, &pw, &ph);
        SDL_Rect bounds{};
        SDL_DisplayID disp = SDL_GetDisplayForWindow(window);
        if (disp != 0 && SDL_GetDisplayUsableBounds(disp, &bounds)) {
            int x = std::max(bounds.x, std::min(px + pw, bounds.x + bounds.w - nom_w));
            int y = std::max(bounds.y, std::min(py, bounds.y + bounds.h - nom_h));
            SDL_SetWindowPosition(out->window, x, y);
        } else {
            SDL_SetWindowPosition(out->window, px + pw, py);
        }
    }

    update_target_from_output(*out);

    if (mouse_captured) {
        SDL_SetWindowRelativeMouseMode(out->window, true);
        SDL_SetWindowMouseGrab(out->window, true);
        SDL_SetWindowKeyboardGrab(out->window, true);
    }

    video_output_t *raw = out.get();
    outputs.push_back(std::move(out));
    return raw;
#endif
}

// Unregister a secondary output. Primary cannot be removed this way.
void video_system_t::remove_output(video_output_t *output) {
    if (!output || output->primary) {
        return;
    }
    for (size_t i = 1; i < outputs.size(); ++i) {
        if (outputs[i].get() == output) {
            destroy_output(*outputs[i]);
            outputs.erase(outputs.begin() + static_cast<ptrdiff_t>(i));
            return;
        }
    }
}

// True if the primary or any extra video window has input focus.
// Used for busy-wait vs sleep and pause-when-minimized (debugger is separate).
bool video_system_t::any_video_output_focused() const {
    for (const auto &out : outputs) {
        if (out && out->window && (SDL_GetWindowFlags(out->window) & SDL_WINDOW_INPUT_FOCUS) != 0) {
            return true;
        }
    }
    return false;
}

// Boot SDL video, create output 0 (the Apple window), and wire resize/close/
// display hotkeys. NTSC/GS-composite GPU stay primary-only.
video_system_t::video_system_t(computer_t *computer) {

    // SDL disables the screensaver on video init unless this is set. GSSquared
    // takes the display-sleep assertion itself, and only while a machine is
    // running and a window has focus (update_display_sleep in gs2.cpp).
    SDL_SetHint(SDL_HINT_VIDEO_ALLOW_SCREENSAVER, "1");

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "Error initializing SDL: %s\n", SDL_GetError());
    }

    clip = new ClipboardImage();
    screenshot_writer = new ScreenshotWriter();

    display_color_engine = DM_ENGINE_NTSC;
    display_mono_color = DM_MONO_GREEN;
    display_pixel_mode = SystemSettings::instance().scaling_sharp() ? DM_PIXEL_SQUARE : DM_PIXEL_FUZZ;
    mono_persistence_enabled = SystemSettings::instance().mono_persistence();

    display_fullscreen_mode = DISPLAY_WINDOWED_MODE;
    event_queue = computer->event_queue;

    // TODO: calculate an initial window size that will get us an integral scale starting out.
    const int nom_w = (BASE_WIDTH + border_width*2) * SCALE_X;
    const int nom_h = (BASE_HEIGHT + border_height*2) * SCALE_Y;
    const float nom_aspect = (float)nom_w / (float)nom_h;

    auto primary = std::make_unique<video_output_t>();
    init_output(*primary, "GSSquared - Apple ][ Emulator", nom_w, nom_h, nom_aspect, true);
    outputs.push_back(std::move(primary));
    sync_primary_aliases();

    init_ntsc_gpu();
    init_gscomposite_gpu();
    init_gsrgb_gpu();

    SDL_RaiseWindow(window);

    computer->dispatch->registerHandler(SDL_EVENT_WINDOW_RESIZED, [this](const SDL_Event &event) {
        if (!find_output_by_window_id(event.window.windowID)) {
            return false;
        }
        window_resize(event);
        return true;
    });
    computer->dispatch->registerHandler(SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED, [this](const SDL_Event &event) {
        if (!find_output_by_window_id(event.window.windowID)) {
            return false;
        }
        window_resize(event);
        return true;
    });

    // Closing a secondary video window notifies its owner and removes the
    // output without quitting the emulator. SDL_AppEvent routes primary
    // closes through the normal quit flow before dispatch.
    computer->sys_event->registerHandler(SDL_EVENT_WINDOW_CLOSE_REQUESTED, [this](const SDL_Event &event) {
        video_output_t *out = find_output_by_window_id(event.window.windowID);
        if (out && !out->primary) {
            auto cb = out->on_close;
            if (cb) {
                cb();
            }
            remove_output(out);
            return true;
        }
        return false;
    });

#if defined(__EMSCRIPTEN__)
    // SDL CreateWindow probes CSS by setting the canvas to 1×1; that can
    // snapshot a pre-layout size. A real window resize re-reads CSS and is
    // the path that already looks correct — run it once now.
    MAIN_THREAD_EM_ASM({
        window.dispatchEvent(new Event('resize'));
    });
#endif

    {
        int point_w = 0, point_h = 0;
        int pixel_w = 0, pixel_h = 0;
        SDL_GetWindowSize(window, &point_w, &point_h);
        SDL_GetWindowSizeInPixels(window, &pixel_w, &pixel_h);
        float display_scale = SDL_GetWindowDisplayScale(window);
        float pixel_density = SDL_GetWindowPixelDensity(window);
        printf("Display: %dx%d points, %dx%d pixels, display_scale=%.3f, pixel_density=%.3f\n",
            point_w, point_h, pixel_w, pixel_h, display_scale, pixel_density);
    }

    update_target_from_output();

    computer->sys_event->registerHandler(SDL_EVENT_KEY_UP, [this, computer](const SDL_Event &event) {
        int key = event.key.key;
        if (key == SDLK_F3) {
            toggle_fullscreen();
            return true;
        }
        if (key == SDLK_F1) { // release or capture mouse
            display_capture_mouse_message(!mouse_captured);
            return true;
        }
        if (key == SDLK_F5) {
            flip_display_scale_mode();
            return true;
        }
        if (key == SDLK_F2) {
            toggle_display_engine();
            return true;
        }
        if (key == SDLK_F7) {
#ifdef SDL_PLATFORM_MACOS
            if ((event.key.mod & SDL_KMOD_ALT) && !outputs.empty() && gs2_app_values.hdr) {
                auto &out = *outputs.front();
                if (!out.linear_output || !out.apple_raster || !out.applecolor_pass.ok() ||
                    display_color_engine != DM_ENGINE_RGB || !prefer_applecolor || !crt_shader_enabled) {
                    event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "EDR requires AppleColor RGB and HDR output"));
                    return true;
                }
                update_edr(out);
                out.edr_enabled = !out.edr_enabled;
                static char message[96]; // Event stores the pointer until dispatch
                snprintf(message, sizeof(message), "AppleColor %s (%.2fx available)",
                         out.edr_enabled ? "EDR" : "SDR", out.edr_headroom);
                event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, message));
                return true;
            }
#endif
            if ((event.key.mod & SDL_KMOD_SHIFT) && !outputs.empty() &&
                outputs.front()->apple_raster && outputs.front()->applecolor_pass.ok() &&
                display_color_engine == DM_ENGINE_RGB) {
                prefer_applecolor = !prefer_applecolor;
                set_crt_shader_enabled(true);
                event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0,
                    prefer_applecolor ? "AppleColor RGB" : "Generic CRT"));
            } else {
                toggle_crt_shader();
            }
            return true;
        }
        if (key == SDLK_PRINTSCREEN) {
            if (event.key.mod & SDL_KMOD_SHIFT) {
                save_screenshot();
            } else {
                copy_screen();
            }
        }
        return false;
    });
    computer->sys_event->registerHandler(SDL_EVENT_KEY_DOWN, [this, computer](const SDL_Event &event) {
        int key = event.key.key;
        switch (key) {
            case SDLK_F3:
            case SDLK_F1:
            case SDLK_F5:
            case SDLK_F2:
            case SDLK_F6:
            case SDLK_F7:
                return true; // eat the keydown
            case SDLK_PRINTSCREEN:
                if (event.key.mod & SDL_KMOD_SHIFT) {
                    save_screenshot();
                } else {
                    copy_screen();
                }
                return true;
            default:
                return false;
        }
    });
    computer->sys_event->registerHandler(SDL_EVENT_MOUSE_BUTTON_DOWN, [this](const SDL_Event &event) {
        if (event.button.button == SDL_BUTTON_MIDDLE) {
            display_capture_mouse_message(!mouse_captured);
        }
        return false;
    });
}

// Extras first, then primary-only GPU decoders, then output 0 (its CRT pass).
video_system_t::~video_system_t() {
    card_output = nullptr;
    card_exclusive_output = nullptr;
    composing = nullptr;
    if (screenshot_writer) {
        delete screenshot_writer;
        screenshot_writer = nullptr;
    }
    // Destroy secondary outputs first, then primary GPU resources and primary output.
    for (size_t i = outputs.size(); i > 1; --i) {
        if (outputs[i - 1]) {
            destroy_output(*outputs[i - 1]);
        }
    }
    if (outputs.size() > 1) {
        outputs.resize(1);
    }
    if (ntsc_gpu) {
        ntsc_gpu->shutdown(gpu_device);
        delete ntsc_gpu;
        ntsc_gpu = nullptr;
    }
    if (gscomposite_gpu) {
        gscomposite_gpu->shutdown(gpu_device);
        delete gscomposite_gpu;
        gscomposite_gpu = nullptr;
    }
    if (gsrgb_gpu) {
        gsrgb_gpu->shutdown(gpu_device);
        delete gsrgb_gpu;
        gsrgb_gpu = nullptr;
    }
    if (!outputs.empty() && outputs[0]) {
        destroy_output(*outputs[0]);
    }
    outputs.clear();
    sync_primary_aliases();
    if (clip) delete clip;
    SDL_Quit();
}

// Fragment-shader uniform block for the CRT effect (matches the shader's
// cbuffer: float2 resolution). Padded to 16 bytes for D3D12 cbuffer alignment.
struct crt_uniforms_t {
    float texture_width;
    float texture_height;
    float linear_output; // macOS generic CRT pass
    float pad1;
};

// Matches voc.frag.hlsl cbuffer Voc (32 bytes, D3D12 cbuffer alignment).
struct voc_chroma_uniforms_t {
    float key_r;
    float key_g;
    float key_b;
    float slop;
    float key_alpha;
    float nonkey_alpha;
    float key_on;
    float pad;
};
static_assert(sizeof(voc_chroma_uniforms_t) == 32, "must match cbuffer Voc");

static float voc_dissolve_alpha(uint8_t d) {
    return static_cast<float>((7 - d) * 255 / 7) / 255.0f;
}

// Bind a CRT fragment pass to this output's renderer/device. Not shareable
// across CreateGPURenderer instances. No-op on classic (non-GPU) renderers.
bool video_system_t::init_crt_shader(video_output_t &out) {
    if (!out.gpu_device) {
        return false; // classic renderer: no shader support.
    }

    if (!out.crt_pass.create(out.renderer, out.gpu_device, "crt", 1, 1)) {
        return false;
    }
    if (out.primary) {
        const bool ready = out.applecolor_pass.create_video(out.renderer, out.gpu_device, "applecolor");
        printf("AppleColor RGB shader: %s\n", ready ? "initialized" : "unavailable, using generic CRT");
    }
    printf("CRT shader: initialized (%s)\n", out.primary ? "primary" : "secondary");
    return true;
}

bool video_system_t::init_voc_shader(video_output_t &out) {
    if (!out.gpu_device) {
        return false;
    }
    if (!out.voc_pass.create_video(out.renderer, out.gpu_device, "voc")) {
        return false;
    }
    printf("VOC overlay shader: initialized (%s)\n", out.primary ? "primary" : "secondary");
    return true;
}

// Primary-only GPU NTSC decoder. --ntsc-cpu or a missing shader falls back to CPU.
bool video_system_t::init_ntsc_gpu() {
    if (!gpu_device) {
        return false;
    }
    if (gs2_app_values.ntsc_cpu) {
        printf("NTSC shader: disabled by --ntsc-cpu; using CPU decoder\n");
        return false;
    }
    NtscGpu *gpu = new NtscGpu();
    if (!gpu->init(renderer, gpu_device)) {
        printf("NTSC shader: unavailable on this backend; using CPU decoder\n");
        gpu->shutdown(gpu_device);
        delete gpu;
        return false;
    }
    ntsc_gpu = gpu;
    printf("NTSC shader: initialized\n");
    return true;
}

// Primary-only IIgs RGB-to-composite GPU path. Same availability rules as NTSC GPU.
bool video_system_t::init_gscomposite_gpu() {
    if (!gpu_device || gs2_app_values.ntsc_cpu) {
        return false;
    }
    GsCompositeGpu *gpu = new GsCompositeGpu();
    if (!gpu->init(renderer, gpu_device)) {
        printf("GS Composite shader: unavailable on this backend; using CPU composite\n");
        gpu->shutdown(gpu_device);
        delete gpu;
        return false;
    }
    gscomposite_gpu = gpu;
    printf("GS Composite shader: initialized\n");
    return true;
}

bool video_system_t::init_gsrgb_gpu() {
    if (!gpu_device) return false;
    auto gpu = std::make_unique<GsRgbGpu>();
    if (!gpu->init(renderer, gpu_device)) {
        printf("GS RGB shader: unavailable on this backend; using CPU PLL\n");
        gpu->shutdown(gpu_device);
        return false;
    }
    gsrgb_gpu = gpu.release();
    printf("GS RGB shader: initialized\n");
    return true;
}

// Swap the primary window. Polls the screenshot worker on this thread.
void video_system_t::present() {
    // Drain screenshot worker status on the main thread (SPSC ring → EventQueue).
    if (screenshot_writer) {
        screenshot_writer->poll(event_queue);
    }
    SDL_RenderPresent(renderer);
}

// Convert the primary letterbox `target` from backbuffer pixels to window points
// so OSD/menu can sit on the picture rather than in the black bars.
SDL_FRect video_system_t::target_rect_in_window_points() const {
    int points_w = 0, points_h = 0;
    int pixel_w = 0, pixel_h = 0;
    SDL_GetWindowSize(window, &points_w, &points_h);
    SDL_GetCurrentRenderOutputSize(renderer, &pixel_w, &pixel_h);
    if (pixel_w <= 0 || pixel_h <= 0 || target.w <= 0.0f || target.h <= 0.0f) {
        return { 0.0f, 0.0f, (float)points_w, (float)points_h };
    }
    const float sx = (float)points_w / (float)pixel_w;
    const float sy = (float)points_h / (float)pixel_h;
    return { target.x * sx, target.y * sy, target.w * sx, target.h * sy };
}

// Set the primary window title (debug builds append " [Debug]").
void video_system_t::set_window_title(const char *title) {
    const std::string decorated = gs2_window_title(title);
    SDL_SetWindowTitle(window, decorated.c_str());
}

// Blit a guest texture into this output's letterbox. Records last_srcrect /
// double_scanlines on that output so CRT uniforms and capture match the source.
void video_system_t::render_frame(video_output_t &out, SDL_Texture *texture, SDL_FRect *srcrect, SDL_FRect *dstadj,
        bool respect_mode, const SDL_FRect *content_inset_src, bool double_scanlines) {

    SDL_FRect adj_target;
    if (dstadj) {
        float scale_x = out.target.w / srcrect->w; // recalc the scale
        float scale_y = out.target.h / srcrect->h; // recalc the scale

        float xadj = dstadj->w * scale_x;
        float yadj = dstadj->h * scale_y;
        adj_target.x = out.target.x + xadj;
        adj_target.y = out.target.y + yadj;
        adj_target.w = out.target.w - xadj*2;
        adj_target.h = out.target.h - yadj*2;
    } else {
        adj_target = out.target;
    }

    if (content_inset_src && srcrect->w > 0.0f && srcrect->h > 0.0f) {
        const float scale_x = adj_target.w / srcrect->w;
        const float scale_y = adj_target.h / srcrect->h;
        out.content.x = adj_target.x + content_inset_src->x * scale_x;
        out.content.y = adj_target.y + content_inset_src->y * scale_y;
        out.content.w = content_inset_src->w * scale_x;
        out.content.h = content_inset_src->h * scale_y;
    } else {
        out.content = adj_target;
    }
    if (out.primary) {
        content = out.content;
    }

    if (!out.primary) {
        texture = adopt_texture(out, texture);
        if (!texture) {
            return;
        }
    }

    if (respect_mode) {
        if (display_pixel_mode == DM_PIXEL_FUZZ) {
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        } else {
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_PIXELART); // SDL_SCALEMODE_NEAREST
        }
    }

    if (blending_overlay && overlay_chroma_blit(out, texture, srcrect, adj_target, respect_mode)) {
        out.last_dstrect = adj_target;
        out.double_scanlines = double_scanlines;
        return;
    }

    SDL_RenderTexture(out.renderer, texture, srcrect, &adj_target);
    out.last_texture = texture;
    out.last_srcrect = *srcrect;
    out.last_dstrect = adj_target;
    out.double_scanlines = double_scanlines;
}

// Blit onto the output currently being composed (output 0 unless a producer is
// running on an extra). Mega II always lives on output 0.
void video_system_t::render_frame(SDL_Texture *texture, SDL_FRect *srcrect, SDL_FRect *dstadj, bool respect_mode,
        const SDL_FRect *content_inset_src) {
    video_output_t *out = active_compose_output();
    if (out) {
        render_frame(*out, texture, srcrect, dstadj, respect_mode, content_inset_src, true);
        out->apple_raster = true;
    }
}

void video_system_t::set_overlay_chroma_key(bool key_on, uint8_t r4, uint8_t g4, uint8_t b4,
        uint8_t key_dissolve, uint8_t nonkey_dissolve) {
    chroma_key_on = key_on;
    chroma_r4 = static_cast<uint8_t>(r4 & 0x0F);
    chroma_g4 = static_cast<uint8_t>(g4 & 0x0F);
    chroma_b4 = static_cast<uint8_t>(b4 & 0x0F);
    chroma_key_dissolve = static_cast<uint8_t>(key_dissolve > 7 ? 7 : key_dissolve);
    chroma_nonkey_dissolve = static_cast<uint8_t>(nonkey_dissolve > 7 ? 7 : nonkey_dissolve);
}

bool video_system_t::overlay_chroma_blit(video_output_t &out, SDL_Texture *texture, SDL_FRect *srcrect,
        const SDL_FRect &adj_target, bool respect_mode) {
    const uint8_t key_d = chroma_key_on ? chroma_key_dissolve : chroma_nonkey_dissolve;
    const uint8_t nonkey_d = chroma_nonkey_dissolve;
    if (!chroma_key_on && nonkey_d == 0) {
        return false; // opaque Apple
    }
    if (!chroma_key_on && nonkey_d == 7) {
        return true; // 100% video: skip Apple blit
    }
    if (chroma_key_on && key_d == 0 && nonkey_d == 0) {
        return false;
    }
    if (!out.voc_pass.ok() || !texture || !srcrect || !out.renderer) {
        return false;
    }

    const int w = static_cast<int>(srcrect->w);
    const int h = static_cast<int>(srcrect->h);
    if (w <= 0 || h <= 0) {
        return false;
    }

    if (!out.chroma_keyed || out.chroma_keyed_w != w || out.chroma_keyed_h != h) {
        if (out.chroma_keyed) {
            if (out.last_texture == out.chroma_keyed) {
                out.last_texture = nullptr;
            }
            SDL_DestroyTexture(out.chroma_keyed);
            out.chroma_keyed = nullptr;
        }
        out.chroma_keyed = SDL_CreateTexture(out.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, w, h);
        if (!out.chroma_keyed) {
            return false;
        }
        out.chroma_keyed_w = w;
        out.chroma_keyed_h = h;
    }

    voc_chroma_uniforms_t uniforms = {};
    uniforms.key_r = static_cast<float>(chroma_r4 * 17) / 255.0f;
    uniforms.key_g = static_cast<float>(chroma_g4 * 17) / 255.0f;
    uniforms.key_b = static_cast<float>(chroma_b4 * 17) / 255.0f;
    uniforms.slop = 20.0f / 255.0f;
    uniforms.key_alpha = voc_dissolve_alpha(key_d);
    uniforms.nonkey_alpha = voc_dissolve_alpha(nonkey_d);
    uniforms.key_on = chroma_key_on ? 1.0f : 0.0f;
    SDL_SetGPURenderStateFragmentUniforms(out.voc_pass.state, 0, &uniforms, sizeof(uniforms));

    SDL_BlendMode saved_blend = SDL_BLENDMODE_NONE;
    SDL_ScaleMode saved_scale = SDL_SCALEMODE_NEAREST;
    SDL_GetTextureBlendMode(texture, &saved_blend);
    SDL_GetTextureScaleMode(texture, &saved_scale);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST);

    SDL_Texture *prev_target = SDL_GetRenderTarget(out.renderer);
    SDL_SetRenderTarget(out.renderer, out.chroma_keyed);
    SDL_SetGPURenderState(out.renderer, out.voc_pass.state);
    SDL_RenderTexture(out.renderer, texture, srcrect, nullptr);
    SDL_SetGPURenderState(out.renderer, nullptr);
    SDL_SetRenderTarget(out.renderer, prev_target);

    SDL_SetTextureBlendMode(texture, saved_blend);
    SDL_SetTextureScaleMode(texture, saved_scale);

    SDL_SetTextureBlendMode(out.chroma_keyed, SDL_BLENDMODE_BLEND);
    if (respect_mode && display_pixel_mode == DM_PIXEL_FUZZ) {
        SDL_SetTextureScaleMode(out.chroma_keyed, SDL_SCALEMODE_LINEAR);
    } else {
        SDL_SetTextureScaleMode(out.chroma_keyed, SDL_SCALEMODE_PIXELART);
    }
    SDL_FRect src = { 0.0f, 0.0f, (float)w, (float)h };
    SDL_RenderTexture(out.renderer, out.chroma_keyed, &src, &adj_target);

    out.last_texture = out.chroma_keyed;
    out.last_srcrect = src;
    return true;
}

// Blit a 1:1 framebuffer (VGA/text) into the Apple content hole, filling the bezel.
// Source is not double-scanned; CRT Y scale on output 0 is 1.
void video_system_t::render_frame_vga(SDL_Texture *texture, SDL_FRect *srcrect,
        uint8_t border_r, uint8_t border_g, uint8_t border_b, bool respect_mode) {
    const float canvas_w = (float)(BASE_WIDTH + border_width * 2);
    const float canvas_h = (float)(BASE_HEIGHT + border_height * 2);
    const float scale_x = (canvas_w > 0.0f) ? (target.w / canvas_w) : 1.0f;
    const float scale_y = (canvas_h > 0.0f) ? (target.h / canvas_h) : 1.0f;
    SDL_FRect dest = {
        target.x + (float)border_width * scale_x,
        target.y + (float)border_height * scale_y,
        (float)BASE_WIDTH * scale_x,
        (float)BASE_HEIGHT * scale_y
    };

    Uint8 orr = 0, og = 0, ob = 0, oa = 255;
    SDL_GetRenderDrawColor(renderer, &orr, &og, &ob, &oa);
    SDL_SetRenderDrawColor(renderer, border_r, border_g, border_b, 255);
    SDL_RenderFillRect(renderer, &target);
    SDL_SetRenderDrawColor(renderer, orr, og, ob, oa);

    if (respect_mode) {
        if (display_pixel_mode == DM_PIXEL_FUZZ) {
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_LINEAR);
        } else {
            SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_PIXELART);
        }
    }

    SDL_RenderTexture(renderer, texture, srcrect, &dest);
    content = dest;
    if (!outputs.empty() && outputs[0]) {
        outputs[0]->content = content;
        outputs[0]->last_texture = texture;
        outputs[0]->last_srcrect = *srcrect;
        outputs[0]->last_dstrect = dest;
        outputs[0]->double_scanlines = false;
    }
}

// Clear the primary renderer's current target (scene_target or swapchain).
void video_system_t::clear() {
    SDL_RenderClear(renderer);
}

// Raise the primary Apple window.
void video_system_t::raise() {
    SDL_RaiseWindow(window);
}

// Raise an arbitrary SDL window (debugger, extras).
void video_system_t::raise(SDL_Window *windowp) {
    SDL_RaiseWindow(windowp);
}

// Hide/show an SDL window we own (primary, extra, or debugger helper).
void video_system_t::hide(SDL_Window *window) {
    SDL_HideWindow(window);
}

void video_system_t::show(SDL_Window *window) {
    SDL_ShowWindow(window);
}

// Letterbox this output's `target` into (new_w × new_h) while keeping its stored
// monitor aspect. Pixel size comes from the renderer, not window points.
void video_system_t::calculate_target_rect(video_output_t &out, int new_w, int new_h) {
    if (new_w <= 0 || new_h <= 0 || out.aspect_ratio <= 0.0f) {
        return;
    }
    float new_aspect = (float)new_w / new_h;
    constexpr float aspect_epsilon = 0.001f;
    if (std::fabs(new_aspect - out.aspect_ratio) <= aspect_epsilon) {
        printf("aspect match ");   
        // how accurate will a float be here?
        out.target.w = new_w;
        out.target.h = new_h;
        out.target.x = 0.0f;
        out.target.y = 0.0f;
    } else if (new_aspect > out.aspect_ratio) { 
        printf("aspect wide ");
        // wider than our aspect ratio.
        out.target.h = new_h;
        out.target.w = (float) new_h * out.aspect_ratio;        
        out.target.y = 0.0f;
        out.target.x = ((float)new_w - out.target.w) / 2.0f;
    } else {
        // narrower than our aspect ratio.
        printf("aspect tall ");
        out.target.w = new_w;
        out.target.h = (float) new_w / out.aspect_ratio;
        out.target.x = 0.0f;
        out.target.y = ((float)new_h - out.target.h) / 2.0f;
    }
    printf("calculate_target_rect: (%f, %f) [%f x %f] @ %f\n",
        out.target.x, out.target.y, out.target.w, out.target.h, (float)out.target.w/out.target.h);
    if (out.primary) {
        target = out.target;
    }
}

// Primary-only wrapper around calculate_target_rect(outputs[0], ...).
void video_system_t::calculate_target_rect(int new_w, int new_h) {
    if (!outputs.empty() && outputs[0]) {
        calculate_target_rect(*outputs[0], new_w, new_h);
    }
}

// Recompute letterbox + scene_target from this output's current pixel size.
// Extra outputs default to 1:1 source geometry until a producer writes last_srcrect.
void video_system_t::update_target_from_output(video_output_t &out) {
    if (!out.renderer) {
        return;
    }
    int pixel_w = 0, pixel_h = 0;
    SDL_GetCurrentRenderOutputSize(out.renderer, &pixel_w, &pixel_h);
    calculate_target_rect(out, pixel_w, pixel_h);
    if (!out.primary && out.last_srcrect.w <= 0.0f) {
        out.last_srcrect = { 0.0f, 0.0f, out.target.w, out.target.h };
        out.last_dstrect = out.target;
    }
    ensure_scene_target(out, pixel_w, pixel_h);
    if (out.primary) {
        sync_primary_aliases();
    }
}

// Primary-only wrapper around update_target_from_output(*outputs[0]).
void video_system_t::update_target_from_output() {
    if (!outputs.empty() && outputs[0]) {
        update_target_from_output(*outputs[0]);
    }
}

// Offscreen compose target for Shadow Mask on this output. Sized to the
// renderer's pixel output; skipped when that output has no CRT pass.
void video_system_t::ensure_scene_target(video_output_t &out, int w, int h) {
    if (!out.crt_pass.ok() || !out.renderer) {
        return; // shader unavailable: scene_target is never used.
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    if (out.scene_target && out.scene_target_w == w && out.scene_target_h == h) {
        return; // already the right size.
    }
    if (out.scene_target) {
        SDL_DestroyTexture(out.scene_target);
        out.scene_target = nullptr;
    }
    out.scene_target = SDL_CreateTexture(out.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!out.scene_target) {
        printf("CRT shader: failed to create scene_target %dx%d: %s\n", w, h, SDL_GetError());
        out.scene_target_w = out.scene_target_h = 0;
        if (out.primary) {
            sync_primary_aliases();
        }
        return;
    }
    SDL_SetTextureBlendMode(out.scene_target, SDL_BLENDMODE_NONE);
    out.scene_target_w = w;
    out.scene_target_h = h;
    if (out.primary) {
        sync_primary_aliases();
    }
}

// Primary-only wrapper around ensure_scene_target(*outputs[0], ...).
void video_system_t::ensure_scene_target(int w, int h) {
    if (!outputs.empty() && outputs[0]) {
        ensure_scene_target(*outputs[0], w, h);
    }
}

// Resize/pixel-size event for whichever output owns the window ID.
void video_system_t::window_resize(const SDL_Event &event) {
    video_output_t *out = find_output_by_window_id(event.window.windowID);
    if (!out) {
        return;
    }
    // Each video output renders in real output pixels, so size its target from
    // its renderer's pixel output rather than the event's point dimensions.
    update_target_from_output(*out);
}

// Primary windowed vs borderless-desktop-fullscreen state (F3).
display_fullscreen_mode_t video_system_t::get_window_fullscreen() {
    return display_fullscreen_mode;
}

// Borderless desktop fullscreen on the primary; restores the 4:3 pin on exit.
void video_system_t::set_window_fullscreen(display_fullscreen_mode_t mode) {
    if (mode == DISPLAY_FULLSCREEN_MODE) {
        // Borderless "fullscreen desktop": a NULL fullscreen mode tells SDL not to
        // change the display's video mode, so the window simply covers the desktop
        // at its current resolution. This avoids the slow monitor re-sync / macOS
        // Space transition that an exclusive mode switch incurs.
        SDL_SetWindowAspectRatio(window, 0.0f, 0.0f);
        SDL_SetWindowFullscreenMode(window, NULL);
        SDL_SetWindowBordered(window, false);
        SDL_SetWindowFullscreen(window, true);
    } else {
        // Reapply window size and aspect ratio constraints in reverse order from above.
        SDL_SetWindowFullscreen(window, false);
        SDL_SetWindowBordered(window, true);
        sync_window();
        SDL_SetWindowAspectRatio(window, aspect_ratio, aspect_ratio);
    } 
}

// Block until the primary window's last size/fullscreen change is applied.
void video_system_t::sync_window() {
    SDL_SyncWindow(window);
}

// F3: cycle windowed / fullscreen on the primary Apple window.
void video_system_t::toggle_fullscreen() {
    display_fullscreen_mode = (display_fullscreen_mode_t)((display_fullscreen_mode + 1) % NUM_FULLSCREEN_MODES);
    set_window_fullscreen(display_fullscreen_mode);
}

// Relative mouse + grab on every video output, not only the primary.
bool video_system_t::display_capture_mouse(bool capture) {
    printf("display_capture_mouse: %d\n", capture);
    mouse_captured = capture;
    for (const auto &out : outputs) {
        if (!out || !out->window) continue;
        if (!SDL_SetWindowRelativeMouseMode(out->window, capture)) {
            printf("SDL_SetWindowRelativeMouseMode failed: %s\n", SDL_GetError());
        }
        if (!SDL_SetWindowMouseGrab(out->window, capture)) {
            printf("SDL_SetWindowMouseGrab failed: %s\n", SDL_GetError());
        }
        if (!SDL_SetWindowKeyboardGrab(out->window, capture)) {
            printf("SDL_SetWindowKeyboardGrab failed: %s\n", SDL_GetError());
        }
    }
    return capture;
}

// Capture/release plus a one-shot "press F1 to release" OSD hint.
bool video_system_t::display_capture_mouse_message(bool capture) {
    bool oldstate = mouse_captured;
    bool result = display_capture_mouse(capture);
    if (!oldstate) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Mouse Captured, release with F1"));
    }
    return true;
}

// Stash current capture so a modal/OSD can force the host cursor, then restore.
void video_system_t::push_mouse_capture(bool capture) {
    old_mouse_captured = mouse_captured;
    display_capture_mouse(capture);
}

// Restore capture saved by push_mouse_capture().
void video_system_t::pop_mouse_capture() {
    display_capture_mouse(old_mouse_captured);
}

// OSD toast for the current color engine (NTSC / RGB / mono / GS composite).
void video_system_t::send_engine_message() {
    static char buffer[256];
    const char *display_color_engine_names[] = {
        "NTSC",
        "RGB",
        "Monochrome",
        "GS Composite"
    };

    snprintf(buffer, sizeof(buffer), "Display Engine Set to %s", display_color_engine_names[display_color_engine]);
    event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, buffer));
}

// Cycle F2 engines; skip GS Composite on machines that are not IIgs.
void video_system_t::toggle_display_engine() {
    display_color_engine = (display_color_engine_t)((display_color_engine + 1) % DM_NUM_COLOR_ENGINES);
    if (display_color_engine == DM_ENGINE_GSCOMPOSITE && !gscomposite_allowed) {
        display_color_engine = (display_color_engine_t)((display_color_engine + 1) % DM_NUM_COLOR_ENGINES);
    }
    send_engine_message();
}

// Menu/API setter for the color engine; same toast as F2.
void video_system_t::set_display_engine(display_color_engine_t mode) {
    display_color_engine = mode;
    send_engine_message();
}

// Phosphor tint for DM_ENGINE_MONO (white / green / amber).
void video_system_t::set_display_mono_color(display_mono_color_t mode) {
    display_mono_color = mode;
}

// F5: toggle fuzzy vs sharp pixel scaling.
void video_system_t::flip_display_scale_mode() {
    set_display_pixel_mode(display_pixel_mode == DM_PIXEL_FUZZ ? DM_PIXEL_SQUARE : DM_PIXEL_FUZZ);
}

// Sharp (nearest/pixel-art) vs fuzzy (linear) blit; persisted in SystemSettings.
void video_system_t::set_display_pixel_mode(display_pixel_mode_t mode) {
    display_pixel_mode = mode;
    SystemSettings::instance().set_scaling_sharp(mode == DM_PIXEL_SQUARE);
}

// GPU mono phosphor persistence on/off; persisted in SystemSettings.
void video_system_t::set_mono_persistence(bool enabled) {
    mono_persistence_enabled = enabled;
    SystemSettings::instance().set_mono_persistence(enabled);
}

// Global Shadow Mask toggle. Applies on the next frame() to every output that
// has a working CRT pass; extras without GPU present unmasked.
void video_system_t::set_crt_shader_enabled(bool enabled, bool show_message) {
    if (!crt_shader_available()) {
        if (show_message) {
            show_crt_shader_unavailable();
        }
        return;
    }
    crt_shader_enabled = enabled;
    if (show_message) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0,
            crt_shader_enabled ? "CRT Shader On" : "CRT Shader Off"));
    }
}

// OSD reason the Shadow Mask toggle did nothing (no GPU / no shader / no state).
void video_system_t::show_crt_shader_unavailable() {
    const char *message;
    if (!gpu_device) {
        message = "CRT Shader unavailable (GPU renderer could not be initialized)";
    } else if (crt_pass.status == GpuFragmentPass::NO_SHADER) {
        message = "CRT Shader unavailable (failed to load shader source)";
    } else {
        message = "CRT Shader unavailable (failed to create shader render state)";
    }
    event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, message));
}

// F7: flip Shadow Mask, or explain why it is unavailable.
void video_system_t::toggle_crt_shader() {
    if (!crt_shader_available()) {
        show_crt_shader_unavailable();
        return;
    }
    set_crt_shader_enabled(!crt_shader_enabled, true);
}

// GPU readback of this output's last guest blit (not Shadow Mask). Caller owns the surface.
SDL_Surface *video_system_t::capture_output_surface(video_output_t &out) {
    if (!out.last_texture || !out.renderer) {
        return nullptr;
    }
    const int w = static_cast<int>(out.last_srcrect.w);
    const int h = static_cast<int>(out.last_srcrect.h);
    if (w <= 0 || h <= 0) {
        return nullptr;
    }

    SDL_Texture *staging = SDL_CreateTexture(out.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!staging) {
        return nullptr;
    }
    SDL_SetTextureBlendMode(out.last_texture, SDL_BLENDMODE_NONE);
    SDL_Texture *previous = SDL_GetRenderTarget(out.renderer);
    SDL_Surface *surface = nullptr;
    if (SDL_SetRenderTarget(out.renderer, staging)) {
        if (SDL_RenderTexture(out.renderer, out.last_texture, &out.last_srcrect, nullptr)) {
            surface = SDL_RenderReadPixels(out.renderer, nullptr);
        }
        SDL_SetRenderTarget(out.renderer, previous);
    }
    SDL_DestroyTexture(staging);
    return surface;
}

// Debug captures always use the primary guest frame, independent of window focus.
bool video_system_t::primary_png(std::vector<uint8_t> &png) {
    if (outputs.empty() || !outputs.front()) return false;
    auto &out = *outputs.front();
    SDL_Surface *surface = capture_output_surface(out);
    if (!surface) return false;
    if (out.double_scanlines) {
        auto *scaled = SDL_ScaleSurface(surface, surface->w, surface->h * 2, SDL_SCALEMODE_NEAREST);
        SDL_DestroySurface(surface);
        if (!scaled) return false;
        surface = scaled;
    }
    SDL_IOStream *stream = SDL_IOFromDynamicMem();
    bool ok = stream && IMG_SavePNG_IO(surface, stream, false);
    SDL_DestroySurface(surface);
    if (ok) {
        const auto size = SDL_TellIO(stream);
        const auto *data = static_cast<const uint8_t *>(SDL_GetPointerProperty(
            SDL_GetIOProperties(stream), SDL_PROP_IOSTREAM_DYNAMIC_MEMORY_POINTER, nullptr));
        ok = data && size > 0;
        if (ok) png.assign(data, data + size);
    }
    if (stream) SDL_CloseIO(stream);
    return ok;
}

// Copy Screen: focused video output's last guest frame onto the clipboard.
void video_system_t::copy_screen() {
    video_output_t *out = focused_video_output();
    if (!out || !clip) {
        return;
    }
    SDL_Surface *surface = capture_output_surface(*out);
    if (!surface) {
        return;
    }
    clip->Clip(surface, out->double_scanlines);
    SDL_DestroySurface(surface);
}

// PNG via ScreenshotWriter on a worker; surface is submitted then freed here.
void video_system_t::save_screenshot() {
    if (!screenshot_writer) {
        return;
    }
    if (screenshot_writer->is_pending()) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Screenshot busy"));
        return;
    }
    video_output_t *out = focused_video_output();
    if (!out) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Screenshot capture failed"));
        return;
    }
    SDL_Surface *surface = capture_output_surface(*out);
    if (!surface) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Screenshot capture failed"));
        return;
    }
    const std::string path = Paths::make_screenshot_path();
    if (!screenshot_writer->try_submit(surface, path, out->double_scanlines)) {
        event_queue->addEvent(new Event(EVENT_SHOW_MESSAGE, 0, "Screenshot busy"));
    }
    SDL_DestroySurface(surface);
}

uint64_t video_system_t::add_layer(video_output_t &out, video_layer_mode mode, int z, FrameHandler handler) {
    const uint64_t id = next_layer_id++;
    video_output_t::layer_t layer{id, mode, std::move(handler)};
    switch (mode) {
        case video_layer_mode::exclusive:
            out.exclusives.insert({z, std::move(layer)});
            break;
        case video_layer_mode::base:
            out.bases.insert({z, std::move(layer)});
            break;
        case video_layer_mode::overlay:
            out.overlays.insert({z, std::move(layer)});
            break;
    }
    return id;
}

void video_system_t::remove_layer(video_output_t &out, uint64_t id) {
    auto erase_id = [id](auto &layers) {
        for (auto it = layers.begin(); it != layers.end(); ++it) {
            if (it->second.id == id) {
                layers.erase(it);
                return true;
            }
        }
        return false;
    };
    if (erase_id(out.exclusives) || erase_id(out.bases) || erase_id(out.overlays)) {
        return;
    }
}

uint64_t video_system_t::add_exclusive(video_output_t &out, int weight, FrameHandler handler) {
    return add_layer(out, video_layer_mode::exclusive, weight, std::move(handler));
}

void video_system_t::remove_exclusive(video_output_t &out, uint64_t id) {
    remove_layer(out, id);
}

void video_system_t::unbind_card_layers() {
    if (card_exclusive_output) {
        if (card_exclusive_id) {
            remove_layer(*card_exclusive_output, card_exclusive_id);
        }
        if (card_base_id) {
            remove_layer(*card_exclusive_output, card_base_id);
        }
        if (card_overlay_id) {
            remove_layer(*card_exclusive_output, card_overlay_id);
        }
    }
    card_exclusive_id = 0;
    card_base_id = 0;
    card_overlay_id = 0;
    card_exclusive_output = nullptr;
}

void video_system_t::bind_card_layers(video_output_t &out) {
    if (card_exclusive_output == &out && card_exclusive_id != 0) {
        return;
    }
    unbind_card_layers();
    if (!card_picture_handler) {
        return;
    }
    card_exclusive_id = add_layer(out, video_layer_mode::exclusive, card_picture_weight,
        [this](bool force_full_frame) {
            return card_picture_handler ? card_picture_handler(force_full_frame) : false;
        });
    if (card_base_handler) {
        card_base_id = add_layer(out, video_layer_mode::base, 0,
            [this](bool force_full_frame) {
                return card_base_handler ? card_base_handler(force_full_frame) : false;
            });
    }
    // Mega II overlay for VOC already lives on primary (display.cpp). Bind the
    // card overlay only on the extra window so Separate can key over camera.
    if (card_overlay_handler && !out.primary) {
        card_overlay_id = add_layer(out, video_layer_mode::overlay, 0,
            [this](bool force_full_frame) {
                return card_overlay_handler ? card_overlay_handler(force_full_frame) : false;
            });
    }
    card_exclusive_output = &out;
}

void video_system_t::register_card_picture(int weight, const char *window_title, FrameHandler handler,
        FrameHandler base, FrameHandler overlay) {
    unbind_card_layers();
    card_picture_handler = std::move(handler);
    card_base_handler = std::move(base);
    card_overlay_handler = std::move(overlay);
    card_picture_title = window_title && window_title[0] ? window_title : "GSSquared - Card Monitor";
    card_picture_weight = weight;
    sync_card_monitor_output();
}

void video_system_t::unregister_card_picture() {
    unbind_card_layers();
    card_picture_handler = {};
    card_base_handler = {};
    card_overlay_handler = {};
    sync_card_monitor_output();
}

video_output_t *video_system_t::active_compose_output() {
    if (composing) {
        return composing;
    }
    if (!outputs.empty()) {
        return outputs[0].get();
    }
    return nullptr;
}

void video_system_t::sync_card_monitor_output() {
    const bool want_separate = SystemSettings::instance().card_monitor_separate()
        && static_cast<bool>(card_picture_handler);
    if (want_separate) {
        if (!card_output) {
            const int nom_w = window_width > 0 ? window_width
                : (BASE_WIDTH + border_width * 2) * SCALE_X;
            const int nom_h = window_height > 0 ? window_height
                : (BASE_HEIGHT + border_height * 2) * SCALE_Y;
            card_output = add_output(card_picture_title.c_str(), nom_w, nom_h, [this]() {
                SystemSettings::instance().set_card_monitor_separate(false);
                card_output = nullptr;
                if (card_picture_handler && !outputs.empty() && outputs[0]) {
                    bind_card_layers(*outputs[0]);
                }
            });
        }
        if (card_output) {
            bind_card_layers(*card_output);
        } else if (!outputs.empty() && outputs[0]) {
            bind_card_layers(*outputs[0]);
        }
    } else {
        if (card_output) {
            card_output->on_close = {};
            video_output_t *out = card_output;
            card_output = nullptr;
            if (card_picture_handler && !outputs.empty() && outputs[0]) {
                bind_card_layers(*outputs[0]);
            } else {
                unbind_card_layers();
            }
            remove_output(out);
        } else if (card_picture_handler && !outputs.empty() && outputs[0]) {
            bind_card_layers(*outputs[0]);
        } else {
            unbind_card_layers();
        }
    }
}

SDL_Texture *video_system_t::adopt_texture(video_output_t &out, SDL_Texture *texture) {
    if (!texture || texture == out.upload_texture || texture == out.chroma_keyed
        || texture == out.scene_target) {
        return texture;
    }
    float tw = 0, th = 0;
    SDL_GetTextureSize(texture, &tw, &th);
    const int w = static_cast<int>(tw);
    const int h = static_cast<int>(th);
    if (!ensure_upload_texture(out, w, h)) {
        return nullptr;
    }

    bool copied = false;
    void *pixels = nullptr;
    int pitch = 0;
    if (SDL_LockTexture(texture, nullptr, &pixels, &pitch) && pixels) {
        copied = SDL_UpdateTexture(out.upload_texture, nullptr, pixels, pitch);
        SDL_UnlockTexture(texture);
    }
    if (!copied && !outputs.empty() && outputs[0] && outputs[0]->renderer) {
        SDL_Renderer *src_r = outputs[0]->renderer;
        SDL_Texture *prev = SDL_GetRenderTarget(src_r);
        SDL_SetRenderTarget(src_r, texture);
        SDL_Surface *surf = SDL_RenderReadPixels(src_r, nullptr);
        SDL_SetRenderTarget(src_r, prev);
        if (surf) {
            copied = SDL_UpdateTexture(out.upload_texture, nullptr, surf->pixels, surf->pitch);
            SDL_DestroySurface(surf);
        }
    }
    if (!copied) {
        fprintf(stderr, "Failed to import texture for extra output: %s\n", SDL_GetError());
        return nullptr;
    }

    Uint8 r = 255, g = 255, b = 255, a = 255;
    SDL_GetTextureColorMod(texture, &r, &g, &b);
    SDL_GetTextureAlphaMod(texture, &a);
    SDL_SetTextureColorMod(out.upload_texture, r, g, b);
    SDL_SetTextureAlphaMod(out.upload_texture, a);
    SDL_SetTextureBlendMode(out.upload_texture, SDL_BLENDMODE_NONE);
    return out.upload_texture;
}

bool video_system_t::ensure_upload_texture(video_output_t &out, int w, int h) {
    if (!out.renderer || w <= 0 || h <= 0) {
        return false;
    }
    if (out.upload_texture && out.upload_w == w && out.upload_h == h) {
        return true;
    }
    if (out.upload_texture) {
        if (out.last_texture == out.upload_texture) {
            out.last_texture = nullptr;
        }
        SDL_DestroyTexture(out.upload_texture);
        out.upload_texture = nullptr;
        out.upload_w = 0;
        out.upload_h = 0;
    }
    out.upload_texture = SDL_CreateTexture(out.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!out.upload_texture) {
        fprintf(stderr, "Error creating card upload texture: %s\n", SDL_GetError());
        return false;
    }
    out.upload_w = w;
    out.upload_h = h;
    return true;
}

void video_system_t::render_rgba(const void *pixels, int width, int height, SDL_FRect *dstadj,
        bool double_scanlines, RGBA_t tint, const SDL_FRect *srcrect,
        const SDL_FRect *content_inset_src, int pitch_bytes) {
    video_output_t *out = active_compose_output();
    if (!out || !pixels || width <= 0 || height <= 0) {
        return;
    }
    if (!ensure_upload_texture(*out, width, height)) {
        return;
    }
    const int pitch = pitch_bytes > 0 ? pitch_bytes : width * static_cast<int>(sizeof(RGBA_t));
    if (!SDL_UpdateTexture(out->upload_texture, nullptr, pixels, pitch)) {
        fprintf(stderr, "Failed to upload card frame: %s\n", SDL_GetError());
        return;
    }
    SDL_SetTextureBlendMode(out->upload_texture, SDL_BLENDMODE_NONE);
    SDL_SetTextureColorMod(out->upload_texture, tint.r, tint.g, tint.b);
    SDL_FRect src = srcrect ? *srcrect : SDL_FRect{ 0.0f, 0.0f, (float)width, (float)height };
    render_frame(*out, out->upload_texture, &src, dstadj, true, content_inset_src, double_scanlines);
}

// OSD/modals: drawn last on the primary, in window points, after Shadow Mask.
void video_system_t::register_host_overlay(HostOverlayHandler handler) {
    host_overlays.push_back(std::move(handler));
}

// Drop registered OSD/modal drawers (machine teardown).
void video_system_t::clear_host_overlays() {
    host_overlays.clear();
}

// Clear, run layers, leave the swapchain bound. Exclusive first-true-wins;
// if none claimed, all bases then all overlays (false skips that layer only).
void video_system_t::compose_output(video_output_t &out, bool force_full_frame) {
    if (!out.renderer) {
        return;
    }
    const bool use_scene = crt_shader_enabled && out.crt_pass.ok() && out.scene_target;
    if (use_scene) {
        SDL_SetRenderTarget(out.renderer, out.scene_target);
    } else {
        SDL_SetRenderTarget(out.renderer, nullptr);
    }
    SDL_SetRenderDrawColor(out.renderer, 0, 0, 0, 255);
    SDL_RenderClear(out.renderer);

    out.apple_raster = false;
    composing = &out;
    // Separate card window is the VOC/Videx monitor. The Apple window stays
    // Mega II; overlay_active is set later on the extra compose if mixing.
    if (out.primary && card_output) {
        overlay_active = false;
    }
    blending_overlay = false;
    bool claimed = false;
    for (const auto &pair : out.exclusives) {
        if (pair.second.handler && pair.second.handler(force_full_frame)) {
            claimed = true;
            break;
        }
    }
    if (!claimed) {
        for (const auto &pair : out.bases) {
            if (pair.second.handler) {
                pair.second.handler(force_full_frame);
            }
        }
        blending_overlay = true;
        for (const auto &pair : out.overlays) {
            if (pair.second.handler) {
                pair.second.handler(force_full_frame);
            }
        }
        blending_overlay = false;
    }
    composing = nullptr;

    if (use_scene) {
        SDL_SetRenderTarget(out.renderer, nullptr);
    }
}

// One video tick: compose+CRT+OSD+present output 0, then the same for extras.
void video_system_t::frame(bool force_full_frame) {
    sync_card_monitor_output();
    update_display(force_full_frame);

    // If the CRT post-process shader is active, composite the offscreen scene
    // onto the swapchain (through the shader) before host overlays are drawn.
    present_scene();

    // Host overlays (OSD, modals, HUD) are authored in window-point coordinates
    // (laid out against SDL_GetWindowSize, which returns points). On a high-DPI
    // backbuffer the renderer output is in real pixels, so render overlays through
    // a points-sized logical presentation, then restore the emulator's real-pixel
    // convention (DISABLED).
    if (!host_overlays.empty()) {
        int points_w = 0, points_h = 0;
        SDL_GetWindowSize(window, &points_w, &points_h);
        SDL_SetRenderLogicalPresentation(renderer, points_w, points_h,
            SDL_LOGICAL_PRESENTATION_STRETCH);
        for (const auto &overlay : host_overlays) {
            overlay();
        }
        SDL_SetRenderLogicalPresentation(renderer, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    }

    present();

    for (size_t i = 1; i < outputs.size(); ++i) {
        video_output_t *out = outputs[i].get();
        if (!out || !out->renderer) continue;
        compose_output(*out, force_full_frame);
        if (crt_shader_enabled && out->crt_pass.ok() && out->scene_target) {
            present_output(*out);
        }
        SDL_RenderPresent(out->renderer);
    }
}

// Compose output 0 only (no present).
void video_system_t::update_display(bool force_full_frame) {
    if (!outputs.empty() && outputs[0]) {
        compose_output(*outputs[0], force_full_frame);
    }
}

// Blit this output's scene_target through its own CRT pass. Uniforms come from
// that output's last source and blit dest, not the primary's globals.
void video_system_t::present_output(video_output_t &out) {
    if (!(crt_shader_enabled && out.crt_pass.ok() && out.scene_target)) {
        return; // shader disabled/unavailable: composition drew to the swapchain.
    }
    // sin(uv.y * resolution.y * PI) completes one period every two resolution
    // units, so 2 * src_h * scene / dest puts one scanline band on each source
    // row in the blit dest (Mega II 232-row canvas, Videx 216-row 80-col, …).
    // Dest is the actual blit rect (Videx dstadj inset), not the letterbox.
    const float dest_w = out.last_dstrect.w > 0.0f ? out.last_dstrect.w
        : (out.target.w > 0.0f ? out.target.w : (float)out.scene_target_w);
    const float dest_h = out.last_dstrect.h > 0.0f ? out.last_dstrect.h
        : (out.target.h > 0.0f ? out.target.h : (float)out.scene_target_h);
    const float src_w = out.last_srcrect.w > 0.0f ? out.last_srcrect.w : dest_w;
    const float src_h = out.last_srcrect.h > 0.0f ? out.last_srcrect.h : dest_h;
    auto *state = out.crt_pass.state;
    if (out.apple_raster && display_color_engine == DM_ENGINE_RGB && prefer_applecolor &&
        out.applecolor_pass.ok() && out.content.w > 0 && out.target.w > 0) {
        // Use the actual crop for the raster, the unadjusted glass for the mask.
        // Both Apple formats have 40 active cycles in a 46-cycle visible window.
        const float cell_w = dest_w / src_w;
        const float pitch = out.target.w * (40.0f / 46.0f) / (600.0f * 0.8660254f);
#ifdef SDL_PLATFORM_MACOS
        update_edr(out);
#endif
        const applecolor_uniforms_t uniforms = {
            (float)out.scene_target_w, (float)out.scene_target_h, out.content.x, out.content.y,
            cell_w, dest_h / src_h, std::round(out.content.w / cell_w), pitch,
            out.edr_enabled ? out.edr_headroom : 1.0f, {}
        };
        state = out.applecolor_pass.state;
        SDL_SetGPURenderStateFragmentUniforms(state, 0, &uniforms, sizeof(uniforms));
    } else {
        crt_uniforms_t uniforms = {};
        uniforms.linear_output = out.linear_output ? 1.0f : 0.0f;
        uniforms.texture_width = (float)out.scene_target_w * src_w / dest_w;
        uniforms.texture_height = 2.0f * (float)out.scene_target_h * src_h / dest_h;
        SDL_SetGPURenderStateFragmentUniforms(state, 0, &uniforms, sizeof(uniforms));
    }

    // Blit the offscreen scene onto the swapchain 1:1 through the CRT shader.
    SDL_SetGPURenderState(out.renderer, state);
    SDL_RenderTexture(out.renderer, out.scene_target, nullptr, nullptr);
    SDL_SetGPURenderState(out.renderer, nullptr);
}

// CRT present for output 0, before host overlays. Extra outputs call present_output themselves.
void video_system_t::present_scene() {
    if (!outputs.empty() && outputs[0]) {
        present_output(*outputs[0]);
    }
}
