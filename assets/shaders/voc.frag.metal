#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Transfer
{
    uint linearRenderer;
};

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

fragment main0_out main0(main0_in in [[stage_in]], constant Voc& _80 [[buffer(0)]], constant Transfer& _25 [[buffer(1)]], texture2d<float> u_texture [[texture(0)]], sampler u_sampler [[sampler(0)]])
{
    main0_out out = {};
    float4 _177 = u_texture.sample(u_sampler, in.input_v_uv);
    float _263;
    if (_80.key_on > 0.5)
    {
        float3 _185 = _177.xyz;
        float3 _262;
        do
        {
            if (_25.linearRenderer == 0u)
            {
                _262 = _185;
                break;
            }
            _262 = mix(_185 * 12.9200000762939453125, (powr(abs(_185), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _185));
            break;
        } while(false);
        float3 _167 = abs(_262 - float3(_80.key_rgb));
        float _264;
        if (((_167.x <= _80.slop) && (_167.y <= _80.slop)) && (_167.z <= _80.slop))
        {
            _264 = _80.key_alpha;
        }
        else
        {
            _264 = _80.nonkey_alpha;
        }
        _263 = _264;
    }
    else
    {
        _263 = _80.nonkey_alpha;
    }
    out._entryPointOutput_o_color = float4(_177.xyz, _263) * in.input_v_color;
    return out;
}

