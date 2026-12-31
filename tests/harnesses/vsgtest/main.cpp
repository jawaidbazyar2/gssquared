/*
 * vsgtest: equivalence and timing for the composite video path.
 *
 * Feeds identical scan streams through the frozen byte-per-dot reference
 * (RefComposite.hpp) and the packed-bitstream VideoScanGenerator_Comp, and
 * requires bit-identical full-frame output from both NTSC560 and Monochrome560
 * after positioning mixed-width IIe reference dots at their column boundaries.
 *
 *   vsgtest          run all checks (exit 1 on any failure)
 *   vsgtest --bench-frame DRIVER   time CPU raster and upload with an SDL renderer (gpu, metal, ...)
 *   vsgtest --bench  also time generate+render and render alone, old vs new
 *   vsgtest --gpu    also decode every frame with the GPU shader (NtscGpu) and
 *                    compare to the CPU decoders: mono exact, NTSC within 1 per
 *                    channel. Skips when no GPU renderer / shader is available.
 *                    With --bench, also times the GPU decode.
 *                    Also checks GS Composite and IIgs RGB normalization
 *                    against a slot-by-slot reference.
 */

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include <SDL3/SDL.h>

#include "devices/displaypp/CharRom.hpp"
#include "devices/displaypp/AppleIIgsColors.hpp"
#include "devices/displaypp/generate/AppleII.hpp"
#include "devices/displaypp/ScanBuffer.hpp"
#include "devices/displaypp/VideoScannerII.hpp"
#include "devices/displaypp/VideoScannerIIe.hpp"
#include "devices/displaypp/VideoScannerIIePAL.hpp"
#include "devices/displaypp/VideoScannerIIgs.hpp"
#include "devices/displaypp/VideoScanGenerator_Comp.hpp"
#include "devices/displaypp/render/Monochrome560.hpp"
#include "devices/displaypp/render/NTSC560.hpp"
#include "devices/displaypp/render/PackedOnly.hpp"
#include "mmus/iigs_aux_linear.hpp"
#include "mmus/mmu_iie.hpp"
#include "display/NtscGpu.hpp"
#include "display/GsCompositeGpu.hpp"
#include "display/GsRgbGpu.hpp"
#include "display/ScannerIndicator.hpp"
#include "devices/displaypp/VideoScanGenerator_RGB.hpp"
#include "NClock.hpp"
#include "gs2.hpp"

#include "RefComposite.hpp"

gs2_app_t gs2_app_values;
uint64_t debug_level = 0;

namespace {

constexpr uint32_t W = FrameVSG::max_width();
constexpr uint32_t H = FrameVSG::max_height();
constexpr uint32_t CYCLES_PER_FRAME = 17030;
const RGBA_t SENTINEL = RGBA_t::make(0xDE, 0xAD, 0xBE, 0xEF);

enum ScannerKind { SC_II, SC_IIE, SC_IIGS };
const char *scanner_names[] = { "II", "IIe", "IIgs" };

struct Scenario {
    std::string name;
    ScannerKind scanner;
    std::function<void(VideoScannerII *)> setup;
    // Called before each video cycle with the cycle index within the frame.
    std::function<void(VideoScannerII *, uint32_t, std::mt19937 &)> per_cycle;
    bool dhgr_mono = false;
    int frames = 32;
};

int failures = 0;

bool compare(const std::vector<RGBA_t> &want, const std::vector<RGBA_t> &got, const std::string &name,
             int frame, const char *engine) {
    for (uint32_t i = 0; i < W * H; i++) {
        if (want[i] != got[i]) {
            failures++;
            printf("\n  FAIL %s frame %d %s: first diff at (%u, %u) expected %08X got %08X\n",
                   name.c_str(), frame, engine, i % W, i / W, want[i].rgba, got[i].rgba);
            return false;
        }
    }
    return true;
}

bool is_black(RGBA_t p) { return p == RGBA_t::make(0, 0, 0, 0xFF); }

uint32_t count_nonblack(const std::vector<RGBA_t> &buf, uint32_t x0, uint32_t x1) {
    uint32_t n = 0;
    for (uint32_t y = 35; y < 35 + 192; y++)
        for (uint32_t x = x0; x <= x1; x++)
            if (!is_black(buf[y * W + x])) n++;
    return n;
}

// Pulls everything the scanner produced into both pipeline buffers.
void split_stream(ScanBuffer *src, ScanBuffer *a, ScanBuffer *b) {
    uint32_t n = src->get_count();
    while (n--) {
        Scan_t s = src->pull();
        a->push(s);
        b->push(s);
    }
}

VideoScannerII *make_scanner(ScannerKind k, MMU_IIe *mmu) {
    VideoScannerII *s = nullptr;
    switch (k) {
        case SC_II: s = new VideoScannerII(mmu); break;
        case SC_IIE: s = new VideoScannerIIe(mmu); break;
        case SC_IIGS: s = new VideoScannerIIgs(mmu); break;
    }
    s->initialize();
    return s;
}

// GPU decoder under test plus its readback target.
struct Gpu {
    SDL_Window *window = nullptr;
    SDL_Renderer *renderer = nullptr;
    SDL_GPUDevice *device = nullptr;
    NtscGpu ntsc;
    GsCompositeGpu gs;
    bool gs_ok = false;
    GsRgbGpu rgb;
    bool rgb_ok = false;
    SDL_Texture *src = nullptr;    // synthetic RGB frames
    SDL_Texture *target = nullptr;
    uint64_t ntsc_pixels = 0;   // NTSC pixels compared
    uint64_t ntsc_off1 = 0;     // NTSC pixels off by exactly 1 in some channel
    uint64_t frames = 0;

    bool init() {
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            printf("gpu: SDL_Init failed: %s\n", SDL_GetError());
            return false;
        }
        window = SDL_CreateWindow("vsgtest", 64, 64, SDL_WINDOW_HIDDEN);
        if (!window) {
            printf("gpu: window failed: %s\n", SDL_GetError());
            return false;
        }
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
        SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN, true);
        SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN, true);
        SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
        renderer = SDL_CreateRendererWithProperties(props);
        SDL_DestroyProperties(props);
        device = renderer ? SDL_GetGPURendererDevice(renderer) : nullptr;
        if (!renderer) {
            printf("gpu: GPU renderer unavailable: %s\n", SDL_GetError());
            return false;
        }
        if (!ntsc.init(renderer, device)) {
            printf("gpu: NTSC shader unavailable for this backend\n");
            return false;
        }
        target = SDL_CreateTexture(renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, W, H);
        if (!target) {
            printf("gpu: target texture failed: %s\n", SDL_GetError());
            return false;
        }
        SDL_SetTextureBlendMode(target, SDL_BLENDMODE_NONE);
        gs_ok = gs.init(renderer, device);
        if (!gs_ok) printf("gpu: GS Composite shader unavailable for this backend\n");
        rgb_ok = rgb.init(renderer, device);
        if (!rgb_ok) printf("gsrgb: SKIPPED (GS RGB shader unavailable)\n");
        src = SDL_CreateTexture(renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_STREAMING, W, H);
        if (src) SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
        return true;
    }

    void shutdown() {
        if (target) SDL_DestroyTexture(target);
        if (src) SDL_DestroyTexture(src);
        rgb.shutdown(device);
        gs.shutdown(device);
        ntsc.shutdown(device);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
    }

    // Decodes bits on the GPU and reads the full frame back into out.
    bool decode_readback(const FrameBits &bits, bool shift, bool mono, std::vector<RGBA_t> &out) {
        ntsc.decode(bits, target, shift ? 7 : 0, mono);
        return readback(out);
    }

    // GS Composite of a full RGB texture.
    bool gs_readback(SDL_Texture *rgb, const VideoScanGenerator_RGB::LineInfo *lines, bool mono,
                     std::vector<RGBA_t> &out) {
        gs.decode(rgb, lines, target, mono);
        return readback(out);
    }

    bool gs_image(const std::vector<RGBA_t> &img, const VideoScanGenerator_RGB::LineInfo *lines, bool mono,
                  std::vector<RGBA_t> &out) {
        SDL_UpdateTexture(src, nullptr, img.data(), W * sizeof(RGBA_t));
        return gs_readback(src, lines, mono, out);
    }

    // Plain 1:1 copy of the frame texture.
    bool copy_readback(SDL_Texture *tex, std::vector<RGBA_t> &out) {
        SDL_Texture *saved = SDL_GetRenderTarget(renderer);
        SDL_SetRenderTarget(renderer, target);
        SDL_FRect dst = { 0, 0, (float)W, (float)H };
        SDL_RenderTexture(renderer, tex, nullptr, &dst);
        SDL_SetRenderTarget(renderer, saved);
        return readback(out);
    }

    bool readback(std::vector<RGBA_t> &out) {
        SDL_Texture *saved = SDL_GetRenderTarget(renderer);
        SDL_SetRenderTarget(renderer, target);
        SDL_Surface *s = SDL_RenderReadPixels(renderer, nullptr);
        SDL_SetRenderTarget(renderer, saved);
        if (!s) {
            printf("\n  gpu: SDL_RenderReadPixels failed: %s\n", SDL_GetError());
            return false;
        }
        if (s->format != PIXEL_FORMAT) {
            SDL_Surface *c = SDL_ConvertSurface(s, PIXEL_FORMAT);
            SDL_DestroySurface(s);
            s = c;
            if (!s) return false;
        }
        for (uint32_t y = 0; y < H; y++)
            std::memcpy(&out[y * W], (const uint8_t *)s->pixels + (size_t)y * s->pitch, W * sizeof(RGBA_t));
        SDL_DestroySurface(s);
        return true;
    }
};

struct Context {
    MMU_IIe *mmu;
    CharRom *rom_ii;
    CharRom *rom_iie;
    NTSC560 *ntsc;
    Monochrome560 *mono;
    Gpu *gpu = nullptr;
};

int channel_diff(RGBA_t a, RGBA_t b) {
    int d = std::abs((int)a.r - (int)b.r);
    d = std::max(d, std::abs((int)a.g - (int)b.g));
    d = std::max(d, std::abs((int)a.b - (int)b.b));
    return std::max(d, std::abs((int)a.a - (int)b.a));
}

// CPU output (black outside the decoded region) vs GPU readback.
bool compare_gpu(const std::vector<RGBA_t> &cpu, const std::vector<RGBA_t> &gpu, const std::string &name,
                 int frame, const char *engine, int tolerance, uint64_t *off1) {
    for (uint32_t i = 0; i < W * H; i++) {
        int d = channel_diff(cpu[i], gpu[i]);
        if (d > tolerance) {
            failures++;
            printf("\n  FAIL %s frame %d GPU %s: first diff at (%u, %u) cpu %08X gpu %08X\n",
                   name.c_str(), frame, engine, i % W, i / W, cpu[i].rgba, gpu[i].rgba);
            return false;
        }
        if (d == 1 && off1) (*off1)++;
    }
    return true;
}

void fill_ram(MMU_IIe *mmu, uint32_t seed) {
    std::mt19937 rng(seed);
    uint8_t *ram = mmu->get_memory_base();
    for (uint32_t i = 0; i < 0x20000; i++) ram[i] = (uint8_t)rng();
}

// The frozen byte renderer uses one line offset and one font per pair.
// Adjust only the affected IIe dots in the unpacked reference, then
// evaluate the NTSC window independently of the packed writer.
void align_iie_reference(const ScanBuffer &samples, Frame560 &frame, const CharRom &rom, bool flash,
                         std::vector<RGBA_t> &ntsc, std::vector<RGBA_t> &mono) {
    unsigned y = 0, col = 0;
    bool early[40];
    bool split_font = false;
    for (unsigned i = 0; i < samples.get_count() && y < 192; ++i) {
        const auto s = samples.get(i);
        if (s.mode == VM_VSYNC) break;
        if (s.mode > VM_DHIRES) continue;
        early[col++] = (s.flags & VS_FL_MIXED) && y >= 160
            ? (s.flags & VS_FL_80COL) != 0
            : s.mode == VM_TEXT80 || s.mode == VM_DLORES || s.mode == VM_DHIRES;
        if (s.flags & VS_FL_AUX_ALT_DIFF) {
            // The reference used the main font for both halves.
            const auto glyph = rom.glyph_row(0, !(s.flags & VS_FL_ALTCHARSET), s.auxbyte, y & 7, flash);
            const unsigned x = (35 + y) * W + 161 + (early[0] ? 0 : 7) + (col - 1) * 14;
            for (unsigned d = 0; d < 7; ++d)
                mono[x + d] = (glyph >> d) & 1 ? ref::white : ref::black;
            split_font = true;
        }
        if (col != 40) continue;
        col = 0;
        const unsigned row = (35 + y++) * W + 161;
        if (!split_font && std::all_of(early, early + 40, [&](bool e) { return e == early[0]; })) continue;
        split_font = false;
        const auto mode = frame.get_color_mode(y - 1);
        const int start = early[0] ? 0 : 7;
        bool dots[567] = {};
        for (int h = 0; h < 40; ++h) {
            int x = h * 14;
            if (h && early[h-1] && !early[h])
                std::copy_n(dots + x - 7, 7, dots + x);
            for (int d = 0; d < 14; ++d)
                dots[x + (early[h] ? 0 : 7) + d] = mono[row + start + x + d] == ref::white;
        }
        for (int x = 0; x < 567; ++x) {
            mono[row + x] = dots[x] ? ref::white : ref::black;
            if (!mode.colorburst) {
                ntsc[row + x] = mono[row + x];
            } else if (x >= start && x < start + 560) {
                uint32_t window = 0;
                for (int d = -NUM_TAPS; d <= NUM_TAPS; ++d)
                    if (x + d >= 0 && x + d < 567 && dots[x + d]) window |= 1u << (d + NUM_TAPS);
                ntsc[row + x] = g_hgr_LUT[(x + 1) & 3][window];
            }
        }
    }
}

// Returns the per-frame outputs of the last frame through out params when requested.
void run_scenario(Context &ctx, const Scenario &sc, uint32_t seed,
                  std::vector<RGBA_t> *last_new_ntsc = nullptr) {
    printf("%-44s [%s] ", sc.name.c_str(), scanner_names[sc.scanner]);
    fflush(stdout);
    int before = failures;

    fill_ram(ctx.mmu, seed);
    std::mt19937 rng(seed ^ 0x9E3779B9u);

    bool shift = (sc.scanner == SC_IIE);
    CharRom *rom = (sc.scanner == SC_II) ? ctx.rom_ii : ctx.rom_iie;

    VideoScannerII *scanner = make_scanner(sc.scanner, ctx.mmu);
    if (sc.setup) sc.setup(scanner);

    auto bufRef = std::make_unique<ScanBuffer>();
    auto bufNew = std::make_unique<ScanBuffer>();

    ref::RefComp refc(rom);
    ref::RefNTSC560 rntsc;
    ref::RefMono560 rmono;
    rntsc.shift_enabled = shift;
    rmono.shift_enabled = shift;
    refc.set_render(&rntsc);
    refc.set_dhgr_mono_mode(sc.dhgr_mono);

    VideoScanGenerator_Comp vsgc(rom, false, nullptr);
    vsgc.set_display_shift(shift);
    vsgc.set_dhgr_mono_mode(sc.dhgr_mono);
    ctx.ntsc->set_shift_enabled(shift);
    ctx.mono->set_shift_enabled(shift);

    std::vector<RGBA_t> refN(W * H), refM(W * H), newN(W * H), newM(W * H);
    std::vector<RGBA_t> gpuN(W * H), gpuM(W * H);

    // Capture the bits instead and decode them into plain buffers.
    struct Capture : Render {
        const FrameBits *bits = nullptr;
        void render_lines(const FrameBits &b, RGBA_t *, uint32_t) override { bits = &b; }
    } capture;
    vsgc.set_render(&capture);

    // The frozen reference ticks before drawing each frame. Prime only this
    // comparison by one VSYNC so it sees the same phase as the live decoder.
    bufNew->push({VM_VSYNC, 0, 0, 0, 0});
    vsgc.generate_frame(bufNew.get());

    for (int f = 0; f < sc.frames; f++) {
        for (uint32_t c = 0; c < CYCLES_PER_FRAME; c++) {
            if (sc.scanner != SC_IIGS) scanner->video_cycle();
            if (sc.per_cycle) sc.per_cycle(scanner, c, rng);
            if (sc.scanner == SC_IIGS) scanner->video_cycle();
        }
        split_stream(scanner->get_frame_scan(), bufRef.get(), bufNew.get());

        std::fill(refN.begin(), refN.end(), SENTINEL);
        std::fill(refM.begin(), refM.end(), SENTINEL);
        std::fill(newN.begin(), newN.end(), SENTINEL);
        std::fill(newM.begin(), newM.end(), SENTINEL);

        refc.generate_frame(bufRef.get(), refN.data(), W);
        rmono.render(refc.get_frame_byte(), refM.data(), W);

        if (shift) align_iie_reference(*bufNew, *refc.get_frame_byte(), *rom, ((f + 1) / 15) & 1, refN, refM);
        vsgc.generate_frame(bufNew.get());
        ctx.ntsc->render_lines(*capture.bits, newN.data(), W);
        ctx.mono->render_lines(*capture.bits, newM.data(), W);

        bool ok = compare(refN, newN, sc.name, f, "NTSC") && compare(refM, newM, sc.name, f, "mono");
        if (ok && ctx.gpu) {
            // The GPU target is cleared to black outside the region the CPU decoders write.
            auto blackout = [](const std::vector<RGBA_t> &v) {
                std::vector<RGBA_t> o(v);
                for (RGBA_t &p : o) if (p == SENTINEL) p = RGBA_t::make(0, 0, 0, 0xFF);
                return o;
            };
            ok = ctx.gpu->decode_readback(*capture.bits, shift, false, gpuN)
                && ctx.gpu->decode_readback(*capture.bits, shift, true, gpuM)
                && compare_gpu(blackout(newN), gpuN, sc.name, f, "NTSC", 1, &ctx.gpu->ntsc_off1)
                && compare_gpu(blackout(newM), gpuM, sc.name, f, "mono", 0, nullptr);
            if (!ok && failures == before) failures++;
            ctx.gpu->ntsc_pixels += (uint64_t)W * H;
            ctx.gpu->frames++;
        }
        if (!ok) break;
    }

    if (last_new_ntsc) *last_new_ntsc = newN;
    delete scanner;
    printf("%s\n", failures == before ? "ok" : "");
}

