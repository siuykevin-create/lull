// Tests for Lull on Windows. Never shipped. Draws to files instead of the screen where it can.
//   check logic | pictures <folder> | sound | access | hands | weather <0-4> | close
#define NOMINMAX
#include "../src/access.h"
#include "../src/paint.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

static int passed = 0, failed = 0;
static void expect(bool ok, const char *what) { (ok ? passed : failed)++; if (!ok) printf("FAILED  %s\n", what); }
static bool isNear(float a, float b, float by = 0.006f) { return std::fabs(a - b) <= by; }

static void saveBmp(const std::string &path, const uint32_t *pixels, int w, int h) {
    BITMAPFILEHEADER f{0x4D42, DWORD(54 + w * h * 4), 0, 0, 54};
    BITMAPINFOHEADER i{40, w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    FILE *o = fopen(path.c_str(), "wb");
    if (!o) { printf("could not write %s\n", path.c_str()); return; }
    fwrite(&f, 14, 1, o); fwrite(&i, 40, 1, o); fwrite(pixels, 4, size_t(w) * h, o); fclose(o);
}

static void logic() {
    {   Turn t(0, 10, 0.2f); for (int i = 0; i < 75; i++) t.move(0, 10.0f + i + 1, false);
        expect(isNear(t.level, 0.7f), "pushing up 75 points adds half"); }
    {   Turn t(0, 10, 0.5f); for (int i = 0; i < 300; i++) t.move(0, 10.0f - i, false);
        expect(t.level == 0, "pulling down far stops at nothing"); }
    {   Turn t(5, 5, 0.5f); t.move(6, 6, false); expect(t.isClick(), "a twitch is still a click"); }
    {   Turn t(0, 10, 0); for (int i = 0; i < 60; i++) t.move(0, 11.0f + i, true); expect(isNear(t.level, 0.1f), "Shift is four times finer"); }
    {   Turn t(-18, -18, 0); bool back = false; float was = 0;
        for (int i = 1; i <= 270; i++) { const float a = (225 - i) * 3.14159265f / 180; t.move(25.5f * std::cos(a), 25.5f * std::sin(a), false); if (i > 80 && t.level < was - 0.001f) back = true; was = t.level; }
        expect(t.isRound, "a circle is noticed"); expect(isNear(t.level, 1, 0.02f), "once round the dial is full"); expect(!back, "never jumps back while turning"); }
    {   Turn t(0, -10, 0.1f); t.push(0, -30, false); expect(t.level == 0, "the hand still counts at the screen's edge"); }

    {   Mix m; m.turn(2, 0.6f); expect(m.levels[2] == 0.6f, "a dial is set"); m.toggle(2); expect(m.levels[2] == 0, "a click switches off"); m.toggle(2); expect(m.levels[2] == 0.6f, "and back to the same level");
        m.togglePlaying(); expect(!m.isSounding(), "muted is silent"); m.turn(2, 0.5f); expect(!m.isSounding(), "turning down stays muted"); m.turn(2, 0.7f); expect(m.isSounding(), "turning up unmutes");
        m.turn(0, 9); expect(m.levels[0] == 1, "never above full"); m.setAmount(-3); expect(m.amount == 0, "never below nothing"); }
    {   Mix a; a.turn(0, 0.37f); a.turn(7, 1); a.choose(Snow); a.setAmount(0.81f); a.setVisibility(0.22f); a.simple = true; a.x = -1200; a.y = 34; a.togglePlaying(); a.save();
        Mix b; b.load();
        expect(isNear(b.levels[0], 0.37f, 1e-4f) && b.levels[7] == 1 && b.levels[3] == 0, "levels are remembered");
        expect(b.weather == Snow && isNear(b.amount, 0.81f, 1e-4f) && isNear(b.visibility, 0.22f, 1e-4f), "weather is remembered");
        expect(b.simple && !b.playing && b.x == -1200 && b.y == 34, "everything else is remembered");
        a.setVolume(0.35f); a.keepsPlaying = false; a.toldAboutCorner = true; a.save();
        Mix v; v.load(); expect(isNear(v.volume, 0.35f, 1e-4f) && !v.keepsPlaying && v.toldAboutCorner, "volume and closing choices are remembered");
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Lull", L"Weather", REG_SZ, L"nonsense", 18);
        const int wild[8] = {-5, 99999999, 5000, 0, 0, 0, 0, 0};
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Lull", L"Levels", REG_BINARY, wild, 32);
        Mix c; c.load(); expect(c.weather == Clear, "damaged settings are ignored"); expect(c.levels[0] == 0 && c.levels[1] == 1 && c.levels[2] == 0.5f, "wild levels are tamed");
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Lull"); }

    {   RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Lull");
        Mixes ms; ms.load();
        expect(ms.all.size() == 6 && ms.all[0].name == L"Rainy window" && ms.all[2].name == L"Campfire", "six mixes to try at first");
        Mix m; ms.use(2, m);
        expect(m.playing && m.levels[5] == 0.6f && m.levels[0] == 0 && m.weather == Clear, "choosing Campfire sets the dials");
        expect(ms.matching(m) == 2, "and it is known as Campfire"); m.turn(6, 0.3f); expect(ms.matching(m) == -1, "until a dial is turned");
        m.choose(Fog); m.setAmount(0.7f);
        ms.save(L"Evening", m); ms.save(L"evening", m); ms.remove(L"Seaside");
        Mixes again; again.load();
        expect(again.all.size() == 6 && again.all.back().name == L"evening" && again.all.back().weather == Fog && isNear(again.all.back().amount, 0.7f, 1e-4f)
               && isNear(again.all.back().levels[6], 0.3f, 1e-4f), "saved, renamed by saving again, deleted, and all remembered");
        const wchar_t broken[] = L"Half\t1 2\0Good\t0 0 0 0 0 10000 0 0 0 0\0";
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Lull", L"Mixes", REG_MULTI_SZ, broken, sizeof broken);
        Mixes damaged; damaged.load(); expect(damaged.all.size() == 1 && damaged.all[0].name == L"Good" && damaged.all[0].levels[5] == 1, "a damaged mix is left out");
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\Lull"); }
    {   SleepTimer t; expect(!t.isRunning() && t.fade() == 1 && t.label().empty(), "the timer starts off");
        t.start(90); expect(t.label() == L"1h 30m" && t.fade() == 1, "it shows the time left"); t.start(60); expect(t.label() == L"1h", "in hours");
        t.start(25); expect(t.label() == L"25m", "or minutes"); t.start(0); expect(t.fade() == 0 && t.label() == L"1m", "and fades to nothing at the end");
        t.stop(); expect(!t.isRunning() && t.fade() == 1, "Off puts it away"); }
    {   Sky s; double t = 100; SkyNow n = s.advance(t); expect(n.isClear && n.isSettled, "starts clear");
        s.set(Rain, 0.5f); for (int i = 0; i < 240; i++) n = s.advance(t += 1 / 60.0); expect(n.weights[Rain] == 1 && n.isSettled && isNear(n.amount, 0.5f), "rain settles in");
        s.set(Storm, 0.5f); int strikes = 0, thunder = 0; float most = 0; bool dark = true; s.onLightning = [&](float d) { thunder++; expect(d >= 0.7f && d <= 2.4f, "thunder follows"); };
        for (int i = 0; i < 60 * 60; i++) { n = s.advance(t += 1 / 60.0); most = std::max(most, n.flash); if (n.flash > 0 && dark) strikes++; dark = n.flash == 0; }
        expect(thunder >= 3 && thunder <= 8 && strikes >= thunder, "a storm strikes now and then"); expect(most > 0.3f && most < 1.5f, "softly");
        s.set(Clear, 0.5f); for (int i = 0; i < 400; i++) n = s.advance(t += 1 / 60.0); expect(n.isClear, "clears completely"); }
}

static int compare(const char *name, const std::vector<uint32_t> &a, const uint32_t *b, int w, int h) {
    double sum = 0; int most = 0; size_t wide = 0;
    const size_t n = size_t(w) * h;
    for (size_t i = 0; i < n; i++) { int d = 0; for (int s = 0; s < 32; s += 8) d = std::max(d, std::abs(int(a[i] >> s & 255) - int(b[i] >> s & 255))); sum += d; most = std::max(most, d); if (d > 6) wide++; }
    printf("%-12s mean difference %.3f of 255, most %d, %.4f%% of pixels off by more than 6\n", name, sum / n, most, 100.0 * wide / n);
    return most;
}

// The same weather drawn both ways, over a half white, half black page.
static void pictures(const std::string &folder) {
    const int w = 1470, h = 956;
    GraphicsCard card;
    const bool works = card.open();
    printf("graphics card drawing: %s, level %x\n", works ? "works" : "NOT AVAILABLE", unsigned(card.level));
    expect(works, "graphics card drawing starts");
    Com<ID3D11Texture2D> picture, copy;
    Com<ID3D11RenderTargetView> target;
    if (works) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_RENDER_TARGET;
        card.device->CreateTexture2D(&d, nullptr, picture.out());
        card.device->CreateRenderTargetView(picture.p, nullptr, target.out());
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        card.device->CreateTexture2D(&d, nullptr, copy.out());
    }
    for (int kind = Rain; kind <= Fog; kind++) {
        Field field(w, h);
        field.air.scale = 1; field.air.visible = 1;
        SkyNow sky;
        sky.weights[kind] = 1; sky.amount = 0.5f; sky.flash = 0;
        for (int i = 0; i < 90; i++) field.step(sky, 1 / 60.0f);
        SimplePainter simple;
        simple.open(nullptr, w, h);
        double began = now();
        for (int i = 0; i < 30; i++) { field.step(sky, 1 / 60.0f); simple.paint(field.marks, field.air); }
        char name[64];
        WideCharToMultiByte(CP_UTF8, 0, kWeatherNames[kind], -1, name, 64, nullptr, nullptr);
        printf("%-12s %zu drops or flakes, simple drawing takes %.2f ms\n", name, field.marks.size(), (now() - began) / 30 * 1000);
        SimplePainter fresh;                           // fog redrawn for exactly this moment
        fresh.open(nullptr, w, h);
        fresh.paint(field.marks, field.air);
        const auto onPage = [&](const uint32_t *p, const char *how) {
            std::vector<uint32_t> page(size_t(w) * h);
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                const uint32_t c = p[size_t(y) * w + x]; const int under = x < w / 2 ? 250 : 24, a = int(c >> 24);
                const uint32_t v = uint32_t(std::min(255, int(c & 255) + under * (255 - a) / 255));
                page[size_t(y) * w + x] = 0xFF000000u | v * 0x010101u;
            }
            saveBmp(folder + "/" + name + "-" + how + ".bmp", page.data(), w, h);
        };
        onPage(fresh.pixels, "simple");
        if (!works) continue;
        card.draw(target.p, w, h, field.marks, field.air);
        card.context->CopyResource(copy.p, picture.p);
        D3D11_MAPPED_SUBRESOURCE m;
        if (FAILED(card.context->Map(copy.p, 0, D3D11_MAP_READ, 0, &m))) { expect(false, "reading the picture back"); continue; }
        std::vector<uint32_t> card_(size_t(w) * h);
        for (int y = 0; y < h; y++) std::memcpy(&card_[size_t(y) * w], static_cast<BYTE *>(m.pData) + size_t(y) * m.RowPitch, size_t(w) * 4);
        card.context->Unmap(copy.p, 0);
        onPage(card_.data(), "card");
        compare(name, card_, fresh.pixels, w, h);
        bool sane = true;
        for (uint32_t c : card_) if ((c & 255) > (c >> 24)) sane = false;
        expect(sane, "never brighter than its own cover");
    }
    // The window's background, as it costs to draw.
    for (float scale : {1.0f, 2.0f}) {
        const int bw = int(360 * scale), bh = int(522 * scale);
        std::vector<uint32_t> p(size_t(bw) * bh);
        Band bands[8];
        for (int k = 0; k < 8; k++) { bands[k].rise = 0.3f + 0.08f * k; bands[k].drift = 40; bands[k].shape = 1; }
        Backdrop b;
        b.draw(p.data(), bw, bh, scale, bands, 1, 0, 0);
        const double began = now();
        for (int i = 0; i < 60; i++) { bands[1].drift += 0.3f; b.draw(p.data(), bw, bh, scale, bands, 1, 0, 0); }
        printf("window background at %.0f%%: %.2f ms\n", scale * 100, (now() - began) / 60 * 1000);
        saveBmp(folder + "/backdrop-" + std::to_string(int(scale)) + ".bmp", p.data(), bw, bh);
    }
}

static void sound() {
    Mix m;
    SoundEngine e;
    e.apply(m);
    Sleep(300);
    expect(!e.running, "the sound device sleeps while nothing plays");
    m.turn(0, 0.02f);                                  // barely audible
    e.apply(m);
    double began = now();
    while (!e.running && now() - began < 10) Sleep(10);
    printf("sound started after %.2f s\n", now() - began);
    expect(e.running, "sound starts");
    Sleep(1500);
    const float loud = e.peak;
    printf("loudest sample %.4f, rain is moving at %.2f\n", loud, e.motion(0));
    expect(loud > 0 && loud < 1, "sound is being made, without clipping");
    m.togglePlaying();
    e.apply(m);
    began = now();
    while (e.running && now() - began < 12) Sleep(20);
    printf("device released %.1f s after muting\n", now() - began);
    expect(!e.running, "the device is let go after muting");
}

// Asks the running app the way Narrator would.
static std::wstring take(BSTR b) { std::wstring s = b ? b : L""; SysFreeString(b); return s; }
static void access() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HWND w = FindWindowW(L"LullWindow", nullptr);
    expect(w != nullptr, "the app is running");
    Com<IAccessible> a;
    if (!w || FAILED(AccessibleObjectFromWindow(w, DWORD(OBJID_CLIENT), __uuidof(IAccessible), a.any()))) { expect(false, "it answers"); return; }
    long n = 0;
    a->get_accChildCount(&n);
    expect(n == 21, "every part is there");
    const auto id = [](long i) { VARIANT v; v.vt = VT_I4; v.lVal = i; return v; };
    for (long i = 1; i <= n; i++) {
        BSTR name = nullptr, value = nullptr; VARIANT state, role; long x = 0, y = 0, cx = 0, cy = 0;
        a->get_accName(id(i), &name); a->get_accValue(id(i), &value); a->get_accState(id(i), &state); a->get_accRole(id(i), &role); a->accLocation(&x, &y, &cx, &cy, id(i));
        printf("%2ld  %-24ls %-5ls role %ld state %lx  %ldx%ld\n", i, take(name).c_str(), take(value).c_str(), role.lVal, (unsigned long)state.lVal, cx, cy);
        VARIANT hit; a->accHitTest(x + cx / 2, y + cy / 2, &hit);
        if (!(state.lVal & STATE_SYSTEM_INVISIBLE)) expect(hit.vt == VT_I4 && hit.lVal == i, "found where it says it is");
    }
    const auto value = [&](long i) { BSTR v = nullptr; a->get_accValue(id(i), &v); return take(v); };
    BSTR forty = SysAllocString(L"40");
    a->put_accValue(id(12), forty); SysFreeString(forty);
    expect(value(12) == L"40%", "a dial can be set"); a->accDoDefaultAction(id(12)); expect(value(12) == L"0%", "and switched off");
}

