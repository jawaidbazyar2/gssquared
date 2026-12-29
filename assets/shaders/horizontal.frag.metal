#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Horizontal
{
    int2 origin;
    int width;
    int mode;
};

struct main0_out
{
    float4 _entryPointOutput [[color(0)]];
};

struct main0_in
{
    float4 tint [[user(locn0)]];
};

fragment main0_out main0(main0_in in [[stage_in]], constant Horizontal& _80 [[buffer(0)]], texture2d<float> source [[texture(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float4 _449;
    do
    {
        int2 _244 = int2(gl_FragCoord.xy) + _80.origin;
        int2 _225 = _244;
        float4 _272 = source.read(uint2(int3(max(_80.origin.x, (_225.x - 1)), _225.y, 0).xy), 0);
        float4 _284 = source.read(uint2(int3(_244, 0).xy), 0);
        float4 _296 = source.read(uint2(int3(min(((_80.origin.x + _80.width) - 1), (_225.x + 1)), _225.y, 0).xy), 0);
        float3 _301 = _272.xyz;
        float3 _231 = _301;
        float3 _303 = _284.xyz;
        float3 _232 = _303;
        float3 _335 = _301;
        float3 _336 = _303;
        float3 _306 = _284.xyz;
        float3 _233 = _306;
        float3 _308 = _296.xyz;
        float3 _234 = _308;
        float3 _392 = _306;
        float3 _393 = _308;
        bool _311 = (_80.mode == 2) && ((((abs(_231.y - _232.y) >= 0.5) && ((fast::max(_335.x, fast::max(_335.y, _335.z)) - fast::min(_335.x, fast::min(_335.y, _335.z))) < 0.0333333350718021392822265625)) && ((fast::max(_336.x, fast::max(_336.y, _336.z)) - fast::min(_336.x, fast::min(_336.y, _336.z))) < 0.0333333350718021392822265625)) || (((abs(_233.y - _234.y) >= 0.5) && ((fast::max(_392.x, fast::max(_392.y, _392.z)) - fast::min(_392.x, fast::min(_392.y, _392.z))) < 0.0333333350718021392822265625)) && ((fast::max(_393.x, fast::max(_393.y, _393.z)) - fast::min(_393.x, fast::min(_393.y, _393.z))) < 0.0333333350718021392822265625)));
        if (_311)
        {
            _449 = in.tint * _284;
            break;
        }
        _449 = in.tint * (_284 + (((_272 + _296) - (_284 * 2.0)) * ((_80.mode == 0) ? 0.125 : 0.25)));
        break;
    } while(false);
    out._entryPointOutput = _449;
    return out;
}
