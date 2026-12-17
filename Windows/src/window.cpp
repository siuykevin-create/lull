#include "access.h"
#include "lull.h"
#include <algorithm>
#include <commctrl.h>
#include <dwmapi.h>
#include <memory>
#include <objidl.h>
#include <shellapi.h>
#include <string>
#include <windowsx.h>
namespace Gdiplus { using std::max; using std::min; }
#include <gdiplus.h>
using namespace Gdiplus;

// Everything is laid out in points, as on the Mac, and scaled to the screen.
std::atomic<int> windowFrames{0};
static constexpr float kWidth = 360, kHeight = 522;
static const wchar_t *const kClass = L"LullWindow";
static const UINT kComeForward = WM_APP + 2, kCorner = WM_APP + 3;
static const UINT kTaskbarBack = RegisterWindowMessageW(L"TaskbarCreated");
enum Timers { FrameTimer = 1, SaveTimer, LeaveTimer, SleepTimerTick };
static const wchar_t *const kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
enum Commands { MuteCommand = 1, SimpleCommand, QuitCommand, OpenCommand = 10, KeepCommand, SignInCommand,
                FirstMix = 100, SaveMix = 200, FirstDelete = 300, TimerOff = 400, FirstTimer, FirstWeather = 500 };

// Parts of the window, numbered as screen readers see them.
enum Part { Nothing, Speaker, Choice, Amount = Choice + kWeathers, Visibility, FirstDial, Minimise = FirstDial + kSounds, Close,
            Volume, MixesButton, TimerButton, PartCount = TimerButton };
static bool isChoice(int p) { return p >= Choice && p < Amount; }
static bool isDial(int p) { return p >= FirstDial && p < Minimise; }
static bool isSlider(int p) { return p == Amount || p == Visibility; }
static bool isWindowButton(int p) { return p == Minimise || p == Close; }
static bool isMenuButton(int p) { return p == MixesButton || p == TimerButton; }
static bool isAdjustable(int p) { return isDial(p) || isSlider(p) || p == Volume; }

/// The crescent of the sleep timer: a circle with a smaller one taken out of its top right.
static void moonPath(GraphicsPath &path, float cx, float cy, float big) {
    const float small = big * 0.82f, ix = big * 0.54f, iy = -big * 0.40f, d = std::hypot(ix, iy);
    const float a = (big * big - small * small + d * d) / (2 * d), h = std::sqrt(big * big - a * a);
    const float ux = ix / d, uy = iy / d;
    const float p1x = a * ux - h * uy, p1y = a * uy + h * ux, p2x = a * ux + h * uy, p2y = a * uy - h * ux;
    const auto deg = [](float y, float x) { return std::atan2(y, x) * 180 / 3.14159265f; };
    float from = deg(p1y, p1x), to = deg(p2y, p2x);
    while (to <= from) to += 360;
    path.AddArc(cx - big, cy - big, 2 * big, 2 * big, from, to - from);                  // the outside, the long way round
    float back = deg(p2y - iy, p2x - ix), end = deg(p1y - iy, p1x - ix);
    while (end >= back) end -= 360;
    path.AddArc(cx + ix - small, cy + iy - small, 2 * small, 2 * small, back, end - back);  // the inside edge, facing the middle
    path.CloseFigure();
}

/// Asks for a name, in a small box of the system's own making.
static std::wstring askForName(HWND owner, const std::wstring &suggestion) {
    struct Builder {
        std::vector<WORD> w;
        void dword(DWORD d) { w.push_back(LOWORD(d)); w.push_back(HIWORD(d)); }
        void str(const wchar_t *s) { while (*s) w.push_back(*s++); w.push_back(0); }
        void item(DWORD style, short x, short y, short cx, short cy, WORD id, WORD kind, const wchar_t *text) {
            if (w.size() % 2) w.push_back(0);
            dword(style | WS_CHILD | WS_VISIBLE); dword(0);
            for (short v : {x, y, cx, cy}) w.push_back(WORD(v));
            w.push_back(id); w.push_back(0xFFFF); w.push_back(kind); str(text); w.push_back(0);
        }
    } b;
    b.dword(DS_MODALFRAME | DS_CENTER | DS_SETFONT | WS_POPUP | WS_CAPTION | WS_SYSMENU); b.dword(0);
    for (WORD v : {WORD(4), WORD(0), WORD(0), WORD(196), WORD(66)}) b.w.push_back(v);
    b.w.push_back(0); b.w.push_back(0); b.str(L"Save mix");
    b.w.push_back(9); b.str(L"Segoe UI");
    b.item(SS_LEFT, 10, 8, 176, 10, 0xFFFF, 0x0082, L"Name this mix:");
    b.item(ES_AUTOHSCROLL | WS_BORDER | WS_TABSTOP, 10, 20, 176, 13, 100, 0x0081, L"");
    b.item(BS_DEFPUSHBUTTON | WS_TABSTOP, 82, 44, 50, 14, IDOK, 0x0080, L"Save");
    b.item(BS_PUSHBUTTON | WS_TABSTOP, 136, 44, 50, 14, IDCANCEL, 0x0080, L"Cancel");
    struct Answer { std::wstring text; } answer{suggestion};
    const auto proc = [](HWND d, UINT m, WPARAM a, LPARAM l) -> INT_PTR {
        auto *answer = reinterpret_cast<Answer *>(GetWindowLongPtrW(d, DWLP_USER));
        if (m == WM_INITDIALOG) {
            SetWindowLongPtrW(d, DWLP_USER, l);
            answer = reinterpret_cast<Answer *>(l);
            const HWND field = GetDlgItem(d, 100);
            SendMessageW(field, EM_LIMITTEXT, 40, 0);
            SetWindowTextW(field, answer->text.c_str());
            SendMessageW(field, EM_SETSEL, 0, -1);
            SetFocus(field);
            return FALSE;
        }
        if (m == WM_COMMAND && (LOWORD(a) == IDOK || LOWORD(a) == IDCANCEL)) {
            if (LOWORD(a) == IDOK) {
                wchar_t text[64] = {};
                GetDlgItemTextW(d, 100, text, 64);
                std::wstring name(text);
                const auto first = name.find_first_not_of(L" \t"), last = name.find_last_not_of(L" \t");
                name = first == std::wstring::npos ? L"" : name.substr(first, last - first + 1);
                if (name.empty()) { MessageBeep(MB_OK); return TRUE; }
                answer->text = name;
            } else answer->text.clear();
            EndDialog(d, LOWORD(a));
            return TRUE;
        }
        return FALSE;
    };
    const INT_PTR result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr), reinterpret_cast<const DLGTEMPLATE *>(b.w.data()), owner, proc, LPARAM(&answer));
    return result == IDOK ? answer.text : L"";
}

