#include "lull.h"
#include <algorithm>

// The same picture the Mac version draws on its graphics card, done here in a way that costs a processor very little:
// each band's outline is worked out once per column, and each row's greys once per row.

static const float bandTop[8] = {178, 194, 211, 229, 247, 265, 284, 306};
static const float reach[8] = {30, 32, 22, 30, 28, 28, 24, 11};                      // points it can rise
static const float crest[8] = {.755f, .668f, .572f, .474f, .368f, .258f, .150f, .040f};   // sampled from the photo
static const float foot[8] = {.815f, .752f, .664f, .566f, .452f, .330f, .200f, .040f};    // the mist each one fades into

static float peaks(float x, float y) { return 1 - std::fabs(2 * noise2(x, y) - 1); }

// The outline of one band, 0…1. Each is shaped a little like its sound.
static float outline(int k, float x, const Band &b) {
    const float m = b.shape + k * 17.0f, d = x + b.drift + k * 531.0f;
    switch (k) {
        case 0: return 0.66f * std::pow(peaks(d / 118, m), 1.25f) + 0.24f * peaks(d / 47, m) + 0.10f * peaks(d / 17, m);     // thunder: distant peaks
        case 1: return 0.82f * noise2(d / 120, m) + 0.18f * noise2(d / 46, m);                                               // wind: long swells
        case 2: return 0.55f * noise2(d / 84, m) + 0.45f * std::pow(noise2(d / 19, m), 2.2f);                                // birds: small perches
        case 3: return 0.62f * noise2(d / 105, m) + 0.26f * noise2(d / 33, m) + 0.12f * noise2(d / 9, m);                    // rain: roughened
        case 4: return (0.5f + 0.5f * std::sin(d / 21)) * (0.35f + 0.65f * noise2(d / 120, m));                              // waves: a rolling line
        case 5: return 0.55f * noise2(d / 80, m) + 0.45f * noise2(d / 24, m * 1.6f);                                         // stream: ripples
        case 6: return 0.60f * noise2(d / 64, m) + 0.28f * noise2(d / 21, m * 3) + 0.12f * noise2(d / 8, m * 5);             // fire: a flicker
        default: return 0.55f * noise2(d / 88, m) + 0.45f * noise2(d / 5, m * 2) * noise2(d / 30, m);                        // crickets: grass
    }
}

void Backdrop::draw(uint32_t *pixels, int w, int h, float scale, const Band *bands, float dim, float mist, float flash) {
    static float grain[64][64];                        // keeps the gradients from banding
    if (w != width || h != height) {
        width = w; height = h;
        for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) grain[y][x] = hash2(x + 0.5f, y + 0.5f) - 0.5f;
        // The thin warm light along the photo's horizon never changes, so it is kept.
        streak.assign(size_t(w) * h, 0);
        for (int y = 0; y < h; y++) {
            const float py = (y + 0.5f) / scale, off = (py - 172) / 17, glowing = std::exp(-off * off);
            if (glowing < 0.002f) continue;
            for (int x = 0; x < w; x++) {
                const float px = (x + 0.5f) / scale;
                streak[size_t(y) * w + x] = noise2(px / 70, py / 5) * noise2(px / 150 + 9, 2) * glowing * 255;
            }
        }
        edge.assign(size_t(w) * 8, 0);
        slope.assign(size_t(w) * 8, 0);
    }
    float lift[8], highest[8];
    for (int k = 0; k < 8; k++) {
        lift[k] = 7 + 5 * (1 - k / 7.0f) + bands[k].rise * reach[k];
        float *e = &edge[size_t(k) * w], *s = &slope[size_t(k) * w];
        for (int x = 0; x < w; x++) e[x] = (bandTop[k] - lift[k] * outline(k, (x + 0.5f) / scale, bands[k])) * scale;      // in pixels
        highest[k] = 1e9f;
        for (int x = 0; x < w; x++) {
            const float step = x + 1 < w ? e[x + 1] - e[x] : e[x] - e[x - 1];
            s[x] = 1 / std::sqrt(1 + step * step);
            highest[k] = std::min(highest[k], e[x]);
        }
    }
    for (int y = 0; y < h; y++) {
        const float py = (y + 0.5f) / scale, at = y + 0.5f;
        const float glow = flash * 0.35f * (1 - py * scale / h);
        const float sky = (lerp(0.872f, 0.892f, smoothstep(40, 192, py)) + glow) * dim * 255;
        float tone[8];
        int first = 8;                                 // the furthest band that reaches this row
        for (int k = 0; k < 8; k++) {
            // Mist lies level, as it does in a valley, rather than following each peak down.
            float t = lerp(crest[k], foot[k], smoothstep(bandTop[k] - 0.75f * lift[k], bandTop[k] + 30, py)) * lerp(1, dim, 1 - k / 8.0f);
            t = lerp(t, 0.80f * dim, mist * (0.62f - 0.085f * k));
            tone[k] = (t + flash * 0.10f * (1 - k / 7.0f)) * 255;
            if (first == 8 && at > highest[k] - 1) first = k;
        }
        uint32_t *row = pixels + size_t(y) * w;
        const float *warm = &streak[size_t(y) * w], *dust = grain[y & 63];
        for (int x = 0; x < w; x++) {
            float c = 0, left = 1;
            for (int k = 7; k >= first; k--) {
                const float cover = clamp01((at - edge[size_t(k) * w + x]) * slope[size_t(k) * w + x] + 0.5f);
                c += left * cover * tone[k];
                left *= 1 - cover;
                if (left < 0.002f) break;
            }
            c += left * sky + dust[x & 63] + 0.5f;
            const float s = left * dim * warm[x];
            const auto byte = [](float v) { return uint32_t(v < 0 ? 0 : v > 255 ? 255 : v); };
            row[x] = 0xFF000000u | byte(c + s * 0.075f) << 16 | byte(c + s * 0.040f) << 8 | byte(c + s * 0.018f);
        }
    }
}
