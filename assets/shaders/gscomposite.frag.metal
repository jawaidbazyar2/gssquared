#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Transfer
{
    uint linearRenderer;
};

struct GsComposite
{
    float4 b14[4];
    float4 b16[32];
    float4 f14[16];
    float4 f16[16];
    float4 m[3];
    float4 enc[3];
    uint4 lines[66];
    int2 src_size;
    uint force_mono;
    uint pad;
};

struct main0_out
{
    float4 _entryPointOutput_o_color [[color(0)]];
};

fragment main0_out main0(constant GsComposite& _121 [[buffer(0)]], constant Transfer& _28 [[buffer(1)]], texture2d<float> u_src [[texture(0)]], float4 gl_FragCoord [[position]])
{
    main0_out out = {};
    float4 _718;
    do
    {
        int _404 = int(floor(gl_FragCoord.x));
        int _408 = int(floor(gl_FragCoord.y));
        int _410 = _408 >> 2;
        int _412 = _408 & 3;
        bool _424 = (_121.lines[_410][_412] & 2u) != 0u;
        if (!(((_121.lines[_410][_412] & 1u) != 0u) && (_121.force_mono == 0u)))
        {
            float3 _441 = u_src.read(uint2(int3(_404, _408, 0).xy), 0).xyz;
            float3 _716;
            do
            {
                if (_28.linearRenderer == 0u)
                {
                    _716 = _441;
                    break;
                }
                _716 = mix(_441 * 12.9200000762939453125, (powr(abs(_441), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _441));
                break;
            } while(false);
            float3 _448 = fast::clamp(float3(dot(_121.enc[0].xyz, _716)), float3(0.0), float3(1.0));
            float3 _717;
            do
            {
                if (_28.linearRenderer == 0u)
                {
                    _717 = _448;
                    break;
                }
                _717 = mix(_448 * float3(0.077399380505084991455078125), powr(abs((_448 + float3(0.054999999701976776123046875)) * float3(0.947867333889007568359375)), float3(2.400000095367431640625)), step(float3(0.040449999272823333740234375), _448));
                break;
            } while(false);
            _718 = float4(_717, 1.0);
            break;
        }
        float3 _710;
        _710 = float3(0.0);
        float3 _719;
        for (int _709 = -15; _709 <= 15; _710 = _719, _709++)
        {
            int _464 = _404 + _709;
            if ((_464 < 0) || (_464 >= _121.src_size.x))
            {
                _719 = _710;
                continue;
            }
            float3 _484 = u_src.read(uint2(int3(_464, _408, 0).xy), 0).xyz;
            float3 _712;
            do
            {
                if (_28.linearRenderer == 0u)
                {
                    _712 = _484;
                    break;
                }
                _712 = mix(_484 * 12.9200000762939453125, (powr(abs(_484), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _484));
                break;
            } while(false);
            float2 _393 = select(_121.b14[_464 & 3].xy, _121.b16[_464 & 31].xy, bool2(_424));
            float _521 = (dot(_121.enc[0].xyz, _712) + (dot(_121.enc[1].xyz, _712) * _393.x)) + (dot(_121.enc[2].xyz, _712) * _393.y);
            _719 = _710 + (select(_121.f14[abs(_709)].xyz, _121.f16[abs(_709)].xyz, bool3(_424)) * float3(_521, _521 * _393.x, _521 * _393.y));
        }
        float3 _572 = fast::clamp(float3(dot(_121.m[0].xyz, _710), dot(_121.m[1].xyz, _710), dot(_121.m[2].xyz, _710)), float3(0.0), float3(1.0));
        float3 _711;
        do
        {
            if (_28.linearRenderer == 0u)
            {
                _711 = _572;
                break;
            }
            _711 = mix(_572 * float3(0.077399380505084991455078125), powr(abs((_572 + float3(0.054999999701976776123046875)) * float3(0.947867333889007568359375)), float3(2.400000095367431640625)), step(float3(0.040449999272823333740234375), _572));
            break;
        } while(false);
        _718 = float4(_711, 1.0);
        break;
    } while(false);
    out._entryPointOutput_o_color = _718;
    return out;
}