/// Starting with Windows, through the per-user Run list.
static std::wstring exePath() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
    return path;
}
static bool opensAtSignIn() {
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Lull", RRF_RT_REG_SZ, nullptr, nullptr, nullptr) == ERROR_SUCCESS;
}
static void setOpensAtSignIn(bool on) {
    HKEY key;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return;
    if (on) {
        const std::wstring command = L"\"" + exePath() + L"\" /background";
        RegSetValueExW(key, L"Lull", 0, REG_SZ, reinterpret_cast<const BYTE *>(command.c_str()), DWORD((command.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteValueW(key, L"Lull");
    RegCloseKey(key);
}

static Color grey(float v, float alpha = 1) { const BYTE g = BYTE(std::min(255.0f, std::max(0.0f, v))); return Color(BYTE(alpha * 255 + 0.5f), g, g, g); }
static const Color kLight(255, 0xF2, 0xE2, 0x50);      // the one yellow light
static Color blend(Color a, Color b, float t) {
    return Color(255, BYTE(lerp(a.GetR(), b.GetR(), t)), BYTE(lerp(a.GetG(), b.GetG(), t)), BYTE(lerp(a.GetB(), b.GetB(), t)));
}
static void roundedPath(GraphicsPath &p, RectF r, float radius) {
    const float d = radius * 2;
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.GetRight() - d, r.Y, d, d, 270, 90);
    p.AddArc(r.GetRight() - d, r.GetBottom() - d, d, d, 0, 90);
    p.AddArc(r.X, r.GetBottom() - d, d, d, 90, 90);
    p.CloseFigure();
}
static void fillRounded(Graphics &g, RectF r, float radius, Color c) { GraphicsPath p; roundedPath(p, r, radius); SolidBrush b(c); g.FillPath(&b, &p); }
static void strokeRounded(Graphics &g, RectF r, float radius, Color c) { GraphicsPath p; roundedPath(p, r, radius); Pen pen(c, 1); g.DrawPath(&pen, &p); }
static void line(Graphics &g, float x1, float y1, float x2, float y2, float width, Color c) {
    Pen p(c, width);
    p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    g.DrawLine(&p, x1, y1, x2, y2);
}

class LullWindow final : AccessSource {
public:
    int run(HINSTANCE instance, bool background);

private:
    struct Dial { float shown = 0, lit = 1, hover = 0, number = 0; };
    HWND window = nullptr, tips = nullptr;
    float scale = 1;
    Mix mix;
    Mixes mixes;
    SleepTimer timer;
    bool silencedByTimer = false, hasCornerIcon = false;
    int menuOpen = Nothing, menuJustClosed = Nothing;
    double menuClosedAt = -10;
    std::wstring cornerTip;
    Sky sky;
    std::unique_ptr<SoundEngine> engine;
    std::unique_ptr<Overlay> overlay;
    Backdrop backdrop;
    Band bands[8];
    SkyNow air;

    HDC dc = nullptr;                                  // the finished picture
    HBITMAP bitmap = nullptr;
    HGDIOBJ oldBitmap = nullptr;
    uint32_t *pixels = nullptr;
    int width = 0, height = 0;
    std::vector<uint32_t> controls;                    // drawn only when they change, then laid over the sky each frame
    std::vector<float> drawnAs;                        // what they looked like then
    std::unique_ptr<FontFamily> family;

    Dial dials[kSounds];
    std::unique_ptr<Turn> turn;
    int hovered = Nothing, pressed = Nothing, focused = Nothing;
    bool focusedByKey = false, isTracking = false, isLeaving = false;
    RectF slots[kWeathers], lamp, lampFrom;
    double lampSince = -10, last = -1;
    float sliders = 0;                                 // 0 gone, 1 there
    UINT pace = 0;

    static LRESULT CALLBACK proc(HWND w, UINT message, WPARAM a, LPARAM b);
    LRESULT handle(UINT message, WPARAM a, LPARAM b);
    void create(HINSTANCE instance);
    void resize();
    void apply();
    void placeTips();

    void wake();
    void tick();
    bool advance(float dt);
    void paint();
    void text(Graphics &g, const wchar_t *s, float size, RectF in, Color c, StringAlignment across = StringAlignmentCenter);
    void paintPicker(Graphics &g);
    void paintSlider(Graphics &g, int part);
    void paintDial(Graphics &g, int sound);
    void paintCorner(Graphics &g);
    void paintTitleControls(Graphics &g);

    void showWindow();
    void hideWindow();
    void cornerIcon(DWORD how);
    void updateCornerTip();
    HMENU mixesMenu();
    HMENU timerMenu();
    HMENU fullMenu(bool fromCorner);
    void command(int id);
    void openMenuButton(int part);
    void saveMix();
    void startTimer(int minutes);
    void stopTimer();
    void timerTick();

    RectF placeOf(int part) const;
    int partUnder(PointF p) const;
    PointF fromScreen(POINT p) const { ScreenToClient(window, &p); return {p.x / scale, p.y / scale}; }
    PointF fromDial(int part, PointF p) const { const RectF r = placeOf(part); return {p.X - r.X - 39, r.Y + 31 - p.Y}; }
    float valueOf(int part) const;
    void setValue(int part, float v);
    void followSlider(PointF p);
    void press(int part);
    void focusOn(int part, bool byKey);
    void moveFocus(int step);
    bool key(WPARAM k);
    void rawMove(HRAWINPUT input);
    void menu(POINT at, bool fromCorner = false);
    void leave();

    int partCount() override { return PartCount; }
    AccessPart part(int id) override;
    int partAt(POINT p) override { return partUnder(fromScreen(p)); }
    int focusedPart() override { return focused == Choice ? Choice + int(mix.weather) : focused; }
    void pressPart(int id) override { press(id); }
    void setPart(int id, float v) override { setValue(id, v); }
    void focusPart(int id) override { focusOn(id, true); }
};

// MARK: Layout

RectF LullWindow::placeOf(int p) const {
    if (p == Speaker) return {10, 4, 30, 24};
    if (p == Volume) return {42, 4, 64, 24};
    if (p == MixesButton) return {112, 4, 52, 24};
    if (p == TimerButton) return {166, 4, 58, 24};
    if (isChoice(p)) return slots[p - Choice];
    if (p == Amount) return {22, 88, 316, 24};
    if (p == Visibility) return {22, 112, 316, 24};
    if (isDial(p)) { const int i = p - FirstDial; return {21.0f + 80 * (i % 4), 334.0f + 90 * (i / 4), 78, 84}; }
    if (p == Minimise) return {kWidth - 92, 0, 46, 32};
    if (p == Close) return {kWidth - 46, 0, 46, 32};
    return {};
}

int LullWindow::partUnder(PointF at) const {
    for (int p = 1; p <= PartCount; p++) {
        if (isSlider(p) && mix.weather == Clear) continue;
        RectF r = placeOf(p);
        if (isChoice(p)) r.Inflate(5, 6);
        if (r.Contains(at)) return p;
    }
    return Nothing;
}

float LullWindow::valueOf(int p) const {
    return p == Amount ? mix.amount : p == Visibility ? mix.visibility : p == Volume ? mix.volume : isDial(p) ? mix.levels[p - FirstDial] : 0;
}

void LullWindow::setValue(int p, float v) {
    if (p == Amount) mix.setAmount(v);
    else if (p == Visibility) mix.setVisibility(v);
    else if (p == Volume) mix.setVolume(v);
    else if (isDial(p)) { mix.turn(p - FirstDial, v); dials[p - FirstDial].number = 1.1f; wake(); }
    else return;
    NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, window, OBJID_CLIENT, p);
}

// MARK: Drawing

void LullWindow::text(Graphics &g, const wchar_t *s, float size, RectF in, Color c, StringAlignment across) {
    StringFormat f(StringFormat::GenericTypographic());
    f.SetAlignment(across);
    f.SetLineAlignment(StringAlignmentCenter);
    f.SetFormatFlags(f.GetFormatFlags() | StringFormatFlagsNoWrap | StringFormatFlagsNoClip);
    Font font(family.get(), size, FontStyleRegular, UnitPixel);
    SolidBrush b(c);
    g.DrawString(s, -1, &font, in, &f, &b);
}

/// Five words on the sky. The chosen one sits in a small black window with its light on,
/// and each letter changes exactly as the edge of that window passes it.
void LullWindow::paintPicker(Graphics &g) {
    if (isChoice(hovered) && hovered - Choice != mix.weather) fillRounded(g, slots[hovered - Choice], 5, grey(0x0A, 0.10f));
    for (int w = 0; w < kWeathers; w++) text(g, kWeatherNames[w], 13.5f, slots[w], grey(0x1A));
    fillRounded(g, lamp, 5, grey(0));
    g.SetClip(lamp);
    for (int w = 0; w < kWeathers; w++) if (slots[w].IntersectsWith(lamp)) text(g, kWeatherNames[w], 13.5f, slots[w], kLight);
    g.ResetClip();
    if (focusedByKey && focused == Choice) { RectF r = lamp; r.Inflate(3, 3); strokeRounded(g, r, 8, grey(0x0A)); }
}

void LullWindow::paintSlider(Graphics &g, int p) {
    if (sliders <= 0.004f) return;
    const RectF r = placeOf(p);
    const float y = r.Y + r.Height / 2, left = r.X + 53, right = r.GetRight() - 53, x = left + (right - left) * valueOf(p);
    line(g, left, y, right, y, 1.5f, grey(0x0A, 0.22f * sliders));
    line(g, left, y, x, y, 1.5f, grey(0x0A, sliders));
    fillRounded(g, {x - 4, y - 7.5f, 8, 15}, 2.5f, grey(0x0A, sliders));
    if (focusedByKey && focused == p) strokeRounded(g, {x - 7, y - 10.5f, 14, 21}, 5, grey(0x0A));
    const bool fog = mix.weather == Fog;
    const wchar_t *less = p == Visibility ? L"Faint" : fog ? L"Thin" : L"Light", *more = p == Visibility ? L"Bold" : fog ? L"Thick" : L"Heavy";
    text(g, less, 11, {r.X + 11, r.Y, 46, r.Height}, grey(0x20, sliders), StringAlignmentNear);
    text(g, more, 11, {r.GetRight() - 57, r.Y, 46, r.Height}, grey(0x20, sliders), StringAlignmentFar);
}

void LullWindow::paintDial(Graphics &g, int i) {
    const Dial &d = dials[i];
    const RectF r = placeOf(FirstDial + i);
    const float cx = r.X + 39, cy = r.Y + 31, on = std::min(1.0f, d.shown / 0.03f);
    const auto arc = [&](float level, Color c) {
        Pen p(c, 2.5f);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        g.DrawArc(&p, cx - 25.5f, cy - 25.5f, 51.0f, 51.0f, 135.0f, std::max(0.1f, 270 * level));
    };
    arc(1, grey(0x2A + 0x16 * d.hover));
    const Color light = blend(grey(0x8C), kLight, d.lit);
    if (d.shown > 0.001f) arc(d.shown, light);

    // The face carries the photo's gradient: pale at the top, gone by the bottom.
    const RectF face(cx - 18.5f, cy - 18.5f, 37, 37);
    LinearGradientBrush fill(PointF(cx, face.Y - 0.5f), PointF(cx, face.GetBottom() + 0.5f), Color(), Color());
    const Color stops[] = {grey(0x4A + 0x0E * d.hover + 0x1A * on * d.lit), grey(0x24), grey(0x12)};
    const REAL places[] = {0, 0.55f, 1};
    fill.SetInterpolationColors(stops, places, 3);
    g.FillEllipse(&fill, face);

    const float a = (135 + 270 * d.shown) * 3.14159265f / 180, ca = std::cos(a), sa = std::sin(a);
    line(g, cx + ca * 8.5f, cy + sa * 8.5f, cx + ca * 14.5f, cy + sa * 14.5f, 2.5f, blend(grey(0x80), light, on));
    if (focusedByKey && focused == FirstDial + i) { Pen p(grey(0xDF), 1); g.DrawEllipse(&p, cx - 30, cy - 30, 60.0f, 60.0f); }

    const bool showsNumber = d.number > 0 || (turn && pressed == FirstDial + i && !turn->isClick());
    const std::wstring label = showsNumber ? std::to_wstring(std::lround(mix.levels[i] * 100)) : kSoundNames[i];
    text(g, label.c_str(), 12, {r.X, r.Y + 63, 78, 18}, grey(0x96 + (0xE4 - 0x96) * std::max(on * d.lit, d.hover)));
}

/// The speaker, and the window's own two buttons.
void LullWindow::paintCorner(Graphics &g) {
    const RectF s = placeOf(Speaker), m = placeOf(Minimise), x = placeOf(Close);
    const bool held = pressed == Speaker && hovered == Speaker;
    if (hovered == Speaker) fillRounded(g, s, 5, grey(0x0A, held ? 0.18f : 0.10f));
    if (focusedByKey && focused == Speaker) strokeRounded(g, {s.X + 0.5f, s.Y + 0.5f, s.Width - 1, s.Height - 1}, 5, grey(0x0A));
    const Color ink = grey(0x1A);
    const float ox = s.X + 4, oy = s.Y;
    const PointF body[] = {{ox + 2.5f, oy + 9.5f}, {ox + 5.5f, oy + 9.5f}, {ox + 9.5f, oy + 6}, {ox + 9.5f, oy + 18}, {ox + 5.5f, oy + 14.5f}, {ox + 2.5f, oy + 14.5f}};
    SolidBrush fill(ink);
    Pen soft(ink, 1.2f);
    soft.SetLineJoin(LineJoinRound);
    g.FillPolygon(&fill, body, 6);
    g.DrawPolygon(&soft, body, 6);
    if (mix.playing) {
        Pen p(ink, 1.5f);
        p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
        g.DrawArc(&p, ox + 6.5f, oy + 8, 8.0f, 8.0f, -48.0f, 96.0f);
        g.DrawArc(&p, ox + 4, oy + 5, 14.0f, 14.0f, -48.0f, 96.0f);
    } else {
        line(g, ox + 13.5f, oy + 9.5f, ox + 18.5f, oy + 14.5f, 1.5f, ink);
        line(g, ox + 18.5f, oy + 9.5f, ox + 13.5f, oy + 14.5f, 1.5f, ink);
    }

    SolidBrush shade(grey(0x0A, pressed == Minimise ? 0.18f : 0.10f)), red(Color(pressed == Close ? 0xE6 : 0xFF, 0xC4, 0x2B, 0x1C));
    if (hovered == Minimise) g.FillRectangle(&shade, m);
    if (hovered == Close) g.FillRectangle(&red, x);
    const float y = std::floor(16 * scale) / scale + 0.5f / scale, mx = m.X + 23, cx = x.X + 23;
    Pen thin(ink, std::max(1.0f, std::floor(scale)) / scale), cross(hovered == Close ? grey(0xFF) : ink, 1);
    g.DrawLine(&thin, mx - 5, y, mx + 5, y);
    g.DrawLine(&cross, cx - 4.7f, 11.3f, cx + 4.7f, 20.7f);
    g.DrawLine(&cross, cx - 4.7f, 20.7f, cx + 4.7f, 11.3f);
}

/// Lull's own volume, then the two menus.
void LullWindow::paintTitleControls(Graphics &g) {
    const Color ink = grey(0x1A);
    const RectF v = placeOf(Volume);
    const float y = v.Y + v.Height / 2, left = v.X + 5, right = v.GetRight() - 5, x = left + (right - left) * mix.volume;
    line(g, left, y, right, y, 2, grey(0x0A, 0.22f));
    line(g, left, y, x, y, 2, grey(0x0A, mix.playing ? 1.0f : 0.45f));
    SolidBrush knob(grey(0x0A));
    g.FillEllipse(&knob, x - 4.5f, y - 4.5f, 9.0f, 9.0f);
    if (focusedByKey && focused == Volume) { Pen p(grey(0x0A), 1); g.DrawEllipse(&p, x - 7.5f, y - 7.5f, 15.0f, 15.0f); }

    for (int p : {MixesButton, TimerButton}) {
        const RectF r = placeOf(p);
        if (menuOpen == p || (hovered == p && !menuOpen)) fillRounded(g, r, 5, grey(0x0A, menuOpen == p ? 0.18f : 0.10f));
        if (focusedByKey && focused == p) strokeRounded(g, {r.X + 0.5f, r.Y + 0.5f, r.Width - 1, r.Height - 1}, 5, grey(0x0A));
    }
    text(g, L"Mixes", 12.5f, placeOf(MixesButton), ink);
    const RectF t = placeOf(TimerButton);
    const std::wstring left_ = timer.label();
    GraphicsPath moon;
    moonPath(moon, left_.empty() ? t.X + t.Width / 2 : t.X + 11, t.Y + t.Height / 2, 6);
    SolidBrush fill(ink);
    g.FillPath(&fill, &moon);
    if (!left_.empty()) text(g, left_.c_str(), 11.5f, {t.X + 20, t.Y, t.Width - 22, t.Height}, ink, StringAlignmentNear);
}

void LullWindow::paint() {
    if (!pixels) return;
    windowFrames++;
    const float *w = air.weights;
    backdrop.draw(pixels, width, height, scale, bands, 1 - 0.10f * w[Rain] - 0.36f * w[Storm] - 0.05f * w[Fog], w[Fog] + 0.25f * w[Snow], air.flash);

    // Everything that decides how the controls look. Only if some of it has changed are they drawn again.
    std::vector<float> now_{scale, float(hovered), float(pressed), float(focused), float(focusedByKey), float(mix.playing), float(mix.weather), mix.amount, mix.visibility,
                            sliders, lamp.X, lamp.Width, float(turn && !turn->isClick()), mix.volume, float(menuOpen),
                            timer.isRunning() ? float(std::ceil(timer.remaining() / SleepTimer::minute)) : -1.0f};
    for (int i = 0; i < kSounds; i++) {
        const Dial &d = dials[i];
        now_.insert(now_.end(), {d.shown, d.lit, d.hover, float(d.number > 0), float(std::lround(mix.levels[i] * 100))});
    }
    if (now_ != drawnAs || controls.size() != size_t(width) * height) {
        drawnAs = now_;
        controls.assign(size_t(width) * height, 0);
        Bitmap over(width, height, width * 4, PixelFormat32bppPARGB, reinterpret_cast<BYTE *>(controls.data()));
        Graphics g(&over);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.SetTextRenderingHint(scale < 1.4f ? TextRenderingHintAntiAliasGridFit : TextRenderingHintAntiAlias);
        g.ScaleTransform(scale, scale);
        paintCorner(g);
        paintTitleControls(g);
        paintPicker(g);
        paintSlider(g, Amount);
        paintSlider(g, Visibility);
        for (int i = 0; i < kSounds; i++) paintDial(g, i);
    }
    for (size_t i = 0, n = controls.size(); i < n; i++) {
        const uint32_t c = controls[i], keep = 255 - (c >> 24);
        if (keep == 255) continue;
        const uint32_t p = pixels[i];
        const uint32_t rb = ((p & 0xFF00FF) * keep >> 8) & 0xFF00FF, g = ((p & 0xFF00) * keep >> 8) & 0xFF00;
        pixels[i] = 0xFF000000u | ((c & 0xFFFFFF) + rb + g);
    }
    const HDC screen = GetDC(window);
    BitBlt(screen, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    ReleaseDC(window, screen);
}

// MARK: Movement

void LullWindow::wake() {
    if (!window || IsIconic(window) || !IsWindowVisible(window) || isLeaving || pace) return;
    last = -1;
    pace = 10;
    SetTimer(window, FrameTimer, pace, nullptr);
}

/// Moves the controls on by `dt`. True while there is still something to animate.
bool LullWindow::advance(float dt) {
    bool moving = false;
    const auto ease = [&](float &v, float goal, float over) {
        if (v == goal) return;
        v += (goal - v) * (1 - std::exp(-dt / over));
        if (std::fabs(goal - v) < 0.002f) v = goal;
        moving = true;
    };
    for (int i = 0; i < kSounds; i++) {
        Dial &d = dials[i];
        const bool held = turn && pressed == FirstDial + i;
        // Stuck to the hand while turning, a quick sweep after a click.
        ease(d.shown, mix.levels[i], held ? 0.018f : 0.085f);
        ease(d.lit, mix.playing ? 1.0f : 0.0f, 0.12f);
        ease(d.hover, held || (hovered == FirstDial + i && !turn) ? 1.0f : 0.0f, 0.06f);
        if (d.number > 0 && !held) { d.number = std::max(0.0f, d.number - dt); moving = true; }
        if (held) moving = true;
    }
    ease(sliders, mix.weather == Clear ? 0.0f : 1.0f, 0.10f);
    const float t = reduceMotion() ? 1 : clamp01(float((now() - lampSince) / 0.26)), e = 1 - (1 - t) * (1 - t) * (1 - t);
    const RectF to = slots[mix.weather];
    const RectF next(lerp(lampFrom.X, to.X, e), to.Y, lerp(lampFrom.Width, to.Width, e), to.Height);
    if (!next.Equals(lamp)) { lamp = next; moving = true; }
    return moving;
}

void LullWindow::tick() {
    // Far to near.
    static const int order[8] = {AMBIENT_THUNDER, AMBIENT_WIND, AMBIENT_BIRDS, AMBIENT_RAIN, AMBIENT_WAVES, AMBIENT_STREAM, AMBIENT_FIRE, AMBIENT_CRICKETS};
    static const float drift[8] = {0, 9, 0, 3, 11, 13, 0, 0}, morph[8] = {0.03f, 0.06f, 0.05f, 0.05f, 0.05f, 0.16f, 0.22f, 0.10f};
    const double t = now();
    const float dt = last < 0 ? 0.016f : float(std::min(0.1, t - last));
    last = t;
    air = sky.advance(t);

    // Full speed while something is being handled or changing, half speed for the hills moving with the sound.
    bool quick = advance(dt), moving = quick || !air.isSettled;
    const bool still = reduceMotion();
    for (int k = 0; k < 8; k++) {
        const float level = mix.playing ? mix.levels[order[k]] : 0, loud = level > 0 && engine ? engine->motion(order[k]) : 0;
        const float goal = level * 0.72f + loud * 0.5f * std::sqrt(level), step = goal - bands[k].rise;      // mostly the dial, with a little of the sound itself
        bands[k].rise += step * (1 - std::exp(-dt / 0.28f));
        if (std::fabs(step) < 0.0008f) bands[k].rise = goal;
        if (level > 0 && !still) { bands[k].drift += dt * drift[k]; bands[k].shape += dt * morph[k] * (0.6f + 1.6f * loud); }
        if (level > 0 || step != 0) moving = true;
    }
    paint();
    // Nothing sounding, nothing changing: hold the last picture and use no power.
    const UINT wanted = !moving || IsIconic(window) || !IsWindowVisible(window) ? 0 : quick || air.flash > 0 ? 10 : 28;
    if (wanted == pace) return;
    pace = wanted;
    if (pace) SetTimer(window, FrameTimer, pace, nullptr); else KillTimer(window, FrameTimer);
}

/// Everything the mix controls, whenever it changes.
void LullWindow::apply() {
    if (isLeaving) return;
    if (silencedByTimer && mix.playing) silencedByTimer = false;
    engine->apply(mix, silencedByTimer ? 0 : timer.fade());
    sky.set(mix.weather, mix.amount);
    overlay->set(mix.visibility, mix.simple);
    const RectF to = slots[mix.weather];
    static Weather lit = mix.weather;
    if (lit != mix.weather) { lit = mix.weather; lampFrom = lamp; lampSince = now(); }
    if (mix.weather == Clear && isSlider(focused)) focused = Nothing;
    if (lamp.Width == 0) lamp = lampFrom = to;
    updateCornerTip();
    wake();
    SetTimer(window, SaveTimer, 500, nullptr);
}

// MARK: Sleep timer

void LullWindow::startTimer(int minutes) {
    timer.start(minutes);
    SetTimer(window, SleepTimerTick, 250, nullptr);
    timerTick();
}

void LullWindow::stopTimer() {
    timer.stop();
    KillTimer(window, SleepTimerTick);
    engine->apply(mix, silencedByTimer ? 0 : 1);
    NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, window, OBJID_CLIENT, TimerButton);
    updateCornerTip();
    wake();
}

/// The sound fades over the last minute. At the end everything stops and the sky clears, while still silent.
void LullWindow::timerTick() {
    if (!timer.isRunning()) return;
    if (timer.remaining() <= 0) {
        silencedByTimer = true;
        mix.stopAll();
        stopTimer();
        return;
    }
    engine->apply(mix, silencedByTimer ? 0 : timer.fade());
    updateCornerTip();
    wake();
}

// MARK: Hands

void LullWindow::followSlider(PointF p) {
    const RectF r = placeOf(pressed);
    if (pressed == Volume) setValue(Volume, (p.X - r.X - 5) / (r.Width - 10));
    else setValue(pressed, (p.X - r.X - 53) / (r.Width - 106));
}

void LullWindow::press(int p) {
    if (p == Speaker) { mix.togglePlaying(); NotifyWinEvent(EVENT_OBJECT_NAMECHANGE, window, OBJID_CLIENT, p); }
    else if (isChoice(p)) { mix.choose(Weather(p - Choice)); NotifyWinEvent(EVENT_OBJECT_STATECHANGE, window, OBJID_CLIENT, p); }
    else if (isDial(p)) { mix.toggle(p - FirstDial); NotifyWinEvent(EVENT_OBJECT_VALUECHANGE, window, OBJID_CLIENT, p); }
    else if (p == Minimise) ShowWindow(window, SW_MINIMIZE);
    else if (p == Close) PostMessageW(window, WM_CLOSE, 0, 0);
    else if (isMenuButton(p)) openMenuButton(p);
}

void LullWindow::focusOn(int p, bool byKey) {
    if (isChoice(p)) p = Choice;                       // the five words count as one
    focused = isWindowButton(p) ? int(Nothing) : p;
    focusedByKey = byKey;
    if (focused) NotifyWinEvent(EVENT_OBJECT_FOCUS, window, OBJID_CLIENT, focusedPart());
    wake();
}

void LullWindow::moveFocus(int step) {
    std::vector<int> stops{Choice};
    if (mix.weather != Clear) { stops.push_back(Amount); stops.push_back(Visibility); }
    for (int i = 0; i < kSounds; i++) stops.push_back(FirstDial + i);
    for (int p : {int(Speaker), int(Volume), int(MixesButton), int(TimerButton)}) stops.push_back(p);
    const auto at = std::find(stops.begin(), stops.end(), focused);
    const int count = int(stops.size()), i = at == stops.end() ? (step > 0 ? 0 : count - 1) : (int(at - stops.begin()) + step + count) % count;
    focusOn(stops[i], true);
}

bool LullWindow::key(WPARAM k) {
    const bool shift = GetKeyState(VK_SHIFT) < 0, control = GetKeyState(VK_CONTROL) < 0;
    if (control && k >= '1' && k < '1' + kWeathers) { press(Choice + int(k - '1')); return true; }
    if (control) return false;
    if (k == VK_SPACE) { press(Speaker); return true; }
    if (k == VK_TAB) { moveFocus(shift ? -1 : 1); return true; }
    const int step = k == VK_UP || k == VK_RIGHT ? 1 : k == VK_DOWN || k == VK_LEFT ? -1 : 0;
    if (focused == Choice && step) {
        // Along the row of words: right and down go forward.
        const int way = k == VK_RIGHT || k == VK_DOWN ? 1 : -1;
        focusedByKey = true;
        press(Choice + std::min(kWeathers - 1, std::max(0, int(mix.weather) + way)));
        return true;
    }
    if (isMenuButton(focused) && (k == VK_RETURN || k == VK_DOWN)) { press(focused); return true; }
    if (isAdjustable(focused)) {
        if (step) setValue(focused, valueOf(focused) + step * (shift ? 0.01f : 0.05f));
        else if (k == VK_HOME) setValue(focused, 0);
        else if (k == VK_END) setValue(focused, 1);
        else if (k == VK_RETURN && isDial(focused)) press(focused);
        else return false;
        focusedByKey = true;
        wake();
        return true;
    }
    if (k == VK_RETURN && focused == Speaker) { press(Speaker); return true; }
    return false;
}

/// Once the pointer is stuck at the edge of the screen it stops moving, but the hand may not have. This lets a dial be turned all the way.
void LullWindow::rawMove(HRAWINPUT input) {
    RAWINPUT raw;
    UINT size = sizeof raw;
    if (!turn || GetRawInputData(input, RID_INPUT, &raw, &size, sizeof(RAWINPUTHEADER)) == UINT(-1) || raw.header.dwType != RIM_TYPEMOUSE
        || (raw.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE)) return;
    POINT p;
    GetCursorPos(&p);
    const long dx = raw.data.mouse.lLastX, dy = raw.data.mouse.lLastY;
    const auto isEnd = [&](long x, long y) { return !MonitorFromPoint({p.x + x, p.y + y}, MONITOR_DEFAULTTONULL); };
    const float x = dx && isEnd(dx > 0 ? 2 : -2, 0) ? dx / scale : 0, y = dy && isEnd(0, dy > 0 ? 2 : -2) ? -dy / scale : 0;
    if (x == 0 && y == 0) return;
    turn->push(x, y, GetKeyState(VK_SHIFT) < 0);
    if (!turn->isClick()) setValue(pressed, turn->level);
}

// MARK: Menus

HMENU LullWindow::mixesMenu() {
    const HMENU m = CreatePopupMenu(), gone = CreatePopupMenu();
    const int playing = mixes.matching(mix);
    for (size_t i = 0; i < mixes.all.size() && i < 100; i++) {
        AppendMenuW(m, MF_STRING | (int(i) == playing ? MF_CHECKED : 0), FirstMix + i, mixes.all[i].name.c_str());
        AppendMenuW(gone, MF_STRING, FirstDelete + i, mixes.all[i].name.c_str());
    }
    if (!mixes.all.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, SaveMix, L"Save current mix\u2026");
    AppendMenuW(m, MF_POPUP | (mixes.all.empty() ? MF_GRAYED : 0), UINT_PTR(gone), L"Delete mix");
    return m;
}

HMENU LullWindow::timerMenu() {
    const HMENU m = CreatePopupMenu();
    if (timer.isRunning()) {
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, (L"Stops in " + timer.label()).c_str());
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING | (timer.isRunning() ? 0 : MF_CHECKED), TimerOff, L"Off");
    int i = 0;
    for (int minutes : SleepTimer::choices) {
        const std::wstring name = minutes == 60 ? L"1 hour" : minutes == 120 ? L"2 hours" : std::to_wstring(minutes) + L" minutes";
        AppendMenuW(m, MF_STRING, FirstTimer + i++, name.c_str());
    }
    return m;
}

HMENU LullWindow::fullMenu(bool fromCorner) {
    const HMENU m = CreatePopupMenu(), weather = CreatePopupMenu();
    if (fromCorner) {
        AppendMenuW(m, MF_STRING, OpenCommand, L"Open Lull");
        SetMenuDefaultItem(m, OpenCommand, FALSE);
        AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    }
    AppendMenuW(m, MF_STRING, MuteCommand, mix.playing ? L"Mute\tSpace" : L"Unmute\tSpace");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    for (int w = 0; w < kWeathers; w++) AppendMenuW(weather, MF_STRING | (mix.weather == w ? MF_CHECKED : 0), FirstWeather + w, kWeatherNames[w]);
    AppendMenuW(m, MF_POPUP, UINT_PTR(mixesMenu()), L"Mixes");
    AppendMenuW(m, MF_POPUP, UINT_PTR(weather), L"Weather");
    AppendMenuW(m, MF_POPUP, UINT_PTR(timerMenu()), timer.isRunning() ? (L"Sleep timer (" + timer.label() + L")").c_str() : L"Sleep timer");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (mix.keepsPlaying ? MF_CHECKED : 0), KeepCommand, L"Keep playing when closed");
    AppendMenuW(m, MF_STRING | (opensAtSignIn() ? MF_CHECKED : 0), SignInCommand, L"Start with Windows");
    AppendMenuW(m, MF_STRING | (mix.simple ? MF_CHECKED : 0), SimpleCommand, L"Simple weather drawing");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, QuitCommand, L"Quit Lull");
    return m;
}

