// Second Sight VGA LCD panel scaler for D3D12: the same as lcd.frag.metal,
// which describes the texture layout.
//   scripts/compile_crt_shader.sh dxil lcd

cbuffer LcdPanel : register(b0, space3) {
    int4 tables;
};

Texture2D u_source : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

// SDL_GPU's vertex shaders remap COLOR0 to TEXCOORD0 and TEXCOORD0 to TEXCOORD1.
struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
    float4 pos : SV_Position;
};

float bytes2(float2 b) {
    return round(b.x * 255.0) + 256.0 * round(b.y * 255.0);
}

float4 main(PSInput input) : SV_Target {
    const int ox = int(input.pos.x), oy = int(input.pos.y);
    const int vx = int(bytes2(u_source.Load(int3(ox, tables.x, 0)).ba));
    const int vy = int(bytes2(u_source.Load(int3(oy, tables.y, 0)).ba));
    const int first_x = vx & 4095, count_x = min(vx >> 12, 15);
    const int first_y = vy & 4095, count_y = min(vy >> 12, 15);
    float wx[15];
    int i;
    for (i = 0; i < 15; ++i)
        wx[i] = i < count_x ? (bytes2(u_source.Load(int3(ox, tables.x + i, 0)).rg) - 32768.0) / 4096.0 : 0.0;
    float3 sum = float3(0.0, 0.0, 0.0);
    for (int j = 0; j < count_y; ++j) {
        const float wy = (bytes2(u_source.Load(int3(oy, tables.y + j, 0)).rg) - 32768.0) / 4096.0;
        float3 row = float3(0.0, 0.0, 0.0);
        for (i = 0; i < count_x; ++i)
            row += wx[i] * u_source.Load(int3(first_x + i, first_y + j, 0)).bgr;
        sum += wy * row;
    }
    return float4(clamp(sum, 0.0, 1.0), 1.0);
}
