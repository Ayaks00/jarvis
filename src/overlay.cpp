// Светящаяся сфера по центру экрана: прозрачное окно поверх всех, рисуется GDI+.
#include "overlay.h"
#include <algorithm>
#include <atomic>
#include <cmath>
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
unsigned raise = 0;

Color colorOf(int alpha, float shade = 1.0f) {
    static const int rgb[][3] = {{138, 147, 166}, {41, 211, 255}, {157, 107, 255},
                                 {62, 230, 138}, {255, 84, 112}};
    const int* c = rgb[(int)state];
    return Color((BYTE)alpha, (BYTE)(c[0] * shade), (BYTE)(c[1] * shade), (BYTE)(c[2] * shade));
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

        // Аморфное ядро из вложенных слоёв точек и вращающиеся геометрические слои.
        const float cx = W / 2.0f, cy = 130;
        const bool busyState = state == State::Think || state == State::Loading;
        const float lvl = state == State::Listen ? smooth : 0.15f;
        const float baseR = 62 + 12 * lvl;
        const float flow = busyState ? 1.8f : 1.0f;  // скорость течения формы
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
        // Расстояние до центра меняется от точки к точке и во времени: форма «течёт».
        auto blob = [&](V p, float phase) {
            float tt = t * flow + phase;
            float n = 0.50f * std::sin(2.1f * p.x + tt * 0.9f) * std::cos(1.7f * p.y - tt * 0.7f) +
                      0.35f * std::sin(3.0f * p.z + 2.0f * p.x - tt * 1.3f) +
                      0.25f * std::sin(4.0f * p.y + 3.0f * p.z + tt * 1.1f);
            return 1 + amp * n;
        };

        struct Shell { float radius; int count; float spin; float tilt; float size; };
        const Shell shells[] = {{1.00f, 230, 0.45f, 0.35f, 1.25f}, {0.78f, 190, -0.75f, -0.55f, 0.9f},
                                {0.56f, 120, 1.10f, 0.95f, 0.8f}, {0.34f, 60, -1.60f, 0.25f, 0.7f}};
        const float speedUp = busyState ? 2.2f : 1.0f;
        SolidBrush dot(colorOf(255));
        for (int pass = 0; pass < 2; ++pass) {  // сначала дальняя сторона, потом ближняя
            int layer = 0;
            for (const Shell& sh : shells) {
                ++layer;
                for (int i = 0; i < sh.count; ++i) {
                    float y = 1 - 2 * (i + 0.5f) / sh.count, ring = std::sqrt(1 - y * y), th = 2.39996323f * i;
                    V p{std::cos(th) * ring, y, std::sin(th) * ring};
                    float d = sh.radius * blob(p, layer * 1.7f);
                    V q = rotate(p, t * sh.spin * speedUp, sh.tilt);
                    if ((q.z >= 0) != (pass == 1)) continue;
                    float f = (q.z + 1) / 2, size = (1.1f + 2.4f * f) * sh.size;
                    dot.SetColor(mix(55 + (int)(180 * f), 0.35f * f * (layer / 4.0f)));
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
        const float ringR[3] = {baseR * 1.30f, baseR * 1.48f, baseR * 1.66f};
        const float ringTilt[3] = {1.25f, 0.55f, -0.80f}, ringSpin[3] = {0.5f, -0.35f, 0.25f};
        for (int r = 0; r < 3; ++r) {
            const int SEG = 72;
            V prev{};
            for (int j = 0; j <= SEG; ++j) {
                float a = 6.2831853f * j / SEG;
                V v = rotate(V{std::cos(a) * ringR[r], std::sin(a) * ringR[r], 0}, t * ringSpin[r] * speedUp,
                             ringTilt[r]);
                if (j > 0 && ((j - 1) % 24) < 16) edge(prev, v, ringR[r], 230);  // три дуги на кольцо
                prev = v;
            }
        }
        auto polygon = [&](int sides, float R, float ry, float rx, float rz) {
            V prev{};
            for (int j = 0; j <= sides; ++j) {
                float a = 6.2831853f * (j % sides) / sides + rz;
                V v = rotate(V{std::cos(a) * R, std::sin(a) * R, 0}, ry, rx);
                if (j > 0) edge(prev, v, R, 240);
                prev = v;
            }
        };
        polygon(3, baseR * 0.95f, t * 0.9f * speedUp, 0.6f, t * 0.4f);
        polygon(6, baseR * 1.12f, -t * 0.6f * speedUp, -0.9f, 0.0f);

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
        state = u->state;
        caption = u->caption;
        KillTimer(hwnd, CLOSE);
        if (u->hideAfter) SetTimer(hwnd, CLOSE, u->hideAfter, nullptr);
        delete u;
        SetTimer(hwnd, ANIM, 16, nullptr);
        paint();
        // Поверх всех окон, не забирая фокус у программы, в которой вы работаете.
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return 0;
    }
    if (msg == WM_TIMER && wp == ANIM) {
        t += 0.016f;
        if (++raise % 30 == 0)  // другие окна поверх всех могли перекрыть нас
            SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        smooth += (level.load() - smooth) * 0.25f;
        paint();
        return 0;
    }
    if (msg == MSG_HIDE || (msg == WM_TIMER && wp == CLOSE)) {
        KillTimer(hwnd, ANIM);
        KillTimer(hwnd, CLOSE);
        ShowWindow(hwnd, SW_HIDE);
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
}

void overlayShow(State s, const std::wstring& text, int hideAfterMs) {
    Update* u = new Update{s, text, hideAfterMs};
    if (!PostMessageW(window, MSG_SHOW, 0, reinterpret_cast<LPARAM>(u))) delete u;
}

void overlayLevel(float value) { level = value; }

void overlayHide() { PostMessageW(window, MSG_HIDE, 0, 0); }