void LullWindow::command(int id) {
    if (id == MuteCommand) press(Speaker);
    else if (id == SimpleCommand) { mix.simple = !mix.simple; apply(); }
    else if (id == QuitCommand) leave();
    else if (id == OpenCommand) showWindow();
    else if (id == KeepCommand) { mix.keepsPlaying = !mix.keepsPlaying; mix.changed(); }
    else if (id == SignInCommand) setOpensAtSignIn(!opensAtSignIn());
    else if (id == SaveMix) saveMix();
    else if (id == TimerOff) stopTimer();
    else if (id >= FirstWeather && id < FirstWeather + kWeathers) press(Choice + id - FirstWeather);
    else if (id >= FirstTimer && id < FirstTimer + int(std::size(SleepTimer::choices))) startTimer(SleepTimer::choices[id - FirstTimer]);
    else if (id >= FirstDelete && id < FirstDelete + int(mixes.all.size())) mixes.remove(mixes.all[size_t(id - FirstDelete)].name);
    else if (id >= FirstMix && id < FirstMix + int(mixes.all.size())) mixes.use(size_t(id - FirstMix), mix);
}

void LullWindow::saveMix() {
    std::wstring suggestion = L"My mix";
    for (int n = 2; mixes.find(suggestion) >= 0; n++) suggestion = L"My mix " + std::to_wstring(n);
    const std::wstring name = askForName(window, suggestion);
    if (!name.empty()) mixes.save(name, mix);
}

