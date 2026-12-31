
#include "Device_ID.hpp"
#include "AppleIIgsColors.hpp"

#include <algorithm>
#include <cmath>

//#include "computer.hpp"
#include "frame/Frames.hpp"
#include "VideoScannerII.hpp"
#include "VideoScanGenerator_RGB.hpp"
#include "generate/AppleIIgs.hpp"
#include "util/printf_helper.hpp"
#include "render/GSRGB_LUT.hpp"

// All modes share the scanline's write position across scan-buffer drains.
class VideoScanGenerator_RGB::PixelCursor {
public:
    PixelCursor(FrameVSG &frame, uint32_t y) noexcept : frame_(frame) { load(y); }

    void load(uint32_t y) noexcept {
        row_ = frame_.line(y);
        seek(frame_.horizontal_position());
    }
    void save() const noexcept {
        frame_.advance(static_cast<int>(position()) - static_cast<int>(frame_.horizontal_position()));
    }
    uint32_t position() const noexcept { return static_cast<uint32_t>(next_ - row_); }
    void seek(uint32_t x) noexcept { next_ = row_ + x; }

    void push(RGBA_t color) noexcept { *next_++ = color; }
    void push_double(RGBA_t color) noexcept {
        push(color);
        push(color);
    }
    void push_n(RGBA_t color, int count) noexcept {
        next_ = std::fill_n(next_, count, color);
    }

private:
    FrameVSG &frame_;
    RGBA_t *row_;
    RGBA_t *next_;
};

VideoScanGenerator_RGB::VideoScanGenerator_RGB(CharRom *charrom, bool border_enabled, FrameVSG *frame_vsg)
{
    build_hires40Font(true);
    this->char_rom = charrom;
    //this->border_enabled = border_enabled;

    mode = { .p = 0 }; 
    palette = { .colors = {0} };
    lastpixel = {0};

    hcount = 0;
    vcount = 0;

    beam_h = 0;
    beam_v = 0;
    sawdata = false;

    lastByte = 0x00; // for hires
    
    color_delay_mask = 0xFF;

    palette_index = 0; // reset to 0 each scanline.
    modeChecks = true;

    //this->frame_scan = frame_scan;
    this->frame_vsg = frame_vsg;

    lut = (uint16_t *)HiresColorTable;
    for (int i = 0; i < 16; i++) {
        hgr_color_lut[i] = RGBA_t::make(GSHGRColors[i].r>>8, GSHGRColors[i].g>>8, GSHGRColors[i].b>>8, 0xFF);
        //hgr_color_lut[i] = AppleIIgs::RGB_COLORS[i];
        txt_color_lut[i] = AppleIIgs::TEXT_COLORS[i];
    }
    build_mono_lut(txt_color_lut, txt_mono_lut);
    build_mono_lut(hgr_color_lut, hgr_mono_lut);
    mono_mode = false;
    update_mono_lut();
/*     txt_lut = txt_color_lut;
    hgr_lut = hgr_color_lut; */

    frame_vsg->set_line(0);
}

void VideoScanGenerator_RGB::build_mono_lut(RGBA_t *ct, RGBA_t *mt) {
    for (int i = 0; i < 16; i++) {
        RGBA_t c = ct[i];
        uint16_t luma = (c.r * 0.299 + c.g * 0.587 + c.b * 0.114);
        mt[i] = RGBA_t::make(luma, luma, luma, 0xFF);
    }
}

void VideoScanGenerator_RGB::build_hires40Font(bool delayEnabled) 
{
    for (int i = 0; i < 2 * CHAR_NUM; i++)
    {
        uint8_t value = (i & 0x7f) << 1 | (i >> 8);
        bool delay = delayEnabled && (i & 0x80);
        
        for (int x = 0; x < CHAR_WIDTH; x++)
        {
            bool bit = (value >> ((x + 2 - delay) >> 1)) & 0x1;
            
            hires40Font[i * CHAR_WIDTH + x] = bit ? 1 : 0;
        }
    }
}

