// Apple IIgs RGB: one output cycle is 16 dots, regardless of the source clock.
//   scripts/compile_shaders_macos.sh gsrgb
//   scripts/compile_crt_shader.sh all gsrgb
cbuffer GsRgb : register(b0, space3) {
    uint4 masks[132];    // low/high words for even, then odd line
    float4 shifts[66];   // positive moves the whole line to the right
};

#include "transfer.hlsli"

Texture2D u_src : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
    float4 pos : SV_Position;
};

float4 main(PSInput input) : SV_Target {
    uint y = uint(input.pos.y);
    float x = input.pos.x - shifts[y >> 2][y & 3u];
    // Clip before converting to unsigned. Slot 64 is blank and has no bit.
    if (x < 6.0 * 16.0 || x >= 59.0 * 16.0)
        return float4(0, 0, 0, 1);

    uint c = uint(x) >> 4;
    uint4 pair = masks[y >> 1];
    uint2 mask = (y & 1u) ? pair.zw : pair.xy;
    uint word = mask[c >> 5];
    uint flag = 1u << (c & 31u);
    // Each SHR slot preceding c contributes two extra packed dots.
    uint preceding = countbits(word & (flag - 1u));
    if (c >= 32u) preceding += countbits(mask.x);
    uint base = 14u * c + 2u * preceding;
    uint width = (word & flag) ? 16u : 14u;
    float localX = x - float(c * 16u);

    // Interpolate between dot centers, never between scanlines. The adjacent
    // packed dot may belong to another cycle (or the written blanking at
    // either edge). A settled 16-dot cycle lands exactly on each center.
    float dotX = localX * (float(width) / 16.0) - 0.5;
    int left = int(base) + int(floor(dotX));
    float4 a = u_src.Load(int3(left, y, 0));
    float4 b = u_src.Load(int3(left + 1, y, 0));
    float3 rgb = lerp(signalFromTexture(a.rgb), signalFromTexture(b.rgb), frac(dotX));
    return float4(signalToTarget(rgb), lerp(a.a, b.a, frac(dotX)));
}