void check_static_view(Context &ctx) {
    using Mode = video_decode_mode_t;
    using Render = video_render_mode_t;
    const int before = failures;
    auto check = [](bool ok, const char *what) {
        if (!ok) {
            printf("FAIL static view: %s\n", what);
            ++failures;
        }
    };
    SDL_Surface *surface = SDL_CreateSurface(1, 1, PIXEL_FORMAT);
    SDL_Renderer *renderer = SDL_CreateSoftwareRenderer(surface);
    if (!renderer) {
        check(false, SDL_GetError());
    } else {
        FrameVSG frame;
        Frame560RGBA page(567, 192, renderer, PIXEL_FORMAT);
        page.open();
        std::vector<uint8_t> main(65536), aux(65536);
        std::mt19937 rng(42);
        for (auto &b : main) b = rng();
        for (auto &b : aux) b = rng();
        AppleII_View view(ctx.rom_iie), reference(ctx.rom_iie);
        AppleII_View enhanced816(ctx.rom_iie, PLATFORM_APPLE_IIE_65816);
        VideoSoftSwitches ss;
        ss.mode = GRAPHICS_MODE;
        ss.page = DISPLAY_PAGE_2;
        ss.split = SPLIT_SCREEN;
        ss.border_color = 3;
        ss.text_color = 0x92;
        ss.altcharset = true;
        reference.set_normal_alt(true);
        reference.set_text_fg(9);
        reference.set_text_bg(2);
        ctx.rom_iie->set_char_set(0, 0);
        const auto *colors = AppleIIgs::TEXT_COLORS;
        for (Render render : {Render::RGB, Render::MONO, Render::NTSC}) {
            for (auto graphics : {LORES_MODE, HIRES_MODE}) {
                ss.graphics = graphics;
                for (bool col80 : {false, true}) {
                    ss.col80 = col80;
                    for (bool an3 : {false, true}) {
                        ss.an3 = an3;
                        const bool hires = graphics == HIRES_MODE;
                        const Mode graphics_mode = hires
                            ? (an3 ? Mode::HIRES : col80 ? Mode::DHGR : Mode::HIRES_NOSHIFT)
                            : (an3 ? Mode::LORES40 : col80 ? Mode::LORES80 : Mode::LORES_7M);
                        auto matches = [&](Mode mode, int base, int first, int end, bool early, bool shift) {
                            reference.generate(mode, render, main.data()+base, aux.data()+base, &page, nullptr);
                            for (int y = first; y < end; ++y) {
                                const auto *expected = page.line(y) + (early ? 0 : 7);
                                const auto *actual = frame.line(35 + y) + (early && shift ? 161 : 168);
                                for (int x = 0; x < 560; ++x) {
                                    RGBA_t pixel = expected[x];
                                    // Snapshot dots are white for the monitor tint, page views use green.
                                    if (render == Render::MONO) pixel.r = pixel.b = pixel.g;
                                    if (actual[x] != pixel) return false;
                                }
                            }
                            return true;
                        };
                        auto check_layout = [&](AppleII_View &snapshot, video_scanner_t scanner, bool shift) {
                            check(snapshot.generate_frame(ss, scanner, render, main.data(), aux.data(), frame),
                                  "mixed frame");
                            check(matches(graphics_mode, hires ? 0x4000 : 0x800, 0, 160, col80 && !an3, shift),
                                  "page 2 graphics through line 159");
                            check(matches(col80 ? Mode::TEXT80 : Mode::TEXT40, 0x800, 160, 192, col80, shift),
                                  "mixed footer rows 20-23");
                        };
                        check_layout(view, Scanner_AppleIIgs, false);
                        check_layout(view, Scanner_AppleIIe, true);
                        check_layout(view, Scanner_AppleIIePAL, true);
                        check_layout(enhanced816, Scanner_AppleIIe, false);
                    }
                }
            }
        }
        check(ctx.rom_iie->is_flash(0x40), "shared ROM selection changed");
        ss.store80 = true;
        ss.mode = TEXT_MODE;
        ss.altcharset = false;
        ss.col80 = true;
        ss.text_color = 0xf0;
        aux[0x400] = 0x40;
        view.set_flash_state(false);
        check(!view.generate_frame(ss, Scanner_AppleIIe, Render::RGB, main.data(), nullptr, frame),
              "missing text auxiliary bank");
        view.generate_frame(ss, Scanner_AppleIIe, Render::RGB, main.data(), aux.data(), frame);
        const RGBA_t before_flash = frame.line(35)[161];
        for (int repaint = 2; repaint <= 31; ++repaint) {
            view.generate_frame(ss, Scanner_AppleIIe, Render::RGB, main.data(), aux.data(), frame);
            const bool inverted = repaint > 15 && repaint <= 30;
            check((frame.line(35)[161] != before_flash) == inverted, "idle snapshot flash cadence");
        }
        view.set_flash_state(true);
        view.generate_frame(ss, Scanner_AppleIIe, Render::RGB, main.data(), aux.data(), frame);
        check(frame.line(35)[161] != before_flash, "80-column page 1 flash phase");
        view.generate_frame(ss, Scanner_AppleIIe, Render::MONO, main.data(), aux.data(), frame);
        check(frame.line(35)[161] != before_flash && frame.line(35)[721] == colors[0],
              "IIe composite 80-column offset");
        ss.mode = GRAPHICS_MODE;
        ss.split = FULL_SCREEN;
        ss.an3 = false;
        ss.new_video = 0x21;
        aux[0x2000] = 1;
        view.generate_frame(ss, Scanner_AppleIIgs, Render::RGB, main.data(), aux.data(), frame);
        check(frame.line(35)[168] == colors[15] && frame.line(35)[169] == colors[0], "DHGR mono");
        ss.new_video = 1;
        ss.graphics = LORES_MODE;
        ss.col80 = false;
        main[0x400] = 0x21;
        main[0x401] = 0x04;
        view.generate_frame(ss, Scanner_AppleIIgs, Render::RGB, main.data(), nullptr, frame);
        check(frame.line(35)[168] == colors[3] && frame.line(35)[182] == colors[12] &&
              frame.line(39)[168] == colors[12], "80STORE and 7 MHz nibble/phase");
        view.generate_frame(ss, Scanner_AppleII, Render::RGB, main.data(), nullptr, frame);
        check(frame.line(35)[168] == colors[1], "II ignores AN3");
        ss.an3 = true;
        view.generate_frame(ss, Scanner_AppleIIgs, Render::RGB, main.data(), nullptr, frame);
        check(frame.line(34)[168] == colors[3] && frame.line(35)[167] == colors[3] &&
              frame.line(35)[728] == colors[3] && frame.line(227)[168] == colors[3], "legacy border");
        ss.new_video = 0x81;
        std::fill(aux.begin(), aux.end(), 0);
        aux[iigs_aux_linear_to_phys(0x2001)] = 0x10;
        aux[iigs_aux_linear_to_phys(0x9e03)] = 0x0f;
        check(view.generate_frame(ss, Scanner_AppleIIgs, Render::RGB, nullptr, aux.data(), frame),
              "physical SHR");
        check(frame.line(35)[196] == RGBA_t::make(255, 0, 0) &&
              frame.line(35)[191] == colors[3] && frame.line(35)[832] == colors[3] &&
              frame.line(234)[192] == colors[0] && frame.line(235)[192] == colors[3], "SHR palette and border");
        page.close();
    }
    SDL_DestroyRenderer(renderer);
    SDL_DestroySurface(surface);
    printf("%-44s %s\n", "static view: softswitches, mixed, borders", failures == before ? "ok" : "FAIL");
}

void check_an3(Context &ctx) {
    for (ScannerKind kind : { SC_IIE, SC_IIGS }) {
        std::unique_ptr<VideoScannerII> scanner(make_scanner(kind, ctx.mmu));
        for (bool on : { false, true }) {
            const bool previous = scanner->is_dblres();
            // Place the write in slot N, then check the transition at N+1.
            if (kind == SC_IIE) scanner->video_cycle();
            scanner->set_an3(on);
            if (kind == SC_IIGS) scanner->video_cycle();
            const bool delayed = scanner->is_dblres() == previous;
            scanner->video_cycle();
            if (!delayed || scanner->is_dblres() != !on) {
                printf("FAIL %s AN3=%d polarity or delay\n", kind == SC_IIE ? "IIe" : "IIgs", on);
                ++failures;
            }
        }
    }
}

// PAGE2 and HIRES change the next fetch. A write in the burst window
// must leave the flags tagged by the video half of this slot intact.
void check_ii_softswitch_fetch(Context &ctx) {
    VideoScannerII scanner(ctx.mmu);
    scanner.initialize();
    scanner.set_video_mode();
    auto *stream = scanner.get_frame_scan();
    scanner.set_graf();
    for (int i = 0; i < 13; ++i) scanner.video_cycle();
    bool ok = true;
    for (auto change : {&VideoScannerII::set_page_2, &VideoScannerII::set_hires,
                        &VideoScannerII::set_page_1, &VideoScannerII::set_lores}) {
        scanner.video_cycle();
        const auto count = stream->get_count();
        const auto flags = stream->get(count - 1).flags;
        ok &= (flags & VS_FL_BURST_WIN) && (flags & VS_FL_COLORBURST);
        (scanner.*change)();
        ok &= stream->get_count() == count && stream->get(count - 1).flags == flags;
    }
    if (!ok) ++failures;
    printf("%-44s %s\n", "II/II+: preserve emitted burst flags", ok ? "ok" : "FAIL");
}

// Enter each CPU phase with the current RAM pair latched but unpublished.
void check_iie_pipeline(Context &ctx) {
    VideoScannerIIe scanner(ctx.mmu);
    scanner.initialize();
    scanner.set_video_mode();
    auto *stream = scanner.get_frame_scan();
    auto *ram = ctx.mmu->get_memory_base();
    bool ok = true;
    for (int h = 0; h < 25; ++h) scanner.video_cycle();
    stream->clear();
    for (int x = 0; x < 40; ++x) {
        ram[0x400 + x] = 0x41;
        ram[0x10400 + x] = 0x40;
    }
    scanner.video_cycle(); // H=25
    ok &= stream->get_count() == 0 && ctx.mmu->floating_bus_read() == 0x41;
    ram[0x400] = ram[0x10400] = 0;
    scanner.set_altchrset();
    scanner.video_cycle();
    const auto first = stream->pull();
    ok &= first.mode == VM_TEXT40 && first.mainbyte == 0x41 && first.auxbyte == 0x40
       && first.flags == VS_FL_ALTCHARSET;
    scanner.set_80col();
    scanner.video_cycle();
    ok &= stream->pull().mode == VM_TEXT40; // COL80 changes the next fetch
    scanner.reset_altchrset();
    scanner.video_cycle();
    scanner.set_altchrset();
    scanner.video_cycle();
    ok &= stream->get_count() == 2;
    const auto off = stream->get(0), on = stream->get(1);
    ok &= off.mode == VM_TEXT80 && off.flags == (VS_FL_80COL | VS_FL_AUX_ALT_DIFF);
    ok &= on.mode == VM_TEXT80 && on.flags == (VS_FL_80COL | VS_FL_ALTCHARSET | VS_FL_AUX_ALT_DIFF);

    PackedOnly packed;
    VideoScanGenerator_Comp comp(ctx.rom_iie);
    comp.set_render(&packed);
    stream->push({VM_HSYNC, 0, 0, 0, 0});
    comp.generate_frame(stream);
    const uint32_t dots = comp.get_frame_bits()->line(0)[0];
    for (unsigned n = 0; n < 4; ++n) {
        const auto expected = ctx.rom_iie->glyph_row(0, n == 0 || n == 3, 0x40 + (n & 1), 0, false);
        ok &= ((dots >> (7 * n)) & 127) == (expected & 127);
    }

    // One-slot graphics pulse. The trailing write must not cancel the
    // leading edge while it travels through the graphics latch.
    scanner.reset_80col();
    scanner.set_hires();
    scanner.set_graf(); // H=29
    ram[0x2006] = 0x96;
    scanner.video_cycle();
    scanner.set_text();
    scanner.video_cycle();
    ok &= ctx.mmu->floating_bus_read() == 0x96;
    scanner.video_cycle();
    scanner.video_cycle();
    ok &= stream->get(1).mode == VM_TEXT40 && stream->get(2).mode == VM_HIRES
       && stream->get(2).mainbyte == 0x96 && stream->get(3).mode == VM_TEXT40;

    while (scanner.get_hcount() != 64) scanner.video_cycle();
    stream->clear();
    scanner.reset_altchrset();
    scanner.video_cycle();
    ok &= stream->get_count() == 2 && stream->get(0).mode == VM_TEXT40
       && stream->get(0).flags == 0 && stream->get(1).mode == VM_BLANK;
    for (int i = 0; i < 25; ++i) scanner.video_cycle();
    scanner.reset();
    scanner.video_cycle();
    ok &= stream->get_count() == 1 && stream->peek().mode == VM_BLANK;

    // At the mixed-mode boundary the fetched mode is still HGR, but
    // the bottom text rows must use the two character ROM selections.
    scanner.set_graf();
    scanner.set_mixed();
    scanner.set_80col();
    ram[0x650] = 0x41;
    ram[0x10650] = 0x40;
    while (scanner.get_scan_cycle() != 160 * 65 + 25) scanner.video_cycle();
    stream->clear();
    scanner.set_altchrset();
    scanner.video_cycle();
    const auto bottom = stream->pull();
    ok &= bottom.mode == VM_HIRES && bottom.mainbyte == 0x41 && bottom.auxbyte == 0x40
       && bottom.flags == (VS_FL_MIXED | VS_FL_80COL | VS_FL_ALTCHARSET | VS_FL_AUX_ALT_DIFF);
    if (!ok) ++failures;
    printf("%-44s %s\n", "IIe RAM, character ROM and graphics latch", ok ? "ok" : "FAIL");
}


// BEAMPOS compares RDVBL to the HGR bytes on the last visible line.
void check_iie_rdvbl(Context &ctx) {
    VideoScannerIIe scanner(ctx.mmu);
    scanner.initialize();
    scanner.set_video_mode();
    scanner.set_graf();
    scanner.set_hires();
    auto *ram = ctx.mmu->get_memory_base();
    for (int col = 0; col < 40; ++col) ram[0x3fd0 + col] = col;
    NClockII clock;
    clock.set_video_scanner(&scanner);
    bool ok = true;
    for (unsigned slot = 0; slot <= CYCLES_PER_FRAME; ++slot) {
        clock.phase0_low();
        const auto v = scanner.get_vcount();
        const auto h = scanner.get_hcount();
        const bool expected = h == 64 ? (v >= 191 && v < 261) : v >= 192;
        const auto bus = ctx.mmu->floating_bus_read();
        if (scanner.vbl_at_cpu_access() != expected ||
            (v == 191 && h >= 25 && bus != h - 25)) {
            printf("IIe RDVBL H=%u V=%u bus=%u expected blank=%d\n", h, v, bus, expected);
            ok = false;
        }
        clock.phase0_high();
    }
    if (!ok) ++failures;
    printf("%-44s %s\n", "IIe RDVBL and last HGR fetch", ok ? "ok" : "FAIL");
}

