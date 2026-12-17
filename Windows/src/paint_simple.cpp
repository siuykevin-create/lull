#include "paint.h"
#include <algorithm>

// exp(-x) for x in 0…8, as a table.
static float fade(float x) {
    static const std::vector<float> table = [] { std::vector<float> t(1025); for (int i = 0; i <= 1024; i++) t[i] = std::exp(-i / 128.0f); return t; }();
    return x >= 8 ? 0 : table[int(x * 128)];
}

SimplePainter::~SimplePainter() {
    if (old) SelectObject(dc, old);
    if (bitmap) DeleteObject(bitmap);
    if (dc) DeleteDC(dc);
}

bool SimplePainter::open(HWND on, int w, int h) {
    window = on; width = w; height = h;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    dc = CreateCompatibleDC(nullptr);
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void **>(&pixels), nullptr, 0);
    if (!bitmap) return false;
    old = SelectObject(dc, bitmap);
    base.assign(size_t(w) * h, 0);
    return true;
}

static uint32_t pack(float c, float a) {               // grey and cover, both 0…255
    const uint32_t alpha = uint32_t(std::min(255.0f, std::max(0.0f, a))), grey = std::min(alpha, uint32_t(std::max(0.0f, c)));
    return alpha << 24 | grey * 0x010101u;
}

/// Fog, the storm's dimming and the lightning. Soft, so it is worked out coarsely and filled in between.
void SimplePainter::layAir(const Air &a) {
    if (a.fog <= 0 && a.flash <= 0) {
        std::fill(base.begin(), base.end(), pack(0, a.dim * 255 + 0.5f));
        return;
    }
    static float grain[64][64];
    if (grain[0][0] == 0) for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) grain[y][x] = hash2(x + 0.5f, y + 0.5f);
    const int cell = std::max(4, int(8 * a.scale)), across = width / cell + 2, down = height / cell + 2;
    std::vector<float> c(size_t(across) * down), t(size_t(across) * down);
    for (int j = 0; j < down; j++) for (int i = 0; i < across; i++) {
        const float x = i * cell / a.scale, y = j * cell / a.scale, v = y / a.height, qx = x / 460, qy = y * 2.4f / 460;
        float thick = 0;
        if (a.fog > 0) {
            const float n = 0.58f * noise2(qx + a.driftX, qy) + 0.28f * noise2(qx * 2.1f + a.driftY, qy * 2.1f + 7) + 0.14f * noise2(qx * 4.3f + a.driftX * 2, qy * 4.3f + 3);
            thick = std::min(0.30f, std::max(0.0f, a.fog * (0.45f + 0.55f * smoothstep(0, 1, v)) * (0.30f + 1.4f * n)));
        }
        const float glow = std::max(0.0f, a.flash * (1 - 0.55f * v));
        const float grey = 0.80f * thick, cover = thick + a.dim * (1 - thick);
        c[size_t(j) * across + i] = (glow + grey * (1 - glow)) * 255;
        t[size_t(j) * across + i] = (glow + cover * (1 - glow)) * 255;
    }
    std::vector<float> rowC(across), rowT(across);
    for (int y = 0; y < height; y++) {
        const int j = y / cell;
        const float v = float(y % cell) / cell;
        for (int i = 0; i < across; i++) {
            const size_t at = size_t(j) * across + i;
            rowC[i] = lerp(c[at], c[at + across], v);
            rowT[i] = lerp(t[at], t[at + across], v);
        }
        uint32_t *row = &base[size_t(y) * width];
        for (int i = 0, x = 0; x < width; i++) {
            float grey = rowC[i], cover = rowT[i];
            const float dc = (rowC[i + 1] - grey) / cell, dt = (rowT[i + 1] - cover) / cell;
            for (const int end = std::min(width, x + cell); x < end; x++, grey += dc, cover += dt) {
                const float g = grain[y & 63][x & 63];
                row[x] = pack(grey + g, cover + g);
            }
        }
    }
}