// shiftreg - new bits (as we can left to right on scanline) are shifted left into shiftreg.
inline void VideoScanGenerator_RGB::add_hires_bits(uint8_t hires_byte) {
    size_t fontIndex = (hires_byte | ((lastByte & 0x40) << 2)) * CHAR_WIDTH; // bit 6 from last byte selects 2nd half of font

    for (size_t i = 0; i < 14; i++) {
        bit_stream.push(hires40Font[fontIndex + i]);
    }
    lastByte = hires_byte;
}

inline void VideoScanGenerator_RGB::add_dhires_bits(uint8_t main_byte, uint8_t aux_byte) {
    for (size_t i = 0; i < 7; i++ ) {
        bit_stream.push(aux_byte & 0x01);
        aux_byte >>= 1;
    }
    for (size_t i = 0; i < 7; i++ ) {
        bit_stream.push(main_byte & 0x01);
        main_byte >>= 1;
    }
}

inline void VideoScanGenerator_RGB::shift_hires_bits(int count) {
    for (int i = 0; i < count; ++i) {
        shiftreg = (shiftreg << 1) | bit_stream.front();
        bit_stream.pop();
    }
    shiftreg &= 0x7FF;
}

inline void VideoScanGenerator_RGB::emit_hires_pixels(PixelCursor &cursor, int first, int end) {
    const uint16_t pixels = lut[shiftreg];
    for (int i = first; i < end; ++i)
        cursor.push(hgr_lut[(pixels >> (12 - 4 * i)) & 0xF]);
}

inline void VideoScanGenerator_RGB::render_hires(PixelCursor &cursor, bool double_hires) {
    if (!hires_lookahead) {
        hires_lookahead = double_hires ? 2 : 3;
        // Keep lookup groups aligned to the scanline. On odd cycles the
        // first two pixels of the group were written by the previous mode.
        const int skip = (hcount * CELL_WIDTH) % 4;
        shift_hires_bits(hires_lookahead - skip + 4);
        emit_hires_pixels(cursor, skip);
    }
    while (bit_stream.size() >= 4) {
        shift_hires_bits(4);
        emit_hires_pixels(cursor);
    }
    if (hcount == 39) hires_flush(cursor);
}

inline void VideoScanGenerator_RGB::hires_flush(PixelCursor &cursor) {
    // Every input dot is accounted for except the lookahead and queued
    // bits. Pad with black and write only those outstanding pixels.
    int pending = hires_lookahead + bit_stream.size();
    while (pending > 0) {
        while (bit_stream.size() < 4) bit_stream.push(0);
        shift_hires_bits(4);
        emit_hires_pixels(cursor, 0, std::min(pending, 4));
        pending -= 4;
    }
    hires_lookahead = 0;
    shiftreg = 0;
    lastByte = 0;
}

// Show the last few dots of a partial HGR/DHGR run against black. The
// next sample must replace these provisional colors with real lookahead.
// The cursor is a copy, so the committed write position stays put.
void VideoScanGenerator_RGB::preview_hires(PixelCursor cursor) {
    const auto bits = bit_stream;
    const auto shift = shiftreg;
    const auto lookahead = hires_lookahead;
    const auto byte = lastByte;
    hires_flush(cursor);
    bit_stream = bits;
    shiftreg = shift;
    hires_lookahead = lookahead;
    lastByte = byte;
}

inline void VideoScanGenerator_RGB::render_hires_mono(PixelCursor &cursor) {
    // rgb, we are always in color mode, and text is always rendered artifact-free.
    constexpr RGBA_t white = RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF);
    constexpr RGBA_t black = RGBA_t::make(0x00, 0x00, 0x00, 0xFF);

    while (bit_stream.size()) {
        cursor.push(bit_stream.front() ? white : black);
        bit_stream.pop();
    }
}

