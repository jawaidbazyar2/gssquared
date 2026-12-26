#pragma once

#include <cstdint>

class ScanBuffer;
class Render;

// VSYNC takes precedence even when it was the last queued sample.
// Any samples after it remain queued for the next call.
enum class ScanResult { BUFFER_EMPTY, VSYNC_REACHED };

/** Shared video scan generator API for composite and RGB implementations. */
class VideoScanGeneratorIntf {
public:
    virtual ~VideoScanGeneratorIntf() = default;

    virtual ScanResult generate_frame(ScanBuffer *frame_scan) = 0;

    virtual void set_display_shift(bool enable) = 0;
    virtual void set_dhgr_mono_mode(bool mono) = 0;
    virtual bool get_dhgr_mono_mode() const = 0;
    virtual void set_mono_mode(bool mono) = 0;
    virtual bool get_mono_mode() const = 0;
    virtual void set_char_set(uint16_t char_set) = 0;
    virtual void set_render(Render *render) = 0;
    virtual void setDumpNextFrame(bool dump) = 0;

    // Next raster slot and row, independent of decoder lookahead.
    virtual uint32_t get_h() const { return beam_h; }
    virtual uint32_t get_v() const { return beam_v; }

    bool has_completed_frame() const { return at_vsync; }

    // Only change generators at a frame boundary. VSYNC splits a blank
    // line, so the new generator inherits the slot as well as flash phase.
    void continue_after_vsync(const VideoScanGeneratorIntf &previous) {
        beam_h = previous.beam_h;
        beam_v = 0;
        flash_counter = previous.flash_counter;
        flash_state = previous.flash_state;
        at_vsync = false; // The previous generator already supplied the backdrop.
    }

protected:
    uint32_t beam_h = 0;
    uint32_t beam_v = 0;
    bool at_vsync = false; // Completed raster still at full brightness.
    bool flash_state = false;

    void advance_flash_on_vsync() {
        if (++flash_counter == 15) {
            flash_state = !flash_state;
            flash_counter = 0;
        }
    }

private:
    uint8_t flash_counter = 0;
};
