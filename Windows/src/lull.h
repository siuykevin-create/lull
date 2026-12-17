// Lull for Windows: what every part shares.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>
extern "C" {
#include "ambient.h"
}

constexpr int kSounds = 8, kWeathers = 5;
enum Weather { Clear, Rain, Storm, Snow, Fog };
extern const wchar_t *const kSoundNames[kSounds];      // in the order ambient.h lists them
extern const wchar_t *const kWeatherNames[kWeathers];

double now();                                          // seconds, from a steady clock
bool reduceMotion();
inline float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float smoothstep(float lo, float hi, float x) { x = clamp01((x - lo) / (hi - lo)); return x * x * (3 - 2 * x); }
float hash2(float x, float y);
float noise2(float x, float y);

struct Random {
    uint32_t s;
    Random();
    float between(float lo, float hi);
};

template <class T> struct Com {                        // a COM pointer that lets go of itself
    T *p = nullptr;
    Com() = default;
    Com(const Com &) = delete;
    Com &operator=(const Com &) = delete;
    ~Com() { reset(); }
    void reset() { if (p) { T *old = p; p = nullptr; old->Release(); } }
    T **out() { reset(); return &p; }
    void **any() { return reinterpret_cast<void **>(out()); }
    T *operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

// Everything the person has set. Lives on the window's thread. Remembered in the registry.
struct Mix {
    float levels[kSounds] = {}, lastLevels[kSounds];
    bool playing = true;
    Weather weather = Clear;
    float amount = 0.4f, visibility = 1;
    bool simple = false;                               // draw the weather without the graphics card
    float volume = 1;                                  // the whole app, 0…1
    bool keepsPlaying = true;                          // closing the window leaves Lull in the taskbar corner
    bool toldAboutCorner = false;                      // the first time it does, it says so
    int x = INT_MIN, y = INT_MIN;                      // where the window was
    std::function<void()> changed = [] {};

    Mix() { for (float &l : lastLevels) l = 0.5f; }
    void load();
    void save() const;
    bool isSounding() const;
    void turn(int sound, float level);
    void toggle(int sound) { turn(sound, levels[sound] > 0 ? 0 : lastLevels[sound]); }
    void togglePlaying() { playing = !playing; changed(); }
    void choose(Weather w) { if (w != weather) { weather = w; changed(); } }
    void setAmount(float v) { amount = clamp01(v); changed(); }
    void setVisibility(float v) { visibility = clamp01(v); changed(); }
    void setVolume(float v) { volume = clamp01(v); changed(); }
    void stopAll() { playing = false; weather = Clear; changed(); }        // quiet, and clear skies; the dials stay
};

// Dial levels and a weather, kept under a name.
struct SavedMix {
    std::wstring name;
    float levels[kSounds];
    Weather weather;
    float amount;
};
class Mixes {
public:
    std::vector<SavedMix> all;
    void load();                                       // a few ready to try, the first time
    void save(const std::wstring &name, const Mix &from);   // replaces any of the same name
    void remove(const std::wstring &name);
    void use(size_t which, Mix &mix) const;
    int matching(const Mix &mix) const;                // which one this is, or -1
    int find(const std::wstring &name) const;
private:
    void persist() const;
};

// Fades everything out after a while, then stops it.
class SleepTimer {
public:
    static constexpr int choices[] = {15, 30, 45, 60, 90, 120};
    static inline double minute = 60;                  // seconds; only the tests make it shorter
    void start(int minutes) { ends = now() + minutes * minute; }
    void stop() { ends = -1; }
    bool isRunning() const { return ends >= 0; }
    double remaining() const { return isRunning() ? std::max(0.0, ends - now()) : 0; }
    float fade() const { return isRunning() ? float(std::min(1.0, remaining() / minute)) : 1; }   // down to nothing over the last minute
    std::wstring label() const;                        // "25m", "1h 30m", or nothing
private:
    double ends = -1;
};

// Turns pointer movement into a dial level: up or right is more, and so is going round clockwise.
// Positions are relative to the dial's centre with y pointing up.
struct Turn {
    static constexpr float travel = 150, sweep = 1.5f * 3.14159265f;
    float level, start, lastX, lastY, distance = 0, around = 0, nearest, farthest;
    bool isRound = false;
    Turn(float x, float y, float level);
    bool isClick() const { return distance < 3; }
    void move(float x, float y, bool fine);            // the pointer says where it is
    void push(float dx, float dy, bool fine);          // the pointer is stuck at the screen's edge, so the hand says
};

// The weather as it stands right now, easing from one kind to the next. Read by the window and the overlay alike.
struct SkyNow {
    float weights[kWeathers] = {1}, amount = 0.4f, flash = 0, gust = 0;
    bool isClear = true, isSettled = true;
};
class Sky {
public:
    std::function<void(float)> onLightning = [](float) {};
    void set(Weather w, float amount);
    SkyNow advance(double to);
private:
    std::mutex lock;
    Random random;
    SkyNow s;
    Weather weather = Clear;
    float goalAmount = 0.4f;
    double last = -1, clock = 0, nextStrike = 0, struck = -10;
    bool twice = false;
};

// Plays the synthesised sounds. The audio device is only awake while something can be heard.
class SoundEngine {
public:
    SoundEngine();
    ~SoundEngine();
    void apply(const Mix &mix, float fade = 1);
    float motion(int sound) const { return ambient_motion(ambient, sound); }
    void strike(float after) { ambient_strike(ambient, after); }
    void fadeOut() { ambient_set_playing(ambient, false); }
    std::atomic<bool> running{false};
    std::atomic<float> peak{0};                        // loudest sample played so far, for checking
private:
    void run();
    bool play();
    Ambient *ambient;
    HANDLE wake, thread;
    std::atomic<bool> wanted{false}, leaving{false};
};

// The window's picture: a pale sky above eight bands of grey, one for each sound.
struct Band { float rise = 0, drift = 0, shape = 0; };
class Backdrop {
public:
    void draw(uint32_t *pixels, int width, int height, float scale, const Band *bands, float dim, float mist, float flash);
private:
    int width = 0, height = 0;
    std::vector<float> streak, edge, slope;
};

// One raindrop or snowflake, in points.
struct Mark { float x, y, alongX, alongY, length, radius, strength, round; };
struct Air { float width, height, driftX, driftY, scale, fog, dim, flash, visible, pad[3]; };

// Where the rain, snow and fog of one screen are.
class Field {
public:
    Field(float width, float height);
    void step(const SkyNow &sky, float dt);
    std::vector<Mark> marks;
    Air air{};
private:
    struct Falling { float x, y, depth, seed; };
    Random random;
    std::vector<Falling> drops, flakes;
    double time = 0;
};

// Weather over every screen, on a thread of its own. Every click and scroll goes straight through it.
class Overlay {
public:
    explicit Overlay(Sky &sky);
    ~Overlay();
    void set(float visibility, bool simple);
    void refresh() { SetEvent(wake); }
    static inline std::atomic<int> frames{0}, panes{0};   // for checking
    static inline std::atomic<bool> onGraphicsCard{false};
private:
    void run();
    Sky &sky;
    HANDLE wake, thread;
    std::atomic<float> visibility{1};
    std::atomic<bool> simple{false}, leaving{false};
};

int runWindow(HINSTANCE instance, bool background = false);
extern std::atomic<int> windowFrames;                  // for checking
