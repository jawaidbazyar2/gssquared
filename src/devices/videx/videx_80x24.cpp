/*
 *   Copyright (c) 2025-2026 Jawaid Bazyar

 *   This program is free software: you can redistribute it and/or modify
 *   it under the terms of the GNU General Public License as published by
 *   the Free Software Foundation, either version 3 of the License, or
 *   (at your option) any later version.

 *   This program is distributed in the hope that it will be useful,
 *   but WITHOUT ANY WARRANTY; without even the implied warranty of
 *   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *   GNU General Public License for more details.

 *   You should have received a copy of the GNU General Public License
 *   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "cpu.hpp"
#include "videx.hpp"
#include "videx_80x24.hpp"
#include "display/display.hpp"
#include "videosystem.hpp"
#include "devices/displaypp/RGBA.hpp"

void render_videx_scanline_80x24(display_state_t *ds, videx_data * videx_d, int y, void *pixels, int pitch) {
    //display_state_t *ds = (display_state_t *)get_module_state(cpu, MODULE_DISPLAY);
    RGBA_t *texturePixels = (RGBA_t *)pixels;
    static const RGBA_t black = RGBA_t::make(0,0,0,0xFF);
    static const RGBA_t white = RGBA_t::make(0xFF,0xFF,0xFF,0xFF);

    /**
     * calculate memory address of start of line:
     * y * 80 + reg[VIDEX_REG_START_ADDR_LO] | reg[VIDEX_REG_START_ADDR_HI] >> 8
     * modulus 2048
     */

    uint16_t start_addr_lo = videx_d->reg[R13_START_ADDR_LO];
    uint16_t start_addr_hi = videx_d->reg[R12_START_ADDR_HI];
    uint16_t line_start = (y * 80 + ((uint16_t)start_addr_hi << 8 | start_addr_lo)) % 2048;

    /**
     * if R10[6] is set, cursor blink is enabled
     *    R10[5] = 0: blink at 1/16th rate
     *    R10[5] = 1: blink at 1/32nd rate
     * if R10[6] is clear, no blinking
     *    R10[5] = 0: cursor is displayed
     *    R10[5] = 1: cursor is not displayed
     */
    uint8_t cursor_start = videx_d->reg[R10_CURSOR_START] & 0b00011111;
    uint8_t cursor_end = videx_d->reg[R11_CURSOR_END] & 0b00011111;

    uint16_t cursor_addr_lo = videx_d->reg[R15_CURSOR_LO];
    uint16_t cursor_addr_hi = videx_d->reg[R14_CURSOR_HI];
    uint16_t cursor_pos = ((uint16_t)cursor_addr_hi << 8 | cursor_addr_lo) % 2048;
    bool cursor_blink_mode = (videx_d->reg[R10_CURSOR_START] & 0b01000000) != 0;
    bool cursor_enabled =    (videx_d->reg[R10_CURSOR_START] & 0b00100000) != 0;
    bool cursor_visible = (!cursor_blink_mode && !cursor_enabled) || (cursor_blink_mode && videx_d->cursor_blink_status);   

    //printf("line_start for HI: %02X LO: %02X y: %d: %d\n", start_addr_hi, start_addr_lo, y, line_start);
    for (int ln = 0; ln < 9; ln++) {
        for (int x = 0; x < 80; x++) {
            uint16_t char_addr = (line_start + x) % 2048;
            uint8_t character = videx_d->screen_memory[char_addr];
            uint8_t ch = character & 0x7F;

            uint8_t cmap = (character & 0x80)>0 ? videx_d->alt_char_set[((ch * 16) + ln)] : videx_d->char_set[((ch * 16) + ln)];

            bool is_cursor = (cursor_pos == char_addr);
            bool cursor_this_char = (cursor_visible && is_cursor && (ln >= cursor_start && ln <= cursor_end));
            RGBA_t fg, bg;
            
            if (cursor_this_char) [[unlikely]] {
                fg = black;
                bg = white;
            } else { 
                fg = white;
                bg = black;
            }
        
            for (int px = 0; px < 8; px++) {
                *texturePixels = (cmap & 0x80) ? fg : bg;
                cmap <<= 1;
                texturePixels++;
            }

        }
    }
}