void VideoScanGenerator_RGB::clear_vsync_tail()
{
    // VSYNC splits a blank line. Clear the unwritten portion on each side.
    if (beam_v >= FrameVSG::max_height()) return;
    const auto black = RGBA_t::make(0, 0, 0, 0xFF);
    const unsigned written = frame_vsg->horizontal_position();
    if (written < FrameVSG::max_width())
        std::fill_n(frame_vsg->line(beam_v) + written, FrameVSG::max_width() - written, black);
    // A partial boot frame still gets displayed with the native crop.
    for (unsigned y = beam_v + 1; y < FrameVSG::max_height(); ++y)
        std::fill_n(frame_vsg->line(y), FrameVSG::max_width(), black);
}

void VideoScanGenerator_RGB::pll_rebase(PixelCursor &cursor, int slot, int dots_per_cycle)
{
    // The slot-12 clock sample can replace the shift used for the left
    // border at slot 6, but must never add it a second time.
    const int shift = (int)std::lround(raster_.phase() * (40 * dots_per_cycle));
    const int target = std::clamp(slot * dots_per_cycle + shift,
                                  0, (int)FrameVSG::max_width());
    const int correction = target - (int)cursor.position();
    if (correction > 0) {
        const RGBA_t color = cpu_line_.have_border ? cpu_line_.last_border : RGBA_t::make(0, 0, 0, 0xFF);
        cursor.push_n(color, correction);
    } else if (correction < 0) {
        cursor.seek(target);
    }
    cpu_line_.blank_adjust = -shift;
}

int VideoScanGenerator_RGB::raster_dots(PixelCursor &cursor, const Scan_t &scan)
{
    const bool clock16 = (scan.flags & VS_FL_CLOCK16) != 0;
    const bool active = scan.mode <= VM_SHR;
    if (active) sawdata = true;
    auto [slot, dots] = raster_.advance(clock16, active, beam_v, cursor.position());
    if (!raster_.cpu_displacement()) return dots;

    if (slot < GsRasterTiming::kFirstPicture && scan.mode == VM_BORDER_COLOR) {
        if (slot == GsRasterTiming::kFirstBorder && !cpu_line_.have_border) pll_rebase(cursor, slot, dots);
        cpu_line_.last_border = txt_lut[scan.mainbyte & 0x0F];
        cpu_line_.have_border = true;
    } else if (slot == GsRasterTiming::kFirstPicture && cpu_line_.have_border && scan.mode != VM_BLANK) {
        pll_rebase(cursor, slot, dots);
    }
    if (slot >= GsRasterTiming::kTrailingBlank && scan.mode == VM_BLANK && cpu_line_.blank_adjust != 0) {
        const int adjusted = dots + cpu_line_.blank_adjust;
        if (adjusted < 0) {
            cpu_line_.blank_adjust = adjusted;
            dots = 0;
        } else {
            dots = adjusted;
            cpu_line_.blank_adjust = 0;
        }
    }

    const int room = (int)FrameVSG::max_width() - (int)cursor.position();
    if (dots > room) dots = room > 0 ? room : 0;
    return dots;
}

bool VideoScanGenerator_RGB::generate_step(ScanBuffer *samples, bool dimming)
{
    // RUN stops at VSYNC, leaving the start of the next frame queued.
    // Dim that last full raster once, even when we stopped exactly at sync.
    bool changed = at_vsync || samples->get_count();
    if (at_vsync && dimming) frame_vsg->darken();
    while (samples->get_count()) {
        if (generate_frame(samples) == ScanResult::VSYNC_REACHED && dimming) frame_vsg->darken();
    }
    at_vsync = false;
    return changed;
}

