// VOC overlay chroma-key: rewrite Apple alpha, leave RGB.
// Camera is already the opaque dest; this pass is bound only for the Mega II
// overlay blit. Key is RGB444 (nibble * 17) with slop 20/255.
//
// Edit this file, then regenerate the blobs:
//   scripts/compile_shaders_macos.sh voc          # voc.frag.metal
//   scripts/compile_crt_shader.sh all voc         # voc.frag.dxil / .spv

cbuffer Voc : register(b0, space3) {
    float3 key_rgb;        // (nibble * 17) / 255
    float slop;            // 20 / 255
    float key_alpha;       // ((7 - KeyDissolve) * 255 / 7) / 255
    float nonkey_alpha;
    float key_on;          // 0 or 1
    float pad;
};

#include "transfer.hlsli"

Texture2D u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

// SDL_GPU's vertex shaders remap COLOR0 to TEXCOORD0 and TEXCOORD0 to TEXCOORD1.
struct PSInput {
    float4 v_color : TEXCOORD0;
    float2 v_uv : TEXCOORD1;
};

struct PSOutput {
    float4 o_color : SV_Target;
};

PSOutput main(PSInput input) {
    PSOutput output;
    float4 color = u_texture.Sample(u_sampler, input.v_uv);
    float a = nonkey_alpha;
    if (key_on > 0.5) {
        float3 d = abs(signalFromTexture(color.rgb) - key_rgb);
        if (d.r <= slop && d.g <= slop && d.b <= slop) {
            a = key_alpha;
        }
    }
    output.o_color = float4(color.rgb, a) * input.v_color;
    return output;
}