/// Mixes and the moon open their menus straight under themselves.
void LullWindow::openMenuButton(int p) {
    // The click that closes a menu shouldn't open it again.
    if (menuJustClosed == p && now() - menuClosedAt < 0.25) return;
    menuOpen = p;
    hovered = Nothing;
    paint();
    const RectF r = placeOf(p);
    POINT at{long(r.X * scale), long(r.GetBottom() * scale + 2)};
    ClientToScreen(window, &at);
    const HMENU m = p == MixesButton ? mixesMenu() : timerMenu();
    const int chosen = TrackPopupMenu(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN, at.x, at.y, 0, window, nullptr);
    DestroyMenu(m);
    menuOpen = Nothing;
    menuJustClosed = p;
    menuClosedAt = now();
    wake();
    if (chosen) command(chosen);
}

void LullWindow::menu(POINT at, bool fromCorner) {
    const HMENU m = fullMenu(fromCorner);
    SetForegroundWindow(window);                       // or a menu from the corner would never go away
    const int chosen = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | (fromCorner ? TPM_BOTTOMALIGN : 0), at.x, at.y, 0, window, nullptr);
    PostMessageW(window, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (chosen) command(chosen);
}

// MARK: The corner of the taskbar

void LullWindow::cornerIcon(DWORD how) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof n;
    n.hWnd = window;
    n.uID = 1;
    if (how == NIM_ADD || how == NIM_MODIFY) {
        n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
        n.uCallbackMessage = kCorner;
        n.hIcon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        wcsncpy_s(n.szTip, std::size(n.szTip), cornerTip.c_str(), _TRUNCATE);
    }
    if (how == NIM_ADD) {
        hasCornerIcon = Shell_NotifyIconW(NIM_ADD, &n);
        n.uVersion = NOTIFYICON_VERSION_4;
        if (hasCornerIcon) Shell_NotifyIconW(NIM_SETVERSION, &n);
        return;
    }
    if (!hasCornerIcon) return;
    Shell_NotifyIconW(how, &n);
    if (how == NIM_DELETE) hasCornerIcon = false;
}

