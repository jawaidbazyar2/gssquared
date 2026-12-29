// Standalone GPU comparison. See Docs/HighDPI.md for build and usage.
#include "display/Supersample.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <string>

static void check(bool ok) {
    if (!ok) {
        SDL_Log("HiDPI test failed: %s", SDL_GetError());
        std::exit(1);
    }
}

constexpr int W = 736, H = 240;
static SDL_Color pixels[H][W];
static double image[H][W];

static bool text_edge(SDL_Color a, SDL_Color b) {
    auto gray = [](SDL_Color c) {
        const int range = SDL_max(c.r, SDL_max(c.g,c.b)) - SDL_min(c.r, SDL_min(c.g,c.b));
        return range <= 8;
    };
    return gray(a) && gray(b) && std::abs(int(a.g) - int(b.g)) >= 128;
}

static double luma(const Uint8 *p) {
    return 0.299*p[0] + 0.587*p[1] + 0.114*p[2];
}

// Integral of a piecewise-constant source over one output pixel. Each axis
// spans at most two texels because the experiment only enlarges the image.
static double reference(int x, int y, int w, int h) {
    const int i = x*W/w, j = y*H/h;
    const int right = SDL_min(i+1, W-1), bottom = SDL_min(j+1, H-1);
    const double u = SDL_max(0, (x+1)*W - (i+1)*w) / double(W);
    const double v = SDL_max(0, (y+1)*H - (j+1)*h) / double(H);
    return (1-v)*((1-u)*image[j][i] + u*image[j][right]) +
              v*((1-u)*image[bottom][i] + u*image[bottom][right]);
}

