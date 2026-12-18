// Светящаяся сфера по центру экрана: прозрачное окно поверх всех, рисуется GDI+.
#include "overlay.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <random>
#include <utility>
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
    static const int rgb[][3] = {{255, 170, 40}, {255, 188, 56}, {255, 150, 30},
                                 {255, 214, 110}, {255, 84, 112}};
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
struct Term { float fx, fy, fz, phase, speed, weight, wspeed, wphase; };
struct Mote { float a[3], s[3], ph[3], rs, rp, ramp; };  // собственное случайное блуждание одной частицы
struct Scene {
    std::vector<float> radius, jitter, spark;  // положение, фаза и яркость каждой точки
    std::vector<std::pair<int, int>> links;    // тонкие нити между соседними точками
    std::vector<Mote> motes;
    Rotor rot;
    Term terms[6];
} scene;

void reroll() {  // новая сессия: форма и движение случайны заново
    scene = Scene{};
    const int N = 720;
    std::vector<float> ux(N), uy(N), uz(N);
    for (int i = 0; i < N; ++i) {
        float y = 1 - 2 * (i + 0.5f) / N, ring = std::sqrt(1 - y * y), th = 2.39996323f * i;
        ux[i] = std::cos(th) * ring;
        uy[i] = y;
        uz[i] = std::sin(th) * ring;
        // почти все точки у поверхности, немного внутри: центр получается полым и тёмным
        scene.radius.push_back(rnd(0, 1) < 0.7f ? rnd(0.75f, 1.0f) : rnd(0.25f, 0.75f));
        scene.jitter.push_back(rnd(0, 6.28f));
        Mote m;
        for (int k = 0; k < 3; ++k) {
            m.a[k] = rnd(0.08f, 0.4f);
            m.s[k] = rnd(-2.2f, 2.2f);
            m.ph[k] = rnd(0, 6.28f);
        }
        m.rs = rnd(0.4f, 3.0f);
        m.rp = rnd(0, 6.28f);
        m.ramp = rnd(0.05f, 0.28f);
        scene.motes.push_back(m);
        scene.spark.push_back(rnd(0, 1) < 0.12f ? rnd(0.7f, 1.0f) : rnd(0.0f, 0.3f));  // редкие яркие искры
    }
    std::vector<std::pair<float, int>> nbr(N);
    for (int i = 0; i < N; ++i) {  // нити: от точки к одной-двум из ближайших соседей
        for (int j = 0; j < N; ++j)
            nbr[j] = {j == i ? -2.0f : -(ux[i] * ux[j] + uy[i] * uy[j] + uz[i] * uz[j]), j};
        std::partial_sort(nbr.begin(), nbr.begin() + 10, nbr.end());
        for (int k = 0; k < 2; ++k)
            if (rnd(0, 1) < 0.6f) scene.links.push_back({i, nbr[rndi(0, 9)].second});
    }
    scene.rot = randomRotor();
    float sum = 0;
    for (Term& k : scene.terms) {
        auto freq = [] { return (rndi(0, 1) ? 1 : -1) * rnd(0.8f, 5.5f); };
        k = {freq(), freq(), freq(), rnd(0, 6.28f), rnd(-2.6f, 2.6f), rnd(0.3f, 0.6f), rnd(0.3f, 1.4f), rnd(0, 6.28f)};
        sum += k.weight;
    }
    for (Term& k : scene.terms) k.weight /= sum;  // форма не вылезает за окно
}

void advance(float dt) {
    step(scene.rot, dt, (state == State::Think || state == State::Loading) ? 3.0f : 1.5f);
}

