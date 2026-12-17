#include "ambient.h"

#include <math.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif

// Sounds are made in short blocks. Filters and slow movement update once per block;
// anything the ear could hear stepping is computed per sample.
#define BLOCK 32
#define TAU 6.28318530718f

// MARK: - Building blocks

typedef struct { uint32_t s; } Rng;

static inline uint32_t bits(Rng *r) {
    uint32_t x = r->s;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return r->s = x;
}
static inline float rnd(Rng *r) { return (float)(bits(r) >> 8) * (1.0f / 16777216.0f); }
static inline float noise(Rng *r) { return (float)(int32_t)bits(r) * (1.0f / 2147483648.0f); }
static inline float between(Rng *r, float lo, float hi) { return lo + (hi - lo) * rnd(r); }
static inline float between_log(Rng *r, float lo, float hi) { return lo * powf(hi / lo, rnd(r)); }

static inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static inline float smooth(float x) { x = clamp01(x); return x * x * (3 - 2 * x); }

// sin(2π·turns) for turns in 0…1, to about 0.1 %.
static inline float sine(float turns) {
    float x = turns - 0.5f;
    float y = x * (8.0f - 16.0f * fabsf(x));
    return -(y * (0.775f + 0.225f * fabsf(y)));
}

// Equal-power placement, pan −1…1.
static inline void place(float pan, float gain, float *left, float *right) {
    float a = (pan + 1) * 0.125f;               // 0…¼ turn
    *left = gain * sine(a + 0.25f);
    *right = gain * sine(a);
}

// A slow wander between random heights, 0…1. Advance once per block.
typedef struct { float from, to, at, step; } Drift;

static void drift_init(Drift *d, float hz, float fs, Rng *r) {
    d->from = rnd(r); d->to = rnd(r); d->at = rnd(r);
    d->step = hz * BLOCK / fs;
}
static inline float drift(Drift *d, Rng *r) {
    d->at += d->step;
    if (d->at >= 1) { d->at -= 1; d->from = d->to; d->to = rnd(r); }
    return d->from + (d->to - d->from) * smooth(d->at);
}

// Pink noise (Paul Kellet's filter).
typedef struct { float b[7]; } Pink;

static inline float pink(Pink *p, float w) {
    float *b = p->b;
    b[0] = 0.99886f * b[0] + w * 0.0555179f;
    b[1] = 0.99332f * b[1] + w * 0.0750759f;
    b[2] = 0.96900f * b[2] + w * 0.1538520f;
    b[3] = 0.86650f * b[3] + w * 0.3104856f;
    b[4] = 0.55000f * b[4] + w * 0.5329522f;
    b[5] = -0.7616f * b[5] - w * 0.0168980f;
    float y = b[0] + b[1] + b[2] + b[3] + b[4] + b[5] + b[6] + w * 0.5362f;
    b[6] = w * 0.115926f;
    return y * 0.2f;
}

// Brown noise: a leaky integrator.
typedef struct { float y; } Brown;
static inline float brown(Brown *b, float w) { return b->y = 0.9965f * b->y + 0.075f * w; }

typedef struct { float y, k; } OnePole;
static void onepole_set(OnePole *f, float hz, float fs) { f->k = 1 - expf(-TAU * hz / fs); }
static inline float onepole(OnePole *f, float x) { return f->y += f->k * (x - f->y); }

// State-variable filter, stable while its pitch is moving.
typedef struct { float s1, s2, a1, a2, a3, k; } Svf;

static void svf_set(Svf *f, float hz, float q, float fs) {
    float g = tanf(0.5f * TAU * fminf(hz, fs * 0.45f) / fs);
    f->k = 1 / q;
    f->a1 = 1 / (1 + g * (g + f->k));
    f->a2 = g * f->a1;
    f->a3 = g * f->a2;
}
static inline void svf(Svf *f, float x, float *low, float *band, float *high) {
    float v3 = x - f->s2;
    float v1 = f->a1 * f->s1 + f->a2 * v3;
    float v2 = f->s2 + f->a2 * f->s1 + f->a3 * v3;
    f->s1 = 2 * v1 - f->s1;
    f->s2 = 2 * v2 - f->s2;
    *low = v2; *band = f->k * v1; *high = x - f->k * v1 - v2;
}
static inline float svf_low(Svf *f, float x) { float l, b, h; svf(f, x, &l, &b, &h); return l; }
static inline float svf_band(Svf *f, float x) { float l, b, h; svf(f, x, &l, &b, &h); return b; }
static inline float svf_high(Svf *f, float x) { float l, b, h; svf(f, x, &l, &b, &h); return h; }

// A bubble closing under water: a short sine whose pitch and decay both follow from the
// bubble's size (Minnaert; van den Doel 2005). Drips and streams are made of these.
typedef struct { float phase, step, bend, amp, decay, left, right; } Bubble;

static void bubble_start(Bubble *b, float hz, float rise, float amp, float pan, float fs) {
    float radius = 3.0f / hz;
    float damping = 0.13f / radius + 0.0072f * powf(radius, -1.5f);
    b->phase = 0;
    b->step = hz / fs;
    b->bend = 1 + rise * damping / fs;
    b->amp = 1;
    b->decay = expf(-damping / fs);
    place(pan, amp, &b->left, &b->right);
}
static inline void bubble_add(Bubble *b, float *left, float *right) {
    if (b->amp < 0.0005f) return;
    b->phase += b->step;
    if (b->phase >= 1) b->phase -= 1;
    b->step *= b->bend;
    b->amp *= b->decay;
    float y = b->amp * sine(b->phase);
    *left += y * b->left;
    *right += y * b->right;
}
static inline Bubble *bubble_free(Bubble *pool, int count) {
    Bubble *quietest = pool;
    for (int i = 0; i < count; i++) {
        if (pool[i].amp < 0.0005f) return &pool[i];
        if (pool[i].amp < quietest->amp) quietest = &pool[i];
    }
    return quietest->amp < 0.05f ? quietest : NULL;
}

// MARK: - Rain: a soft sheet of noise with thousands of separate drops in front of it

