#include "devices/displaypp/generate/AppleII.hpp"

#include <algorithm>

#include "devices/displaypp/AppleIIgsColors.hpp"
#include "devices/displaypp/generate/AppleIIgs.hpp"
#include "devices/displaypp/render/GSRGB_LUT.hpp"
#include "display/filters.hpp"
#include "display/ntsc.hpp"
#include "mmus/iigs_aux_linear.hpp"

extern RGBA_t g_hgr_LUT[4][(1 << ((NUM_TAPS * 2) + 1))];

static constexpr int kCharNum = 256;
static constexpr int kCharWidth = 16;
static constexpr int kCellWidth = 14;
static constexpr int kDots = 560;
static constexpr int kLines = 192;

static constexpr RGBA_t kBlack = RGBA_t::make(0x00, 0x00, 0x00, 0xFF);
static constexpr RGBA_t kGreen = RGBA_t::make(0x00, 0xFF, 0x00, 0xFF);
static constexpr RGBA_t kWhite = RGBA_t::make(0xFF, 0xFF, 0xFF, 0xFF);
static constexpr RGBA_t kPadRgb = RGBA_t::make(0x00, 0x00, 0x00, 0x00);

alignas(64) static constexpr uint32_t kTextMap[24] = {
    0x0000, 0x0080, 0x0100, 0x0180, 0x0200, 0x0280, 0x0300, 0x0380,
    0x0028, 0x00A8, 0x0128, 0x01A8, 0x0228, 0x02A8, 0x0328, 0x03A8,
    0x0050, 0x00D0, 0x0150, 0x01D0, 0x0250, 0x02D0, 0x0350, 0x03D0,
};

alignas(64) static constexpr uint32_t kHiresMap[24] = {
    0x0000, 0x0080, 0x0100, 0x0180, 0x0200, 0x0280, 0x0300, 0x0380,
    0x0028, 0x00A8, 0x0128, 0x01A8, 0x0228, 0x02A8, 0x0328, 0x03A8,
    0x0050, 0x00D0, 0x0150, 0x01D0, 0x0250, 0x02D0, 0x0350, 0x03D0,
};

static bool mode_needs_aux(video_decode_mode_t mode) {
    return mode == video_decode_mode_t::TEXT80 || mode == video_decode_mode_t::LORES80 ||
           mode == video_decode_mode_t::DHGR;
}

static uint8_t phase_offset_for(video_decode_mode_t mode) {
    switch (mode) {
        case video_decode_mode_t::TEXT80:
        case video_decode_mode_t::LORES80:
        case video_decode_mode_t::DHGR:
            return 1;
        default:
            return 0;
    }
}

static bool ntsc_colorburst(video_decode_mode_t mode) {
    return mode != video_decode_mode_t::TEXT40 && mode != video_decode_mode_t::TEXT80;
}

static bool is_hires(video_decode_mode_t mode) {
    return mode == video_decode_mode_t::HIRES || mode == video_decode_mode_t::HIRES_NOSHIFT ||
           mode == video_decode_mode_t::DHGR;
}

struct AppleII_Context {
    CharRom *char_rom = nullptr;
    bool flash_state = false;
    uint8_t flash_counter = 0;
    uint16_t char_set = 0;
    bool normal_alt = false;
    uint8_t text_fg = 0x0F;
    uint8_t text_bg = 0x00;
    uint8_t hires40Font[2 * kCharNum * kCharWidth];

    explicit AppleII_Context(CharRom *rom) : char_rom(rom) { buildHires40Font(true); }

    void buildHires40Font(bool delayEnabled) {
        for (int i = 0; i < 2 * kCharNum; i++) {
            uint8_t value = (i & 0x7f) << 1 | (i >> 8);
            bool delay = delayEnabled && (i & 0x80);
            for (int x = 0; x < kCharWidth; x++) {
                bool bit = (value >> ((x + 2 - delay) >> 1)) & 0x1;
                hires40Font[i * kCharWidth + x] = bit ? 0xff : 0x00;
            }
        }
    }

