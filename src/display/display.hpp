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

#pragma once

#include <memory>

#include "gs2.hpp"
#include "videosystem.hpp"
#include "util/MonitorControls.hpp"

#define SCALE_X 2
#define SCALE_Y 4
#define BASE_WIDTH 560
#define BASE_HEIGHT 192

#include "devices/displaypp/render/Monochrome560.hpp"
#include "devices/displaypp/render/NTSC560.hpp"
#include "devices/displaypp/render/PackedOnly.hpp"
//#include "devices/displaypp/render/GSRGB560.hpp"
//#include "devices/displaypp/generate/AppleII.cpp"
#include "devices/displaypp/VideoScanner.hpp"
#include "devices/displaypp/VideoSoftSwitches.hpp"

class VideoScanGenerator ;
class VideoScanGeneratorIntf;
class VideoScanGenerator_Comp;
class VideoScanGenerator_RGB;
class CharRom;
class AppleII_View;
class PhosphorPersist;

typedef enum {
    LM_TEXT_MODE    = 0,
    LM_LORES_MODE   = 1,
    LM_HIRES_MODE   = 2,
    LM_TEXT80_MODE  = 3,
    LM_LORES80_MODE = 4,
    LM_HIRES80_MODE = 5,
    LM_HIRES_MODE_NOSHIFT = 6,
} line_mode_t;

/* #define B_TOP 0
#define B_CEN 1
#define B_BOT 2
#define B_LT 0
#define B_RT 2

struct border_rect_t {
    SDL_FRect src;
    SDL_FRect dst;
};
typedef border_rect_t border_rect_array_t[3][3];
 */
typedef class display_state_t {

public:
    display_state_t();
    ~display_state_t();

    VideoSoftSwitches ss;

    bool flash_state = false;
    int flash_counter = 0;

    union {
        struct {
            uint8_t f_enable_mouse : 1;
            uint8_t f_enable_move : 1;
            uint8_t f_enable_switch : 1;
            uint8_t f_vbl_enable : 1;
            uint8_t f_quartersec_enable : 1;
            uint8_t f_inten_reserved : 3;
        };
        uint8_t f_INTEN = 0x00; // interrupt enable flag
    };

    union {
        struct {
            uint8_t f_extint_enable : 1;
            uint8_t f_scanline_enable : 1;
            uint8_t f_onesec_enable : 1;
            uint8_t f_reserved : 1;
            uint8_t f_extint_asserted : 1;
            uint8_t f_scanline_asserted : 1;
            uint8_t f_onesec_asserted : 1;
            uint8_t f_vgcint_asserted : 1;
        };
        uint8_t f_VGCINT = 0x00; // VGC interrupt status flag
    };

    /* MegaII interrupt status flags */
    union {
        struct {
            uint8_t f_system_irq_asserted : 1;
            uint8_t f_megaii_move_asserted : 1;    // unused 
            uint8_t f_megaii_switch_asserted : 1;  // unused
            uint8_t f_vblint_asserted : 1;
            uint8_t f_quartersec_asserted : 1;
            uint8_t f_an3_status : 1;
            uint8_t f_btn_last_status : 1;   // unused
            uint8_t f_btn_down : 1;          // unused
        };
        uint8_t f_INTFLAG = 0x00;
    };

    uint16_t onesec_counter = 0;
    uint16_t quartersec_counter = 0;
    
    /* uint32_t dirty_line[24];
    line_mode_t line_mode[24] = {LM_TEXT_MODE}; */ // 0 = TEXT, 1 = LO RES GRAPHICS, 2 = HI RES GRAPHICS

    //uint8_t *buffer = nullptr;
    EventQueue *event_queue;
    video_system_t *video_system;
    MMU_II *mmu;
    computer_t *computer;
    NClockII *clock = nullptr;
    InterruptController *irq_control = nullptr;

    video_scanner_t video_scanner_type = Scanner_AppleII;
    VideoScannerII *video_scanner = nullptr; // if set, use this instead of default video generation.

    CharRom *char_rom = nullptr;

    bool step_scanner = false;
    bool scanner_dimming = true;
    bool scanner_texture_current = false;
    bool scanner_partial = false; // Finish a stepped raster before changing generators.
    // Lazily allocated for debugger repaints, independent of the live raster.
    std::unique_ptr<AppleII_View> step_view;
    std::unique_ptr<FrameVSG> step_frame;
    std::unique_ptr<FrameVSG> frame_vsg;
    // IIgs PLL output can be the input to the composite/mono decoder.
    SDL_Texture  *frame_rgb = nullptr;
    SDL_Texture  *frame_ntsc = nullptr;
    // GPU monochrome phosphor persistence; null when frame_ntsc is null.
    PhosphorPersist *persist = nullptr;
    bool is_iigs = false;  // GS Composite applies (IIgs RGB through the composite encoder)
    VideoScanGeneratorIntf *vsg = nullptr; // current VideoGenerator
    VideoScanGenerator_Comp *vsgc = nullptr;
    VideoScanGenerator_RGB *vsgr = nullptr;

    // monitor controls
    int32_t vsize = 0;
    int32_t hsize = 0;
    int32_t hpos = 0;
    int32_t vpos = 0;
    bool frame_moved = true;

    Monochrome560 mon_mono;
    NTSC560 mon_ntsc;
    PackedOnly mon_packed;
    //GSRGB560 mon_rgb;
    MessageBus *mbus;
} display_state_t;

void display_apply_monitor_controls(display_state_t *ds, const MonitorControls &c);

void init_mb_device_display(computer_t *computer, SlotType_t slot);

void display_dump_hires_page(MMU_II *mmu, int page);
void display_dump_text_page(MMU_II *mmu, int page);

void display_update_video_scanner(display_state_t *ds);

bool apple_scanner_available(const display_state_t *ds);
bool render_apple_video(display_state_t *ds, bool stepping);
void drain_apple_video(display_state_t *ds);

void update_vgc_interrupt(display_state_t *ds, bool assert_now);
void update_megaii_interrupt(display_state_t *ds, bool assert_now);