void LullWindow::updateCornerTip() {
    std::wstring tip = !mix.isSounding() ? L"Lull, quiet" : L"Lull, playing";
    if (timer.isRunning()) tip += L", stops in " + timer.label();
    if (tip == cornerTip) return;
    cornerTip = tip;
    cornerIcon(NIM_MODIFY);
}

void LullWindow::showWindow() {
    if (isLeaving) return;
    if (!IsWindowVisible(window)) ShowWindow(window, SW_SHOWNORMAL);
    else if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    wake();
}

/// Out of sight and off the taskbar, still playing. The icon in the corner brings it back.
void LullWindow::hideWindow() {
    RECT r;
    if (!IsIconic(window) && GetWindowRect(window, &r)) { mix.x = r.left; mix.y = r.top; }
    ShowWindow(window, SW_HIDE);
    if (!mix.toldAboutCorner && hasCornerIcon) {
        NOTIFYICONDATAW n{};
        n.cbSize = sizeof n;
        n.hWnd = window;
        n.uID = 1;
        n.uFlags = NIF_INFO;
        n.dwInfoFlags = NIIF_USER | NIIF_NOSOUND;
        wcsncpy_s(n.szInfoTitle, std::size(n.szInfoTitle), L"Lull is still playing", _TRUNCATE);
        wcsncpy_s(n.szInfo, std::size(n.szInfo), L"Click its icon by the clock to bring it back (it may be under the ^ arrow). Right-click the icon to quit.", _TRUNCATE);
        Shell_NotifyIconW(NIM_MODIFY, &n);
        mix.toldAboutCorner = true;
    }
    mix.save();
}

