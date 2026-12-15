#include <windows.h>
#include <shellapi.h>

#include <cstring>

#include "core/animator.h"
#include "core/cat_sprite.h"
#include "platform/windows/metrics.h"

#ifndef WS_EX_NOACTIVATE
#define WS_EX_NOACTIVATE 0x08000000L
#endif
#ifndef MA_ACTIVATE
#define MA_ACTIVATE 1
#endif
#ifndef MA_NOACTIVATE
#define MA_NOACTIVATE 3
#endif

namespace {

constexpr wchar_t kWindowClassName[] = L"TrueCatOverlayWindow";
constexpr wchar_t kOptionsClassName[] = L"TrueCatOptionsWindow";
constexpr UINT kTrayIconId = 1;
constexpr UINT kTrayCallbackMsg = WM_APP + 1;
constexpr UINT kMenuExitId = 1001;
constexpr UINT kMenuAutoPosId = 1002;
constexpr UINT kMenuClickMinId = 1003;
constexpr UINT kMenuSizeSmallId = 1010;
constexpr UINT kMenuSizeMedId = 1011;
constexpr UINT kMenuSizeLargeId = 1012;
constexpr UINT kMenuColWhiteId = 1020;
constexpr UINT kMenuColBlackId = 1021;
constexpr UINT kMenuColOrangeId = 1022;
constexpr UINT kMenuColCyanId = 1023;
constexpr UINT kMenuMetricCpuId = 1030;
constexpr UINT kMenuMetricGpuId = 1031;
constexpr UINT kMenuMetricFanId = 1032;

constexpr UINT_PTR kTimerAnimId = 1;
constexpr UINT_PTR kTimerMetricId = 2;
constexpr UINT_PTR kTimerSingleClickId = 3;
constexpr UINT_PTR kTimerOptIdleId = 4;
constexpr UINT kOptionsIdleTimeoutMs = 10000;

enum class CatSize { Small, Medium, Large };
enum class CatColor { White, Black, Orange, Cyan };
enum class MetricMode { Cpu, Gpu, Fan };

struct AppState {
    HWND hwnd = nullptr;
    HWND optHwnd = nullptr;
    HFONT optFont = nullptr;
    HDC memDC = nullptr;
    HBITMAP dibBitmap = nullptr;
    void* dibPixels = nullptr;
    NOTIFYICONDATAW trayIcon{};

    int winW = cpu_cat::kSpriteWidth;
    int winH = cpu_cat::kSpriteHeight;
    CatSize catSize = CatSize::Medium;
    CatColor catColor = CatColor::White;
    MetricMode metricMode = MetricMode::Cpu;
    bool autoPosition = true;
    bool clickToMinimize = false;
    bool isDragging = false;
    POINT dragOffset{};