/// The same shapes the graphics card draws, one pixel at a time.
void SimplePainter::lay(const Mark &m, float scale) {
    const float edge = m.radius * 2.6f + 1, half = m.length * 0.5f + edge, inv = 1 / scale;
    const float spanX = std::fabs(m.alongX) * half + std::fabs(m.alongY) * edge, spanY = std::fabs(m.alongY) * half + std::fabs(m.alongX) * edge;
    const RECT r{std::max(0L, long((m.x - spanX) * scale)), std::max(0L, long((m.y - spanY) * scale)),
                 std::min(long(width), long((m.x + spanX) * scale) + 1), std::min(long(height), long((m.y + spanY) * scale) + 1)};
    if (r.left >= r.right || r.top >= r.bottom) return;
    touched.push_back(r);
    const bool isFlake = m.round > 0.5f;
    for (long y = r.top; y < r.bottom; y++) {
        const float dy = (y + 0.5f) * inv - m.y;
        long from = r.left, to = r.right;
        if (!isFlake && m.alongY > 0.3f) {             // only the sliver of this row the drop crosses
            const float middle = m.x + dy * m.alongX / m.alongY, wide = edge / m.alongY;
            from = std::max(from, long((middle - wide) * scale));
            to = std::min(to, long((middle + wide) * scale) + 1);
        }
        uint32_t *row = pixels + size_t(y) * width;
        for (long x = from; x < to; x++) {
            const float dx = (x + 0.5f) * inv - m.x;
            const float along = dx * m.alongX + dy * m.alongY, side = (dy * m.alongX - dx * m.alongY) / m.radius;
            float light, dark;
            if (isFlake) {
                const float fx = along / m.radius;
                light = 1 - smoothstep(0.30f, 1, std::sqrt(fx * fx + side * side));
                dark = 0.34f * (1 - smoothstep(0, 1.55f, std::sqrt((fx - 0.30f) * (fx - 0.30f) + (side - 0.55f) * (side - 0.55f))));
            } else {
                const float s = along / std::max(m.length, 1.0f) + 0.5f;
                const float body = smoothstep(0, 0.8f, s) * (1 - smoothstep(0.94f, 1.03f, s));
                if (body <= 0) continue;
                light = body * fade(side * side * 1.5f);
                dark = body * 0.62f * fade((side - 1.5f) * (side - 1.5f) * 1.1f);
            }
            light *= m.strength; dark *= m.strength;
            const float cover = light + dark * (1 - light);
            if (cover < 0.002f) continue;
            const uint32_t under = row[x];
            row[x] = pack(light * 255 + float(under & 255) * (1 - cover) + 0.5f, cover * 255 + float(under >> 24) * (1 - cover) + 0.5f);
        }
    }
}

bool SimplePainter::paint(const std::vector<Mark> &marks, const Air &a) {
    // Drifting fog is refreshed 15 times a second, anything else here only when it changes.
    const double t = now();
    const bool changed = a.fog != lastFog || a.dim != lastDim || a.flash != lastFlash;
    if (laid < 0 || (a.fog > 0 ? t - laid > 1.0 / 16 : changed)) {
        layAir(a);
        std::copy(base.begin(), base.end(), pixels);
        lastFog = a.fog; lastDim = a.dim; lastFlash = a.flash;
        laid = t;
    } else {
        for (const RECT &r : touched)
            for (long y = r.top; y < r.bottom; y++)
                std::copy(&base[size_t(y) * width + r.left], &base[size_t(y) * width + r.left] + (r.right - r.left), pixels + size_t(y) * width + r.left);
    }
    touched.clear();
    for (const Mark &m : marks) lay(m, a.scale);
    if (!window) return true;
    GdiFlush();
    POINT origin{0, 0};
    SIZE size{width, height};
    BLENDFUNCTION over{AC_SRC_OVER, 0, BYTE(std::lround(a.visible * 255)), AC_SRC_ALPHA};
    return UpdateLayeredWindow(window, nullptr, nullptr, &size, dc, &origin, 0, &over, ULW_ALPHA) != 0;
}