// The running app, worked with the messages real input turns into.
static void hands() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const HWND w = FindWindowW(L"LullWindow", nullptr);
    Com<IAccessible> a;
    expect(w && SUCCEEDED(AccessibleObjectFromWindow(w, DWORD(OBJID_CLIENT), __uuidof(IAccessible), a.any())), "the app is running");
    if (!a) return;
    const float s = GetDpiForWindow(w) / 96.0f;
    const auto id = [](long i) { VARIANT v; v.vt = VT_I4; v.lVal = i; return v; };
    const auto value = [&](long i) { BSTR v = nullptr; a->get_accValue(id(i), &v); return _wtoi(take(v).c_str()); };
    const auto chosen = [&] { for (long i = 2; i <= 6; i++) { VARIANT st; a->get_accState(id(i), &st); if (st.lVal & STATE_SYSTEM_CHECKED) return int(i - 2); } return -1; };
    const auto at = [&](float x, float y) { return MAKELPARAM(int(x * s), int(y * s)); };
    const auto click = [&](float x, float y) { SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(x, y)); SendMessageW(w, WM_LBUTTONUP, 0, at(x, y)); };
    const auto key = [&](WPARAM k) { SendMessageW(w, WM_KEYDOWN, k, 0); SendMessageW(w, WM_KEYUP, k, 0); };
    for (int i = 0; i < 8; i++) {
        const float x = 21.0f + 80 * (i % 4) + 39, y = 334.0f + 90 * (i / 4) + 31;
        for (int k = 0; k < 40; k++) SendMessageW(w, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(-120)), [&] { POINT p{long(x * s), long(y * s)}; ClientToScreen(w, &p); return MAKELPARAM(p.x, p.y); }());
        expect(value(9 + i) == 0, "scrolling down empties a dial");
        SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(x, y));
        for (int k = 1; k <= 60; k++) SendMessageW(w, WM_MOUSEMOVE, MK_LBUTTON, at(x, y - k));
        SendMessageW(w, WM_LBUTTONUP, 0, at(x, y - 60));
        expect(value(9 + i) >= 38 && value(9 + i) <= 42, "dragging up 60 points gives 40");
        click(x, y); expect(value(9 + i) == 0, "a click switches it off");
        click(x, y); expect(value(9 + i) >= 38, "and on again");
        if (i > 1) click(x, y);
    }
    for (int k = 0; k < 5; k++) { VARIANT v = id(2 + k); long x, y, cx, cy; a->accLocation(&x, &y, &cx, &cy, v); POINT p{x + cx / 2, y + cy / 2}; ScreenToClient(w, &p); click(p.x / s, p.y / s); expect(chosen() == k, "each word chooses its weather"); }
    click(22 + 53 + 210 * 0.75f, 100); expect(std::abs(value(7) - 75) <= 1, "the amount follows the pointer");
    click(22 + 53 + 210 * 0.25f, 124); expect(std::abs(value(8) - 25) <= 1, "so does how visible it is");
    key(VK_LEFT); expect(std::abs(value(8) - 20) <= 1, "arrow keys move it");
    key(VK_END); expect(value(8) == 100, "End goes to the top");
    BSTR name = nullptr; a->get_accName(id(1), &name); expect(take(name) == L"Mute", "sound is on");
    key(VK_SPACE); a->get_accName(id(1), &name); expect(take(name) == L"Unmute", "Space mutes"); key(VK_SPACE);
    click(25, 16); a->get_accName(id(1), &name); expect(take(name) == L"Unmute", "so does the speaker"); click(25, 16);
    { POINT p{long(180 * s), long(250 * s)}; ClientToScreen(w, &p); expect(SendMessageW(w, WM_NCHITTEST, 0, MAKELPARAM(p.x, p.y)) == HTCAPTION, "the empty sky moves the window"); }
    for (HWND pane = nullptr; (pane = FindWindowExW(nullptr, pane, L"LullWeather", nullptr));) {
        RECT r; GetWindowRect(pane, &r);
        const LONG_PTR x = GetWindowLongPtrW(pane, GWL_EXSTYLE);
        printf("weather window %ldx%ld visible %d style %llx\n", r.right - r.left, r.bottom - r.top, IsWindowVisible(pane), (unsigned long long)x);
        expect((x & WS_EX_TRANSPARENT) && (x & WS_EX_LAYERED) && (x & WS_EX_NOACTIVATE) && (x & WS_EX_TOPMOST), "weather lets every click through");
        const POINT under{(r.left + r.right) / 2 + 400, (r.top + r.bottom) / 2};
        expect(WindowFromPoint(under) != pane, "and Windows agrees");
    }
}

