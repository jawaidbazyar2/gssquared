#pragma once

#include "Render.hpp"

/** Every line is decoded as colorburst off. Dots are written white; the monitor tint is applied to the texture. */
class Monochrome560 : public ScanlineRenderer {

public:
    Monochrome560(bool shift_enabled = true) : ScanlineRenderer(shift_enabled) {};
    ~Monochrome560() {};

protected:
    void decode_line(const FrameBits &bits, uint32_t y, RGBA_t *out) override {
        const uint32_t width = region_width();
        uint32_t buf[22];
        load_line(bits, y, buf);
        expand_mono(buf, out, width);
    };
};
