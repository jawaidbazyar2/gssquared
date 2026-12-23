#pragma once

// Matches the three registers in applecolor.frag.hlsl.
struct applecolor_uniforms_t {
    float scene_w, scene_h, origin_x, origin_y;
    float cell_w, cell_h, columns, pitch;
    float headroom, pad[3];
};
static_assert(sizeof(applecolor_uniforms_t) == 48);