static void shot(const std::string &path) {
    const HWND w = FindWindowW(L"LullWindow", nullptr);
    RECT r{}; if (w) GetClientRect(w, &r);
    const int cw = r.right, ch = r.bottom;
    const HDC from = GetDC(w), into = CreateCompatibleDC(from);
    BITMAPINFO i{}; i.bmiHeader = {40, cw, -ch, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void *bits = nullptr; const HBITMAP b = CreateDIBSection(into, &i, DIB_RGB_COLORS, &bits, nullptr, 0);
    SelectObject(into, b); SendMessageW(w, WM_PRINTCLIENT, WPARAM(into), PRF_CLIENT);
    saveBmp(path, static_cast<uint32_t *>(bits), cw, ch);
    DeleteDC(into); DeleteObject(b); ReleaseDC(w, from);
}

// Menus are worked with the keyboard, as a person could.
static HWND waitForMenu() {
    const double began = now();
    for (;;) {
        for (HWND m = nullptr; (m = FindWindowExW(nullptr, m, L"#32768", nullptr));) if (IsWindowVisible(m)) { Sleep(150); return m; }
        if (now() - began > 3) return nullptr;
        Sleep(20);
    }
}
static bool menuKeys(std::initializer_list<WPARAM> keys) {
    const HWND m = waitForMenu();
    if (!m) { expect(false, "a menu opens"); return false; }
    for (WPARAM k : keys) { PostMessageW(m, WM_KEYDOWN, k, 0); PostMessageW(m, WM_KEYUP, k, 0); Sleep(120); }
    const double began = now();
    while (now() - began < 2) {
        bool open = false;
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, L"#32768", nullptr));) open |= IsWindowVisible(w) != 0;
        if (!open) break;
        Sleep(20);
    }
    Sleep(200);
    return true;
}
static std::wstring savedMixes() {
    wchar_t text[4096] = {}; DWORD size = sizeof text;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Lull", L"Mixes", RRF_RT_REG_MULTI_SZ, nullptr, text, &size);
    std::wstring all;
    for (const wchar_t *p = text; *p; p += wcslen(p) + 1) { all += p; all += L"|"; }
    return all;
}