void check_phase0(Context &ctx) {
    auto run = [&](const char *name, VideoScannerII &scanner, clock_set_t region, unsigned lines) {
        scanner.initialize();
        scanner.set_video_mode();
        NClockII clock(region);
        clock.set_video_scanner(&scanner);
        bool ok = clock.uses_phase0();
        unsigned callbacks = 0, events = 0;
        clock.set_cycle_handler([&] {
            ++callbacks;
            ok &= clock.get_cycles() == callbacks && clock.get_vid_cycles() == callbacks;
        });
        auto due = [](uint64_t, void *p) { ++*static_cast<unsigned *>(p); };
        clock.c14m.schedule(C14mTicks{3}, due, 1, &events);
        clock.cpu.schedule(CpuCycles{1}, due, 2, &events);
        clock.vid.schedule(VidCycles{1}, due, 3, &events);
        const unsigned count = lines * 65;
        for (unsigned i = 0; i < count && ok; ++i) {
            const unsigned h = i % 65;
            const uint64_t start = (i / 65) * 912 + h * 14 + (h ? 2 : 0);
            clock.phase0_low();
            ok &= scanner.get_scan_cycle() == i && scanner.is_vbl() == (i >= 192 * 65);
            ok &= clock.get_cycles() == i && clock.get_vid_cycles() == i;
            ok &= clock.get_c14m() == start + 7 && events == (i ? 3u : 0u);
            clock.phase0_high();
            ok &= clock.get_c14m() == start + (h ? 14 : 16) && events == 3;
        }
        ok &= callbacks == count && clock.get_c14m() == lines * 912;
        clock.incr_cycles();
        ok &= scanner.get_scan_cycle() == 0 && clock.get_vid_cycles() == count + 1;
        scanner.reset();
        scanner.video_cycle();
        ok &= scanner.get_scan_cycle() == 0;
        if (!ok) ++failures;
        printf("Phase 0: %s, %u lines, events and wrap   %s\n", name, lines, ok ? "ok" : "FAIL");
    };
    VideoScannerII ii(ctx.mmu);
    VideoScannerIIe iie(ctx.mmu);
    VideoScannerIIePAL pal(ctx.mmu);
    run("II", ii, CLOCK_SET_US, 262);
    run("IIe", iie, CLOCK_SET_US, 262);
    run("IIe PAL", pal, CLOCK_SET_PAL, 312);

    // A temporary speed boost can end anywhere within a video cycle.
    for (unsigned offset = 0; offset < 14; ++offset) {
        iie.reset();
        NClockII clock(CLOCK_SET_US, CLOCK_14_3MHZ);
        clock.set_video_scanner(&iie);
        for (unsigned i = 0; i < offset; ++i) clock.incr_cycles();
        clock.set_clock_mode(CLOCK_1_024MHZ);
        for (unsigned i = 0; i < CYCLES_PER_FRAME; ++i) clock.incr_cycles();
        if (clock.get_c14m() != offset + clock.get_c14m_per_frame() ||
            iie.get_scan_cycle() != CYCLES_PER_FRAME - 1) {
            printf("IIe speed return offset %u: %llu ticks per frame\n", offset,
                   (unsigned long long)(clock.get_c14m() - offset));
            ++failures;
        }
    }
}

void check_iigs_timing(Context &ctx) {
    const int before = failures;
    VideoScannerIIgs scanner(ctx.mmu);
    scanner.initialize();
    NClockIIgs clock(CLOCK_SET_US, CLOCK_1_024MHZ);
    clock.set_video_scanner(&scanner);
    struct Events { int vbl = 0, qtr = 0, scb = 0; } events;
    scanner.set_irq_handler({[](void *p, VideoScannerEvent event) {
        auto &e = *static_cast<Events *>(p);
        if (event == VS_EVENT_VBL) ++e.vbl;
        if (event == VS_EVENT_QTR) ++e.qtr;
        if (event == VS_EVENT_SCB_INTERRUPT) ++e.scb;
    }, &events});
    auto check = [&](bool ok, const char *what) {
        if (!ok) {
            printf("FAIL IIgs %s at cycle %u\n", what, scanner.get_scan_cycle());
            ++failures;
        }
    };
    // Reset can arrive mid-frame, and the calibrator may change the
    // multiplier before the countdown expires.
    {
        NClockIIgs accelerated(CLOCK_SET_US, CLOCK_FREE_RUN);
        accelerated.set_cpu_per_14m(4);
        accelerated.limit_acceleration_for_frames(2);
        auto finish_frame = [&] {
            while (accelerated.get_c14m() < accelerated.get_frame_end_c14M())
                accelerated.incr_cycles();
            accelerated.next_frame();
        };
        finish_frame();
        accelerated.limit_acceleration_for_frames(2);
        accelerated.set_cpu_per_14m(6);
        finish_frame();
        check(accelerated.begin_fast_cycles() == 1, "reset restarts acceleration hold");
        finish_frame();
        check(accelerated.begin_fast_cycles() == 6, "resume calibrated speed after reset");
    }
    // Slow accesses after 0 to 40 fast cycles, over several scanlines.
    {
        VideoScannerIIgs fast_scanner(ctx.mmu);
        fast_scanner.initialize();
        NClockIIgs fast(CLOCK_SET_US, CLOCK_14_3MHZ);
        fast.set_video_scanner(&fast_scanner);
        bool start_ok = true;
        for (int i = 0; i < 2000; ++i) {
            for (int n = 0; n < i % 41; ++n) fast.incr_cycles();
            const uint64_t start = fast.get_slow_cycle_c14m();
            fast.set_next_cycle_type(CYCLE_TYPE_SYNC);
            fast.incr_cycles();
            const uint64_t length = fast.get_c14m() - start;
            start_ok &= length == 14 || length == 16; // 16 at the end of a scanline
        }
        check(start_ok, "slow cycle start at 14.3 MHz");
    }
    auto select = [&](bool pal) {
        scanner.set_pal(pal);
        clock.sync_video_timing();
    };
    auto frame = [&](int lines, int switch_cycle, bool pal) {
        const uint64_t start = clock.get_c14m();
        events = {};
        bool counters_ok = true;
        for (int i = 0; i < lines * 65; ++i) {
            if (i == switch_cycle) select(pal);
            if (i == 256 * 65 - 1) scanner.set_graf();
            if (i == lines * 65 - 1) scanner.set_text();
            const auto now = scanner.get_counters();
            const auto next = scanner.get_counters(true);
            const int y = i / 65, x = i % 65;
            const int v = y < 256 ? 0x100 + y : 0x100 + y - lines;
            counters_ok &= scanner.get_scan_cycle() == i && scanner.is_vbl() == (y >= 192)
                && now.v == v && now.h == (x ? 0x3f + x : 0);
            clock.incr_cycles();
            counters_ok &= next.v == scanner.get_vcounter() && next.h == scanner.get_hcounter();
            if (i == 256 * 65) check(scanner.is_graf(), "delayed switch across preset");
            if (i == 0) check(scanner.is_text(), "delayed switch across frame wrap");
        }
        check(counters_ok && scanner.get_scan_cycle() == 0, "counter sequence");
        check(clock.get_c14m() == start + lines * 912 && clock.get_frame_end_c14M() == clock.get_c14m(),
              "frame deadline");
        check(clock.get_c14m_per_second() == 14318180 && clock.get_vid_cycles_per_frame() == lines * 65
              && clock.get_us_per_frame_even() == (lines == 312 ? 19872916 : 16688154), "frame pacing");
        check(events.vbl == 1 && events.qtr == 1 && events.scb == 0, "interrupts");
        int hsync = 0, vsync = 0, picture = 0;
        auto *buffer = scanner.get_frame_scan();
        while (buffer->get_count()) {
            const auto s = buffer->pull();
            hsync += s.mode == VM_HSYNC;
            vsync += s.mode == VM_VSYNC;
            picture += s.mode <= VM_DHIRES;
        }
        check(hsync == 262 && vsync == 1 && picture == 192 * 40, "render geometry");
        clock.next_frame();
    };
    frame(262, -1, false);
    frame(312, 255 * 65 + 64, true);  // last cycle before the preset
    frame(312, 281 * 65, false);      // in PAL-only blanking; finish the long frame
    frame(262, 256 * 65, true);       // already reloaded $FA
    frame(312, -1, true);
    frame(262, 192 * 65, false);
    clock.set_clock_mode(CLOCK_FREE_RUN);
    clock.set_cpu_per_14m(4);
    select(true);
    clock.set_clock_mode(CLOCK_FREE_RUN);
    check(clock.get_cpu_per_14m() == 4 && clock.get_cycles_per_frame() == 283920, "free run timing");
    clock.set_clock_mode(CLOCK_2_8MHZ);
    check(clock.get_cycles_per_frame() == 56784 && clock.get_c14m_per_frame() == 284544, "fast timing");

    auto *ram = ctx.mmu->get_memory_base();
    for (int y = 0; y < 200; ++y) ram[0x10000 + iigs_aux_linear_to_phys(0x9d00 + y)] = 0x40;
    scanner.set_shr();
    events = {};
    while (clock.get_c14m() < clock.get_frame_end_c14M()) clock.incr_cycles();
    int pixels = 0, palettes = 0, syncs = 0;
    auto *buffer = scanner.get_frame_scan();
    while (buffer->get_count()) {
        const auto s = buffer->pull();
        pixels += s.mode == VM_SHR;
        palettes += s.mode == VM_SHR_PALETTE;
        syncs += s.mode == VM_HSYNC;
    }
    check(pixels == 200 * 40 && palettes == 200 * 8 && syncs == 262 && events.scb == 200, "PAL SHR");
    clock.next_frame();
    clock.set_clock_mode(CLOCK_1_024MHZ);
    while (scanner.get_scan_cycle() < 256 * 65 - 1) clock.incr_cycles();
    scanner.set_pal(false, true);  // PH0 alignment places the write after the preset
    clock.sync_video_timing();
    clock.incr_cycles();
    check(scanner.get_vcounter() == 0xC8, "alignment at preset");
    // A static debugger repaint during a deferred LANGSEL change must leave
    // the queued partial frame, floating bus and IRQ latches untouched.
    const auto queued = buffer->get_count();
    const auto bus = ctx.mmu->floating_bus_read();
    events = {};
    FrameVSG snapshot;
    AppleII_View view(ctx.rom_iie);
    VideoSoftSwitches ss;
    ss.new_video = 0x81;
    check(view.generate_frame(ss, Scanner_AppleIIgs, video_render_mode_t::RGB,
                              ram, ram + 0x10000, snapshot), "snapshot during deferred switch");
    check(scanner.get_scan_cycle() == 256 * 65 && !events.vbl && !events.qtr && !events.scb &&
          queued && buffer->get_count() == queued && bus == ctx.mmu->floating_bus_read(),
          "debug repaint during deferred switch");
    while (clock.get_c14m() < clock.get_frame_end_c14M()) clock.incr_cycles();
    clock.next_frame();
    check(clock.get_vid_cycles_per_frame() == 17030, "deferred switch after repaint");
    printf("%-44s %s\n", "IIgs: PAL/NTSC timing and live switches", failures == before ? "ok" : "FAIL");
}

// Synthetic stream: one VSYNC-terminated frame built by the caller.
struct StreamBuilder {
    std::vector<Scan_t> s;
    uint8_t clock = 0;
    void hsync() { data(VM_HSYNC, 0, 0); }
    void vsync() { data(VM_VSYNC, 0, 0); }
    void data(uint8_t mode, uint8_t aux, uint8_t main, uint8_t flags = 0) {
        // Synthetic transitions default to the first byte of the new mode.
        if (mode <= VM_SHR) clock = mode == VM_SHR ? VS_FL_CLOCK16 : 0;
        s.push_back({ mode, aux, main, uint8_t(flags | clock), 0 });
    }
    void load(ScanBuffer *b) const { for (const Scan_t &x : s) b->push(x); }
};

// Split every text line across calls. Only VSYNC may change the phase,
// even if a drain is empty or the next frame is already in the FIFO.
void check_live_flash(Context &ctx, FrameVSG &frame) {
    Monochrome560 mono(false);
    VideoScanGenerator_Comp comp(ctx.rom_iie, false, &frame);
    comp.set_display_shift(false);
    comp.set_render(&mono);
    VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);

    auto check = [&](VideoScanGeneratorIntf &generator, const char *name, int x, int y) {
        auto buf = std::make_unique<ScanBuffer>();
        RGBA_t initial{}, steady{};
        for (int f = 0; f < 31; ++f) {
            bool ok = generator.generate_frame(buf.get()) == ScanResult::BUFFER_EMPTY;
            buf->push({VM_HSYNC, 0, 0, 0, 0});
            buf->push({VM_TEXT40, 0, 0x41, 0, 0xf0});
            ok &= generator.generate_frame(buf.get()) == ScanResult::BUFFER_EMPTY;
            buf->push({VM_TEXT40, 0, 0xc1, 0, 0xf0});
            buf->push({VM_HSYNC, 0, 0, 0, 0});
            buf->push({VM_VSYNC, 0, 0, 0, 0});
            if (f % 2) buf->push({VM_BLANK, 0, 0, 0, 0});
            ok &= generator.generate_frame(buf.get()) == ScanResult::VSYNC_REACHED;
            ok &= buf->get_count() == unsigned(f % 2);
            const auto *row = frame.line(y) + x;
            if (f == 0) {
                initial = row[0];
                steady = row[14];
            }
            ok &= (row[0] != initial) == (f >= 15 && f < 30);
            ok &= row[14] == steady;
            if (!ok) {
                printf("FAIL %s live flash or drain result at frame %d\n", name, f);
                ++failures;
                return;
            }
        }
        printf("%-44s ok\n", name);
    };
    check(comp, "Composite: flash on VSYNC", 168, 35);
    check(rgb, "RGB: flash on VSYNC", 0, 1);
}

// Alternate decoders at real IIgs VSYNCs. Stop on the first picture byte
// each time, with the CPU clock, bus and interrupt source held still.
void check_scanner_handoff(Context &ctx) {
    VideoScannerIIgs scanner(ctx.mmu);
    scanner.initialize();
    scanner.set_text();
    scanner.set_text_fg(15);
    scanner.set_text_bg(0);
    std::fill_n(ctx.mmu->get_memory_base() + 0x400, 1024, 0x41); // flashing A
    unsigned vbl = 0;
    scanner.set_irq_handler({[](void *p, VideoScannerEvent event) {
        if (event == VS_EVENT_VBL) ++*static_cast<unsigned *>(p);
    }, &vbl});
    FrameVSG frame;
    Monochrome560 mono(false);
    VideoScanGenerator_Comp comp(ctx.rom_iie, false, &frame);
    comp.set_display_shift(false);
    comp.set_render(&mono);
    VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
    VideoScanGeneratorIntf *active = &comp;
    auto *buf = scanner.get_frame_scan();
    RGBA_t initial{};
    bool ok = true;
    for (unsigned f = 1; f <= 31 && ok; ++f) {
        // Queue two cycles past VSYNC, as can happen within an instruction.
        while (scanner.get_scan_cycle() != 228 * 65 + 2) scanner.video_cycle();
        ok &= active->generate_frame(buf) == ScanResult::VSYNC_REACHED;
        ok &= active->has_completed_frame() && buf->get_count() == 2;
        frame.darken();
        auto *previous = active;
        if (active == &comp) active = &rgb;
        else active = &comp;
        active->continue_after_vsync(*previous);
        ok &= !active->has_completed_frame() && active->get_h() == 52 && active->get_v() == 0;
        while (scanner.get_scan_cycle() != 26) scanner.video_cycle();
        const auto bus = ctx.mmu->floating_bus_read();
        auto step = [&] { return active == &rgb ? rgb.generate_step(buf) : comp.generate_step(buf, mono); };
        ok &= step() && !buf->get_count();
        for (int i = 0; i < 60; ++i) ok &= !step();
        ok &= scanner.get_scan_cycle() == 26 && bus == ctx.mmu->floating_bus_read() && vbl == f;
        ok &= active->get_h() == 13 && active->get_v() == 35;
        const auto pixel = frame.line(35)[168];
        if (f == 1) initial = pixel;
        ok &= (pixel != initial) == (f >= 15 && f < 30);
        if (!ok) printf("FAIL scanner handoff at VSYNC %u\n", f);
    }
    if (!ok) ++failures;
    printf("%-44s %s\n", "IIgs: scanner handoff, flash, bus and VBL", ok ? "ok" : "FAIL");
}

// Feed the same real scanner output to a frame-at-a-time decoder and a
// debugger stopping after every command, even within a single SHR cycle.
void check_incremental_rgb(Context &ctx) {
    fill_ram(ctx.mmu, 7);
    auto run = [&](const char *name, VideoScannerII &scanner, bool gs = false, bool pipelined = false) {
        FrameVSG whole, stepped;
        VideoScanGenerator_RGB ref(ctx.rom_iie, true, &whole), rgb(ctx.rom_iie, true, &stepped);
        ref.set_pll_enabled(gs, gs);
        rgb.set_pll_enabled(gs, gs);
        auto batch = std::make_unique<ScanBuffer>();
        auto single = std::make_unique<ScanBuffer>();
        auto *stream = scanner.get_frame_scan();
        unsigned frames = 0;
        bool ok = true;
        for (unsigned i = 0; i < scanner.get_frame_cycles() * 3 && ok; ++i) {
            const unsigned h = i % 65, v = (i % scanner.get_frame_cycles()) / 65;
            scanner.video_cycle();
            if (!gs) ok &= scanner.get_hcount() == h && scanner.get_vcount() == v;
            while (stream->get_count()) {
                const auto sample = stream->pull();
                batch->push(sample);
                single->push(sample);
                const bool sync = sample.mode == VM_VSYNC;
                const auto slot = rgb.get_h();
                ok &= rgb.generate_frame(single.get()) ==
                      (sync ? ScanResult::VSYNC_REACHED : ScanResult::BUFFER_EMPTY);
                if (sample.mode == VM_SHR_MODE || sample.mode == VM_SHR_PALETTE)
                    ok &= rgb.get_h() == slot;
                if (!sync) continue;

                ok &= ref.generate_frame(batch.get()) == ScanResult::VSYNC_REACHED;
                ok &= rgb.get_h() == 52 && rgb.get_v() == 0;
                ok &= !std::memcmp(whole.data(), stepped.data(), W * H * sizeof(RGBA_t));
                ok &= !std::memcmp(ref.get_line_info(), rgb.get_line_info(),
                                   H * sizeof(VideoScanGenerator_RGB::LineInfo));
                const auto &a = ref.get_rgb_timing(), &b = rgb.get_rgb_timing();
                ok &= a.valid == b.valid && a.complete == b.complete && ref.pll_phase() == rgb.pll_phase();
                ok &= !std::memcmp(a.clock_mask, b.clock_mask, sizeof(a.clock_mask));
                ok &= !std::memcmp(a.shift, b.shift, sizeof(a.shift));
                ++frames;
            }
            // The NTSC IIe holds one visible pair until the next main load.
            const unsigned pending = pipelined && v < 192 && h >= 25;
            // PAL omits 50 extra blank lines from the display stream.
            if (i >= 12 && !(v >= 256 && v < 306 && scanner.get_frame_cycles() == 312 * 65))
                ok &= rgb.get_h() == (h + 53 - pending) % 65;
            if (frames && v == 0 && h == 25) ok &= rgb.get_v() == 35 && rgb.get_h() == 13 - pending;
            if (!ok) printf("FAIL %s at cycle %u (row %u slot %u)\n", name, i, rgb.get_v(), rgb.get_h());
        }
        ok &= frames == 3;
        if (!ok) ++failures;
        printf("%-44s %s\n", name, ok ? "ok" : "FAIL");
    };

    VideoScannerII ii(ctx.mmu);
    ii.initialize();
    ii.set_graf(); ii.set_hires();
    run("RGB: II HGR single-command drains", ii);
    VideoScannerIIe iie(ctx.mmu);
    iie.initialize();
    iie.set_graf(); iie.set_hires(); iie.set_80col(); iie.set_dblres();
    run("RGB: IIe DHGR single-command drains", iie, false, true);
    VideoScannerIIePAL pal(ctx.mmu);
    pal.initialize();
    pal.set_text(); pal.set_80col();
    run("RGB: PAL IIe TEXT80 single-command drains", pal);
    VideoScannerIIgs gs(ctx.mmu);
    gs.initialize();
    gs.set_shr();
    run("RGB: IIgs SHR single-command drains", gs, true);

    // A preview covers the full cell, leaves the next one untouched, and
    // preserves the pending decoder bits until a real neighbor arrives.
    for (auto mode : {VM_HIRES, VM_DHIRES}) {
        FrameVSG frame;
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        auto buf = std::make_unique<ScanBuffer>();
        std::fill_n(frame.line(0), W, SENTINEL);
        buf->push({uint8_t(mode), 0x55, 0xAA, 0, 0});
        rgb.generate_frame(buf.get());
        const auto *row = frame.line(0);
        if (std::find(row, row + 14, SENTINEL) != row + 14 || row[14] != SENTINEL ||
            !rgb.get_line_info()[0].burst || rgb.get_h() != 1 || frame.horizontal_position() >= 14) {
            printf("FAIL partial RGB preview for mode %d\n", mode);
            ++failures;
        }
    }
}