enum { PATTER = 8, DRIPS = 14 };

typedef struct {
    Rng rng;
    Pink pink[2];
    Svf floor[2], patter[PATTER];
    OnePole roof[2];
    float patterL[PATTER], patterR[PATTER];
    Bubble drips[DRIPS];
    Drift swell, density;
} Rain;

static void rain_init(Rain *v, float fs) {
    static const float hz[PATTER]  = { 1500, 2100, 2800, 3600, 4500, 5600, 6900, 8400 };
    static const float pan[PATTER] = { -.7f, .5f, -.25f, .85f, -.9f, .1f, -.5f, .65f };
    for (int c = 0; c < 2; c++) {
        svf_set(&v->floor[c], 300, 0.6f, fs);
        onepole_set(&v->roof[c], 7500, fs);
    }
    for (int k = 0; k < PATTER; k++) {
        svf_set(&v->patter[k], hz[k], 3.2f, fs);
        place(pan[k], 1, &v->patterL[k], &v->patterR[k]);
    }
    drift_init(&v->swell, 0.13f, fs, &v->rng);
    drift_init(&v->density, 0.45f, fs, &v->rng);
}

static void rain_block(Rain *v, float fs, float *L, float *R) {
    Rng *r = &v->rng;
    float swell = 0.74f + 0.26f * drift(&v->swell, r);
    float drops = (420 + 900 * drift(&v->density, r)) / fs;
    float drips = 15 / fs;

    for (int i = 0; i < BLOCK; i++) {
        float l = onepole(&v->roof[0], svf_high(&v->floor[0], pink(&v->pink[0], noise(r)))) * swell;
        float q = onepole(&v->roof[1], svf_high(&v->floor[1], pink(&v->pink[1], noise(r)))) * swell;

        int struck = -1;
        float force = 0;
        if (rnd(r) < drops) {
            struck = (int)(bits(r) >> 29);
            force = rnd(r); force *= force; force *= force * 6.5f;
        }
        for (int k = 0; k < PATTER; k++) {
            float y = svf_band(&v->patter[k], k == struck ? force : 0);
            l += y * v->patterL[k];
            q += y * v->patterR[k];
        }
        if (rnd(r) < drips) {
            Bubble *b = bubble_free(v->drips, DRIPS);
            float a = rnd(r);
            if (b) bubble_start(b, between_log(r, 750, 2900), 0.12f, 0.32f * a * a * a, between(r, -.9f, .9f), fs);
        }
        for (int k = 0; k < DRIPS; k++) bubble_add(&v->drips[k], &l, &q);
        L[i] = l; R[i] = q;
    }
}

// MARK: - Wind: noise through low, slowly wandering resonances, louder and higher in the gusts

typedef struct {
    Rng rng;
    Pink pink[2];
    Svf body[2], moan[2], whistle[2], leaves[2];
    Drift slow, mid, quick, side[2], reed[2];
} Wind;

static void wind_init(Wind *v, float fs) {
    drift_init(&v->slow, 0.11f, fs, &v->rng);
    drift_init(&v->mid, 0.33f, fs, &v->rng);
    drift_init(&v->quick, 1.2f, fs, &v->rng);
    for (int c = 0; c < 2; c++) {
        drift_init(&v->side[c], 0.27f, fs, &v->rng);
        drift_init(&v->reed[c], 0.7f, fs, &v->rng);
        svf_set(&v->leaves[c], 2600, 0.6f, fs);
    }
}

static void wind_block(Wind *v, float fs, float *L, float *R) {
    Rng *r = &v->rng;
    float common = 0.55f * drift(&v->slow, r) + 0.30f * drift(&v->mid, r) + 0.15f * drift(&v->quick, r);
    float *out[2] = { L, R };
    for (int c = 0; c < 2; c++) {
        float gust = smooth((0.72f * common + 0.28f * drift(&v->side[c], r) - 0.18f) / 0.64f);
        float reed = drift(&v->reed[c], r);
        svf_set(&v->body[c], 170 + 620 * gust, 0.75f, fs);
        svf_set(&v->moan[c], 300 + 330 * gust + 70 * reed, 7, fs);
        svf_set(&v->whistle[c], 720 + 760 * gust + 130 * reed, 12, fs);
        float body = 0.34f + 0.9f * gust;
        float moan = 0.10f + 0.75f * gust * gust;
        float whistle = 0.5f * gust * gust * gust;
        float leaves = 0.015f + 0.10f * gust * gust;
        for (int i = 0; i < BLOCK; i++) {
            float n = pink(&v->pink[c], noise(r));
            out[c][i] = svf_low(&v->body[c], n) * body
                      + svf_band(&v->moan[c], n) * moan
                      + svf_band(&v->whistle[c], n) * whistle
                      + svf_high(&v->leaves[c], n) * leaves;
        }
    }
}

// MARK: - Waves: three overlapping breakers, each a build, a break and a long hiss back down the sand

enum { BREAKERS = 3 };

typedef struct {
    float t, rise, fall, length, left, right;
    Pink pink[2];
    Svf body[2], foam[2];
} Breaker;

typedef struct {
    Rng rng;
    Breaker breakers[BREAKERS];
    Pink far[2];
    OnePole farLow[2];
    Drift fizz[2], sea;
} Waves;

static void breaker_start(Breaker *b, Rng *r, float fs) {
    b->t = -between(r, 1.0f, 4.5f);                 // a pause before it begins to build
    b->rise = between(r, 2.8f, 4.4f);
    b->fall = between(r, 1.9f, 3.0f);
    b->length = b->rise + 5.0f * b->fall;
    place(between(r, -.55f, .55f), between(r, 0.6f, 1.0f), &b->left, &b->right);
    for (int c = 0; c < 2; c++) svf_set(&b->foam[c], between(r, 2600, 3600), 0.6f, fs);
}

