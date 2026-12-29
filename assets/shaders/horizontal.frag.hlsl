// Native-resolution horizontal low-pass before SDL scales the frame.
// Never mix neighboring scanlines. Clamp at the source crop boundaries.
cbuffer Horizontal : register(b0, space3) {
    int2 origin;
    int width;
    int mode; // 0 light, 1 full, 2 adaptive
};
Texture2D source : register(t0, space2);
SamplerState sourceSampler : register(s0, space2);

// Finder also draws black letters on a gray gradient down to $888.
// Test all channels so saturated blue never counts as black.
bool neutral(float3 rgb) {
    return max(rgb.r, max(rgb.g, rgb.b)) - min(rgb.r, min(rgb.g, rgb.b)) < 1.0 / 30.0;
}

bool textEdge(float3 a, float3 b) {
    return abs(a.g - b.g) >= 0.5 && neutral(a) && neutral(b);
}

float4 main(float4 position : SV_Position, float4 tint : TEXCOORD0) : SV_Target {
    int2 p = int2(position.xy) + origin;
    int left = max(origin.x, p.x - 1);
    int right = min(origin.x + width - 1, p.x + 1);
    float4 a = source.Load(int3(left, p.y, 0));
    float4 b = source.Load(int3(p, 0));
    float4 c = source.Load(int3(right, p.y, 0));
    // Preserve both sides of the transition, including one-dot strokes.
    if (mode == 2 && (textEdge(a.rgb, b.rgb) || textEdge(b.rgb, c.rgb)))
        return tint * b;
    float side = mode == 0 ? 0.125 : 0.25;
    return tint * (b + side * (a + c - 2.0 * b));
}
