#include "lull.h"
#include <algorithm>

const wchar_t *const kSoundNames[kSounds] = {L"Rain", L"Thunder", L"Wind", L"Waves", L"Stream", L"Fire", L"Birds", L"Crickets"};
const wchar_t *const kWeatherNames[kWeathers] = {L"Clear", L"Rain", L"Storm", L"Snow", L"Fog"};

double now() {
    static const double tick = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return 1.0 / double(f.QuadPart); }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return double(t.QuadPart) * tick;
}

bool reduceMotion() {
    BOOL moves = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &moves, 0);
    return !moves;
}

static float fract(float x) { return x - std::floor(x); }
float hash2(float x, float y) {
    x = fract(x * 123.34f); y = fract(y * 456.21f);
    const float d = x * (x + 45.32f) + y * (y + 45.32f);
    return fract((x + d) * (y + d));
}
float noise2(float x, float y) {
    const float ix = std::floor(x), iy = std::floor(y);
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * fx * (fx * (fx * 6 - 15) + 10);
    fy = fy * fy * fy * (fy * (fy * 6 - 15) + 10);
    return lerp(lerp(hash2(ix, iy), hash2(ix + 1, iy), fx), lerp(hash2(ix, iy + 1), hash2(ix + 1, iy + 1), fx), fy);
}

Random::Random() {
    static std::atomic<uint32_t> count{0};
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    s = (uint32_t(t.QuadPart) ^ (++count * 2654435769u)) | 1;
}
float Random::between(float lo, float hi) {
    s ^= s << 13; s ^= s >> 17; s ^= s << 5;
    return lo + (hi - lo) * float(s >> 8) / 16777216.0f;
}

// MARK: Mix

static const wchar_t *const kKey = L"Software\\Lull";

static bool readNumbers(const wchar_t *name, int *into, DWORD count) {
    int found[kSounds];
    DWORD size = sizeof(int) * count;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, name, RRF_RT_REG_BINARY, nullptr, found, &size) || size != sizeof(int) * count) return false;
    std::copy(found, found + count, into);
    return true;
}
static void writeNumbers(const wchar_t *name, const int *from, DWORD count) {
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, name, REG_BINARY, from, sizeof(int) * count);
}
static int whole(float v) { return int(std::lround(v * 10000)); }
static float part(int v) { return clamp01(float(v) / 10000); }

void Mix::load() {
    int v[kSounds], one;
    if (readNumbers(L"Levels", v, kSounds)) for (int i = 0; i < kSounds; i++) levels[i] = part(v[i]);
    if (readNumbers(L"LastLevels", v, kSounds)) for (int i = 0; i < kSounds; i++) lastLevels[i] = std::max(0.05f, part(v[i]));
    if (readNumbers(L"Playing", &one, 1)) playing = one != 0;
    if (readNumbers(L"Weather", &one, 1) && one >= 0 && one < kWeathers) weather = Weather(one);
    if (readNumbers(L"Amount", &one, 1)) amount = part(one);
    if (readNumbers(L"Visibility", &one, 1)) visibility = part(one);
    if (readNumbers(L"Simple", &one, 1)) simple = one != 0;
    if (readNumbers(L"Place", v, 2)) { x = v[0]; y = v[1]; }
    if (readNumbers(L"Volume", &one, 1)) volume = part(one);
    if (readNumbers(L"KeepsPlaying", &one, 1)) keepsPlaying = one != 0;
    if (readNumbers(L"Told", &one, 1)) toldAboutCorner = one != 0;
}

void Mix::save() const {
    int v[kSounds], one;
    for (int i = 0; i < kSounds; i++) v[i] = whole(levels[i]);
    writeNumbers(L"Levels", v, kSounds);
    for (int i = 0; i < kSounds; i++) v[i] = whole(lastLevels[i]);
    writeNumbers(L"LastLevels", v, kSounds);
    one = playing; writeNumbers(L"Playing", &one, 1);
    one = weather; writeNumbers(L"Weather", &one, 1);
    one = whole(amount); writeNumbers(L"Amount", &one, 1);
    one = whole(visibility); writeNumbers(L"Visibility", &one, 1);
    one = simple; writeNumbers(L"Simple", &one, 1);
    if (x != INT_MIN) { v[0] = x; v[1] = y; writeNumbers(L"Place", v, 2); }
    one = whole(volume); writeNumbers(L"Volume", &one, 1);
    one = keepsPlaying; writeNumbers(L"KeepsPlaying", &one, 1);
    one = toldAboutCorner; writeNumbers(L"Told", &one, 1);
}

// MARK: Saved mixes

