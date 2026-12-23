// AppleColor RGB final pass. See Docs/AppleColorRGB.md.
// The composed scene and the output have the same physical pixel dimensions.
cbuffer AppleColor : register(b0, space3) {
    float2 sceneSize;
    float2 rasterOrigin;    // first active pixel, including monitor adjustments
    float2 cellSize;        // output pixels per guest sample and per scanline
    float activeColumns;    // 560 or 640
    float pitch;            // nearest same-color centers, in output pixels
    float headroom;         // current EDR ceiling relative to SDR white
};

#include "transfer.hlsli"

Texture2D scene : register(t0, space2);
SamplerState sceneSampler : register(s0, space2);

struct PSInput {
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

static const float root3 = 1.7320508;
static const float fill = 0.13096; // pi * .19^2 / (sqrt(3)/2)

// Return the vector from the sample to the closest dot of each primary.
// A rectangular repeat has two rows, each shifted half a repeat from the other.
void dots(float2 glass, out float3 dx, out float3 dy) {
    float3 u = glass.x / root3 + float3(1.0/3.0, 0, -1.0/3.0);
    float3 x0 = (round(u) - u) * root3;
    float3 x1 = (round(u - .5) + .5 - u) * root3;
    float y0 = round(glass.y) - glass.y;
    float y1 = round(glass.y - .5) + .5 - glass.y;
    float3 row = step(x1*x1 + y1*y1, x0*x0 + y0*y0);
    dx = lerp(x0, x1, row);
    dy = lerp(y0.xxx, y1.xxx, row);
}

float3 pulse(float3 distance, float sigma) {
    return exp2(-.72134752 * distance * distance / (sigma * sigma));
}

// Reconstruct the two adjacent sweeps from the already scaled scene.
// Different colors can land at different horizontal positions in a single triad.
float3 sweep(float2 samplePos, float scan, float3 dx, float3 dy, float3 mask) {
    float x0 = floor(samplePos.x) - 1;
    float3 dotX = samplePos.x + dx * pitch / cellSize.x;
    float sigmaX = .57 * activeColumns / 640.0; // includes the source pulse width
    float3 signal = 0, weight = 0;
    float3 local = 0;
    float total = 0;
    [unroll] for (int i = 0; i < 4; ++i) {
        float2 center = float2(x0 + i, scan);
        float2 uv = (rasterOrigin + (center + .5) * cellSize) / sceneSize;
        float3 drive = scene.SampleLevel(sceneSampler, uv, 0).rgb;
        float3 w = pulse(center.x - dotX, sigmaX);
        float3 linearDrive = pow(abs(signalFromTexture(drive)), 2.2);
        signal += linearDrive * w;
        // The broad lobe follows the picture continuously across dot boundaries.
        float k = pulse(center.x - samplePos.x, sigmaX).x;
        local += linearDrive * k;
        total += k;
        weight += w;
    }
    signal /= weight;
    float3 sigma = .175 + .049 * sqrt(signal);
    float3 distance = samplePos.y - scan + dy * pitch / cellSize.y;
    float3 narrow = exp2(-.72134752 * distance * distance / (sigma*sigma));
    // Local compensation approximates the prototype's wider optical lobe.
    // Include the output pixel footprint when scanlines become unresolved.
    float spread = .35 * pitch / cellSize.y;
    local /= total;
    float3 localSigma = .175 + .049 * sqrt(local);
    float3 wideVar = localSigma*localSigma + spread*spread + .083333 / (cellSize.y*cellSize.y);
    float delta = samplePos.y - scan;
    float3 wide = localSigma * rsqrt(wideVar) * exp2(-.72134752 * delta*delta / wideVar);
    return signal * mask*narrow + local * (1.8*fill) * wide;
}

float4 main(PSInput input) : SV_Target {
    float2 pixel = input.uv * sceneSize;
    float2 samplePos = (pixel - rasterOrigin) / cellSize - .5;
    samplePos.y -= (samplePos.x / activeColumns - .5) * (40.0 / 65.0);

    // Keep the mask on the glass even when the picture moves or changes mode.
    float3 dx, dy;
    dots((pixel - sceneSize*.5) / pitch, dx, dy);
    float3 radius = sqrt(dx*dx + dy*dy);
    float edge = sqrt(.08*.08 + .083333 / (pitch*pitch));
    float3 disk = 1 - smoothstep(.19 - 2*edge, .19 + 2*edge, radius);
    // Normalize the softened disk area. Fade to the mean below dot resolution.
    disk *= (.19*.19) / (.19*.19 + .8*edge*edge);
    float resolved = smoothstep(2.0, 4.5, pitch);
    float3 mask = lerp(fill.xxx, disk, resolved);
    dx *= resolved;
    dy *= resolved;
    float scan = floor(samplePos.y);
    float3 light = sweep(samplePos, scan, dx, dy, mask)
                 + sweep(samplePos, scan + 1, dx, dy, mask);
    light *= 2.5;
    float3 base = signalToTarget(pow(light / (1 + light), 1.0/2.2));
    // Keep the SDR match at 1x. Spend extra headroom on the cores of dots.
    float3 highlight = smoothstep(0.0, .42, base);
    float3 outputLight = base * (1 + (headroom - 1) * highlight);
    return float4(outputLight, 1) * input.color;
}
