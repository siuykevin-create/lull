/// Compiled when the app starts. Positions are in points with y pointing down.
let shaderSource = """
#include <metal_stdlib>
using namespace metal;

static float hash(float2 p) {
    p = fract(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}
static float noise(float2 p) {
    float2 i = floor(p), f = fract(p);
    f = f * f * f * (f * (f * 6 - 15) + 10);
    return mix(mix(hash(i), hash(i + float2(1, 0)), f.x),
               mix(hash(i + float2(0, 1)), hash(i + float2(1, 1)), f.x), f.y);
}
static float peak(float2 p) { return 1 - abs(2 * noise(p) - 1); }

vertex float4 fullScreen(uint v [[vertex_id]]) {
    return float4(v == 1 ? 3 : -1, v == 2 ? 3 : -1, 0, 1);
}

// MARK: The window: a pale sky above eight bands of grey, one for each sound.

struct Scene {
    float2 size;
    float scale, dim, mist, flash, pad0, pad1;
    float4 band[8];                 // x: how far it has risen, y: sideways drift, z: slow change of shape
};

constant float bandTop[8]  = { 178, 194, 211, 229, 247, 265, 284, 306 };
constant float reach[8]    = { 30, 32, 22, 30, 28, 28, 24, 11 };                  // points it can rise
constant float crest[8]    = { .755, .668, .572, .474, .368, .258, .150, .040 };   // sampled from the photo
constant float foot[8]     = { .815, .752, .664, .566, .452, .330, .200, .040 };   // the mist each one fades into

// The outline of one band, 0…1. Each is shaped a little like its sound.
static float outline(int k, float x, float4 b) {
    float m = b.z + k * 17.0, d = x + b.y + k * 531.0;
    switch (k) {
        case 0:  return 0.66 * pow(peak(float2(d / 118, m)), 1.25) + 0.24 * peak(float2(d / 47, m)) + 0.10 * peak(float2(d / 17, m));   // thunder: distant peaks
        case 1:  return 0.82 * noise(float2(d / 120, m)) + 0.18 * noise(float2(d / 46, m));                                             // wind: long swells
        case 2:  return 0.55 * noise(float2(d / 84, m)) + 0.45 * pow(noise(float2(d / 19, m)), 2.2);                                     // birds: small perches
        case 3:  return 0.62 * noise(float2(d / 105, m)) + 0.26 * noise(float2(d / 33, m)) + 0.12 * noise(float2(d / 9, m));            // rain: roughened
        case 4:  return (0.5 + 0.5 * sin(d / 21)) * (0.35 + 0.65 * noise(float2(d / 120, m)));                                          // waves: a rolling line
        case 5:  return 0.55 * noise(float2(d / 80, m)) + 0.45 * noise(float2(d / 24, m * 1.6));                                        // stream: ripples
        case 6:  return 0.60 * noise(float2(d / 64, m)) + 0.28 * noise(float2(d / 21, m * 3)) + 0.12 * noise(float2(d / 8, m * 5));      // fire: a flicker
        default: return 0.55 * noise(float2(d / 88, m)) + 0.45 * noise(float2(d / 5, m * 2)) * noise(float2(d / 30, m));                // crickets: grass
    }
}

fragment float4 sceneFragment(float4 at [[position]], constant Scene &s [[buffer(0)]]) {
    float2 p = at.xy / s.scale;
    float3 sky = float3(mix(0.872, 0.892, smoothstep(40.0, 192.0, p.y)));
    // The thin warm light along the photo's horizon.
    float streak = noise(float2(p.x / 70, p.y / 5)) * noise(float2(p.x / 150 + 9, 2));
    sky += float3(0.075, 0.040, 0.018) * streak * exp(-pow((p.y - 172) / 17, 2.0));
    sky = (sky + s.flash * 0.35 * (1 - p.y / s.size.y)) * s.dim;

    float3 c = 0;
    float left = 1;                 // how much of what is behind still shows
    for (int k = 7; k >= 0; k--) {
        float lift = 7 + 5 * (1 - k / 7.0) + s.band[k].x * reach[k];
        float depth = p.y - (bandTop[k] - lift * outline(k, p.x, s.band[k]));
        float cover = clamp(depth / max(length(float2(dfdx(depth), dfdy(depth))), 1e-4) + 0.5, 0.0, 1.0);
        // Mist lies level, as it does in a valley, rather than following each peak down.
        float tone = mix(crest[k], foot[k], smoothstep(bandTop[k] - 0.75 * lift, bandTop[k] + 30, p.y)) * mix(1.0, s.dim, 1 - k / 8.0);
        tone = mix(tone, 0.80 * s.dim, s.mist * (0.62 - 0.085 * k));
        tone += s.flash * 0.10 * (1 - k / 7.0);
        c += left * cover * tone;
        left *= 1 - cover;
    }
    c += left * sky;
    c += (hash(at.xy) - 0.5) / 255;  // keeps the gradients from banding
    return float4(c, 1);
}

// MARK: Over the whole screen. White with a faint dark edge, so it shows on light and dark alike.

struct Air { float2 size, drift; float scale, fog, dim, flash; };

fragment float4 airFragment(float4 at [[position]], constant Air &a [[buffer(0)]]) {
    float2 p = at.xy / a.scale, uv = p / a.size;
    float4 c = float4(0, 0, 0, a.dim);
    if (a.fog > 0) {
        float2 q = float2(p.x, p.y * 2.4) / 460;
        float n = 0.58 * noise(q + float2(a.drift.x, 0)) + 0.28 * noise(q * 2.1 + float2(a.drift.y, 7)) + 0.14 * noise(q * 4.3 + float2(a.drift.x * 2, 3));
        float thick = clamp(a.fog * (0.45 + 0.55 * smoothstep(0.0, 1.0, uv.y)) * (0.30 + 1.4 * n), 0.0, 0.30);
        c = float4(float3(0.80 * thick), thick) + c * (1 - thick);
    }
    float glow = a.flash * (1 - 0.55 * uv.y);
    c = float4(float3(glow), glow) + c * (1 - glow);
    float dither = (hash(at.xy) - 0.5) / 255;
    return c.a > 0 ? clamp(c + dither, 0.0, 1.0) : c;
}

struct Mark { float2 at, along; float length, radius, strength, round; };
struct MarkOut { float4 position [[position]]; float2 q; float length [[flat]], radius [[flat]], strength [[flat]], round [[flat]]; };

vertex MarkOut markVertex(uint v [[vertex_id]], uint i [[instance_id]],
                          const device Mark *marks [[buffer(0)]], constant float2 &size [[buffer(1)]]) {
    Mark m = marks[i];
    float pad = m.radius * 2.6 + 1;
    float2 q = (float2(v & 1, v >> 1) * 2 - 1) * float2(m.length * 0.5 + pad, pad);
    float2 p = m.at + m.along * q.x + float2(-m.along.y, m.along.x) * q.y;
    MarkOut o;
    o.position = float4(p.x / size.x * 2 - 1, 1 - p.y / size.y * 2, 0, 1);
    o.q = q; o.length = m.length; o.radius = m.radius; o.strength = m.strength; o.round = m.round;
    return o;
}

fragment float4 markFragment(MarkOut in [[stage_in]]) {
    float light, dark;
    if (in.round > 0) {             // a snowflake, with a soft shadow below it so it shows on white
        float2 q = in.q / in.radius;
        light = 1 - smoothstep(0.30, 1.0, length(q));
        dark = 0.34 * (1 - smoothstep(0.0, 1.55, length(q - float2(0.30, 0.55))));
    } else {                        // a raindrop, brightest near its leading end
        float s = in.q.x / in.length + 0.5;
        float body = smoothstep(0.0, 0.8, s) * (1 - smoothstep(0.94, 1.03, s));
        float d = in.q.y / in.radius;
        light = body * exp(-d * d * 1.5);
        dark = body * 0.62 * exp(-(d - 1.5) * (d - 1.5) * 1.1);
    }
    light *= in.strength;
    dark *= in.strength;
    return float4(float3(light), light + dark * (1 - light));
}
"""