// MARK: Screen readers

AccessPart LullWindow::part(int p) {
    AccessPart a;
    const bool hidden = isSlider(p) && mix.weather == Clear;
    if (p == Speaker) { a.name = mix.playing ? L"Mute" : L"Unmute"; a.role = ROLE_SYSTEM_PUSHBUTTON; a.action = L"Press"; }
    else if (isChoice(p)) { a.name = std::wstring(L"Weather: ") + kWeatherNames[p - Choice]; a.role = ROLE_SYSTEM_RADIOBUTTON; a.action = L"Choose"; if (mix.weather == p - Choice) a.state |= STATE_SYSTEM_CHECKED; }
    else if (isMenuButton(p)) {
        a.name = p == MixesButton ? L"Mixes" : L"Sleep timer";
        a.role = ROLE_SYSTEM_BUTTONMENU;
        a.action = L"Open";
        if (p == TimerButton) a.value = timer.isRunning() ? L"Stops in " + timer.label() : L"Off";
        a.state |= STATE_SYSTEM_HASPOPUP;
    } else if (isAdjustable(p)) {
        a.name = isDial(p) ? kSoundNames[p - FirstDial] : p == Amount ? L"Amount of weather" : p == Volume ? L"Volume" : L"Visibility of weather";
        a.role = ROLE_SYSTEM_SLIDER;
        a.value = std::to_wstring(std::lround(valueOf(p) * 100)) + L"%";
        if (isDial(p)) a.action = L"Switch on or off";
    } else { a.name = p == Minimise ? L"Minimise" : L"Close"; a.role = ROLE_SYSTEM_PUSHBUTTON; a.action = L"Press"; }
    if (hidden) a.state |= STATE_SYSTEM_INVISIBLE;
    else if (!isWindowButton(p)) a.state |= STATE_SYSTEM_FOCUSABLE;
    if (focused && focusedPart() == p) a.state |= STATE_SYSTEM_FOCUSED;
    const RectF r = placeOf(p);
    POINT o{0, 0};
    ClientToScreen(window, &o);
    a.place = {o.x + long(r.X * scale), o.y + long(r.Y * scale), o.x + long(r.GetRight() * scale), o.y + long(r.GetBottom() * scale)};
    return a;
}

