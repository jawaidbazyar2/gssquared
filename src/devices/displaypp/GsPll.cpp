#include "GsPll.hpp"

#include <cmath>

namespace {
constexpr double kAmplitude = 1.3 / 40.0; // 1.3 video cycles across 40 active cycles
constexpr double kTimeConstant = 4.27; // scanlines
const double kDecay = std::exp(-1.0 / kTimeConstant);
// The scanner omits 50 PAL lines after line 255, 28 HSYNCs past VSYNC.
constexpr int kPalHsyncsBeforeGap = 28;
const double kPalGapDecay = std::exp(-50.0 / kTimeConstant);
}

void GsPll::reset()
{
    state_ = {};
    repaint_start_ = {};
}

void GsPll::set_pal(bool pal)
{
    if (pal == pal_) return;
    pal_ = pal;
    if (!pal) state_.pal_wait = -1;
}

void GsPll::set_hold(bool hold)
{
    // A debugger repaint may span several drains. Let it simulate the PLL,
    // then restore the live state on release or before another repaint.
    if (hold == hold_) return;
    if (hold) repaint_start_ = state_;
    else state_ = repaint_start_;
    hold_ = hold;
}

void GsPll::sample_clock(bool clock16)
{
    if (state_.initialized && clock16 != state_.previous_clock16)
        state_.phase += clock16 ? -kAmplitude : kAmplitude;
    state_.previous_clock16 = clock16;
    state_.initialized = true;
}

void GsPll::on_hsync()
{
    if (state_.pal_wait > 0) {
        --state_.pal_wait;
    } else if (state_.pal_wait == 0) {
        state_.phase *= kPalGapDecay;
        state_.pal_wait = -1;
    }
    state_.phase *= kDecay;
}

void GsPll::on_vsync()
{
    state_.pal_wait = pal_ ? kPalHsyncsBeforeGap : -1;
    if (hold_) state_ = repaint_start_;
}
