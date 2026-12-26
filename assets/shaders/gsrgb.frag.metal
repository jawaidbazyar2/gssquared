#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct GsRgb
{
    uint4 masks[132];
    float4 shifts[66];
};

struct main0_out
{
    float4 _entryPointOutput [[color(0)]];
};

fragment main0_out main0(constant GsRgb& _36 [[buffer(0)]], texture2d<float> u_src [[texture(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float4 _374;
    do
    {
        uint _245 = uint(gl_FragCoord.y);
        float _254 = gl_FragCoord.x - _36.shifts[_245 >> uint(2)][_245 & 3u];
        if ((_254 < 96.0) || (_254 >= 944.0))
        {
            _374 = float4(0.0, 0.0, 0.0, 1.0);
            break;
        }
        uint _264 = uint(_254) >> uint(4);
        uint _266 = _245 >> uint(1);
        uint2 _229 = select(_36.masks[_266].xy, _36.masks[_266].zw, bool2((_245 & 1u) != 0u));
        uint _279 = _264 >> uint(5);
        uint _284 = 1u << (_264 & 31u);
        uint _289 = popcount(_229[_279] & (_284 - 1u));
        uint _373;
        if (_264 >= 32u)
        {
            _373 = _289 + popcount(_229.x);
        }
        else
        {
            _373 = _289;
        }
        float _319 = ((_254 - float(_264 * 16u)) * (float(((_229[_279] & _284) != 0u) ? 16u : 14u) * 0.0625)) - 0.5;
        int _325 = int((14u * _264) + (2u * _373)) + int(floor(_319));
        _374 = mix(u_src.read(uint2(int3(_325, int(_245), 0).xy), 0), u_src.read(uint2(int3(_325 + 1, int(_245), 0).xy), 0), float4(fract(_319)));
        break;
    } while(false);
    out._entryPointOutput = _374;
    return out;
}