// MARK: Window

void LullWindow::placeTips() {
    static const wchar_t *const dialTip = L"Drag, turn or scroll to set the level. Click to switch on or off.";
    const int parts[] = {Speaker, Volume, MixesButton, TimerButton, Amount, Visibility, FirstDial, FirstDial + 1, FirstDial + 2, FirstDial + 3, FirstDial + 4, FirstDial + 5, FirstDial + 6, FirstDial + 7};
    for (int p : parts) {
        const RectF r = placeOf(p);
        TTTOOLINFOW t{};
        t.cbSize = sizeof t;
        t.uFlags = TTF_SUBCLASS;
        t.hwnd = window;
        t.uId = UINT_PTR(p);
        t.lpszText = isDial(p) ? const_cast<wchar_t *>(dialTip) : LPSTR_TEXTCALLBACKW;
        t.rect = {long(r.X * scale), long(r.Y * scale), long(r.GetRight() * scale), long(r.GetBottom() * scale)};
        SendMessageW(tips, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&t));
        SendMessageW(tips, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&t));
    }
}

void LullWindow::resize() {
    const int w = int(std::lround(kWidth * scale)), h = int(std::lround(kHeight * scale));
    if (dc) { SelectObject(dc, oldBitmap); DeleteObject(bitmap); DeleteDC(dc); }
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    dc = CreateCompatibleDC(nullptr);
    bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void **>(&pixels), nullptr, 0);
    oldBitmap = SelectObject(dc, bitmap);
    width = w; height = h;

    // The five words share the row, with equal gaps whatever the font.
    Bitmap scrap(1, 1, PixelFormat32bppPARGB);
    Graphics g(&scrap);
    Font font(family.get(), 13.5f, FontStyleRegular, UnitPixel);
    float widths[kWeathers], sum = 0;
    for (int i = 0; i < kWeathers; i++) {
        RectF box;
        g.MeasureString(kWeatherNames[i], -1, &font, PointF(0, 0), StringFormat::GenericTypographic(), &box);
        widths[i] = std::ceil(box.Width);
        sum += widths[i] + 22;
    }
    float x = 22;
    for (int i = 0; i < kWeathers; i++) { slots[i] = {std::round(x), 54, widths[i] + 22, 28}; x += widths[i] + 22 + (316 - sum) / (kWeathers - 1); }
    lamp = lampFrom = slots[mix.weather];
    if (tips) placeTips();
}

void LullWindow::create(HINSTANCE instance) {
    for (const wchar_t *name : {L"Segoe UI Semibold", L"Segoe UI"}) {
        family = std::make_unique<FontFamily>(name);
        if (family->IsAvailable()) break;
        family.reset();
    }
    if (!family) family.reset(FontFamily::GenericSansSerif()->Clone());

    WNDCLASSEXW c{};
    c.cbSize = sizeof c;
    c.lpfnWndProc = proc;
    c.hInstance = instance;
    c.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    c.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.lpszClassName = kClass;
    RegisterClassExW(&c);

    const bool known = mix.x != INT_MIN;
    const POINT origin{known ? mix.x : 0, known ? mix.y : 0};
    MONITORINFO screen{};
    screen.cbSize = sizeof screen;
    GetMonitorInfoW(MonitorFromPoint({origin.x + 40, origin.y + 40}, known ? MONITOR_DEFAULTTONEAREST : MONITOR_DEFAULTTOPRIMARY), &screen);
    const RECT area = screen.rcWork;
    window = CreateWindowExW(0, kClass, L"Lull", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, known ? origin.x : area.left, known ? origin.y : area.top, 360, 522,
                             nullptr, nullptr, instance, this);
    scale = GetDpiForWindow(window) / 96.0f;
    const long w = std::lround(kWidth * scale), h = std::lround(kHeight * scale);
    long x = known ? origin.x : (area.left + area.right - w) / 2, y = known ? origin.y : (area.top + area.bottom - h) / 2;
    x = std::max(area.left, std::min(x, area.right - w));
    y = std::max(area.top, std::min(y, area.bottom - h));
    // The sky goes right to the top, but the shadow and the round corners of an ordinary window stay.
    const MARGINS sliver{0, 0, 1, 0};
    DwmExtendFrameIntoClientArea(window, &sliver);
    const DWORD round = 2;
    DwmSetWindowAttribute(window, 33 /* corner preference, Windows 11 */, &round, sizeof round);
    SetWindowPos(window, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    resize();

    tips = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                           window, nullptr, instance, nullptr);
    placeTips();
}