void check_scanner_indicators() {
    SDL_Surface *surface = SDL_CreateSurface(768, 512, PIXEL_FORMAT);
    SDL_Renderer *renderer = surface ? SDL_CreateSoftwareRenderer(surface) : nullptr;
    bool ok = renderer != nullptr;
    const auto black = RGBA_t::make(0, 0, 0);
    const auto white = RGBA_t::make(255, 255, 255);
    auto pixel = [&](int x, int y) {
        auto *row = static_cast<uint8_t *>(surface->pixels) + y * surface->pitch;
        return reinterpret_cast<RGBA_t *>(row)[x];
    };
    for (bool shr : {false, true}) {
        for (int scale : {1, 2}) {
            const int cycle = (shr ? 8 : 7) * scale;
            const int lines = shr ? 200 : 192;
            const SDL_FRect frame{8, 10, 46.f * cycle, (lines + 40.f) * scale};
            const SDL_FRect picture{8 + 3.f * cycle, 10 + 19.f * scale, 40.f * cycle, float(lines * scale)};
            const int x = 8 + 23 * cycle, y = 10 + 119 * scale;
            for (auto border : AppleIIgs::TEXT_COLORS) {
                if (!ok) break;
                SDL_SetRenderDrawColor(renderer, border.r, border.g, border.b, 255);
                SDL_RenderClear(renderer);
                draw_scanner_indicators(renderer, frame, picture, 32, 135, shr);
                SDL_RenderPresent(renderer);
                for (int py : {16, int(frame.y + frame.h) - 6}) {
                    ok &= pixel(x - 1, py) == border && pixel(x + cycle, py) == border;
                    ok &= pixel(x, py) == black && pixel(x + cycle - 1, py) == black;
                    ok &= pixel(x + cycle / 2, py) == white;
                }
                for (int px : {14, int(frame.x + frame.w) - 6}) {
                    ok &= pixel(px, y - 1) == black && pixel(px, y + scale) == black;
                    ok &= pixel(px, y) == white && pixel(px, y + scale - 1) == white;
                }
                // Even at the corners during blanking, leave the picture intact.
                draw_scanner_indicators(renderer, frame, picture, 0, 0, shr);
                draw_scanner_indicators(renderer, frame, picture, 64, 262, shr);
                SDL_RenderPresent(renderer);
                ok &= pixel(10, 16) == white && pixel(int(frame.x + frame.w) - 3,
                                                       int(frame.y + frame.h) - 6) == white;
                for (int py = picture.y; py < picture.y + picture.h; ++py)
                    for (int px = picture.x; px < picture.x + picture.w; ++px)
                        ok &= pixel(px, py) == border;
            }
        }
    }
    if (renderer) SDL_DestroyRenderer(renderer);
    if (surface) SDL_DestroySurface(surface);
    if (!ok) ++failures;
    printf("%-44s %s\n", "Scanner: all border colors, legacy and SHR", ok ? "ok" : "FAIL");
}

void check_scanner_step(Context &ctx) {
    FrameVSG frame;
    VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
    auto buf = std::make_unique<ScanBuffer>();
    auto sync = [&] { buf->push({VM_VSYNC, 0, 0, 0, 0}); };
    auto line = [&] { buf->push({VM_HSYNC, 0, 0, 0, 0}); };
    auto white = [&] { buf->push({VM_LORES, 0, 0xff, 0, 0}); };
    const auto full = RGBA_t::make(255, 255, 255);
    const auto dim = RGBA_t::make(127, 127, 127);
    const auto *row = frame.line(1);

    // RUN leaves a complete bright frame and part of the next frame queued.
    line(); white(); white(); sync(); line(); white();
    bool ok = rgb.generate_frame(buf.get()) == ScanResult::VSYNC_REACHED;
    ok &= row[0] == full && row[27] == full && buf->get_count() == 2;
    ok &= rgb.generate_step(buf.get()) && !buf->get_count();
    ok &= row[0] == full && row[13] == full && row[14] == dim && row[27] == dim;
    // Idle repaints and switching back from a static snapshot leave it alone.
    for (int i = 0; i < 60; ++i) ok &= !rgb.generate_step(buf.get());
    ok &= row[0] == full && row[14] == dim && rgb.get_h() == 1 && rgb.get_v() == 1;
    white();
    ok &= rgb.generate_step(buf.get()) && row[27] == full;
    // A large step crosses multiple syncs, including an exact stop at VSYNC.
    sync(); line(); white(); white(); sync();
    ok &= rgb.generate_step(buf.get()) && !buf->get_count() && row[27] == dim;
    ok &= !rgb.generate_step(buf.get()) && row[0] == dim;
    // Resume normal presentation and re-enter at a sync with no samples queued.
    line(); white(); white(); sync();
    ok &= rgb.generate_frame(buf.get()) == ScanResult::VSYNC_REACHED && row[27] == full;
    ok &= rgb.generate_step(buf.get()) && row[27] == dim;
    ok &= !rgb.generate_step(buf.get()) && row[27] == dim;
    line(); white(); white(); sync();
    ok &= rgb.generate_frame(buf.get()) == ScanResult::VSYNC_REACHED;
    ok &= rgb.generate_step(buf.get(), false) && row[27] == full;
    sync();
    ok &= rgb.generate_step(buf.get(), false) && row[27] == full && !buf->get_count();
    if (!ok) ++failures;
    printf("%-44s %s\n", "RGB: scanner entry, idle, VSYNC and resume", ok ? "ok" : "FAIL");
}

void check_shr_scanline(Context &ctx) {
    static_assert(W >= 65 * 16);
    FrameVSG frame;
    check_live_flash(ctx, frame);
    printf("%-44s ", "RGB: SHR scanline including blanking");
    VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
    StreamBuilder sb;
    sb.clock = VS_FL_CLOCK16; // No prior picture byte to establish the clock.
    sb.hsync();
    for (int c = 0; c < 65; ++c) {
        sb.data(c < 59 ? VM_BORDER_COLOR : VM_BLANK, 0, 0x0F);
    }
    sb.hsync();
    auto buf = std::make_unique<ScanBuffer>();
    sb.load(buf.get());
    std::fill_n(frame.line(1), W, SENTINEL);
    std::fill_n(frame.line(2), W, SENTINEL);
    rgb.generate_frame(buf.get());
    const bool ok = frame.line(1)[59 * 16 - 1] == RGBA_t::make(255, 255, 255, 255)
                 && frame.line(1)[65 * 16 - 1] == RGBA_t::make(0, 0, 0, 255)
                 && frame.line(2)[0] == SENTINEL && rgb.get_line_info()[1].clock16;
    if (!ok) failures++;
    printf("%s\n", ok ? "ok" : "FAIL right border, blanking, or next row");
}

static const RGBA_t PLL_WHITE = RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF);
static const RGBA_t PLL_BLACK = RGBA_t::make(0x00, 0x00, 0x00, 0xFF);
static const RGBA_t PLL_RED = RGBA_t::make(0xDD, 0x00, 0x33, 0xFF);
static const RGBA_t PLL_YELLOW = RGBA_t::make(0xFF, 0xFF, 0x00, 0xFF);
constexpr double kTestPllDots = 20.8; // 1.3 cycles at 16 normalized dots per cycle
constexpr double kTestPllAmp = kTestPllDots / 640.0;
const double kTestPllDecay = std::exp(-1.0 / 4.27);

void pll_palette(StreamBuilder &sb) {
    for (int i = 0; i < 8; ++i) {
        Scan_t s{};
        s.mode = (uint8_t)VM_SHR_PALETTE;
        s.shr_bytes = 0x0FFF0FFFu;
        sb.s.push_back(s);
    }
}

void pll_line(StreamBuilder &sb, uint8_t active, uint8_t color, int second_half = -1) {
    sb.hsync();
    for (int i = 0; i < 6; ++i) sb.data(VM_BLANK, 0, 0);
    for (int i = 0; i < 6; ++i) sb.data(VM_BORDER_COLOR, 0, 0x01);
    for (int i = 0; i < 40; ++i)
        sb.data(i >= 20 && second_half >= 0 ? second_half : active, 0, color);
    for (int i = 0; i < 7; ++i) sb.data(VM_BORDER_COLOR, 0, 0x01);
    for (int i = 0; i < 6; ++i) sb.data(VM_BLANK, 0, 0);
}

void load_span(const std::vector<Scan_t> &src, ScanBuffer *dst, size_t a, size_t z) {
    for (size_t i = a; i < z && i < src.size(); ++i) dst->push(src[i]);
}

int pll_run(const RGBA_t *row, RGBA_t color, int *width) {
    int x = 0;
    while (x < (int)W && row[x] != color) ++x;
    int n = 0;
    while (x + n < (int)W && row[x + n] == color) ++n;
    *width = n;
    return x < (int)W ? x : -1;
}

RGBA_t rgb_lerp(RGBA_t a, RGBA_t b, double weight) {
    auto blend = [weight](int left, int right) {
        return uint8_t(std::lround(left + weight * (right - left)));
    };
    return RGBA_t::make(blend(a.r, b.r), blend(a.g, b.g), blend(a.b, b.b), blend(a.a, b.a));
}

void check_rgb_composite_chain(Gpu &gpu, const GsRgbGpu::Timing &timing,
                               const std::vector<RGBA_t> &packed, const std::vector<RGBA_t> &normalized) {
    printf("%-44s ", "gsrgb -> gscomposite: clock, burst, scene");
    const int before = failures;
    VideoScanGenerator_RGB::LineInfo native[H], wide[H];
    for (unsigned y = 0; y < H; ++y) {
        // Alternate burst on/off; the PLL changes sample spacing, not burst.
        const uint8_t burst = y & 1;
        native[y] = {burst, 0};
        wide[y] = {burst, 1};
    }
    std::vector<RGBA_t> want(W * H), got(W * H);
    SDL_Texture *pll = SDL_CreateTexture(gpu.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, W, H);
    SDL_Texture *decoded = SDL_CreateTexture(gpu.renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, W, H);
    SDL_Texture *saved = SDL_GetRenderTarget(gpu.renderer);
    // Reference: decode the independently checked PLL readback as 16-dot RGB.
    // Then run both passes back-to-back with the CRT scene target bound.
    bool ok = pll && decoded && SDL_SetTextureBlendMode(pll, SDL_BLENDMODE_NONE) &&
              SDL_SetTextureBlendMode(decoded, SDL_BLENDMODE_NONE) &&
              gpu.gs_image(normalized, wide, false, want) &&
              SDL_UpdateTexture(gpu.src, nullptr, packed.data(), W * sizeof(RGBA_t)) &&
              SDL_SetRenderTarget(gpu.renderer, gpu.target) &&
              gpu.rgb.draw(gpu.src, timing, pll);
    if (ok) {
        gpu.gs.decode(pll, native, decoded, false, true);
        ok = SDL_GetRenderTarget(gpu.renderer) == gpu.target &&
             SDL_RenderTexture(gpu.renderer, decoded, nullptr, nullptr) && gpu.readback(got);
    }
    if (!ok) {
        ++failures;
        printf("FAIL chained draw or scene restoration: %s", SDL_GetError());
    } else {
        compare(want, got, "PLL then composite", 0, "gscomposite");
    }
    SDL_SetRenderTarget(gpu.renderer, saved);
    if (decoded) SDL_DestroyTexture(decoded);
    if (pll) SDL_DestroyTexture(pll);
    printf("%s\n", failures == before ? "ok" : "");
}

void check_rgb_mapping(Gpu &gpu) {
    printf("%-44s ", "gsrgb: horizontal linear GPU vs slot walk");
    const int before = failures;
    GsRgbGpu::Timing timing;
    timing.complete = true;
    std::mt19937_64 rng(1416);
    std::vector<RGBA_t> src(W * H), want(W * H, PLL_BLACK), got(W * H);
    for (unsigned y = 0; y < H; ++y) {
        // Alternating dots and rows expose nearest sampling and vertical bleed.
        for (unsigned x = 0; x < W; ++x)
            src[y * W + x] = RGBA_t::make((x & 1) * 255, (x * 73) & 255, (y & 1) * 255);
        uint64_t mask = rng();
        switch (y) {
            case 0: mask = 0; break;
            case 1: mask = UINT64_MAX; break;
            case 2: mask = 0xFFFFFFFF00000000ULL; break;
            case 3: mask = 0x00000000FFFFFFFFULL; break;
            case 4: mask = 0xAAAAAAAAAAAAAAAAULL; break;
            case 5: mask = 0x5555555555555555ULL; break;
            case 261: mask = 1ULL << 63; break;
            case 262: mask = 1; break;
        }
        timing.clock_mask[y] = mask;
        const float shift = y < 6 ? 0.0f : float(int(rng() % 169) - 84) / 4.0f;
        timing.shift[y] = shift;
        unsigned packed = 0;
        for (unsigned c = 0; c < 65; ++c) {
            const unsigned width = c < 64 && ((mask >> c) & 1) ? 16 : 14;
            if (c >= 6 && c < 59) {
                const float left = 16 * c + shift;
                for (int x = int(std::ceil(left - 0.5f)); x + 0.5f < left + 16; ++x) {
                    const double center = packed + (x + 0.5 - left) * width / 16 - 0.5;
                    const unsigned i = unsigned(std::floor(center));
                    const auto *row = &src[y * W];
                    want[y * W + x] = rgb_lerp(row[i], row[i + 1], center - i);
                }
            }
            packed += width;
        }
    }
    SDL_Texture *saved = SDL_GetRenderTarget(gpu.renderer);
    SDL_SetTextureScaleMode(gpu.src, SDL_SCALEMODE_LINEAR);
    SDL_ScaleMode scale;
    if (!SDL_UpdateTexture(gpu.src, nullptr, src.data(), W * sizeof(RGBA_t)) ||
        !gpu.rgb.draw(gpu.src, timing, gpu.target) || !gpu.readback(got) ||
        !SDL_GetTextureScaleMode(gpu.src, &scale) || scale != SDL_SCALEMODE_LINEAR ||
        SDL_GetRenderTarget(gpu.renderer) != saved) {
        ++failures;
        printf("FAIL draw/readback or SDL state: %s", SDL_GetError());
    } else {
        // Allow one quantization level for different tie-breaking on GPU stores.
        compare_gpu(want, got, "linear RGB", 0, "gsrgb", 1, nullptr);
        if (!std::equal(got.begin() + W + 96, got.begin() + W + 944, src.begin() + W + 96)) {
            ++failures;
            printf("FAIL unshifted SHR was filtered");
        }
    }
    auto invalid = timing;
    invalid.valid = false;
    if (gpu.rgb.draw(gpu.src, invalid, gpu.target)) {
        ++failures;
        printf("FAIL invalid frame submitted");
    }
    printf("%s\n", failures == before ? "ok" : "");
    if (gpu.gs_ok && failures == before) check_rgb_composite_chain(gpu, timing, src, got);
}