static void waves_init(Waves *v, float fs) {
    for (int k = 0; k < BREAKERS; k++) {
        breaker_start(&v->breakers[k], &v->rng, fs);
        // Spread them out, with the first already on its way in.
        v->breakers[k].t = k == 0 ? 0.6f : -5.5f * k;
    }
    for (int c = 0; c < 2; c++) {
        onepole_set(&v->farLow[c], 320, fs);
        drift_init(&v->fizz[c], 19, fs, &v->rng);
    }
    drift_init(&v->sea, 0.2f, fs, &v->rng);
}

static void waves_block(Waves *v, float fs, float *L, float *R) {
    Rng *r = &v->rng;
    float *out[2] = { L, R };
    float sea = 0.20f + 0.14f * drift(&v->sea, r);
    float fizz[2] = { 0.55f + 0.45f * drift(&v->fizz[0], r), 0.55f + 0.45f * drift(&v->fizz[1], r) };
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < BLOCK; i++)
            out[c][i] = onepole(&v->farLow[c], pink(&v->far[c], noise(r))) * sea;

    for (int k = 0; k < BREAKERS; k++) {
        Breaker *b = &v->breakers[k];
        b->t += BLOCK / fs;
        if (b->t > b->length) breaker_start(b, r, fs);
        if (b->t <= 0) continue;

        float body, bright, foam;
        if (b->t < b->rise) {
            float u = b->t / b->rise;
            body = u * u * (0.35f + 0.65f * u);
            bright = u * u * u * u;
            foam = 0.45f * bright * bright;
        } else {
            float u = b->t - b->rise;
            // The last second eases to nothing so the next one can start from silence.
            float end = smooth((b->length - b->t) / 1.2f);
            body = expf(-u / b->fall) * end;
            bright = expf(-u / (b->fall * 0.55f));
            foam = (0.45f + 0.55f * (1 - expf(-u / 0.3f))) * expf(-u / (b->fall * 1.35f)) * end;
        }
        float side[2] = { b->left, b->right };
        for (int c = 0; c < 2; c++) {
            svf_set(&b->body[c], 240 + 3600 * bright, 0.65f, fs);
            float gb = body * side[c], gf = 0.085f * foam * fizz[c] * side[c];
            for (int i = 0; i < BLOCK; i++) {
                float n = pink(&b->pink[c], noise(r));
                out[c][i] += svf_low(&b->body[c], n) * gb + svf_high(&b->foam[c], noise(r)) * gf;
            }
        }
    }
}

// MARK: - Stream: hundreds of small bubbles a second, gurgling in four different spots

enum { BUBBLES = 72, SPOTS = 4 };

typedef struct {
    Rng rng;
    Bubble bubbles[BUBBLES];
    Drift gurgle[SPOTS], flow[2];
    Pink pink[2];
    Svf bed[2], bedLow[2];
} Stream;

static void stream_init(Stream *v, float fs) {
    static const float pace[SPOTS] = { 1.7f, 2.6f, 3.4f, 4.6f };
    for (int k = 0; k < SPOTS; k++) drift_init(&v->gurgle[k], pace[k], fs, &v->rng);
    for (int c = 0; c < 2; c++) {
        drift_init(&v->flow[c], 0.8f, fs, &v->rng);
        svf_set(&v->bed[c], 1500, 0.55f, fs);
        svf_set(&v->bedLow[c], 4200, 0.7f, fs);
    }
}

static void stream_block(Stream *v, float fs, float *L, float *R) {
    static const float centre[SPOTS] = { 480, 820, 1350, 2200 };
    static const float pan[SPOTS]    = { -.45f, .4f, -.15f, .6f };
    static const float rate[SPOTS]   = { 46, 84, 110, 90 };
    static const float gain[SPOTS]   = { .42f, .40f, .30f, .20f };
    Rng *r = &v->rng;
    float chance[SPOTS], lift[SPOTS];
    for (int k = 0; k < SPOTS; k++) {
        float g = drift(&v->gurgle[k], r);
        chance[k] = rate[k] * (0.12f + 1.9f * g * g) / fs;
        lift[k] = 0.8f + 0.45f * g;
    }
    float flow[2] = { 0.10f + 0.07f * drift(&v->flow[0], r), 0.10f + 0.07f * drift(&v->flow[1], r) };
    for (int i = 0; i < BLOCK; i++) {
        float l = svf_low(&v->bedLow[0], svf_band(&v->bed[0], pink(&v->pink[0], noise(r)))) * flow[0];
        float q = svf_low(&v->bedLow[1], svf_band(&v->bed[1], pink(&v->pink[1], noise(r)))) * flow[1];
        for (int k = 0; k < SPOTS; k++) {
            if (rnd(r) >= chance[k]) continue;
            Bubble *b = bubble_free(v->bubbles, BUBBLES);
            if (!b) break;
            float a = rnd(r);
            bubble_start(b, centre[k] * lift[k] * between_log(r, 0.66f, 1.55f), between(r, 0.04f, 0.22f),
                         gain[k] * (0.08f + 0.92f * a * a * a), pan[k] + between(r, -.35f, .35f), fs);
        }
        for (int k = 0; k < BUBBLES; k++) bubble_add(&v->bubbles[k], &l, &q);
        L[i] = l; R[i] = q;
    }
}

// MARK: - Fire: a low flutter, a little hiss, and crackles that arrive in clusters

enum { CRACKLES = 16 };

typedef struct {
    float amp, decay, left, right;
    float knock, knockDecay, phase, step;
    Svf tone;
} Crackle;

typedef struct {
    Rng rng;
    Crackle crackles[CRACKLES];
    Brown deep[2];
    Pink pink[2];
    Svf flameLow[2], flameHigh[2], hiss[2];
    Drift flutter[2], breath, mood, sizzle;
} Fire;

static void fire_init(Fire *v, float fs) {
    for (int c = 0; c < 2; c++) {
        svf_set(&v->flameLow[c], 330, 0.6f, fs);
        svf_set(&v->flameHigh[c], 110, 0.7f, fs);
        svf_set(&v->hiss[c], 3400, 0.6f, fs);
        drift_init(&v->flutter[c], 7.5f, fs, &v->rng);
    }
    drift_init(&v->breath, 0.5f, fs, &v->rng);
    drift_init(&v->mood, 0.65f, fs, &v->rng);
    drift_init(&v->sizzle, 1.4f, fs, &v->rng);
}