static void extras(HWND w) {
    Com<IAccessible> a;
    AccessibleObjectFromWindow(w, DWORD(OBJID_CLIENT), __uuidof(IAccessible), a.any());
    const float s = GetDpiForWindow(w) / 96.0f;
    const auto id = [](long i) { VARIANT v; v.vt = VT_I4; v.lVal = i; return v; };
    const auto text = [&](long i, bool name) { BSTR v = nullptr; if (name) a->get_accName(id(i), &v); else a->get_accValue(id(i), &v); return take(v); };
    const auto value = [&](long i) { return _wtoi(text(i, false).c_str()); };
    const auto at = [&](float x, float y) { return MAKELPARAM(int(x * s), int(y * s)); };
    const auto chosen = [&] { for (long i = 2; i <= 6; i++) { VARIANT st; a->get_accState(id(i), &st); if (st.lVal & STATE_SYSTEM_CHECKED) return int(i - 2); } return -1; };

    printf("volume\n");
    SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(42 + 5 + 54 * 0.5f, 16)); SendMessageW(w, WM_LBUTTONUP, 0, at(42 + 5 + 54 * 0.5f, 16));
    expect(std::abs(value(19) - 50) <= 1, "clicking the middle of the volume halves it");
    SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(70, 16));
    for (int k = 1; k <= 40; k++) SendMessageW(w, WM_MOUSEMOVE, MK_LBUTTON, at(70 + k, 16));
    SendMessageW(w, WM_LBUTTONUP, 0, at(110, 16));
    expect(value(19) == 100, "dragging right turns it all the way up");
    { POINT p{long(74 * s), long(16 * s)}; ClientToScreen(w, &p); for (int k = 0; k < 5; k++) SendMessageW(w, WM_MOUSEWHEEL, MAKEWPARAM(0, WORD(-120)), MAKELPARAM(p.x, p.y)); }
    expect(value(19) == 80, "scrolling turns it down");

    printf("mixes\n");
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(138, 16));
    menuKeys({VK_DOWN, VK_RETURN});
    expect(value(9) == 60 && value(10) == 10 && value(11) == 15 && value(14) == 0 && chosen() == Rain && text(1, true) == L"Mute", "the first mix sets the dials and the rain");
    Sleep(300);
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(138, 16));
    menuKeys({VK_UP, VK_UP, VK_RETURN});                // Save current mix…
    HWND box = nullptr;
    for (double began = now(); !box && now() - began < 3; Sleep(30)) box = FindWindowW(L"#32770", L"Save mix");
    expect(box != nullptr, "saving asks for a name");
    if (box) {
        wchar_t suggested[64] = {}; GetDlgItemTextW(box, 100, suggested, 64);
        expect(std::wstring(suggested) == L"My mix", "and suggests one");
        SetDlgItemTextW(box, 100, L"  Window seat ");
        PostMessageW(box, WM_COMMAND, IDOK, 0);
        for (double began = now(); IsWindow(box) && now() - began < 3;) Sleep(30);
        expect(!IsWindow(box), "Save closes it");
    }
    Sleep(200);
    expect(savedMixes().find(L"|Window seat\t") != std::wstring::npos, "the mix is saved under that name, without the spaces");
    Sleep(300);
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(138, 16));
    menuKeys({VK_UP, VK_RIGHT, VK_RETURN});             // Delete mix > the first
    expect(savedMixes().find(L"Rainy window") == std::wstring::npos && savedMixes().find(L"Night storm") == 0, "a mix can be deleted");

    printf("sleep timer\n");
    SleepTimer::minute = 0.4;                          // 15 "minutes" are 6 seconds
    Sleep(300);
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at(195, 16));
    menuKeys({VK_DOWN, VK_DOWN, VK_RETURN});           // 15 minutes
    printf("  timer says %ls\n", text(21, false).c_str());
    expect(text(21, false).rfind(L"Stops in 15m", 0) == 0 || text(21, false) == L"Stops in 14m", "the moon shows the time left");
    Sleep(4500);
    expect(text(21, false) == L"Stops in 4m" || text(21, false) == L"Stops in 3m", "counting down");
    for (double began = now(); text(21, false) != L"Off" && now() - began < 5;) Sleep(50);
    Sleep(200);
    expect(text(21, false) == L"Off" && text(1, true) == L"Unmute" && chosen() == Clear, "when it runs out, the sound stops and the sky clears");
    expect(value(9) == 60, "the dials stay where they were");
    SendMessageW(w, WM_KEYDOWN, VK_SPACE, 0);
    expect(text(1, true) == L"Mute", "playing again works as normal");
    SleepTimer::minute = 60;

    printf("closing\n");
    a.reset();
    PostMessageW(w, WM_CLOSE, 0, 0);
    Sleep(800);
    expect(IsWindow(w) && !IsWindowVisible(w), "closing hides the window but keeps Lull running");
    printf("  after closing: window %s, weather panes %s\n", IsWindowVisible(w) ? "visible" : "hidden", FindWindowW(L"LullWeather", nullptr) ? "still there" : "gone");
    PostMessageW(w, WM_APP + 3, 0, MAKELPARAM(NIN_SELECT, 1));
    Sleep(500);
    expect(IsWindowVisible(w), "the icon in the corner brings it back");
    PostMessageW(w, WM_CLOSE, 0, 0); Sleep(500);
    PostMessageW(w, WM_APP + 2, 0, 0); Sleep(500);
    expect(IsWindowVisible(w), "so does opening Lull again");

    PostMessageW(w, WM_APP + 3, MAKEWPARAM(600, 700), MAKELPARAM(WM_CONTEXTMENU, 1));
    menuKeys({VK_UP, VK_UP, VK_UP, VK_RETURN});        // Start with Windows
    wchar_t run[600] = {}; DWORD size = sizeof run;
    const bool on = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Lull", RRF_RT_REG_SZ, nullptr, run, &size) == ERROR_SUCCESS;
    printf("  starts with Windows as: %ls\n", run);
    expect(on && std::wstring(run).find(L"\" /background") != std::wstring::npos, "it can start with Windows, quietly");
    PostMessageW(w, WM_APP + 3, MAKEWPARAM(600, 700), MAKELPARAM(WM_CONTEXTMENU, 1));
    menuKeys({VK_UP, VK_UP, VK_UP, VK_RETURN});
    expect(RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Lull", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) != ERROR_SUCCESS, "and stop");
}