    uint8_t char_scanline(uint8_t tchar, uint8_t y) const {
        return char_rom->glyph_row(char_set, normal_alt, tchar, y, flash_state);
    }

    void expand_text40(const uint8_t *page, uint16_t linegroup, uint16_t y, uint8_t *dots) const {
        const uint8_t tc = static_cast<uint8_t>((text_fg << 4) | 1);
        const uint8_t td = static_cast<uint8_t>(text_bg << 4);
        uint32_t char_addr = kTextMap[linegroup];
        uint8_t *p = dots;
        for (uint32_t x = 0; x < 40; x++) {
            uint8_t cdata = char_scanline(page[char_addr], y);
            for (uint32_t n = 0; n < 7; n++) {
                const uint8_t packed = (cdata & 1) ? tc : td;
                *p++ = packed;
                *p++ = packed;
                cdata >>= 1;
            }
            char_addr++;
        }
    }

    void expand_text80(const uint8_t *main, const uint8_t *aux, uint16_t linegroup, uint16_t y,
                       uint8_t *dots) const {
        const uint8_t tc = static_cast<uint8_t>((text_fg << 4) | 1);
        const uint8_t td = static_cast<uint8_t>(text_bg << 4);
        uint32_t char_addr = kTextMap[linegroup];
        uint8_t *p = dots;
        for (uint32_t x = 0; x < 40; x++) {
            uint8_t cdata = char_scanline(aux[char_addr], y);
            for (int n = 0; n < 7; n++) {
                *p++ = (cdata & 1) ? tc : td;
                cdata >>= 1;
            }
            cdata = char_scanline(main[char_addr], y);
            for (int n = 0; n < 7; n++) {
                *p++ = (cdata & 1) ? tc : td;
                cdata >>= 1;
            }
            char_addr++;
        }
    }

    void expand_hires40(const uint8_t *hgrpage, uint16_t linegroup, uint16_t y, bool noshift,
                        uint8_t *dots) const {
        const uint8_t *d = hgrpage + kHiresMap[linegroup] + y * 0x400;
        uint8_t lastByte = 0x00;
        uint8_t *p = dots;
        for (int x = 0; x < 40; x++) {
            uint8_t byte = noshift ? (d[x] & 0x7F) : d[x];
            size_t fontIndex = (byte | ((lastByte & 0x40) << 2)) * kCharWidth;
            for (int i = 0; i < kCellWidth; i++) {
                *p++ = hires40Font[fontIndex + i];
            }
            lastByte = byte;
        }
    }

    void expand_hires80(const uint8_t *hgrpage, const uint8_t *althgrpage, uint16_t linegroup,
                        uint16_t y, uint8_t *dots) const {
        const uint8_t *m = hgrpage + kHiresMap[linegroup] + y * 0x400;
        const uint8_t *a = althgrpage + kHiresMap[linegroup] + y * 0x400;
        uint8_t *p = dots;
        for (int x = 0; x < 40; x++) {
            uint8_t byteA = a[x];
            uint8_t byteM = m[x];
            for (int i = 0; i < 7; i++) {
                *p++ = (byteA & 0x01) ? 1 : 0;
                byteA >>= 1;
            }
            for (int i = 0; i < 7; i++) {
                *p++ = (byteM & 0x01) ? 1 : 0;
                byteM >>= 1;
            }
        }
    }