// Issue #218: a text or lores cell must occupy exactly its own 14 dots.
// Compare both graphics runs with a continuous decode through a black cell.
void check_rgb_mode_switches(Context &ctx, FrameVSG &frame) {
    const int before = failures;
    auto buf = std::make_unique<ScanBuffer>();
    for (uint8_t graphics : {VM_HIRES, VM_DHIRES}) {
        for (uint8_t gap : {VM_TEXT40, VM_LORES}) {
            VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
            for (int col = 1; col < 39; ++col) {
                StreamBuilder sb;
                for (bool mixed : {false, true}) {
                    sb.hsync();
                    for (int c = 0; c < 40; ++c) {
                        if (c != col) sb.data(graphics, 0x35, 0xD3);
                        else if (!mixed) sb.data(graphics, 0, 0);
                        else {
                            sb.data(gap, 0, 0xFF);
                            sb.s.back().shr_bytes = 0xFF; // white text foreground and background
                        }
                    }
                }
                // Drain immediately before the switch with graphics still queued.
                load_span(sb.s, buf.get(), 0, 42 + col);
                rgb.generate_frame(buf.get());
                load_span(sb.s, buf.get(), 42 + col, sb.s.size());
                rgb.generate_frame(buf.get());
                const auto *reference = frame.line(2 * col - 1);
                const auto *actual = frame.line(2 * col);
                bool ok = frame.horizontal_position() == 560;
                for (int x = 0; x < 560; ++x)
                    ok &= actual[x] == (x / 14 == col ? PLL_WHITE : reference[x]);
                if (!ok) {
                    printf("FAIL RGB mode %d through %d at column %d\n", graphics, gap, col);
                    ++failures;
                }
            }
        }
    }
    printf("%-44s %s\n", "RGB: mid-line HGR/DHGR switches", failures == before ? "ok" : "FAIL");
}

void check_packed_rgb(Context &ctx, FrameVSG &frame) {
    const int before = failures;
    auto check = [](bool ok, const char *name) {
        if (!ok) {
            ++failures;
            printf("\n  FAIL gsrgb: %s", name);
        }
    };
    GsRgbGpu::Timing uniform;
    uniform.complete = true;
    check(!uniform.needs_pass(false) && uniform.needs_pass(true), "legacy bypass vs final NEWVIDEO");
    std::fill_n(uniform.clock_mask, H, UINT64_MAX);
    check(!uniform.needs_pass(true) && uniform.needs_pass(false), "SHR bypass");
    uniform.shift[42] = 0.25f;
    check(uniform.needs_pass(true), "fractional shift bypassed");
    uniform.shift[42] = 0;
    uniform.clock_mask[42] ^= 1;
    check(uniform.needs_pass(true), "mixed clock prefix bypassed");
    uniform.valid = false;
    check(!uniform.needs_pass(true), "invalid timing fallback");

    // Interrupted HGR runs must flush before the packed clock changes.
    for (uint8_t legacy : {VM_LORES, VM_TEXT40, VM_TEXT80, VM_HIRES, VM_DHIRES}) {
        for (bool split : {false, true}) {
            VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
            rgb.set_pll_enabled(true, true);
            StreamBuilder sb;
            pll_palette(sb);
            pll_line(sb, legacy, 0xFF, split ? VM_SHR : legacy);
            pll_line(sb, VM_SHR, 0xFF, split ? legacy : VM_SHR);
            sb.hsync();
            auto buf = std::make_unique<ScanBuffer>();
            for (size_t i = 0; i < sb.s.size(); i += 7) {
                load_span(sb.s, buf.get(), i, i + 7);
                rgb.generate_frame(buf.get());
            }
            const auto &t = rgb.get_rgb_timing();
            check(t.valid && !t.complete, "run validation or incomplete frame");
            if (split) {
                check(t.clock_mask[1] == 0xFFFFFFFF00000000ULL &&
                      t.clock_mask[2] == 0x00000000FFFFFFFFULL, "midpoint mask or clock prefix");
                if (legacy == VM_LORES) {
                    check(frame.line(1)[447] == PLL_WHITE && frame.line(1)[768] == PLL_RED,
                          "legacy to SHR packed end");
                    check(frame.line(2)[792] == PLL_RED, "reverse packed end");
                }
            } else {
                check(t.clock_mask[1] == 0 && t.clock_mask[2] == (UINT64_MAX << 12),
                      "complete packed rows");
                check(std::abs(t.shift[2] + kTestPllDots) < 1e-5 && frame.line(2)[168] == PLL_WHITE &&
                      frame.line(2)[808] == PLL_RED, "packed frame was CPU shifted");
            }
        }
    }

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true, true);
        StreamBuilder sb;
        pll_line(sb, VM_TEXT40, 'A');
        const size_t start = sb.s.size() + 1 + 12;
        pll_line(sb, VM_TEXT80, 'B');
        for (int i : {19, 20}) {
            sb.s[start + i].mode = VM_SHR;
            sb.s[start + i].flags |= VS_FL_CLOCK16;
        }
        pll_line(sb, VM_TEXT40, 'C');
        sb.data(VM_SHR_MODE, 0, 0);
        pll_line(sb, VM_SHR, 0);
        sb.data(VM_SHR_MODE, 0, 0x80);
        pll_line(sb, VM_SHR, 0);
        sb.hsync();
        auto buf = std::make_unique<ScanBuffer>();
        sb.load(buf.get());
        rgb.generate_frame(buf.get());
        const auto &t = rgb.get_rgb_timing();
        check(t.valid && t.clock_mask[2] == (3ULL << 31) && !t.shift[2] && !t.shift[3],
              "switch and return across mask words");
        check(std::abs(t.shift[5] + kTestPllDots * kTestPllDecay) < 1e-5, "SHR 320/640 changed phase");
    }

    for (bool pal : {false, true}) {
        VideoScannerIIgs scanner(ctx.mmu);
        scanner.initialize();
        scanner.set_pal(pal);
        scanner.set_shr();
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true, true);
        rgb.set_pll_pal(pal);
        auto scan = [&](unsigned count) {
            for (unsigned i = 0; i < count; ++i) {
                const auto y = scanner.get_vcount(), h = scanner.get_hcount();
                if (y == 188 && h == 9) scanner.reset_shr();
                // SPLIT restores SHR in VBL, effective at h=31 after the PLL sample.
                if (y == 227 && h == 30) scanner.set_shr();
                if (y >= 195 && y < 220) {
                    if (h == 23) scanner.set_border_color(2);
                    if (h == 39) scanner.set_border_color(15);
                    if (h == 55) scanner.set_border_color(1);
                }
                if (h == 6) scanner.set_border_color(0);
                scanner.video_cycle();
                if (i % 137 == 0) rgb.generate_frame(scanner.get_frame_scan());
            }
            rgb.generate_frame(scanner.get_frame_scan());
        };
        scan(228 * 65); // boot to first VSYNC
        check(!rgb.get_rgb_timing().needs_pass(true), "partial startup scan normalized");
        scan(scanner.get_frame_cycles());
        const auto &t = rgb.get_rgb_timing();
        check(t.needs_pass(true) && t.needs_pass(false), "SPLIT frame or VSYNC split invalid");
        check(t.clock_mask[0] == (UINT64_MAX << 18) && t.clock_mask[35] == UINT64_MAX &&
              t.clock_mask[222] == (UINT64_MAX >> 2) && t.clock_mask[223] == 0 &&
              t.clock_mask[230] == 0, "SPLIT SCB/palette/clock masks");
        check(std::abs(t.shift[1] + kTestPllDots) < 0.002 &&
              std::abs(t.shift[35] - t.shift[1] * std::pow(kTestPllDecay, pal ? 84 : 34)) < 1e-8 &&
              std::abs(t.shift[35]) < 0.01f, "SPLIT VBL step must settle before the top");
        check(std::abs(t.shift[223] - kTestPllDots) < 1e-4 &&
              std::abs(t.shift[230] - kTestPllDots * std::pow(kTestPllDecay, 7)) < 1e-5,
              "SPLIT phase including border");
        check(frame.line(230)[363] == AppleIIgs::TEXT_COLORS[2] && frame.line(230)[364] == PLL_WHITE,
              "SPLIT native source layout");
        check(frame.line(0)[0] == PLL_BLACK && frame.line(262)[W - 1] == PLL_BLACK,
              "uninitialized VSYNC halves");
        GsRgbGpu::Uniforms u;
        u.pack(t);
        check(u.masks[17][2] == UINT32_MAX && u.masks[17][3] == UINT32_MAX &&
              u.shifts[57][2] == t.shift[230] && !u.masks[131][2] && !u.masks[131][3] &&
              u.shifts[65][3] == 0, "uniform order/padding");
        if (ctx.gpu && ctx.gpu->rgb_ok) {
            auto &gpu = *ctx.gpu;
            std::vector<RGBA_t> out(W * H);
            check(SDL_UpdateTexture(gpu.src, nullptr, frame.data(), W * sizeof(RGBA_t)) &&
                  gpu.rgb.draw(gpu.src, t, gpu.target) && gpu.readback(out), "SPLIT GPU draw");
            for (int y = 230; y < 250; ++y) {
                const auto *row = &out[y * W];
                // The edge lies halfway between two 14-dot source centers.
                const RGBA_t colors[] = {PLL_BLACK, AppleIIgs::TEXT_COLORS[2], PLL_WHITE, PLL_RED, PLL_BLACK};
                for (int e = 0; e < 4; ++e) {
                    const double edge = 160 + 256 * e + double(t.shift[y]);
                    for (int x = int(edge) - 2; x <= int(edge) + 2; ++x) {
                        const double weight = std::clamp(0.5 + (x + 0.5 - edge) * 14 / 16, 0.0, 1.0);
                        check(channel_diff(row[x], rgb_lerp(colors[e], colors[e + 1], weight)) <= 1,
                              "SPLIT fractional flag edge");
                    }
                }
            }
        }
        const double phase = rgb.pll_phase();
        const float flag_shift = t.shift[230];
        rgb.set_pll_hold(true);
        scan(scanner.get_frame_cycles());
        scan(scanner.get_frame_cycles());
        rgb.set_pll_hold(false);
        check(phase == rgb.pll_phase() && t.needs_pass(true) && t.shift[230] == flag_shift,
              "packed debugger repaint");
    }

    // At line 192 the legacy scanner already emits only border. The switch
    // must start settling there, not when text pixels resume at line zero.
    for (bool packed : {false, true}) {
        VideoScannerIIgs scanner(ctx.mmu);
        scanner.initialize();
        scanner.set_border_color(1);
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true, packed);
        for (unsigned i = 0; i < (228 + 262) * 65; ++i) {
            if (scanner.get_hcount() == 9) {
                if (scanner.get_vcount() == 100) scanner.set_shr();
                if (scanner.get_vcount() == 192) scanner.reset_shr();
            }
            scanner.video_cycle();
            if (scanner.get_hcount() == 0 && scanner.get_vcount() == 228)
                rgb.generate_frame(scanner.get_frame_scan());
        }
        check(frame.line(35)[167] == PLL_RED && frame.line(35)[168] != PLL_RED,
              "top text origin after line-192 switch");
        if (packed) {
            const auto &t = rgb.get_rgb_timing();
            check(t.valid && t.complete && std::abs(t.shift[35]) < 0.01f &&
                  std::abs(t.shift[135] + kTestPllDots) < 1e-4 && std::abs(t.shift[227] - kTestPllDots) < 1e-4 &&
                  t.clock_mask[227] == 0, "line-192 border clock transition");
        }
    }
    printf("%-44s %s\n", "gsrgb: packed timing, splits, PAL and flag", failures == before ? "ok" : "FAIL");
}