// The whole app inside this one, so its window can be looked at. Then worked by hand, and looked at again.
static void live(const std::string &folder) {
    CreateThread(nullptr, 0, [](void *) -> DWORD { return DWORD(runWindow(GetModuleHandleW(nullptr))); }, nullptr, 0, nullptr);
    Sleep(2500);
    shot(folder + "/live-1.bmp");
    hands();
    Sleep(1200);
    shot(folder + "/live-2.bmp");
    const HWND w = FindWindowW(L"LullWindow", nullptr);
    SendMessageW(w, WM_MOUSEMOVE, 0, MAKELPARAM(int(25 + 80 * 2) * GetDpiForWindow(w) / 96, int(360) * GetDpiForWindow(w) / 96));
    SendMessageW(w, WM_KEYDOWN, VK_TAB, 0);
    Sleep(400);
    shot(folder + "/live-3.bmp");
    // As if dragged onto a screen at 150%, then back.
    RECT r; GetWindowRect(w, &r);
    RECT bigger{r.left, r.top, r.left + 540, r.top + 783};
    SendMessageW(w, WM_DPICHANGED, MAKEWPARAM(144, 144), LPARAM(&bigger));
    Sleep(600);
    shot(folder + "/live-150.bmp");
    RECT c; GetClientRect(w, &c);
    expect(c.right == 540 && c.bottom == 783, "the window grows with the screen's scaling");
    SendMessageW(w, WM_DPICHANGED, MAKEWPARAM(96, 96), LPARAM(&r));
    Sleep(300);

    // How often the weather is drawn, and what the whole app costs, with rain and three sounds going.
    Com<IAccessible> a;
    AccessibleObjectFromWindow(w, DWORD(OBJID_CLIENT), __uuidof(IAccessible), a.any());
    const auto id = [](long i) { VARIANT v; v.vt = VT_I4; v.lVal = i; return v; };
    const auto set = [&](long i, const wchar_t *v) { BSTR b = SysAllocString(v); a->put_accValue(id(i), b); SysFreeString(b); };
    for (int sound = 0; sound < 8; sound++) set(9 + sound, sound == 0 || sound == 2 || sound == 5 ? L"50" : L"0");
    for (const char *kind : {"Clear", "Rain", "Storm", "Snow", "Fog"}) {
        const long which = std::string(kind) == "Clear" ? 2 : std::string(kind) == "Rain" ? 3 : std::string(kind) == "Storm" ? 4 : std::string(kind) == "Snow" ? 5 : 6;
        a->accDoDefaultAction(id(which));
        set(7, L"60");
        Sleep(3000);
        FILETIME made, gone, kernel0, user0, kernel1, user1;
        GetProcessTimes(GetCurrentProcess(), &made, &gone, &kernel0, &user0);
        const int before = Overlay::frames, shown = windowFrames; const double began = now();
        Sleep(5000);
        GetProcessTimes(GetCurrentProcess(), &made, &gone, &kernel1, &user1);
        const auto ticks = [](FILETIME f) { return double(ULARGE_INTEGER{{f.dwLowDateTime, f.dwHighDateTime}}.QuadPart) / 1e7; };
        const double took = now() - began, busy = ticks(kernel1) + ticks(user1) - ticks(kernel0) - ticks(user0);
        printf("%-6s %.1f pictures a second over %d screen(s), %s; window %.1f a second; whole app uses %.1f%% of one core\n", kind, (Overlay::frames - before) / took, int(Overlay::panes),
               Overlay::onGraphicsCard ? "graphics card" : "simple drawing", (windowFrames - shown) / took, 100 * busy / took);
    }
    a.reset();
    extras(w);
    shot(folder + "/live-4.bmp");
    // Leaving: the weather goes at once, the sound fades, then the app ends.
    printf("quitting from the corner\n");
    PostMessageW(w, WM_APP + 3, MAKEWPARAM(600, 700), MAKELPARAM(WM_CONTEXTMENU, 1));
    const HWND menu = waitForMenu();
    expect(menu != nullptr, "the icon has a menu");
    PostMessageW(menu, WM_KEYDOWN, VK_UP, 0); Sleep(120);
    const double asked = now();
    PostMessageW(menu, WM_KEYDOWN, VK_RETURN, 0);      // Quit Lull
    while (FindWindowW(L"LullWeather", nullptr) && now() - asked < 3) Sleep(5);
    const double weatherGone = now() - asked;
    while (FindWindowW(L"LullWindow", nullptr) && now() - asked < 5) Sleep(5);
    printf("weather gone after %.2f s, window after %.2f s\n", weatherGone, now() - asked);
    expect(weatherGone < 0.5, "closing takes the weather away at once");
    expect(!FindWindowW(L"LullWindow", nullptr), "and then the app");
}