    void expand_lores40(const uint8_t *textpage, uint16_t linegroup, uint16_t y,
                        bool seven_mhz, uint8_t *dots) const {
        uint16_t char_addr = kTextMap[linegroup];
        uint8_t *p = dots;
        for (uint16_t x = 0; x < 40; x++) {
            uint8_t tchar = textpage[char_addr];
            if (y & 4) {
                tchar = tchar >> 4;
            }
            uint8_t color = tchar & 0x0F;
            const int phase = (x & 1) * 2;
            // 7 MHz doubles each composite dot. RGB decodes the first pair
            // with opposite phase on odd cells, as in VideoScanGenerator_RGB.
            static constexpr uint8_t rgb7[2][4] = {{0, 3, 12, 15}, {0, 12, 3, 15}};
            const uint8_t rgb = seven_mhz ? rgb7[x & 1][(color >> phase) & 3] : color;
            for (int bits = 0; bits < 14; bits++) {
                const int offset = (phase + (seven_mhz ? bits / 2 : bits)) & 3;
                *p++ = static_cast<uint8_t>((rgb << 4) | ((color >> offset) & 1));
            }
            char_addr++;
        }
    }

    void expand_lores80(const uint8_t *textpage, const uint8_t *alttextpage, uint16_t linegroup,
                        uint16_t y, uint8_t *dots) const {
        uint16_t char_addr = kTextMap[linegroup];
        uint8_t *p = dots;
        for (uint16_t x = 0; x < 40; x++) {
            uint8_t tchar = alttextpage[char_addr];
            if (y & 4) {
                tchar = tchar >> 4;
            }
            tchar &= 0x0F;
            // Aux stores the color rotated right one bit; rotate left to recover the
            // motherboard color for RGB. Composite decodes the raw dots as-is. (Sather IIe 8-29)
            uint8_t color = static_cast<uint8_t>(((tchar << 1) | ((tchar & 0x08) >> 3)) & 0x0F);
            uint16_t pixeloff = (x * 14) % 4;
            for (uint16_t bits = 0; bits < 7; bits++) {
                uint8_t bit = (tchar >> pixeloff) & 0x01;
                *p++ = static_cast<uint8_t>((color << 4) | bit);
                pixeloff = (pixeloff + 1) % 4;
            }

            tchar = textpage[char_addr];
            if (y & 4) {
                tchar = tchar >> 4;
            }
            tchar &= 0x0F;
            pixeloff = (x * 14) % 4;
            for (uint16_t bits = 0; bits < 7; bits++) {
                uint8_t bit = (tchar >> pixeloff) & 0x01;
                *p++ = static_cast<uint8_t>((tchar << 4) | bit);
                pixeloff = (pixeloff + 1) % 4;
            }
            char_addr++;
        }
    }

    void expand_line(video_decode_mode_t mode, const uint8_t *main, const uint8_t *aux,
                     uint16_t linegroup, uint16_t y, uint8_t *dots) const {
        switch (mode) {
            case video_decode_mode_t::TEXT40:
                expand_text40(main, linegroup, y, dots);
                break;
            case video_decode_mode_t::TEXT80:
                expand_text80(main, aux, linegroup, y, dots);
                break;
            case video_decode_mode_t::LORES40:
            case video_decode_mode_t::LORES_7M:
                expand_lores40(main, linegroup, y, mode == video_decode_mode_t::LORES_7M, dots);
                break;
            case video_decode_mode_t::LORES80:
                expand_lores80(main, aux, linegroup, y, dots);
                break;
            case video_decode_mode_t::HIRES:
                expand_hires40(main, linegroup, y, false, dots);
                break;
            case video_decode_mode_t::HIRES_NOSHIFT:
                expand_hires40(main, linegroup, y, true, dots);
                break;
            case video_decode_mode_t::DHGR:
                expand_hires80(main, aux, linegroup, y, dots);
                break;
            case video_decode_mode_t::SHR:
                break;
        }
    }
};

class AppleII_Composite {

    template<typename FrameT>
    void emit_mono(FrameT *out, const uint8_t *dots, RGBA_t on) {
        for (int i = 0; i < kDots; i++) {
            out->push((dots[i] & 1) ? on : kBlack);
        }
    }

