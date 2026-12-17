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
constexpr UINT MSG_SHOW = WM_APP + 1;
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

        const float cx = W / 2.0f, cy = 130;
        float pulse = state == State::Listen ? smooth : 0.12f + 0.08f * std::sin(t * 4);
        float r = 44 + 22 * pulse;
        circle(g, cx, cy, r * 2.2f, colorOf(210), colorOf(0), PointF(cx, cy));
        circle(g, cx, cy, r, Color(255, 255, 255, 255), colorOf(255, 0.55f),
               PointF(cx - r * 0.3f, cy - r * 0.3f));

        float speed = (state == State::Think || state == State::Loading) ? 260.0f : 60.0f;
        for (int i = 0; i < 2; ++i) {
            float k = i == 0 ? r * 1.28f : r * 1.52f;
            Pen pen(colorOf(200 - i * 90), 2.5f);
            pen.SetStartCap(LineCapRound);
            pen.SetEndCap(LineCapRound);
            float start = t * speed * (i == 0 ? 1.0f : -1.4f);
            g.DrawArc(&pen, cx - k, cy - k, k * 2, k * 2, start, 100.0f);
            g.DrawArc(&pen, cx - k, cy - k, k * 2, k * 2, start + 180, 70.0f);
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
    if (msg == WM_TIMER && wp == CLOSE) {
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
