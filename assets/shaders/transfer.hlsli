// SDL's linear renderer automatically decodes RGBA8 samples from sRGB and
// encodes RGBA8 target writes. Video signal math and packed words use code values.
cbuffer Transfer : register(b1, space3) {
    uint linearRenderer;
};

float3 signalFromTexture(float3 v) {
    if (!linearRenderer) return v;
    return lerp(12.92*v, 1.055*pow(abs(v), 1.0/2.4)-.055, step(.0031308, v));
}

float3 signalToTarget(float3 v) {
    if (!linearRenderer) return v;
    return lerp(v/12.92, pow(abs((v+.055)/1.055), 2.4), step(.04045, v));
}