LRESULT CALLBACK LullWindow::proc(HWND w, UINT message, WPARAM a, LPARAM b) {
    auto *self = reinterpret_cast<LullWindow *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<LullWindow *>(reinterpret_cast<CREATESTRUCTW *>(b)->lpCreateParams);
        self->window = w;
        SetWindowLongPtrW(w, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handle(message, a, b) : DefWindowProcW(w, message, a, b);
}

LRESULT LullWindow::handle(UINT message, WPARAM a, LPARAM b) {
    const PointF at(GET_X_LPARAM(b) / scale, GET_Y_LPARAM(b) / scale);
    if (message == kTaskbarBack && kTaskbarBack) { hasCornerIcon = false; cornerIcon(NIM_ADD); return 0; }   // Explorer started again
    switch (message) {
        case WM_NCCALCSIZE: if (a) return 0; break;                    // the whole window is ours to draw on
        case WM_NCACTIVATE: return DefWindowProcW(window, message, a, -1);
        case WM_NCHITTEST: return partUnder(fromScreen({GET_X_LPARAM(b), GET_Y_LPARAM(b)})) ? HTCLIENT : HTCAPTION;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT p;
            const HDC to = BeginPaint(window, &p);
            if (dc) BitBlt(to, 0, 0, width, height, dc, 0, 0, SRCCOPY);
            EndPaint(window, &p);
            return 0;
        }
        case WM_PRINTCLIENT: if (dc) BitBlt(reinterpret_cast<HDC>(a), 0, 0, width, height, dc, 0, 0, SRCCOPY); return 0;
        case WM_TIMER:
            if (a == FrameTimer && !isLeaving) tick();
            if (a == SaveTimer) { KillTimer(window, SaveTimer); mix.save(); }
            if (a == LeaveTimer) DestroyWindow(window);
            if (a == SleepTimerTick) timerTick();
            return 0;
        case WM_SIZE: if (a != SIZE_MINIMIZED) wake(); return 0;
        case WM_EXITSIZEMOVE: {
            RECT r;
            GetWindowRect(window, &r);
            mix.x = r.left; mix.y = r.top;
            SetTimer(window, SaveTimer, 500, nullptr);
            return 0;
        }
        case WM_DPICHANGED: {
            const RECT *r = reinterpret_cast<const RECT *>(b);
            scale = LOWORD(a) / 96.0f;
            SetWindowPos(window, nullptr, r->left, r->top, std::lround(kWidth * scale), std::lround(kHeight * scale), SWP_NOZORDER | SWP_NOACTIVATE);
            resize();
            paint();
            wake();
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!isTracking) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, window, 0}; isTracking = TrackMouseEvent(&t); }
            const int over = partUnder(at);
            if (over != hovered) { hovered = over; wake(); }
            if (turn) {
                const PointF p = fromDial(pressed, at);
                turn->move(p.X, p.Y, (a & MK_SHIFT) != 0);
                if (!turn->isClick()) setValue(pressed, turn->level);
            } else if (isSlider(pressed) || pressed == Volume) followSlider(at);
            return 0;
        }
        case WM_MOUSELEAVE: isTracking = false; if (hovered) { hovered = Nothing; wake(); } return 0;
        case WM_LBUTTONDOWN: {
            pressed = partUnder(at);
            if (!pressed) return 0;
            if (isMenuButton(pressed)) { const int p = pressed; pressed = Nothing; focusOn(p, false); press(p); return 0; }
            SetCapture(window);
            if (!isWindowButton(pressed)) focusOn(pressed, false);
            if (isChoice(pressed)) press(pressed);
            else if (isSlider(pressed) || pressed == Volume) followSlider(at);
            else if (isDial(pressed)) {
                const PointF p = fromDial(pressed, at);
                turn = std::make_unique<Turn>(p.X, p.Y, valueOf(pressed));
                const RAWINPUTDEVICE mouse{1, 2, 0, window};
                RegisterRawInputDevices(&mouse, 1, sizeof mouse);
            }
            wake();
            return 0;
        }
        case WM_LBUTTONUP: {
            const int was = pressed;
            const bool click = turn ? turn->isClick() : (was == Speaker || isWindowButton(was)) && partUnder(at) == was;
            ReleaseCapture();                          // clears `pressed` and `turn`
            if (click) press(was);
            return 0;
        }
        case WM_CAPTURECHANGED:
            if (turn) { const RAWINPUTDEVICE mouse{1, 2, RIDEV_REMOVE, nullptr}; RegisterRawInputDevices(&mouse, 1, sizeof mouse); }
            turn.reset();
            pressed = Nothing;
            wake();
            return 0;
        case WM_INPUT: rawMove(reinterpret_cast<HRAWINPUT>(b)); break;
        case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: {
            const int p = partUnder(fromScreen({GET_X_LPARAM(b), GET_Y_LPARAM(b)}));
            if (isAdjustable(p)) setValue(p, valueOf(p) + GET_WHEEL_DELTA_WPARAM(a) / float(WHEEL_DELTA) * 0.04f);
            return 0;
        }
        case WM_SETCURSOR:
            if (LOWORD(b) == HTCLIENT) {
                POINT p;
                GetCursorPos(&p);
                const int over = pressed ? pressed : partUnder(fromScreen(p));
                SetCursor(LoadCursorW(nullptr, isDial(over) ? IDC_SIZENS : isChoice(over) || over == Speaker || isMenuButton(over) ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_KEYDOWN: if (key(a)) return 0; break;
        case WM_NCRBUTTONUP: menu({GET_X_LPARAM(b), GET_Y_LPARAM(b)}); return 0;
        case WM_RBUTTONUP: { POINT p{GET_X_LPARAM(b), GET_Y_LPARAM(b)}; ClientToScreen(window, &p); menu(p); return 0; }
        case WM_KILLFOCUS: if (GetCapture() == window) ReleaseCapture(); break;

        case WM_NOTIFY: {
            auto *n = reinterpret_cast<NMTTDISPINFOW *>(b);
            if (n->hdr.code == TTN_GETDISPINFOW) {
                const int p = int(n->hdr.idFrom);
                n->lpszText = const_cast<wchar_t *>(p == Speaker ? (mix.playing ? L"Mute (Space)" : L"Unmute (Space)") : p == Volume ? L"Lull's volume"
                                                    : p == MixesButton ? L"Mixes" : p == TimerButton ? L"Sleep timer" : mix.weather == Clear ? L""
                                                    : p == Amount ? L"How much weather there is" : L"How see-through the weather is");
            }
            return 0;
        }
        case WM_GETOBJECT:
            if (DWORD(b) == DWORD(OBJID_CLIENT)) return LresultFromObject(__uuidof(IAccessible), a, accessFor(window, this));
            break;
        case kComeForward: showWindow(); return 0;
        case kCorner:
            switch (LOWORD(b)) {
                case NIN_SELECT: case NIN_KEYSELECT: case WM_LBUTTONDBLCLK: showWindow(); break;
                case WM_CONTEXTMENU: menu({GET_X_LPARAM(a), GET_Y_LPARAM(a)}, true); break;
            }
            return 0;

        // Closing keeps the sound going, from the corner of the taskbar. Quit is in the menus.
        case WM_CLOSE: if (mix.keepsPlaying && hasCornerIcon) hideWindow(); else leave(); return 0;
        case WM_ENDSESSION: if (a) mix.save(); return 0;
        case WM_DESTROY: cornerIcon(NIM_DELETE); accessGone(); PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(window, message, a, b);
}

/// Quitting takes the weather down with it, so it can never be left on the screen with nothing to turn it off.
void LullWindow::leave() {
    if (isLeaving) return;
    isLeaving = true;
    KillTimer(window, SleepTimerTick);
    cornerIcon(NIM_DELETE);
    RECT r;
    if (!IsIconic(window) && GetWindowRect(window, &r)) { mix.x = r.left; mix.y = r.top; }
    mix.save();
    ShowWindow(window, SW_HIDE);
    overlay.reset();
    if (!mix.isSounding()) { DestroyWindow(window); return; }
    engine->fadeOut();                                 // rather than cut off
    SetTimer(window, LeaveTimer, 700, nullptr);
}

int LullWindow::run(HINSTANCE instance, bool background) {
    mix.load();
    mixes.load();
    if (opensAtSignIn()) setOpensAtSignIn(true);       // in case Lull has been moved since
    cornerTip = L"Lull";
    for (int i = 0; i < kSounds; i++) dials[i].lit = mix.playing;
    create(instance);
    engine = std::make_unique<SoundEngine>();
    overlay = std::make_unique<Overlay>(sky);
    sky.onLightning = [this](float after) { engine->strike(after); };
    mix.changed = [this] { apply(); };
    cornerIcon(NIM_ADD);
    apply();
    tick();
    if (!background || !hasCornerIcon) ShowWindow(window, SW_SHOWNORMAL);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    overlay.reset();                                   // before the sound, which its lightning calls on
    engine.reset();
    return int(m.wParam);
}

int runWindow(HINSTANCE instance, bool background) {
    // Opening Lull twice brings the first one forward.
    const HANDLE only = CreateMutexW(nullptr, FALSE, L"Local\\app.lull.ambient");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (const HWND first = FindWindowW(kClass, nullptr)) {
            DWORD process = 0;
            GetWindowThreadProcessId(first, &process);
            AllowSetForegroundWindow(process);
            PostMessageW(first, kComeForward, 0, 0);
        }
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const INITCOMMONCONTROLSEX controls{sizeof controls, ICC_BAR_CLASSES};
    InitCommonControlsEx(&controls);
    ULONG_PTR token = 0;
    GdiplusStartupInput input;
    GdiplusStartup(&token, &input, nullptr);
    int result;
    { LullWindow w; result = w.run(instance, background); }
    GdiplusShutdown(token);
    CloseHandle(only);
    return result;
}
