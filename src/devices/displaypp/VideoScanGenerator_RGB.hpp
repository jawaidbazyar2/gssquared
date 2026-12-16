#pragma once

#include <cassert>
#include <cstdint>

#include "util/RingBuffer.hpp"
#include "AppleIIgsColors.hpp"
#include "frame/Frames.hpp"
#include "CharRom.hpp"
#include "GsRasterTiming.hpp"
#include "ScanBuffer.hpp"
#include "generate/AppleIIgs.hpp"
#include "render/GSRGB_LUT.hpp"
#include "render/Render.hpp"
#include "VideoScanGenerator_Intf.hpp"

#define CHAR_NUM 256
#define CHAR_WIDTH 16
#define CELL_WIDTH 14

class VideoScanGenerator_RGB : public VideoScanGeneratorIntf
{
public:
    // Per beam line, for the GS Composite encoder pass.
    struct LineInfo {
        uint8_t burst;    // colorburst on (graphics line and MONOCOLOR off)
        uint8_t clock16;  // 16 dots per 1 MHz cycle (SHR) instead of 14
    };

    using RgbTiming = GsRasterTiming::RgbTiming;

private:
    class PixelCursor;

    CharRom *char_rom = nullptr;
    uint16_t char_set = 0;
    bool flash_state = false;
    uint32_t flash_counter = 0;

    bool display_shift_enabled = true;

    bool dhgr_mono_mode = false;
    bool mono_mode = false;
    // GS Composite: MONOCOLOR turns colorburst off instead of pre-graying the RGB output.
    bool composite_encode = false;
    LineInfo line_info[FrameVSG::max_height()] = {};
    bool line_burst = true;   // colorburst of the line being generated (last known until its first data scan)
    /* bool dump_next_frame = false; */

    SHRMode mode = { .p = 0 }; 
    Palette palette = { .colors = {0} };
    RGBA_t lastpixel = {0};
    uint64_t shiftreg = 0;
    RingBuffer<uint8_t, 32> bit_stream;
    int hires_lookahead = 0; // Zero when the color decoder is inactive.

    uint32_t hcount = 0; // count of pixel data cycles processed on this scanline (excludes border). Counts from 0 to 39.
    uint32_t vcount = 0; // where we're at in content area of frame. Counts from 0 to 199.
    uint32_t beam_h = 0;
    uint32_t beam_v = 0;
    bool sawdata = false;
    /** First VSYNC wipes the unsynced boot paint that VM_BLANK never overwrites. */
    bool vsync_clear_pending_ = true;
    GsRasterTiming raster_;
    // Only the CPU fallback moves the write cursor and fills exposed pixels.
    struct CpuLine {
        bool have_border = false;
        int blank_adjust = 0;
        RGBA_t last_border = {0};
    } cpu_line_;

    uint8_t lastByte = 0x00; // for hires
    color_mode_t color_mode = {};
    bool dump_next_frame = false;
    
    uint8_t color_delay_mask = 0xFF;

    int palette_index = 0; // reset to 0 each scanline.
    bool modeChecks = true;

    //ScanBuffer *frame_scan = nullptr;
    FrameVSG *frame_vsg = nullptr;
    Render *render = nullptr;
    
    // hires mapping (process data in from GuS)
    // the hgr table ("16 colors") are not the same layout/assignment as the text/lores table. So maintain it separately.
    uint16_t *lut = nullptr; // TODO: change this code to access this table directly, avoid pointer indirection.

    RGBA_t hgr_lut[16]; // active color set
    RGBA_t hgr_color_lut[16]; // precalculated color set
    RGBA_t hgr_mono_lut[16]; // precalculated mono set

    RGBA_t txt_lut[16]; // active color set
    RGBA_t txt_color_lut[16]; // precalculated color set
    RGBA_t txt_mono_lut[16]; // precalculated mono set

    uint8_t hires40Font[2 * CHAR_NUM * CHAR_WIDTH];

    void build_hires40Font(bool delayEnabled);
    void add_hires_bits(uint8_t hires_byte);
    void add_dhires_bits(uint8_t main_byte, uint8_t aux_byte);
    void render_hires(PixelCursor &cursor, bool double_hires);
    void shift_hires_bits(int count);
    void hires_flush(PixelCursor &cursor);
    void emit_hires_pixels(PixelCursor &cursor, int first = 0, int end = 4);
    void render_hires_mono(PixelCursor &cursor);
    void clear_first_vsync();
    void clear_recent_vsync();
    void build_mono_lut(RGBA_t *ct, RGBA_t *mt);
    inline bool pregray() const { return mono_mode && !composite_encode; }
    inline RGBA_t palette_rgb(SHRColor c) const {
        return pregray() ? convert24bitColorToMono(convert12bitTo24bit(c)) : convert12bitTo24bit(c);
    }
    inline void record_line() {
        if (beam_v < FrameVSG::max_height()) {
            line_info[beam_v] = { (uint8_t)(line_burst && !mono_mode), (uint8_t)raster_.last_clock16() };
        }
    }
    void clear_vsync_tail();
    void pll_rebase(PixelCursor &cursor, int slot, int dots_per_cycle);
    int raster_dots(PixelCursor &cursor, const Scan_t &scan);
    inline void update_mono_lut() { 
        for (int i = 0; i < 16; i++) palette.active[i] = palette_rgb(palette.colors[i]);
        if (pregray()) {
            for (int i = 0; i < 16; i++) {
                txt_lut[i] = txt_mono_lut[i];
                hgr_lut[i] = hgr_mono_lut[i];
            } 
        } else {
            for (int i = 0; i < 16; i++) {
                txt_lut[i] = txt_color_lut[i];
                hgr_lut[i] = hgr_color_lut[i];
            }
        }
    }

public:
    VideoScanGenerator_RGB(CharRom *charrom, bool border_enabled = false, FrameVSG *frame_vsg = nullptr);

    virtual void generate_frame(ScanBuffer *frame_scan);
    virtual void set_display_shift(bool enable) { display_shift_enabled = enable; }
    virtual void set_dhgr_mono_mode(bool mono) { dhgr_mono_mode = mono; }
    virtual bool get_dhgr_mono_mode() const { return dhgr_mono_mode; }
    virtual void set_mono_mode(bool mono) { mono_mode = mono; update_mono_lut();}
    virtual bool get_mono_mode() const { return mono_mode; }
    void set_composite_encode(bool on) {
        if (on != composite_encode) { composite_encode = on; update_mono_lut(); }
    }
    const LineInfo *get_line_info() const { return line_info; }
    const RgbTiming &get_rgb_timing() const { return raster_.timing(); }
    virtual void set_char_set(uint16_t char_set) { this->char_set = char_set; }
    /* void saveScanBufferToFile(ScanBuffer *frame_scan, const char *filename);*/
    virtual void setDumpNextFrame(bool dump) { dump_next_frame = dump; }
    virtual void set_render(Render *render) { this->render = render; }

    // In packed mode the GPU applies the phase, never the CPU writer.
    void set_pll_enabled(bool on, bool packed = false) { raster_.set_enabled(on, packed); }
    void set_pll_pal(bool pal) { raster_.set_pal(pal); }
    void set_pll_hold(bool on) { raster_.set_hold(on); }
    void reset_pll() { raster_.reset(); cpu_line_ = {}; }
    double pll_phase() const { return raster_.phase(); }
    bool pll_initialized() const { return raster_.initialized(); }

    virtual uint32_t get_h() const { return beam_h; }
    virtual uint32_t get_v() const { return beam_v; }
};