void videx_render_line(display_state_t *ds, videx_data * videx_d, int y) {
    // the texture is our canvas. When we 'lock' it, we get a pointer to the pixels, and the pitch which is pixels per row
    // of the area. Since all our chars are the same we can just use the same pitch for all our chars.

    void* pixels = videx_d->buffer + (y * 9 * VIDEX_SCREEN_WIDTH * 4);
    render_videx_scanline_80x24(ds, videx_d, y, pixels, VIDEX_SCREEN_WIDTH * 4);

}

/**
 * Update Display: for Display System Videx.
 * Called once per frame (16.67ms, 60fps) to update the display.
 */
void update_display_videx(cpu_state *cpu, videx_data * videx_d) {
    display_state_t *ds = (display_state_t *)videx_d->computer->get_module_state(MODULE_DISPLAY);
    video_system_t *vs = videx_d->video_system;

// openemulator disagrees, claims bit 5 = 1 means display cursor. But the manual clearly says bit 5 = 0 means cursor is on.
    bool cursor_blink_mode = (videx_d->reg[R10_CURSOR_START] & 0b01000000) != 0;
    bool cursor_enabled =    (videx_d->reg[R10_CURSOR_START] & 0b00100000) != 0;

    if (cursor_blink_mode) { // start of field
        videx_d->cursor_blink_count++;
        bool cursor_updated = false;
        if (cursor_enabled && videx_d->cursor_blink_count >= 16) { // TODO: is this a blink on and blink off each 1/32? in which case, my counter should be half.
            videx_d->cursor_blink_status = !videx_d->cursor_blink_status;
            videx_d->cursor_blink_count = 0;
            cursor_updated = true;
        } else if (!cursor_enabled && videx_d->cursor_blink_count >= 8) {
            videx_d->cursor_blink_status = !videx_d->cursor_blink_status;
            videx_d->cursor_blink_count = 0;
            cursor_updated = true;
        }
        if (cursor_updated) {
            videx_set_line_dirty_by_addr(videx_d, videx_d->reg[R14_CURSOR_HI] << 8 | videx_d->reg[R15_CURSOR_LO]);
        }
    }

    int framedirty = 0;
    for (int line = 0; line < 24; line++) {
        if (videx_d->line_dirty[line]) {
            videx_render_line(ds, videx_d, line);
            videx_d->line_dirty[line] = false;
            framedirty=1;
        }
    }
// copy buffer into texture in one go.
    if (framedirty) {
        void* pixels;
        int pitch;
        if (!SDL_LockTexture(videx_d->videx_texture, NULL, &pixels, &pitch)) {
            fprintf(stderr, "Failed to lock texture: %s\n", SDL_GetError());
            return;
        }
        memcpy(pixels, videx_d->buffer, VIDEX_SCREEN_WIDTH * VIDEX_SCREEN_HEIGHT * sizeof(RGBA_t));
        SDL_UnlockTexture(videx_d->videx_texture);
    }

    // 2x nearest into an intermediate, then one linear/pixelart blit to the window.
    // Restore the previous target: update_display may have us drawing into scene_target.
    RGBA_t color = vs->get_mono_color();
    SDL_Texture *prev_target = SDL_GetRenderTarget(vs->renderer);
    SDL_SetTextureBlendMode(videx_d->videx_texture, SDL_BLENDMODE_NONE);
    SDL_SetTextureColorMod(videx_d->videx_texture, color.r, color.g, color.b);
    SDL_SetRenderTarget(vs->renderer, prev_target);

    static SDL_FRect srcrect = {
        0.0f, 0.0f,
        (float)(VIDEX_SCREEN_WIDTH), (float)(VIDEX_SCREEN_HEIGHT)
    };
    static SDL_FRect dstadj = { 0.0f, 0.0f, 42.0f, 20.0f };

    vs->render_frame(videx_d->videx_texture, &srcrect, &dstadj);
}

void videx_memory_write2(void *context, uint32_t address, uint8_t value) {
    videx_data * videx_d = (videx_data *)context;
    uint16_t faddr = (videx_d->selected_page * 2) * 0x100 + (address & 0x1FF);
    videx_d->screen_memory[faddr] = value;
    videx_set_line_dirty_by_addr(videx_d, faddr);
}

uint8_t videx_memory_read2(void *context, uint32_t address) {
    videx_data * videx_d = (videx_data *)context;
    uint16_t faddr = (videx_d->selected_page * 2) * 0x100 + (address & 0x1FF);
    return videx_d->screen_memory[faddr];
}