void check_iigs_rgb_pll(Context &ctx) {
    printf("%-44s ", "RGB: IIgs 14/16 PLL displacement");
    const int before = failures;
    auto fail = [](const char *what) {
        failures++;
        printf("\n  FAIL %s", what);
    };
    auto near = [](double a, double b) {
        return std::fabs(a - b) <= 1e-9 * std::max(1.0, std::fabs(b));
    };

    FrameVSG frame;

    auto render = [&](VideoScanGenerator_RGB &rgb, const StreamBuilder &sb, int y0, int y1) {
        for (int y = y0; y <= y1; ++y) std::fill_n(frame.line(y), W, SENTINEL);
        auto buf = std::make_unique<ScanBuffer>();
        sb.load(buf.get());
        rgb.generate_frame(buf.get());
    };
    auto expect_white = [&](int y, int x, int width, int red_after, const char *what) {
        const RGBA_t *row = frame.line(y);
        int got_w = 0;
        const int got_x = pll_run(row, PLL_WHITE, &got_w);
        int red = 0;
        if (got_x >= 0) {
            int p = got_x + got_w;
            while (p + red < (int)W && row[p + red] == PLL_RED) ++red;
        }
        if (got_x != x || got_w != width || red != red_after) {
            failures++;
            printf("\n  FAIL %s: white x=%d w=%d red=%d (expected %d, %d, %d)",
                   what, got_x, got_w, red, x, width, red_after);
        }
    };

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_SHR, 0);
        pll_line(sb, VM_SHR, 0);
        render(rgb, sb, 1, 4);
        expect_white(1, 168, 560, 98, "settled legacy");
        expect_white(2, 171, 640, 112, "legacy to SHR");
        expect_white(3, 176, 640, 112, "SHR settling");
        const RGBA_t *shr = frame.line(2);
        if (shr[83] != PLL_BLACK || shr[84] != PLL_RED || shr[170] != PLL_RED || shr[1039] == SENTINEL)
            fail("SHR transition border fill or row span");
        if (frame.line(4)[0] != SENTINEL) fail("PLL write spilled into the next row");
    }

    {
        // A settled SHR line, then the opposite step.
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        sb.data(VM_SHR, 0, 0);
        pll_line(sb, VM_SHR, 0);
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_LORES, 0xFF);
        render(rgb, sb, 0, 4);
        expect_white(2, 186, 560, 98, "SHR to legacy");
        expect_white(3, 182, 560, 98, "legacy settling");
        if (frame.line(2)[910] != SENTINEL || frame.line(4)[0] != SENTINEL)
            fail("legacy shift shortened the row out of bounds");
    }

    {
        // A border-only SHR row carries the left shift. The next active
        // line reverses it using the remaining phase, not a fresh full step.
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_SHR, 0);
        pll_line(sb, VM_BORDER_COLOR, 0x0F);
        pll_line(sb, VM_LORES, 0xFF);
        render(rgb, sb, 1, 5);
        expect_white(3, 176, 640, 112, "SHR border settling");
        if (frame.line(3)[1039] != PLL_BLACK || frame.line(4)[910] != SENTINEL)
            fail("SHR border shift changed the row length");
        expect_white(4, 175, 560, 98, "reversal after border-only row");
    }

    {
        // SPLIT switches to TEXT40 on line 188, then paints its flag entirely
        // with border writes starting seven lines later, before active X.
        VideoScannerIIgs scanner(ctx.mmu);
        scanner.initialize();
        scanner.set_shr();
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        for (int y = 195; y <= 209; ++y) std::fill_n(frame.line(y + 1), W, SENTINEL);
        for (int y = 0; y <= 210; ++y) {
            for (int h = 0; h < 65; ++h) {
                if (y == 188 && h == 9) scanner.reset_shr();
                if (y >= 195) {
                    if (h == 6) scanner.set_border_color(0);
                    if (h == 23) scanner.set_border_color(2);
                    if (h == 39) scanner.set_border_color(15);
                    if (h == 55) scanner.set_border_color(1);
                }
                scanner.video_cycle();
                if (y == 195 && h == 24) rgb.generate_frame(scanner.get_frame_scan());
            }
        }
        rgb.generate_frame(scanner.get_frame_scan());
        for (int y = 195; y <= 209; ++y) {
            const int shift = std::lround(560 * kTestPllAmp * std::pow(kTestPllDecay, y - 188));
            const RGBA_t *row = frame.line(y + 1);
            expect_white(y + 1, 26 * 14 + shift, 16 * 14, 16 * 14, "SPLIT flag");
            const int blue = 10 * 14 + shift;
            if (row[blue - 1] != PLL_BLACK || row[blue] != AppleIIgs::TEXT_COLORS[2])
                fail("SPLIT left border did not move with the stripes");
            if (row[909] != PLL_BLACK || row[910] != SENTINEL)
                fail("SPLIT border shift changed the row length");
        }
    }

    {
        VideoScanGenerator_RGB on(ctx.rom_iie, true, &frame);
        VideoScanGenerator_RGB off(ctx.rom_iie, true, &frame);
        on.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_LORES, 0xFF);
        render(off, sb, 1, 2);
        std::vector<RGBA_t> saved(frame.line(1), frame.line(1) + W);
        saved.insert(saved.end(), frame.line(2), frame.line(2) + W);
        render(on, sb, 1, 2);
        if (!std::equal(saved.begin(), saved.begin() + W, frame.line(1))
            || !std::equal(saved.begin() + W, saved.end(), frame.line(2)))
            fail("steady legacy changed by the PLL");
    }

    {
        VideoScanGenerator_RGB on(ctx.rom_iie, true, &frame);
        VideoScanGenerator_RGB off(ctx.rom_iie, true, &frame);
        on.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_SHR, 0);
        pll_line(sb, VM_SHR, 0);
        render(off, sb, 1, 2);
        std::vector<RGBA_t> settled(frame.line(2), frame.line(2) + W);
        render(on, sb, 1, 2);
        if (!std::equal(settled.begin(), settled.end(), frame.line(2)))
            fail("steady SHR line changed by the PLL");
    }

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_SHR, 0);
        render(rgb, sb, 1, 3);
        int width = 0;
        if (pll_run(frame.line(2), PLL_WHITE, &width) != 168 || width != 640)
            fail("disabled PLL did not keep the 14-dot prefix");
    }

    {
        VideoScanGenerator_RGB whole(ctx.rom_iie, true, &frame);
        VideoScanGenerator_RGB split(ctx.rom_iie, true, &frame);
        whole.set_pll_enabled(true);
        split.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        pll_line(sb, VM_LORES, 0xFF);
        const size_t legacy_end = sb.s.size();
        pll_line(sb, VM_SHR, 0);
        const size_t prefix_end = legacy_end + 1 + 12; // HSYNC plus six blank and six border
        const size_t trail = sb.s.size() - 3;
        render(whole, sb, 1, 3);
        std::vector<RGBA_t> want(frame.line(1), frame.line(1) + W);
        want.insert(want.end(), frame.line(2), frame.line(2) + W);

        auto play = [&](VideoScanGenerator_RGB &rgb, size_t cut) {
            for (int y = 1; y <= 3; ++y) std::fill_n(frame.line(y), W, SENTINEL);
            auto a = std::make_unique<ScanBuffer>();
            auto b = std::make_unique<ScanBuffer>();
            load_span(sb.s, a.get(), 0, cut);
            load_span(sb.s, b.get(), cut, sb.s.size());
            rgb.generate_frame(a.get());
            rgb.generate_frame(b.get());
            return std::equal(want.begin(), want.begin() + W, frame.line(1))
                && std::equal(want.begin() + W, want.end(), frame.line(2));
        };
        if (!play(split, prefix_end)) fail("split before active video moved the join");
        VideoScanGenerator_RGB late(ctx.rom_iie, true, &frame);
        late.set_pll_enabled(true);
        if (!play(late, trail)) fail("split during trailing blank changed the line");
    }

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_palette(sb);
        sb.hsync();
        for (int i = 0; i < 6; ++i) sb.data(VM_BLANK, 0, 0);
        for (int i = 0; i < 6; ++i) sb.data(VM_BORDER_COLOR, 0, 0x01);
        sb.data(VM_SHR_MODE, 0, 0);
        pll_palette(sb);
        for (int i = 0; i < 20; ++i) sb.data(VM_LORES, 0, 0x0D);
        for (int i = 0; i < 20; ++i) sb.data(VM_SHR, 0, 0);
        for (int i = 0; i < 7; ++i) sb.data(VM_BORDER_COLOR, 0, 0x01);
        for (int i = 0; i < 6; ++i) sb.data(VM_BLANK, 0, 0);
        render(rgb, sb, 1, 2);
        int yellow_w = 0;
        const int yellow_x = pll_run(frame.line(1), PLL_YELLOW, &yellow_w);
        int white_w = 0;
        const int white_x = pll_run(frame.line(1), PLL_WHITE, &white_w);
        if (yellow_x != 168 || yellow_w != 280 || white_x != 448 || white_w != 320) {
            failures++;
            printf("\n  FAIL mid-line: yellow %d/%d white %d/%d", yellow_x, yellow_w, white_x, white_w);
        }

        StreamBuilder partial;
        partial.hsync();
        for (int i = 0; i < 3; ++i) partial.data(VM_BLANK, 0, 0);
        partial.data(VM_LORES, 0, 0x0D);
        VideoScanGenerator_RGB late(ctx.rom_iie, true, &frame);
        late.set_pll_enabled(true);
        render(late, partial, 1, 2);
        int partial_w = 0;
        if (pll_run(frame.line(1), PLL_YELLOW, &partial_w) != 42)
            fail("partial prefix was rebased");
    }

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_SHR, 0);
        sb.vsync();
        for (int i = 0; i < 29; ++i) sb.hsync();
        auto buf = std::make_unique<ScanBuffer>();
        sb.load(buf.get());
        rgb.generate_frame(buf.get());
        if (!near(rgb.pll_phase(), -kTestPllAmp)) fail("VSYNC cleared or decayed the PLL");
        rgb.generate_frame(buf.get());
        if (!near(rgb.pll_phase(), -kTestPllAmp * std::pow(kTestPllDecay, 29)))
            fail("VSYNC split did not continue the same PLL");

        rgb.set_pll_pal(true);
        rgb.reset_pll();
        rgb.set_pll_enabled(true);
        sb.load(buf.get());
        rgb.generate_frame(buf.get());
        rgb.generate_frame(buf.get());
        if (!near(rgb.pll_phase(), -kTestPllAmp * std::pow(kTestPllDecay, 79)))
            fail("PAL gap did not decay the omitted lines");
    }

    {
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        rgb.set_pll_enabled(true);
        StreamBuilder sb;
        pll_line(sb, VM_LORES, 0xFF);
        pll_line(sb, VM_TEXT40, 'A');
        sb.hsync();
        for (int i = 0; i < 65; ++i) sb.data(VM_BLANK, 0, 0);
        pll_line(sb, VM_LORES, 0xFF);
        render(rgb, sb, 1, 4);
        if (rgb.pll_phase() != 0.0 || !rgb.pll_initialized())
            fail("same-clock mode or a blank line stepped the PLL");

        StreamBuilder step;
        pll_line(step, VM_LORES, 0xFF);
        pll_line(step, VM_SHR, 0);
        for (int i = 0; i < 16; ++i) step.hsync();
        render(rgb, step, 1, 20);
        const double residual = rgb.pll_phase();
        if (residual == 0.0 || std::lround(residual * 640.0) != 0)
            fail("fractional residual was lost when the dot shift rounded to zero");
        if (!near(residual, -kTestPllAmp * std::pow(kTestPllDecay, 16)))
            fail("exponential decay mismatch");

        const double held = residual;
        rgb.set_pll_hold(true);
        StreamBuilder more;
        for (int i = 0; i < 8; ++i) more.hsync();
        render(rgb, more, 1, 10);
        rgb.set_pll_hold(false);
        if (rgb.pll_phase() != held) fail("debugger repaint advanced the PLL");

        rgb.reset_pll();
        if (rgb.pll_phase() != 0.0 || rgb.pll_initialized()) fail("reset did not clear the PLL");
        rgb.set_pll_enabled(false);
        render(rgb, step, 1, 20);
        rgb.set_pll_enabled(true);
        if (rgb.pll_phase() != 0.0 || rgb.pll_initialized())
            fail("disabling the PLL did not clear it");
    }

    printf("%s\n", failures == before ? "ok" : "");
    check_rgb_mode_switches(ctx, frame);
    check_packed_rgb(ctx, frame);
}

void check_bounds(Context &ctx) {
    printf("%-44s ", "bounds: >40 scans per line, >192 lines");
    int before = failures;

    VideoScanGenerator_Comp vsgc(ctx.rom_iie, false, nullptr);
    vsgc.set_display_shift(true);
    struct Capture : Render {
        void render_lines(const FrameBits &, RGBA_t *, uint32_t) override {}
    } capture;
    vsgc.set_render(&capture);

    StreamBuilder sb;
    sb.hsync();
    for (int i = 0; i < 60; i++) sb.data(VM_HIRES, 0, 0x7F);  // line 0: 60 scans of all-ones
    sb.hsync();
    for (int i = 0; i < 40; i++) sb.data(VM_HIRES, 0, 0x00);  // line 1: all zeros
    for (int y = 2; y < 230; y++) {                            // run past the visible lines
        sb.hsync();
        for (int i = 0; i < 45; i++) sb.data(VM_DHIRES, 0x7F, 0x7F);
    }
    sb.vsync();

    auto buf = std::make_unique<ScanBuffer>();
    sb.load(buf.get());
    vsgc.generate_frame(buf.get());
    const FrameBits *bits = vsgc.get_frame_bits();

    // Line 0, phase 0 with shift: data starts at dot 7 and every dot through 575 is set.
    const uint32_t *l0 = bits->line(0);
    if (l0[0] != 0xFFFFFF80u || l0[17] != 0xFFFFFFFFu) {
        failures++;
        printf("\n  FAIL line 0 words: [0]=%08X [17]=%08X\n", l0[0], l0[17]);
    }
    const uint32_t *l1 = bits->line(1);
    for (uint32_t w = 0; w < FrameBits::DOT_WORDS; w++) {
        if (l1[w] != 0) {
            failures++;
            printf("\n  FAIL line 1 word %u = %08X (overrun from line 0)\n", w, l1[w]);
            break;
        }
    }
    // Cold killer: the first 12 burst lines stay mono; color starts on line 12.
    if (bits->line_start(1) != 7 || bits->colorburst(1) != 0 || bits->phase_offset(1) != 0) {
        failures++;
        printf("\n  FAIL line 1 mode word %08X\n", l1[FrameBits::DOT_WORDS]);
    }
    if (bits->colorburst(11) != 0 || bits->colorburst(12) != 1) {
        failures++;
        printf("\n  FAIL on-delay colorburst line11=%u line12=%u\n", bits->colorburst(11), bits->colorburst(12));
    }
    const uint32_t *l191 = bits->line(191);
    if (l191[17] != 0xFFFFFFFFu || bits->line_start(191) != 0 || bits->phase_offset(191) != 1) {
        failures++;
        printf("\n  FAIL line 191 [17]=%08X mode %08X\n", l191[17], l191[FrameBits::DOT_WORDS]);
    }
    printf("%s\n", failures == before ? "ok" : "");
}

void check_geometry(Context &ctx) {
    // IIe: 80-column output reaches columns 161..167; 40-column output reaches 721..727.
    std::vector<RGBA_t> out;
    int before = failures;

    Scenario t80{ "geometry: IIe TEXT80 uses 161..167", SC_IIE, [](VideoScannerII *s) { s->set_text(); s->set_80col(); }, nullptr, false, 2 };
    run_scenario(ctx, t80, 101, &out);
    if (count_nonblack(out, 161, 167) == 0) { failures++; printf("  FAIL no 80-column output in 161..167\n"); }
    if (count_nonblack(out, 721, 727) != 0) { failures++; printf("  FAIL 80-column output in 721..727\n"); }

    Scenario t40{ "geometry: IIe TEXT40 uses 721..727", SC_IIE, [](VideoScannerII *s) { s->set_text(); }, nullptr, false, 2 };
    run_scenario(ctx, t40, 102, &out);
    if (count_nonblack(out, 721, 727) == 0) { failures++; printf("  FAIL no 40-column output in 721..727\n"); }
    if (count_nonblack(out, 161, 167) != 0) { failures++; printf("  FAIL 40-column output in 161..167\n"); }

    Scenario gs{ "geometry: IIgs TEXT80 stays in 168..727", SC_IIGS, [](VideoScannerII *s) { s->set_text(); s->set_80col(); }, nullptr, false, 2 };
    run_scenario(ctx, gs, 103, &out);
    if (out[35 * W + 167] != SENTINEL || out[35 * W + 728] != SENTINEL) { failures++; printf("  FAIL IIgs wrote outside 168..727\n"); }
    if (count_nonblack(out, 168, 174) == 0) { failures++; printf("  FAIL IIgs no output at 168..174\n"); }

    Scenario ii{ "geometry: II HIRES stays in 168..727", SC_II, [](VideoScannerII *s) { s->set_graf(); s->set_hires(); }, nullptr, false, 2 };
    run_scenario(ctx, ii, 104, &out);
    if (out[100 * W + 167] != SENTINEL || out[100 * W + 728] != SENTINEL) { failures++; printf("  FAIL II wrote outside 168..727\n"); }
    if (failures == before) printf("%-44s ok\n", "geometry checks");
}

std::vector<Scenario> scenarios() {
    using S = VideoScannerII;
    std::vector<Scenario> v;
    auto add = [&](const char *name, ScannerKind k, std::function<void(S *)> setup, bool dmono = false) {
        v.push_back({ name, k, setup, nullptr, dmono, 32 });
    };

    for (ScannerKind k : { SC_II, SC_IIE, SC_IIGS }) {
        add("TEXT40", k, [](S *s) { s->set_text(); });
        add("LORES", k, [](S *s) { s->set_graf(); s->set_lores(); });
        add("LORES mixed", k, [](S *s) { s->set_graf(); s->set_lores(); s->set_mixed(); });
        add("HIRES", k, [](S *s) { s->set_graf(); s->set_hires(); });
        add("HIRES mixed page 2", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_mixed(); s->set_page_2(); });
    }
    for (ScannerKind k : { SC_IIE, SC_IIGS }) {
        add("TEXT40 altcharset", k, [](S *s) { s->set_text(); s->set_altchrset(); });
        add("TEXT80", k, [](S *s) { s->set_text(); s->set_80col(); });
        add("TEXT80 altcharset", k, [](S *s) { s->set_text(); s->set_80col(); s->set_altchrset(); });
        add("LORES mixed 80", k, [](S *s) { s->set_graf(); s->set_lores(); s->set_mixed(); s->set_80col(); });
        add("HIRES mixed 80", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_mixed(); s->set_80col(); });
        add("DLORES", k, [](S *s) { s->set_graf(); s->set_lores(); s->set_80col(); s->set_dblres(); });
        add("DLORES mixed", k, [](S *s) { s->set_graf(); s->set_lores(); s->set_80col(); s->set_dblres(); s->set_mixed(); });
        add("DHIRES", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); });
        add("DHIRES mixed", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); s->set_mixed(); });
        add("DHIRES dhgr_mono_mode", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); }, true);
        add("LORES_7M (dblres, 40 col)", k, [](S *s) { s->set_graf(); s->set_lores(); s->set_dblres(); });
        add("HIRES_NOSHIFT (dblres, 40 col)", k, [](S *s) { s->set_graf(); s->set_hires(); s->set_dblres(); });
    }

    // IIe screens mixing 40- and 80-column lines: flip 80COL every 8 lines.
    for (ScannerKind k : { SC_IIE, SC_IIGS }) {
        v.push_back({ "TEXT 40/80 alternating every 8 lines", k,
            [](S *s) { s->set_text(); },
            [](S *s, uint32_t c, std::mt19937 &) {
                if (c % 65 == 0) {
                    uint32_t line = c / 65;
                    if (line % 16 == 0) s->set_80col();
                    else if (line % 16 == 8) s->reset_80col();
                }
            }, false, 32 });
        v.push_back({ "HIRES/TEXT80 mixed, 80COL flips per line", k,
            [](S *s) { s->set_graf(); s->set_hires(); s->set_mixed(); },
            [](S *s, uint32_t c, std::mt19937 &) {
                if (c % 65 == 3) {
                    if ((c / 65) & 1) s->set_80col(); else s->reset_80col();
                }
            }, false, 32 });
    }

    // Random mid-line switch churn, including mid-line mode and column changes.
    for (ScannerKind k : { SC_II, SC_IIE, SC_IIGS }) {
        v.push_back({ "random switch churn", k, nullptr,
            [k](S *s, uint32_t, std::mt19937 &rng) {
                if (rng() % 97 != 0) return;
                bool on = rng() & 1;
                uint32_t which = rng() % ((k == SC_II) ? 4 : 7);
                switch (which) {
                    case 0: on ? s->set_graf() : s->set_text(); break;
                    case 1: on ? s->set_hires() : s->set_lores(); break;
                    case 2: on ? s->set_mixed() : s->set_full(); break;
                    case 3: on ? s->set_page_2() : s->set_page_1(); break;
                    case 4: s->set_80col_f(on); break;
                    case 5: s->set_dblres_f(on); break;
                    case 6: s->set_altchrset_f(on); break;
                }
            }, false, 64 });
    }
    return v;
}

// ---- GS Composite (IIgs RGB -> composite encoder -> decoder) ----

using LineInfo = VideoScanGenerator_RGB::LineInfo;

void gs_fail(const char *what) { failures++; printf("\n  FAIL %s", what); }

int luma8(RGBA_t c) { return (int)std::lround(0.299 * c.r + 0.587 * c.g + 0.114 * c.b); }
int chroma_span(RGBA_t c) { return std::max({ c.r, c.g, c.b }) - std::min({ c.r, c.g, c.b }); }

