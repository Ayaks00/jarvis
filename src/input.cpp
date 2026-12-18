// Ручной ввод: панель со свечением (рисуется GDI+) и поверх неё окно с полем текста.
#include "input.h"
#include "common.h"
#include <objidl.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

using namespace Gdiplus;

namespace {
constexpr int PW = 720, PH = 120;  // панель целиком, вместе со свечением
constexpr int PILL_X = 30, PILL_Y = 30, PILL_W = 660, PILL_H = 60;
constexpr int ED_X = 104, ED_Y = 44, ED_W = 430, ED_H = 32;  // поле ввода, в координатах панели
const COLORREF BG = RGB(18, 22, 34);

HWND panel, host, edit;
WNDPROC editOriginal;
HBRUSH background;
HFONT font;
bool shown = false;
std::function<void(const std::wstring&)> callback;

void roundRect(GraphicsPath& p, float x, float y, float w, float h, float r) {
    p.AddArc(x, y, 2 * r, 2 * r, 180, 90);
    p.AddArc(x + w - 2 * r, y, 2 * r, 2 * r, 270, 90);
    p.AddArc(x + w - 2 * r, y + h - 2 * r, 2 * r, 2 * r, 0, 90);
    p.AddArc(x, y + h - 2 * r, 2 * r, 2 * r, 90, 90);
    p.CloseFigure();
}

void paintPanel(POINT pos) {
    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), PW, -PH, 1, 32, BI_RGB};
    void* bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(mem, bitmap);
    {
        Bitmap canvas(PW, PH, PW * 4, PixelFormat32bppPARGB, (BYTE*)bits);
        Graphics g(&canvas);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);

        for (int i = 14; i >= 1; --i) {  // мягкое свечение вокруг
            GraphicsPath path;
            roundRect(path, PILL_X - i, PILL_Y - i, PILL_W + 2.0f * i, PILL_H + 2.0f * i, PILL_H / 2.0f + i);
            Pen glow(Color((BYTE)(46 - i * 3), 41, 211, 255), 2.0f);
            g.DrawPath(&glow, &path);
        }
        GraphicsPath pill;
        roundRect(pill, PILL_X, PILL_Y, PILL_W, PILL_H, PILL_H / 2.0f);
        SolidBrush fill(Color(255, 18, 22, 34));
        g.FillPath(&fill, &pill);
        Pen border(Color(210, 41, 211, 255), 1.6f);
        g.DrawPath(&border, &pill);

        // Значок слева: маленькая светящаяся сфера.
        const float ix = PILL_X + 44.0f, iy = PILL_Y + PILL_H / 2.0f;
        const float radius[3] = {17, 12, 7};
        const int alpha[3] = {40, 90, 255};
        for (int i = 0; i < 3; ++i) {
            SolidBrush b(Color((BYTE)alpha[i], 41, 211, 255));
            g.FillEllipse(&b, ix - radius[i], iy - radius[i], radius[i] * 2, radius[i] * 2);
        }

        // Подсказки справа: клавиши Enter и Esc.
        Font labelFont(L"Segoe UI", 12, FontStyleRegular, UnitPixel);
        StringFormat center;
        center.SetAlignment(StringAlignmentCenter);
        center.SetLineAlignment(StringAlignmentCenter);
        auto key = [&](float x, float w, const wchar_t* label) {
            GraphicsPath p;
            roundRect(p, x, 48, w, 24, 7);
            SolidBrush keyFill(Color(255, 30, 36, 52));
            g.FillPath(&keyFill, &p);
            Pen keyBorder(Color(255, 58, 68, 92), 1.2f);
            g.DrawPath(&keyBorder, &p);
            SolidBrush text(Color(255, 150, 162, 190));
            g.DrawString(label, -1, &labelFont, RectF(x, 48, w, 24), &center, &text);
        };
        key(PILL_X + PILL_W - 24.0f - 44, 44, L"Esc");
        key(PILL_X + PILL_W - 24.0f - 44 - 10 - 66, 66, L"Enter");
    }
    POINT src{0, 0}, at = pos;
    SIZE size{PW, PH};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    UpdateLayeredWindow(panel, screen, &at, &size, mem, &src, 0, &blend, ULW_ALPHA);
    SelectObject(mem, old);
    DeleteObject(bitmap);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
}

void submit() {
    int n = GetWindowTextLengthW(edit);
    std::wstring text(n + 1, L'\0');
    GetWindowTextW(edit, &text[0], n + 1);
    text.resize(n);
    size_t a = text.find_first_not_of(L" \t\r\n"), b = text.find_last_not_of(L" \t\r\n");
    if (a == std::wstring::npos) return;  // пустую строку не отправляем
    text = text.substr(a, b - a + 1);
    auto cb = callback;
    inputHide();
    if (cb) cb(text);
}

LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_KEYDOWN) {
        if (w == VK_RETURN) { submit(); return 0; }
        if (w == VK_ESCAPE) { inputHide(); return 0; }
        if (w == 'A' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            SendMessageW(h, EM_SETSEL, 0, -1);
            return 0;
        }
    }
    if (m == WM_CHAR && (w == VK_RETURN || w == VK_ESCAPE || w == 1)) return 0;  // без звукового сигнала
    LRESULT r = CallWindowProcW(editOriginal, h, m, w, l);
    if (m == WM_PAINT && GetWindowTextLengthW(h) == 0) {  // подсказка в пустом поле
        HDC dc = GetDC(h);
        SelectObject(dc, font);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(105, 116, 142));
        TextOutW(dc, 2, 1, L"Введите команду…", 16);
        ReleaseDC(h, dc);
    }
    return r;
}

LRESULT CALLBACK hostProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_CTLCOLOREDIT:
        SetTextColor((HDC)w, RGB(236, 242, 255));
        SetBkColor((HDC)w, BG);
        return (LRESULT)background;
    case WM_ACTIVATE:  // клик в другое окно закрывает ввод
        if (LOWORD(w) == WA_INACTIVE && shown) inputHide();
        return 0;
    case WM_SETFOCUS:
        SetFocus(edit);
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
}  // namespace

void inputCreate(HINSTANCE instance) {
    WNDCLASSW pc{};
    pc.lpfnWndProc = DefWindowProcW;
    pc.hInstance = instance;
    pc.lpszClassName = L"JarvisInputPanel";
    RegisterClassW(&pc);
    panel = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        pc.lpszClassName, L"", WS_POPUP, 0, 0, PW, PH, nullptr, nullptr, instance, nullptr);

    background = CreateSolidBrush(BG);
    WNDCLASSW hc{};
    hc.lpfnWndProc = hostProc;
    hc.hInstance = instance;
    hc.hbrBackground = background;
    hc.lpszClassName = L"JarvisInputHost";
    RegisterClassW(&hc);
    host = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, hc.lpszClassName, L"", WS_POPUP, 0, 0,
                           ED_W, ED_H, nullptr, nullptr, instance, nullptr);
    font = CreateFontW(-22, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                       L"Segoe UI");
    edit = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 1, ED_W, ED_H - 2,
                           host, nullptr, instance, nullptr);
    SendMessageW(edit, WM_SETFONT, (WPARAM)font, TRUE);
    SendMessageW(edit, EM_SETLIMITTEXT, 2000, 0);
    editOriginal = (WNDPROC)SetWindowLongPtrW(edit, GWLP_WNDPROC, (LONG_PTR)editProc);
}

void inputShow(std::function<void(const std::wstring&)> onSubmit) {
    callback = std::move(onSubmit);
    SetWindowTextW(edit, L"");
    POINT cursor;
    GetCursorPos(&cursor);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST), &mi);
    int sw = mi.rcMonitor.right - mi.rcMonitor.left, sh = mi.rcMonitor.bottom - mi.rcMonitor.top;
    POINT pos{mi.rcMonitor.left + (sw - PW) / 2, mi.rcMonitor.top + sh * 38 / 100 - PH / 2};
    paintPanel(pos);
    SetWindowPos(panel, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    SetWindowPos(host, HWND_TOPMOST, pos.x + ED_X, pos.y + ED_Y, ED_W, ED_H, SWP_SHOWWINDOW);

    // Windows не отдаёт фокус кому попало: временно подключаемся к потоку активного окна.
    HWND front = GetForegroundWindow();
    DWORD me = GetCurrentThreadId(), other = front ? GetWindowThreadProcessId(front, nullptr) : 0;
    bool attached = other && other != me && AttachThreadInput(other, me, TRUE);
    BringWindowToTop(host);
    SetForegroundWindow(host);
    SetFocus(edit);
    if (attached) AttachThreadInput(other, me, FALSE);
    if (GetForegroundWindow() != host) {  // запасной способ
        keybd_event(VK_MENU, 0, 0, 0);
        SetForegroundWindow(host);
        SetFocus(edit);
        keybd_event(VK_MENU, 0, KEYEVENTF_KEYUP, 0);
    }
    shown = true;
}

void inputHide() {
    shown = false;
    ShowWindow(host, SW_HIDE);
    ShowWindow(panel, SW_HIDE);
}

bool inputVisible() { return shown; }
