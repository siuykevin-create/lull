#include "paint.h"
#include <algorithm>
#include <memory>
#include <shellscalingapi.h>

// MARK: Field

Field::Field(float width, float height) {
    air.width = width; air.height = height;
    // Enough for the heaviest weather on a screen this size. Less weather simply uses fewer.
    const float area = width * height / 1000000;
    const auto scatter = [&](float count) {
        std::vector<Falling> all(size_t(std::max(1.0f, count * area)));
        for (Falling &f : all) {
            const float depth = random.between(0, 1);
            f = {random.between(0, width), random.between(0, height), depth * depth, random.between(0, 1)};
        }
        return all;
    };
    drops = scatter(430);
    flakes = scatter(230);
}

void Field::step(const SkyNow &sky, float dt) {
    time += dt;
    marks.clear();
    const float width = air.width, height = air.height, area = width * height / 1000000, amount = sky.amount;
    const float rain = sky.weights[Rain], storm = sky.weights[Storm], snow = sky.weights[Snow];
    if (rain + storm > 0.001f) {
        const float wanted = area * (rain * (28 + 190 * amount) + storm * (80 + 350 * amount));
        const float pace = 1 + 0.35f * storm, lean = 0.17f + 0.15f * storm + 0.045f * sky.gust, along = 1 / std::sqrt(1 + lean * lean);
        for (size_t i = 0; i < drops.size(); i++) {
            Falling &d = drops[i];
            const float speed = (720 + 800 * d.depth) * pace, length = speed * 0.034f * (0.75f + 0.5f * d.seed);
            d.x += lean * speed * dt;
            d.y += speed * dt;
            if (d.y - length > height) { d.x = random.between(-lean * height, width); d.y = -random.between(0, 90); }
            const float presence = clamp01(wanted - float(i));
            if (presence <= 0) continue;
            marks.push_back({d.x - lean * along * length * 0.5f, d.y - along * length * 0.5f, lean * along, along, length, 0.55f + 0.5f * d.depth,
                             presence * (0.17f + 0.27f * d.depth) * (0.8f + 0.35f * amount), 0});
        }
    }
    if (snow > 0.001f) {
        const float wanted = area * (24 + 200 * amount) * snow;
        for (size_t i = 0; i < flakes.size(); i++) {
            Falling &f = flakes[i];
            const float sway = float(std::sin(time * (0.5 + 0.5 * f.seed) + f.seed * 40)) * (9 + 12 * f.depth);
            f.x += (7 + 15 * sky.gust + sway) * dt;
            f.y += (26 + 40 * f.depth + 9 * f.seed) * dt;
            if (f.y > height + 8) { f.x = random.between(-40, width + 40); f.y = -8 - random.between(0, 30); }
            if (f.x > width + 44) f.x -= width + 84; else if (f.x < -44) f.x += width + 84;
            const float presence = clamp01(wanted - float(i));
            if (presence <= 0) continue;
            marks.push_back({f.x, f.y, 1, 0, 0, 1.5f + 2.6f * f.depth, presence * (0.40f + 0.30f * f.depth) * snow, 1});
        }
    }
    air.driftX = float(std::fmod(time * 0.014, 4096));
    air.driftY = float(std::fmod(-time * 0.02, 4096));
    air.fog = sky.weights[Fog] * (0.06f + 0.21f * amount);
    air.dim = storm * (0.04f + 0.09f * amount);
    air.flash = sky.flash * 0.07f;
}

// MARK: Overlay

static const wchar_t *const kPaneClass = L"LullWeather";
static const UINT kScreensChanged = WM_APP + 1;

static LRESULT CALLBACK paneProc(HWND w, UINT message, WPARAM a, LPARAM b) {
    switch (message) {
        case WM_NCHITTEST: return HTTRANSPARENT;
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_DISPLAYCHANGE: case WM_DPICHANGED: PostThreadMessageW(GetCurrentThreadId(), kScreensChanged, 0, 0); return 0;
        case WM_CLOSE: return 0;                       // only the app itself takes the weather down
    }
    return DefWindowProcW(w, message, a, b);
}

struct Pane {
    HWND window = nullptr;
    std::unique_ptr<Painter> painter;
    std::unique_ptr<Field> field;
    double last = -1, due = 0, period = 1.0 / 60;
    bool ready = true;
    ~Pane() { painter.reset(); if (window) DestroyWindow(window); }
};

static BOOL CALLBACK addScreen(HMONITOR m, HDC, LPRECT, LPARAM list) {
    reinterpret_cast<std::vector<HMONITOR> *>(list)->push_back(m);
    return TRUE;
}

static std::unique_ptr<Pane> makePane(HMONITOR screen, GraphicsCard *card) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(screen, &info)) return nullptr;
    const RECT r = info.rcMonitor;
    const int w = r.right - r.left, h = r.bottom - r.top;
    UINT dpi = 96, same = 96;
    GetDpiForMonitor(screen, MDT_EFFECTIVE_DPI, &dpi, &same);
    DEVMODEW mode{};
    mode.dmSize = sizeof mode;
    auto pane = std::make_unique<Pane>();
    if (EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1) pane->period = 1.0 / mode.dmDisplayFrequency;

    // See-through to the pointer, never in front for the keyboard, and not in the taskbar or Alt+Tab.
    const DWORD style = WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    pane->window = CreateWindowExW(style | (card ? WS_EX_NOREDIRECTIONBITMAP : 0), kPaneClass, L"Lull weather", WS_POPUP, r.left, r.top, w, h,
                                   nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!pane->window) return nullptr;
    SetPropW(pane->window, L"NonRudeHWND", reinterpret_cast<HANDLE>(1));       // a whole-screen window, but not a full-screen app
    if (card) {
        auto painter = std::make_unique<CardPainter>();
        if (!painter->open(*card, pane->window, UINT(w), UINT(h))) return nullptr;
        pane->painter = std::move(painter);
    } else {
        auto painter = std::make_unique<SimplePainter>();
        if (!painter->open(pane->window, w, h)) return nullptr;
        pane->painter = std::move(painter);
    }
    const float scale = dpi / 96.0f;
    pane->field = std::make_unique<Field>(w / scale, h / scale);
    pane->field->air.scale = scale;
    return pane;
}

