// Светящаяся сфера по центру экрана: прозрачное окно поверх всех.
// Саму сферу считает orb.cpp (аддитивное свечение), здесь окно, подпись и подсветка по краям.
#include "overlay.h"
#include "orb.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>
#include <objidl.h>
using std::max;
using std::min;
#include <gdiplus.h>
#include <mmsystem.h>

using namespace Gdiplus;

namespace {
constexpr int W = ORB_W, H = ORB_H;
constexpr UINT MSG_SHOW = WM_APP + 1, MSG_HIDE = WM_APP + 2;
constexpr UINT_PTR ANIM = 1, CLOSE = 2;

struct Update { State state; std::wstring caption; int hideAfter; };

HWND window;
HDC surfaceDC;
HBITMAP surface;
void* surfaceBits;
State state = State::Loading;
std::wstring caption;
std::atomic<float> level{0};
float smooth = 0, t = 0, captionFade = 0;
unsigned raise = 0, glowTick = 0;
ULONGLONG lastTick = 0;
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
    static const int rgb[][3] = {{255, 170, 40}, {255, 188, 56}, {255, 140, 30},
                                 {255, 214, 110}, {255, 84, 112}, {255, 190, 70}};
    const int* c = rgb[(int)state];
    return Color((BYTE)alpha, (BYTE)(c[0] * shade), (BYTE)(c[1] * shade), (BYTE)(c[2] * shade));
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
    float strength = (state == State::Listen || state == State::Speak) ? 0.25f + 0.55f * smoothLevel
                   : (state == State::Think || state == State::Loading) ? 0.4f + 0.15f * std::sin(t * 3)
                                                                         : 0.6f;
    int alpha = std::clamp((int)(255 * strength * glowFade), 0, 255);
    BLENDFUNCTION blend{AC_SRC_OVER, 0, (BYTE)alpha, AC_SRC_ALPHA};
    POINT pos{glowX, glowY}, src{0, 0};
    SIZE size{glowW, glowH};
    UpdateLayeredWindow(glowWin, nullptr, &pos, &size, glowDC, &src, 0, &blend, ULW_ALPHA);
    if (!IsWindowVisible(glowWin)) ShowWindow(glowWin, SW_SHOWNOACTIVATE);
}

void roundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
}

void paint() {
    orbRender((uint32_t*)surfaceBits);
    if (!caption.empty()) {
        Bitmap canvas(W, H, W * 4, PixelFormat32bppPARGB, (BYTE*)surfaceBits);
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        Font font(L"Segoe UI", 15, FontStyleRegular, UnitPixel);
        StringFormat format;
        format.SetAlignment(StringAlignmentCenter);
        format.SetTrimming(StringTrimmingEllipsisWord);
        RectF area(60, 318, W - 120, 70), used;
        g.MeasureString(caption.c_str(), -1, &font, area, &format, &used);
        const float f = captionFade, px = 16, py = 8;
        const float x = used.X - px, y = used.Y - py, w = used.Width + 2 * px, h = used.Height + 2 * py;
        for (int i = 8; i >= 1; --i) {  // мягкое золотое свечение вокруг подписи
            GraphicsPath path;
            roundRect(path, x - i, y - i, w + 2.0f * i, h + 2.0f * i, 14.0f + i);
            Pen glow(colorOf((int)((30 - i * 3) * f)), 2.0f);
            g.DrawPath(&glow, &path);
        }
        GraphicsPath pill;
        roundRect(pill, x, y, w, h, 14);
        SolidBrush back(Color((BYTE)(215 * f), 14, 12, 10));
        g.FillPath(&back, &pill);
        Pen border(colorOf((int)(170 * f)), 1.2f);
        g.DrawPath(&border, &pill);
        SolidBrush text(Color((BYTE)(255 * f), 255, 243, 222));
        g.DrawString(caption.c_str(), -1, &font, area, &format, &text);
    }
    // Центр того монитора, где находится курсор.
    HDC screen = GetDC(nullptr);
    POINT cursor;
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    POINT pos{(mi.rcMonitor.left + mi.rcMonitor.right - W) / 2,
              (mi.rcMonitor.top + mi.rcMonitor.bottom - H) / 2};
    POINT src{0, 0};
    SIZE size{W, H};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(window, screen, &pos, &size, surfaceDC, &src, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screen);
}

LRESULT CALLBACK proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == MSG_SHOW) {
        Update* u = reinterpret_cast<Update*>(lp);
        const bool wasActive = active;
        const bool newCaption = caption != u->caption;
        state = u->state;
        caption = u->caption;
        if (newCaption) captionFade = 0;
        KillTimer(hwnd, CLOSE);
        if (u->hideAfter) SetTimer(hwnd, CLOSE, u->hideAfter, nullptr);
        delete u;
        if (!wasActive) {  // новая сессия: новая случайная форма
            orbReset((unsigned)GetTickCount64());
            smooth = 0;
            lastTick = GetTickCount64();
        }
        active = true;
        glowShow(!wasActive);
        SetTimer(hwnd, ANIM, 16, nullptr);
        orbUpdate(0.016f, (OrbMode)(int)state, smooth);
        paint();
        // Поверх всех окон, не забирая фокус у программы, в которой вы работаете.
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return 0;
    }
    if (msg == WM_TIMER && wp == ANIM) {
        ULONGLONG now = GetTickCount64();
        float dt = std::min(0.05f, (now - lastTick) / 1000.0f);
        lastTick = now;
        t += dt;
        glowFade += (glowTarget - glowFade) * std::min(1.0f, dt * 8);
        if (active) {
            if (++raise % 30 == 0)  // другие окна поверх всех могли перекрыть нас
                SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            smooth += (level.load() - smooth) * std::min(1.0f, dt * 15);
            captionFade = std::min(1.0f, captionFade + dt * 5);
            orbUpdate(dt, (OrbMode)(int)state, smooth);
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
    timeBeginPeriod(1);  // таймер 16 мс вместо 15-31: анимация ровнее
    WNDCLASSW wc{};
    wc.lpfnWndProc = proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"JarvisOverlay";
    RegisterClassW(&wc);
    window = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"", WS_POPUP, 0, 0, W, H, nullptr, nullptr, instance, nullptr);

    HDC screen = GetDC(nullptr);
    surfaceDC = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
    surface = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &surfaceBits, nullptr, 0);
    SelectObject(surfaceDC, surface);
    ReleaseDC(nullptr, screen);

    WNDCLASSW gc{};
    gc.lpfnWndProc = DefWindowProcW;
    gc.hInstance = instance;
    gc.lpszClassName = L"JarvisGlow";
    RegisterClassW(&gc);
    glowWin = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        gc.lpszClassName, L"", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, instance, nullptr);
    orbReset((unsigned)GetTickCount64());
}

void overlayShow(State s, const std::wstring& text, int hideAfterMs) {
    Update* u = new Update{s, text, hideAfterMs};
    if (!PostMessageW(window, MSG_SHOW, 0, reinterpret_cast<LPARAM>(u))) delete u;
}

void overlayLevel(float value) { level = value; }

void overlayHide() { PostMessageW(window, MSG_HIDE, 0, 0); }