int main(int argc, char **argv) {
    check(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window *window = SDL_CreateWindow("HiDPI test", W, H,
        SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    check(window);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, SDL_GPU_RENDERER);
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
    SDL_Renderer *r = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
    check(r);
    SDL_Log("GPU driver %s, window density %.2f",
        SDL_GetGPUDeviceDriver(SDL_GetGPURendererDevice(r)), SDL_GetWindowPixelDensity(window));
    SDL_Texture *src = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, W+8, H+4);
    check(src && SDL_SetTextureScaleMode(src, SDL_SCALEMODE_PIXELART));
    Supersample pass;
    check(pass.prepare(r, SDL_GetGPURendererDevice(r)) && pass.pass.ok() && pass.horizontal.ok());
    Uint8 raw[32768];
    if (argc > 1) {
        FILE *file = std::fopen(argv[1], "rb");
        if (!file || std::fread(raw, 1, sizeof raw, file) != sizeof raw) {
            SDL_Log("Expected a 32768-byte SHR screen dump");
            return 2;
        }
        std::fclose(file);
    }
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            SDL_Color &pixel = pixels[y][x];
            pixel = {0, 0, 0, 255};
            if (argc == 1) {
                const Uint8 level = 255*((x ^ (y < H/2 ? 0 : y)) & 1);
                pixel = {level, level, level, 255};
            } else if (x >= 48 && x < 688 && y >= 19 && y < 219) {
                const int i = x-48, j = y-19;
                const int mode = raw[32000+j];
                if (!(mode & 0x80)) {
                    SDL_Log("Expected 640 mode on row %d", j);
                    return 2;
                }
                constexpr int base[] = {8, 12, 0, 4};
                const int code = (raw[160*j+i/4] >> (6-2*(i%4))) & 3;
                const int pal = 32256 + 32*(mode&15) + 2*(base[i%4]+code);
                pixel.r = 17*(raw[pal+1]&15);
                pixel.g = 17*(raw[pal]>>4);
                pixel.b = 17*(raw[pal]&15);
            }
            image[y][x] = luma(reinterpret_cast<const Uint8 *>(&pixel));
        }
    }
    const SDL_Rect crop{4, 2, W, H};
    check(SDL_UpdateTexture(src, &crop, pixels, sizeof pixels[0]));
    std::puts("width,height,pass,rms,local_rms,dither_row_rms,dither_contrast,ms_including_readback");
    for (int preset : {0, 1104, 1287, 1288, 1289, 1472, 1500, 1501, 1502, 1503, 1504,
                       1656, 1839, 1840, 1841, 1920, 1998, 2208}) {
        const int w = preset ? preset : 1472;
        const int h = preset ? (w*928 + 644)/1288 : 960;
        SDL_Texture *output = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_TARGET, w, h);
        check(output && SDL_SetRenderTarget(r, output));
        const SDL_FRect from{4, 2, W, H}, to{0, 0, float(w), float(h)};
        for (int mode = 0; mode <= Supersample::Count; ++mode) {
            if (mode) pass.filter = static_cast<Supersample::Filter>(mode-1);
            auto draw = [&] {
                check(mode ? pass.draw(r, src, from, to) : SDL_RenderTexture(r, src, &from, &to));
                check(SDL_GetRenderTarget(r) == output);
            };
            draw();
            SDL_Surface *warm = SDL_RenderReadPixels(r, nullptr);
            check(warm);
            SDL_DestroySurface(warm);
            const auto start = SDL_GetTicksNS();
            constexpr int frames = 8;
            for (int i = 0; i < frames; ++i) draw();
            SDL_Surface *readback = SDL_RenderReadPixels(r, nullptr);
            const double ms = (SDL_GetTicksNS()-start)*1e-6/frames;
            check(readback);
            SDL_Surface *data = SDL_ConvertSurface(readback, SDL_PIXELFORMAT_RGBA32);
            check(data);
            if (argc > 2 && w >= 1287 && w <= 1289) {
                const std::string path = std::string(argv[2]) + "/" +
                    std::to_string(w) + "-" + std::to_string(mode) + ".png";
                check(SDL_SavePNG(data, path.c_str()));
            }
            // Row 194 is flat desktop dither in the saved Finder frame.
            const int sample_y = (19+194)*h/H;
            double low = 255, high = 0;
            double total = 0, local = 0, dither = 0;
            int blocks = 0;
            for (int y = 0; y < h; ++y) {
                auto row = static_cast<Uint8 *>(data->pixels) + y*data->pitch;
                double sum = 0;
                for (int x = 0; x < w; ++x) {
                    const double value = luma(row + x*4);
                    if (y == sample_y && x >= w/8 && x < 7*w/8) {
                        low = SDL_min(low, value);
                        high = SDL_max(high, value);
                    }
                    // Integer control checks the native kernel, including crop
                    // edges, without interpolation between rows or columns.
                    if (!preset && mode && pass.filter >= Supersample::HorizontalLight) {
                        const int i = x/2;
                        const double *line = image[y/4];
                        const auto &rgb = pixels[y/4];
                        double side = pass.filter == Supersample::HorizontalLight ? .125 : .25;
                        if (pass.filter == Supersample::HorizontalAdaptive &&
                            (text_edge(rgb[SDL_max(0,i-1)], rgb[i]) ||
                             text_edge(rgb[i], rgb[SDL_min(W-1,i+1)]))) side = 0;
                        const double expected = line[i]*(1-2*side) +
                            side*(line[SDL_max(0,i-1)] + line[SDL_min(W-1,i+1)]);
                        if (std::abs(value-expected) > 1.0) {
                            SDL_Log("Horizontal mismatch at %d,%d: %f vs %f", x,y,value,expected);
                            return 1;
                        }
                    }
                    const double error = value - reference(x,y,w,h);
                    total += error*error;
                    sum += error;
                    if (x%16 == 15) {
                        local += sum*sum;
                        if (y == sample_y && x-15 >= w/8 && x < 7*w/8) {
                            dither += sum*sum;
                            ++blocks;
                        }
                        sum = 0;
                    }
                }
            }
            std::printf("%d,%d,%s,%.4f,%.4f,%.4f,%.3f,%.3f\n", w, h, mode ? Supersample::names[pass.filter] : "direct",
                std::sqrt(total/(w*h)), std::sqrt(local/(256*(w/16)*h)),
                std::sqrt(dither/(256*blocks)), high-low, ms);
            if (!preset && mode <= 1 && total > 0.001) {
                SDL_Log("Integer scaling changed pixel values");
                return 1;
            }
            SDL_DestroySurface(data);
            SDL_DestroySurface(readback);
        }
        check(SDL_SetRenderTarget(r, nullptr));
        SDL_DestroyTexture(output);
    }
    pass.destroy(SDL_GetGPURendererDevice(r));
    SDL_DestroyTexture(src);
    SDL_DestroyRenderer(r);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
