#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Voc
{
    packed_float3 key_rgb;
    float slop;
    float key_alpha;
    float nonkey_alpha;
    float key_on;
    float pad;
};

struct main0_out
{
    float4 _entryPointOutput_o_color [[color(0)]];
};

struct main0_in
{
    float4 input_v_color [[user(locn0)]];
    float2 input_v_uv [[user(locn1)]];
};

fragment main0_out main0(main0_in in [[stage_in]], constant Voc& _39 [[buffer(0)]], texture2d<float> u_texture [[texture(0)]], sampler u_sampler [[sampler(0)]])
{
    main0_out out = {};
    float4 _130 = u_texture.sample(u_sampler, in.input_v_uv);
    float _189;
    if (_39.key_on > 0.5)
    {
        float3 _121 = abs(_130.xyz - float3(_39.key_rgb));
        float _190;
        if (((_121.x <= _39.slop) && (_121.y <= _39.slop)) && (_121.z <= _39.slop))
        {
            _190 = _39.key_alpha;
        }
        else
        {
            _190 = _39.nonkey_alpha;
        }
        _189 = _190;
    }
    else
    {
        _189 = _39.nonkey_alpha;
    }
    out._entryPointOutput_o_color = float4(_130.xyz, _189) * in.input_v_color;
    return out;
}