// Drain through the first VSYNC or the last available command. A debugger
// step can end anywhere, including between an SCB and its palette reads.
ScanResult VideoScanGenerator_RGB::generate_frame(ScanBuffer *frame_scan)
{
    uint64_t fcnt = frame_scan->get_count();
    if (fcnt == 0) return ScanResult::BUFFER_EMPTY;
    at_vsync = false;

    if (raster_.begin_drain()) {
        std::fill_n(frame_vsg->line(0), frame_vsg->horizontal_position(),
                    RGBA_t::make(0, 0, 0, 0xFF));
    }

    if (dump_next_frame) {
        //frame_scan->saveToFile("scan_buffer.txt");
        dump_next_frame = false;
    }

    PixelCursor cursor(*frame_vsg, beam_v);
    while (fcnt--) {
        Scan_t scan = frame_scan->pull();
        if (modeChecks && scan.mode <= VM_SHR) {
            line_burst = !(scan.mode == VM_TEXT40 || scan.mode == VM_TEXT80);
        }
        if (modeChecks && scan.mode <= VM_DHIRES) {
            color_mode.colorburst = (scan.mode == VM_TEXT40 || scan.mode == VM_TEXT80) ? 0 : 1;
            color_mode.mixed_mode = scan.flags & VS_FL_MIXED ? 1 : 0;
            modeChecks = false;
        }

        uint8_t eff_mode = scan.mode;
        if ((eff_mode <= VM_DHIRES) && (scan.flags & VS_FL_MIXED) && (vcount >= 160)) {
            eff_mode = (scan.flags & VS_FL_80COL) ? VM_TEXT80 : VM_TEXT40; // or TEXT80 depending on mode..
        }

        // SCB, palette and sync commands do not consume raster time.
        const bool raster = eff_mode <= VM_SHR || eff_mode == VM_BLANK || eff_mode == VM_BORDER_COLOR;
        // Finish the previous run before raster timing samples the cursor.
        // Palette and SCB commands do not interrupt the pixel stream.
        const bool buffered = eff_mode == VM_HIRES || eff_mode == VM_HIRES_NOSHIFT ||
                              (eff_mode == VM_DHIRES && !dhgr_mono_mode);
        if (hires_lookahead && !buffered && (raster || eff_mode == VM_HSYNC || eff_mode == VM_VSYNC))
            hires_flush(cursor);
        const int dots = raster ? raster_dots(cursor, scan) : 0;

        switch (eff_mode) {
            case VM_BLANK: {
                const RGBA_t black = RGBA_t::make(0x00, 0x00, 0x00, 0xFF);
                cursor.push_n(black, dots);
                break;
            }
            case VM_VSYNC:
                cursor.save();
                raster_.on_vsync(beam_v, frame_vsg->horizontal_position());
                if (raster_.packed()) clear_vsync_tail();
                record_line();
                vcount = 0;
                beam_v = 0;
                // VSYNC occurs mid-line. Only HSYNC resets the horizontal slot.
                frame_vsg->set_line_v(beam_v);
                sawdata = false;
                advance_flash_on_vsync();
                at_vsync = true;
                return ScanResult::VSYNC_REACHED;

            case VM_HSYNC: {
                    cursor.save();
                    raster_.on_hsync(beam_v, frame_vsg->horizontal_position());
                    cpu_line_ = {};
                    record_line();
                    lastByte = 0x00; // for hires
                    hcount = 0; if (sawdata) vcount++;
                    beam_h = 0; beam_v++;
                    frame_vsg->set_line(beam_v); // and set H to 0
                    cursor.load(beam_v);
                    
                    modeChecks = true;

                    // from MAME
                    // the low 5 bits of the SCB determine the initial fillmode color
                    // for the scanline (hardware testing by John Brooks)
                    static const uint32_t fillmode_init[32] =
                    {
                        2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf,
                        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf,
                    };
                    /* Right now it seems to be consistently palette index #2 unless I use the magic undefined bit, and then it is consistently palette index #3. - Ian Brumby 4/17/2020 */
                    lastpixel = convert12bitTo24bit(palette.colors[fillmode_init[vcount & 0x1F]]);
                }
                break;
            case VM_BORDER_COLOR: {
                const RGBA_t color = txt_lut[scan.mainbyte & 0x0F];
                cursor.push_n(color, dots);
                break;
            }
            case VM_SHR: {
                uint32_t shr_bytes = scan.shr_bytes;
                if (mode.mode640) {
                    for (int byte = 0; byte < 4; ++byte) {
                        const uint8_t pval = shr_bytes & 0xFF;
                        shr_bytes >>= 8;

                        // Each pixel position selects a different four-color palette bank.
                        cursor.push(palette.active[0x08 + pixel640<3>(pval)]);
                        cursor.push(palette.active[0x0C + pixel640<2>(pval)]);
                        cursor.push(palette.active[0x00 + pixel640<1>(pval)]);
                        cursor.push(palette.active[0x04 + pixel640<0>(pval)]);
                    }
                } else {
                    // 320 mode doubles each pixel. In fill mode, zero repeats
                    // the previous color, including across video cycles.
                    RGBA_t color = lastpixel;
                    const bool fill = mode.fill;
                    for (int byte = 0; byte < 4; ++byte) {
                        const uint8_t pval = shr_bytes & 0xFF;
                        shr_bytes >>= 8;

                        const uint8_t left = pixel320<1>(pval);
                        if (!fill || left != 0) color = palette.active[left];
                        cursor.push_double(color);

                        const uint8_t right = pixel320<0>(pval);
                        if (!fill || right != 0) color = palette.active[right];
                        cursor.push_double(color);
                    }
                    lastpixel = color;
                }
                break;
            }
            case VM_SHR_MODE: {
                    mode.v = scan.mainbyte;
                    palette_index = 0;
                }
                break;
            case VM_SHR_PALETTE: { // load the palette values into palette based on index.
                    palette.colors[palette_index].v = scan.shr_bytes & 0xFFFF;
                    palette.colors[palette_index+1].v = (scan.shr_bytes >> 16) & 0xFFFF;
                    palette.active[palette_index] = palette_rgb(palette.colors[palette_index]);
                    palette.active[palette_index+1] = palette_rgb(palette.colors[palette_index+1]);
                    palette_index = (palette_index + 2) % 16;
                }
                break;
            case VM_TEXT40: {
                    char_rom->set_char_set(char_set, scan.flags & VS_FL_ALTCHARSET);

                    uint8_t tchar = scan.mainbyte;
                    uint8_t invert;
                    if (char_rom->is_flash(tchar)) {
                        invert = flash_state ? 0xFF : 0x00;
                    } else {
                        invert = 0x00;
                    }
                    uint8_t tc = (scan.shr_bytes & 0xF0) >> 4; // fg color
                    uint8_t td = (scan.shr_bytes & 0x0F);      // bg color
                    uint8_t cdata = char_rom->get_char_scanline(tchar, vcount & 0b111);
                    cdata ^= invert;

                    for (int n = 0; n < 7; n++) {
                        cursor.push_double(txt_lut[(cdata & 1) ? tc : td]);
                        cdata >>= 1;
                    }
                }
                hcount++;
                break;
            case VM_TEXT80: {
                    uint8_t invert;

                    uint8_t tchar = scan.auxbyte;

                    char_rom->set_char_set(char_set, auxiliary_altchar(scan.flags));
                    uint8_t cdata = char_rom->get_char_scanline(tchar, vcount & 0b111);
    
                    if (char_rom->is_flash(tchar)) {
                        invert = flash_state ? 0xFF : 0x00;
                    } else {
                        invert = 0x00;
                    }
                    cdata ^= invert;
                    uint8_t tc = (scan.shr_bytes & 0xF0) >> 4;
                    uint8_t td = (scan.shr_bytes & 0x0F);

                    for (int n = 0; n < 7; n++) {
                        cursor.push(txt_lut[(cdata & 1) ? tc : td]);
                        cdata >>= 1;
                    }

                    char_rom->set_char_set(char_set, scan.flags & VS_FL_ALTCHARSET);
                    tchar = scan.mainbyte;
                    cdata = char_rom->get_char_scanline(tchar, vcount & 0b111);
                    if (char_rom->is_flash(tchar)) {
                        invert = flash_state ? 0xFF : 0x00;
                    } else {
                        invert = 0x00;
                    }
                    cdata ^= invert;
                    tc = (scan.shr_bytes & 0xF0) >> 4;
                    td = (scan.shr_bytes & 0x0F);
                    for (int n = 0; n < 7; n++) {
                        cursor.push(txt_lut[(cdata & 1) ? tc : td]);
                        cdata >>= 1;
                    }
                }
                hcount++;
                break;
               
            case VM_LORES_7M: {
                    constexpr char pixtable[2][4] = {
                        { 0, 3, 12, 15 },
                        { 0, 12, 3, 15 }
                    };
                    uint8_t tchar = scan.mainbyte;
                    
                    if (vcount & 4) { // if we're in the second half of the scanline, shift the byte right 4 bits to get the other nibble
                        tchar = tchar >> 4;
                    }
                    int ph = (hcount & 1) << 1;
                    int pix = (tchar >> ph) & 0b11;
                    tchar = pixtable[ph/2][pix]; // remap 
                    
                    RGBA_t color = txt_lut[tchar];
    
                    cursor.push_n(color, CELL_WIDTH);
                }
                hcount++;
                break;

            case VM_LORES: {
                    uint8_t tchar = scan.mainbyte;
                    
                    if (vcount & 4) { // if we're in the second half of the scanline, shift the byte right 4 bits to get the other nibble
                        tchar = tchar >> 4;
                    }
                    
                    const RGBA_t color = txt_lut[tchar & 0x0F];
    
                    cursor.push_n(color, CELL_WIDTH);
                }
                hcount++;
                break;
            case VM_DLORES: {
                    // To reproduce a motherboard color, store the motherboard color, rotated right one bit, in aux card ram. - Sather IIe 8-29
                    // So we want to rotate LEFT one bit to convert this to the mobo color.
                    uint8_t tchar = scan.auxbyte;

                    if (vcount & 4) { // if we're in the second half of the scanline, shift the byte right 4 bits to get the other nibble
                        tchar = tchar >> 4;
                    }
                    tchar = (tchar << 1) | ((tchar & 0x08) >> 3);                    

                    RGBA_t color = txt_lut[tchar & 0x0F];
                    cursor.push_n(color, 7);

                    tchar = scan.mainbyte;
                    
                    if (vcount & 4) { // if we're in the second half of the scanline, shift the byte right 4 bits to get the other nibble
                        tchar = tchar >> 4;
                    }
                    
                    color = txt_lut[tchar & 0x0F];
                    cursor.push_n(color, 7);
                }
                hcount++;
                break;

            case VM_HIRES_NOSHIFT:
                color_delay_mask = 0x7F;

            case VM_HIRES: {
                    uint8_t byte = scan.mainbyte & color_delay_mask;
                    add_hires_bits(byte);
                    render_hires(cursor, false);
                }
                color_delay_mask = 0xFF;
                hcount++;
                break;

            case VM_DHIRES: {
                        
                    add_dhires_bits(scan.mainbyte, scan.auxbyte);
                    if (dhgr_mono_mode) render_hires_mono(cursor);
                    else render_hires(cursor, true);
                }
                hcount++;
                break;

            default:
                assert(false); // should not get here.
                break;
        }
        if (raster) ++beam_h;
    }
    cursor.save();
    if (hires_lookahead) preview_hires(cursor);
    if (beam_h) record_line();
    return ScanResult::BUFFER_EMPTY;
}