// ---------- подсветка по краям экрана ----------
void glowRender() {  // рисуется один раз на смену цвета; пульс делается прозрачностью окна
    const int D = std::min(100, std::min(glowW, glowH) / 4);
    std::vector<float> table(D);
    for (int d = 0; d < D; ++d) {
        float x = 1 - d / (float)D;
        table[d] = 0.5f * x * x * x;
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
    float strength = state == State::Listen ? 0.25f + 0.55f * smoothLevel
                   : (state == State::Think || state == State::Loading) ? 0.4f + 0.15f * std::sin(t * 3)
                                                                         : 0.6f;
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

        // Одно аморфное облако: форма течёт, без колец, слоёв и других выделенных частей.
        const float cx = W / 2.0f, cy = 130;
        const bool busyState = state == State::Think || state == State::Loading;
        const float lvl = state == State::Listen ? smooth : 0.15f;
        const float baseR = 58 + 10 * lvl;
        const float flow = busyState ? 1.8f : 1.0f;
        const float amp = 0.5f + 0.2f * lvl + (busyState ? 0.08f : 0.0f);
        circle(g, cx, cy, baseR * 2.2f, colorOf(50 + (int)(60 * lvl)), colorOf(0), PointF(cx, cy));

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
        auto blob = [&](V p) {  // четыре случайные волны, которые сами меняют силу
            float n = 0;
            for (const Term& k : scene.terms) {
                float arg = k.fx * p.x + k.fy * p.y + k.fz * p.z + k.phase + t * flow * k.speed;
                n += k.weight * (0.6f + 0.4f * std::sin(t * k.wspeed + k.wphase)) * std::sin(arg);
            }
            return 1 + amp * n;
        };

        struct Pt { float x, y, z, r; };
        static std::vector<Pt> pts;
        const int N = (int)scene.radius.size();
        pts.resize(N);
        for (int i = 0; i < N; ++i) {
            float y = 1 - 2 * (i + 0.5f) / N, ring = std::sqrt(1 - y * y), th = 2.39996323f * i;
            const Mote& m = scene.motes[i];
            V p{std::cos(th) * ring + m.a[0] * std::sin(t * m.s[0] * flow + m.ph[0]),
                y + m.a[1] * std::sin(t * m.s[1] * flow + m.ph[1]),
                std::sin(th) * ring + m.a[2] * std::sin(t * m.s[2] * flow + m.ph[2])};
            float d = scene.radius[i] * blob(p) * (1 + m.ramp * std::sin(t * m.rs * flow + m.rp));
            V q = rotate(p, scene.rot.ry, scene.rot.rx);
            float ox = q.x * baseR * d, oy = q.y * baseR * d;
            const float rr = std::hypot(ox, oy), rmax = 118;  // мягко прижимаем к краю окна, без обрезки
            if (rr > 1e-3f) {
                float k = rmax * std::tanh(rr / rmax) / rr;
                ox *= k;
                oy *= k;
            }
            pts[i] = {cx + ox, cy + oy, std::clamp(q.z, -1.0f, 1.0f), scene.radius[i]};
        }
        // тёмная полость в центре: оболочка из золотых нитей и искр вокруг пустоты
        circle(g, cx, cy, baseR * 0.8f, Color(120, 8, 5, 0), Color(0, 8, 5, 0), PointF(cx, cy));
        for (int i = 0; i < N; i += 36) {  // мягкие пятна: общая масса вместо отдельных точек
            circle(g, pts[i].x, pts[i].y, 26, colorOf(22), colorOf(0), PointF(pts[i].x, pts[i].y));
        }
        Pen pen(colorOf(255), 0.8f);
        for (const auto& l : scene.links) {  // тонкие нити
            const Pt& a = pts[l.first];
            const Pt& b = pts[l.second];
            float f = (a.z + b.z) / 4 + 0.5f;
            float tw = 0.65f + 0.35f * std::sin(t * 2.1f + scene.jitter[l.first]);
            pen.SetColor(mix(14 + (int)(70 * f * tw), 0.35f));
            g.DrawLine(&pen, a.x, a.y, b.x, b.y);
        }
        SolidBrush dot(colorOf(255));
        for (int pass = 0; pass < 2; ++pass) {  // сначала дальняя сторона, потом ближняя
            for (int i = 0; i < N; ++i) {
                const Pt& pt = pts[i];
                if ((pt.z >= 0) != (pass == 1)) continue;
                float f = (pt.z + 1) / 2, sp = scene.spark[i];
                float tw = 0.7f + 0.3f * std::sin(t * 3 + scene.jitter[i]);
                float size = 0.8f + 1.6f * f + 2.4f * sp * tw;
                dot.SetColor(mix(40 + (int)(150 * f + 60 * sp * tw), std::min(1.0f, 0.5f * (1 - pt.r) + 0.4f * sp)));
                g.FillEllipse(&dot, pt.x - size / 2, pt.y - size / 2, size, size);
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
