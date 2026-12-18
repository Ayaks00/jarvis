// Светящаяся сфера по центру экрана: прозрачное окно поверх всех, рисуется GDI+.
#include "overlay.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <random>
#include <vector>
#include <objidl.h>
using std::max;
using std::min;
#include <gdiplus.h>

using namespace Gdiplus;

namespace {
constexpr int W = 520, H = 340;
constexpr UINT MSG_SHOW = WM_APP + 1, MSG_HIDE = WM_APP + 2;
constexpr UINT_PTR ANIM = 1, CLOSE = 2;

struct Update { State state; std::wstring caption; int hideAfter; };

HWND window;
State state = State::Loading;
std::wstring caption;
std::atomic<float> level{0};
float smooth = 0, t = 0;
unsigned raise = 0, glowTick = 0;
bool active = false;  // сфера показана
HWND glowWin;         // подсветка по краям экрана
HDC glowDC;
HBITMAP glowBmp;
void* glowBits;
int glowW = 0, glowH = 0, glowX = 0, glowY = 0;
float glowFade = 0, glowTarget = 0;
bool glowReady = false;
State glowRendered = State::Loading;

Color colorOf(int alpha, float shade = 1.0f) {
    static const int rgb[][3] = {{138, 147, 166}, {41, 211, 255}, {157, 107, 255},
                                 {62, 230, 138}, {255, 84, 112}};
    const int* c = rgb[(int)state];
    return Color((BYTE)alpha, (BYTE)(c[0] * shade), (BYTE)(c[1] * shade), (BYTE)(c[2] * shade));
}

// ---------- случайная сцена ----------
std::mt19937 rng{std::random_device{}()};
float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
int rndi(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng); }

// Вращение с плавным дрейфом: скорость сама случайно меняется каждые 1-4 секунды.
struct Rotor { float ry = 0, rx = 0, vy = 0, vx = 0, ty = 0, tx = 0, roll = 0; };
void step(Rotor& r, float dt, float speed) {
    r.roll -= dt;
    if (r.roll <= 0) {
        r.ty = rnd(-speed, speed);
        r.tx = rnd(-speed * 0.6f, speed * 0.6f);
        r.roll = rnd(1.0f, 4.0f);
    }
    r.vy += (r.ty - r.vy) * dt * 0.9f;
    r.vx += (r.tx - r.vx) * dt * 0.9f;
    r.ry += r.vy * dt;
    r.rx += r.vx * dt;
}
Rotor randomRotor() {
    Rotor r;
    r.ry = rnd(0, 6.28f);
    r.rx = rnd(-1.4f, 1.4f);
    r.vy = rnd(-1.2f, 1.2f);
    r.vx = rnd(-0.6f, 0.6f);
    r.ty = r.vy;
    r.tx = r.vx;
    r.roll = rnd(0.2f, 2.0f);
    return r;
}
struct Shell { float radius; int count; float size; Rotor rot; };
struct Ring { float radius; int period, on; Rotor rot; };
struct Poly { int sides; float radius, z, spinZ; Rotor rot; };
struct Term { float fx, fy, fz, phase, speed, weight, wspeed, wphase; };
struct Scene {
    std::vector<Shell> shells;
    std::vector<Ring> rings;
    std::vector<Poly> polys;
    Term terms[4];
} scene;

void reroll() {  // новая сессия: всё случайно заново
    scene = Scene{};
    int layers = rndi(3, 6);
    float gap = rnd(0.13f, 0.22f);
    for (int i = 0; i < layers; ++i) {
        float radius = std::max(0.15f, 1.0f - i * gap * rnd(0.8f, 1.2f));
        scene.shells.push_back({radius, (int)(rnd(70, 240) * (0.35f + radius)),
                                rnd(0.7f, 1.3f) * (0.7f + 0.5f * radius), randomRotor()});
    }
    const int periods[] = {18, 24, 36, 48};
    for (int i = 0, n = rndi(2, 5); i < n; ++i) {
        int period = periods[rndi(0, 3)];
        scene.rings.push_back({rnd(1.25f, 1.65f), period, (int)(period * rnd(0.4f, 0.8f)), randomRotor()});
    }
    for (int i = 0, n = rndi(1, 3); i < n; ++i)
        scene.polys.push_back({rndi(3, 8), rnd(0.8f, 1.3f), rnd(0, 6.28f), rnd(-0.9f, 0.9f), randomRotor()});
    float sum = 0;
    for (Term& k : scene.terms) {
        auto freq = [] { return (rndi(0, 1) ? 1 : -1) * rnd(1.0f, 4.5f); };
        k = {freq(), freq(), freq(), rnd(0, 6.28f), rnd(-1.6f, 1.6f), rnd(0.3f, 0.6f), rnd(0.2f, 0.9f), rnd(0, 6.28f)};
        sum += k.weight;
    }
    for (Term& k : scene.terms) k.weight /= sum;  // форма не вылезает за окно
}