    cpu_cat::CpuMonitor cpuMonitor;
    cpu_cat::GpuMonitor gpuMonitor;
    cpu_cat::FanMonitor fanMonitor;
    cpu_cat::Animator animator;
    float currentLoad = 0.0f;
    DWORD lastTickMs = 0;
    int savedX = 0;
    int savedY = 0;
};

void GetIniPath(wchar_t* outPath, DWORD maxLen) {
    GetModuleFileNameW(nullptr, outPath, maxLen);
    wchar_t* lastSlash = wcsrchr(outPath, L'\\');
    if (lastSlash) {
        wcscpy(lastSlash + 1, L"TrueCat.ini");
    } else {
        wcscpy(outPath, L"TrueCat.ini");
    }
}

void SaveSettings(const AppState& state) {
    wchar_t ini[MAX_PATH]{};
    GetIniPath(ini, MAX_PATH);
    auto writeInt = [&](const wchar_t* key, int val) {
        wchar_t buf[32]{};
        wsprintfW(buf, L"%d", val);
        WritePrivateProfileStringW(L"Settings", key, buf, ini);
    };
    writeInt(L"Size", static_cast<int>(state.catSize));
    writeInt(L"Color", static_cast<int>(state.catColor));
    writeInt(L"Metric", static_cast<int>(state.metricMode));
    writeInt(L"AutoPos", state.autoPosition ? 1 : 0);
    writeInt(L"ClickMin", state.clickToMinimize ? 1 : 0);
    writeInt(L"PosX", state.savedX);
    writeInt(L"PosY", state.savedY);
}

void LoadSettings(AppState& state) {
    wchar_t ini[MAX_PATH]{};
    GetIniPath(ini, MAX_PATH);
    if (GetFileAttributesW(ini) == INVALID_FILE_ATTRIBUTES) {
        SaveSettings(state);
        return;
    }
    int sz = GetPrivateProfileIntW(L"Settings", L"Size", 1, ini);
    int col = GetPrivateProfileIntW(L"Settings", L"Color", 0, ini);
    int met = GetPrivateProfileIntW(L"Settings", L"Metric", 0, ini);
    state.catSize = static_cast<CatSize>((sz >= 0 && sz <= 2) ? sz : 1);
    state.catColor = static_cast<CatColor>((col >= 0 && col <= 3) ? col : 0);
    state.metricMode = static_cast<MetricMode>((met >= 0 && met <= 2) ? met : 0);
    state.autoPosition = GetPrivateProfileIntW(L"Settings", L"AutoPos", 1, ini) != 0;
    state.clickToMinimize = GetPrivateProfileIntW(L"Settings", L"ClickMin", 0, ini) != 0;
    state.savedX = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"PosX", 0, ini));
    state.savedY = static_cast<int>(GetPrivateProfileIntW(L"Settings", L"PosY", 0, ini));
}

void ApplyClickActivationStyle(const AppState& state) {
    LONG_PTR ex = GetWindowLongPtrW(state.hwnd, GWL_EXSTYLE);
    if (state.clickToMinimize) {
        ex &= ~static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
    } else {
        ex |= static_cast<LONG_PTR>(WS_EX_NOACTIVATE);
    }
    SetWindowLongPtrW(state.hwnd, GWL_EXSTYLE, ex);
}

bool IsFullScreenActive() {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == GetDesktopWindow() || fg == GetShellWindow()) {
        return false;
    }

    RECT fgRect{};
    if (!GetWindowRect(fg, &fgRect)) {
        return false;
    }

    HMONITOR monitor = MonitorFromWindow(fg, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) {
        return false;
    }

    return fgRect.left <= mi.rcMonitor.left &&
           fgRect.top <= mi.rcMonitor.top &&
           fgRect.right >= mi.rcMonitor.right &&
           fgRect.bottom >= mi.rcMonitor.bottom;
}

// Lazy-loaded DWM helpers for cloaked-window filtering and exact caption button bounds
using DwmGetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, PVOID, DWORD);
constexpr DWORD kDwmwaCaptionButtonBounds = 5;
constexpr DWORD kDwmwaCloaked = 14;

DwmGetWindowAttributeFn GetDwmAttrFn() {
    static DwmGetWindowAttributeFn fn = []() -> DwmGetWindowAttributeFn {
        HMODULE mod = LoadLibraryW(L"dwmapi.dll");
        return mod ? reinterpret_cast<DwmGetWindowAttributeFn>(
                         GetProcAddress(mod, "DwmGetWindowAttribute"))
                   : nullptr;
    }();
    return fn;
}

bool IsWindowCloaked(HWND wnd) {
    auto fn = GetDwmAttrFn();
    if (!fn) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(fn(wnd, kDwmwaCloaked, &cloaked, sizeof(cloaked)))) {
        return cloaked != 0;
    }
    return false;
}

struct TopRightCheck {
    HWND self;
    int screenW;
    bool covered;
    HWND coveringWnd;
    RECT coveringRect;
};