static void crackle_start(Crackle *c, Rng *r, float fs) {
    float a = rnd(r); a *= a; a *= a;                       // mostly small, now and then a proper snap
    place(between(r, -.6f, .6f), 0.20f + 1.25f * a, &c->left, &c->right);
    c->amp = 1;
    c->decay = expf(-1 / (fs * between_log(r, 0.0007f, 0.0055f)));
    svf_set(&c->tone, between_log(r, 1100, 6800), between(r, 0.8f, 2.6f), fs);
    c->knock = 0.30f * a;
    c->knockDecay = expf(-1 / (fs * 0.011f));
    c->phase = 0;
    c->step = between(r, 170, 330) / fs;
}

static void fire_block(Fire *v, float fs, float *L, float *R) {
    Rng *r = &v->rng;
    float *out[2] = { L, R };
    float breath = 0.6f + 0.4f * drift(&v->breath, r);
    float s = drift(&v->sizzle, r), sizzle = 0.035f + 0.11f * s * s * s;
    for (int c = 0; c < 2; c++) {
        float flame = breath * (0.45f + 0.55f * drift(&v->flutter[c], r));
        for (int i = 0; i < BLOCK; i++) {
            float w = noise(r);
            float low = svf_high(&v->flameHigh[c], svf_low(&v->flameLow[c], brown(&v->deep[c], w)));
            out[c][i] = low * flame * 0.30f + svf_high(&v->hiss[c], pink(&v->pink[c], w)) * sizzle;
        }
    }
    float mood = drift(&v->mood, r);
    float chance = (1.5f + 34 * mood * mood * mood) / fs;
    for (int i = 0; i < BLOCK; i++) {
        if (rnd(r) < chance)
            for (int k = 0; k < CRACKLES; k++)
                if (v->crackles[k].amp < 0.001f && v->crackles[k].knock < 0.001f) {
                    crackle_start(&v->crackles[k], r, fs);
                    break;
                }
        for (int k = 0; k < CRACKLES; k++) {
            Crackle *c = &v->crackles[k];
            if (c->amp < 0.001f && c->knock < 0.001f) continue;
            c->phase += c->step;
            if (c->phase >= 1) c->phase -= 1;
            float y = svf_band(&c->tone, noise(r) * c->amp) + c->knock * sine(c->phase);
            c->amp *= c->decay;
            c->knock *= c->knockDecay;
            L[i] += y * c->left;
            R[i] += y * c->right;
        }
    }
}

// MARK: - Thunder: mostly far off. Several rolls tumble over each other while the tone sinks

enum { STRIKES = 3, ROLLS = 9 };

typedef struct { float at, attack, decay, amp; } Roll;

typedef struct {
    bool on;
    float t, length, gain, bright, dark, sink, left, right, level;
    int count;
    Roll rolls[ROLLS];
    Svf tone[2];
} Strike;

typedef struct {
    Rng rng;
    Brown deep[2];
    Pink pink[2];
    OnePole bedLow[2];
    Strike strikes[STRIKES];
    float wait;
    Drift tremble[2], bed;
} Thunder;

static void thunder_init(Thunder *v, float fs) {
    for (int c = 0; c < 2; c++) {
        onepole_set(&v->bedLow[c], 150, fs);
        drift_init(&v->tremble[c], 9, fs, &v->rng);
    }
    drift_init(&v->bed, 0.16f, fs, &v->rng);
    v->wait = 0.35f;
}

static void strike_start(Thunder *v) {
    Rng *r = &v->rng;
    Strike *s = NULL;
    for (int k = 0; k < STRIKES && !s; k++) if (!v->strikes[k].on) s = &v->strikes[k];
    if (!s) return;

    float far = between(r, 0.15f, 1);                         // never right overhead
    s->on = true;
    s->t = 0;
    s->level = 0;
    s->gain = 1.05f - 0.5f * far;
    s->bright = 1500 - 1100 * far;
    s->dark = 130 + 50 * rnd(r);
    s->sink = 0.7f + 1.5f * far;
    s->count = 4 + (int)(rnd(r) * (ROLLS - 3));
    place(between(r, -.6f, .6f), 1, &s->left, &s->right);
    float spread = between(r, 1.6f, 4.2f), end = 0;
    for (int k = 0; k < s->count; k++) {
        Roll *q = &s->rolls[k];
        q->at = k == 0 ? 0 : spread * powf(rnd(r), 1.3f);
        q->attack = between(r, 0.09f, 0.18f) + 0.40f * far;
        q->decay = between(r, 0.35f, 1.25f);
        q->amp = (k == 0 ? 1 : between(r, 0.35f, 0.95f)) * expf(-0.32f * q->at);
        end = fmaxf(end, q->at + q->attack + 6 * q->decay);
    }
    s->length = end;
}

static void thunder_block(Thunder *v, float fs, float *L, float *R, float *send) {
    Rng *r = &v->rng;
    float *out[2] = { L, R };
    v->wait -= BLOCK / fs;
    if (v->wait <= 0) {
        strike_start(v);
        v->wait = between(r, 9, 24);
    }
    float bed = drift(&v->bed, r); bed = 0.05f + 0.16f * bed * bed;
    float tremble[2] = { 0.45f + 0.55f * drift(&v->tremble[0], r), 0.45f + 0.55f * drift(&v->tremble[1], r) };

    float from[STRIKES], to[STRIKES];
    for (int k = 0; k < STRIKES; k++) {
        Strike *s = &v->strikes[k];
        if (!s->on) continue;
        s->t += BLOCK / fs;
        float e = 0;
        for (int j = 0; j < s->count; j++) {
            Roll *q = &s->rolls[j];
            float u = s->t - q->at;
            if (u > 0) e += q->amp * (u < q->attack ? smooth(u / q->attack) : expf(-(u - q->attack) / q->decay));
        }
        e *= s->gain;
        from[k] = s->level; to[k] = s->level = e;
        float hz = s->dark + s->bright * expf(-s->t / s->sink);
        for (int c = 0; c < 2; c++) svf_set(&s->tone[c], hz, 0.8f, fs);
        if (s->t > s->length) s->on = false;
    }
    for (int c = 0; c < 2; c++)
        for (int i = 0; i < BLOCK; i++) {
            float w = noise(r);
            float n = 0.8f * brown(&v->deep[c], w) + 0.5f * pink(&v->pink[c], w);
            float y = onepole(&v->bedLow[c], n) * bed, boom = 0;
            for (int k = 0; k < STRIKES; k++) {
                Strike *s = &v->strikes[k];
                if (!s->on) continue;
                float e = from[k] + (to[k] - from[k]) * (float)i / BLOCK;
                boom += svf_low(&s->tone[c], n) * e * tremble[c] * (c ? s->right : s->left);
            }
            // A little saturation gives small speakers something to play.
            boom = tanhf(1.7f * boom);
            out[c][i] = y + boom;
            send[i] += 0.35f * boom;
        }
}

