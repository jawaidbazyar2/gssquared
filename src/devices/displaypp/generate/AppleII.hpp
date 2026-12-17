#pragma once

#include <cstdint>
#include <memory>

#include "devices/displaypp/CharRom.hpp"
#include "devices/displaypp/VideoScanner.hpp"
#include "devices/displaypp/VideoSoftSwitches.hpp"
#include "devices/displaypp/frame/Frames.hpp"

/** Static full-page video decode modes (not cycle-accurate). */
enum class video_decode_mode_t {
    TEXT40 = 0,
    TEXT80,
    LORES40,
    LORES80,
    HIRES,
    HIRES_NOSHIFT,
    DHGR,
    SHR,
    LORES_7M,
};

enum class video_render_mode_t {
    MONO = 0,
    NTSC,
    RGB,
};

/**
 * Static Apple II / IIgs page generator.
 * Decodes a contiguous page buffer directly to RGBA (no Frame560 bitstream).
 * Not for cycle-accurate artifacts — use VideoScanGenerator for the live display.
 * One instance per debug video view / dpp harness.
 */
class AppleII_View {
public:
    explicit AppleII_View(CharRom *char_rom, PlatformId_t platform = PLATFORM_END);
    ~AppleII_View();
    AppleII_View(const AppleII_View &) = delete;
    AppleII_View &operator=(const AppleII_View &) = delete;

    void set_char_set(uint16_t char_set);
    void set_normal_alt(bool normal_alt);
    // Set the phase and restart its interval. Manual page decodes never advance it.
    void set_flash_state(bool flash_state);
    void set_text_fg(uint8_t fg);
    void set_text_bg(uint8_t bg);

    /**
     * Render a snapshot into an open FrameVSG, including borders. Uses the live
     * display coordinates (168,35 legacy, 192,35 SHR). IIe double modes start
     * seven dots earlier. Mono emits white for monitor tinting.
     * Pass bank bases at $0000 in scanner order (physical Mega II E0/E1 on IIgs).
     * Flash toggles every
     * 15 successful snapshots. Returns false if required RAM or character ROM is absent.
     */
    bool generate_frame(const VideoSoftSwitches &ss, video_scanner_t scanner,
                        video_render_mode_t render, const uint8_t *main,
                        const uint8_t *aux, FrameVSG &out);

    /**
     * Decode a full page into RGBA.
     * SHR writes out640; other modes write out560.
     * `main`/`aux` are guest RAM pointers (no intermediate copy).
     * For SHR, main points at the 32K window starting at CPU $xx/2000.
     * If shr_phys_interleave is set, that window is Mega II aux physical
     * layout and bytes are translated with iigs_aux_linear_to_phys.
     */
    void generate(video_decode_mode_t decode, video_render_mode_t render,
                  const uint8_t *main, const uint8_t *aux,
                  Frame560RGBA *out560, Frame640 *out640,
                  bool shr_phys_interleave = false);

    /**
     * VOC 640x400 interlace mode: progressive composite of two 32K SHR buffers.
     * Even dest lines come from e1 ($E12000); odd dest lines from e0 ($E02000).
     * Each pointer is the 32K window starting at CPU $xx/2000.
     */
    void generate_voc400(const uint8_t *e1_2000, const uint8_t *e0_2000,
                         Frame640x400 *out,
                         bool e1_phys_interleave, bool e0_phys_interleave = false);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