BOOL CALLBACK EnumTopRightProc(HWND wnd, LPARAM lParam) {
    auto* check = reinterpret_cast<TopRightCheck*>(lParam);
    if (wnd == check->self || !IsWindowVisible(wnd) || IsIconic(wnd)) {
        return TRUE;
    }
    if (wnd == GetDesktopWindow() || wnd == GetShellWindow()) {
        return TRUE;
    }
    const LONG_PTR ex = GetWindowLongPtrW(wnd, GWL_EXSTYLE);
    if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) {
        return TRUE;
    }
    if (IsWindowCloaked(wnd)) {
        return TRUE;
    }
    if (GetWindowTextLengthW(wnd) == 0) {
        return TRUE;
    }

    RECT r{};
    if (GetWindowRect(wnd, &r)) {
        if (r.right >= check->screenW - 180 && r.top <= 40 &&
            (r.right - r.left) > 100 && (r.bottom - r.top) > 100) {
            check->covered = true;
            check->coveringWnd = wnd;
            check->coveringRect = r;
            return FALSE;
        }
    }
    return TRUE;
}

float GetDpiScale() {
    HDC dc = GetDC(nullptr);
    const int dpi = dc ? GetDeviceCaps(dc, LOGPIXELSX) : 96;
    if (dc) ReleaseDC(nullptr, dc);
    return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
}