// MARK: - Birds: a handful of singers, each with its own song that it repeats, varies and moves on from

enum { SINGERS = 6, NOTES = 20 };

typedef struct { float from, mid, to, length, gap, shakeHz, shake, amp; } Note;

typedef struct {
    Note notes[NOTES];
    int count, index;         // index −1 while resting
    float t, wait, pitch, phase, shakePhase;
    float restLo, restHi, left, right, send;
    int renditions;
} Singer;

typedef struct {
    Rng rng;
    Singer singers[SINGERS];
    Pink air[2];
    Svf airBand[2];
    Drift breeze;
} Birds;

static void singer_learn(Singer *s, int kind, Rng *r) {
    float gain = 0.5f, send = 0.5f;
    s->count = 0;
    s->restLo = 3; s->restHi = 9;
    #define ADD(...) do { if (s->count < NOTES) s->notes[s->count++] = (Note){ __VA_ARGS__ }; } while (0)
    switch (kind) {
        case 0: {   // two long clear whistles, the second lower
            float f = between(r, 3300, 3900);
            ADD(f * 1.02f, f, f * 0.985f, 0.38f, 0.07f, 0, 0, 0.9f);
            ADD(f * 0.875f, f * 0.87f, f * 0.86f, 0.46f, 0, 0, 0, 0.8f);
            gain = 0.42f; send = 0.7f;
            break;
        }
        case 1: {   // a relaxed string of slurred notes
            int n = 4 + (int)(rnd(r) * 4);
            for (int k = 0; k < n; k++) {
                float a = between(r, 2100, 3000), b = between(r, 2300, 3300);
                ADD(a, 0.5f * (a + b) + between(r, -250, 450), b, between(r, 0.13f, 0.24f), between(r, 0.07f, 0.17f), 0, 0, between(r, 0.6f, 1));
            }
            gain = 0.46f; send = 0.5f;
            break;
        }
        case 2: {   // a quick run of falling notes
            int n = 7 + (int)(rnd(r) * 9);
            float top = between(r, 4700, 5600), slide = between(r, -70, 30);
            for (int k = 0; k < n; k++)
                ADD(top + slide * k, top * 0.86f + slide * k, top * 0.68f + slide * k, 0.045f, 0.032f, 0, 0, 0.55f + 0.45f * (float)k / n);
            gain = 0.22f; send = 0.8f;
            s->restLo = 5; s->restHi = 13;
            break;
        }
        case 3: {   // small, spaced-out chips
            int n = 2 + (int)(rnd(r) * 4);
            float f = between(r, 4600, 5600);
            for (int k = 0; k < n; k++)
                ADD(f * 1.12f, f, f * 0.8f, 0.032f, between(r, 0.28f, 0.62f), 0, 0, between(r, 0.6f, 1));
            gain = 0.26f; send = 0.5f;
            break;
        }
        case 4: {   // one held note, then a shimmering flourish, from deep in the trees
            float f = between(r, 2000, 2600);
            ADD(f, f, f, 0.5f, 0.03f, 0, 0, 0.8f);
            ADD(f * 1.5f, f * 1.7f, f * 1.45f, 0.26f, 0.02f, 31, 330, 0.75f);
            ADD(f * 1.25f, f * 1.4f, f * 1.15f, 0.34f, 0, 24, 260, 0.55f);
            gain = 0.30f; send = 1.3f;
            s->restLo = 6; s->restHi = 14;
            break;
        }
        default: {  // a low, round coo
            float f = between(r, 440, 520);
            ADD(f * 0.86f, f * 1.16f, f * 0.98f, 0.52f, 0.10f, 0, 0, 0.8f);
            ADD(f * 0.97f, f, f * 0.95f, 0.46f, 0.30f, 0, 0, 1);
            ADD(f * 0.97f, f, f * 0.95f, 0.46f, 0.30f, 0, 0, 0.95f);
            ADD(f * 0.96f, f * 0.99f, f * 0.94f, 0.50f, 0, 0, 0, 0.85f);
            gain = 0.17f; send = 0.7f;
            s->restLo = 9; s->restHi = 20;
            break;
        }
    }
    #undef ADD
    gain *= between(r, 0.55f, 1);
    place(between(r, -.85f, .85f), gain, &s->left, &s->right);
    s->send = gain * send * 0.24f;
    s->renditions = 4 + (int)(rnd(r) * 6);
}

static void birds_init(Birds *v, float fs) {
    for (int k = 0; k < SINGERS; k++) {
        singer_learn(&v->singers[k], k, &v->rng);
        v->singers[k].index = -1;
        v->singers[k].wait = 0.3f + 1.9f * k;
    }
    for (int c = 0; c < 2; c++) svf_set(&v->airBand[c], 900, 0.5f, fs);
    drift_init(&v->breeze, 0.15f, fs, &v->rng);
}

