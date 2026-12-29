#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Filter
{
    float2 texel;
    float2 offsets;
    float2 weights;
    float2 padding;
};

struct main0_out
{
    float4 _entryPointOutput [[color(0)]];
};

fragment main0_out main0(constant Filter& _21 [[buffer(0)]], texture2d<float> source [[texture(0)]], sampler linearClamp [[sampler(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float2 _150 = gl_FragCoord.xy * (_21.texel * 2.0);
    float4 _137 = float4(-_21.offsets.y, -_21.offsets.x, _21.offsets.x, _21.offsets.y);
    float4 _138 = _21.weights.yxxy;
    float3 _343 = (((((source.sample(linearClamp, (_150 + (float2(_137.x, _137.x) * _21.texel)), level(0.0)).xyz * _138.x) * _138.x) + ((source.sample(linearClamp, (_150 + (float2(_137.y, _137.x) * _21.texel)), level(0.0)).xyz * _138.y) * _138.x)) + ((source.sample(linearClamp, (_150 + (float2(_137.z, _137.x) * _21.texel)), level(0.0)).xyz * _138.z) * _138.x)) + ((source.sample(linearClamp, (_150 + (float2(_137.w, _137.x) * _21.texel)), level(0.0)).xyz * _138.w) * _138.x)) + ((source.sample(linearClamp, (_150 + (float2(_137.x, _137.y) * _21.texel)), level(0.0)).xyz * _138.x) * _138.y);
    float3 _487 = ((((_343 + ((source.sample(linearClamp, (_150 + (float2(_137.y, _137.y) * _21.texel)), level(0.0)).xyz * _138.y) * _138.y)) + ((source.sample(linearClamp, (_150 + (float2(_137.z, _137.y) * _21.texel)), level(0.0)).xyz * _138.z) * _138.y)) + ((source.sample(linearClamp, (_150 + (float2(_137.w, _137.y) * _21.texel)), level(0.0)).xyz * _138.w) * _138.y)) + ((source.sample(linearClamp, (_150 + (float2(_137.x, _137.z) * _21.texel)), level(0.0)).xyz * _138.x) * _138.z)) + ((source.sample(linearClamp, (_150 + (float2(_137.y, _137.z) * _21.texel)), level(0.0)).xyz * _138.y) * _138.z);
    float3 _631 = ((((_487 + ((source.sample(linearClamp, (_150 + (float2(_137.z, _137.z) * _21.texel)), level(0.0)).xyz * _138.z) * _138.z)) + ((source.sample(linearClamp, (_150 + (float2(_137.w, _137.z) * _21.texel)), level(0.0)).xyz * _138.w) * _138.z)) + ((source.sample(linearClamp, (_150 + (float2(_137.x, _137.w) * _21.texel)), level(0.0)).xyz * _138.x) * _138.w)) + ((source.sample(linearClamp, (_150 + (float2(_137.y, _137.w) * _21.texel)), level(0.0)).xyz * _138.y) * _138.w)) + ((source.sample(linearClamp, (_150 + (float2(_137.z, _137.w) * _21.texel)), level(0.0)).xyz * _138.z) * _138.w);
    out._entryPointOutput = float4(fast::clamp(_631 + ((source.sample(linearClamp, (_150 + (float2(_137.w, _137.w) * _21.texel)), level(0.0)).xyz * _138.w) * _138.w), float3(0.0), float3(1.0)), 1.0);
    return out;
}