void UpdateWindowPosition(AppState& state) {
    if (!state.autoPosition) {
        SetWindowPos(state.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        return;
    }

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    const float dpi = GetDpiScale();

    int x = screenW - state.winW - static_cast<int>(10 * dpi);
    int y = static_cast<int>(4 * dpi);

    if (!IsFullScreenActive()) {
        TopRightCheck check{state.hwnd, screenW, false, nullptr, {}};
        EnumWindows(EnumTopRightProc, reinterpret_cast<LPARAM>(&check));
        if (check.covered) {
            int offset = static_cast<int>(150 * dpi); // DPI-aware fallback
            if (auto fn = GetDwmAttrFn()) {
                RECT cap{};
                if (SUCCEEDED(fn(check.coveringWnd, kDwmwaCaptionButtonBounds, &cap, sizeof(cap))) &&
                    cap.right > cap.left) {
                    const int capWidth = cap.right - cap.left;
                    offset = capWidth + static_cast<int>(12 * dpi);
                }
            }
            x = screenW - state.winW - offset;
        }
    }

    SetWindowPos(state.hwnd, HWND_TOPMOST, x, y, state.winW, state.winH,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void RebuildDib(AppState& state) {
    if (state.dibBitmap) {
        DeleteObject(state.dibBitmap);
        state.dibBitmap = nullptr;
        state.dibPixels = nullptr;
    }

    switch (state.catSize) {
    case CatSize::Small:
        state.winW = cpu_cat::kSpriteWidth / 2;
        state.winH = cpu_cat::kSpriteHeight / 2;
        break;
    case CatSize::Medium:
        state.winW = cpu_cat::kSpriteWidth;
        state.winH = cpu_cat::kSpriteHeight;
        break;
    case CatSize::Large:
        state.winW = (cpu_cat::kSpriteWidth * 3) / 2;
        state.winH = (cpu_cat::kSpriteHeight * 3) / 2;
        break;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = state.winW;
    bmi.bmiHeader.biHeight = -state.winH; // Top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HDC screenDC = GetDC(nullptr);
    state.dibBitmap = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &state.dibPixels, nullptr, 0);
    SelectObject(state.memDC, state.dibBitmap);
    ReleaseDC(nullptr, screenDC);
}

uint32_t ApplyColorTint(uint32_t px, CatColor color) {
    if (color == CatColor::White) return px;
    const uint32_t a = (px >> 24) & 0xFF;
    if (a == 0) return 0;

    uint32_t r = (px >> 16) & 0xFF;
    uint32_t g = (px >> 8) & 0xFF;
    uint32_t b = px & 0xFF;

    switch (color) {
    case CatColor::Black:
        r = r / 4;
        g = g / 4;
        b = b / 4;
        break;
    case CatColor::Orange:
        g = (g * 3) / 4;
        b = b / 3;
        break;
    case CatColor::Cyan:
        r = r / 3;
        break;
    default:
        break;
    }
    return (a << 24) | (r << 16) | (g << 8) | b;
}

void RenderFrame(AppState& state) {
    if (!state.dibPixels) return;

    const auto& frame = cpu_cat::kCatFrames[state.animator.CurrentFrame()];
    auto* dst = static_cast<uint32_t*>(state.dibPixels);

    if (state.winW == cpu_cat::kSpriteWidth && state.winH == cpu_cat::kSpriteHeight &&
        state.catColor == CatColor::White) {
        std::memcpy(dst, frame.data(), frame.size() * sizeof(uint32_t));
    } else if (state.catSize == CatSize::Small) {
        // Clean 2x2 box-filter downsample for crisp anti-aliased Small size
        for (int y = 0; y < state.winH; ++y) {
            for (int x = 0; x < state.winW; ++x) {
                const int sx = x * 2;
                const int sy = y * 2;
                const uint32_t p0 = frame[sy * cpu_cat::kSpriteWidth + sx];
                const uint32_t p1 = frame[sy * cpu_cat::kSpriteWidth + sx + 1];
                const uint32_t p2 = frame[(sy + 1) * cpu_cat::kSpriteWidth + sx];
                const uint32_t p3 = frame[(sy + 1) * cpu_cat::kSpriteWidth + sx + 1];
                auto avgCh = [&](int shift) -> uint32_t {
                    return ((((p0 >> shift) & 0xFF) + ((p1 >> shift) & 0xFF) +
                             ((p2 >> shift) & 0xFF) + ((p3 >> shift) & 0xFF)) / 4) << shift;
                };
                const uint32_t avg = avgCh(24) | avgCh(16) | avgCh(8) | avgCh(0);
                dst[y * state.winW + x] = ApplyColorTint(avg, state.catColor);
            }
        }
    } else {
        for (int y = 0; y < state.winH; ++y) {
            const int sy = (y * cpu_cat::kSpriteHeight) / state.winH;
            for (int x = 0; x < state.winW; ++x) {
                const int sx = (x * cpu_cat::kSpriteWidth) / state.winW;
                dst[y * state.winW + x] = ApplyColorTint(frame[sy * cpu_cat::kSpriteWidth + sx], state.catColor);
            }
        }
    }

    HDC screenDC = GetDC(nullptr);
    POINT ptSrc{0, 0};
    SIZE sizeWnd{state.winW, state.winH};
    BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};

    UpdateLayeredWindow(state.hwnd, screenDC, nullptr, &sizeWnd,
                        state.memDC, &ptSrc, 0, &blend, ULW_ALPHA);
    ReleaseDC(nullptr, screenDC);
}

void ApplyOptionCommand(AppState& state, UINT cmdId) {
    switch (cmdId) {
    case kMenuExitId:
        if (state.optHwnd) {
            DestroyWindow(state.optHwnd);
            state.optHwnd = nullptr;
        }
        DestroyWindow(state.hwnd);
        break;
    case kMenuAutoPosId:
        if (state.optHwnd) {
            state.autoPosition =
                SendDlgItemMessageW(state.optHwnd, kMenuAutoPosId, BM_GETCHECK, 0, 0) == BST_CHECKED;
        } else {
            state.autoPosition = true;
        }
        UpdateWindowPosition(state);
        SaveSettings(state);
        break;
    case kMenuClickMinId:
        if (state.optHwnd) {
            state.clickToMinimize =
                SendDlgItemMessageW(state.optHwnd, kMenuClickMinId, BM_GETCHECK, 0, 0) == BST_CHECKED;
        } else {
            state.clickToMinimize = !state.clickToMinimize;
        }
        ApplyClickActivationStyle(state);
        SaveSettings(state);
        break;
    case kMenuSizeSmallId:
        state.catSize = CatSize::Small;
        RebuildDib(state);
        UpdateWindowPosition(state);
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuSizeMedId:
        state.catSize = CatSize::Medium;
        RebuildDib(state);
        UpdateWindowPosition(state);
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuSizeLargeId:
        state.catSize = CatSize::Large;
        RebuildDib(state);
        UpdateWindowPosition(state);
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuColWhiteId:
        state.catColor = CatColor::White;
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuColBlackId:
        state.catColor = CatColor::Black;
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuColOrangeId:
        state.catColor = CatColor::Orange;
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuColCyanId:
        state.catColor = CatColor::Cyan;
        RenderFrame(state);
        SaveSettings(state);
        break;
    case kMenuMetricCpuId:
        state.metricMode = MetricMode::Cpu;
        SaveSettings(state);
        break;
    case kMenuMetricGpuId:
        state.metricMode = MetricMode::Gpu;
        SaveSettings(state);
        break;
    case kMenuMetricFanId:
        state.metricMode = MetricMode::Fan;
        SaveSettings(state);
        break;
    }
}

LRESULT CALLBACK OptionsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<AppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        SetTimer(hwnd, kTimerOptIdleId, kOptionsIdleTimeoutMs, nullptr);
        return 0;
    }
    case WM_TIMER:
        if (wParam == kTimerOptIdleId) {
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_MOUSEMOVE:
    case WM_SETCURSOR:
        SetTimer(hwnd, kTimerOptIdleId, kOptionsIdleTimeoutMs, nullptr);
        break;

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_COMMAND:
        if (state) {
            SetTimer(hwnd, kTimerOptIdleId, kOptionsIdleTimeoutMs, nullptr);
            if (HIWORD(wParam) == BN_CLICKED) {
                ApplyOptionCommand(*state, LOWORD(wParam));
            }
        }
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, kTimerOptIdleId);
        if (state && state->optHwnd == hwnd) {
            state->optHwnd = nullptr;
        }
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void ShowOptionsMenu(AppState& state, bool fromTray) {
    if (state.optHwnd) {
        SetForegroundWindow(state.optHwnd);
        SetTimer(state.optHwnd, kTimerOptIdleId, kOptionsIdleTimeoutMs, nullptr);
        return;
    }

    const int panelW = 240;
    const int panelH = 380;

    POINT anchor{};
    if (fromTray) {
        GetCursorPos(&anchor);
        anchor.y -= panelH + 6;
    } else {
        RECT catRect{};
        GetWindowRect(state.hwnd, &catRect);
        anchor.x = catRect.left;
        anchor.y = catRect.bottom + 6;
    }

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    if (anchor.x + panelW > work.right - 8) anchor.x = work.right - panelW - 8;
    if (anchor.x < work.left + 8) anchor.x = work.left + 8;
    if (anchor.y + panelH > work.bottom - 8) anchor.y = work.bottom - panelH - 8;
    if (anchor.y < work.top + 8) anchor.y = work.top + 8;

    state.optHwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kOptionsClassName,
        L"TrueCat Options",
        WS_POPUP | WS_BORDER | WS_VISIBLE,
        anchor.x, anchor.y, panelW, panelH,
        state.hwnd, nullptr, GetModuleHandleW(nullptr), &state);

    if (!state.optHwnd) return;

    if (!state.optFont) {
        state.optFont = CreateFontW(
            -13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    }

    auto addCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style,
                       int x, int y, int w, int h, UINT id) {
        HWND ctrl = CreateWindowW(
            cls, text, WS_CHILD | WS_VISIBLE | style,
            x, y, w, h, state.optHwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)),
            GetModuleHandleW(nullptr), nullptr);
        if (ctrl && state.optFont) {
            SendMessageW(ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(state.optFont), TRUE);
        }
        return ctrl;
    };

    int y = 10;
    addCtrl(L"BUTTON", L"Metric", BS_GROUPBOX, 10, y, 218, 84, 0);
    addCtrl(L"BUTTON", L"CPU Usage", BS_AUTORADIOBUTTON | WS_GROUP, 20, y + 18, 195, 20, kMenuMetricCpuId);
    addCtrl(L"BUTTON", L"GPU Usage", BS_AUTORADIOBUTTON, 20, y + 39, 195, 20, kMenuMetricGpuId);
    addCtrl(L"BUTTON", L"Fan Speed / Temperature", BS_AUTORADIOBUTTON, 20, y + 60, 195, 20, kMenuMetricFanId);

    y += 92;
    addCtrl(L"BUTTON", L"Size", BS_GROUPBOX, 10, y, 218, 84, 0);
    addCtrl(L"BUTTON", L"Small", BS_AUTORADIOBUTTON | WS_GROUP, 20, y + 18, 195, 20, kMenuSizeSmallId);
    addCtrl(L"BUTTON", L"Medium", BS_AUTORADIOBUTTON, 20, y + 39, 195, 20, kMenuSizeMedId);
    addCtrl(L"BUTTON", L"Large", BS_AUTORADIOBUTTON, 20, y + 60, 195, 20, kMenuSizeLargeId);

    y += 92;
    addCtrl(L"BUTTON", L"Colour", BS_GROUPBOX, 10, y, 218, 66, 0);
    addCtrl(L"BUTTON", L"White", BS_AUTORADIOBUTTON | WS_GROUP, 20, y + 18, 92, 20, kMenuColWhiteId);
    addCtrl(L"BUTTON", L"Black", BS_AUTORADIOBUTTON, 120, y + 18, 92, 20, kMenuColBlackId);
    addCtrl(L"BUTTON", L"Orange", BS_AUTORADIOBUTTON, 20, y + 40, 92, 20, kMenuColOrangeId);
    addCtrl(L"BUTTON", L"Cyan", BS_AUTORADIOBUTTON, 120, y + 40, 92, 20, kMenuColCyanId);

    y += 74;
    addCtrl(L"BUTTON", L"Auto Top-Right Position", BS_AUTOCHECKBOX, 14, y, 210, 22, kMenuAutoPosId);
    y += 24;
    addCtrl(L"BUTTON", L"Click to Minimize Full-Screen", BS_AUTOCHECKBOX, 14, y, 210, 22, kMenuClickMinId);
    y += 30;
    addCtrl(L"BUTTON", L"Exit TrueCat", BS_PUSHBUTTON, 14, y, 210, 28, kMenuExitId);

    UINT metId = kMenuMetricCpuId + static_cast<UINT>(state.metricMode);
    UINT szId = kMenuSizeSmallId + static_cast<UINT>(state.catSize);
    UINT colId = kMenuColWhiteId + static_cast<UINT>(state.catColor);
    SendDlgItemMessageW(state.optHwnd, metId, BM_SETCHECK, BST_CHECKED, 0);
    SendDlgItemMessageW(state.optHwnd, szId, BM_SETCHECK, BST_CHECKED, 0);
    SendDlgItemMessageW(state.optHwnd, colId, BM_SETCHECK, BST_CHECKED, 0);
    SendDlgItemMessageW(state.optHwnd, kMenuAutoPosId, BM_SETCHECK,
                        state.autoPosition ? BST_CHECKED : BST_UNCHECKED, 0);
    SendDlgItemMessageW(state.optHwnd, kMenuClickMinId, BM_SETCHECK,
                        state.clickToMinimize ? BST_CHECKED : BST_UNCHECKED, 0);

    SetForegroundWindow(state.optHwnd);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AppState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));

    switch (msg) {
    case WM_CREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        state = static_cast<AppState*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(state));
        return 0;
    }
    case WM_TIMER:
        if (!state) break;
        if (wParam == kTimerAnimId) {
            const DWORD now = GetTickCount();
            const float dt = static_cast<float>(now - state->lastTickMs) / 1000.0f;
            state->lastTickMs = now;

            state->animator.Update(dt, state->currentLoad);
            RenderFrame(*state);
        } else if (wParam == kTimerMetricId) {
            switch (state->metricMode) {
            case MetricMode::Cpu: state->currentLoad = state->cpuMonitor.SampleUsage(); break;
            case MetricMode::Gpu: state->currentLoad = state->gpuMonitor.SampleUsage(); break;
            case MetricMode::Fan: state->currentLoad = state->fanMonitor.SampleUsage(); break;
            }
            UpdateWindowPosition(*state);
        } else if (wParam == kTimerSingleClickId) {
            KillTimer(hwnd, kTimerSingleClickId);
            if (state->clickToMinimize) {
                // Find the active/topmost full-screen window (excluding ourselves) and minimize it
                HWND fg = GetForegroundWindow();
                if (!fg || fg == hwnd || fg == state->optHwnd) {
                    // Check top-level windows if focus shifted
                    const int screenW = GetSystemMetrics(SM_CXSCREEN);
                    TopRightCheck check{hwnd, screenW, false, nullptr, {}};
                    EnumWindows(EnumTopRightProc, reinterpret_cast<LPARAM>(&check));
                    fg = check.coveringWnd;
                }
                if (fg && fg != hwnd && fg != GetDesktopWindow() && fg != GetShellWindow()) {
                    RECT r{};
                    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTOPRIMARY);
                    MONITORINFO mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetWindowRect(fg, &r) && GetMonitorInfoW(mon, &mi)) {
                        const bool isFull = r.left <= mi.rcMonitor.left &&
                                            r.top <= mi.rcMonitor.top &&
                                            r.right >= mi.rcMonitor.right &&
                                            r.bottom >= mi.rcMonitor.bottom;
                        if (isFull) {
                            ShowWindowAsync(fg, SW_MINIMIZE);
                        }
                    }
                }
            }
        }
        return 0;

    case WM_MOUSEACTIVATE:
        if (state && !state->clickToMinimize) {
            return MA_NOACTIVATE;
        }
        return MA_ACTIVATE;

    case WM_LBUTTONDOWN:
        if (state && state->clickToMinimize) {
            SetTimer(hwnd, kTimerSingleClickId, GetDoubleClickTime(), nullptr);
        }
        return 0;

    case WM_LBUTTONDBLCLK:
        if (state) {
            KillTimer(hwnd, kTimerSingleClickId);
            state->isDragging = true;
            state->autoPosition = false;
            SetCapture(hwnd);
            POINT pt{};
            GetCursorPos(&pt);
            RECT r{};
            GetWindowRect(hwnd, &r);
            state->dragOffset.x = pt.x - r.left;
            state->dragOffset.y = pt.y - r.top;
            if (state->optHwnd) {
                SendDlgItemMessageW(state->optHwnd, kMenuAutoPosId, BM_SETCHECK, BST_UNCHECKED, 0);
            }
        }
        return 0;

    case WM_MOUSEMOVE:
        if (state && state->isDragging) {
            POINT pt{};
            GetCursorPos(&pt);
            SetWindowPos(hwnd, HWND_TOPMOST,
                         pt.x - state->dragOffset.x,
                         pt.y - state->dragOffset.y,
                         0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (state && state->isDragging) {
            state->isDragging = false;
            ReleaseCapture();
            RECT r{};
            GetWindowRect(hwnd, &r);
            state->savedX = r.left;
            state->savedY = r.top;
            SaveSettings(*state);
        }
        return 0;

    case WM_RBUTTONUP:
        if (state) ShowOptionsMenu(*state, false);
        return 0;

    case kTrayCallbackMsg:
        if (state && (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU || lParam == WM_LBUTTONUP)) {
            ShowOptionsMenu(*state, true);
        }
        return 0;

    case WM_COMMAND:
        if (state) ApplyOptionCommand(*state, LOWORD(wParam));
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, kTimerAnimId);
        KillTimer(hwnd, kTimerMetricId);
        KillTimer(hwnd, kTimerSingleClickId);
        if (state) {
            if (state->optHwnd) DestroyWindow(state->optHwnd);
            if (state->optFont) DeleteObject(state->optFont);
            Shell_NotifyIconW(NIM_DELETE, &state->trayIcon);
            if (state->dibBitmap) DeleteObject(state->dibBitmap);
            if (state->memDC) DeleteDC(state->memDC);
        }
        PostQuitMessage(0);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE, LPSTR, int) {
    // Enable DPI awareness so screen metrics and DWM caption bounds match physical pixels
    using SetProcessDPIAwareFn = BOOL(WINAPI*)();
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        if (auto dpiFn = reinterpret_cast<SetProcessDPIAwareFn>(GetProcAddress(u32, "SetProcessDPIAware"))) {
            dpiFn();
        }
    }

    // Single-instance toggle: if already running, close it and exit
    if (HWND existing = FindWindowW(kWindowClassName, nullptr)) {
        PostMessageW(existing, WM_CLOSE, 0, 0);
        return 0;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kWindowClassName;
    RegisterClassExW(&wc);

    WNDCLASSEXW optWc{};
    optWc.cbSize = sizeof(optWc);
    optWc.style = CS_HREDRAW | CS_VREDRAW;
    optWc.lpfnWndProc = OptionsWndProc;
    optWc.hInstance = hInstance;
    optWc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    optWc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    optWc.lpszClassName = kOptionsClassName;
    RegisterClassExW(&optWc);

    AppState state{};
    state.lastTickMs = GetTickCount();
    LoadSettings(state);

    DWORD exStyle = WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW;
    if (!state.clickToMinimize) {
        exStyle |= WS_EX_NOACTIVATE;
    }
    state.hwnd = CreateWindowExW(
        exStyle, kWindowClassName, L"TrueCat", WS_POPUP,
        0, 0, state.winW, state.winH, nullptr, nullptr, hInstance, &state);

    if (!state.hwnd) return 1;

    HDC screenDC = GetDC(nullptr);
    state.memDC = CreateCompatibleDC(screenDC);
    ReleaseDC(nullptr, screenDC);
    RebuildDib(state);

    // Add system tray icon
    state.trayIcon.cbSize = sizeof(NOTIFYICONDATAW);
    state.trayIcon.hWnd = state.hwnd;
    state.trayIcon.uID = kTrayIconId;
    state.trayIcon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    state.trayIcon.uCallbackMessage = kTrayCallbackMsg;
    HICON appIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    if (!appIcon) appIcon = LoadIconW(nullptr, MAKEINTRESOURCEW(32512));
    state.trayIcon.hIcon = appIcon;
    constexpr size_t kTipMax = sizeof(state.trayIcon.szTip) / sizeof(wchar_t) - 1;
    wcsncpy(state.trayIcon.szTip, L"TrueCat", kTipMax);
    state.trayIcon.szTip[kTipMax] = L'\0';
    Shell_NotifyIconW(NIM_ADD, &state.trayIcon);

    if (state.autoPosition) {
        UpdateWindowPosition(state);
    } else {
        SetWindowPos(state.hwnd, HWND_TOPMOST, state.savedX, state.savedY,
                     state.winW, state.winH, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    RenderFrame(state);

    // 16ms animation tick (~60 Hz) for smooth frame pacing, 500ms metric/fullscreen poll
    SetTimer(state.hwnd, kTimerAnimId, 16, nullptr);
    SetTimer(state.hwnd, kTimerMetricId, 500, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return 0;
}