static void birds_block(Birds *v, float fs, float *L, float *R, float *send) {
    Rng *r = &v->rng;
    float breeze = 0.010f + 0.010f * drift(&v->breeze, r), dt = 1 / fs;
    for (int i = 0; i < BLOCK; i++) {
        L[i] = svf_band(&v->airBand[0], pink(&v->air[0], noise(r))) * breeze;
        R[i] = svf_band(&v->airBand[1], pink(&v->air[1], noise(r))) * breeze;
    }
    for (int k = 0; k < SINGERS; k++) {
        Singer *s = &v->singers[k];
        for (int i = 0; i < BLOCK; i++) {
            if (s->index < 0) {
                s->wait -= dt;
                if (s->wait > 0) continue;
                if (--s->renditions <= 0) singer_learn(s, (int)(rnd(r) * 6), r);
                s->index = 0;
                s->t = 0;
                s->pitch = between(r, 0.985f, 1.015f);
            }
            Note *n = &s->notes[s->index];
            s->t += dt;
            if (s->t >= n->length) {
                if (s->t >= n->length + n->gap) {
                    s->t = 0;
                    if (++s->index >= s->count) {
                        s->index = -1;
                        s->wait = between(r, s->restLo, s->restHi);
                    }
                }
                continue;
            }
            float u = s->t / n->length, v1 = 1 - u;
            float hz = (v1 * v1 * n->from + 2 * u * v1 * n->mid + u * u * n->to) * s->pitch;
            if (n->shakeHz > 0) {
                s->shakePhase += n->shakeHz * dt;
                if (s->shakePhase >= 1) s->shakePhase -= 1;
                hz += n->shake * sine(s->shakePhase);
            }
            s->phase += hz * dt;
            if (s->phase >= 1) s->phase -= 1;
            // Soft shoulders, at most 18 ms, so notes never click.
            float edge = fminf(0.018f, n->length * 0.4f);
            float env = smooth(s->t / edge) * smooth((n->length - s->t) / (edge * 1.6f)) * n->amp;
            float twice = s->phase * 2; if (twice >= 1) twice -= 1;
            float y = (sine(s->phase) + 0.07f * sine(twice)) * env;
            L[i] += y * s->left;
            R[i] += y * s->right;
            send[i] += y * s->send;
        }
    }
}

// MARK: - Crickets: a few nearby, chirping at their own pace, over a distant chorus

enum { CHIRPERS = 5 };

typedef struct {
    float t, period, hz, phase, pulse, pulseGap, left, right, active, loud, target;
    int pulses;
} Chirper;

typedef struct {
    Rng rng;
    Chirper chirpers[CHIRPERS];
    float throb[2];
    Svf low[2], high[2];
    Drift chorus[2], night;
    Pink air[2];
    OnePole airLow[2];
} Crickets;

static void crickets_init(Crickets *v, float fs) {
    static const float hz[CHIRPERS]   = { 4180, 4420, 4650, 4310, 4870 };
    static const float pan[CHIRPERS]  = { -.65f, .55f, .15f, -.2f, .85f };
    static const float gain[CHIRPERS] = { .50f, .36f, .24f, .16f, .20f };
    for (int k = 0; k < CHIRPERS; k++) {
        Chirper *c = &v->chirpers[k];
        c->hz = hz[k];
        c->pulses = 3 + (k & 1);
        c->pulse = between(&v->rng, 0.014f, 0.019f);
        c->pulseGap = between(&v->rng, 0.030f, 0.037f);
        c->period = between(&v->rng, 0.46f, 0.78f);
        c->t = rnd(&v->rng) * c->period;
        c->active = between(&v->rng, 6, 20);
        c->loud = c->target = 1;
        place(pan[k], gain[k], &c->left, &c->right);
    }
    for (int c = 0; c < 2; c++) {
        drift_init(&v->chorus[c], 0.22f, fs, &v->rng);
        onepole_set(&v->airLow[c], 500, fs);
        svf_set(&v->low[c], c ? 3180 : 3010, 13, fs);
        svf_set(&v->high[c], c ? 4960 : 5240, 16, fs);
    }
    drift_init(&v->night, 0.1f, fs, &v->rng);
}

static void crickets_block(Crickets *v, float fs, float *L, float *R, float *send) {
    static const float throbHz[2] = { 37.0f, 41.5f };
    Rng *r = &v->rng;
    float *out[2] = { L, R };
    float dt = 1 / fs, night = 0.03f + 0.03f * drift(&v->night, r);
    for (int c = 0; c < 2; c++) {
        float loud = 0.40f + 0.50f * drift(&v->chorus[c], r);
        for (int i = 0; i < BLOCK; i++) {
            v->throb[c] += throbHz[c] * dt; if (v->throb[c] >= 1) v->throb[c] -= 1;
            float beat = 0.6f + 0.4f * sine(v->throb[c]);
            float n = pink(&v->air[c], noise(r));
            out[c][i] = (svf_band(&v->low[c], n) + 0.7f * svf_band(&v->high[c], n)) * beat * loud
                      + onepole(&v->airLow[c], n) * night;
        }
    }
    for (int k = 0; k < CHIRPERS; k++) {
        Chirper *c = &v->chirpers[k];
        c->active -= BLOCK * dt;
        if (c->active <= 0) {                                 // rest for a while, then pick up again
            c->target = c->target > 0 ? 0 : 1;
            c->active = c->target > 0 ? between(r, 7, 24) : between(r, 1.5f, 5);
        }
        c->loud += (c->target - c->loud) * 0.004f;
        for (int i = 0; i < BLOCK; i++) {
            c->t += dt;
            if (c->t >= c->period) {
                c->t = 0;
                c->period = clamp01((c->period + between(r, -0.018f, 0.018f) - 0.42f) / 0.4f) * 0.4f + 0.42f;
            }
            int n = (int)(c->t / c->pulseGap);
            if (n >= c->pulses) continue;
            float u = (c->t - n * c->pulseGap) / c->pulse;
            if (u >= 1) continue;
            c->phase += c->hz * (1.012f - 0.024f * u) * dt;
            if (c->phase >= 1) c->phase -= 1;
            float env = smooth(u * 4) * smooth((1 - u) * 1.7f) * (0.65f + 0.35f * (float)(n + 1) / c->pulses);
            float y = sine(c->phase) * env * c->loud;
            L[i] += y * c->left;
            R[i] += y * c->right;
            send[i] += 0.10f * y * (c->left + c->right);
        }
    }
}