Overlay::Overlay(Sky &s) : sky(s) {
    wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    thread = CreateThread(nullptr, 0, [](void *self) -> DWORD { static_cast<Overlay *>(self)->run(); return 0; }, this, 0, nullptr);
}

Overlay::~Overlay() {
    leaving = true;
    SetEvent(wake);
    if (WaitForSingleObject(thread, 2000) != WAIT_OBJECT_0) return;
    CloseHandle(thread);
    CloseHandle(wake);
}

void Overlay::set(float v, bool plain) {
    visibility = v;
    simple = plain;
    SetEvent(wake);
}

void Overlay::run() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.lpfnWndProc = paneProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = kPaneClass;
    RegisterClassExW(&c);
    HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, 0x2 /* high resolution */, TIMER_ALL_ACCESS);
    if (!timer) timer = CreateWaitableTimerW(nullptr, FALSE, nullptr);

    std::unique_ptr<GraphicsCard> card;
    std::vector<std::unique_ptr<Pane>> shown;
    bool wasSimple = simple;
    int failures = 0;                                  // after a few, the simple way takes over for good
    double raised = 0;
    const auto takeDown = [&] { shown.clear(); panes = 0; };
    const auto putUp = [&] {
        std::vector<HMONITOR> screens;
        EnumDisplayMonitors(nullptr, nullptr, addScreen, reinterpret_cast<LPARAM>(&screens));
        for (int attempt = wasSimple || failures >= 3 ? 1 : 0; attempt < 2 && shown.empty(); attempt++) {
            const bool withCard = attempt == 0;
            if (withCard && (!card || card->isLost())) {
                card = std::make_unique<GraphicsCard>();
                if (!card->open()) { card.reset(); failures = 3; continue; }
            }
            for (HMONITOR screen : screens) {
                auto pane = makePane(screen, withCard ? card.get() : nullptr);
                // All screens the same way, or not that way at all.
                if (!pane && withCard) { shown.clear(); failures = 3; break; }
                if (pane) shown.push_back(std::move(pane));
            }
            onGraphicsCard = withCard && !shown.empty();
        }
        if (!onGraphicsCard) card.reset();
        panes = int(shown.size());
        raised = now();
    };

    while (!leaving) {
        if (simple != wasSimple) { wasSimple = simple; failures = 0; takeDown(); }
        double t = now();
        SkyNow air = sky.advance(t);
        if (air.isClear) {
            takeDown();
            card.reset();
        } else if (shown.empty()) putUp();

        // Wait for whichever comes first: a screen ready for its next picture, a change, or a message.
        std::vector<HANDLE> handles{wake, timer};
        std::vector<Pane *> waiting;
        double due = 1e18;
        for (auto &p : shown) {
            if (!p->ready && handles.size() < MAXIMUM_WAIT_OBJECTS - 2) { handles.push_back(p->painter->pacer()); waiting.push_back(p.get()); }
            else due = std::min(due, p->due);
        }
        DWORD patience = air.isClear ? INFINITE : 1000;
        if (due < 1e17) {
            LARGE_INTEGER in;
            in.QuadPart = -std::max<LONGLONG>(1, LONGLONG((due - now()) * 1e7));
            SetWaitableTimer(timer, &in, 0, nullptr, nullptr, FALSE);
        }
        const DWORD got = MsgWaitForMultipleObjectsEx(DWORD(handles.size()), handles.data(), patience, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (got >= WAIT_OBJECT_0 + 2 && got < WAIT_OBJECT_0 + handles.size()) waiting[got - WAIT_OBJECT_0 - 2]->ready = true;
        bool rebuild = false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            if (!m.hwnd && m.message == kScreensChanged) rebuild = true;
            DispatchMessageW(&m);
        }
        if (rebuild) { takeDown(); continue; }

        t = now();
        bool failed = false;
        for (auto &p : shown) {
            if (!p->ready || t < p->due - 0.0005) continue;
            air = sky.advance(t);
            const float dt = p->last < 0 ? 0 : float(std::min(0.1, t - p->last));
            const bool isFirst = p->last < 0;
            p->last = t;
            p->field->step(air, dt);
            p->field->air.visible = 0.15f + 0.85f * visibility;        // even at its faintest a trace is left, so it never looks broken
            if (!p->painter->paint(p->field->marks, p->field->air)) { failed = true; break; }
            frames++;
            if (isFirst) ShowWindow(p->window, SW_SHOWNOACTIVATE);
            // Anything that falls gets every frame the screen can show. Fog barely moves, so it needs far fewer.
            const bool onlyFog = air.weights[Rain] + air.weights[Storm] + air.weights[Snow] < 0.001f;
            const double period = onlyFog && air.isSettled ? 1.0 / 15 : p->painter->pacer() ? 0 : p->period;
            p->due = std::max(t, p->due + period);
            if (period > 1.0 / 20) p->due = t + period;
            if (p->painter->pacer()) p->ready = false;
        }
        if (failed) { failures++; takeDown(); card.reset(); Sleep(100); continue; }
        // Other always-on-top things, the taskbar among them, climb above now and then.
        if (t - raised > 1) {
            raised = t;
            for (auto &p : shown) SetWindowPos(p->window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }
    takeDown();
    card.reset();
    CloseHandle(timer);
    CoUninitialize();
}