void advance(float dt) {
    const float speed = (state == State::Think || state == State::Loading) ? 3.2f : 1.5f;
    for (Shell& s : scene.shells) step(s.rot, dt, speed);
    for (Ring& r : scene.rings) step(r.rot, dt, speed * 0.7f);
    for (Poly& p : scene.polys) {
        step(p.rot, dt, speed);
        p.z += p.spinZ * dt;
    }
}

// ---------- подсветка по краям экрана ----------
void glowRender() {  // рисуется один раз на смену цвета; пульс делается прозрачностью окна
    const int D = std::min(160, std::min(glowW, glowH) / 4);
    std::vector<float> table(D);
    for (int d = 0; d < D; ++d) {
        float x = 1 - d / (float)D;
        table[d] = x * x * x;
    }
    Color c = colorOf(255);
    const float cr = c.GetR(), cg = c.GetG(), cb = c.GetB();
    uint32_t* px = (uint32_t*)glowBits;
    for (int y = 0; y < glowH; ++y) {
        uint32_t* row = px + (size_t)y * glowW;
        int dy = std::min(y, glowH - 1 - y);
        float ay = dy < D ? table[dy] : 0;
        std::fill(row, row + glowW, 0u);
        auto put = [&](int x) {
            int dx = std::min(x, glowW - 1 - x);
            float ax = dx < D ? table[dx] : 0;
            float a = 1 - (1 - ax) * (1 - ay);
            if (a <= 0.003f) return;
            row[x] = ((uint32_t)(a * 255) << 24) | ((uint32_t)(cr * a) << 16) | ((uint32_t)(cg * a) << 8) |
                     (uint32_t)(cb * a);
        };
        if (ay > 0) {
            for (int x = 0; x < glowW; ++x) put(x);
        } else {
            for (int x = 0; x < D; ++x) put(x);
            for (int x = glowW - D; x < glowW; ++x) put(x);
        }
    }
    glowRendered = state;
    glowReady = true;
}

void glowShow(bool relocate) {
    if (relocate || !glowBmp) {
        POINT cursor;
        GetCursorPos(&cursor);
        MONITORINFO mi{sizeof(mi)};
        GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
        int w = mi.rcMonitor.right - mi.rcMonitor.left, h = mi.rcMonitor.bottom - mi.rcMonitor.top;
        glowX = mi.rcMonitor.left;
        glowY = mi.rcMonitor.top;
        if (w != glowW || h != glowH || !glowBmp) {
            if (glowBmp) DeleteObject(glowBmp);
            if (!glowDC) glowDC = CreateCompatibleDC(nullptr);
            BITMAPINFO info{};
            info.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
            glowBmp = CreateDIBSection(glowDC, &info, DIB_RGB_COLORS, &glowBits, nullptr, 0);
            SelectObject(glowDC, glowBmp);
            glowW = w;
            glowH = h;
            glowReady = false;
        }
    }
    if (!glowBmp) return;
    if (!glowReady || glowRendered != state) glowRender();
    glowTarget = 1;
}

void glowPaint(float smoothLevel) {
    if (!glowBmp || !glowReady) return;
    float strength = state == State::Listen ? 0.35f + 0.65f * smoothLevel
                   : (state == State::Think || state == State::Loading) ? 0.6f + 0.25f * std::sin(t * 3)
                                                                         : 0.85f;
    int alpha = std::clamp((int)(255 * strength * glowFade), 0, 255);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, (BYTE)alpha, AC_SRC_ALPHA};
    POINT pos{glowX, glowY}, src{0, 0};
    SIZE size{glowW, glowH};
    UpdateLayeredWindow(glowWin, nullptr, &pos, &size, glowDC, &src, 0, &blend, ULW_ALPHA);
    if (!IsWindowVisible(glowWin)) ShowWindow(glowWin, SW_SHOWNOACTIVATE);
}