// Where the simple drawing's time goes: drawing, or handing the picture to Windows.
static void costs() {
    WNDCLASSW c{}; c.lpfnWndProc = DefWindowProcW; c.lpszClassName = L"CostPane"; RegisterClassW(&c);
    const int w = GetSystemMetrics(SM_CXSCREEN), h = GetSystemMetrics(SM_CYSCREEN);
    const HWND pane = CreateWindowExW(WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"CostPane", L"", WS_POPUP, 0, 0, w, h, nullptr, nullptr, nullptr, nullptr);
    for (int kind : {int(Rain), int(Fog)}) {
        Field field{float(w), float(h)}; field.air.scale = 1; field.air.visible = 1;
        SkyNow sky; sky.weights[0] = 0; sky.weights[kind] = 1; sky.amount = 0.6f;
        SimplePainter offscreen, onscreen; offscreen.open(nullptr, w, h); onscreen.open(pane, w, h);
        ShowWindow(pane, SW_SHOWNOACTIVATE);
        double drawing = 0, showing = 0;
        for (int i = 0; i < 120; i++) {
            field.step(sky, 1 / 60.0f);
            double t = now(); offscreen.paint(field.marks, field.air); drawing += now() - t;
            t = now(); onscreen.paint(field.marks, field.air); showing += now() - t;
            MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        }
        printf("%s: drawing %.2f ms, drawing and showing %.2f ms a picture\n", kind == Rain ? "rain" : "fog", drawing / 120 * 1000, showing / 120 * 1000);
    }
    DestroyWindow(pane);
    // An ordinary window the size of Lull's, given a new picture 30 times a second.
    {
        const HWND plain = CreateWindowExW(0, L"CostPane", L"", WS_POPUP | WS_VISIBLE, 100, 100, 360, 522, nullptr, nullptr, nullptr, nullptr);
        BITMAPINFO i{}; i.bmiHeader = {40, 360, -522, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void *bits; const HDC mem = CreateCompatibleDC(nullptr); SelectObject(mem, CreateDIBSection(mem, &i, DIB_RGB_COLORS, &bits, nullptr, 0));
        FILETIME a, b, k0, u0, k1, u1;
        GetProcessTimes(GetCurrentProcess(), &a, &b, &k0, &u0);
        const double began = now();
        for (int f = 0; f < 150; f++) {
            std::fill(static_cast<uint32_t *>(bits), static_cast<uint32_t *>(bits) + 360 * 522, 0xFF000000u | (f * 0x010101u));
            const HDC to = GetDC(plain); BitBlt(to, 0, 0, 360, 522, mem, 0, 0, SRCCOPY); ReleaseDC(plain, to);
            MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
            Sleep(33);
        }
        GetProcessTimes(GetCurrentProcess(), &a, &b, &k1, &u1);
        const auto ticks = [](FILETIME f) { return double(ULARGE_INTEGER{{f.dwLowDateTime, f.dwHighDateTime}}.QuadPart) / 1e7; };
        printf("a plain window shown 30 times a second: %.1f%% of one core\n", 100 * (ticks(k1) + ticks(u1) - ticks(k0) - ticks(u0)) / (now() - began));
        DestroyWindow(plain);
    }
    // The sound alone: rain, wind and a stream at half.
    Mix m; SoundEngine e; m.turn(0, 0.5f); m.turn(2, 0.5f); m.turn(5, 0.5f); e.apply(m);
    Sleep(1500);
    FILETIME a, b, k0, u0, k1, u1;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k0, &u0);
    const double began = now();
    Sleep(5000);
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k1, &u1);
    const auto ticks = [](FILETIME f) { return double(ULARGE_INTEGER{{f.dwLowDateTime, f.dwHighDateTime}}.QuadPart) / 1e7; };
    printf("three sounds alone: %.1f%% of one core\n", 100 * (ticks(k1) + ticks(u1) - ticks(k0) - ticks(u0)) / (now() - began));
}