    template<typename FrameT>
    void emit_ntsc_color(FrameT *out, const uint8_t *dots, uint8_t phase_offset) {
        uint32_t bits = 0;
        for (uint16_t i = 0; i < NUM_TAPS; i++) {
            bits >>= 1;
            if (dots[i] & 1) {
                bits |= (1u << (NUM_TAPS * 2));
            }
        }
        for (uint16_t x = 0; x < kDots; x++) {
            bits >>= 1;
            if ((x < kDots - NUM_TAPS) && (dots[x + NUM_TAPS] & 1)) {
                bits |= (1u << (NUM_TAPS * 2));
            }
            uint32_t phase = (phase_offset + x) % 4;
            out->push(g_hgr_LUT[phase][bits]);
        }
    }

public:
    AppleII_Composite() {
        // Standalone views need defaults. In the emulator NTSC560 has already
        // initialized the shared decoder and the user may have adjusted it.
        if (config.width == 0) {
            setupConfig();
            generate_filters(NUM_TAPS);
            init_hgr_LUT();
        }
    }

    template<typename FrameT>
    void emit(FrameT *out, const uint8_t *dots, video_decode_mode_t mode, bool ntsc, bool force_mono,
              RGBA_t mono_color) {
        if (ntsc && ntsc_colorburst(mode) && !force_mono)
            emit_ntsc_color(out, dots, phase_offset_for(mode));
        else
            emit_mono(out, dots, ntsc ? kWhite : mono_color);
    }
};

class AppleII_GSRGB {
    const uint16_t *lut_ = HiresColorTable;
    RGBA_t hgr_lut_[16];
    RGBA_t txt_lut_[16];

    template<typename FrameT>
    void emit_hires_pixels(uint32_t shiftreg, FrameT *out) {
        uint16_t pixels = lut_[shiftreg & 0x7FF];
        out->push(hgr_lut_[(pixels >> 12) & 0xF]);
        out->push(hgr_lut_[(pixels >> 8) & 0xF]);
        out->push(hgr_lut_[(pixels >> 4) & 0xF]);
        out->push(hgr_lut_[pixels & 0xF]);
    }

    template<typename FrameT>
    void emit_hires_line(FrameT *out, const uint8_t *dots, uint8_t phase_offset) {
        uint32_t shiftreg = 0;
        uint16_t remaining = kDots;
        uint16_t idx = 0;
        for (int i = 0; i < 3 - phase_offset; i++) {
            shiftreg = (shiftreg << 1) | (dots[idx++] & 1);
            remaining--;
        }
        while (remaining >= 4) {
            for (int i = 0; i < 4; i++) {
                shiftreg = (shiftreg << 1) | (dots[idx++] & 1);
            }
            remaining -= 4;
            emit_hires_pixels(shiftreg, out);
        }
        int cnt = remaining;
        for (int i = 0; i < cnt; i++) {
            shiftreg = (shiftreg << 1) | (dots[idx++] & 1);
        }
        for (int i = 0; i < 4 - cnt; i++) {
            shiftreg = (shiftreg << 1) | 0;
        }
        emit_hires_pixels(shiftreg, out);
    }

    template<typename FrameT>
    void emit_text_line(FrameT *out, const uint8_t *dots) {
        for (int i = 0; i < kDots; i++) {
            out->push(txt_lut_[dots[i] >> 4]);
        }
    }

public:
    AppleII_GSRGB() {
        for (int i = 0; i < 16; i++) {
            hgr_lut_[i] = RGBA_t::make(GSHGRColors[i].r >> 8, GSHGRColors[i].g >> 8,
                                       GSHGRColors[i].b >> 8, 0xFF);
            txt_lut_[i] = AppleIIgs::TEXT_COLORS[i];
        }
    }

    template<typename FrameT>
    void emit(FrameT *out, const uint8_t *dots, video_decode_mode_t mode) {
        if (is_hires(mode))
            emit_hires_line(out, dots, phase_offset_for(mode));
        else
            emit_text_line(out, dots);
    }
};

