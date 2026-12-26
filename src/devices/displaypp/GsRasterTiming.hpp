#pragma once

#include <cstdint>

#include "GsPll.hpp"
#include "frame/Frames.hpp"

// Tracks physical IIgs raster cycles, independent of how often the scan
// buffer is drained. The pixel writer supplies its position for validation.
class GsRasterTiming {
public:
    static constexpr unsigned kFirstBorder = 6;
    static constexpr unsigned kFirstPicture = 12;
    static constexpr unsigned kTrailingBlank = 59;

    struct RgbTiming {
        // Bit zero follows HSYNC. Slot 64 is always blank and needs no bit.
        uint64_t clock_mask[FrameVSG::max_height()] = {};
        float shift[FrameVSG::max_height()] = {}; // signed, in 640-dot coordinates
        bool valid = true;
        bool complete = false;
        bool needs_pass(bool native_shr) const;
    };

    struct Slot {
        unsigned index;
        int dots;
    };

    void reset();
    void set_enabled(bool on, bool packed);
    void set_pal(bool pal) { pll_.set_pal(pal); }
    void set_hold(bool hold) { pll_.set_hold(hold); }

    // True when the writer must clear the prefix of a split VSYNC row.
    bool begin_drain();
    Slot advance(bool clock16, bool active, unsigned row, unsigned written);
    void on_hsync(unsigned row, unsigned written);
    void on_vsync(unsigned row, unsigned written);

    bool packed() const { return mode_ == Mode::Packed; }
    bool cpu_displacement() const { return mode_ == Mode::Cpu && line_open_; }
    bool last_clock16() const { return last_clock16_; }
    double phase() const { return pll_.phase(); }
    bool initialized() const { return pll_.initialized(); }
    const RgbTiming &timing() const { return timing_; }

private:
    enum class Mode { Off, Cpu, Packed };
    Mode mode_ = Mode::Off;
    GsPll pll_;
    unsigned slot_ = 0;
    bool line_open_ = false; // no known origin until the first HSYNC
    bool last_clock16_ = false; // preceding slot, not the PLL's once-per-line sample

    struct PackedLine {
        uint64_t mask = 0;
        unsigned expected_dots = 0;
        bool active = false;
    } line_;
    RgbTiming timing_;

    void finish_packed_line(unsigned row, unsigned written, bool vsync);
};