// In the order ambient.h lists the sounds: rain, thunder, wind, waves, stream, fire, birds, crickets.
static const SavedMix kStarters[] = {
    {L"Rainy window", {0.6f, 0.1f, 0.15f, 0, 0, 0, 0, 0}, Rain, 0.4f},
    {L"Night storm", {0.7f, 0.45f, 0.35f, 0, 0, 0, 0, 0}, Storm, 0.5f},
    {L"Campfire", {0, 0, 0.15f, 0, 0, 0.6f, 0, 0.35f}, Clear, 0.4f},
    {L"Seaside", {0, 0, 0.3f, 0.65f, 0, 0, 0.2f, 0}, Clear, 0.4f},
    {L"Forest stream", {0, 0, 0.15f, 0, 0.55f, 0, 0.4f, 0}, Clear, 0.4f},
    {L"Snowed in", {0, 0, 0.3f, 0, 0, 0.35f, 0, 0}, Snow, 0.35f},
};

// Kept as one list of lines, "name<tab>ten numbers", so the order is kept too.
void Mixes::load() {
    all.clear();
    DWORD size = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"Mixes", RRF_RT_REG_MULTI_SZ, nullptr, nullptr, &size) != ERROR_SUCCESS) {
        all.assign(std::begin(kStarters), std::end(kStarters));
        return;
    }
    std::vector<wchar_t> text(size / sizeof(wchar_t) + 2, 0);
    if (RegGetValueW(HKEY_CURRENT_USER, kKey, L"Mixes", RRF_RT_REG_MULTI_SZ, nullptr, text.data(), &size) != ERROR_SUCCESS) return;
    for (const wchar_t *line = text.data(); *line; line += wcslen(line) + 1) {
        const wchar_t *tab = wcschr(line, L'\t');
        if (!tab || tab == line) continue;
        SavedMix m{std::wstring(line, tab), {}, Clear, 0.4f};
        int n[kSounds + 2];
        if (swscanf(tab + 1, L"%d %d %d %d %d %d %d %d %d %d", n, n + 1, n + 2, n + 3, n + 4, n + 5, n + 6, n + 7, n + 8, n + 9) != kSounds + 2) continue;
        for (int i = 0; i < kSounds; i++) m.levels[i] = part(n[i]);
        m.weather = n[kSounds] >= 0 && n[kSounds] < kWeathers ? Weather(n[kSounds]) : Clear;
        m.amount = part(n[kSounds + 1]);
        all.push_back(m);
    }
}

void Mixes::persist() const {
    std::wstring text;
    for (const SavedMix &m : all) {
        text += m.name + L"\t";
        for (float l : m.levels) text += std::to_wstring(whole(l)) + L" ";
        text += std::to_wstring(int(m.weather)) + L" " + std::to_wstring(whole(m.amount));
        text.push_back(0);
    }
    text.push_back(0);
    RegSetKeyValueW(HKEY_CURRENT_USER, kKey, L"Mixes", REG_MULTI_SZ, text.data(), DWORD(text.size() * sizeof(wchar_t)));
}

int Mixes::find(const std::wstring &name) const {
    for (size_t i = 0; i < all.size(); i++) if (CompareStringOrdinal(all[i].name.c_str(), -1, name.c_str(), -1, TRUE) == CSTR_EQUAL) return int(i);
    return -1;
}

void Mixes::save(const std::wstring &name, const Mix &from) {
    SavedMix m{name, {}, from.weather, from.amount};
    std::replace(m.name.begin(), m.name.end(), L'\t', L' ');
    std::copy(from.levels, from.levels + kSounds, m.levels);
    const int at = find(m.name);
    if (at >= 0) all[size_t(at)] = m; else all.push_back(m);
    persist();
}

void Mixes::remove(const std::wstring &name) {
    const int at = find(name);
    if (at >= 0) { all.erase(all.begin() + at); persist(); }
}

void Mixes::use(size_t which, Mix &mix) const {
    const SavedMix &m = all[which];
    for (int i = 0; i < kSounds; i++) { mix.levels[i] = m.levels[i]; if (m.levels[i] >= 0.05f) mix.lastLevels[i] = m.levels[i]; }
    mix.weather = m.weather;
    if (m.weather != Clear) mix.amount = m.amount;
    mix.playing = true;
    mix.changed();
}

int Mixes::matching(const Mix &mix) const {
    for (size_t i = 0; i < all.size(); i++) {
        const SavedMix &m = all[i];
        bool same = m.weather == mix.weather && (m.weather == Clear || std::fabs(m.amount - mix.amount) < 0.005f);
        for (int k = 0; k < kSounds && same; k++) same = std::fabs(m.levels[k] - mix.levels[k]) < 0.005f;
        if (same) return int(i);
    }
    return -1;
}