static uint8_t shr_at(const uint8_t *base2000, uint16_t linear_off, bool interleave) {
    uint16_t cpu = static_cast<uint16_t>(0x2000 + linear_off);
    uint16_t phys = interleave ? iigs_aux_linear_to_phys(cpu) : cpu;
    return base2000[phys - 0x2000];
}

static SHRColor shr_palette_color(const uint8_t *base2000, uint8_t pal, uint8_t idx, bool interleave) {
    // Hardware: 16 palettes × 16 colors × 2 bytes at $9E00. Do not overlay
    // struct Palette (it carries a runtime RGBA cache that is not in RAM).
    uint16_t off = static_cast<uint16_t>(0x7E00 + pal * 32 + idx * 2);
    uint8_t lo = shr_at(base2000, off, interleave);
    uint8_t hi = shr_at(base2000, off + 1, interleave);
    SHRColor c;
    c.v = static_cast<uint16_t>(lo | (static_cast<uint16_t>(hi) << 8));
    return c;
}

template<typename FrameT>
static void generate_shr_line(const uint8_t *base2000, bool interleave, FrameT *f,
                              uint16_t src_line, uint16_t dst_line, int left = 0) {
    SHRMode mode;
    mode.v = shr_at(base2000, static_cast<uint16_t>(0x7D00 + src_line), interleave);
    uint8_t p_num = mode.p;
    f->set_line(dst_line);
    f->advance(left);
    if (mode.mode640) {
        for (int x = 0; x < 160; x++) {
            uint8_t pval = shr_at(base2000, static_cast<uint16_t>(src_line * 160 + x), interleave);
            f->push(convert12bitTo24bit(shr_palette_color(base2000, p_num, pixel640<3>(pval) + 0x8, interleave)));
            f->push(convert12bitTo24bit(shr_palette_color(base2000, p_num, pixel640<2>(pval) + 0x0C, interleave)));
            f->push(convert12bitTo24bit(shr_palette_color(base2000, p_num, pixel640<1>(pval) + 0x00, interleave)));
            f->push(convert12bitTo24bit(shr_palette_color(base2000, p_num, pixel640<0>(pval) + 0x04, interleave)));
        }
    } else {
        // Same scanline fill-seed as VideoScanGenerator_RGB (MAME / John Brooks).
        static const uint32_t fillmode_init[32] = {
            2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf,
            0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xa, 0xb, 0xc, 0xd, 0xe, 0xf,
        };
        RGBA_t lastpixel = convert12bitTo24bit(
            shr_palette_color(base2000, p_num, static_cast<uint8_t>(fillmode_init[src_line & 0x1F]), interleave));
        for (int x = 0; x < 160; x++) {
            uint8_t pval = shr_at(base2000, static_cast<uint16_t>(src_line * 160 + x), interleave);
            uint8_t pix = pixel320<1>(pval);
            if (!mode.fill || pix != 0) {
                lastpixel = convert12bitTo24bit(shr_palette_color(base2000, p_num, pix, interleave));
            }
            f->push(lastpixel);
            f->push(lastpixel);
            pix = pixel320<0>(pval);
            if (!mode.fill || pix != 0) {
                lastpixel = convert12bitTo24bit(shr_palette_color(base2000, p_num, pix, interleave));
            }
            f->push(lastpixel);
            f->push(lastpixel);
        }
    }
}

static void generate_shr(const uint8_t *base2000, bool interleave, Frame640 *f) {
    if (!base2000 || !f) {
        return;
    }
    for (uint16_t line = 0; line < 200; line++) {
        generate_shr_line(base2000, interleave, f, line, line);
    }
}

