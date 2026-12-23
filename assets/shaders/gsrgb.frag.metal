#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Transfer
{
    uint linearRenderer;
};

struct GsRgb
{
    uint4 masks[132];
    float4 shifts[66];
};

struct main0_out
{
    float4 _entryPointOutput [[color(0)]];
};

fragment main0_out main0(constant GsRgb& _106 [[buffer(0)]], constant Transfer& _27 [[buffer(1)]], texture2d<float> u_src [[texture(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float4 _574;
    do
    {
        uint _348 = uint(gl_FragCoord.y);
        float _357 = gl_FragCoord.x - _106.shifts[_348 >> uint(2)][_348 & 3u];
        if ((_357 < 96.0) || (_357 >= 944.0))
        {
            _574 = float4(0.0, 0.0, 0.0, 1.0);
            break;
        }
        uint _367 = uint(_357) >> uint(4);
        uint _369 = _348 >> uint(1);
        uint2 _328 = select(_106.masks[_369].xy, _106.masks[_369].zw, bool2((_348 & 1u) != 0u));
        uint _382 = _367 >> uint(5);
        uint _387 = 1u << (_367 & 31u);
        uint _392 = popcount(_328[_382] & (_387 - 1u));
        uint _570;
        if (_367 >= 32u)
        {
            _570 = _392 + popcount(_328.x);
        }
        else
        {
            _570 = _392;
        }
        float _422 = ((_357 - float(_367 * 16u)) * (float(((_328[_382] & _387) != 0u) ? 16u : 14u) * 0.0625)) - 0.5;
        int _428 = int((14u * _367) + (2u * _570)) + int(floor(_422));
        float4 _440 = u_src.read(uint2(int3(_428, int(_348), 0).xy), 0);
        float4 _337 = _440;
        float4 _454 = u_src.read(uint2(int3(_428 + 1, int(_348), 0).xy), 0);
        float4 _338 = _454;
        float3 _456 = _440.xyz;
        float3 _571;
        do
        {
            if (_27.linearRenderer == 0u)
            {
                _571 = _456;
                break;
            }
            _571 = mix(_456 * 12.9200000762939453125, (powr(abs(_456), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _456));
            break;
        } while(false);
        float3 _459 = _454.xyz;
        float3 _572;
        do
        {
            if (_27.linearRenderer == 0u)
            {
                _572 = _459;
                break;
            }
            _572 = mix(_459 * 12.9200000762939453125, (powr(abs(_459), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _459));
            break;
        } while(false);
        float3 _464 = mix(_571, _572, float3(fract(_422)));
        float3 _573;
        do
        {
            if (_27.linearRenderer == 0u)
            {
                _573 = _464;
                break;
            }
            _573 = mix(_464 * float3(0.077399380505084991455078125), powr(abs((_464 + float3(0.054999999701976776123046875)) * float3(0.947867333889007568359375)), float3(2.400000095367431640625)), step(float3(0.040449999272823333740234375), _464));
            break;
        } while(false);
        _574 = float4(_573, mix(_337.w, _338.w, fract(_422)));
        break;
    } while(false);
    out._entryPointOutput = _574;
    return out;
}