std::wstring SleepTimer::label() const {
    if (!isRunning()) return L"";
    const int minutes = std::max(1, int(std::ceil(remaining() / minute)));
    if (minutes < 60) return std::to_wstring(minutes) + L"m";
    return std::to_wstring(minutes / 60) + L"h" + (minutes % 60 ? L" " + std::to_wstring(minutes % 60) + L"m" : L"");
}

bool Mix::isSounding() const {
    return playing && std::any_of(levels, levels + kSounds, [](float l) { return l > 0; });
}

void Mix::turn(int i, float level) {
    level = clamp01(level);
    if (level == levels[i]) return;
    if (level > levels[i]) playing = true;             // like the volume keys: turning up also takes the mute off
    levels[i] = level;
    if (level >= 0.05f) lastLevels[i] = level;
    changed();
}

// MARK: Turn

Turn::Turn(float x, float y, float l) : level(l), start(l), lastX(x), lastY(y), nearest(std::hypot(x, y)), farthest(nearest) {}

void Turn::move(float x, float y, bool fine) {
    constexpr float pi = 3.14159265f;
    const float dx = x - lastX, dy = y - lastY, scale = fine ? 0.25f : 1;
    float clockwise = std::atan2(lastY, lastX) - std::atan2(y, x);
    if (clockwise > pi) clockwise -= 2 * pi; else if (clockwise < -pi) clockwise += 2 * pi;
    lastX = x; lastY = y;
    distance += std::hypot(dx, dy);
    around += clockwise;
    const float r = std::hypot(x, y);
    nearest = std::min(nearest, r);
    farthest = std::max(farthest, r);
    if (isRound) level += clockwise / sweep * scale;
    else if (nearest > 9 && std::fabs(around) > 0.9f && farthest / nearest < 1.45f) {
        // A straight push past the dial changes its distance long before it gets this far round.
        isRound = true;
        level = start + around / sweep * scale;
    } else level += (dx + dy) / travel * scale;
    level = clamp01(level);
}

void Turn::push(float dx, float dy, bool fine) {
    if (isRound) return;
    distance += std::hypot(dx, dy);
    level = clamp01(level + (dx + dy) / travel * (fine ? 0.25f : 1));
}

// MARK: Sky

void Sky::set(Weather w, float amount) {
    std::lock_guard<std::mutex> hold(lock);
    if (w == Storm && weather != Storm) nextStrike = clock + 3.5;      // first lightning soon, so a storm announces itself
    weather = w;
    goalAmount = amount;
    if (w != Clear) s.isClear = false;
}

SkyNow Sky::advance(double to) {
    float thunder = -1;
    std::unique_lock<std::mutex> hold(lock);
    const double dt = last < 0 ? 0 : std::min(0.1, std::max(0.0, to - last));
    if (to > last) last = to;
    if (dt > 0) {
        clock += dt;
        for (int w = 0; w < kWeathers; w++) {
            const float goal = w == weather ? 1.0f : 0.0f;
            const float next = s.weights[w] + (goal - s.weights[w]) * float(1 - std::exp(-dt / 0.45));
            s.weights[w] = std::fabs(next - goal) < 0.004f ? goal : next;
        }
        s.amount += (goalAmount - s.amount) * float(1 - std::exp(-dt / 0.15));
        s.gust = float(0.6 * std::sin(clock * 0.21) + 0.4 * std::sin(clock * 0.53 + 1.3));
        if (weather == Storm && clock >= nextStrike && !reduceMotion()) {
            struck = clock;
            twice = random.between(0, 1) < 0.5f;
            nextStrike = clock + random.between(9, 22);
            thunder = random.between(0.7f, 2.4f);
        }
        // One soft bloom, sometimes a second. Never more, and never bright.
        const double since = clock - struck;
        double glow = std::exp(-since / 0.16) * std::min(1.0, since / 0.03);
        if (twice && since > 0.24) glow += 0.7 * std::exp(-(since - 0.24) / 0.22) * std::min(1.0, (since - 0.24) / 0.03);
        s.flash = since < 2 ? float(glow) * s.weights[Storm] : 0;
        if (s.flash < 0.003f) s.flash = 0;
    }
    s.isClear = weather == Clear && !std::any_of(s.weights + 1, s.weights + kWeathers, [](float w) { return w != 0; });
    s.isSettled = s.weights[weather] == 1 && std::fabs(goalAmount - s.amount) < 0.001f && s.flash == 0 && weather != Storm;
    const SkyNow result = s;
    hold.unlock();
    if (thunder >= 0) onLightning(thunder);
    return result;
}