static void generate_shr_voc400(const uint8_t *e1, bool e1_interleave,
                                const uint8_t *e0, bool e0_interleave,
                                Frame640x400 *f) {
    if (!e1 || !e0 || !f) {
        return;
    }
    for (uint16_t dst = 0; dst < 400; dst++) {
        uint16_t src = dst >> 1;
        if (dst & 1) {
            generate_shr_line(e0, e0_interleave, f, src, dst);
        } else {
            generate_shr_line(e1, e1_interleave, f, src, dst);
        }
    }
}

struct AppleII_View::Impl {
    AppleII_Context ctx;
    AppleII_Composite composite;
    AppleII_GSRGB gsrgb;

    const PlatformId_t platform;

    Impl(CharRom *rom, PlatformId_t id) : ctx(rom), platform(id) {}

    template<typename FrameT>
    void emit_line(FrameT *out, video_decode_mode_t mode, video_render_mode_t render,
                   const uint8_t *main, const uint8_t *aux, int y, bool dhgr_mono = false,
                   RGBA_t mono_color = kGreen) {
        uint8_t dots[kDots];
        ctx.expand_line(mode, main, aux, y / 8, y % 8, dots);
        const bool mono = dhgr_mono && mode == video_decode_mode_t::DHGR;
        if (render == video_render_mode_t::RGB && !mono)
            gsrgb.emit(out, dots, mode);
        else
            composite.emit(out, dots, mode, render != video_render_mode_t::MONO, mono, mono_color);
    }
};

AppleII_View::AppleII_View(CharRom *char_rom, PlatformId_t platform)
    : impl_(std::make_unique<Impl>(char_rom, platform)) {}

AppleII_View::~AppleII_View() = default;

void AppleII_View::set_char_set(uint16_t char_set) { impl_->ctx.char_set = char_set; }

void AppleII_View::set_normal_alt(bool normal_alt) { impl_->ctx.normal_alt = normal_alt; }

void AppleII_View::set_flash_state(bool flash_state) {
    impl_->ctx.flash_state = flash_state;
    impl_->ctx.flash_counter = 0;
}

void AppleII_View::set_text_fg(uint8_t fg) { impl_->ctx.text_fg = fg & 0x0F; }

void AppleII_View::set_text_bg(uint8_t bg) { impl_->ctx.text_bg = bg & 0x0F; }

void AppleII_View::generate(video_decode_mode_t decode, video_render_mode_t render,
                            const uint8_t *main, const uint8_t *aux, Frame560RGBA *out560,
                            Frame640 *out640, bool shr_phys_interleave) {
    if (decode == video_decode_mode_t::SHR) {
        generate_shr(main, shr_phys_interleave, out640);
        return;
    }
    if (!main || !out560) {
        return;
    }
    if (mode_needs_aux(decode) && !aux) {
        return;
    }
    if (render == video_render_mode_t::NTSC) ensure_hgr_LUT();
    const RGBA_t pad = render == video_render_mode_t::RGB ? kPadRgb : kBlack;
    const bool early = phase_offset_for(decode);
    for (int y = 0; y < kLines; ++y) {
        out560->set_line(y);
        if (!early) out560->push_n(pad, 7);
        impl_->emit_line(out560, decode, render, main, aux, y);
        if (early) out560->push_n(pad, 7);
    }
}

static video_decode_mode_t legacy_mode(const VideoSoftSwitches &ss, video_scanner_t scanner) {
    using Mode = video_decode_mode_t;
    if (ss.mode == TEXT_MODE)
        return ss.col80 ? Mode::TEXT80 : Mode::TEXT40;

    const bool dbl = scanner != Scanner_AppleII && !ss.an3;
    if (ss.graphics == HIRES_MODE) {
        if (!dbl) return Mode::HIRES;
        return ss.col80 ? Mode::DHGR : Mode::HIRES_NOSHIFT;
    }
    if (!dbl) return Mode::LORES40;
    return ss.col80 ? Mode::LORES80 : Mode::LORES_7M;
}