void check_gscomposite_image(Context &ctx) {
    printf("%-44s ", "gscomposite: round trip, luma, black/white");
    int before = failures;
    Gpu &gpu = *ctx.gpu;
    std::vector<RGBA_t> img(W * H), out(W * H);
    LineInfo burst14[H], burst16[H], mono14[H];
    for (uint32_t y = 0; y < H; y++) { burst14[y] = { 1, 0 }; burst16[y] = { 1, 1 }; mono14[y] = { 0, 0 }; }
    const uint32_t cx = 455, cy = 130;

    const RGBA_t colors[] = {
        RGBA_t::make(0xFF, 0x00, 0x00, 0xFF), RGBA_t::make(0x00, 0xFF, 0x00, 0xFF), RGBA_t::make(0x00, 0x00, 0xFF, 0xFF),
        RGBA_t::make(0xFF, 0xFF, 0x00, 0xFF), RGBA_t::make(0x00, 0xFF, 0xFF, 0xFF), RGBA_t::make(0xFF, 0x00, 0xFF, 0xFF),
        RGBA_t::make(0xFF, 0x66, 0x00, 0xFF), RGBA_t::make(0x66, 0x55, 0xBB, 0xFF), RGBA_t::make(0x88, 0x88, 0x88, 0xFF),
        RGBA_t::make(0x11, 0xDD, 0x00, 0xFF), RGBA_t::make(0x44, 0x22, 0x00, 0xFF), RGBA_t::make(0xCC, 0xCC, 0xFF, 0xFF),
    };
    int worst = 0, worst_luma = 0;
    for (RGBA_t c : colors) {
        std::fill(img.begin(), img.end(), c);
        for (const LineInfo *li : { burst14, burst16 }) {
            if (!gpu.gs_image(img, li, false, out)) { gs_fail("readback"); return; }
            for (uint32_t x = cx - 40; x < cx + 40; x++) worst = std::max(worst, channel_diff(out[cy * W + x], c));
        }
        if (!gpu.gs_image(img, mono14, false, out)) { gs_fail("readback"); return; }
        for (uint32_t x = cx - 40; x < cx + 40; x++) {
            RGBA_t p = out[cy * W + x];
            if (p.r != p.g || p.g != p.b) { gs_fail("burst-off line is not gray"); break; }
            worst_luma = std::max(worst_luma, std::abs(p.r - luma8(c)));
        }
        // force_mono on a burst line matches the burst-off line.
        std::vector<RGBA_t> forced(W * H);
        if (!gpu.gs_image(img, burst14, true, forced)) { gs_fail("readback"); return; }
        if (forced[cy * W + cx] != out[cy * W + cx]) gs_fail("force_mono differs from burst-off");
    }
    if (worst > 8) { char b[96]; snprintf(b, sizeof b, "solid color round trip off by %d", worst); gs_fail(b); }
    if (worst_luma > 8) { char b[96]; snprintf(b, sizeof b, "burst-off luma off by %d", worst_luma); gs_fail(b); }

    for (RGBA_t c : { RGBA_t::make(0, 0, 0, 0xFF), RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF) }) {
        std::fill(img.begin(), img.end(), c);
        for (const LineInfo *li : { burst14, burst16, mono14 }) {
            if (!gpu.gs_image(img, li, false, out)) { gs_fail("readback"); return; }
            for (uint32_t x = 20; x < W - 20; x++) {
                if (out[cy * W + x] != c) {
                    char b[96]; snprintf(b, sizeof b, "%s not exact at x=%u: %08X", c.r ? "white" : "black", x, out[cy * W + x].rgba);
                    gs_fail(b); break;
                }
            }
        }
    }
    printf("%s(round trip max %d, luma max %d)\n", failures == before ? "ok " : "\n  ", worst, worst_luma);

    // SHR 640-mode-like dot pattern near the subcarrier shows chroma; a solid fill of the same
    // average does not; burst off shows none.
    printf("%-44s ", "gscomposite: 16-dot pattern chroma");
    before = failures;
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++)
            img[y * W + x] = ((x >> 1) & 1) ? RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF) : RGBA_t::make(0, 0, 0, 0xFF);
    int pat_chroma = 0, mono_chroma = 0, solid_chroma = 0;
    if (!gpu.gs_image(img, burst16, false, out)) { gs_fail("readback"); return; }
    for (uint32_t x = cx - 40; x < cx + 40; x++) pat_chroma = std::max(pat_chroma, chroma_span(out[cy * W + x]));
    if (!gpu.gs_image(img, mono14, false, out)) { gs_fail("readback"); return; }
    for (uint32_t x = cx - 40; x < cx + 40; x++) mono_chroma = std::max(mono_chroma, chroma_span(out[cy * W + x]));
    std::fill(img.begin(), img.end(), RGBA_t::make(0x80, 0x80, 0x80, 0xFF));
    if (!gpu.gs_image(img, burst16, false, out)) { gs_fail("readback"); return; }
    for (uint32_t x = cx - 40; x < cx + 40; x++) solid_chroma = std::max(solid_chroma, chroma_span(out[cy * W + x]));
    if (pat_chroma < 32) gs_fail("dot pattern shows no chroma");
    if (solid_chroma > 4) gs_fail("solid gray shows chroma");
    if (mono_chroma != 0) gs_fail("burst-off dot pattern shows chroma");
    // Burst off is the per-pixel luma: single-pixel detail stays sharp.
    for (uint32_t y = 0; y < H; y++)
        for (uint32_t x = 0; x < W; x++)
            img[y * W + x] = (x & 1) ? RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF) : RGBA_t::make(0, 0, 0, 0xFF);
    if (!gpu.gs_image(img, mono14, false, out)) { gs_fail("readback"); return; }
    for (uint32_t x = 0; x < W; x++) {
        if (channel_diff(out[cy * W + x], img[cy * W + x]) > 1) { gs_fail("burst-off 1-pixel pattern is not sharp"); break; }
    }
    printf("%s(pattern %d, solid %d, burst off %d)\n", failures == before ? "ok " : "\n  ", pat_chroma, solid_chroma, mono_chroma);
}

// RGB generator: one synthetic frame of border scans (65 per line, 14 dots each).
// Line 50 is TEXT40, line 60 LORES; line 100 switches border black -> white at scan k.
std::vector<Scan_t> gs_border_frame(uint32_t k, uint8_t border) {
    StreamBuilder sb;
    for (uint32_t y = 0; y < H; y++) {
        if (y) sb.hsync();
        for (uint32_t c = 0; c < 65; c++) {
            if (y == 50 && c >= 25 && c < 65) sb.data(VM_TEXT40, 0, 0xA0);
            else if (y == 60 && c >= 25 && c < 65) sb.data(VM_LORES, 0, 0x11);
            else if (y == 100) sb.data(VM_BORDER_COLOR, 0, c < k ? 0x00 : 0x0F);
            else sb.data(VM_BORDER_COLOR, 0, border);
        }
    }
    sb.vsync();
    return sb.s;
}

void check_partial_upload(Context &ctx) {
    Gpu &gpu = *ctx.gpu;
    FrameVSG frame(gpu.renderer);
    VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
    auto buf = std::make_unique<ScanBuffer>();
    std::vector<RGBA_t> pixels(W * H);
    auto drain = [&](uint8_t color) {
        buf->push({VM_LORES, 0, color, 0, 0});
        return rgb.generate_frame(buf.get()) == ScanResult::BUFFER_EMPTY &&
               frame.upload() && gpu.copy_readback(frame.get_texture(), pixels);
    };
    buf->push({VM_HSYNC, 0, 0, 0, 0});
    const auto black = RGBA_t::make(0, 0, 0);
    bool ok = drain(0x11) && pixels[W] != black && pixels[W + 14] == black;
    const auto first = pixels[W];
    ok = ok && drain(0x22) && pixels[W] == first && pixels[W + 13] == first &&
         pixels[W + 14] != first && pixels[W + 14] != black &&
         pixels[W + 27] == pixels[W + 14] && pixels[W + 28] == black;
    printf("%-44s %s\n", "RGB: partial scan across two uploads", ok ? "ok" : "FAIL");
    if (!ok) ++failures;
}

void check_gscomposite_rgb(Context &ctx) {
    printf("%-44s ", "gscomposite: RGB line info, border, MONOCOLOR");
    int before = failures;
    Gpu &gpu = *ctx.gpu;
    FrameVSG frame(gpu.renderer);
    VideoScanGenerator_RGB vsgr(ctx.rom_iie, true, &frame);
    vsgr.set_composite_encode(true);
    auto buf = std::make_unique<ScanBuffer>();
    std::vector<RGBA_t> rgb(W * H), out(W * H);

    auto run = [&](uint32_t k, uint8_t border) {
        buf->clear();
        for (const Scan_t &s : gs_border_frame(k, border)) buf->push(s);
        vsgr.generate_frame(buf.get());
        if (!frame.upload()) gs_fail(SDL_GetError());
    };

    // Colorburst follows the line's mode; border-only lines keep the last value.
    run(30, 0x01);
    const LineInfo *li = vsgr.get_line_info();
    if (li[50].burst != 0) gs_fail("TEXT40 line has colorburst");
    if (li[60].burst != 1) gs_fail("LORES line has no colorburst");
    if (li[61].burst != 1 || li[49].burst != 1) gs_fail("border line burst not carried from LORES");
    if (li[51].burst != 0) gs_fail("border line burst not carried from TEXT40");
    for (uint32_t y = 0; y < H; y++) if (li[y].clock16) { gs_fail("14-dot line marked 16-dot"); break; }

    // Border change at scan k lands at dot 14k in the RGB frame and in the decoded luma.
    int first_x[2] = { -1, -1 };
    for (int i = 0; i < 2; i++) {
        uint32_t k = 30 + i;
        run(k, 0x01);
        if (!gpu.copy_readback(frame.get_texture(), rgb)) { gs_fail("readback"); return; }
        for (uint32_t x = 0; x < W; x++) {
            if (rgb[100 * W + x].r != 0) {
                if (x != 14 * k) { char b[96]; snprintf(b, sizeof b, "RGB border change at %u, expected %u", x, 14 * k); gs_fail(b); }
                break;
            }
        }
        if (!gpu.gs_readback(frame.get_texture(), vsgr.get_line_info(), false, out)) { gs_fail("readback"); return; }
        for (uint32_t x = 0; x < W; x++) if (luma8(out[100 * W + x]) >= 128) { first_x[i] = (int)x; break; }
        if (std::abs(first_x[i] - (int)(14 * k)) > 1) {
            char b[96]; snprintf(b, sizeof b, "decoded border change at %d, expected %u", first_x[i], 14 * k); gs_fail(b);
        }
    }
    if (first_x[1] - first_x[0] != 14) gs_fail("decoded border change does not move 14 dots per cycle");

    // MONOCOLOR: no colorburst anywhere, and the RGB frame keeps its color (no pre-gray).
    vsgr.set_mono_mode(true);
    run(30, 0x01);
    for (uint32_t y = 0; y < H; y++) if (li[y].burst) { gs_fail("MONOCOLOR line has colorburst"); break; }
    if (!gpu.copy_readback(frame.get_texture(), rgb)) { gs_fail("readback"); return; }
    RGBA_t bc = rgb[20 * W + 455];
    if (bc.r == bc.g && bc.g == bc.b) gs_fail("MONOCOLOR pre-grayed the RGB frame in composite_encode");
    if (!gpu.gs_readback(frame.get_texture(), li, false, out)) { gs_fail("readback"); return; }
    RGBA_t dc = out[20 * W + 455];
    if (dc.r != dc.g || dc.g != dc.b) gs_fail("MONOCOLOR decode is not gray");
    // Without composite_encode (GS RGB), MONOCOLOR pre-grays as before.
    vsgr.set_composite_encode(false);
    run(30, 0x01);
    if (!gpu.copy_readback(frame.get_texture(), rgb)) { gs_fail("readback"); return; }
    bc = rgb[20 * W + 455];
    if (bc.r != bc.g || bc.g != bc.b) gs_fail("MONOCOLOR without composite_encode is not gray");
    printf("%s\n", failures == before ? "ok" : "");
}

// Issue #217: hires from VBL end, text at line 100, hires again next frame.
// Lines 0-11 stay mono (on delay; hardware shows 0-5, see AppleColorKiller).
// Lines 12-191 stay color, including the text after the switch (off hold).
// The hold expires in VBL, so the next frame's top lines are mono again.
void check_colorburst_latency(Context &ctx) {
    printf("%-44s ", "AppleColor colorburst on/off latency");
    fflush(stdout);
    int before = failures;

    VideoScannerII *scanner = make_scanner(SC_IIE, ctx.mmu);
    VideoScanGenerator_Comp vsgc(ctx.rom_iie, false, nullptr);
    vsgc.set_display_shift(true);
    struct Capture : Render {
        void render_lines(const FrameBits &, RGBA_t *, uint32_t) override {}
    } capture;
    vsgc.set_render(&capture);

    auto check = [&](const char *which) {
        const FrameBits *bits = vsgc.get_frame_bits();
        for (uint32_t y = 0; y < FrameBits::LINES; y++) {
            const uint32_t want = (y < 12) ? 0u : 1u;
            if (bits->colorburst(y) != want) {
                failures++;
                printf("\n  FAIL %s line %u colorburst %u, expected %u\n",
                       which, y, bits->colorburst(y), want);
                return;
            }
        }
    };

    for (int frame = 0; frame < 2; frame++) {
        for (uint32_t c = 0; c < CYCLES_PER_FRAME; c++) {
            const uint32_t line = c / 65;
            const uint32_t hc = c % 65;
            scanner->video_cycle();
            if (hc == 0 && line == 0) {
                scanner->set_graf();
                scanner->set_hires();
            } else if (hc == 0 && line == 100) {
                scanner->set_text();
            }
        }
        vsgc.generate_frame(scanner->get_frame_scan());
        check(frame == 0 ? "switch frame" : "next frame");
    }
    delete scanner;
    printf("%s\n", failures == before ? "ok" : "");
}

// Issue #223: VIDSYNC phases on a real IIe + AppleColor monitor. Text, with a
// 32-line box (lines 80-111) whose HBL graphics pulse runs through horz 14 + phase.
// The monitor gates horz 15-16, so phase 0 never shows color, phase 1 gives one
// gated cycle, and phases 2-4 give two (they look the same on hardware).
void check_colorburst_partial(Context &ctx) {
    printf("%-44s ", "AppleColor partial burst window");
    fflush(stdout);
    int before = failures;
    constexpr uint32_t BOX_TOP = 80, BOX_LINES = 32;

    // first color line, first mono line after it (0, 0 = never color)
    struct Expect { uint32_t phase, on, off; };
    const Expect cases[] = {
        { 0, 0, 0 },
        { 1, BOX_TOP + 24, 125 },
        { 2, BOX_TOP + 12, 151 },
        { 3, BOX_TOP + 12, 151 },
        { 4, BOX_TOP + 12, 151 },
    };

    for (const Expect &e : cases) {
        VideoScannerII *scanner = make_scanner(SC_IIE, ctx.mmu);
        VideoScanGenerator_Comp vsgc(ctx.rom_iie, false, nullptr);
        vsgc.set_display_shift(true);
        struct Capture : Render {
            void render_lines(const FrameBits &, RGBA_t *, uint32_t) override {}
        } capture;
        vsgc.set_render(&capture);
        scanner->set_hires();

        for (int frame = 0; frame < 2; frame++) {
            for (uint32_t c = 0; c < CYCLES_PER_FRAME; c++) {
                const uint32_t line = c / 65;
                const uint32_t hc = c % 65;
                scanner->video_cycle();
                // VIDSYNC.S phase 0 stops before "frame" with H=63 last fetched.
                // LDY, backY, LDY, STA, STY, LDY, STY take 2-13+2+4+3+3+4
                // cycles modulo 65. The stores land at H=3 and H=13.
                // Phase shifts both writes. Graphics spans H=5..14 + phase.
                if (line >= BOX_TOP && line < BOX_TOP + BOX_LINES) {
                    if (hc == 3 + e.phase) scanner->set_graf();
                    else if (hc == 13 + e.phase) scanner->set_text();
                }
            }
            vsgc.generate_frame(scanner->get_frame_scan());
            const FrameBits *bits = vsgc.get_frame_bits();
            for (uint32_t y = 0; y < FrameBits::LINES; y++) {
                const uint32_t want = (y >= e.on && y < e.off) ? 1u : 0u;
                if (bits->colorburst(y) != want) {
                    failures++;
                    printf("\n  FAIL phase %u, frame %d line %u colorburst %u, expected %u\n",
                           e.phase, frame, y, bits->colorburst(y), want);
                    break;
                }
            }
        }
        delete scanner;
    }
    printf("%s\n", failures == before ? "ok" : "");
}

// Captures exactly one generate_frame worth of scans: everything after a VSYNC up to and including the next.
std::vector<Scan_t> capture_frame(Context &ctx, ScannerKind k, const std::function<void(VideoScannerII *)> &setup) {
    fill_ram(ctx.mmu, 7);
    VideoScannerII *scanner = make_scanner(k, ctx.mmu);
    setup(scanner);
    std::vector<Scan_t> all;
    for (uint32_t c = 0; c < CYCLES_PER_FRAME * 3; c++) {
        scanner->video_cycle();
        ScanBuffer *sb = scanner->get_frame_scan();
        while (sb->get_count()) all.push_back(sb->pull());
    }
    delete scanner;
    std::vector<size_t> vs;
    for (size_t i = 0; i < all.size(); i++) if (all[i].mode == VM_VSYNC) vs.push_back(i);
    return std::vector<Scan_t>(all.begin() + vs[0] + 1, all.begin() + vs[1] + 1);
}

