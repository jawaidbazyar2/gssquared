#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <new>

#include <SDL3/SDL_clipboard.h>

#include "computer.hpp"
#include "display/display.hpp"
#include "devices/displaypp/RGBA.hpp"
#include "Clipboard.hpp"

constexpr int MAX_CLIP_DIM = 2048;

ClipboardImage::ClipboardImage() {
    clip_buffer = nullptr;
    clip_buffer_size = 0;
    header = nullptr;
}

ClipboardImage::~ClipboardImage() {
    delete[] clip_buffer;
    clip_buffer = nullptr;
    clip_buffer_size = 0;
    if (header != nullptr) {
        delete header;
        header = nullptr;
    }
}

const void *clip_callback(void *userdata, const char *mime_type, size_t *size) {
    // TODO: for now just assume BMP only

    ClipboardImage *clip = (ClipboardImage *)userdata;
    uint32_t bytes_per_line = clip->header->infoHeader.width * 3;
    // Round bytes_per_line up to the next multiple of 4
    if (bytes_per_line % 4 != 0) {
        bytes_per_line = ((bytes_per_line + 3) / 4) * 4;
    }

    size_t calcsize = sizeof(BMPHeader) + (bytes_per_line * (clip->header->infoHeader.height) );
    //printf("clip_callback: %s (%d)\n", mime_type, calcsize);
    *size = calcsize;
    return clip->clip_buffer;
}

#if 0
void ClipboardImage::Clip(computer_t *computer) {
    uint32_t width, height;
    const char *mime_types[] = { "image/bmp" };

    //display_engine_get_buffer(uint8_t *buffer, uint32_t *width, uint32_t *height);
    display_engine_get_buffer(computer, clip_buffer + sizeof(BMPHeader), &width, &height);

    if (header != nullptr) {
        delete header;
        header = nullptr;
    }
    header = new BMPHeader(width, height);
    memcpy(clip_buffer, header, sizeof(BMPHeader));
    bool res = SDL_SetClipboardData(clip_callback, nullptr, (void *)this, mime_types, 1 );
    if (!res) {
        printf("Failed to set clipboard data: %s\n", SDL_GetError());
    }
}
#endif

void ClipboardImage::Clip(SDL_Surface *surface, bool double_scanlines) {
    if (!surface) {
        return;
    }

    SDL_Surface *converted = SDL_ConvertSurface(surface, PIXEL_FORMAT);
    if (!converted) {
        return;
    }

    const int width = converted->w;
    const int height = converted->h;
    const int out_height = double_scanlines ? height * 2 : height;
    if (width <= 0 || height <= 0 || width > MAX_CLIP_DIM || out_height > MAX_CLIP_DIM) {
        SDL_DestroySurface(converted);
        return;
    }

    const int row_size = ((width * 3 + 3) / 4) * 4;
    const int row_pad = row_size - width * 3;
    const size_t needed = sizeof(BMPHeader) + static_cast<size_t>(row_size) * static_cast<size_t>(out_height);
    if (needed > clip_buffer_size) {
        uint8_t *grown = new (std::nothrow) uint8_t[needed];
        if (!grown) {
            SDL_DestroySurface(converted);
            return;
        }
        delete[] clip_buffer;
        clip_buffer = grown;
        clip_buffer_size = needed;
    }

    // BMP is bottom-up 24bpp BGR, rows padded to 4 bytes.
    uint8_t *dst = clip_buffer + sizeof(BMPHeader);
    const int copies = double_scanlines ? 2 : 1;
    for (int scanline = height - 1; scanline >= 0; scanline--) {
        const uint8_t *src_row =
            static_cast<const uint8_t *>(converted->pixels) + scanline * converted->pitch;
        for (int doub = 0; doub < copies; doub++) {
            for (int i = 0; i < width; i++) {
                const RGBA_t *pix = reinterpret_cast<const RGBA_t *>(src_row + i * static_cast<int>(sizeof(RGBA_t)));
                *dst++ = pix->b;
                *dst++ = pix->g;
                *dst++ = pix->r;
            }
            for (int i = 0; i < row_pad; i++) {
                *dst++ = 0;
            }
        }
    }
    SDL_DestroySurface(converted);

    const char *mime_types[] = { "image/bmp" };

    if (header != nullptr) {
        delete header;
        header = nullptr;
    }
    header = new BMPHeader(width, out_height);
    memcpy(clip_buffer, header, sizeof(BMPHeader));
    bool res = SDL_SetClipboardData(clip_callback, nullptr, (void *)this, mime_types, 1 );
    if (!res) {
        printf("Failed to set clipboard data: %s\n", SDL_GetError());
    }
}