// MARK: - Open air: an eight-line feedback delay that gives birds and thunder a valley to ring in

enum { LINES = 8 };

typedef struct {
    float *line[LINES];
    int length[LINES], at[LINES];
    float gain[LINES], damp[LINES], warmth;
} Valley;

static bool valley_init(Valley *v, float fs) {
    static const float ms[LINES] = { 31.3f, 37.9f, 43.7f, 50.9f, 58.1f, 66.7f, 74.3f, 83.1f };
    for (int k = 0; k < LINES; k++) {
        v->length[k] = (int)(ms[k] * 0.001f * fs);
        v->gain[k] = powf(10, -3 * ms[k] * 0.001f / 2.3f);    // 2.3 s to fade by 60 dB
        v->line[k] = calloc((size_t)v->length[k], sizeof(float));
        if (!v->line[k]) return false;
    }
    v->warmth = 1 - expf(-TAU * 3800 / fs);
    return true;
}

// Adds the echo to L and R, and returns how much is still ringing.
static float valley_block(Valley *v, const float *send, float *L, float *R) {
    float peak = 0;
    for (int i = 0; i < BLOCK; i++) {
        float y[LINES], sum = 0;
        for (int k = 0; k < LINES; k++) {
            v->damp[k] += v->warmth * (v->line[k][v->at[k]] - v->damp[k]);
            y[k] = v->damp[k] * v->gain[k];
            sum += y[k];
        }
        sum *= 2.0f / LINES;
        for (int k = 0; k < LINES; k++) {
            v->line[k][v->at[k]] = y[k] - sum + send[i] * (k & 1 ? -0.5f : 0.5f);
            if (++v->at[k] >= v->length[k]) v->at[k] = 0;
        }
        float l = 0.5f * (y[0] + y[2] - y[4] - y[6]), r = 0.5f * (y[1] - y[3] + y[5] - y[7]);
        L[i] += l; R[i] += r;
        peak = fmaxf(peak, fmaxf(fabsf(l), fabsf(r)));
    }
    return peak;
}

// MARK: - The mix

enum { LOOKAHEAD = 96 };

// Brings every sound to the same loudness at the same dial position. Measured with lullcheck.
static const float trim[AMBIENT_VOICES] = {
    [AMBIENT_RAIN] = 0.33f,  [AMBIENT_THUNDER] = 0.52f, [AMBIENT_WIND] = 0.88f,  [AMBIENT_WAVES] = 0.92f,
    [AMBIENT_STREAM] = 0.72f, [AMBIENT_FIRE] = 1.35f,   [AMBIENT_BIRDS] = 0.40f, [AMBIENT_CRICKETS] = 0.42f,
};

struct Ambient {
    float fs;
    _Atomic float level[AMBIENT_VOICES];
    _Atomic float motion[AMBIENT_VOICES];
    _Atomic float strike;                // seconds until a requested strike, or negative for none
    _Atomic float volume;                // the whole app's loudness, 0…1, as the person hears it
    atomic_bool playing, idle;

    float gain[AMBIENT_VOICES], follow[AMBIENT_VOICES], master, loudness, ringing;

    Rain rain; Thunder thunder; Wind wind; Waves waves;
    Stream stream; Fire fire; Birds birds; Crickets crickets;
    Valley valley;

    float held[2][LOOKAHEAD], envelope, duck;
    int heldAt;

    float ready[2][BLOCK];               // rendered but not yet handed out
    int readyCount;
};

Ambient *ambient_create(float sampleRate, uint32_t seed) {
    Ambient *a = calloc(1, sizeof(Ambient));
    if (!a) return NULL;
    a->fs = sampleRate;
    Rng r = { seed | 1 };
    Rng *each[AMBIENT_VOICES] = { &a->rain.rng, &a->thunder.rng, &a->wind.rng, &a->waves.rng,
                                  &a->stream.rng, &a->fire.rng, &a->birds.rng, &a->crickets.rng };
    for (int k = 0; k < AMBIENT_VOICES; k++) {
        for (int j = 0; j < 8; j++) bits(&r);
        each[k]->s = bits(&r) | 1;
    }
    rain_init(&a->rain, sampleRate);
    thunder_init(&a->thunder, sampleRate);
    wind_init(&a->wind, sampleRate);
    waves_init(&a->waves, sampleRate);
    stream_init(&a->stream, sampleRate);
    fire_init(&a->fire, sampleRate);
    birds_init(&a->birds, sampleRate);
    crickets_init(&a->crickets, sampleRate);
    atomic_init(&a->strike, -1);
    atomic_init(&a->volume, 1);
    a->loudness = 1;
    atomic_init(&a->playing, true);
    atomic_init(&a->idle, true);
    a->duck = 1;
    if (!valley_init(&a->valley, sampleRate)) { ambient_destroy(a); return NULL; }
    return a;
}

void ambient_destroy(Ambient *a) {
    if (!a) return;
    for (int k = 0; k < LINES; k++) free(a->valley.line[k]);
    free(a);
}

void ambient_set_level(Ambient *a, int voice, float level) {
    if (voice >= 0 && voice < AMBIENT_VOICES) atomic_store(&a->level[voice], clamp01(level));
}
void ambient_set_playing(Ambient *a, bool playing) { atomic_store(&a->playing, playing); }
void ambient_set_volume(Ambient *a, float volume) { atomic_store(&a->volume, clamp01(volume)); }
void ambient_strike(Ambient *a, float seconds) { atomic_store(&a->strike, fmaxf(seconds, 0)); }
float ambient_motion(const Ambient *a, int voice) {
    return voice >= 0 && voice < AMBIENT_VOICES ? atomic_load(&a->motion[voice]) : 0;
}
bool ambient_is_idle(const Ambient *a) { return atomic_load(&a->idle); }