bool AppleII_View::generate_frame(const VideoSoftSwitches &ss, video_scanner_t scanner,
                                  video_render_mode_t render, const uint8_t *main,
                                  const uint8_t *aux, FrameVSG &out) {
    using Mode = video_decode_mode_t;
    const bool shift_80col = has_80col_shift(scanner, impl_->platform);
    const bool gs = scanner == Scanner_AppleIIgs;
    const bool shr = gs && (ss.new_video & 0x80);
    const bool mixed = ss.mode == GRAPHICS_MODE && ss.split == SPLIT_SCREEN;
    const Mode mode = legacy_mode(ss, scanner);
    const Mode text = ss.col80 ? Mode::TEXT80 : Mode::TEXT40;
    if (shr) {
        if (!aux) return false;
    } else {
        if (!main) return false;
        if ((mixed || ss.mode == TEXT_MODE) &&
            (!impl_->ctx.char_rom || !impl_->ctx.char_rom->is_valid())) return false;
        if (!aux && (mode_needs_aux(mode) || (mixed && ss.col80))) return false;
        if (render == video_render_mode_t::NTSC) ensure_hgr_LUT();
    }

    // FrameVSG coordinates allow the normal display crop and monitor adjustments.
    constexpr int top = 35;
    const int left = shr ? 192 : 168;
    const int width = shr ? 640 : kDots;
    const int height = shr ? 200 : kLines;
    const bool gray = ss.monochrome || (shr && render == video_render_mode_t::MONO);
    RGBA_t border = gs ? AppleIIgs::TEXT_COLORS[ss.border_color & 15] : kBlack;
    if (gray || render == video_render_mode_t::MONO) border = convert24bitColorToMono(border);
    for (unsigned y = 0; y < out.max_height(); ++y)
        std::fill_n(out.line(y), out.max_width(), border);

    set_char_set(gs ? ss.langsel >> 5 : 0);
    set_normal_alt(scanner != Scanner_AppleII && ss.altcharset);
    set_text_fg(ss.text_color >> 4);
    set_text_bg(ss.text_color);

    // 80STORE leaves PAGE2 available for CPU bank selection but pins display to page 1.
    const bool page2 = ss.page == DISPLAY_PAGE_2 && !ss.store80;
    const int text_base = page2 ? 0x800 : 0x400;
    const int graphics_base = is_hires(mode) ? (page2 ? 0x4000 : 0x2000) : text_base;
    for (int y = 0; y < height; ++y) {
        int x = left;
        if (shr) {
            generate_shr_line(aux + 0x2000, true, &out, y, top + y, left);
        } else {
            // The bottom four rows retain their absolute text-page row numbers.
            const bool footer = mixed && y >= 160;
            const Mode line_mode = footer ? text : mode;
            const int base = footer ? text_base : graphics_base;
            out.set_line(top + y);
            if (shift_80col && phase_offset_for(line_mode)) x -= 7;
            out.advance(x);
            // White dots take the selected monitor tint at presentation.
            impl_->emit_line(&out, line_mode, render, main + base, aux ? aux + base : nullptr,
                             y, ss.new_video & 0x20, kWhite);
        }
        if (gray) {
            auto *pixels = out.line(top + y) + x;
            std::transform(pixels, pixels + width, pixels, convert24bitColorToMono);
        }
    }
    // Static debugger repaints continue while the emulated clock is stopped.
    // Only completed snapshots advance this view's phase. Page decodes stay fixed.
    if (++impl_->ctx.flash_counter == 15) {
        impl_->ctx.flash_counter = 0;
        impl_->ctx.flash_state = !impl_->ctx.flash_state;
    }
    return true;
}

void AppleII_View::generate_voc400(const uint8_t *e1_2000, const uint8_t *e0_2000,
                                   Frame640x400 *out,
                                   bool e1_phys_interleave, bool e0_phys_interleave) {
    generate_shr_voc400(e1_2000, e1_phys_interleave, e0_2000, e0_phys_interleave, out);
}