void circle(Graphics& g, float cx, float cy, float r, Color center, Color edge, PointF focus) {
    GraphicsPath path;
    path.AddEllipse(cx - r, cy - r, r * 2, r * 2);
    PathGradientBrush brush(&path);
    brush.SetCenterPoint(focus);
    brush.SetCenterColor(center);
    INT count = 1;
    brush.SetSurroundColors(&edge, &count);
    g.FillPath(&brush, &path);
}

void paint() {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bitmap);
    {
        Bitmap canvas(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);

        // Случайная сцена: слои, кольца и многоугольники каждый раз другие и всё время дрейфуют.
        const float cx = W / 2.0f, cy = 130;
        const bool busyState = state == State::Think || state == State::Loading;
        const float lvl = state == State::Listen ? smooth : 0.15f;
        const float baseR = 62 + 12 * lvl;
        const float flow = busyState ? 1.8f : 1.0f;
        const float amp = 0.22f + 0.30f * lvl + (busyState ? 0.08f : 0.0f);
        circle(g, cx, cy, baseR * 2.1f, colorOf(55 + (int)(70 * lvl)), colorOf(0), PointF(cx, cy));

        struct V { float x, y, z; };
        auto rotate = [](V v, float ry, float rx) {
            float x = v.x * std::cos(ry) + v.z * std::sin(ry);
            float z = -v.x * std::sin(ry) + v.z * std::cos(ry);
            float y = v.y * std::cos(rx) - z * std::sin(rx);
            z = v.y * std::sin(rx) + z * std::cos(rx);
            return V{x, y, z};
        };
        auto mix = [&](int alpha, float white) {  // цвет состояния, подмешанный к белому
            Color c = colorOf(255);
            auto m = [&](BYTE v) { return (BYTE)(v + (255 - v) * white); };
            return Color((BYTE)std::clamp(alpha, 0, 255), m(c.GetR()), m(c.GetG()), m(c.GetB()));
        };
        // Расстояние до центра задают четыре случайные волны, которые сами медленно меняют силу.
        auto blob = [&](V p) {
            float n = 0;
            for (const Term& k : scene.terms) {
                float arg = k.fx * p.x + k.fy * p.y + k.fz * p.z + k.phase + t * flow * k.speed;
                n += k.weight * (0.6f + 0.4f * std::sin(t * k.wspeed + k.wphase)) * std::sin(arg);
            }
            return 1 + amp * n;
        };

        SolidBrush dot(colorOf(255));
        const int layers = (int)scene.shells.size();
        for (int pass = 0; pass < 2; ++pass) {  // сначала дальняя сторона, потом ближняя
            for (int L = 0; L < layers; ++L) {
                const Shell& sh = scene.shells[L];
                for (int i = 0; i < sh.count; ++i) {
                    float y = 1 - 2 * (i + 0.5f) / sh.count, ring = std::sqrt(1 - y * y), th = 2.39996323f * i;
                    V p{std::cos(th) * ring, y, std::sin(th) * ring};
                    float d = sh.radius * blob(p);
                    V q = rotate(p, sh.rot.ry, sh.rot.rx);
                    if ((q.z >= 0) != (pass == 1)) continue;
                    float f = (q.z + 1) / 2, size = (1.1f + 2.4f * f) * sh.size;
                    dot.SetColor(mix(55 + (int)(180 * f), 0.35f * f * ((L + 1.0f) / layers)));
                    g.FillEllipse(&dot, cx + q.x * baseR * d - size / 2, cy + q.y * baseR * d - size / 2,
                                  size, size);
                }
            }
        }

        // Геометрические слои: тонкие кольца и многоугольники, дальняя часть бледнее.
        Pen pen(colorOf(120), 1.6f);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        auto edge = [&](V a, V b, float k, int alphaMax) {
            float f = ((a.z + b.z) / 2 / k + 1) / 2;
            pen.SetColor(mix(25 + (int)(alphaMax * f), 0.25f));
            g.DrawLine(&pen, cx + a.x, cy + a.y, cx + b.x, cy + b.y);
        };
        for (const Ring& rg : scene.rings) {
            const float R = baseR * rg.radius;
            const int SEG = 72;
            V prev{};
            for (int j = 0; j <= SEG; ++j) {
                float a = 6.2831853f * j / SEG;
                V v = rotate(V{std::cos(a) * R, std::sin(a) * R, 0}, rg.rot.ry, rg.rot.rx);
                if (j > 0 && ((j - 1) % rg.period) < rg.on) edge(prev, v, R, 230);
                prev = v;
            }
        }
        for (const Poly& pg : scene.polys) {
            const float R = baseR * pg.radius;
            V prev{};
            for (int j = 0; j <= pg.sides; ++j) {
                float a = 6.2831853f * (j % pg.sides) / pg.sides + pg.z;
                V v = rotate(V{std::cos(a) * R, std::sin(a) * R, 0}, pg.rot.ry, pg.rot.rx);
                if (j > 0) edge(prev, v, R, 240);
                prev = v;
            }
        }

        if (!caption.empty()) {
            Font font(L"Segoe UI", 15, FontStyleRegular, UnitPixel);
            StringFormat format;
            format.SetAlignment(StringAlignmentCenter);
            format.SetTrimming(StringTrimmingEllipsisWord);
            RectF area(30, 252, W - 60, 76), used;
            g.MeasureString(caption.c_str(), -1, &font, area, &format, &used);
            SolidBrush back(Color(225, 14, 17, 26)), white(Color(255, 255, 255, 255));
            g.FillRectangle(&back, used.X - 14, used.Y - 6, used.Width + 28, used.Height + 12);
            g.DrawString(caption.c_str(), -1, &font, area, &format, &white);
        }
    }
    // Центр того монитора, где находится курсор.
    POINT cursor;
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    POINT pos{(mi.rcMonitor.left + mi.rcMonitor.right - W) / 2,
              (mi.rcMonitor.top + mi.rcMonitor.bottom - H) / 2};
    POINT src{0, 0};
    SIZE size{W, H};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window, screen, &pos, &size, mem, &src, 0, &blend, ULW_ALPHA);
    SelectObject(mem, old);
    DeleteObject(bitmap);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == MSG_SHOW) {
        Update* u = reinterpret_cast<Update*>(lp);
        const bool wasActive = active;
        state = u->state;
        caption = u->caption;
        KillTimer(hwnd, CLOSE);
        if (u->hideAfter) SetTimer(hwnd, CLOSE, u->hideAfter, nullptr);
        delete u;
        if (!wasActive) reroll();  // новая сессия: новая случайная форма
        active = true;
        glowShow(!wasActive);
        SetTimer(hwnd, ANIM, 16, nullptr);
        paint();
        // Поверх всех окон, не забирая фокус у программы, в которой вы работаете.
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return 0;
    }
    if (msg == WM_TIMER && wp == ANIM) {
        t += 0.016f;
        advance(0.016f);
        glowFade += (glowTarget - glowFade) * 0.14f;
        if (active) {
            if (++raise % 30 == 0)  // другие окна поверх всех могли перекрыть нас
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            smooth += (level.load() - smooth) * 0.25f;
            paint();
        }
        if ((++glowTick & 1) == 0) glowPaint(smooth);
        if (!active && glowFade < 0.02f) {  // подсветка угасла
            KillTimer(hwnd, ANIM);
            ShowWindow(glowWin, SW_HIDE);
        }
        return 0;
    }
    if (msg == MSG_HIDE || (msg == WM_TIMER && wp == CLOSE)) {
        KillTimer(hwnd, CLOSE);
        ShowWindow(hwnd, SW_HIDE);
        active = false;
        glowTarget = 0;  // подсветка плавно гаснет, таймер анимации ещё работает
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
}  // namespace

void overlayCreate(HINSTANCE instance) {
    static ULONG_PTR token;
    GdiplusStartupInput input;
    GdiplusStartup(&token, &input, nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"JarvisOverlay";
    RegisterClassW(&wc);
    window = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, instance, nullptr);

    WNDCLASSW gc{};
    gc.lpfnWndProc = DefWindowProcW;
    gc.hInstance = instance;
    gc.lpszClassName = L"JarvisGlow";
    RegisterClassW(&gc);
    glowWin = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        gc.lpszClassName, L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    reroll();
}

void overlayShow(State s, const std::wstring& text, int hideAfterMs) {
    Update* u = new Update{s, text, hideAfterMs};
    if (!PostMessageW(window, MSG_SHOW, 0, reinterpret_cast<LPARAM>(u))) delete u;
}

void overlayLevel(float value) { level = value; }

void overlayHide() { PostMessageW(window, MSG_HIDE, 0, 0); }