int main(int count, char **words) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string what = count > 1 ? words[1] : "logic";
    if (what == "logic") logic();
    else if (what == "pictures") pictures(words[2]);
    else if (what == "sound") sound();
    else if (what == "access") access();
    else if (what == "hands") hands();
    else if (what == "live") live(words[2]);
    else if (what == "costs") costs();
    else if (what == "shot") { shot(words[2]); return 0; }
    else if (what == "visible") { const HWND w = FindWindowW(L"LullWindow", nullptr); printf("%s\n", !w ? "not running" : IsWindowVisible(w) ? "visible" : "hidden"); return 0; }
    else if (what == "close") { if (const HWND w = FindWindowW(L"LullWindow", nullptr)) PostMessageW(w, WM_CLOSE, 0, 0); return 0; }
    else if (what == "weather") { if (const HWND w = FindWindowW(L"LullWindow", nullptr)) { CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED); Com<IAccessible> a; AccessibleObjectFromWindow(w, DWORD(OBJID_CLIENT), __uuidof(IAccessible), a.any()); VARIANT v; v.vt = VT_I4; v.lVal = 2 + atoi(words[2]); if (a) a->accDoDefaultAction(v); } return 0; }
    printf("%s: %d passed, %d failed\n", what.c_str(), passed, failed);
    return failed != 0;
}