void check_incremental_composite(Context &ctx) {
    using S = VideoScannerII;
    const int before = failures;
    auto buf = std::make_unique<ScanBuffer>();
    PackedOnly packed;

    // Drain one cell at a time. Three width changes cross a packed word
    // boundary and exercise both the provisional and committed dots.
    {
        FrameVSG frame;
        Monochrome560 mono;
        VideoScanGenerator_Comp gen(ctx.rom_iie, false, &frame);
        const auto *row = frame.line(35) + 161;
        auto half = [&](int n) {
            unsigned dots = 0;
            for (int d = 0; d < 7; ++d)
                if (row[7*n+d] == PLL_WHITE) dots |= 1u << d;
            return dots;
        };
        auto step = [&](Scan_t s) {
            buf->push(s);
            gen.generate_step(buf.get(), mono, false);
        };
        step({VM_DHIRES, 0x21, 0x52, 0, 0});
        step({VM_LORES, 0, 0xff, 0, 0});
        bool ok = half(0) == 0x21 && half(1) == 0x52 && half(2) == 0x52
               && half(3) == 0x7f && half(4) == 0x7f;
        step({VM_DHIRES, 0x12, 0x35, 0, 0});
        step({VM_LORES, 0, 0, 0, 0});
        ok &= half(3) == 0x7f && half(4) == 0x12 && half(5) == 0x35
           && half(6) == 0x35 && half(7) == 0 && half(8) == 0;
        if (!ok) { ++failures; printf("FAIL IIe half-cell alignment\n"); }
    }

    // A GPU-rendered frame has no CPU pixels. Reconstruct it on entry,
    // then reveal successive 14-dot cells across packed word boundaries.
    {
        FrameVSG frame;
        Monochrome560 mono;
        VideoScanGenerator_Comp gen(ctx.rom_iie, false, &frame);
        gen.set_render(&packed);
        for (int i = 0; i < 40; ++i) buf->push({VM_LORES, 0, 0xff, 0, 0});
        buf->push({VM_HSYNC, 0, 0, 0, 0});
        buf->push({VM_VSYNC, 0, 0, 0, 0});
        buf->push({VM_HSYNC, 0, 0, 0, 0});
        gen.generate_frame(buf.get());
        const auto *row = frame.line(35) + 168;
        bool ok = row[0] == PLL_BLACK && buf->get_count() == 1;
        ok &= gen.generate_step(buf.get(), mono);
        const auto dim = RGBA_t::make(127, 127, 127);
        for (int n = 1; n <= 40; ++n) {
            buf->push({VM_LORES, 0, 0xff, 0, 0});
            ok &= gen.generate_step(buf.get(), mono);
            ok &= !gen.generate_step(buf.get(), mono);
            for (int x = 0; x < 560; ++x)
                ok &= row[x] == (x < 14 * n ? PLL_WHITE : dim);
        }
        buf->push({VM_VSYNC, 0, 0, 0, 0});
        ok &= gen.generate_step(buf.get(), mono, false) && !buf->get_count();
        ok &= row[0] == PLL_WHITE && row[559] == PLL_WHITE;
        if (!ok) { ++failures; printf("FAIL composite packed entry or partial word\n"); }
    }

    const bool old_shift = ctx.ntsc->get_shift_enabled();
    auto check = [&](const char *name, ScannerKind kind, const std::function<void(S *)> &setup) {
        const auto scans = capture_frame(ctx, kind, setup);
        const bool shift = kind == SC_IIE;
        Monochrome560 mono(shift);
        ctx.ntsc->set_shift_enabled(shift);
        for (ScanlineRenderer *decoder : {static_cast<ScanlineRenderer *>(ctx.ntsc),
                                          static_cast<ScanlineRenderer *>(&mono)}) {
            FrameVSG full, stepped;
            auto *rom = kind == SC_II ? ctx.rom_ii : ctx.rom_iie;
            VideoScanGenerator_Comp ref(rom, false, &full), gen(rom, false, &stepped);
            ref.set_display_shift(shift);
            gen.set_display_shift(shift);
            ref.set_render(decoder);
            gen.set_render(&packed);
            load_span(scans, buf.get(), 0, scans.size());
            bool ok = ref.generate_frame(buf.get()) == ScanResult::VSYNC_REACHED;
            for (size_t i = 0; i + 1 < scans.size(); ++i) {
                buf->push(scans[i]);
                ok &= gen.generate_step(buf.get(), *decoder);
            }
            ok &= gen.get_h() == 52 && gen.get_v() == 262;
            ok &= !std::memcmp(full.data(), stepped.data(), W * H * sizeof(RGBA_t));
            ok &= !std::memcmp(ref.get_frame_bits()->words, gen.get_frame_bits()->words,
                               sizeof(FrameBits::words));
            buf->push(scans.back());
            ok &= gen.generate_step(buf.get(), *decoder);
            full.darken();
            ok &= gen.get_h() == 52 && gen.get_v() == 0;
            ok &= !std::memcmp(full.data(), stepped.data(), W * H * sizeof(RGBA_t));

            // Resume in the middle of a packed word. The GPU must receive
            // precisely the same bits as it would have in an uninterrupted run.
            const size_t cut = scans.size() / 2 + 3;
            load_span(scans, buf.get(), 0, cut);
            gen.generate_step(buf.get(), *decoder);
            load_span(scans, buf.get(), cut, scans.size());
            gen.generate_frame(buf.get());
            load_span(scans, buf.get(), 0, scans.size());
            ref.generate_frame(buf.get());
            ok &= !std::memcmp(ref.get_frame_bits()->words, gen.get_frame_bits()->words,
                               sizeof(FrameBits::words));
            if (!ok) {
                ++failures;
                printf("FAIL composite %s %s\n", name, decoder == &mono ? "mono" : "NTSC");
            }
        }
    };
    check("II LORES", SC_II, [](S *s) { s->set_graf(); s->set_lores(); });
    check("IIe TEXT80", SC_IIE, [](S *s) { s->set_text(); s->set_80col(); });
    check("IIe mixed HGR", SC_IIE, [](S *s) { s->set_graf(); s->set_hires(); s->set_mixed(); });
    check("IIe DHGR", SC_IIE, [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); });
    check("IIgs HGR", SC_IIGS, [](S *s) { s->set_graf(); s->set_hires(); });
    ctx.ntsc->set_shift_enabled(old_shift);
    printf("%-44s %s\n", "Composite: NTSC and mono single-command drains", failures == before ? "ok" : "FAIL");
}

double ns_now() {
    return (double)std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Measure generation through upload submission, plus completed offscreen draws
// in batches. A one-pixel readback fences each batch without window vsync.
bool bench_frame(Context &ctx, SDL_Renderer *renderer) {
    constexpr int batches = 31, frames = 24;
    FrameVSG frame(renderer);
    SDL_Texture *target = SDL_CreateTexture(renderer, PIXEL_FORMAT, SDL_TEXTUREACCESS_TARGET, W, H);
    if (!target || !SDL_SetRenderTarget(renderer, target) ||
        !SDL_SetTextureBlendMode(frame.get_texture(), SDL_BLENDMODE_NONE)) return false;
    auto buf = std::make_unique<ScanBuffer>();
    for (bool shr : {false, true}) {
        const auto scans = capture_frame(ctx, shr ? SC_IIGS : SC_IIE, [shr](VideoScannerII *s) {
            if (shr) s->set_shr();
            else { s->set_graf(); s->set_hires(); }
        });
        VideoScanGenerator_RGB rgb(ctx.rom_iie, true, &frame);
        VideoScanGenerator_Comp comp(ctx.rom_iie, false, &frame);
        comp.set_render(ctx.ntsc);
        VideoScanGeneratorIntf *generator = shr ? static_cast<VideoScanGeneratorIntf *>(&rgb) : &comp;
        std::vector<double> submit, completed;
        for (int batch = -3; batch < batches; ++batch) {
            const double start = ns_now();
            double cpu = 0;
            for (int i = 0; i < frames; ++i) {
                for (const auto &sample : scans) buf->push(sample);
                const double t = ns_now();
                generator->generate_frame(buf.get());
                if (!frame.upload()) return false;
                cpu += ns_now() - t;
                if (!SDL_RenderTexture(renderer, frame.get_texture(), nullptr, nullptr)) return false;
            }
            SDL_Rect pixel{320, 120, 1, 1};
            SDL_Surface *readback = SDL_RenderReadPixels(renderer, &pixel);
            if (!readback) return false;
            SDL_DestroySurface(readback);
            if (batch >= 0) {
                submit.push_back(cpu / frames / 1000);
                completed.push_back((ns_now() - start) / frames / 1000);
            }
        }
        std::sort(submit.begin(), submit.end());
        std::sort(completed.begin(), completed.end());
        printf("FrameVSG %s %s (%dx%d frames): median us/frame gen+upload %.2f, full batch %.2f\n",
               SDL_GetRendererName(renderer), shr ? "IIgs SHR" : "IIe CPU NTSC", batches, frames,
               submit[batches/2], completed[batches/2]);
    }
    SDL_SetRenderTarget(renderer, nullptr);
    SDL_DestroyTexture(target);
    return true;
}

int run_frame_bench(Context &ctx, const char *driver) {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 2;
    SDL_Window *window = SDL_CreateWindow("FrameVSG benchmark", W, H, SDL_WINDOW_HIDDEN);
    SDL_Renderer *renderer = window ? SDL_CreateRenderer(window, driver) : nullptr;
    bool ok = renderer && bench_frame(ctx, renderer);
    if (!ok) fprintf(stderr, "FrameVSG benchmark failed: %s\n", SDL_GetError());
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return ok ? 0 : 1;
}

void bench(Context &ctx) {
    using S = VideoScannerII;
    struct B { const char *name; std::function<void(S *)> setup; };
    std::vector<B> modes = {
        { "TEXT40", [](S *s) { s->set_text(); } },
        { "TEXT80", [](S *s) { s->set_text(); s->set_80col(); } },
        { "LORES", [](S *s) { s->set_graf(); s->set_lores(); } },
        { "HIRES", [](S *s) { s->set_graf(); s->set_hires(); } },
        { "DHIRES", [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); } },
    };
    constexpr int ITER = 2000;

    printf("\nbench (IIe, microseconds per frame, median of %d)\n", ITER);
    printf("%-8s %12s %12s %12s %12s %12s %12s\n", "mode", "old gen+ntsc", "new gen+ntsc",
           "old ntsc", "new ntsc", "old mono", "new mono");

    std::vector<RGBA_t> out(W * H);
    auto buf = std::make_unique<ScanBuffer>();
    auto median = [](std::vector<double> &t) { std::sort(t.begin(), t.end()); return t[t.size() / 2] / 1000.0; };

    for (auto &m : modes) {
        std::vector<Scan_t> frame = capture_frame(ctx, SC_IIE, m.setup);

        ref::RefComp refc(ctx.rom_iie);
        ref::RefNTSC560 rntsc; ref::RefMono560 rmono;
        refc.set_render(&rntsc);
        VideoScanGenerator_Comp vsgc(ctx.rom_iie, false, nullptr);
        vsgc.set_display_shift(true);
        ctx.ntsc->set_shift_enabled(true);
        ctx.mono->set_shift_enabled(true);
        struct Fwd : Render {
            Render *to; RGBA_t *out;
            void render_lines(const FrameBits &b, RGBA_t *, uint32_t p) override { to->render_lines(b, out, p); }
        } fwd;
        fwd.to = ctx.ntsc; fwd.out = out.data();
        vsgc.set_render(&fwd);

        std::vector<double> t_old(ITER), t_new(ITER), r_old(ITER), r_new(ITER), m_old(ITER), m_new(ITER);
        for (int i = 0; i < ITER; i++) {
            buf->clear(); for (auto &s : frame) buf->push(s);
            double t0 = ns_now(); refc.generate_frame(buf.get(), out.data(), W); t_old[i] = ns_now() - t0;
            buf->clear(); for (auto &s : frame) buf->push(s);
            t0 = ns_now(); vsgc.generate_frame(buf.get()); t_new[i] = ns_now() - t0;
        }
        for (int i = 0; i < ITER; i++) {
            double t0 = ns_now(); rntsc.render(refc.get_frame_byte(), out.data(), W); r_old[i] = ns_now() - t0;
            t0 = ns_now(); ctx.ntsc->render_lines(*vsgc.get_frame_bits(), out.data(), W); r_new[i] = ns_now() - t0;
            t0 = ns_now(); rmono.render(refc.get_frame_byte(), out.data(), W); m_old[i] = ns_now() - t0;
            t0 = ns_now(); ctx.mono->render_lines(*vsgc.get_frame_bits(), out.data(), W); m_new[i] = ns_now() - t0;
        }
        printf("%-8s %12.1f %12.1f %12.1f %12.1f %12.1f %12.1f\n", m.name,
               median(t_old), median(t_new), median(r_old), median(r_new), median(m_old), median(m_new));
    }
}

// decode = CPU-side cost of NtscGpu::decode (upload + queued draw).
// round trip = decode + readback, which waits for the GPU (upper bound on GPU time).
void bench_gpu(Context &ctx) {
    using S = VideoScannerII;
    struct B { const char *name; std::function<void(S *)> setup; };
    std::vector<B> modes = {
        { "TEXT40", [](S *s) { s->set_text(); } },
        { "LORES", [](S *s) { s->set_graf(); s->set_lores(); } },
        { "HIRES", [](S *s) { s->set_graf(); s->set_hires(); } },
        { "DHIRES", [](S *s) { s->set_graf(); s->set_hires(); s->set_80col(); s->set_dblres(); } },
    };
    constexpr int ITER = 500;
    Gpu &gpu = *ctx.gpu;

    printf("\ngpu bench (IIe, microseconds per frame, median of %d)\n", ITER);
    printf("%-8s %12s %12s %12s\n", "mode", "cpu ntsc", "gpu decode", "gpu+readback");

    std::vector<RGBA_t> out(W * H);
    auto buf = std::make_unique<ScanBuffer>();
    auto median = [](std::vector<double> &t) { std::sort(t.begin(), t.end()); return t[t.size() / 2] / 1000.0; };

    for (auto &m : modes) {
        std::vector<Scan_t> frame = capture_frame(ctx, SC_IIE, m.setup);
        VideoScanGenerator_Comp vsgc(ctx.rom_iie, false, nullptr);
        vsgc.set_display_shift(true);
        ctx.ntsc->set_shift_enabled(true);
        struct Nop : Render {
            void render_lines(const FrameBits &, RGBA_t *, uint32_t) override {}
        } nop;
        vsgc.set_render(&nop);
        buf->clear(); for (auto &s : frame) buf->push(s);
        vsgc.generate_frame(buf.get());
        const FrameBits &bits = *vsgc.get_frame_bits();

        std::vector<double> t_cpu(ITER), t_dec(ITER), t_rt(ITER);
        for (int i = 0; i < ITER; i++) {
            double t0 = ns_now(); ctx.ntsc->render_lines(bits, out.data(), W); t_cpu[i] = ns_now() - t0;
            t0 = ns_now(); gpu.ntsc.decode(bits, gpu.target, 7, false); t_dec[i] = ns_now() - t0;
            SDL_FlushRenderer(gpu.renderer);
            t0 = ns_now(); gpu.decode_readback(bits, true, false, out); t_rt[i] = ns_now() - t0;
        }
        printf("%-8s %12.1f %12.1f %12.1f\n", m.name, median(t_cpu), median(t_dec), median(t_rt));
    }
}

} // namespace

int main(int argc, char **argv) {
    const char *frame_driver = nullptr;
    bool do_bench = false;
    bool do_gpu = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--bench") == 0) do_bench = true;
        else if (strcmp(argv[i], "--bench-frame") == 0 && i + 1 < argc) frame_driver = argv[++i];
        else if (strcmp(argv[i], "--gpu") == 0) do_gpu = true;
        else {
            printf("usage: %s [--bench] [--gpu] [--bench-frame DRIVER]\n", argv[0]);
            return 2;
        }
    }
    CharRom rom_ii("roms/apple2_plus/char.rom");
    CharRom rom_iie("roms/apple2e_enh/char.rom");
    if (!rom_ii.is_valid() || !rom_iie.is_valid()) {
        printf("Failed to load char roms (run from the build directory layout)\n");
        return 2;
    }

    uint8_t *rom = new uint8_t[12 * 1024]();
    MMU_IIe *mmu = new MMU_IIe(128, 128 * 1024, rom);

    NTSC560 ntsc;        // also builds g_hgr_LUT, shared with the reference decoder
    Monochrome560 mono;
    Context ctx{ mmu, &rom_ii, &rom_iie, &ntsc, &mono };

    if (frame_driver) return run_frame_bench(ctx, frame_driver);
    Gpu gpu;
    if (do_gpu) {
        if (gpu.init()) {
            ctx.gpu = &gpu;
            printf("gpu: %s, comparing GPU decode against CPU\n", SDL_GetRendererName(gpu.renderer));
        } else {
            printf("gpu: SKIPPED (GPU decoder unavailable)\n");
        }
    }

    uint32_t seed = 1;
    for (const Scenario &sc : scenarios()) run_scenario(ctx, sc, seed++);
    check_geometry(ctx);
    check_bounds(ctx);
    check_shr_scanline(ctx);
    check_incremental_rgb(ctx);
    check_scanner_step(ctx);
    check_incremental_composite(ctx);
    check_scanner_indicators();
    check_iigs_rgb_pll(ctx);
    check_static_view(ctx);
    check_an3(ctx);
    check_ii_softswitch_fetch(ctx);
    check_iie_pipeline(ctx);
    check_phase0(ctx);
    check_iie_rdvbl(ctx);
    check_iigs_timing(ctx);
    check_scanner_handoff(ctx);
    check_colorburst_latency(ctx);
    check_colorburst_partial(ctx);
    if (ctx.gpu && ctx.gpu->rgb_ok && ctx.gpu->src) check_rgb_mapping(*ctx.gpu);
    if (ctx.gpu && ctx.gpu->gs_ok && ctx.gpu->src) {
        check_gscomposite_image(ctx);
        check_partial_upload(ctx);
        check_gscomposite_rgb(ctx);
    } else if (ctx.gpu) {
        printf("gscomposite: SKIPPED (GS Composite shader unavailable)\n");
    }

    if (ctx.gpu) {
        printf("\ngpu: %llu frames compared; NTSC pixels off by 1: %llu of %llu (%.4f%%)\n",
               (unsigned long long)gpu.frames, (unsigned long long)gpu.ntsc_off1,
               (unsigned long long)gpu.ntsc_pixels,
               gpu.ntsc_pixels ? 100.0 * (double)gpu.ntsc_off1 / (double)gpu.ntsc_pixels : 0.0);
    }

    int rc = 0;
    if (failures) {
        printf("\n%d FAILURE(S)\n", failures);
        rc = 1;
    } else {
        printf("\nall checks passed\n");
        if (do_bench) bench(ctx);
        if (do_bench && ctx.gpu) bench_gpu(ctx);
    }
    if (do_gpu) gpu.shutdown();
    return rc;
}
