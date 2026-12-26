#include "GsRasterTiming.hpp"

#include <cmath>
#include <SDL3/SDL_log.h>

bool GsRasterTiming::RgbTiming::needs_pass(bool native_shr) const
{
    if (!complete || !valid) return false;
    // Include the prefix and visible borders. Ignore trailing blanking and
    // the two halves of the VSYNC row.
    constexpr uint64_t visible = (uint64_t{1} << kTrailingBlank) - 1;
    const uint64_t native = native_shr ? visible : 0;
    for (unsigned y = 1; y + 1 < FrameVSG::max_height(); ++y) {
        if ((clock_mask[y] & visible) != native || std::abs(shift[y]) > 0.001f)
            return true;
    }
    return false;
}

void GsRasterTiming::reset()
{
    pll_.reset();
    slot_ = 0;
    line_open_ = false;
    line_ = {};
    timing_ = {};
}

void GsRasterTiming::set_enabled(bool on, bool packed)
{
    const Mode next = !on ? Mode::Off : (packed ? Mode::Packed : Mode::Cpu);
    if (mode_ == next) return;
    if (mode_ == Mode::Off || next == Mode::Off) {
        reset();
    } else {
        // Switching writers does not reset the monitor's phase.
        line_ = {};
        timing_ = {};
    }
    mode_ = next;
}

bool GsRasterTiming::begin_drain()
{
    if (!packed() || !timing_.complete) return false;
    timing_ = {};
    return true;
}

GsRasterTiming::Slot GsRasterTiming::advance(bool clock16, bool active, unsigned row, unsigned written)
{
    const Slot slot{slot_, clock16 ? 16 : 14};
    if (packed()) {
        // HGR emits groups of four with lookahead. Check the actual writer
        // at run boundaries, not its intermediate position within a run.
        if (timing_.valid && (clock16 != last_clock16_ || active != line_.active) &&
            written != line_.expected_dots) {
            SDL_LogDebug(SDL_LOG_CATEGORY_RENDER, "IIgs RGB: row %u slot %u at dot %u, expected %u",
                         row, slot_, written, line_.expected_dots);
            timing_.valid = false;
        }
        if (slot_ < 64 && clock16) line_.mask |= uint64_t{1} << slot_;
        line_.expected_dots += slot.dots;
        line_.active = active;
    }
    last_clock16_ = clock16;
    if (mode_ != Mode::Off) {
        // hc=25 even on border and VBL lines, so the PLL can settle offscreen.
        if (line_open_ && slot_ == kFirstPicture) pll_.sample_clock(clock16);
        ++slot_;
    }
    return slot;
}

void GsRasterTiming::finish_packed_line(unsigned row, unsigned written, bool vsync)
{
    if (row >= FrameVSG::max_height()) {
        timing_.valid = false;
        return;
    }
    if (timing_.valid && line_open_ &&
        (written != line_.expected_dots || (!vsync && slot_ != 65))) {
        SDL_LogDebug(SDL_LOG_CATEGORY_RENDER, "IIgs RGB: row %u ended with %u slots, %u/%u dots",
                     row, slot_, written, line_.expected_dots);
        timing_.valid = false;
    }
    timing_.clock_mask[row] = line_.mask;
    timing_.shift[row] = static_cast<float>(pll_.phase() * 640.0);
    if (vsync) {
        timing_.complete = true;
        if (row != FrameVSG::max_height() - 1) timing_.valid = false;
    }
}

void GsRasterTiming::on_hsync(unsigned row, unsigned written)
{
    if (mode_ == Mode::Off) return;
    if (packed()) {
        finish_packed_line(row, written, false);
        line_ = {};
    }
    pll_.on_hsync();
    slot_ = 0;
    line_open_ = true;
}

void GsRasterTiming::on_vsync(unsigned row, unsigned written)
{
    if (mode_ == Mode::Off) return;
    // VSYNC splits a blank line. Carry the partial mask and slot count
    // across the frame boundary; only HSYNC advances the PLL decay.
    if (packed()) finish_packed_line(row, written, true);
    pll_.on_vsync();
}
