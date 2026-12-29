// Fixed 2:1 reduction. Each bilinear lookup combines two adjacent taps
// per axis. Pairing taps with the same sign preserves negative lobes.
cbuffer Filter : register(b0, space3) {
    float2 texel;
    float2 offsets;
    float2 weights;
    float2 padding;
};
Texture2D source : register(t0, space2);
SamplerState linearClamp : register(s0, space2);

float4 main(float4 position : SV_Position) : SV_Target {
    float2 center = position.xy * (2.0 * texel);
    float4 delta = float4(-offsets.y, -offsets.x, offsets.x, offsets.y);
    float4 weight = weights.yxxy;
    float3 color = 0;
    [unroll] for (int y = 0; y < 4; ++y) {
        [unroll] for (int x = 0; x < 4; ++x) {
            float2 uv = center + float2(delta[x], delta[y]) * texel;
            color += source.SampleLevel(linearClamp, uv, 0).rgb * weight[x] * weight[y];
        }
    }
    return float4(saturate(color), 1);
}
