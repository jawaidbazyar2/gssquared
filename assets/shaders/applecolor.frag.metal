#include <metal_stdlib>
#include <simd/simd.h>

using namespace metal;

struct Transfer
{
    uint linearRenderer;
};

struct AppleColor
{
    float2 sceneSize;
    float2 rasterOrigin;
    float2 cellSize;
    float activeColumns;
    float pitch;
    float headroom;
};

struct main0_out
{
    float4 _entryPointOutput [[color(0)]];
};

struct main0_in
{
    float4 input_color [[user(locn0)]];
    float2 input_uv [[user(locn1)]];
};

fragment main0_out main0(main0_in in [[stage_in]], constant AppleColor& _207 [[buffer(0)]], constant Transfer& _48 [[buffer(1)]], texture2d<float> scene [[texture(0)]], sampler sceneSampler [[sampler(0)]])
{
    main0_out out = {};
    float2 _668 = in.input_uv * _207.sceneSize;
    float2 _635 = ((_668 - _207.rasterOrigin) / _207.cellSize) - float2(0.5);
    _635.y -= (((_635.x / _207.activeColumns) - 0.5) * 0.615384638309478759765625);
    float2 _638 = (_668 - (_207.sceneSize * 0.5)) / float2(_207.pitch);
    float3 _805 = float3(_638.x * 0.57735025882720947265625);
    float3 _806 = _805 + float3(0.3333333432674407958984375, 0.0, -0.3333333432674407958984375);
    float3 _811 = (rint(_806) - _806) * 1.73205077648162841796875;
    float3 _820 = (float3(0.1666666567325592041015625, 0.5, 0.83333337306976318359375) + (rint(_805 + float3(-0.1666666567325592041015625, -0.5, -0.83333337306976318359375)) - _805)) * 1.73205077648162841796875;
    float _826 = rint(_638.y) - _638.y;
    float _834 = (rint(_638.y - 0.5) + 0.5) - _638.y;
    float3 _851 = step((_820 * _820) + float3(_834 * _834), (_811 * _811) + float3(_826 * _826));
    float3 _855 = mix(_811, _820, _851);
    float3 _861 = mix(float3(_826), float3(_834), _851);
    float _716 = sqrt(0.0063999998383224010467529296875 + (0.08333300054073333740234375 / (_207.pitch * _207.pitch)));
    float _739 = smoothstep(2.0, 4.5, _207.pitch);
    float3 _743 = mix(float3(0.13096000254154205322265625), (float3(1.0) - smoothstep(float3(0.189999997615814208984375 - (2.0 * _716)), float3(0.189999997615814208984375 + (2.0 * _716)), sqrt((_855 * _855) + (_861 * _861)))) * (0.0361000001430511474609375 / (0.0361000001430511474609375 + ((0.800000011920928955078125 * _716) * _716))), float3(_739));
    float3 _746 = _855 * _739;
    float3 _749 = _861 * _739;
    float _752 = floor(_635.y);
    float2 _648 = _635;
    float _893 = floor(_648.x);
    float3 _906 = float3(_648.x) + ((_746 * _207.pitch) / float3(_207.cellSize.x));
    float2 _921 = float2(_893 - 1.0, _752);
    float2 _870 = _921;
    float3 _939 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_921 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float _941 = _870.x;
    float3 _944 = float3(_941) - _906;
    float3 _1080 = exp2(((_944 * (-0.721347510814666748046875)) * _944) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1427;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1427 = _939;
            break;
        }
        _1427 = mix(_939 * 12.9200000762939453125, (powr(abs(_939), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _939));
        break;
    } while(false);
    float3 _950 = powr(abs(_1427), float3(2.2000000476837158203125));
    float _957 = _870.x;
    float3 _961 = float3(_957 - _648.x);
    float3 _1117 = exp2(((_961 * (-0.721347510814666748046875)) * _961) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _964 = _1117.x;
    float2 _1686 = float2(_893, _752);
    _870 = _1686;
    float3 _1702 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1686 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1706 = float3(_870.x) - _906;
    float3 _1712 = exp2(((_1706 * (-0.721347510814666748046875)) * _1706) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1729;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1729 = _1702;
            break;
        }
        _1729 = mix(_1702 * 12.9200000762939453125, (powr(abs(_1702), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1702));
        break;
    } while(false);
    float3 _1731 = powr(abs(_1729), float3(2.2000000476837158203125));
    float _1735 = _870.x;
    float3 _1739 = float3(_1735 - _648.x);
    float3 _1745 = exp2(((_1739 * (-0.721347510814666748046875)) * _1739) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1746 = _1745.x;
    float2 _1764 = float2(_893 + 1.0, _752);
    _870 = _1764;
    float3 _1780 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1764 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1784 = float3(_870.x) - _906;
    float3 _1790 = exp2(((_1784 * (-0.721347510814666748046875)) * _1784) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1807;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1807 = _1780;
            break;
        }
        _1807 = mix(_1780 * 12.9200000762939453125, (powr(abs(_1780), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1780));
        break;
    } while(false);
    float3 _1809 = powr(abs(_1807), float3(2.2000000476837158203125));
    float _1813 = _870.x;
    float3 _1817 = float3(_1813 - _648.x);
    float3 _1823 = exp2(((_1817 * (-0.721347510814666748046875)) * _1817) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1824 = _1823.x;
    float2 _1842 = float2(_893 + 2.0, _752);
    _870 = _1842;
    float3 _1858 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1842 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1862 = float3(_870.x) - _906;
    float3 _1868 = exp2(((_1862 * (-0.721347510814666748046875)) * _1862) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1885;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1885 = _1858;
            break;
        }
        _1885 = mix(_1858 * 12.9200000762939453125, (powr(abs(_1858), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1858));
        break;
    } while(false);
    float3 _1887 = powr(abs(_1885), float3(2.2000000476837158203125));
    float3 _1895 = float3(_870.x - _648.x);
    float3 _1901 = exp2(((_1895 * (-0.721347510814666748046875)) * _1895) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1902 = _1901.x;
    float3 _982 = ((((_950 * _1080) + (_1731 * _1712)) + (_1809 * _1790)) + (_1887 * _1868)) / (((_1080 + _1712) + _1790) + _1868);
    float3 _987 = float3(0.17499999701976776123046875) + (sqrt(_982) * 0.0489999987185001373291015625);
    float3 _1001 = float3(_648.y - _752) + ((_749 * _207.pitch) / float3(_207.cellSize.y));
    float _1016 = (0.3499999940395355224609375 * _207.pitch) / _207.cellSize.y;
    float3 _1020 = ((((_950 * _964) + (_1731 * _1746)) + (_1809 * _1824)) + (_1887 * _1902)) / float3(((_964 + _1746) + _1824) + _1902);
    float3 _1025 = float3(0.17499999701976776123046875) + (sqrt(_1020) * 0.0489999987185001373291015625);
    float3 _1041 = ((_1025 * _1025) + float3(_1016 * _1016)) + float3(0.08333300054073333740234375 / (_207.cellSize.y * _207.cellSize.y));
    float _1045 = _648.y - _752;
    float _760 = _752 + 1.0;
    float2 _653 = _635;
    float _1149 = floor(_653.x);
    float3 _1162 = float3(_653.x) + ((_746 * _207.pitch) / float3(_207.cellSize.x));
    float2 _1177 = float2(_1149 - 1.0, _760);
    float2 _1126 = _1177;
    float3 _1195 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1177 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float _1197 = _1126.x;
    float3 _1200 = float3(_1197) - _1162;
    float3 _1336 = exp2(((_1200 * (-0.721347510814666748046875)) * _1200) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1421;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1421 = _1195;
            break;
        }
        _1421 = mix(_1195 * 12.9200000762939453125, (powr(abs(_1195), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1195));
        break;
    } while(false);
    float3 _1206 = powr(abs(_1421), float3(2.2000000476837158203125));
    float _1213 = _1126.x;
    float3 _1217 = float3(_1213 - _653.x);
    float3 _1373 = exp2(((_1217 * (-0.721347510814666748046875)) * _1217) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1220 = _1373.x;
    float2 _1452 = float2(_1149, _760);
    _1126 = _1452;
    float3 _1468 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1452 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1472 = float3(_1126.x) - _1162;
    float3 _1478 = exp2(((_1472 * (-0.721347510814666748046875)) * _1472) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1495;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1495 = _1468;
            break;
        }
        _1495 = mix(_1468 * 12.9200000762939453125, (powr(abs(_1468), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1468));
        break;
    } while(false);
    float3 _1497 = powr(abs(_1495), float3(2.2000000476837158203125));
    float _1501 = _1126.x;
    float3 _1505 = float3(_1501 - _653.x);
    float3 _1511 = exp2(((_1505 * (-0.721347510814666748046875)) * _1505) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1512 = _1511.x;
    float2 _1530 = float2(_1149 + 1.0, _760);
    _1126 = _1530;
    float3 _1546 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1530 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1550 = float3(_1126.x) - _1162;
    float3 _1556 = exp2(((_1550 * (-0.721347510814666748046875)) * _1550) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1573;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1573 = _1546;
            break;
        }
        _1573 = mix(_1546 * 12.9200000762939453125, (powr(abs(_1546), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1546));
        break;
    } while(false);
    float3 _1575 = powr(abs(_1573), float3(2.2000000476837158203125));
    float _1579 = _1126.x;
    float3 _1583 = float3(_1579 - _653.x);
    float3 _1589 = exp2(((_1583 * (-0.721347510814666748046875)) * _1583) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1590 = _1589.x;
    float2 _1608 = float2(_1149 + 2.0, _760);
    _1126 = _1608;
    float3 _1624 = scene.sample(sceneSampler, ((_207.rasterOrigin + ((_1608 + float2(0.5)) * _207.cellSize)) / _207.sceneSize), level(0.0)).xyz;
    float3 _1628 = float3(_1126.x) - _1162;
    float3 _1634 = exp2(((_1628 * (-0.721347510814666748046875)) * _1628) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float3 _1651;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1651 = _1624;
            break;
        }
        _1651 = mix(_1624 * 12.9200000762939453125, (powr(abs(_1624), float3(0.4166666567325592041015625)) * 1.05499994754791259765625) - float3(0.054999999701976776123046875), step(float3(0.003130800090730190277099609375), _1624));
        break;
    } while(false);
    float3 _1653 = powr(abs(_1651), float3(2.2000000476837158203125));
    float3 _1661 = float3(_1126.x - _653.x);
    float3 _1667 = exp2(((_1661 * (-0.721347510814666748046875)) * _1661) / float3(7.9321290513689746148884296417236e-07 * (_207.activeColumns * _207.activeColumns)));
    float _1668 = _1667.x;
    float3 _1238 = ((((_1206 * _1336) + (_1497 * _1478)) + (_1575 * _1556)) + (_1653 * _1634)) / (((_1336 + _1478) + _1556) + _1634);
    float3 _1243 = float3(0.17499999701976776123046875) + (sqrt(_1238) * 0.0489999987185001373291015625);
    float3 _1257 = float3(_653.y - _760) + ((_749 * _207.pitch) / float3(_207.cellSize.y));
    float _1272 = (0.3499999940395355224609375 * _207.pitch) / _207.cellSize.y;
    float3 _1276 = ((((_1206 * _1220) + (_1497 * _1512)) + (_1575 * _1590)) + (_1653 * _1668)) / float3(((_1220 + _1512) + _1590) + _1668);
    float3 _1281 = float3(0.17499999701976776123046875) + (sqrt(_1276) * 0.0489999987185001373291015625);
    float3 _1297 = ((_1281 * _1281) + float3(_1272 * _1272)) + float3(0.08333300054073333740234375 / (_207.cellSize.y * _207.cellSize.y));
    float _1301 = _653.y - _760;
    float3 _768 = ((((_982 * _743) * exp2(((_1001 * (-0.721347510814666748046875)) * _1001) / (_987 * _987))) + ((_1020 * 0.2357279956340789794921875) * ((_1025 * rsqrt(_1041)) * exp2(float3(((-0.721347510814666748046875) * _1045) * _1045) / _1041)))) + (((_1238 * _743) * exp2(((_1257 * (-0.721347510814666748046875)) * _1257) / (_1243 * _1243))) + ((_1276 * 0.2357279956340789794921875) * ((_1281 * rsqrt(_1297)) * exp2(float3(((-0.721347510814666748046875) * _1301) * _1301) / _1297))))) * 2.5;
    float3 _774 = powr(_768 / (float3(1.0) + _768), float3(0.4545454680919647216796875));
    float3 _1420;
    do
    {
        if (_48.linearRenderer == 0u)
        {
            _1420 = _774;
            break;
        }
        _1420 = mix(_774 * float3(0.077399380505084991455078125), powr(abs((_774 + float3(0.054999999701976776123046875)) * float3(0.947867333889007568359375)), float3(2.400000095367431640625)), step(float3(0.040449999272823333740234375), _774));
        break;
    } while(false);
    out._entryPointOutput = float4(_1420 * (float3(1.0) + (smoothstep(float3(0.0), float3(0.4199999868869781494140625), _1420) * (_207.headroom - 1.0))), 1.0) * in.input_color;
    return out;
}