// A sound that has just been turned up should be heard straight away, not after its usual pause.
static void wake(Ambient *a, int voice) {
    if (voice == AMBIENT_THUNDER) {
        for (int k = 0; k < STRIKES; k++) a->thunder.strikes[k].on = false;
        a->thunder.wait = 0.25f;
    } else if (voice == AMBIENT_BIRDS) {
        for (int k = 0; k < SINGERS; k++) {
            a->birds.singers[k].index = -1;
            a->birds.singers[k].wait = 0.15f + 2.1f * k * between(&a->birds.rng, 0.7f, 1.3f);
        }
    } else if (voice == AMBIENT_WAVES) {
        Breaker *b = &a->waves.breakers[0];
        breaker_start(b, &a->waves.rng, a->fs);
        b->t = b->rise * 0.35f;
    }
}

static void render_block(Ambient *a) {
    float *outL = a->ready[0], *outR = a->ready[1];
    float send[BLOCK] = { 0 }, L[BLOCK], R[BLOCK];
    memset(outL, 0, sizeof(float) * BLOCK);
    memset(outR, 0, sizeof(float) * BLOCK);

    float strike = atomic_load(&a->strike);
    if (strike >= 0 && atomic_compare_exchange_strong(&a->strike, &strike, -1)) a->thunder.wait = strike;

    float seconds = BLOCK / a->fs;
    float ease = 1 - expf(-seconds / 0.07f);
    bool sounding = false;

    for (int k = 0; k < AMBIENT_VOICES; k++) {
        float level = atomic_load(&a->level[k]);
        float goal = level * level * trim[k];                // squared, so the dial feels even to the ear
        float was = a->gain[k];
        if (goal == 0 && was < 1e-5f) {
            a->gain[k] = 0;
            a->follow[k] *= 0.97f;
            atomic_store(&a->motion[k], a->follow[k] < 1e-4f ? 0 : a->follow[k]);
            continue;
        }
        if (was == 0) wake(a, k);
        sounding = true;
        float now = was + (goal - was) * ease;
        a->gain[k] = now;

        float echo[BLOCK] = { 0 };
        switch (k) {
            case AMBIENT_RAIN:     rain_block(&a->rain, a->fs, L, R); break;
            case AMBIENT_THUNDER:  thunder_block(&a->thunder, a->fs, L, R, echo); break;
            case AMBIENT_WIND:     wind_block(&a->wind, a->fs, L, R); break;
            case AMBIENT_WAVES:    waves_block(&a->waves, a->fs, L, R); break;
            case AMBIENT_STREAM:   stream_block(&a->stream, a->fs, L, R); break;
            case AMBIENT_FIRE:     fire_block(&a->fire, a->fs, L, R); break;
            case AMBIENT_BIRDS:    birds_block(&a->birds, a->fs, L, R, echo); break;
            case AMBIENT_CRICKETS: crickets_block(&a->crickets, a->fs, L, R, echo); break;
        }
        float power = 0;
        for (int i = 0; i < BLOCK; i++) {
            float g = was + (now - was) * (float)i / BLOCK;
            L[i] *= g; R[i] *= g;
            outL[i] += L[i]; outR[i] += R[i];
            send[i] += echo[i] * g;
            power += L[i] * L[i] + R[i] * R[i];
        }
        float loud = clamp01(sqrtf(power / (2 * BLOCK)) * 7);
        a->follow[k] += (loud - a->follow[k]) * (1 - expf(-seconds / (loud > a->follow[k] ? 0.05f : 0.45f)));
        atomic_store(&a->motion[k], a->follow[k]);
    }

    if (sounding || a->ringing > 1e-5f) a->ringing = valley_block(&a->valley, send, outL, outR);

    // Fade for play and pause, then hold peaks back with a limiter that sees them 2 ms early.
    float want = atomic_load(&a->playing) ? 1 : 0;
    float fade = 1 - expf(-1 / (a->fs * 0.22f)), release = expf(-1 / (a->fs * 0.18f)), settle = 1 - expf(-1 / (a->fs * 0.0004f));
    // Volume follows the ear, so the quiet end has room to be adjusted. It glides, so moving it never clicks.
    float v = atomic_load(&a->volume), loud = v * v, glide = 1 - expf(-1 / (a->fs * 0.05f));
    for (int i = 0; i < BLOCK; i++) {
        a->master += (want - a->master) * fade;
        a->loudness += (loud - a->loudness) * glide;
        float l = outL[i] * a->master * a->loudness, r = outR[i] * a->master * a->loudness;
        float peak = fmaxf(fabsf(l), fabsf(r));
        a->envelope = peak > a->envelope ? peak : a->envelope * release;
        float duck = a->envelope > 0.8f ? 0.8f / a->envelope : 1;
        a->duck += (duck - a->duck) * settle;
        outL[i] = fmaxf(-0.98f, fminf(0.98f, a->held[0][a->heldAt] * a->duck));
        outR[i] = fmaxf(-0.98f, fminf(0.98f, a->held[1][a->heldAt] * a->duck));
        a->held[0][a->heldAt] = l;
        a->held[1][a->heldAt] = r;
        if (++a->heldAt >= LOOKAHEAD) a->heldAt = 0;
    }
    bool faded = want == 0 && a->master < 1e-4f;
    atomic_store(&a->idle, faded || (!sounding && a->ringing <= 1e-5f));
}

void ambient_render(Ambient *a, float *left, float *right, int frames) {
#if defined(__SSE__)
    // Intel chips slow to a crawl on numbers too small to hear, as sounds die away. Treat them as zero.
    unsigned before = _mm_getcsr();
    _mm_setcsr(before | 0x8040);
#endif
    while (frames > 0) {
        if (a->readyCount == 0) { render_block(a); a->readyCount = BLOCK; }
        int n = frames < a->readyCount ? frames : a->readyCount, from = BLOCK - a->readyCount;
        memcpy(left, a->ready[0] + from, sizeof(float) * (size_t)n);
        memcpy(right, a->ready[1] + from, sizeof(float) * (size_t)n);
        left += n; right += n; frames -= n;
        a->readyCount -= n;
    }
#if defined(__SSE__)
    _mm_setcsr(before);
#endif
}
