#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <shellapi.h>
#include <psapi.h>
#include <winhttp.h>

#include "app_version.h"
#include "canvas2d.h"
#include "cat_pose.h"
#include "cat_clips.h"
#include "cat_rig.h"
#include "cat_controller.h"
#include "yarn.h"
#include "laser.h"
#include "cursor_shape.h"
#include "hotkey.h"
#include "tray_menu.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "psapi.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

constexpr UINT IDI_APPICON = 101;
constexpr UINT WM_APP_TRAY  = WM_APP + 1;
constexpr UINT WM_APP_MOUSE = WM_APP + 2;
constexpr UINT WM_APP_GUARD_DEAD = WM_APP + 3;
constexpr UINT WM_APP_WAKE  = WM_APP + 4;
constexpr UINT WM_APP_CURSOR_ERROR = WM_APP + 5;
constexpr UINT WM_APP_RELOAD = WM_APP + 6; // Ajout Lazuli : relire preferences.txt sans fermer le chat
constexpr UINT kMsgDpiChanged = 0x02E0; // WM_DPICHANGED

constexpr UINT IDM_COAT_BLACK  = 1001;
constexpr UINT IDM_COAT_ORANGE = 1002;
constexpr UINT IDM_COAT_CALICO = 1003;
constexpr UINT IDM_COAT_JIANZHOU = 1004;
constexpr UINT IDM_SIZE_SMALL  = 1010;
constexpr UINT IDM_SIZE_MEDIUM = 1011;
constexpr UINT IDM_SIZE_LARGE  = 1012;
constexpr UINT IDM_FPS_AUTO    = 1015;
constexpr UINT IDM_FPS_60      = 1016;
constexpr UINT IDM_FPS_30      = 1017;
constexpr UINT IDM_CUR_CATNIP        = 1030;
constexpr UINT IDM_CUR_NATIVE        = 1031;
constexpr UINT IDM_CUR_LASER_DOT     = 1033;
constexpr UINT IDM_CUR_DOT           = 1034;
constexpr UINT IDM_AUTO_FS           = 1035;
constexpr UINT IDM_AUTOSTART         = 1036;
constexpr UINT IDM_HIDE_CAPTURE      = 1037;
constexpr UINT IDM_FUN_ANIMS         = 1038;
constexpr UINT IDM_TEXT_FADE         = 1039;
constexpr UINT IDM_YARN_ALWAYS       = 1040;
constexpr UINT IDM_YARN_HIDE_FILE    = 1041;
constexpr UINT IDM_YARN_OFF          = 1042;
constexpr UINT IDM_PAWPRINTS         = 1043;
constexpr UINT IDM_PAW_PADS          = 1044;
constexpr UINT IDM_LANG_AUTO         = 1045;
constexpr UINT IDM_LANG_ZH           = 1046;
constexpr UINT IDM_LANG_EN           = 1047;
constexpr UINT IDM_OPACITY_RESET     = 1050;
constexpr UINT IDM_FOLLOW_RESET      = 1051;
constexpr UINT IDM_FOLLOW_CLASSIC    = 1053;
constexpr UINT IDM_CHECK_UPDATES     = 1055;
constexpr UINT IDM_OPEN_REPO         = 1056;
constexpr UINT IDM_HOTKEY_TOGGLE     = 1057;
constexpr UINT IDM_HOTKEY_EDIT       = 1058;
constexpr UINT IDM_HOTKEY_RESET      = 1059;
constexpr UINT IDM_TOGGLE            = 1020;
constexpr UINT IDM_EXIT              = 1021;
constexpr int  kPauseHotkeyId        = 1;
constexpr UINT kModNoRepeat          = 0x4000u;

// Win10 2004+ / Win11 display affinity flag: completely invisible to screenshots & screen capture (no black box)
constexpr DWORD kWdaNone               = 0x00000000u;
constexpr DWORD kWdaExcludeFromCapture = 0x00000011u;
constexpr wchar_t kPrefsRegKey[]       = L"Software\\CatCursor";

enum class YarnMode : int {
    Always         = 0, // 始终显示毛线球
    HideOnFileDrag = 1, // 拖动文件时自动隐藏毛线球（保持光标可见）
    Disabled       = 2  // 全部关闭毛线球
};

enum class LangMode : int {
    Auto = 0, // 跟随系统语言（非中文系统自动使用英文）
    Zh   = 1, // 简体中文
    En   = 2  // English
};

bool isSystemChinese() {
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE;
}

constexpr UINT_PTR IDT_FULLSCREEN_CHECK = 1;

struct SpriteBox {
    double dipSize;
    double anchorX;
    double anchorY;
    double yarnDip;
};

SpriteBox spriteBoxForSize(int sizeVal) {
    if (sizeVal <= 55) return {200.0, 100.0, 127.0, 180.0};
    if (sizeVal <= 78) return {240.0, 120.0, 152.0, 220.0};
    if (sizeVal <= 116) return {300.0, 150.0, 190.0, 300.0};
    double k = sizeVal / 116.0; // Ajout Lazuli : tailles libres jusqu'à 160
    return {std::ceil(300.0 * k), std::ceil(150.0 * k), std::ceil(190.0 * k), std::ceil(300.0 * k)};
}

// High-resolution monotonic clock in milliseconds
double nowMs() {
    static LARGE_INTEGER freq = []() {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER cnt;
    QueryPerformanceCounter(&cnt);
    return static_cast<double>(cnt.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

std::wstring getExePath() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return std::wstring(buf, n);
}

std::wstring getExeDir() {
    std::wstring p = getExePath();
    // Simple reverse scan avoids MSVC STL vectorized find_last_of, which triggers
    // an MSVC 14.52 codegen bug emitting unguarded VEX vpxor on non-AVX CPUs (Issue #20).
    size_t pos = p.size();
    while (pos > 0 && p[pos - 1] != L'\\' && p[pos - 1] != L'/') --pos;
    return (pos == 0) ? L"." : p.substr(0, pos - 1);
}

// ---- Auto-start (per-user HKCU Run key; registry value only, no files written) ----
constexpr wchar_t kRunKey[]   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"CatCursor";

std::wstring autoStartCommand() { return L"\"" + getExePath() + L"\""; }

// Enabled only if the Run entry exists AND points at this exe (handles moved folders).
bool isAutoStartEnabled() {
    wchar_t buf[MAX_PATH * 4]{};
    DWORD cb = sizeof(buf) - sizeof(wchar_t);
    DWORD type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, &type, buf, &cb) != ERROR_SUCCESS)
        return false;
    return _wcsicmp(buf, autoStartCommand().c_str()) == 0;
}

bool setAutoStart(bool enable) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    LSTATUS st;
    if (enable) {
        std::wstring cmd = autoStartCommand();
        st = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        st = RegDeleteValueW(key, kRunValue);
        if (st == ERROR_FILE_NOT_FOUND) st = ERROR_SUCCESS;
    }
    RegCloseKey(key);
    return st == ERROR_SUCCESS;
}

std::wstring activeEventName(DWORD pid) {
    return L"Local\\CatCursor.Active." + std::to_wstring(pid);
}

void showCursorRestoreError(HWND hwnd, bool en) {
    MessageBoxW(hwnd,
        en ? L"Failed to restore the system cursor. Please run \"恢复系统指针.bat\" in the app folder, or press Win+R, type main.cpl, and re-apply your mouse scheme. CatCursor has stopped replacing the cursor and can still be exited from the tray."
           : L"系统指针恢复失败。请立即运行程序目录中的“恢复系统指针.bat”，或按 Win+R 输入 main.cpl 重新应用鼠标方案。程序已停止继续替换指针，仍可从托盘退出。",
        en ? L"CatCursor · Cursor Restore Failed" : L"猫猫光标 · 指针恢复失败",
        MB_OK | MB_ICONERROR);
}

// Dynamic Per-Monitor DPI lookup without linking shcore.lib statically
double getMonitorDpiScale(HMONITOR hmon) {
    using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static GetDpiForMonitorFn fn = []() -> GetDpiForMonitorFn {
        HMODULE h = LoadLibraryW(L"shcore.dll");
        if (!h) return nullptr;
        return reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(h, "GetDpiForMonitor"));
    }();
    if (fn && hmon) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(fn(hmon, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx > 0) {
            return static_cast<double>(dx) / 96.0;
        }
    }
    HDC hdc = GetDC(nullptr);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSX) : 96;
    if (hdc) ReleaseDC(nullptr, hdc);
    return std::max(1.0, static_cast<double>(dpi) / 96.0);
}

int getMonitorRefreshHz(HMONITOR hmon) {
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (hmon && GetMonitorInfoW(hmon, &mi)) {
        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency >= 30) {
            return static_cast<int>(dm.dmDisplayFrequency);
        }
    }
    return 60;
}

// Minimal zero-dependency uncompressed PNG writer (for --render-samples visual verification)
bool savePremulBgraAsPng(const std::wstring& path, const uint32_t* bgra, int w, int h, bool checkerboardBg) {
    auto writeBE32 = [](std::vector<uint8_t>& out, uint32_t v) {
        out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out.push_back(static_cast<uint8_t>(v & 0xFF));
    };
    static uint32_t crcTbl[256];
    static bool crcInit = false;
    if (!crcInit) {
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            crcTbl[n] = c;
        }
        crcInit = true;
    }
    auto crc32 = [&](const uint8_t* data, size_t len) {
        uint32_t c = 0xFFFFFFFFu;
        for (size_t i = 0; i < len; ++i) c = crcTbl[(c ^ data[i]) & 0xFFu] ^ (c >> 8);
        return c ^ 0xFFFFFFFFu;
    };
    auto pushChunk = [&](std::vector<uint8_t>& out, const char type[4], const std::vector<uint8_t>& payload) {
        writeBE32(out, static_cast<uint32_t>(payload.size()));
        size_t typePos = out.size();
        out.insert(out.end(), type, type + 4);
        out.insert(out.end(), payload.begin(), payload.end());
        uint32_t c = crc32(out.data() + typePos, 4 + payload.size());
        writeBE32(out, c);
    };

    // Build raw filtered scanlines (filter=0, RGBA)
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (1 + static_cast<size_t>(w) * 4));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);
        for (int x = 0; x < w; ++x) {
            uint32_t p = bgra[static_cast<size_t>(y) * w + x];
            uint32_t pb = p & 0xFFu;
            uint32_t pg = (p >> 8) & 0xFFu;
            uint32_t pr = (p >> 16) & 0xFFu;
            uint32_t pa = (p >> 24) & 0xFFu;
            if (checkerboardBg) {
                uint32_t bg = (((x >> 4) ^ (y >> 4)) & 1) ? 210u : 235u;
                uint32_t inv = 255u - pa;
                uint32_t r = std::min(255u, pr + (bg * inv + 127u) / 255u);
                uint32_t g = std::min(255u, pg + (bg * inv + 127u) / 255u);
                uint32_t b = std::min(255u, pb + (bg * inv + 127u) / 255u);
                raw.push_back(static_cast<uint8_t>(r));
                raw.push_back(static_cast<uint8_t>(g));
                raw.push_back(static_cast<uint8_t>(b));
                raw.push_back(255);
            } else {
                uint32_t r = (pa > 0) ? std::min(255u, (pr * 255u + pa / 2) / pa) : 0u;
                uint32_t g = (pa > 0) ? std::min(255u, (pg * 255u + pa / 2) / pa) : 0u;
                uint32_t b = (pa > 0) ? std::min(255u, (pb * 255u + pa / 2) / pa) : 0u;
                raw.push_back(static_cast<uint8_t>(r));
                raw.push_back(static_cast<uint8_t>(g));
                raw.push_back(static_cast<uint8_t>(b));
                raw.push_back(static_cast<uint8_t>(pa));
            }
        }
    }

    // Wrap raw in zlib stored blocks (no compression, 100% valid PNG)
    std::vector<uint8_t> zdata;
    zdata.push_back(0x78);
    zdata.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t blk = std::min<size_t>(65535, raw.size() - pos);
        bool finalBlk = (pos + blk == raw.size());
        zdata.push_back(finalBlk ? 0x01 : 0x00);
        uint16_t len = static_cast<uint16_t>(blk);
        uint16_t nlen = static_cast<uint16_t>(~len);
        zdata.push_back(static_cast<uint8_t>(len & 0xFF));
        zdata.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        zdata.push_back(static_cast<uint8_t>(nlen & 0xFF));
        zdata.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFF));
        zdata.insert(zdata.end(), raw.begin() + pos, raw.begin() + pos + blk);
        pos += blk;
    }
    // Adler32
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t v : raw) {
        s1 = (s1 + v) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    writeBE32(zdata, (s2 << 16) | s1);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    std::vector<uint8_t> ihdr;
    writeBE32(ihdr, static_cast<uint32_t>(w));
    writeBE32(ihdr, static_cast<uint32_t>(h));
    ihdr.push_back(8); ihdr.push_back(6); ihdr.push_back(0); ihdr.push_back(0); ihdr.push_back(0);
    pushChunk(png, "IHDR", ihdr);
    pushChunk(png, "IDAT", zdata);
    pushChunk(png, "IEND", {});

    FILE* fp = nullptr;
    if (_wfopen_s(&fp, path.c_str(), L"wb") != 0 || !fp) return false;
    bool ok = (std::fwrite(png.data(), 1, png.size(), fp) == png.size());
    std::fclose(fp);
    return ok;
}

// Tiny moving click-through layered sprite window (pure CPU DIB + UpdateLayeredWindow, 0 VRAM).
class LayeredSprite {
public:
    ~LayeredSprite() { destroy(); }

    bool create(HINSTANCE hInst, const wchar_t* className) {
        DWORD ex = WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST;
        hwnd_ = CreateWindowExW(ex, className, L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);
        return hwnd_ != nullptr;
    }

    void ensureSize(int w, int h) {
        if (w == w_ && h == h_ && bits_ != nullptr) return;
        releaseSurface();
        w_ = w;
        h_ = h;
        HDC scr = GetDC(nullptr);
        memDC_ = CreateCompatibleDC(scr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h; // top-down
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* ptr = nullptr;
        dib_ = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &ptr, nullptr, 0);
        ReleaseDC(nullptr, scr);
        if (memDC_ && dib_ && ptr) {
            oldBmp_ = SelectObject(memDC_, dib_);
            bits_ = static_cast<uint32_t*>(ptr);
            canvas_.resize(w, h, bits_);
        }
    }

    void releaseSurface() {
        if (memDC_ && oldBmp_) {
            SelectObject(memDC_, oldBmp_);
            oldBmp_ = nullptr;
        }
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
        if (memDC_) { DeleteDC(memDC_); memDC_ = nullptr; }
        bits_ = nullptr;
        w_ = h_ = 0;
        canvas_.resize(0, 0, nullptr);
    }

    void destroy() {
        releaseSurface();
        if (hwnd_) { DestroyWindow(hwnd_); hwnd_ = nullptr; }
    }

    void show() {
        if (hwnd_ && !visible_) {
            ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
            visible_ = true;
        }
    }

    void hide(bool freeBuffers = false) {
        if (hwnd_ && visible_) {
            ShowWindow(hwnd_, SW_HIDE);
            visible_ = false;
        }
        if (freeBuffers) releaseSurface();
    }

    bool setExcludeFromCapture(bool exclude) {
        if (!hwnd_) return false;
        DWORD target = exclude ? kWdaExcludeFromCapture : kWdaNone;
        return SetWindowDisplayAffinity(hwnd_, target) != FALSE;
    }

    bool isCoveredByOtherTopmost(HWND ignoreSibling = nullptr) const {
        if (!hwnd_ || !visible_) return false;
        for (HWND prev = GetWindow(hwnd_, GW_HWNDPREV); prev; prev = GetWindow(prev, GW_HWNDPREV)) {
            if (prev == ignoreSibling || !IsWindowVisible(prev)) continue;
            if (GetWindowLongPtrW(prev, GWL_EXSTYLE) & WS_EX_TOPMOST) {
                return true;
            }
        }
        return false;
    }

    void ensureTopmost(HWND ignoreSibling = nullptr) {
        if (isCoveredByOtherTopmost(ignoreSibling)) {
            SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }

    void placeBehind(HWND frontHwnd) {
        if (hwnd_ && frontHwnd && visible_) {
            SetWindowPos(hwnd_, frontHwnd, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
    }

    bool present(int screenX, int screenY, uint8_t alpha = 255) {
        if (!hwnd_ || !memDC_ || !bits_) return false;
        show();
        POINT ptDst{screenX, screenY};
        POINT ptSrc{0, 0};
        SIZE sz{w_, h_};
        BLENDFUNCTION bf{};
        bf.BlendOp = AC_SRC_OVER;
        bf.SourceConstantAlpha = alpha;
        bf.AlphaFormat = AC_SRC_ALPHA;
        return UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &sz, memDC_, &ptSrc, 0, &bf, ULW_ALPHA) != FALSE;
    }

    HWND hwnd() const { return hwnd_; }
    int width() const { return w_; }
    int height() const { return h_; }
    uint32_t* bits() const { return bits_; }
    cat::Canvas2D& canvas() { return canvas_; }
    bool visible() const { return visible_; }

private:
    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint32_t* bits_ = nullptr;
    int w_ = 0, h_ = 0;
    bool visible_ = false;
    cat::Canvas2D canvas_;
};

// Lock-free SPSC ring for WH_MOUSE_LL events so the mouse hook never allocates or blocks
struct MouseEventItem {
    UINT msg;
    POINT pt;
    int delta;
};

struct MouseRing {
    static constexpr size_t CAP = 64;
    MouseEventItem items[CAP]{};
    std::atomic<size_t> head{0};
    std::atomic<size_t> tail{0};

    bool push(const MouseEventItem& it) {
        size_t h = head.load(std::memory_order_relaxed);
        size_t next = (h + 1) % CAP;
        if (next == tail.load(std::memory_order_acquire)) return false;
        items[h] = it;
        head.store(next, std::memory_order_release);
        return true;
    }

    bool pop(MouseEventItem& out) {
        size_t t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) return false;
        out = items[t];
        tail.store((t + 1) % CAP, std::memory_order_release);
        return true;
    }
};

// Detects whether a window is a true fullscreen / borderless-fullscreen app (not desktop/taskbar/normal maximized window).
bool isWindowFullscreen(HWND fg) {
    if (!fg || !IsWindowVisible(fg) || IsIconic(fg)) return false;

    wchar_t cls[128]{};
    int cn = GetClassNameW(fg, cls, static_cast<int>(std::size(cls)));
    if (cn > 0) {
        if (wcscmp(cls, L"Progman") == 0 ||
            wcscmp(cls, L"WorkerW") == 0 ||
            wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
            wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 ||
            wcscmp(cls, L"CatCursorMsgWnd") == 0 ||
            wcscmp(cls, L"CatCursorSpriteWnd") == 0 ||
            wcscmp(cls, L"CatCursorLiquidGlassMenu") == 0) {
            return false;
        }
    }

    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoW(mon, &mi)) return false;

    RECT wr{};
    if (!GetWindowRect(fg, &wr)) return false;

    const RECT& m = mi.rcMonitor;
    const RECT& w = mi.rcWork;
    bool coversMonitor = (wr.left <= m.left + 2 && wr.top <= m.top + 2 &&
                          wr.right >= m.right - 2 && wr.bottom >= m.bottom - 2);
    if (!coversMonitor) return false;

    // If taskbar is auto-hidden (rcWork == rcMonitor), exclude regular captioned maximized windows
    bool workEqualsMon = (w.left == m.left && w.top == m.top && w.right == m.right && w.bottom == m.bottom);
    if (workEqualsMon) {
        LONG style = GetWindowLongW(fg, GWL_STYLE);
        if ((style & WS_CAPTION) == WS_CAPTION) return false;
    }
    return true;
}

bool isFullscreenOrGameActive() {
    QUERY_USER_NOTIFICATION_STATE quns = QUNS_ACCEPTS_NOTIFICATIONS;
    if (SUCCEEDED(SHQueryUserNotificationState(&quns))) {
        if (quns == QUNS_RUNNING_D3D_FULL_SCREEN || quns == QUNS_NOT_PRESENT) {
            return true;
        }
    }
    return isWindowFullscreen(GetForegroundWindow());
}

// Respect Windows "Primary mouse button = Right" (left-handed / SM_SWAPBUTTON):
// WH_MOUSE_LL delivers logical WM_LBUTTONDOWN/UP, whereas GetAsyncKeyState(VK_LBUTTON)
// always queries the *physical* left button!
int primaryMouseVk() {
    return GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
}

bool isPrimaryMouseButtonDown() {
    return (GetAsyncKeyState(primaryMouseVk()) & 0x8000) != 0;
}

// Fast O(1) check whether the OS cursor is currently Wait (IDC_WAIT) or AppStarting (IDC_APPSTARTING).
// Works across both native and custom SetSystemCursor modes because each slot keeps its own unique HCURSOR!
bool isSystemBusyCursor() {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) return false;
    HCURSOR hWait = LoadCursorW(nullptr, IDC_WAIT);
    HCURSOR hApp  = LoadCursorW(nullptr, IDC_APPSTARTING);
    return (ci.hCursor == hWait || ci.hCursor == hApp);
}

// Inspects a single app-defined custom HCURSOR bitmap (supports both 32-bit alpha/masked color cursors
// and classic 1-bit monochrome AND/XOR cursors used by Microsoft Excel & WPS Spreadsheets).
// Always releases all temporary GDI objects before returning (0 handle leaks).
bool inspectCustomWinCursorAsText(HCURSOR hCur) {
    if (!hCur) return false;
    ICONINFO ii{};
    if (!GetIconInfo(hCur, &ii)) return false;

    bool isMatch = false;
    HDC hdc = GetDC(nullptr);
    if (hdc) {
        if (ii.hbmColor) {
            BITMAP bm{};
            if (GetObjectW(ii.hbmColor, sizeof(bm), &bm) && bm.bmWidth >= 8 && bm.bmHeight >= 8 &&
                bm.bmWidth <= 128 && bm.bmHeight <= 128) {
                int w = bm.bmWidth;
                int h = bm.bmHeight;
                std::vector<uint32_t> px(static_cast<size_t>(w) * h, 0u);
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = -h; // top-down
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                if (GetDIBits(hdc, ii.hbmColor, 0, static_cast<UINT>(h), px.data(), &bi, DIB_RGB_COLORS)) {
                    uint32_t maxA = 0, minA = 255;
                    for (uint32_t p : px) {
                        uint32_t a = (p >> 24) & 0xFFu;
                        if (a > maxA) maxA = a;
                        if (a < minA) minA = a;
                    }
                    if ((maxA == 0 || minA == 255) && ii.hbmMask) {
                        // Non-alpha / opaque-alpha color cursor (or non-32bpp DDB): transparency lives in 1-bit AND mask.
                        BITMAP mbm{};
                        if (GetObjectW(ii.hbmMask, sizeof(mbm), &mbm) && mbm.bmWidth == w && mbm.bmHeight == h) {
                            BITMAPINFO mbi{};
                            mbi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                            mbi.bmiHeader.biWidth = w;
                            mbi.bmiHeader.biHeight = -h;
                            mbi.bmiHeader.biPlanes = 1;
                            mbi.bmiHeader.biBitCount = 32;
                            mbi.bmiHeader.biCompression = BI_RGB;
                            std::vector<uint32_t> mpx(static_cast<size_t>(w) * h, 0u);
                            if (GetDIBits(hdc, ii.hbmMask, 0, static_cast<UINT>(h), mpx.data(), &mbi, DIB_RGB_COLORS)) {
                                for (size_t i = 0; i < px.size(); ++i) {
                                    bool andBit = (mpx[i] & 0xFFFFFFu) != 0u;
                                    uint32_t rgb = px[i] & 0x00FFFFFFu;
                                    if (andBit && rgb == 0u) {
                                        px[i] = 0u; // transparent
                                    } else if (andBit) {
                                        px[i] = 0xFF808080u; // XOR-inverted visible pixel
                                    } else {
                                        px[i] = 0xFF000000u | rgb; // opaque color pixel
                                    }
                                }
                            }
                        }
                    }
                    isMatch = cat::isTextOrSpreadsheetCursorPixels(
                        px.data(), w, h, static_cast<double>(ii.xHotspot), static_cast<double>(ii.yHotspot));
                }
            }
        } else if (ii.hbmMask) {
            // Classic 1-bit monochrome cursor: hbmMask height is 2*h (top half = AND mask, bottom half = XOR mask).
            BITMAP bm{};
            if (GetObjectW(ii.hbmMask, sizeof(bm), &bm) && bm.bmWidth >= 8 && bm.bmHeight >= 16 &&
                (bm.bmHeight % 2) == 0 && bm.bmWidth <= 128 && (bm.bmHeight / 2) <= 128) {
                int w = bm.bmWidth;
                int fullH = bm.bmHeight;
                int h = fullH / 2;
                std::vector<uint32_t> raw(static_cast<size_t>(w) * fullH, 0u);
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = w;
                bi.bmiHeader.biHeight = -fullH; // top-down: [0..h-1]=AND, [h..2h-1]=XOR
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                if (GetDIBits(hdc, ii.hbmMask, 0, static_cast<UINT>(fullH), raw.data(), &bi, DIB_RGB_COLORS)) {
                    std::vector<uint32_t> px(static_cast<size_t>(w) * h, 0u);
                    for (int y = 0; y < h; ++y) {
                        for (int x = 0; x < w; ++x) {
                            bool andBit = (raw[static_cast<size_t>(y) * w + x] & 0xFFFFFFu) != 0u;
                            bool xorBit = (raw[static_cast<size_t>(y + h) * w + x] & 0xFFFFFFu) != 0u;
                            if (andBit && !xorBit) {
                                px[static_cast<size_t>(y) * w + x] = 0u; // transparent
                            } else if (!andBit && xorBit) {
                                px[static_cast<size_t>(y) * w + x] = 0xFFFFFFFFu; // solid white
                            } else if (!andBit && !xorBit) {
                                px[static_cast<size_t>(y) * w + x] = 0xFF000000u; // solid black
                            } else {
                                px[static_cast<size_t>(y) * w + x] = 0xFF808080u; // XOR invert (classic I-beam / cross)
                            }
                        }
                    }
                    isMatch = cat::isTextOrSpreadsheetCursorPixels(
                        px.data(), w, h, static_cast<double>(ii.xHotspot), static_cast<double>(ii.yHotspot));
                }
            }
        }
        ReleaseDC(nullptr, hdc);
    }

    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask)  DeleteObject(ii.hbmMask);
    return isMatch;
}

// Fast O(1) check whether the OS cursor is a text I-beam, system crosshair, or app-defined
// spreadsheet '+' / custom I-beam cursor (Microsoft Excel, WPS Spreadsheets/Writer, LibreOffice Calc, Qt, Electron).
// Also preserves text state while Windows' default "Hide pointer while typing" temporarily clears CURSOR_SHOWING.
bool isSystemTextCursor(bool typingActive = false) {
    CURSORINFO ci{};
    ci.cbSize = sizeof(ci);
    if (!GetCursorInfo(&ci) || !ci.hCursor) return false;
    if (!(ci.flags & CURSOR_SHOWING) && !typingActive) return false;

    HCURSOR hCur = ci.hCursor;
    struct StdCursors {
        HCURSOR ibeam, cross;
        HCURSOR nonText[12];
    };
    static const StdCursors stdCur = {
        LoadCursorW(nullptr, IDC_IBEAM),
        LoadCursorW(nullptr, IDC_CROSS),
        {
            LoadCursorW(nullptr, IDC_ARROW),
            LoadCursorW(nullptr, IDC_HAND),
            LoadCursorW(nullptr, IDC_WAIT),
            LoadCursorW(nullptr, IDC_APPSTARTING),
            LoadCursorW(nullptr, IDC_NO),
            LoadCursorW(nullptr, IDC_HELP),
            LoadCursorW(nullptr, IDC_UPARROW),
            LoadCursorW(nullptr, IDC_SIZEALL),
            LoadCursorW(nullptr, IDC_SIZENS),
            LoadCursorW(nullptr, IDC_SIZEWE),
            LoadCursorW(nullptr, IDC_SIZENWSE),
            LoadCursorW(nullptr, IDC_SIZENESW),
        }
    };
    static HCURSOR lastCustomCur = nullptr;
    static bool lastCustomResult = false;

    if (hCur == stdCur.ibeam || hCur == stdCur.cross) {
        lastCustomCur = nullptr;
        return true;
    }
    // Fast reject all standard non-text system cursors (0 GDI calls on 99% of desktop cursors;
    // also resets custom cache so destroyed/reused custom HCURSOR handles can never go stale).
    for (HCURSOR stdNon : stdCur.nonText) {
        if (hCur == stdNon) {
            lastCustomCur = nullptr;
            return false;
        }
    }

    // O(1) 1-entry cache for app-defined custom HCURSOR handles (Excel/WPS '+' & Qt I-beam).
    if (hCur == lastCustomCur) return lastCustomResult;
    lastCustomCur = hCur;
    lastCustomResult = inspectCustomWinCursorAsText(hCur);
    return lastCustomResult;
}

struct WinImeRect {
    bool visible = false;
    HWND hwnd = nullptr;
    RECT rc{};
};

// Lightweight check for visible 3rd-party / TSF IME candidate windows on Windows (only called while typing).
WinImeRect findVisibleImeCandidateRect() {
    struct Ctx { WinImeRect res; } ctx{};
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<Ctx*>(lp);
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
        RECT r{};
        if (!GetWindowRect(hwnd, &r)) return TRUE;
        int w = r.right - r.left;
        int h = r.bottom - r.top;
        if (w < 28 || h < 16 || w > 1800 || h > 640) return TRUE;

        wchar_t cls[128]{};
        int n = GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
        if (n <= 0) return TRUE;
        bool isIme = (wcsstr(cls, L"Candidate") != nullptr ||
                      wcsstr(cls, L"SoPY_Comp") != nullptr ||
                      wcsstr(cls, L"WeType") != nullptr ||
                      wcsstr(cls, L"Weasel") != nullptr ||
                      wcsstr(cls, L"iFlyIME") != nullptr ||
                      wcsstr(cls, L"QQPinyin") != nullptr ||
                      wcsstr(cls, L"BaiduIME") != nullptr ||
                      wcsstr(cls, L"MSCTFIME") != nullptr);
        if (isIme) {
            c->res.visible = true;
            c->res.hwnd = hwnd;
            c->res.rc = r;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.res;
}

inline bool rectsOverlapPad(const RECT& a, const RECT& b, int pad) {
    return (a.left - pad < b.right) && (a.right + pad > b.left) &&
           (a.top - pad < b.bottom) && (a.bottom + pad > b.top);
}

// True when Windows is inside a modal window resize/move loop (zero cross-process messages!)
bool isWindowMoveSizeActive() {
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    return GetGUIThreadInfo(0, &gti) && ((gti.flags & GUI_INMOVESIZE) != 0);
}

// Fast 12ms-timeout hit-test to recognize grabbing a window resize border right at WM_LBUTTONDOWN
bool isWindowResizeBorderOrigin(POINT pt) {
    HWND hit = WindowFromPoint(pt);
    if (!hit) return false;
    HWND root = GetAncestor(hit, GA_ROOT);
    if (!root) root = hit;
    DWORD_PTR res = 0;
    if (SendMessageTimeoutW(root, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y),
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 12, &res) != 0) {
        if (res >= HTLEFT && res <= HTBOTTOMRIGHT) return true;
    }
    return false;
}

// True ONLY when Windows is actively performing a real OLE/Shell drag (never triggers on blank-area marquee selection).
bool isActiveFileDrag() {
    HWND h = FindWindowW(L"SysDragImage", nullptr);
    if (h != nullptr && IsWindowVisible(h)) return true;

    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (GetGUIThreadInfo(0, &gti) && gti.hwndCapture) {
        wchar_t cls[128]{};
        if (GetClassNameW(gti.hwndCapture, cls, static_cast<int>(std::size(cls))) > 0) {
            if (wcscmp(cls, L"CLIPBRDWNDCLASS") == 0 ||
                wcscmp(cls, L"OleMainThreadWndClass") == 0) {
                return true;
            }
        }
    }
    return false;
}

// Detects whether a drag started inside Desktop / Explorer / file dialog / common file manager list areas
bool isFileDragOrigin(POINT pt) {
    HWND hit = WindowFromPoint(pt);
    if (!hit) return false;
    HWND root = GetAncestor(hit, GA_ROOT);
    wchar_t clsHit[128]{};
    wchar_t clsRoot[128]{};
    GetClassNameW(hit, clsHit, static_cast<int>(std::size(clsHit)));
    if (root) GetClassNameW(root, clsRoot, static_cast<int>(std::size(clsRoot)));

    // Desktop icon surface
    if (wcscmp(clsRoot, L"Progman") == 0 || wcscmp(clsRoot, L"WorkerW") == 0) {
        return true;
    }
    // Windows Explorer (Win10 + Win11 XAML tabs) & standard file open/save dialog file views
    bool explorerRoot = (wcscmp(clsRoot, L"CabinetWClass") == 0 ||
                         wcscmp(clsRoot, L"ExploreWClass") == 0 ||
                         wcscmp(clsRoot, L"#32770") == 0);
    if (explorerRoot) {
        if (wcscmp(clsHit, L"DirectUIHWND") == 0 ||
            wcscmp(clsHit, L"SysListView32") == 0 ||
            wcscmp(clsHit, L"SysTreeView32") == 0 ||
            wcscmp(clsHit, L"UIItemsView") == 0) {
            return true;
        }
        // Win11 Explorer XAML content host (exclude top title/tab bar so window dragging still feels normal)
        if (root && (wcscmp(clsHit, L"Microsoft.UI.Content.DesktopChildSiteBridge") == 0 ||
                     wcscmp(clsHit, L"Windows.UI.Input.InputSite.WindowClass") == 0)) {
            RECT rr{};
            if (GetWindowRect(root, &rr) && pt.y >= rr.top + 60) {
                return true;
            }
        }
    }
    // Popular third-party file managers
    if (wcscmp(clsRoot, L"TTOTAL_CMD") == 0 ||
        wcscmp(clsRoot, L"dopus.lister") == 0 ||
        wcscmp(clsRoot, L"EVERYTHING") == 0) {
        return true;
    }
    return false;
}

// Lightweight on-demand GitHub Releases check (dynamically loads winhttp.dll ONLY when clicked,
// reads 302 Location redirect header with 0 API rate-limit & 0 JSON parsing, then unloads winhttp.dll).
struct UpdateCheckOutcome {
    bool reached = false;
    std::string latestTag;
    std::string releaseUrl;
};

UpdateCheckOutcome queryLatestReleaseWinHttp() {
    UpdateCheckOutcome out;
    out.releaseUrl = cat::kReleasesLatestUrl;

    HMODULE hMod = LoadLibraryW(L"winhttp.dll");
    if (!hMod) return out;

    using OpenFn    = HINTERNET(WINAPI*)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
    using TimeoutFn = BOOL(WINAPI*)(HINTERNET, int, int, int, int);
    using ConnFn    = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, INTERNET_PORT, DWORD);
    using ReqFn     = HINTERNET(WINAPI*)(HINTERNET, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR*, DWORD);
    using SetOptFn  = BOOL(WINAPI*)(HINTERNET, DWORD, LPVOID, DWORD);
    using SendFn    = BOOL(WINAPI*)(HINTERNET, LPCWSTR, DWORD, LPVOID, DWORD, DWORD, DWORD_PTR);
    using RecvFn    = BOOL(WINAPI*)(HINTERNET, LPVOID);
    using QryHdrFn  = BOOL(WINAPI*)(HINTERNET, DWORD, LPCWSTR, LPVOID, LPDWORD, LPDWORD);
    using CloseFn   = BOOL(WINAPI*)(HINTERNET);

    auto pOpen    = reinterpret_cast<OpenFn>(GetProcAddress(hMod, "WinHttpOpen"));
    auto pTimeout = reinterpret_cast<TimeoutFn>(GetProcAddress(hMod, "WinHttpSetTimeouts"));
    auto pConn    = reinterpret_cast<ConnFn>(GetProcAddress(hMod, "WinHttpConnect"));
    auto pReq     = reinterpret_cast<ReqFn>(GetProcAddress(hMod, "WinHttpOpenRequest"));
    auto pSetOpt  = reinterpret_cast<SetOptFn>(GetProcAddress(hMod, "WinHttpSetOption"));
    auto pSend    = reinterpret_cast<SendFn>(GetProcAddress(hMod, "WinHttpSendRequest"));
    auto pRecv    = reinterpret_cast<RecvFn>(GetProcAddress(hMod, "WinHttpReceiveResponse"));
    auto pQryHdr  = reinterpret_cast<QryHdrFn>(GetProcAddress(hMod, "WinHttpQueryHeaders"));
    auto pClose   = reinterpret_cast<CloseFn>(GetProcAddress(hMod, "WinHttpCloseHandle"));

    if (pOpen && pConn && pReq && pSetOpt && pSend && pRecv && pQryHdr && pClose) {
        HINTERNET hSess = pOpen(L"CatCursor-Updater/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!hSess) {
            hSess = pOpen(L"CatCursor-Updater/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        }
        if (hSess) {
            if (pTimeout) pTimeout(hSess, 5000, 5000, 5000, 5000);
            DWORD protos = 0x00000800u | 0x00002000u; // TLS 1.2 + TLS 1.3
            if (!pSetOpt(hSess, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos))) {
                protos = 0x00000800u; // TLS 1.2 fallback (Win7/Win8/early Win10)
                pSetOpt(hSess, WINHTTP_OPTION_SECURE_PROTOCOLS, &protos, sizeof(protos));
            }
            HINTERNET hConn = pConn(hSess, L"github.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
            if (hConn) {
                HINTERNET hReq = pReq(hConn, L"HEAD", L"/Nemo-TuTu/CatCursor-Native/releases/latest",
                                      nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
                if (hReq) {
                    DWORD disableRedir = WINHTTP_DISABLE_REDIRECTS;
                    pSetOpt(hReq, WINHTTP_OPTION_DISABLE_FEATURE, &disableRedir, sizeof(disableRedir));
                    if (pSend(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                        pRecv(hReq, nullptr)) {
                        wchar_t locW[512]{};
                        DWORD locBytes = sizeof(locW) - sizeof(wchar_t);
                        if (pQryHdr(hReq, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX,
                                    locW, &locBytes, WINHTTP_NO_HEADER_INDEX)) {
                            std::string loc;
                            loc.reserve(locBytes / sizeof(wchar_t));
                            for (size_t i = 0; locW[i] != L'\0'; ++i) {
                                if (locW[i] < 128) loc.push_back(static_cast<char>(locW[i]));
                            }
                            std::string tag = cat::extractTagFromReleaseUrl(loc);
                            if (!tag.empty()) {
                                out.reached = true;
                                out.latestTag = tag;
                                out.releaseUrl = loc;
                            }
                        }
                    }
                    pClose(hReq);
                }
                pClose(hConn);
            }
            pClose(hSess);
        }
    }
    FreeLibrary(hMod);
    return out;
}

struct App* g_app = nullptr;

// Ajout Lazuli : « --lazuli <pid> » = pas d'icône à part, et le chat se ferme avec Lazuli (même s'il plante).
DWORD g_lazuliPid = 0;
DWORD WINAPI lazuliWatcherProc(LPVOID param) {
    if (HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, g_lazuliPid)) {
        WaitForSingleObject(p, INFINITE);
        CloseHandle(p);
        PostMessageW(static_cast<HWND>(param), WM_CLOSE, 0, 0);
    }
    return 0;
}

struct App {
    HINSTANCE hInst = nullptr;
    HWND msgHwnd = nullptr;
    HANDLE hookThread = nullptr;
    DWORD hookThreadId = 0;
    std::atomic<bool> hookActive{false};
    std::atomic<bool> inLowPowerTier{false};
    std::atomic<bool> wakeSignaled{false};
    HANDLE activeEvent = nullptr;
    HANDLE guardProc = nullptr;
    HANDLE guardWaitThread = nullptr;
    HANDLE waitTimer = nullptr;
    UINT taskbarCreatedMsg = 0;

    cat::RasterScratch sharedScratch;
    LayeredSprite catWin;
    LayeredSprite yarnWin;
    const wchar_t* spriteClassName = L"CatCursorSpriteWnd";

    // Lazy 6-slot screen-anchored walking pawprint pool (0 extra HWNDs/RAM when disabled, ~40 KB peak while walking)
    struct PawprintSlot {
        LayeredSprite win;
        bool active = false;
        double bornMs = 0.0;
        int physX = 0, physY = 0;
        uint8_t lastAlpha = 0;
    };
    static constexpr int PAW_POOL_SIZE = 6;
    static constexpr double PAW_LIFE_MS = 1450.0;
    PawprintSlot pawPool[PAW_POOL_SIZE]{};
    int pawNextIdx = 0;

    cat::CatRig rig;
    std::unique_ptr<cat::CatController> ctrl;
    cat::YarnBall yarn;

    MouseRing mouseRing;

    // Settings
    cat::CatCoat coat = cat::CatCoat::Calico;
    int sizeVal = 78; // 55, 78, 116
    int opacityPct = 100; // 20..100 continuous global opacity ceiling
    int fpsCap = 0;   // 0 = auto (up to monitor Hz, adaptive 30Hz calm), 60, 30
    int followSpeed = cat::kFollowSpeedDefault; // 50..300 (0.5x..3.0x continuous) or 2=Classic (v1.0.0)
    std::atomic<bool> updateCheckRunning{false};
    cat::CursorStyle cursorStyle = cat::CursorStyle::CatnipWand;
    YarnMode yarnMode = YarnMode::HideOnFileDrag;
    LangMode langMode = LangMode::Auto;
    bool autoPauseFullscreen = true;
    bool hideFromCapture = false;
    bool funAnimations = true;
    bool showPawPads = true;    // default ON; toggleable in Settings
    bool showPawprints = false; // default OFF; toggleable in Settings
    bool fadeOnTextSelect = true;
    bool pauseHotkeyEnabled = false; // default OFF; user opts in under Behavior & Follow
    bool pauseHotkeyActive = false;
    bool hotkeyRegistered = false;
    bool hotkeyRecording = false;
    cat::HotkeySpec pauseHotkey = cat::kDefaultPauseHotkey;
    bool userPaused = false;
    bool autoPaused = false;
    bool suspended = false;
    bool closing = false;
    bool drawn = false;
    bool cursorFaulted = false;
    bool exitWarningShown = false;
    mutable bool prefsWarned = false;
    bool selfTest = false;
    bool clipListening = false;

    // Monitor state
    HMONITOR curMon = nullptr;
    RECT monRect{};
    RECT workRect{};
    double dpiScale = 1.0;
    double viewW = 1920.0, viewH = 1080.0;
    int monHz = 60;
    double lastBusyPollMs = 0.0;
    double busySinceMs = 0.0;
    double lastTextPollMs = 0.0;
    double textHoverSinceMs = 0.0;
    double textLeftSinceMs = 0.0;
    bool textHoverActive = false;
    bool typingActive = false;
    std::atomic<DWORD> lastMouseInputTick{0};
    WinImeRect activeIme{};
    double catAlpha = 255.0;
    double catAlphaTarget = 255.0;
    bool prevCtrlCopyDown = false;
    bool prevCtrlPasteDown = false;

    // Pointer / drag state
    bool hasOrigin = false;
    POINT dragOrigin{};
    double dragDownMs = 0.0;
    bool dragSeenAsyncDown = false;
    bool dragFromHook = false;
    bool prevAsyncPrimaryDown = false;
    int selfTestPrimaryDown = -1; // -1=default(up in selfTest), 0=up, 1=down
    bool dragOriginIsFileArea = false;
    bool dragOriginIsResizeBorder = false;
    bool dragOriginIsText = false;
    bool textSelecting = false;
    bool suppressYarnThisDrag = false;
    bool hasPrevPt = false;
    POINT prevPt{};
    bool dragging = false;
    bool fileDragging = false;
    bool filePushGrabbed = false;
    bool resizeDragging = false;
    bool resizeTugGrabbed = false;
    bool yarnActive = false;
    bool yarnHeld = false;
    bool yarnGrabbed = false;
    int yarnZState = 0; // 0=unsynced, 1=yarn behind cat, 2=yarn in front of cat
    double yarnReleasedMs = 0.0;
    double yarnGripTime = 0.0;

    // 2D elastic wand bend spring state (sways smoothly with cursor movement!)
    bool wandInited = false;
    double wandLastDipX = 0.0, wandLastDipY = 0.0;
    double wandSmVx = 0.0, wandSmVy = 0.0;
    double wandBx = 0.0, wandBy = 0.0;
    double wandBvx = 0.0, wandBvy = 0.0;
    int wandQx = 0, wandQy = 0;
    double wandLastSwapMs = 0.0;

    // Timing & FPS stats
    double lastTickMs = 0.0;
    double lastMoveMs = 0.0;
    double fpsStartMs = 0.0;
    int fpsFrames = 0;
    double fpsWorstMs = 0.0;
    double avgRenderMs = 2.0;
    double lastTopmostMs = 0.0;
    int lastTargetHz_ = 60;

    // Tray
    NOTIFYICONDATAW nid{};
    bool trayAdded = false;
    cat::LiquidGlassMenu trayMenu;
    POINT lastMenuAnchor{};
    bool hasLastMenuAnchor = false;

    bool useEnglish() const {
        return (langMode == LangMode::En) || (langMode == LangMode::Auto && !isSystemChinese());
    }

    const wchar_t* trayTipRunning() const { return useEnglish() ? L"CatCursor" : L"猫猫光标"; }
    const wchar_t* trayTipPaused() const  { return useEnglish() ? L"CatCursor · Paused" : L"猫猫光标 · 已暂停"; }
    const wchar_t* trayTipSilent() const  { return useEnglish() ? L"CatCursor · Fullscreen Silent" : L"猫猫光标 · 全屏自动静默中"; }
    const wchar_t* trayTipCursorFault() const {
        return useEnglish() ? L"CatCursor · Cursor error, double-click tray"
                            : L"猫猫光标 · 光标操作失败，双击托盘重试";
    }
    const wchar_t* trayTipPresentFault() const {
        return useEnglish() ? L"CatCursor · Display failed, paused (double-click tray)"
                            : L"猫猫光标 · 画面呈现失败，已暂停（双击托盘重试）";
    }
    const wchar_t* trayTipHookFault() const {
        return useEnglish() ? L"CatCursor · Mouse hook failed, paused (double-click tray)"
                            : L"猫猫光标 · 鼠标钩子安装失败，已暂停（双击托盘重试）";
    }

    std::wstring prefsPath() const { return getExeDir() + L"\\preferences.txt"; }

    static cat::CatCoat parseCoatName(const std::string& raw) {
        std::string c = raw;
        // Strip UTF-8 BOM and surrounding whitespace/CR
        if (c.size() >= 3 && static_cast<unsigned char>(c[0]) == 0xEF &&
            static_cast<unsigned char>(c[1]) == 0xBB && static_cast<unsigned char>(c[2]) == 0xBF) {
            c.erase(0, 3);
        }
        while (!c.empty() && (c.back() == '\r' || c.back() == ' ' || c.back() == '\t')) c.pop_back();
        while (!c.empty() && (c.front() == ' ' || c.front() == '\t')) c.erase(c.begin());
        if (c == "orange")   return cat::CatCoat::Orange;
        if (c == "black")    return cat::CatCoat::Black;
        if (c == "jianzhou") return cat::CatCoat::Jianzhou;
        if (c == "custom")   return cat::CatCoat::Custom;
        return cat::CatCoat::Calico;
    }

    const char* coatNameStr() const {
        return (coat == cat::CatCoat::Orange)   ? "orange"
             : (coat == cat::CatCoat::Black)    ? "black"
             : (coat == cat::CatCoat::Jianzhou) ? "jianzhou"
             : (coat == cat::CatCoat::Custom)   ? "custom"
                                                : "calico";
    }

    bool loadPrefsFromFile(const std::wstring& path) {
        std::ifstream f{std::filesystem::path(path)};
        if (!f) return false;
        std::string c;
        int s = 0;
        if (!std::getline(f, c) || !(f >> s)) return false;
        if (s >= 40 && s <= 160) {
            coat = parseCoatName(c);
            sizeVal = s;
        }
        int fc = 0;
        if (f >> fc && (fc == 0 || fc == 30 || fc == 60)) {
            fpsCap = fc;
        }
        int cs = 0;
        if (f >> cs && (cs >= 0 && cs <= 4)) {
            // Migrate deprecated CatnipWandStatic (2) cleanly to CatnipWand (0)
            cursorStyle = (cs == 2) ? cat::CursorStyle::CatnipWand : static_cast<cat::CursorStyle>(cs);
        }
        int af = 1;
        if (f >> af && (af == 0 || af == 1)) {
            autoPauseFullscreen = (af != 0);
        }
        int ym = 0;
        if (f >> ym && (ym >= 0 && ym <= 2)) {
            yarnMode = static_cast<YarnMode>(ym);
        }
        int hc = 0;
        if (f >> hc && (hc == 0 || hc == 1)) {
            hideFromCapture = (hc != 0);
        }
        int fa = 1;
        if (f >> fa && (fa == 0 || fa == 1)) {
            funAnimations = (fa != 0);
        }
        int tf = 1;
        if (f >> tf && (tf == 0 || tf == 1)) {
            fadeOnTextSelect = (tf != 0);
        }
        int lm = 0;
        if (f >> lm && (lm >= 0 && lm <= 2)) {
            langMode = static_cast<LangMode>(lm);
        }
        int op = 100;
        if (f >> op && (op >= 20 && op <= 100)) {
            opacityPct = op;
        }
        int fs = cat::kFollowSpeedDefault;
        if (f >> fs && (fs == 0 || fs == 1 || fs == cat::kFollowSpeedClassic ||
                        (fs >= cat::kFollowSpeedMinPct && fs <= cat::kFollowSpeedMaxPct))) {
            followSpeed = cat::normalizeFollowSpeed(fs);
        }
        int sp = 0;
        if (f >> sp && (sp == 0 || sp == 1)) {
            showPawprints = (sp != 0);
        }
        int pp = 1;
        if (f >> pp && (pp == 0 || pp == 1)) {
            showPawPads = (pp != 0);
        }
        long long hkRaw = 0;
        if (f >> hkRaw) {
            cat::parseStoredHotkey(hkRaw, pauseHotkeyEnabled, pauseHotkey, false);
        } else {
            pauseHotkeyEnabled = false;
            pauseHotkey = cat::kDefaultPauseHotkey;
        }
        std::string look;
        if (f >> std::ws && std::getline(f, look)) cat::g_look.parse(look);
        catAlpha = catAlphaTarget = 255.0 * (opacityPct / 100.0);
        return true;
    }

    bool savePrefsToFile(const std::wstring& path) const {
        std::string data = std::string(coatNameStr()) + "\n" +
            std::to_string(sizeVal) + "\n" + std::to_string(fpsCap) + "\n" +
            std::to_string(static_cast<int>(cursorStyle)) + "\n" +
            (autoPauseFullscreen ? "1\n" : "0\n") +
            std::to_string(static_cast<int>(yarnMode)) + "\n" +
            (hideFromCapture ? "1\n" : "0\n") +
            (funAnimations ? "1\n" : "0\n") +
            (fadeOnTextSelect ? "1\n" : "0\n") +
            std::to_string(static_cast<int>(langMode)) + "\n" +
            std::to_string(opacityPct) + "\n" +
            std::to_string(static_cast<int>(followSpeed)) + "\n" +
            (showPawprints ? "1\n" : "0\n") +
            (showPawPads ? "1\n" : "0\n") +
            std::to_string(cat::packStoredHotkey(pauseHotkeyEnabled, pauseHotkey, false)) + "\n" + cat::g_look.str() + "\n";

        // Atomic write via sibling .tmp + FlushFileBuffers + MoveFileExW so AV locks / full disk never corrupt prefs.
        std::wstring tempPath = path + L".tmp";
        HANDLE file = CreateFileW(tempPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        DWORD written = 0;
        bool ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
                  written == data.size() && FlushFileBuffers(file);
        CloseHandle(file);
        if (!ok) {
            DeleteFileW(tempPath.c_str());
            return false;
        }
        if (!MoveFileExW(tempPath.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tempPath.c_str());
            return false;
        }
        return true;
    }

    bool loadPrefsFromRegistry(const wchar_t* regKey = kPrefsRegKey) {
        HKEY key = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, regKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
            return false;
        }
        bool anyLoaded = false;
        wchar_t coatBuf[64]{};
        DWORD cb = sizeof(coatBuf) - sizeof(wchar_t);
        DWORD type = 0;
        if (RegQueryValueExW(key, L"Coat", nullptr, &type, reinterpret_cast<BYTE*>(coatBuf), &cb) == ERROR_SUCCESS && type == REG_SZ) {
            std::string narrow;
            for (wchar_t ch : coatBuf) {
                if (ch == L'\0') break;
                if (ch < 128) narrow.push_back(static_cast<char>(ch));
            }
            coat = parseCoatName(narrow);
            anyLoaded = true;
        }
        auto readDword = [&](const wchar_t* name, DWORD& out) {
            DWORD sz = sizeof(DWORD), tp = 0;
            return RegQueryValueExW(key, name, nullptr, &tp, reinterpret_cast<BYTE*>(&out), &sz) == ERROR_SUCCESS && tp == REG_DWORD;
        };
        DWORD v = 0;
        if (readDword(L"Size", v) && v >= 40 && v <= 160) { sizeVal = static_cast<int>(v); anyLoaded = true; }
        if (readDword(L"FpsCap", v) && (v == 0 || v == 30 || v == 60)) { fpsCap = static_cast<int>(v); anyLoaded = true; }
        if (readDword(L"CursorStyle", v) && v <= 4) {
            cursorStyle = (v == 2u) ? cat::CursorStyle::CatnipWand : static_cast<cat::CursorStyle>(v);
            anyLoaded = true;
        }
        if (readDword(L"AutoPauseFullscreen", v) && v <= 1) { autoPauseFullscreen = (v != 0); anyLoaded = true; }
        if (readDword(L"YarnMode", v) && v <= 2) { yarnMode = static_cast<YarnMode>(v); anyLoaded = true; }
        if (readDword(L"HideFromCapture", v) && v <= 1) { hideFromCapture = (v != 0); anyLoaded = true; }
        if (readDword(L"FunAnimations", v) && v <= 1) { funAnimations = (v != 0); anyLoaded = true; }
        if (readDword(L"FadeOnTextSelect", v) && v <= 1) { fadeOnTextSelect = (v != 0); anyLoaded = true; }
        if (readDword(L"Language", v) && v <= 2) { langMode = static_cast<LangMode>(v); anyLoaded = true; }
        if (readDword(L"OpacityPct", v) && v >= 20 && v <= 100) { opacityPct = static_cast<int>(v); anyLoaded = true; }
        if (readDword(L"FollowSpeed", v) && (v <= 2u || (v >= static_cast<DWORD>(cat::kFollowSpeedMinPct) &&
                                                         v <= static_cast<DWORD>(cat::kFollowSpeedMaxPct)))) {
            followSpeed = cat::normalizeFollowSpeed(static_cast<int>(v));
            anyLoaded = true;
        }
        if (readDword(L"ShowPawprints", v) && v <= 1) { showPawprints = (v != 0); anyLoaded = true; }
        if (readDword(L"ShowPawPads", v) && v <= 1) { showPawPads = (v != 0); anyLoaded = true; }
        if (readDword(L"PauseHotkey", v)) {
            cat::parseStoredHotkey(static_cast<long long>(v), pauseHotkeyEnabled, pauseHotkey, false);
            anyLoaded = true;
        } else {
            pauseHotkeyEnabled = false;
            pauseHotkey = cat::kDefaultPauseHotkey;
        }
        catAlpha = catAlphaTarget = 255.0 * (opacityPct / 100.0);
        RegCloseKey(key);
        return anyLoaded;
    }

    bool savePrefsToRegistry(const wchar_t* regKey = kPrefsRegKey) const {
        HKEY key = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, regKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
            return false;
        }
        const wchar_t* wCoat = (coat == cat::CatCoat::Orange)   ? L"orange"
                             : (coat == cat::CatCoat::Black)    ? L"black"
                             : (coat == cat::CatCoat::Jianzhou) ? L"jianzhou"
                                                                : L"calico";
        bool ok = (RegSetValueExW(key, L"Coat", 0, REG_SZ, reinterpret_cast<const BYTE*>(wCoat),
                                  static_cast<DWORD>((wcslen(wCoat) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS);
        auto writeDword = [&](const wchar_t* name, DWORD val) {
            if (RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&val), sizeof(DWORD)) != ERROR_SUCCESS) {
                ok = false;
            }
        };
        writeDword(L"Size", static_cast<DWORD>(sizeVal));
        writeDword(L"FpsCap", static_cast<DWORD>(fpsCap));
        writeDword(L"CursorStyle", static_cast<DWORD>(cursorStyle));
        writeDword(L"AutoPauseFullscreen", autoPauseFullscreen ? 1u : 0u);
        writeDword(L"YarnMode", static_cast<DWORD>(yarnMode));
        writeDword(L"HideFromCapture", hideFromCapture ? 1u : 0u);
        writeDword(L"FunAnimations", funAnimations ? 1u : 0u);
        writeDword(L"FadeOnTextSelect", fadeOnTextSelect ? 1u : 0u);
        writeDword(L"Language", static_cast<DWORD>(langMode));
        writeDword(L"OpacityPct", static_cast<DWORD>(opacityPct));
        writeDword(L"FollowSpeed", static_cast<DWORD>(followSpeed));
        writeDword(L"ShowPawprints", showPawprints ? 1u : 0u);
        writeDword(L"ShowPawPads", showPawPads ? 1u : 0u);
        writeDword(L"PauseHotkey", static_cast<DWORD>(cat::packStoredHotkey(pauseHotkeyEnabled, pauseHotkey, false)));
        RegCloseKey(key);
        return ok;
    }

    // Portable preferences.txt beside the exe always wins; HKCU\Software\CatCursor acts as a zero-file
    // backup so read-only folders, Defender Controlled Folder Access, or running from a zip never loses settings.
    void loadPrefs() {
        if (!loadPrefsFromFile(prefsPath())) {
            loadPrefsFromRegistry();
        }
    }

    bool savePrefs() const {
        if (selfTest) return true;
        bool fileOk = savePrefsToFile(prefsPath());
        bool regOk  = savePrefsToRegistry();
        // Stay silent when read-only folder falls back cleanly to HKCU registry; only warn once if both fail.
        if (!fileOk && !regOk && !prefsWarned) {
            prefsWarned = true;
            MessageBoxW(msgHwnd,
                useEnglish()
                    ? L"Failed to save settings to preferences.txt and Windows Registry. Existing preferences were kept intact."
                    : L"配置保存到 preferences.txt 与注册表均失败，原有配置未被破坏。请检查目录权限或磁盘空间。",
                useEnglish() ? L"CatCursor · Save Failed" : L"猫猫光标 · 配置保存失败",
                MB_OK | MB_ICONWARNING);
        }
        return fileOk || regOk;
    }

    void applyCaptureVisibility() {
        catWin.setExcludeFromCapture(hideFromCapture);
        yarnWin.setExcludeFromCapture(hideFromCapture);
        trayMenu.setExcludeFromCapture(hideFromCapture);
        for (auto& s : pawPool) {
            if (s.win.hwnd()) s.win.setExcludeFromCapture(hideFromCapture);
        }
    }

    bool hasActivePawprints() const {
        for (const auto& s : pawPool) if (s.active) return true;
        return false;
    }

    void clearPawprints(bool destroyWindows = false) {
        for (auto& s : pawPool) {
            s.active = false;
            s.lastAlpha = 0;
            if (destroyWindows) s.win.destroy();
            else s.win.hide(true);
        }
    }

    HWND backmostSpriteHwnd() const {
        if (yarnActive && yarnWin.visible() && yarnZState == 1) return yarnWin.hwnd();
        return catWin.hwnd();
    }

    void spawnPawprint(double dipX, double dipY, double angle, double scale, double now) {
        if (!showPawprints || suspended || closing) return;
        int slotIdx = -1;
        for (int i = 0; i < PAW_POOL_SIZE; ++i) {
            int cand = (pawNextIdx + i) % PAW_POOL_SIZE;
            if (!pawPool[cand].active) { slotIdx = cand; break; }
        }
        if (slotIdx < 0) slotIdx = pawNextIdx;
        pawNextIdx = (slotIdx + 1) % PAW_POOL_SIZE;

        auto& slot = pawPool[slotIdx];
        if (!slot.win.hwnd()) {
            if (!slot.win.create(hInst, spriteClassName)) return;
            slot.win.setExcludeFromCapture(hideFromCapture);
        }

        double boxDip = (sizeVal <= 55) ? 22.0 : (sizeVal <= 78 ? 26.0 : 32.0);
        int physSz = std::max(24, static_cast<int>(std::lround(boxDip * dpiScale)));
        slot.win.canvas().setScratch(&sharedScratch);
        slot.win.ensureSize(physSz, physSz);

        // Rasterize dainty soft-pink blossom pawprint ONCE on touchdown
        auto& pctx = slot.win.canvas();
        pctx.resetState();
        pctx.clear();
        pctx.save();
        pctx.scale(dpiScale, dpiScale);
        cat::CatRig::drawPawprint(pctx, boxDip * 0.5, boxDip * 0.5, angle, scale);
        pctx.restore();

        slot.physX = monRect.left + static_cast<int>(std::lround((dipX - boxDip * 0.5) * dpiScale));
        slot.physY = monRect.top  + static_cast<int>(std::lround((dipY - boxDip * 0.5) * dpiScale));
        slot.bornMs = now;
        slot.active = true;
        slot.lastAlpha = 0;

        uint8_t initAlpha = static_cast<uint8_t>(std::lround(std::clamp(0.18 * (catAlpha / 255.0) * 120.0, 4.0, 128.0)));
        slot.win.present(slot.physX, slot.physY, initAlpha);
        slot.lastAlpha = initAlpha;
        if (HWND back = backmostSpriteHwnd()) {
            slot.win.placeBehind(back);
        }
    }

    void updatePawprints(double now) {
        if (!showPawprints) {
            if (hasActivePawprints()) clearPawprints(true);
            return;
        }
        double alphaCeiling = 136.0 * std::clamp(catAlpha / 255.0, 0.0, 1.0); // ~53% gentle translucent pink peak
        for (auto& slot : pawPool) {
            if (!slot.active) continue;
            double age = now - slot.bornMs;
            if (age >= PAW_LIFE_MS || age < -50.0) {
                slot.active = false;
                slot.lastAlpha = 0;
                slot.win.hide(true); // immediately free tiny DIB when faded out
                continue;
            }
            double env = 1.0;
            if (age < 70.0) {
                double u = std::clamp(age / 70.0, 0.0, 1.0);
                env = u * u * (3.0 - 2.0 * u);
            } else if (age > 300.0) {
                double u = std::clamp((age - 300.0) / (PAW_LIFE_MS - 300.0), 0.0, 1.0);
                double rem = 1.0 - u;
                env = rem * rem * (1.0 + 0.35 * u);
            }
            uint8_t a = static_cast<uint8_t>(std::lround(std::clamp(env * alphaCeiling, 0.0, 148.0)));
            if (a <= 1) {
                if (age > 300.0) {
                    slot.active = false;
                    slot.lastAlpha = 0;
                    slot.win.hide(true);
                }
                continue;
            }
            if (a != slot.lastAlpha) {
                slot.win.present(slot.physX, slot.physY, a);
                slot.lastAlpha = a;
            }
        }
    }

    void syncYarnZOrder(bool wantYarnInFront, bool force = false) {
        if (!yarnActive || !yarnWin.visible() || !catWin.visible()) return;
        int wantState = wantYarnInFront ? 2 : 1;
        if (!force && wantState == yarnZState) return;
        yarnZState = wantState;
        if (wantState == 1) {
            // Cat in front, yarn behind cat (keep both inside HWND_TOPMOST band)
            yarnWin.placeBehind(catWin.hwnd());
        } else {
            // Yarn in front, cat behind yarn
            catWin.placeBehind(yarnWin.hwnd());
        }
    }

    bool restoreCursor() {
        if (activeEvent && WaitForSingleObject(activeEvent, 0) == WAIT_OBJECT_0) {
            if (!cat::LaserCursor::restore()) return false;
            ResetEvent(activeEvent);
        }
        return true;
    }

    void restoreCursorForExit() {
        closing = true;
        if (restoreCursor() || exitWarningShown) return;
        // If guard process is still alive, it will restore the system cursor when we exit.
        if (guardProc && WaitForSingleObject(guardProc, 0) != WAIT_OBJECT_0) return;
        exitWarningShown = true;
        showCursorRestoreError(nullptr, useEnglish());
    }

    bool applyCursor(bool hidden, bool fullSync = true) {
        if (selfTest) return true;
        if (cursorFaulted) return false;
        if (cursorStyle == cat::CursorStyle::SystemNative) {
            if (restoreCursor()) return true;
        } else {
            if (!guardProc || WaitForSingleObject(guardProc, 0) == WAIT_OBJECT_0) return false;
            SetEvent(activeEvent);
            if (cat::LaserCursor::apply(hidden, cursorStyle, wandQx, wandQy, fullSync, dpiScale)) return true;
            restoreCursor();
        }
        cursorFaulted = true;
        if (msgHwnd) PostMessageW(msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
        return false;
    }

    bool isWandSettling() const {
        return cursorStyle == cat::CursorStyle::CatnipWand && !dragging &&
               (wandQx != 0 || wandQy != 0 ||
                std::fabs(wandBx) > 0.03 || std::fabs(wandBy) > 0.03 ||
                std::fabs(wandBvx) > 0.08 || std::fabs(wandBvy) > 0.08);
    }

    void updateWandBend(double dipX, double dipY, double dt, double now) {
        if (selfTest || suspended || dragging || cursorStyle != cat::CursorStyle::CatnipWand) {
            wandInited = false;
            return;
        }
        if (!wandInited) {
            wandInited = true;
            wandLastDipX = dipX;
            wandLastDipY = dipY;
            wandSmVx = wandSmVy = 0.0;
            return;
        }
        double invDt = 1.0 / std::max(dt, 0.004);
        double rawVx = std::clamp((dipX - wandLastDipX) * invDt, -4000.0, 4000.0);
        double rawVy = std::clamp((dipY - wandLastDipY) * invDt, -4000.0, 4000.0);
        wandLastDipX = dipX;
        wandLastDipY = dipY;

        // Smooth velocity slightly to prevent micro-jitter while preserving snappy response
        double vf = 1.0 - std::exp(-dt / 0.035);
        wandSmVx += (rawVx - wandSmVx) * vf;
        wandSmVy += (rawVy - wandSmVy) * vf;

        double targetBx = std::tanh(wandSmVx / 620.0);
        double targetBy = std::tanh(wandSmVy / 620.0);
        // Tiny deadzone so steady precision clicking stays completely still
        if (std::fabs(wandSmVx) < 30.0) targetBx = 0.0;
        if (std::fabs(wandSmVy) < 30.0) targetBy = 0.0;

        // Underdamped spring-damper for realistic flexible steel-wire sway + gentle elastic rebound
        constexpr double omega = 24.0;
        constexpr double zeta  = 0.46;
        int sub = std::max(1, static_cast<int>(std::ceil(dt / 0.008)));
        double sdt = dt / sub;
        for (int s = 0; s < sub; ++s) {
            double ax = omega * omega * (targetBx - wandBx) - 2.0 * zeta * omega * wandBvx;
            double ay = omega * omega * (targetBy - wandBy) - 2.0 * zeta * omega * wandBvy;
            wandBvx += ax * sdt;
            wandBvy += ay * sdt;
            wandBx = std::clamp(wandBx + wandBvx * sdt, -1.0, 1.0);
            wandBy = std::clamp(wandBy + wandBvy * sdt, -1.0, 1.0);
        }

        // Snap tiny tail oscillation cleanly to rest so idle CPU & cursor swaps drop to 0
        if (targetBx == 0.0 && std::fabs(wandBx) < 0.025 && std::fabs(wandBvx) < 0.08) {
            wandBx = 0.0; wandBvx = 0.0;
        }
        if (targetBy == 0.0 && std::fabs(wandBy) < 0.025 && std::fabs(wandBvy) < 0.08) {
            wandBy = 0.0; wandBvy = 0.0;
        }

        int nqx = std::clamp(static_cast<int>(std::lround(wandBx * cat::LaserCursor::QX_HALF)),
                             -cat::LaserCursor::QX_HALF, cat::LaserCursor::QX_HALF);
        int nqy = std::clamp(static_cast<int>(std::lround(wandBy * cat::LaserCursor::QY_HALF)),
                             -cat::LaserCursor::QY_HALF, cat::LaserCursor::QY_HALF);
        bool returningToRest = (nqx == 0 && nqy == 0 && (wandQx != 0 || wandQy != 0));
        if ((nqx != wandQx || nqy != wandQy) && (returningToRest || (now - wandLastSwapMs >= 36.0))) {
            wandQx = nqx;
            wandQy = nqy;
            wandLastSwapMs = now;
            if (drawn) applyCursor(false, false);
        }
    }

    void updateTrayTip(const wchar_t* tip) {
        if (!trayAdded) return;
        wcsncpy_s(nid.szTip, tip, _TRUNCATE);
        nid.uFlags = NIF_TIP;
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }

    void addTrayIcon() {
        HICON existingIcon = nid.hIcon;
        nid = {};
        nid.cbSize = sizeof(nid);
        nid.hWnd = msgHwnd;
        nid.uID = 1;
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = WM_APP_TRAY;
        nid.hIcon = existingIcon ? existingIcon : static_cast<HICON>(LoadImageW(
            hInst, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
        if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcsncpy_s(nid.szTip, trayTipRunning(), _TRUNCATE);
        trayAdded = (Shell_NotifyIconW(NIM_ADD, &nid) != FALSE);
    }

    bool addTrayIconWithRetry() {
        if (g_lazuliPid) return true; // piloté par Lazuli : aucune icône près de l'horloge
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (attempt > 0) Sleep(500);
            addTrayIcon();
            if (trayAdded) return true;
        }
        return false;
    }

    void handleTrayUnavailable() {
        if (closing) return;
        closing = true;
        bool restored = restoreCursor();
        bool en = useEnglish();
        MessageBoxW(msgHwnd,
            restored
                ? (en ? L"Failed to create the system tray icon, so CatCursor will exit. Please relaunch or check Explorer / taskbar settings."
                      : L"系统托盘图标创建失败，程序将退出。请重启程序；若问题持续，请检查资源管理器或系统托盘设置。")
                : (en ? L"System tray is unavailable and cursor restore failed. Please run \"恢复系统指针.bat\" in the app folder, or press Win+R, type main.cpl, and re-apply your mouse scheme."
                      : L"系统托盘不可用，且系统指针恢复失败。请立即运行程序目录中的“恢复系统指针.bat”，或按 Win+R 输入 main.cpl 重新应用鼠标方案。"),
            en ? L"CatCursor · Tray Unavailable" : L"猫猫光标 · 无法显示托盘图标",
            MB_OK | MB_ICONERROR);
        DestroyWindow(msgHwnd);
    }

    void removeTrayIcon() {
        if (trayAdded) {
            Shell_NotifyIconW(NIM_DELETE, &nid);
            trayAdded = false;
        }
        if (nid.hIcon) {
            DestroyIcon(nid.hIcon);
            nid.hIcon = nullptr;
        }
    }

    static cat::LiquidGlassMenu::CmdIds makeTrayCmdIds() {
        return {
            IDM_COAT_BLACK, IDM_COAT_ORANGE, IDM_COAT_CALICO, IDM_COAT_JIANZHOU,
            IDM_SIZE_SMALL, IDM_SIZE_MEDIUM, IDM_SIZE_LARGE,
            IDM_OPACITY_RESET,
            IDM_CUR_CATNIP, IDM_CUR_LASER_DOT, IDM_CUR_DOT, IDM_CUR_NATIVE,
            IDM_YARN_HIDE_FILE, IDM_YARN_ALWAYS, IDM_YARN_OFF,
            IDM_FOLLOW_RESET, IDM_FOLLOW_CLASSIC,
            IDM_HOTKEY_TOGGLE, IDM_HOTKEY_EDIT, IDM_HOTKEY_RESET,
            IDM_FPS_AUTO, IDM_FPS_60, IDM_FPS_30,
            IDM_LANG_AUTO, IDM_LANG_ZH, IDM_LANG_EN,
            IDM_AUTO_FS, IDM_FUN_ANIMS, IDM_PAW_PADS, IDM_PAWPRINTS, IDM_TEXT_FADE, IDM_HIDE_CAPTURE, IDM_AUTOSTART,
            IDM_OPEN_REPO,
            IDM_CHECK_UPDATES,
            IDM_TOGGLE, IDM_EXIT
        };
    }

    cat::LiquidGlassMenu::State getTrayMenuState() const {
        cat::LiquidGlassMenu::State st;
        st.coat = static_cast<int>(coat);
        st.sizeVal = sizeVal;
        st.opacityPct = opacityPct;
        st.cursorStyle = static_cast<int>(cursorStyle);
        st.yarnMode = static_cast<int>(yarnMode);
        st.followSpeed = static_cast<int>(followSpeed);
        st.fpsCap = fpsCap;
        st.langMode = static_cast<int>(langMode);
        st.isEnglish = useEnglish();
        st.autoPauseFs = autoPauseFullscreen;
        st.funAnims = funAnimations;
        st.showPawPads = showPawPads;
        st.showPawprints = showPawprints;
        st.textFade = fadeOnTextSelect;
        st.hideCapture = hideFromCapture;
        st.autoStart = isAutoStartEnabled();
        st.userPaused = userPaused;
        st.autoPaused = autoPaused;
        st.pauseHotkeyEnabled = pauseHotkeyEnabled;
        st.pauseHotkeyActive = pauseHotkeyActive;
        st.pauseHotkey = cat::formatHotkeyWide(pauseHotkey);
        return st;
    }

    // Ajout Lazuli : applique preferences.txt au chat déjà ouvert.
    void reloadPrefs() {
        const auto cur = cursorStyle;
        const bool cap = hideFromCapture;
        if (!loadPrefsFromFile(prefsPath())) return;
        updateSpriteSizes();
        if (ctrl) { ctrl->setFollowSpeed(followSpeed); ctrl->setFunAnimations(funAnimations); }
        if (cursorStyle != cur) {
            wandBx = wandBy = wandBvx = wandBvy = 0.0;
            wandQx = wandQy = 0;
            wandInited = false;
            if (cursorStyle == cat::CursorStyle::SystemNative) restoreCursor();
            else if (!suspended && drawn) applyCursor(dragging, true);
        }
        if (hideFromCapture != cap) applyCaptureVisibility();
        if (yarnMode == YarnMode::Disabled) cancelYarnImmediately();
        if (!showPawprints) clearPawprints(true);
        if (!fadeOnTextSelect) { textHoverActive = false; textSelecting = false; typingActive = false; }
        checkFullscreen();
        if (!suspended && !closing && ctrl) {
            double now = nowMs();
            renderFrame(now);
            armNextTimer(now);
        }
    }

    void handleCommand(UINT cmdId) {
        bool redrawNow = false;
        switch (cmdId) {
            case IDM_COAT_BLACK:  coat = cat::CatCoat::Black;  savePrefs(); redrawNow = true; break;
            case IDM_COAT_ORANGE: coat = cat::CatCoat::Orange; savePrefs(); redrawNow = true; break;
            case IDM_COAT_CALICO: coat = cat::CatCoat::Calico; savePrefs(); redrawNow = true; break;
            case IDM_COAT_JIANZHOU: coat = cat::CatCoat::Jianzhou; savePrefs(); redrawNow = true; break;
            case IDM_SIZE_SMALL:  sizeVal = 55;  updateSpriteSizes(); savePrefs(); redrawNow = true; break;
            case IDM_SIZE_MEDIUM: sizeVal = 78;  updateSpriteSizes(); savePrefs(); redrawNow = true; break;
            case IDM_SIZE_LARGE:  sizeVal = 116; updateSpriteSizes(); savePrefs(); redrawNow = true; break;
            case IDM_OPACITY_RESET:
                opacityPct = 100;
                catAlpha = catAlphaTarget = 255.0;
                savePrefs();
                redrawNow = true;
                break;
            case IDM_FOLLOW_RESET:
            case IDM_FOLLOW_CLASSIC:
                followSpeed = (cmdId == IDM_FOLLOW_CLASSIC) ? cat::kFollowSpeedClassic : cat::kFollowSpeedDefault;
                if (ctrl) ctrl->setFollowSpeed(followSpeed);
                savePrefs();
                break;
            case IDM_FPS_AUTO:    fpsCap = 0;    savePrefs(); break;
            case IDM_FPS_60:      fpsCap = 60;   savePrefs(); break;
            case IDM_FPS_30:      fpsCap = 30;   savePrefs(); break;
            case IDM_LANG_AUTO:
                langMode = LangMode::Auto;
                savePrefs();
                updateTrayTip(suspended ? (userPaused ? trayTipPaused() : trayTipSilent()) : trayTipRunning());
                break;
            case IDM_LANG_ZH:
                langMode = LangMode::Zh;
                savePrefs();
                updateTrayTip(suspended ? (userPaused ? trayTipPaused() : trayTipSilent()) : trayTipRunning());
                break;
            case IDM_LANG_EN:
                langMode = LangMode::En;
                savePrefs();
                updateTrayTip(suspended ? (userPaused ? trayTipPaused() : trayTipSilent()) : trayTipRunning());
                break;
            case IDM_CUR_CATNIP:
                cursorStyle = cat::CursorStyle::CatnipWand;
                wandQx = wandQy = 0;
                wandInited = false;
                savePrefs();
                if (!suspended && drawn) applyCursor(dragging, true);
                break;
            case IDM_CUR_LASER_DOT:
                cursorStyle = cat::CursorStyle::LaserDot;
                wandBx = wandBy = wandBvx = wandBvy = 0.0;
                wandQx = wandQy = 0;
                wandInited = false;
                savePrefs();
                if (!suspended && drawn) applyCursor(dragging, true);
                break;
            case IDM_CUR_DOT:
                cursorStyle = cat::CursorStyle::Dot;
                wandBx = wandBy = wandBvx = wandBvy = 0.0;
                wandQx = wandQy = 0;
                wandInited = false;
                savePrefs();
                if (!suspended && drawn) applyCursor(dragging, true);
                break;
            case IDM_CUR_NATIVE:
                cursorStyle = cat::CursorStyle::SystemNative;
                savePrefs();
                if (!restoreCursor()) {
                    cursorFaulted = true;
                    if (msgHwnd) PostMessageW(msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
                }
                break;
            case IDM_YARN_ALWAYS:
                yarnMode = YarnMode::Always;
                savePrefs();
                break;
            case IDM_YARN_HIDE_FILE:
                yarnMode = YarnMode::HideOnFileDrag;
                savePrefs();
                break;
            case IDM_YARN_OFF:
                yarnMode = YarnMode::Disabled;
                cancelYarnImmediately();
                savePrefs();
                break;
            case IDM_AUTO_FS:
                autoPauseFullscreen = !autoPauseFullscreen;
                savePrefs();
                checkFullscreen();
                break;
            case IDM_FUN_ANIMS:
                funAnimations = !funAnimations;
                if (ctrl) ctrl->setFunAnimations(funAnimations);
                savePrefs();
                redrawNow = true;
                break;
            case IDM_PAW_PADS:
                showPawPads = !showPawPads;
                savePrefs();
                redrawNow = true;
                break;
            case IDM_PAWPRINTS:
                showPawprints = !showPawprints;
                if (!showPawprints) clearPawprints(true);
                savePrefs();
                break;
            case IDM_TEXT_FADE:
                fadeOnTextSelect = !fadeOnTextSelect;
                if (!fadeOnTextSelect) {
                    textHoverActive = false;
                    textSelecting = false;
                    typingActive = false;
                    catAlphaTarget = 255.0 * (std::clamp(opacityPct, 20, 100) / 100.0);
                }
                savePrefs();
                redrawNow = true;
                break;
            case IDM_HIDE_CAPTURE:
                hideFromCapture = !hideFromCapture;
                applyCaptureVisibility();
                savePrefs();
                break;
            case IDM_AUTOSTART:
                if (!setAutoStart(!isAutoStartEnabled()))
                    MessageBoxW(msgHwnd,
                        useEnglish() ? L"Failed to update startup setting (registry access denied)."
                                     : L"设置开机自启动失败（注册表写入被拒绝）。",
                        L"CatCursor", MB_OK | MB_ICONWARNING);
                break;
            case IDM_CHECK_UPDATES:
                triggerUpdateCheck();
                break;
            case IDM_OPEN_REPO:
                openRepoPage();
                break;
            case IDM_HOTKEY_TOGGLE:
                togglePauseHotkey();
                break;
            case IDM_HOTKEY_EDIT:
                beginHotkeyRecording();
                break;
            case IDM_HOTKEY_RESET:
                resetPauseHotkeyToDefault();
                break;
            case IDM_TOGGLE:      togglePause(); break;
            case IDM_EXIT:        DestroyWindow(msgHwnd); break;
        }
        if (redrawNow && !suspended) {
            double now = nowMs();
            renderFrame(now);
            armNextTimer(now);
        }
    }

    void openRepoPage() {
        if (selfTest || closing) return;
        std::wstring wUrl(cat::kRepoUrl, cat::kRepoUrl + std::strlen(cat::kRepoUrl));
        ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    static UINT winHotkeyMods(uint32_t mods) {
        UINT out = kModNoRepeat;
        if (mods & cat::kHotkeyModAlt)   out |= MOD_ALT;
        if (mods & cat::kHotkeyModCtrl)  out |= MOD_CONTROL;
        if (mods & cat::kHotkeyModShift) out |= MOD_SHIFT;
        return out;
    }

    bool registerHotkeySpec(const cat::HotkeySpec& hk) {
        suspendPauseHotkey();
        if (!msgHwnd || !cat::isValidHotkey(hk, false)) return false;
        if (RegisterHotKey(msgHwnd, kPauseHotkeyId, winHotkeyMods(hk.mods), hk.key) != FALSE) {
            hotkeyRegistered = true;
            pauseHotkeyActive = true;
            return true;
        }
        return false;
    }

    void suspendPauseHotkey() {
        if (hotkeyRegistered && msgHwnd) {
            UnregisterHotKey(msgHwnd, kPauseHotkeyId);
        }
        hotkeyRegistered = false;
        pauseHotkeyActive = false;
    }

    bool syncPauseHotkeyRegistration() {
        if (closing) return false;
        if (!pauseHotkeyEnabled) {
            suspendPauseHotkey();
            return true;
        }
        return registerHotkeySpec(pauseHotkey);
    }

    bool askCustomizeTakenHotkey(const cat::HotkeySpec& hk) {
        if (selfTest || closing) return false;
        std::wstring disp = cat::formatHotkeyWide(hk);
        bool en = useEnglish();
        std::wstring msg = en
            ? (L"Shortcut " + disp + L" is already used by the system or another app.\n\nChoose another shortcut now?")
            : (L"快捷键 " + disp + L" 已被系统或其他应用占用。\n\n是否立即自定义其他组合？");
        int res = MessageBoxW(msgHwnd, msg.c_str(),
                              en ? L"CatCursor · Shortcut in Use" : L"猫猫光标 · 快捷键已被占用",
                              MB_YESNO | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
        return res == IDYES;
    }

    void togglePauseHotkey() {
        if (closing) return;
        if (pauseHotkeyEnabled) {
            pauseHotkeyEnabled = false;
            suspendPauseHotkey();
            savePrefs();
            return;
        }
        if (registerHotkeySpec(pauseHotkey)) {
            pauseHotkeyEnabled = true;
            savePrefs();
        } else {
            pauseHotkeyEnabled = false;
            pauseHotkeyActive = false;
            savePrefs();
            if (askCustomizeTakenHotkey(pauseHotkey)) {
                beginHotkeyRecording();
            }
        }
    }

    void beginHotkeyRecording() {
        if (selfTest || closing) return;
        hotkeyRecording = true;
        suspendPauseHotkey();

        POINT pt{};
        if (hasLastMenuAnchor) pt = lastMenuAnchor;
        else GetCursorPos(&pt);
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        RECT menuWork{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            menuWork = mi.rcWork;
        }
        double menuDpi = getMonitorDpiScale(mon);
        bool en = useEnglish();
        std::wstring curDisp = cat::formatHotkeyWide(pauseHotkey);

        bool opened = trayMenu.openHotkeyRecorder(
            hInst, pt, menuWork, menuDpi, en, curDisp, pauseHotkeyEnabled, hideFromCapture, true,
            [this](const cat::HotkeySpec& hk) -> std::wstring {
                if (!registerHotkeySpec(hk)) {
                    std::wstring disp = cat::formatHotkeyWide(hk);
                    return useEnglish()
                        ? (L"Shortcut " + disp + L" is already in use; try another.")
                        : (L"快捷键 " + disp + L" 已被占用，请换其他组合");
                }
                pauseHotkey = hk;
                pauseHotkeyEnabled = true;
                pauseHotkeyActive = true;
                hotkeyRecording = false;
                savePrefs();
                return L"";
            },
            [this]() {
                hotkeyRecording = false;
                syncPauseHotkeyRegistration();
            });
        if (!opened) {
            hotkeyRecording = false;
            syncPauseHotkeyRegistration();
        }
    }

    void resetPauseHotkeyToDefault() {
        if (closing) return;
        pauseHotkey = cat::kDefaultPauseHotkey;
        if (pauseHotkeyEnabled) {
            bool ok = registerHotkeySpec(pauseHotkey);
            savePrefs();
            if (!ok && askCustomizeTakenHotkey(pauseHotkey)) {
                beginHotkeyRecording();
            }
        } else {
            pauseHotkeyActive = false;
            savePrefs();
        }
    }

    void triggerUpdateCheck() {
        if (selfTest || closing) return;
        if (updateCheckRunning.exchange(true, std::memory_order_acq_rel)) return;

        struct UpdateCtx { App* app; bool en; };
        auto* ctx = new UpdateCtx{this, useEnglish()};
        HANDLE th = CreateThread(nullptr, 0, [](LPVOID param) -> DWORD {
            std::unique_ptr<UpdateCtx> c(static_cast<UpdateCtx*>(param));
            UpdateCheckOutcome res = queryLatestReleaseWinHttp();
            if (!c->app->closing) {
                auto toWide = [](const std::string& s) {
                    std::wstring w;
                    w.reserve(s.size());
                    for (char ch : s) w.push_back(static_cast<wchar_t>(static_cast<unsigned char>(ch)));
                    return w;
                };
                std::wstring wCur = toWide(cat::kAppVersion);
                std::wstring wUrl = toWide(res.releaseUrl);
                const wchar_t* title = c->en ? L"CatCursor · Check for Updates" : L"猫猫光标 · 检查更新";

                if (res.reached && !res.latestTag.empty()) {
                    std::wstring wLatest = toWide(res.latestTag);
                    if (!wLatest.empty() && wLatest[0] != L'v' && wLatest[0] != L'V') wLatest = L"v" + wLatest;
                    int cmp = cat::compareSemVer(cat::kAppVersion, res.latestTag);
                    if (cmp < 0) {
                        std::wstring msg = c->en
                            ? (L"A new version " + wLatest + L" is available (current: v" + wCur + L").\n\nOpen the GitHub release page?")
                            : (L"发现新版本 " + wLatest + L"（当前 v" + wCur + L"）！\n\n是否打开 GitHub 下载页面？");
                        if (MessageBoxW(nullptr, msg.c_str(), title, MB_YESNO | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND) == IDYES) {
                            ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        }
                    } else {
                        std::wstring msg = c->en
                            ? (L"You're already on the latest version (v" + wCur + L").")
                            : (L"当前已是最新版本 (v" + wCur + L")。");
                        MessageBoxW(nullptr, msg.c_str(), title, MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
                    }
                } else {
                    std::wstring msg = c->en
                        ? L"Could not connect to GitHub (please check your network or proxy).\n\nOpen the Releases page in your browser?"
                        : L"暂时无法连接到 GitHub（请检查网络或代理设置）。\n\n是否直接打开项目发布页查看？";
                    if (MessageBoxW(nullptr, msg.c_str(), title, MB_YESNO | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND) == IDYES) {
                        ShellExecuteW(nullptr, L"open", wUrl.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                }
            }
            c->app->updateCheckRunning.store(false, std::memory_order_release);
            return 0;
        }, ctx, 0, nullptr);
        if (th) {
            CloseHandle(th);
        } else {
            delete ctx;
            updateCheckRunning.store(false, std::memory_order_release);
        }
    }

    void showTrayMenu() {
        if (trayMenu.isOpen()) {
            // Ignore duplicate back-to-back WM_RBUTTONUP + WM_CONTEXTMENU posted by 3rd-party docks (e.g. MyDockFinder)
            if (trayMenu.wasJustOpened()) return;
            trayMenu.close();
            return;
        }
        if (trayMenu.wasJustDismissedByTray()) {
            return;
        }
        if (hasOrigin || dragging || yarnActive) {
            hasOrigin = false;
            dragSeenAsyncDown = false;
            dragFromHook = false;
            cancelYarnImmediately();
        }
        POINT pt{};
        GetCursorPos(&pt);
        lastMenuAnchor = pt;
        hasLastMenuAnchor = true;
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        RECT menuWork{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (mon && GetMonitorInfoW(mon, &mi)) {
            menuWork = mi.rcWork;
        }
        double menuDpi = getMonitorDpiScale(mon);
        trayMenu.open(
            hInst, pt, menuWork, menuDpi, makeTrayCmdIds(),
            [this]() { return getTrayMenuState(); },
            [this](UINT cmdId, bool /*closeAfter*/) { handleCommand(cmdId); },
            hideFromCapture, true,
            [this](int pct, bool saveNow) {
                opacityPct = std::clamp(pct, 20, 100);
                catAlpha = catAlphaTarget = 255.0 * (opacityPct / 100.0);
                if (saveNow) savePrefs();
                if (!suspended && !closing) {
                    double now = nowMs();
                    renderFrame(now);
                    armNextTimer(now);
                }
            },
            [this](int spd, bool saveNow) {
                followSpeed = cat::normalizeFollowSpeed(spd);
                if (ctrl) ctrl->setFollowSpeed(followSpeed);
                if (saveNow) savePrefs();
            });
    }

    void updateSpriteSizes() {
        SpriteBox box = spriteBoxForSize(sizeVal);
        int physCat = std::max(64, static_cast<int>(std::lround(box.dipSize * dpiScale)));
        catWin.canvas().setScratch(&sharedScratch);
        yarnWin.canvas().setScratch(&sharedScratch);
        catWin.ensureSize(physCat, physCat);
        if (yarnWin.visible()) {
            int physYarn = std::max(64, static_cast<int>(std::lround(box.yarnDip * dpiScale)));
            yarnWin.ensureSize(physYarn, physYarn);
        }
        sharedScratch.shrinkTo(physCat, physCat);
    }

    bool updateMonitorFor(POINT pt, bool forceRefresh = false) {
        HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        bool ptOutsideCached = (curMon != nullptr) &&
                               (pt.x < monRect.left || pt.x >= monRect.right ||
                                pt.y < monRect.top  || pt.y >= monRect.bottom);
        if (!forceRefresh && !ptOutsideCached && mon == curMon && curMon != nullptr) return false;

        bool hadPrevMon = (curMon != nullptr);
        RECT oldRect = monRect;
        double oldDpi = dpiScale;

        RECT newRect{}, newWork{};
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(mon, &mi)) {
            newRect = mi.rcMonitor;
            newWork = mi.rcWork;
        } else {
            newRect = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
            newWork = newRect;
        }
        double newDpi = getMonitorDpiScale(mon);
        int newHz = getMonitorRefreshHz(mon);

        bool monChanged  = (!hadPrevMon || mon != curMon);
        bool rectChanged = (newRect.left != monRect.left || newRect.top != monRect.top ||
                            newRect.right != monRect.right || newRect.bottom != monRect.bottom);
        bool workChanged = (newWork.left != workRect.left || newWork.top != workRect.top ||
                            newWork.right != workRect.right || newWork.bottom != workRect.bottom);
        bool dpiChanged  = (std::fabs(newDpi - dpiScale) > 1e-4);
        bool hzChanged   = (newHz != monHz);

        if (!monChanged && !rectChanged && !dpiChanged && !hzChanged) {
            if (workChanged) workRect = newWork;
            return false;
        }

        curMon = mon;
        monRect = newRect;
        workRect = newWork;
        dpiScale = newDpi;
        monHz = newHz;
        viewW = static_cast<double>(monRect.right - monRect.left) / dpiScale;
        viewH = static_cast<double>(monRect.bottom - monRect.top) / dpiScale;
        updateSpriteSizes();
        if (ctrl) {
            if (hadPrevMon) {
                ctrl->remapMonitor(static_cast<double>(oldRect.left), static_cast<double>(oldRect.top), oldDpi,
                                   static_cast<double>(monRect.left), static_cast<double>(monRect.top), dpiScale,
                                   viewW, viewH);
            } else {
                ctrl->setBounds(viewW, viewH);
            }
        }
        if (yarnActive) {
            if (hadPrevMon && oldDpi > 0.0 && dpiScale > 0.0) {
                double nyDipX = (yarn.x * oldDpi + static_cast<double>(oldRect.left - monRect.left)) / dpiScale;
                double nyDipY = (yarn.z * cat::YarnBall::SE * oldDpi + static_cast<double>(oldRect.top - monRect.top)) / dpiScale;
                yarn.x = nyDipX;
                yarn.z = nyDipY / cat::YarnBall::SE;
            }
            yarn.setBounds(0.0, viewW, 0.0, viewH, sizeVal / 100.0, false);
        }
        if (dpiChanged && drawn && !suspended && !selfTest) {
            applyCursor(dragging, true);
        }
        wandInited = false;
        return true;
    }

    // Re-query monitor resolution, work area & DPI (handles boot-time display/DPI init,
    // resolution/scale changes, taskbar startup, and exiting fullscreen games).
    void refreshDisplayMetrics(bool redrawIfChanged = true) {
        if (selfTest || closing) return;
        POINT pt{};
        GetCursorPos(&pt);
        bool changed = updateMonitorFor(pt, true);
        if (changed && redrawIfChanged && !suspended) {
            double now = nowMs();
            hasPrevPt = false; // force re-feeding cursor in the updated monitor coordinate space
            pollPointer(pt, now);
            renderFrame(now);
            armNextTimer(now);
        }
    }

    void ensureController(double dipX, double dipY, double now) {
        if (!ctrl) {
            ctrl = std::make_unique<cat::CatController>(dipX, dipY, sizeVal / 100.0, false);
            ctrl->setBounds(viewW, viewH);
            ctrl->setFollowSpeed(followSpeed);
            ctrl->setFunAnimations(funAnimations);
            lastTickMs = now - 16.0;
        }
    }

    void beginYarn(double dipX, double dipY) {
        double scale = sizeVal / 100.0;
        yarn.beginAt(dipX, dipY, viewW, viewH, scale);
        yarnActive = true;
        yarnHeld = true;
        yarnZState = 0;
        yarnGripTime = 0.0;
        yarnGrabbed = ctrl ? ctrl->grab(yarn.r * 1.45 / scale, yarn.r * cat::YarnBall::CE) : false;
        SpriteBox box = spriteBoxForSize(sizeVal);
        int physYarn = std::max(64, static_cast<int>(std::lround(box.yarnDip * dpiScale)));
        yarnWin.canvas().setScratch(&sharedScratch);
        yarnWin.ensureSize(physYarn, physYarn);
    }

    void releaseYarn(double now) {
        if (!yarnHeld) return;
        if (ctrl) ctrl->drop();
        yarnHeld = false;
        yarnReleasedMs = now;
        yarn.releaseVelocity();
    }

    void beginFilePush() {
        fileDragging = true;
        filePushGrabbed = ctrl ? ctrl->grab(0.0, 0.0) : false;
    }

    void beginResizeTug() {
        resizeDragging = true;
        resizeTugGrabbed = ctrl ? ctrl->setResizeTug(true) : false;
    }

    // Smoothly hide yarn & restore cursor when an OS file drag image appears mid-drag,
    // while keeping the cat's cute front-paw push pose (matching the original web demo!).
    void switchYarnToFilePush() {
        if (dragging) {
            dragging = false;
            if (drawn) applyCursor(false, true);
        }
        yarnHeld = false;
        yarnActive = false;
        yarnGrabbed = false;
        yarnZState = 0;
        yarnWin.hide(true);
        beginFilePush();
    }

    // Smoothly switch from yarn to the playful window-resize helper animation (keeps resize arrow visible!)
    void switchYarnToResizeTug() {
        if (dragging) {
            dragging = false;
            if (drawn) applyCursor(false, true);
        }
        yarnHeld = false;
        yarnActive = false;
        yarnGrabbed = false;
        yarnZState = 0;
        yarnWin.hide(true);
        beginResizeTug();
    }

    // Smoothly hide yarn & restore cursor when a drag enters text selection (keeps selected text & cursor readable!)
    void switchYarnToTextSelect() {
        if (dragging) {
            dragging = false;
            if (drawn) applyCursor(false, true);
        }
        if (yarnHeld && ctrl) ctrl->drop();
        yarnHeld = false;
        yarnActive = false;
        yarnGrabbed = false;
        yarnZState = 0;
        yarnWin.hide(true);
        textSelecting = true;
    }

    void cancelYarnImmediately() {
        if (dragging) {
            dragging = false;
            if (drawn) applyCursor(false, true);
        }
        if ((yarnHeld || fileDragging || resizeDragging) && ctrl) ctrl->drop();
        fileDragging = false;
        filePushGrabbed = false;
        resizeDragging = false;
        resizeTugGrabbed = false;
        yarnHeld = false;
        yarnActive = false;
        yarnGrabbed = false;
        yarnZState = 0;
        yarnWin.hide(true);
    }

    bool queryPrimaryMouseDown() const {
        if (selfTest) return (selfTestPrimaryDown > 0);
        return isPrimaryMouseButtonDown();
    }

    void onPrimaryButtonDown(POINT pt, double now, bool fromHook) {
        updateMonitorFor(pt);
        double dipX = (pt.x - monRect.left) / dpiScale;
        double dipY = (pt.y - monRect.top) / dpiScale;
        ensureController(dipX, dipY, now);
        lastMoveMs = now;
        lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);

        hasOrigin = true;
        dragOrigin = pt;
        dragDownMs = now;
        dragFromHook = fromHook;
        bool asyncDown = queryPrimaryMouseDown();
        dragSeenAsyncDown = (!fromHook) || asyncDown;
        if (asyncDown) prevAsyncPrimaryDown = true;

        dragOriginIsResizeBorder = selfTest ? false : isWindowResizeBorderOrigin(pt);
        dragOriginIsText = (!dragOriginIsResizeBorder && fadeOnTextSelect && !selfTest)
                               ? isSystemTextCursor() : false;
        dragOriginIsFileArea = (!dragOriginIsResizeBorder && !dragOriginIsText && !selfTest &&
                                yarnMode == YarnMode::HideOnFileDrag)
                                   ? isFileDragOrigin(pt) : false;
        textSelecting = false;
        suppressYarnThisDrag = false;
        ctrl->press(cat::PawSide::Left, dipX, dipY, now);
    }

    void releaseBallFromInput(POINT pt, double now) {
        hasOrigin = false;
        dragSeenAsyncDown = false;
        dragFromHook = false;
        dragOriginIsFileArea = false;
        dragOriginIsResizeBorder = false;
        dragOriginIsText = false;
        textSelecting = false;
        suppressYarnThisDrag = false;
        if (resizeDragging) {
            resizeDragging = false;
            resizeTugGrabbed = false;
            if (ctrl) ctrl->setResizeTug(false);
        }
        if (fileDragging) {
            fileDragging = false;
            filePushGrabbed = false;
            if (ctrl) ctrl->drop();
        }
        if (!dragging) return;
        dragging = false;
        applyCursor(false, true);
        updateMonitorFor(pt);
        double dipX = (pt.x - monRect.left) / dpiScale;
        double dipY = (pt.y - monRect.top) / dpiScale;
        ensureController(dipX, dipY, now);
        ctrl->pointerMove(dipX, dipY, now);
        releaseYarn(now);
    }

    void handleMouseEvents(double now) {
        MouseEventItem ev{};
        bool woke = false;
        while (mouseRing.pop(ev)) {
            if (suspended || closing) continue;
            if (trayMenu.isOpen() &&
                (ev.msg == WM_LBUTTONDOWN || ev.msg == WM_RBUTTONDOWN || ev.msg == WM_MBUTTONDOWN)) {
                if (trayMenu.containsScreenPoint(ev.pt)) {
                    continue;
                }
                // Fallback outside-click dismiss if a 3rd-party dock prevented foreground activation
                if (!trayMenu.wasJustOpened() && GetForegroundWindow() != trayMenu.hwnd()) {
                    if (trayMenu.isOutsideWorkRect(ev.pt)) trayMenu.markDismissedByTray();
                    trayMenu.close();
                }
            }
            woke = true;
            updateMonitorFor(ev.pt);
            double dipX = (ev.pt.x - monRect.left) / dpiScale;
            double dipY = (ev.pt.y - monRect.top) / dpiScale;
            ensureController(dipX, dipY, now);
            lastMoveMs = now;
            lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);
            switch (ev.msg) {
                case WM_LBUTTONDOWN:
                    if (hasOrigin && !dragFromHook && (now - dragDownMs < 150.0)) {
                        // Already captured milliseconds earlier by pollPointer's hardware rising-edge fallback
                        dragFromHook = true;
                    } else {
                        if (hasOrigin) releaseBallFromInput(ev.pt, now);
                        onPrimaryButtonDown(ev.pt, now, true);
                    }
                    break;
                case WM_LBUTTONUP:
                    releaseBallFromInput(ev.pt, now);
                    break;
                case WM_RBUTTONDOWN:
                    ctrl->press(cat::PawSide::Right, dipX, dipY, now);
                    break;
                case WM_MBUTTONDOWN:
                    ctrl->press(cat::PawSide::Both, dipX, dipY, now);
                    break;
                case WM_MOUSEWHEEL:
                    ctrl->scroll(0.0, static_cast<double>(-ev.delta), now);
                    break;
                case WM_MOUSEHWHEEL:
                    ctrl->scroll(static_cast<double>(ev.delta), 0.0, now);
                    break;
            }
        }
        if (woke && inLowPowerTier.load(std::memory_order_relaxed)) {
            inLowPowerTier.store(false, std::memory_order_relaxed);
            wakeSignaled.store(false, std::memory_order_relaxed);
            armNextTimer(now);
        }
    }

    bool shouldSuppressYarnDrag(bool activeFileDrag) const {
        if (yarnMode == YarnMode::Disabled) return true;
        if (yarnMode == YarnMode::HideOnFileDrag) {
            return activeFileDrag;
        }
        return false;
    }

    void pollPointer(POINT pt, double now) {
        bool asyncDown = queryPrimaryMouseDown();
        bool risingEdge = asyncDown && !prevAsyncPrimaryDown;
        prevAsyncPrimaryDown = asyncDown;
        if (risingEdge && !hasOrigin && !trayMenu.isOpen() && !trayMenu.wasJustDismissedByTray()) {
            // Hardware rising-edge fallback: keeps clicks & yarn drags working even over elevated Admin windows (UIPI)
            onPrimaryButtonDown(pt, now, false);
        }

        if (hasOrigin) {
            if (asyncDown) dragSeenAsyncDown = true;
            if (dragSeenAsyncDown && !asyncDown) {
                // Only force-release via GetAsyncKeyState if hardware press was actually observed during this drag;
                // avoids false instant-cancel when anti-keylogger / remapped mouse / touchpad drivers zero GetAsyncKeyState!
                releaseBallFromInput(pt, now);
            } else if (dragging) {
                if (!selfTest && isWindowMoveSizeActive()) {
                    // Window resize/move started: hide yarn, keep directional cursor visible & brace paws onto border!
                    suppressYarnThisDrag = true;
                    switchYarnToResizeTug();
                } else if (!selfTest && fadeOnTextSelect && isSystemTextCursor()) {
                    // Drag started on margin/blank area and entered text selection: hide yarn, restore cursor & fade cat!
                    suppressYarnThisDrag = true;
                    switchYarnToTextSelect();
                } else if (!selfTest && yarnMode == YarnMode::HideOnFileDrag && isActiveFileDrag()) {
                    // If an OS file drag starts slightly after yarn appeared, seamlessly switch to cursor-visible file push
                    suppressYarnThisDrag = true;
                    switchYarnToFilePush();
                }
            } else if (!fileDragging && !resizeDragging && !textSelecting && !suppressYarnThisDrag) {
                long long dx = pt.x - dragOrigin.x;
                long long dy = pt.y - dragOrigin.y;
                long long distSq = dx * dx + dy * dy;
                bool activeResize = dragOriginIsResizeBorder || (!selfTest && isWindowMoveSizeActive());
                bool activeTextSel = (!activeResize && fadeOnTextSelect && dragOriginIsText);
                bool activeDrag = (!selfTest && !activeResize && !activeTextSel && yarnMode == YarnMode::HideOnFileDrag) ? isActiveFileDrag() : false;
                if (activeResize && distSq >= 4) {
                    // Grabbing a window border/titlebar: never show yarn, never hide resize arrows, play tug animation!
                    suppressYarnThisDrag = true;
                    updateMonitorFor(pt);
                    double dipX = (pt.x - monRect.left) / dpiScale;
                    double dipY = (pt.y - monRect.top) / dpiScale;
                    ensureController(dipX, dipY, now);
                    ctrl->pointerMove(dipX, dipY, now);
                    beginResizeTug();
                } else if (activeTextSel && distSq >= 4) {
                    // Drag-selecting text: keep cursor visible, suppress yarn ball, and fade the cat cleanly so text stays readable!
                    textSelecting = true;
                    suppressYarnThisDrag = true;
                } else if (activeDrag) {
                    // Real OS file drag confirmed: hide yarn with zero flash & enter Stretch push pose
                    suppressYarnThisDrag = true;
                    updateMonitorFor(pt);
                    double dipX = (pt.x - monRect.left) / dpiScale;
                    double dipY = (pt.y - monRect.top) / dpiScale;
                    ensureController(dipX, dipY, now);
                    ctrl->pointerMove(dipX, dipY, now);
                    beginFilePush();
                } else if (distSq >= 9) {
                    if (shouldSuppressYarnDrag(false)) {
                        // Disabled mode: any drag (sliders/windows/files) plays Stretch push pose without yarn
                        suppressYarnThisDrag = true;
                        updateMonitorFor(pt);
                        double dipX = (pt.x - monRect.left) / dpiScale;
                        double dipY = (pt.y - monRect.top) / dpiScale;
                        ensureController(dipX, dipY, now);
                        ctrl->pointerMove(dipX, dipY, now);
                        beginFilePush();
                    } else {
                        // Inside Desktop/Explorer, wait briefly past the OS drag threshold (~10px or 90ms)
                        // so real icon drags trigger SysDragImage/OLE before showing yarn, while blank-area drags show yarn!
                        int waitPx = std::max({GetSystemMetrics(SM_CXDRAG), GetSystemMetrics(SM_CYDRAG), 4}) + 6;
                        bool pastFileAreaGrace = !dragOriginIsFileArea ||
                                                 distSq >= static_cast<long long>(waitPx) * waitPx ||
                                                 (now - dragDownMs >= 90.0);
                        if (pastFileAreaGrace) {
                            dragging = true;
                            if (drawn) applyCursor(true, true);
                            updateMonitorFor(pt);
                            double dipX = (pt.x - monRect.left) / dpiScale;
                            double dipY = (pt.y - monRect.top) / dpiScale;
                            ensureController(dipX, dipY, now);
                            ctrl->pointerMove(dipX, dipY, now);
                            beginYarn(dipX, dipY);
                        }
                    }
                }
            }
        }
        if (!hasPrevPt || prevPt.x != pt.x || prevPt.y != pt.y) {
            hasPrevPt = true;
            prevPt = pt;
            lastMoveMs = now;
            lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);
            updateMonitorFor(pt);
            double dipX = (pt.x - monRect.left) / dpiScale;
            double dipY = (pt.y - monRect.top) / dpiScale;
            ensureController(dipX, dipY, now);
            ctrl->setScale(sizeVal / 100.0);
            ctrl->pointerMove(dipX, dipY, now);
        }

        // Zero-hook rising-edge detection for Ctrl+C/X (backup to WM_CLIPBOARDUPDATE) and Ctrl+V paste!
        if (!selfTest && funAnimations && ctrl) {
            bool ctrlDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            bool copyDown = ctrlDown && (((GetAsyncKeyState('C') & 0x8000) != 0) || ((GetAsyncKeyState('X') & 0x8000) != 0));
            bool pasteDown = ctrlDown && ((GetAsyncKeyState('V') & 0x8000) != 0);
            if (copyDown && !prevCtrlCopyDown) {
                ctrl->onClipboardCopy(now);
            }
            if (pasteDown && !prevCtrlPasteDown) {
                ctrl->onClipboardPaste(now);
            }
            prevCtrlCopyDown = copyDown;
            prevCtrlPasteDown = pasteDown;
        } else {
            prevCtrlCopyDown = false;
            prevCtrlPasteDown = false;
        }
    }

    void renderFrame(double now) {
        if (suspended || closing || !ctrl) return;
        if (fpsStartMs == 0.0) fpsStartMs = now;
        if (now > fpsStartMs + 500.0) {
            fpsFrames++;
            fpsWorstMs = std::max(fpsWorstMs, now - lastTickMs);
            if (now > fpsStartMs + 3500.0) {
                double fps = 1000.0 * fpsFrames / (now - fpsStartMs - 500.0);
                wchar_t tip[128];
                swprintf_s(tip, useEnglish() ? L"CatCursor · fps %.1f worstMs %.1f"
                                             : L"猫猫光标 · fps %.1f worstMs %.1f", fps, fpsWorstMs);
                updateTrayTip(tip);
                fpsStartMs = now;
                fpsFrames = 0;
                fpsWorstMs = 0.0;
            }
        }

        double frameStartMs = nowMs();

        double dt = std::clamp((now - lastTickMs) / 1000.0, 0.001, 0.05);
        lastTickMs = now;

        ctrl->setScale(sizeVal / 100.0);
        ctrl->setFunAnimations(funAnimations);

        // 1) Low-frequency (250ms) OS busy cursor check -> seated Loading spinner (zero overhead)
        if (!selfTest && funAnimations && (now - lastBusyPollMs >= 250.0)) {
            lastBusyPollMs = now;
            if (isSystemBusyCursor()) {
                if (busySinceMs == 0.0) busySinceMs = now;
                ctrl->setSystemLoading(now - busySinceMs >= 150.0);
            } else {
                busySinceMs = 0.0;
                ctrl->setSystemLoading(false);
            }
        } else if (!funAnimations) {
            busySinceMs = 0.0;
            ctrl->setSystemLoading(false);
        }

        const auto& p = ctrl->update(dt, now);

        // 7) Zero-API taskbar edge perch check: if cursor rests near the bottom taskbar edge, dangle tail!
        if (!selfTest && funAnimations && (monRect.bottom - workRect.bottom) >= 16) {
            double workBottomDip = static_cast<double>(workRect.bottom - monRect.top) / dpiScale;
            bool nearBottomTaskbar = (std::fabs(p.hotY - workBottomDip) <= 55.0) && (p.hotY <= workBottomDip + 22.0);
            ctrl->setEdgePerch(nearBottomTaskbar);
        } else if (!selfTest) {
            ctrl->setEdgePerch(false);
        }

        // 9) Outer left/right physical screen edge check for upright WallStretch (zero false triggers on multi-monitor seams!)
        if (!selfTest && funAnimations) {
            int wallSide = 0;
            bool hasHeadroom = (p.y >= 140.0 * p.scale);
            if (hasHeadroom) {
                double edgeZone = std::max(54.0, 68.0 * p.scale);
                bool nearLeft  = (p.hotX <= edgeZone) && (p.x <= edgeZone + 48.0 * p.scale);
                bool nearRight = (p.hotX >= viewW - edgeZone) && (p.x >= viewW - edgeZone - 48.0 * p.scale);
                if (nearLeft || nearRight) {
                    LONG probeY = std::clamp(monRect.top + static_cast<LONG>(std::lround(p.y * dpiScale)),
                                             monRect.top + 10, monRect.bottom - 10);
                    if (nearLeft) {
                        POINT probeL{monRect.left - 16, probeY};
                        if (MonitorFromPoint(probeL, MONITOR_DEFAULTTONULL) == nullptr) wallSide = -1;
                    } else if (nearRight) {
                        POINT probeR{monRect.right + 16, probeY};
                        if (MonitorFromPoint(probeR, MONITOR_DEFAULTTONULL) == nullptr) wallSide = 1;
                    }
                }
            }
            ctrl->setWallEdge(wallSide);
        } else if (!selfTest) {
            ctrl->setWallEdge(0);
        }
        updateWandBend(p.hotX, p.hotY, dt, now);

        // Compute subpixel-exact physical top-left of the size-adaptive DIP cat window
        SpriteBox box = spriteBoxForSize(sizeVal);
        double idealX = std::round(p.x) - box.anchorX;
        double idealY = std::round(p.y) - box.anchorY;
        int physX = monRect.left + static_cast<int>(std::lround(idealX * dpiScale));
        int physY = monRect.top + static_cast<int>(std::lround(idealY * dpiScale));
        double winDipX = (physX - monRect.left) / dpiScale;
        double winDipY = (physY - monRect.top) / dpiScale;

        auto& ctx = catWin.canvas();
        ctx.resetState();
        ctx.clear();
        ctx.save();
        ctx.scale(dpiScale, dpiScale);
        ctx.translate(-winDipX, -winDipY);
        cat::CatRig::DrawOpts opts;
        opts.x = p.x;
        opts.y = p.y;
        opts.scale = p.scale;
        opts.coat = coat;
        opts.hasView = true;
        opts.view[0] = 0.0; opts.view[1] = 0.0; opts.view[2] = viewW; opts.view[3] = viewH;
        opts.showPawPads = showPawPads;
        opts.clipNoteAlpha = p.clipNoteAlpha;
        opts.clipNoteToss = p.clipNoteToss;
        rig.draw(ctx, p.pose, opts);
        ctx.restore();

        // Low-frequency (80ms) I-beam + zero-hook typing & 3rd-party IME candidate window check
        if (!selfTest && (now - lastTextPollMs >= 80.0)) {
            lastTextPollMs = now;

            // Detect keyboard typing without any keyboard hook via GetLastInputInfo vs lastMouseInputTick
            LASTINPUTINFO lii{};
            lii.cbSize = sizeof(lii);
            if (GetLastInputInfo(&lii)) {
                DWORD nowTick = GetTickCount();
                DWORD mouseTick = lastMouseInputTick.load(std::memory_order_relaxed);
                DWORD sinceInput = nowTick - lii.dwTime;
                DWORD sinceMouse = nowTick - mouseTick;
                bool recentNonMouseInput = (sinceInput < 1400u) && (sinceMouse > 160u) &&
                                           (static_cast<LONG>(lii.dwTime - mouseTick) > 80);
                typingActive = recentNonMouseInput;
                if (typingActive || activeIme.visible) {
                    activeIme = findVisibleImeCandidateRect();
                    if (activeIme.visible && activeIme.hwnd && IsWindow(activeIme.hwnd) &&
                        (GetWindowLongW(activeIme.hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) {
                        catWin.placeBehind(activeIme.hwnd);
                    }
                }
            } else {
                typingActive = false;
                activeIme = {};
            }

            if (fadeOnTextSelect) {
                if (isSystemTextCursor(typingActive)) {
                    textLeftSinceMs = 0.0;
                    if (textHoverSinceMs == 0.0) textHoverSinceMs = now;
                    if (now - textHoverSinceMs >= 160.0) textHoverActive = true;
                } else {
                    textHoverSinceMs = 0.0;
                    if (textHoverActive) {
                        if (textLeftSinceMs == 0.0) textLeftSinceMs = now;
                        if (now - textLeftSinceMs >= 240.0) textHoverActive = false;
                    }
                }
            } else {
                textHoverSinceMs = textLeftSinceMs = 0.0;
                textHoverActive = false;
                textSelecting = false;
            }
        } else if (!fadeOnTextSelect) {
            textHoverSinceMs = textLeftSinceMs = 0.0;
            textHoverActive = false;
            textSelecting = false;
        }

        // Check whether a visible IME candidate box overlaps the cat body in physical screen pixels
        bool imeOverlapCat = false;
        if (!selfTest && activeIme.visible) {
            int catPhysX = monRect.left + static_cast<int>(std::lround(p.x * dpiScale));
            int catPhysY = monRect.top  + static_cast<int>(std::lround(p.y * dpiScale));
            RECT catBodyRc{
                catPhysX - static_cast<int>(std::lround(60.0 * p.scale * dpiScale)),
                catPhysY - static_cast<int>(std::lround(84.0 * p.scale * dpiScale)),
                catPhysX + static_cast<int>(std::lround(60.0 * p.scale * dpiScale)),
                catPhysY + static_cast<int>(std::lround(28.0 * p.scale * dpiScale))
            };
            imeOverlapCat = rectsOverlapPad(catBodyRc, activeIme.rc, static_cast<int>(std::lround(16.0 * dpiScale)));
        }

        double maxGlobalAlpha = 255.0 * (std::clamp(opacityPct, 20, 100) / 100.0);
        double contextAlpha = imeOverlapCat       ? 32.0   // ~12% sheer when overlapping IME candidates
                            : (!fadeOnTextSelect) ? 255.0
                            : textSelecting       ? 58.0   // ~23% opacity during active text drag-selection
                            : typingActive        ? 78.0   // ~31% soft translucent while actively typing
                            : textHoverActive     ? 125.0  // ~49% gentle translucent while hovering/editing text
                                                  : 255.0;
        catAlphaTarget = std::min(maxGlobalAlpha, contextAlpha);
        double alphaTau = (imeOverlapCat || textSelecting) ? 0.045 : 0.085;
        catAlpha += (catAlphaTarget - catAlpha) * (1.0 - std::exp(-dt / alphaTau));
        if (std::fabs(catAlpha - catAlphaTarget) < 0.6) catAlpha = catAlphaTarget;
        uint8_t presentAlpha = static_cast<uint8_t>(std::lround(std::clamp(catAlpha, 24.0, 255.0)));

        if (!catWin.present(physX, physY, presentAlpha)) {
            if (drawn && !selfTest) {
                userPaused = true;
                syncActiveState();
                updateTrayTip(trayTipPresentFault());
            }
            return;
        }

        if (fileDragging && !filePushGrabbed) {
            filePushGrabbed = ctrl->grab(0.0, 0.0);
        }
        if (resizeDragging && !resizeTugGrabbed) {
            resizeTugGrabbed = ctrl->setResizeTug(true);
        }

        // Yarn ball window (only allocated & shown while dragging or fading out)
        if (yarnActive) {
            if (yarnHeld) {
                if (!yarnGrabbed) yarnGrabbed = ctrl->grab(yarn.r * 1.45 / p.scale, yarn.r * cat::YarnBall::CE);
                yarnGripTime += dt;
                double g = p.grip.valid ? p.grip.g : 0.0;
                double angle = p.pose.root.yaw;
                double hx = p.hotX, hy = p.hotY + yarn.r * cat::YarnBall::CE;
                double gx = p.grip.valid ? p.grip.x : 0.0;
                double gy = p.grip.valid ? p.grip.y : 0.0;
                double tx = hx + g * (gx + std::sin(angle) * yarn.r * 0.85 - hx);
                double ty = hy + g * (gy + std::cos(angle) * yarn.r * 0.85 * cat::YarnBall::SE - hy);
                double blend = std::max(1.0 - std::exp(-dt / 0.035), std::min(1.0, yarnGripTime / 0.3));
                yarn.carry(yarn.x + (tx - yarn.x) * blend,
                           yarn.z + (ty / cat::YarnBall::SE - yarn.z) * blend, dt);
            } else if (now - yarnReleasedMs >= 900.0) {
                yarnActive = false;
                yarnZState = 0;
                yarnWin.hide(true); // free DIB & scratch buffers to save RAM when not dragging!
            }
            if (yarnActive) {
                yarn.step(dt, yarnHeld);
                double yarnGroundY = yarn.z * cat::YarnBall::SE;
                double halfY = box.yarnDip * 0.5;
                double yIdealX = std::round(yarn.x) - halfY;
                double yIdealY = std::round(yarnGroundY) - halfY;
                int yPhysX = monRect.left + static_cast<int>(std::lround(yIdealX * dpiScale));
                int yPhysY = monRect.top + static_cast<int>(std::lround(yIdealY * dpiScale));
                double yDipX = (yPhysX - monRect.left) / dpiScale;
                double yDipY = (yPhysY - monRect.top) / dpiScale;

                auto& yctx = yarnWin.canvas();
                yctx.resetState();
                yctx.clear();
                yctx.save();
                yctx.scale(dpiScale, dpiScale);
                yctx.translate(-yDipX, -yDipY);
                yarn.draw(yctx);
                yctx.restore();

                bool wasVisible = yarnWin.visible();
                double op = yarnHeld ? 1.0 : std::clamp((900.0 - (now - yarnReleasedMs)) / 500.0, 0.0, 1.0);
                // Sync yarn ball opacity with catAlpha so the ball is never opaque while the cat fades over text!
                uint8_t yarnAlpha = static_cast<uint8_t>(std::lround(std::clamp(op * catAlpha, 0.0, 255.0)));
                yarnWin.present(yPhysX, yPhysY, yarnAlpha);

                // 3D depth-sorted Z-order between cat and yarn ball (with +/-2.5 DIP hysteresis):
                // Cat stays in front when pushing upward/sideways; yarn moves in front only when truly below/ahead of cat.
                double splitY = p.y + yarn.r * 0.35;
                bool wantYarnInFront = (yarnZState == 2) ? (yarnGroundY > splitY - 2.5)
                                                         : (yarnGroundY > splitY + 2.5);
                syncYarnZOrder(wantYarnInFront, !wasVisible);
            }
        }

        // Scheme B real screen-anchored walking pawprints (spawn on exact touchdown, hardware-alpha fade)
        if (showPawprints && p.footprintCount > 0 && !textSelecting && !typingActive && !imeOverlapCat) {
            for (int fi = 0; fi < p.footprintCount; ++fi) {
                const auto& fp = p.footprints[fi];
                spawnPawprint(fp.x, fp.y, fp.angle, fp.scale, now);
            }
        }
        updatePawprints(now);

        // Periodically reaffirm topmost Z-order only if another topmost window actually covers us
        // (skip while an IME candidate window is visible so we never jump above 3rd-party IME bars!)
        if (now - lastTopmostMs > 2500.0 && !trayMenu.isOpen() && !activeIme.visible) {
            lastTopmostMs = now;
            if (yarnActive && yarnWin.visible()) {
                LayeredSprite& frontWin = (yarnZState == 2) ? yarnWin : catWin;
                LayeredSprite& backWin  = (yarnZState == 2) ? catWin  : yarnWin;
                if (frontWin.isCoveredByOtherTopmost(backWin.hwnd())) {
                    SetWindowPos(frontWin.hwnd(), HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                    backWin.placeBehind(frontWin.hwnd());
                    for (auto& s : pawPool) if (s.active && s.win.visible()) s.win.placeBehind(backWin.hwnd());
                }
            } else {
                if (catWin.isCoveredByOtherTopmost(nullptr)) {
                    catWin.ensureTopmost(nullptr);
                    for (auto& s : pawPool) if (s.active && s.win.visible()) s.win.placeBehind(catWin.hwnd());
                }
            }
        }

        if (!drawn) {
            drawn = true;
            if (!selfTest && !suspended && activeEvent && WaitForSingleObject(activeEvent, 0) != WAIT_OBJECT_0) {
                applyCursor(false, true);
            }
        }

        double renderElapsed = nowMs() - frameStartMs;
        if (renderElapsed >= 0.0 && renderElapsed < 100.0) {
            avgRenderMs = avgRenderMs * 0.9 + renderElapsed * 0.1;
        }
    }

    bool installMouseHook();
    void uninstallMouseHook();

    void syncActiveState() {
        if (selfTest || closing) return;
        bool wantSuspend = userPaused || (autoPauseFullscreen && autoPaused);
        if (wantSuspend == suspended) {
            if (suspended) {
                updateTrayTip(cursorFaulted ? trayTipCursorFault()
                                            : (userPaused ? trayTipPaused() : trayTipSilent()));
            }
            return;
        }
        suspended = wantSuspend;
        dragging = false;
        fileDragging = false;
        filePushGrabbed = false;
        resizeDragging = false;
        resizeTugGrabbed = false;
        hasOrigin = hasPrevPt = false;
        dragSeenAsyncDown = dragFromHook = false;
        dragOriginIsFileArea = dragOriginIsResizeBorder = dragOriginIsText = textSelecting = suppressYarnThisDrag = false;
        textHoverActive = false;
        typingActive = false;
        lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);
        activeIme = {};
        textHoverSinceMs = textLeftSinceMs = 0.0;
        catAlpha = catAlphaTarget = 255.0 * (std::clamp(opacityPct, 20, 100) / 100.0);
        inLowPowerTier.store(false, std::memory_order_relaxed);
        wakeSignaled.store(false, std::memory_order_relaxed);
        yarnHeld = false;
        yarnActive = false;
        yarnZState = 0;
        yarnWin.hide(true);
        clearPawprints(false);
        wandBx = wandBy = wandBvx = wandBvy = wandSmVx = wandSmVy = 0.0;
        wandQx = wandQy = 0;
        wandInited = false;
        if (suspended) {
            if (waitTimer) CancelWaitableTimer(waitTimer);
            uninstallMouseHook();
            if (!restoreCursor()) {
                bool shouldNotify = !cursorFaulted;
                cursorFaulted = true;
                if (shouldNotify && msgHwnd) PostMessageW(msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
            }
            ctrl.reset();
            catWin.hide(false);
            updateTrayTip(cursorFaulted ? trayTipCursorFault()
                                        : (userPaused ? trayTipPaused() : trayTipSilent()));
        } else {
            if (cursorFaulted && !restoreCursor()) {
                suspended = true;
                userPaused = true;
                if (msgHwnd) PostMessageW(msgHwnd, WM_APP_CURSOR_ERROR, 0, 0);
                updateTrayTip(trayTipCursorFault());
                return;
            }
            if (!installMouseHook()) {
                suspended = true;
                userPaused = true;
                updateTrayTip(trayTipHookFault());
                return;
            }
            cursorFaulted = false;
            prevAsyncPrimaryDown = queryPrimaryMouseDown();
            POINT pt{};
            GetCursorPos(&pt);
            updateMonitorFor(pt, true);
            double now = nowMs();
            pollPointer(pt, now);
            renderFrame(now);
            if (suspended) return; // renderFrame may re-pause if present() failed
            if (drawn && (!activeEvent || WaitForSingleObject(activeEvent, 0) != WAIT_OBJECT_0)) {
                applyCursor(false, true);
            }
            if (funAnimations && ctrl) ctrl->meow(0.65);
            updateTrayTip(trayTipRunning());
            armNextTimer(now);
        }
    }

    void togglePause() {
        if (selfTest) return;
        userPaused = !userPaused;
        syncActiveState();
    }

    void checkFullscreen() {
        if (selfTest || closing) return;
        // 500ms low-frequency safeguard: catch silent boot-time/driver resolution or DPI switches
        // even if a display driver skips broadcasting WM_DISPLAYCHANGE / WM_DPICHANGED.
        refreshDisplayMetrics(!suspended);
        bool fs = autoPauseFullscreen ? isFullscreenOrGameActive() : false;
        if (fs != autoPaused) {
            autoPaused = fs;
            syncActiveState();
        }
    }

    void armNextTimer(double now) {
        if (!waitTimer || suspended || closing) return;
        bool alphaFading = (std::fabs(catAlpha - catAlphaTarget) > 1.5);
        bool pawFading = hasActivePawprints();
        int tier = (ctrl && !yarnActive && !isWandSettling() && !alphaFading && (now - lastMoveMs > 350.0)) ? ctrl->motionTier() : 0;
        if (pawFading && tier > 1) tier = 1; // keep smooth 60Hz hardware fade while pawprints are visible
        int monitorCap = std::clamp(monHz, 60, 120);
        // Keep CPU headroom on slower laptops/iGPUs so rendering never saturates a core
        int budgetHz = std::clamp(static_cast<int>(420.0 / std::max(avgRenderMs, 1.0)), 30, monitorCap);
        int activeHz = (fpsCap > 0) ? fpsCap : budgetHz;
        int targetHz = (tier == 2) ? std::min(30, activeHz)
                     : (tier == 1) ? std::min(60, activeHz)
                                   : activeHz;
        lastTargetHz_ = targetHz;
        bool lowPower = (targetHz < activeHz);
        inLowPowerTier.store(lowPower, std::memory_order_relaxed);
        if (!lowPower) wakeSignaled.store(false, std::memory_order_relaxed);
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(10000000.0 / targetHz);
        SetWaitableTimer(waitTimer, &due, 0, nullptr, nullptr, FALSE);
    }
};

// Dedicated lightweight WH_MOUSE_LL thread: never shares the render thread, so mouse input never stutters.
struct HookThreadInit {
    App* app = nullptr;
    HANDLE readyEvent = nullptr;
    bool ok = false;
};

LRESULT CALLBACK mouseHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code >= 0 && g_app && g_app->hookActive.load(std::memory_order_acquire)) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);
        g_app->lastMouseInputTick.store(ms ? ms->time : GetTickCount(), std::memory_order_relaxed);
        if (wParam == WM_MOUSEMOVE) {
            if (g_app->inLowPowerTier.load(std::memory_order_relaxed)) {
                if (!g_app->wakeSignaled.exchange(true, std::memory_order_acq_rel)) {
                    PostMessageW(g_app->msgHwnd, WM_APP_WAKE, 0, 0);
                }
            }
        } else if (ms) {
            int delta = static_cast<short>(HIWORD(ms->mouseData));
            g_app->mouseRing.push({static_cast<UINT>(wParam), ms->pt, delta});
            PostMessageW(g_app->msgHwnd, WM_APP_MOUSE, 0, 0);
        }
    }
    return CallNextHookEx(nullptr, code, wParam, lParam);
}

DWORD WINAPI mouseHookThreadProc(LPVOID param) {
    auto* init = static_cast<HookThreadInit*>(param);
    App* app = init->app;
    HANDLE readyEv = init->readyEvent;

    // Ensure message queue exists before signaling ready
    MSG msg{};
    PeekMessageW(&msg, nullptr, 0, 0, PM_NOREMOVE);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    HHOOK hk = SetWindowsHookExW(WH_MOUSE_LL, mouseHookProc, app->hInst, 0);
    init->ok = (hk != nullptr);
    SetEvent(readyEv);
    if (!hk) return 1;

    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        // Message pump only services WH_MOUSE_LL and WM_QUIT
    }
    UnhookWindowsHookEx(hk);
    return 0;
}

bool App::installMouseHook() {
    if (hookThread) return true;
    HANDLE readyEv = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!readyEv) return false;

    HookThreadInit init{this, readyEv, false};
    hookActive.store(true, std::memory_order_release);
    hookThread = CreateThread(nullptr, 0, mouseHookThreadProc, &init, 0, &hookThreadId);
    if (!hookThread) {
        hookActive.store(false, std::memory_order_release);
        CloseHandle(readyEv);
        return false;
    }
    DWORD waitRes = WaitForSingleObject(readyEv, 3000);
    CloseHandle(readyEv);
    if (waitRes != WAIT_OBJECT_0 || !init.ok) {
        uninstallMouseHook();
        return false;
    }
    return true;
}

void App::uninstallMouseHook() {
    hookActive.store(false, std::memory_order_release);
    if (hookThread) {
        if (hookThreadId != 0) {
            PostThreadMessageW(hookThreadId, WM_QUIT, 0, 0);
        }
        WaitForSingleObject(hookThread, 2000);
        CloseHandle(hookThread);
        hookThread = nullptr;
        hookThreadId = 0;
    }
}

DWORD WINAPI guardWatcherProc(LPVOID param) {
    auto* app = static_cast<App*>(param);
    if (app && app->guardProc) {
        WaitForSingleObject(app->guardProc, INFINITE);
        if (!app->closing && app->msgHwnd) {
            PostMessageW(app->msgHwnd, WM_APP_GUARD_DEAD, 0, 0);
        }
    }
    return 0;
}

LRESULT CALLBACK spriteWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (g_app && (msg == WM_DISPLAYCHANGE || msg == kMsgDpiChanged)) {
        g_app->refreshDisplayMetrics(true);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK msgWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_app && msg == g_app->taskbarCreatedMsg && msg != 0) {
        if (!g_app->addTrayIconWithRetry()) g_app->handleTrayUnavailable();
        g_app->refreshDisplayMetrics(true);
        return 0;
    }
    switch (msg) {
        case WM_DISPLAYCHANGE:
        case kMsgDpiChanged:
            if (g_app) g_app->refreshDisplayMetrics(true);
            return 0;
        case WM_SETTINGCHANGE:
            if (g_app && (wp == SPI_SETWORKAREA || wp == 0)) {
                g_app->refreshDisplayMetrics(true);
            }
            return 0;
        case WM_APP_TRAY:
            if (g_app) {
                if (lp == WM_LBUTTONDBLCLK) g_app->togglePause();
                else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) g_app->showTrayMenu();
            }
            return 0;
        case WM_CLIPBOARDUPDATE:
            if (g_app && !g_app->suspended && !g_app->closing && g_app->funAnimations && g_app->ctrl) {
                g_app->ctrl->onClipboardCopy(nowMs());
                if (g_app->inLowPowerTier.load(std::memory_order_relaxed)) {
                    g_app->inLowPowerTier.store(false, std::memory_order_relaxed);
                    g_app->wakeSignaled.store(false, std::memory_order_relaxed);
                    g_app->armNextTimer(nowMs());
                }
            }
            return 0;
        case WM_APP_MOUSE:
            if (g_app) g_app->handleMouseEvents(nowMs());
            return 0;
        case WM_APP_WAKE:
            if (g_app && !g_app->suspended && !g_app->closing) {
                g_app->inLowPowerTier.store(false, std::memory_order_relaxed);
                g_app->wakeSignaled.store(false, std::memory_order_relaxed);
                double now = nowMs();
                POINT pt{};
                GetCursorPos(&pt);
                g_app->pollPointer(pt, now);
                g_app->renderFrame(now);
                g_app->armNextTimer(now);
            }
            return 0;
        case WM_APP_RELOAD:
            if (g_app) g_app->reloadPrefs();
            return 0;
        case WM_APP_CURSOR_ERROR:
            if (g_app && !g_app->closing) {
                g_app->userPaused = true;
                g_app->syncActiveState();
                bool needsManualRestore = g_app->activeEvent &&
                    WaitForSingleObject(g_app->activeEvent, 0) == WAIT_OBJECT_0;
                if (needsManualRestore) showCursorRestoreError(hwnd, g_app->useEnglish());
            }
            return 0;
        case WM_APP_GUARD_DEAD:
            if (g_app && !g_app->closing) {
                g_app->restoreCursorForExit();
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_TIMER:
            if (g_app && wp == IDT_FULLSCREEN_CHECK) {
                g_app->checkFullscreen();
            }
            return 0;
        case WM_HOTKEY:
            if (g_app && static_cast<int>(wp) == kPauseHotkeyId && !g_app->closing && !g_app->hotkeyRecording) {
                if (g_app->trayMenu.isOpen() && !g_app->trayMenu.isRecordingHotkey()) {
                    g_app->trayMenu.close();
                }
                g_app->togglePause();
            }
            return 0;
        case WM_COMMAND:
            if (g_app) {
                g_app->handleCommand(LOWORD(wp));
            }
            return 0;
        case WM_QUERYENDSESSION:
        case WM_ENDSESSION:
            if (g_app) g_app->restoreCursor();
            return TRUE;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int runGuard(DWORD parentPid) {
    std::wstring evName = activeEventName(parentPid);
    std::wstring readyName = evName + L".Ready";
    HANDLE hActive = OpenEventW(SYNCHRONIZE, FALSE, evName.c_str());
    HANDLE hParent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    HANDLE hReady  = OpenEventW(EVENT_MODIFY_STATE, FALSE, readyName.c_str());
    if (!hActive || !hParent || !hReady) {
        if (hActive) CloseHandle(hActive);
        if (hParent) CloseHandle(hParent);
        if (hReady) CloseHandle(hReady);
        return 1;
    }
    SetEvent(hReady);
    CloseHandle(hReady);

    // Aggressively trim working set while idle waiting (~0.5 MB RAM!)
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    WaitForSingleObject(hParent, INFINITE);
    if (WaitForSingleObject(hActive, 0) == WAIT_OBJECT_0) {
        cat::LaserCursor::restore();
    }
    CloseHandle(hActive);
    CloseHandle(hParent);
    return 0;
}

// Ajout Lazuli : --preview <image.png> "<apparence>" [nombre de poses]. Fond transparent, poses côte à côte.
int runPreview(const std::wstring& out, const std::string& look, int count) {
    if (!cat::g_look.parse(look)) return 3;
    struct Pose { cat::ClipId clip; double t, yaw, x, y; };
    const Pose poses[] = {{cat::ClipId::Idle, 0.0, -32 * cat::DEG, 100, 132}, {cat::ClipId::Walk, 0.30, 62 * cat::DEG, 100, 132},
                          {cat::ClipId::Idle, 0.40, 150 * cat::DEG, 100, 132}, {cat::ClipId::Sleep, 0.40, -30 * cat::DEG, 100, 126}};
    count = std::clamp(count, 1, 4);
    constexpr int N = 320;
    const int W = N * count;
    cat::CatRig rig;
    const auto& clips = cat::CatClips::instance();
    cat::Canvas2D canvas;
    canvas.resize(N, N, nullptr);
    std::vector<uint32_t> all(static_cast<size_t>(W) * N);
    for (int i = 0; i < count; ++i) {
        const Pose& s = poses[i];
        cat::CatPose pose = clips.eval(s.clip, s.t, s.yaw, 1.0);
        pose.root.yaw += s.yaw;
        canvas.resetState();
        canvas.clear();
        canvas.save();
        canvas.scale(N / 200.0, N / 200.0);
        cat::CatRig::DrawOpts o;
        o.x = s.x; o.y = s.y + 22; o.scale = 1.12;
        o.coat = cat::CatCoat::Custom;
        rig.draw(canvas, pose, o);
        canvas.restore();
        for (int y = 0; y < N; ++y) std::copy_n(canvas.pixels() + static_cast<size_t>(y) * N, N, all.data() + static_cast<size_t>(y) * W + static_cast<size_t>(i) * N);
    }
    return savePremulBgraAsPng(out, all.data(), W, N, false) ? 0 : 1;
}

int runRenderSamples(const std::wstring& outDir) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    cat::CatRig rig;
    const auto& clips = cat::CatClips::instance();
    cat::Canvas2D canvas;
    constexpr int W = 450, H = 450;
    constexpr double DPI = 1.5;
    canvas.resize(W, H, nullptr);

    struct Sample {
        const wchar_t* filename;
        cat::CatCoat coat;
        cat::ClipId clip;
        double t;
        double yaw;
        bool withYarn;
    };
    const Sample samples[] = {
        {L"01_black_idle.png",    cat::CatCoat::Black,  cat::ClipId::Idle,     0.0,  -45 * cat::DEG, false},
        {L"02_black_run.png",     cat::CatCoat::Black,  cat::ClipId::Run,      0.25, -45 * cat::DEG, false},
        {L"03_black_paw.png",     cat::CatCoat::Black,  cat::ClipId::PawLeft,  0.42, -45 * cat::DEG, false},
        {L"04_black_sleep.png",   cat::CatCoat::Black,  cat::ClipId::Sleep,    0.35, -45 * cat::DEG, false},
        {L"05_black_spin.png",    cat::CatCoat::Black,  cat::ClipId::SpinFall, 0.70, -45 * cat::DEG, false},
        {L"06_black_purr.png",    cat::CatCoat::Black,  cat::ClipId::Purr360,  0.45, -45 * cat::DEG, false},
        {L"07_black_meow.png",    cat::CatCoat::Black,  cat::ClipId::Meow,     0.35, -30 * cat::DEG, false},
        {L"08_orange_idle.png",   cat::CatCoat::Orange, cat::ClipId::Idle,     0.15, -45 * cat::DEG, false},
        {L"09_orange_yarn.png",   cat::CatCoat::Orange, cat::ClipId::Stretch,  0.25, -45 * cat::DEG, true},
        {L"10_calico_frontL.png", cat::CatCoat::Calico, cat::ClipId::Idle,     0.0,  -45 * cat::DEG, false},
        {L"11_calico_frontR.png", cat::CatCoat::Calico, cat::ClipId::Idle,     0.15,  45 * cat::DEG, false},
        {L"12_calico_back.png",   cat::CatCoat::Calico, cat::ClipId::Walk,     0.30, 145 * cat::DEG, false},
        {L"13_calico_sleep.png",  cat::CatCoat::Calico, cat::ClipId::Sleep,    0.35, -45 * cat::DEG, false},
        {L"14_calico_meow.png",   cat::CatCoat::Calico, cat::ClipId::Meow,     0.35, -20 * cat::DEG, false},
        {L"15_calico_yarn.png",   cat::CatCoat::Calico, cat::ClipId::Stretch,  0.25, -45 * cat::DEG, true},
        {L"16_jianzhou_front.png", cat::CatCoat::Jianzhou, cat::ClipId::Idle,     0.0,              0.0, false},
        {L"17_jianzhou_walk.png",  cat::CatCoat::Jianzhou, cat::ClipId::Walk,     0.30,  54 * cat::DEG, false},
        {L"18_jianzhou_back.png",  cat::CatCoat::Jianzhou, cat::ClipId::Idle,     0.40, 158 * cat::DEG, false},
        {L"19_jianzhou_sleep.png", cat::CatCoat::Jianzhou, cat::ClipId::Sleep,    0.40, -22 * cat::DEG, false},
        {L"20_jianzhou_meow.png",  cat::CatCoat::Jianzhou, cat::ClipId::Meow,     0.35, -20 * cat::DEG, false},
        {L"21_jianzhou_yarn.png",  cat::CatCoat::Jianzhou, cat::ClipId::Stretch,  0.25, -45 * cat::DEG, true},
        {L"22_pounce_wiggle.png",  cat::CatCoat::Calico,   cat::ClipId::PounceWiggle, 0.35, -45 * cat::DEG, false},
        {L"23_big_stretch.png",    cat::CatCoat::Calico,   cat::ClipId::BigStretch,   0.32, -45 * cat::DEG, false},
        {L"24_head_shake.png",     cat::CatCoat::Jianzhou, cat::ClipId::HeadShake,    0.35, -35 * cat::DEG, false},
        {L"25_groom_paw.png",      cat::CatCoat::Jianzhou, cat::ClipId::GroomPaw,     0.45, -30 * cat::DEG, false},
        {L"26_tail_chase.png",     cat::CatCoat::Orange,   cat::ClipId::TailChase,    0.40, -45 * cat::DEG, false},
        {L"28_calico_sleep_a.png",   cat::CatCoat::Calico,   cat::ClipId::Sleep,      0.05, -62 * cat::DEG, false},
        {L"29_calico_sleep_b.png",   cat::CatCoat::Calico,   cat::ClipId::Sleep,      0.55, -32 * cat::DEG, false},
        {L"30_calico_sleep_c.png",   cat::CatCoat::Calico,   cat::ClipId::Sleep,      0.80, -75 * cat::DEG, false},
        {L"31_jianzhou_sleep_a.png", cat::CatCoat::Jianzhou, cat::ClipId::Sleep,      0.10, -52 * cat::DEG, false},
        {L"32_jianzhou_sleep_b.png", cat::CatCoat::Jianzhou, cat::ClipId::Sleep,      0.55, -72 * cat::DEG, false},
        {L"33_jianzhou_walk_side.png", cat::CatCoat::Jianzhou, cat::ClipId::Walk,     0.25, -85 * cat::DEG, false},
        {L"34_spin_ccw_mid.png",       cat::CatCoat::Calico,   cat::ClipId::SpinFall, 0.22, -45 * cat::DEG, false},
        {L"35_spin_cw_mid.png",        cat::CatCoat::Calico,   cat::ClipId::SpinFall, 0.22,  45 * cat::DEG, false},
        {L"36_wall_paw1_left.png",     cat::CatCoat::Calico,   cat::ClipId::WallStretch, 0.165,-78 * cat::DEG, false},
        {L"37_wall_paw4_left.png",     cat::CatCoat::Calico,   cat::ClipId::WallStretch, 0.435,-78 * cat::DEG, false},
        {L"38_wall_peak_left.png",     cat::CatCoat::Calico,   cat::ClipId::WallStretch, 0.66, -78 * cat::DEG, false},
        {L"39_wall_peak_right.png",    cat::CatCoat::Jianzhou, cat::ClipId::WallStretch, 0.66,  78 * cat::DEG, false},
        {L"40_wall_peak_orange.png",   cat::CatCoat::Orange,   cat::ClipId::WallStretch, 0.66, -78 * cat::DEG, false},
        {L"41_wall_slide_down.png",    cat::CatCoat::Calico,   cat::ClipId::WallStretch, 0.89, -78 * cat::DEG, false},
    };

    for (const auto& s : samples) {
        double sDir = (wcscmp(s.filename, L"35_spin_cw_mid.png") == 0) ? -1.0 : 1.0;
        cat::CatPose pose = clips.eval(s.clip, s.t, s.yaw, sDir);
        pose.root.yaw += s.yaw;
        canvas.resetState();
        canvas.clear();
        canvas.save();
        canvas.scale(DPI, DPI);

        cat::CatRig::DrawOpts opts;
        opts.x = 150.0;
        opts.y = 190.0;
        opts.scale = 1.0;
        opts.coat = s.coat;
        opts.hasView = true;
        opts.view[0] = 0; opts.view[1] = 0; opts.view[2] = 300; opts.view[3] = 300;
        if (wcscmp(s.filename, L"10_calico_frontL.png") == 0) {
            // Also emit a dedicated clipboard-note sample right alongside the standard samples
            cat::CatRig::DrawOpts noteOpts = opts;
            noteOpts.clipNoteAlpha = 1.0;
            noteOpts.clipNoteToss = 0.0;
            rig.draw(canvas, pose, noteOpts);
            canvas.restore();
            savePremulBgraAsPng(outDir + L"\\27_clip_note.png", canvas.pixels(), W, H, true);
            canvas.resetState();
            canvas.clear();
            canvas.save();
            canvas.scale(DPI, DPI);
        }
        rig.draw(canvas, pose, opts);

        if (s.withYarn) {
            cat::YarnBall yb;
            yb.beginAt(120.0, 200.0, 300.0, 300.0, 1.0);
            yb.carry(110.0, yb.z + 5.0, 0.016);
            yb.step(0.016, true);
            yb.draw(canvas);
        }
        canvas.restore();
        savePremulBgraAsPng(outDir + L"\\" + s.filename, canvas.pixels(), W, H, true);
    }

    // Extra visual verification sheets for 3D pink paw pads (all 4 coats) + soft-pink blossom pawprint trail
    {
        const Sample padSamples[] = {
            {L"42_pads_black_paw.png",     cat::CatCoat::Black,    cat::ClipId::PawLeft,     0.24, -28 * cat::DEG, false},
            {L"43_pads_black_spin.png",    cat::CatCoat::Black,    cat::ClipId::SpinFall,    0.66, -35 * cat::DEG, false},
            {L"44_pads_calico_spin.png",   cat::CatCoat::Calico,   cat::ClipId::SpinFall,    0.66, -35 * cat::DEG, false},
            {L"45_pads_orange_paw.png",    cat::CatCoat::Orange,   cat::ClipId::PawLeft,     0.24, -28 * cat::DEG, false},
            {L"46_pads_jianzhou_spin.png", cat::CatCoat::Jianzhou, cat::ClipId::SpinFall,    0.66, -35 * cat::DEG, false},
            {L"48_pads_orange_spin.png",   cat::CatCoat::Orange,   cat::ClipId::SpinFall,    0.66, -35 * cat::DEG, false},
            {L"49_pads_orange_roll.png",   cat::CatCoat::Orange,   cat::ClipId::Roll,        0.50, -35 * cat::DEG, false},
        };
        for (const auto& s : padSamples) {
            cat::CatPose pose = clips.eval(s.clip, s.t, s.yaw, 1.0);
            pose.root.yaw += s.yaw;
            canvas.resetState();
            canvas.clear();
            canvas.save();
            canvas.scale(DPI, DPI);
            cat::CatRig::DrawOpts opts;
            opts.x = 150.0; opts.y = 190.0; opts.scale = 1.0; opts.coat = s.coat;
            opts.hasView = true; opts.view[0] = 0; opts.view[1] = 0; opts.view[2] = 300; opts.view[3] = 300;
            rig.draw(canvas, pose, opts);
            canvas.restore();
            savePremulBgraAsPng(outDir + L"\\" + s.filename, canvas.pixels(), W, H, true);
        }

        // Pawprint trail preview on split light + dark backdrop (showing real fade-out progression!)
        cat::Canvas2D trail;
        constexpr int TW = 540, TH = 220;
        trail.resize(TW, TH, nullptr);
        trail.clear();
        trail.setFillStyle(cat::RGBA::fromHex(0xF5F2EE));
        trail.beginPath(); trail.moveTo(0, 0); trail.lineTo(TW * 0.5, 0); trail.lineTo(TW * 0.5, TH); trail.lineTo(0, TH); trail.closePath(); trail.fill();
        trail.setFillStyle(cat::RGBA::fromHex(0x1E2026));
        trail.beginPath(); trail.moveTo(TW * 0.5, 0); trail.lineTo(TW, 0); trail.lineTo(TW, TH); trail.lineTo(TW * 0.5, TH); trail.closePath(); trail.fill();

        trail.save();
        trail.scale(1.5, 1.5);
        for (int i = 0; i < 6; ++i) {
            double alpha = (0.18 + 0.07 * i); // older -> newer fade progression up to ~53%
            double px = 42.0 + i * 48.0;
            double py = 74.0 + ((i & 1) ? 9.0 : -9.0);
            trail.setGlobalAlpha(alpha);
            cat::CatRig::drawPawprint(trail, px, py, 1.38 + ((i & 1) ? 0.08 : -0.08), 0.92);
        }
        trail.setGlobalAlpha(1.0);
        cat::CatRig::drawPawprint(trail, 56.0, 118.0, 0.0, 2.0);
        cat::CatRig::drawPawprint(trail, 304.0, 118.0, 0.0, 2.0);
        trail.restore();
        savePremulBgraAsPng(outDir + L"\\47_pawprints_preview.png", trail.pixels(), TW, TH, false);
    }
    return 0;
}

int runRenderCursors(const std::wstring& outPath) {
    // 3x3 directional bend matrix (Left/Center/Right x Up/Center/Down) inside 32x32 logical box (4x zoom = 128x128 cell)
    constexpr int CELL = 128;
    constexpr int W = CELL * 3, H = CELL * 3;
    cat::Canvas2D c;
    c.resize(W, H, nullptr);
    c.clear();

    const double bVals[3] = {-1.0, 0.0, 1.0};
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            double x0 = col * CELL, y0 = row * CELL;
            bool dark = ((row + col) & 1) == 1;
            c.setFillStyle(dark ? cat::RGBA::fromHex(0x2B2D30) : cat::RGBA::fromHex(0xF3F4F6));
            c.beginPath();
            c.moveTo(x0, y0); c.lineTo(x0 + CELL, y0); c.lineTo(x0 + CELL, y0 + CELL); c.lineTo(x0, y0 + CELL);
            c.closePath(); c.fill();

            // Subtle crosshair at the fixed click hotspot so we can visually confirm 0-px hotspot drift!
            double sc = 4.0;
            double hx = x0 + cat::LaserCursor::HOT_X * sc;
            double hy = y0 + cat::LaserCursor::HOT_Y * sc;
            c.setStrokeStyle(dark ? cat::RGBA{220, 225, 235, 110} : cat::RGBA{70, 75, 85, 110});
            c.setLineWidth(1.5);
            c.beginPath();
            c.moveTo(hx - 8, hy - 8); c.lineTo(hx + 8, hy + 8);
            c.moveTo(hx + 8, hy - 8); c.lineTo(hx - 8, hy + 8);
            c.stroke();

            cat::LaserCursor::drawCatnipWand(c, x0, y0, sc, bVals[col], bVals[row]);
        }
    }

    // Verify 48x48 bounding box at neutral AND extreme bend states (confirm zero clipping inside 48x48!)
    std::ofstream f(std::filesystem::path(getExeDir() + L"\\build\\wand_bbox.txt"), std::ios::trunc);
    for (double by : {-1.0, 0.0, 1.0}) {
        for (double bx : {-1.0, 0.0, 1.0}) {
            cat::Canvas2D c48;
            c48.resize(48, 48, nullptr);
            c48.clear();
            cat::LaserCursor::drawCatnipWand(c48, 0.0, 0.0, 48.0 / 32.0, bx, by);
            int minX = 48, minY = 48, maxX = -1, maxY = -1;
            for (int y = 0; y < 48; ++y) {
                for (int x = 0; x < 48; ++x) {
                    if ((c48.pixels()[y * 48 + x] >> 24) > 20) {
                        minX = std::min(minX, x); minY = std::min(minY, y);
                        maxX = std::max(maxX, x); maxY = std::max(maxY, y);
                    }
                }
            }
            bool clipped = (minX == 0 || minY == 0 || maxX == 47 || maxY == 47);
            f << "b=(" << bx << "," << by << ") bbox=(" << minX << "," << minY << ")..(" << maxX << "," << maxY
              << ") W=" << (maxX - minX + 1) << " H=" << (maxY - minY + 1)
              << (clipped ? " CLIPPED!" : " ok") << "\n";
        }
    }
    // Also render extra cursor sheet (CatnipWand + LaserDot + Black Dot + 5 green/red resize arrows) alongside outPath
    {
        constexpr int COLS = 6, ROWS = 3;
        cat::Canvas2D ex;
        ex.resize(CELL * COLS, CELL * ROWS, nullptr);
        ex.clear();
        for (int row = 0; row < ROWS; ++row) {
            for (int col = 0; col < COLS; ++col) {
                double x0 = col * CELL, y0 = row * CELL;
                bool dark = ((row + col) & 1) == 1;
                ex.setFillStyle(dark ? cat::RGBA::fromHex(0x2B2D30) : cat::RGBA::fromHex(0xF3F4F6));
                ex.beginPath();
                ex.moveTo(x0, y0); ex.lineTo(x0 + CELL, y0); ex.lineTo(x0 + CELL, y0 + CELL); ex.lineTo(x0, y0 + CELL);
                ex.closePath(); ex.fill();
                double sc = 4.0;
                if (row == 2) {
                    if (col < 2) cat::LaserCursor::drawDot(ex, x0, y0, sc);
                } else if (col == 0) {
                    if (row == 0) cat::LaserCursor::drawCatnipWand(ex, x0, y0, sc, 0.0, 0.0);
                    else cat::LaserCursor::drawLaserDot(ex, x0, y0, sc);
                } else {
                    cat::LaserCursor::drawResizeArrow(ex, x0, y0, sc, col - 1, row == 1);
                }
            }
        }
        savePremulBgraAsPng(getExeDir() + L"\\build\\cursors_extra.png", ex.pixels(), CELL * COLS, CELL * ROWS, false);
    }
    return savePremulBgraAsPng(outPath, c.pixels(), W, H, false) ? 0 : 1;
}

int runRenderMenu(const std::wstring& outDir) {
    CreateDirectoryW(outDir.c_str(), nullptr);
    cat::LiquidGlassMenu menu;
    cat::LiquidGlassMenu::State st;
    st.coat = 2;        // Calico
    st.sizeVal = 78;    // Medium
    st.cursorStyle = 0; // CatnipWand
    st.yarnMode = 1;    // HideOnFileDrag
    st.fpsCap = 0;      // Auto
    st.langMode = 0;    // Auto
    st.isEnglish = false;
    st.autoPauseFs = true;
    st.funAnims = true;
    st.textFade = true;
    st.hideCapture = false;
    st.autoStart = true;
    st.pauseHotkeyEnabled = true;
    st.pauseHotkeyActive = true;
    st.pauseHotkey = L"Alt+Q";

    std::vector<uint32_t> px;
    int w = 0, h = 0;
    bool ok = true;
    // 1) Dark ZH: Main compact 8-row menu + "互动与跟随" grouped submenu open
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, true, px, w, h, 3) ||
        !savePremulBgraAsPng(outDir + L"\\menu_dark_zh.png", px.data(), w, h, false)) {
        ok = false;
    }
    // 2) Light ZH: Main compact 8-row menu + "系统设置" grouped submenu open
    st.coat = 3;
    st.sizeVal = 116;
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, false, px, w, h, 4) ||
        !savePremulBgraAsPng(outDir + L"\\menu_light_zh.png", px.data(), w, h, false)) {
        ok = false;
    }
    // 3) Dark EN: Main compact 8-row menu + "Behavior & Follow" grouped submenu open
    st.coat = 3;
    st.sizeVal = 78;
    st.langMode = 2;
    st.isEnglish = true;
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, true, px, w, h, 3) ||
        !savePremulBgraAsPng(outDir + L"\\menu_dark_en.png", px.data(), w, h, false)) {
        ok = false;
    }
    // 4) Light EN: Main compact 8-row menu + "System Settings" grouped submenu open
    st.coat = 1;
    st.sizeVal = 116;
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, false, px, w, h, 4) ||
        !savePremulBgraAsPng(outDir + L"\\menu_light_en.png", px.data(), w, h, false)) {
        ok = false;
    }
    // 5) Dark ZH: "全局透明度" slider submenu open
    st.isEnglish = false;
    st.opacityPct = 75;
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, true, px, w, h, 6) ||
        !savePremulBgraAsPng(outDir + L"\\menu_opacity_zh.png", px.data(), w, h, false)) {
        ok = false;
    }
    // 6) Dark ZH: "暂停快捷键" submenu open right beside Pause Cat
    if (!menu.renderPreview(st, App::makeTrayCmdIds(), 1.5, true, px, w, h, 8) ||
        !savePremulBgraAsPng(outDir + L"\\menu_hotkey_zh.png", px.data(), w, h, false)) {
        ok = false;
    }
    return ok ? 0 : 1;
}

int runSelfTest(HINSTANCE hInst) {
    App app;
    app.hInst = hInst;
    app.selfTest = true;

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteTest";
    RegisterClassW(&sc);

    app.spriteClassName = sc.lpszClassName;
    if (!app.catWin.create(hInst, sc.lpszClassName) || !app.yarnWin.create(hInst, sc.lpszClassName)) {
        std::ofstream log(std::filesystem::path(getExeDir() + L"\\test.log"), std::ios::trunc);
        log << "status=fail reason=sprite-window-create\n";
        return 1;
    }

    POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.updateMonitorFor(center);
    double t = nowMs();

    auto stepAt = [&](POINT p, const char* act, int dx = 0, int dy = 0) {
        app.updateMonitorFor(p);
        double dipX = (p.x - app.monRect.left) / app.dpiScale;
        double dipY = (p.y - app.monRect.top) / app.dpiScale;
        app.ensureController(dipX, dipY, t);
        app.ctrl->pointerMove(dipX, dipY, t);
        if (std::strcmp(act, "left") == 0) app.ctrl->press(cat::PawSide::Left, dipX, dipY, t);
        else if (std::strcmp(act, "right") == 0) app.ctrl->press(cat::PawSide::Right, dipX, dipY, t);
        else if (std::strcmp(act, "both") == 0) app.ctrl->press(cat::PawSide::Both, dipX, dipY, t);
        else if (std::strcmp(act, "scroll") == 0) app.ctrl->scroll(dx, dy, t);
        else if (std::strcmp(act, "drag") == 0) app.beginYarn(dipX, dipY);
        else if (std::strcmp(act, "drop") == 0) app.releaseYarn(t);
        else if (std::strcmp(act, "meow") == 0) app.ctrl->meow(1.0);

        for (int f = 0; f < 10; ++f) {
            t += 16.0;
            app.renderFrame(t);
        }
    };

    POINT p = center;
    const char* actions[] = {"", "left", "right", "both", "scroll", "drag", "", "drop", "meow"};
    for (const char* act : actions) {
        p.x += 12; p.y += 6;
        stepAt(p, act, 0, 120);
        if (std::strcmp(act, "drag") == 0 && !(app.yarnHeld && app.yarnActive)) return 2;
    }
    // Exercise the other coats, including Jianzhou's sleeping expression.
    app.coat = cat::CatCoat::Orange;
    stepAt(p, "");
    app.coat = cat::CatCoat::Calico;
    stepAt(p, "");
    app.coat = cat::CatCoat::Jianzhou;
    stepAt(p, "");

    // Also verify full calm/groom/lieDown/sleep progression reaches motionTier() == 2 (30Hz low-power)
    for (int f = 0; f < 400; ++f) {
        t += 20.0;
        app.renderFrame(t);
    }
    int sleepTier = app.ctrl ? app.ctrl->motionTier() : -1;

    // Verify visible alpha pixels in layered cat buffer
    int visible = 0;
    const uint32_t* px = app.catWin.bits();
    int total = app.catWin.width() * app.catWin.height();
    for (int i = 0; i < total; ++i) {
        if ((px[i] >> 24) > 0) ++visible;
    }
    LONG_PTR ex = GetWindowLongPtrW(app.catWin.hwnd(), GWL_EXSTYLE);
    bool clickThrough = ((ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE)) ==
                         (WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE));

    // Verify 2D bend cursor template bank builds cleanly with zero handle leaks (without touching user's desktop cursor)
    DWORD gdiBefore = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD usrBefore = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
    {
        cat::Canvas2D c48;
        c48.resize(48, 48, nullptr);
        for (int qy = -cat::LaserCursor::QY_HALF; qy <= cat::LaserCursor::QY_HALF; ++qy) {
            for (int qx = -cat::LaserCursor::QX_HALF; qx <= cat::LaserCursor::QX_HALF; ++qx) {
                c48.clear();
                cat::LaserCursor::drawCatnipWand(c48, 0.0, 0.0, 48.0 / 32.0,
                    static_cast<double>(qx) / cat::LaserCursor::QX_HALF,
                    static_cast<double>(qy) / cat::LaserCursor::QY_HALF);
            }
        }
    }
    DWORD gdiAfter = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    DWORD usrAfter = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);

    // Verify fullscreen detection (borderless fullscreen -> true, normal window & sprite window -> false)
    bool fsTestOk = !isWindowFullscreen(app.catWin.hwnd());
    {
        WNDCLASSW fc{};
        fc.lpfnWndProc = DefWindowProcW;
        fc.hInstance = hInst;
        fc.lpszClassName = L"CatCursorFsTestWnd";
        RegisterClassW(&fc);
        const RECT& m = app.monRect;
        HWND hSmall = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, fc.lpszClassName, L"",
            WS_OVERLAPPEDWINDOW, m.left + 100, m.top + 100, 400, 300, nullptr, nullptr, hInst, nullptr);
        if (hSmall) {
            ShowWindow(hSmall, SW_SHOWNOACTIVATE);
            if (isWindowFullscreen(hSmall)) fsTestOk = false;
            DestroyWindow(hSmall);
        } else {
            fsTestOk = false;
        }
        HWND hFull = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_LAYERED, fc.lpszClassName, L"",
            WS_POPUP, m.left, m.top, m.right - m.left, m.bottom - m.top, nullptr, nullptr, hInst, nullptr);
        if (hFull) {
            SetLayeredWindowAttributes(hFull, 0, 0, LWA_ALPHA); // invisible during self-test so user sees no flash!
            ShowWindow(hFull, SW_SHOWNOACTIVATE);
            if (!isWindowFullscreen(hFull)) fsTestOk = false;
            DestroyWindow(hFull);
        } else {
            fsTestOk = false;
        }
    }

    // Verify sharp 180-deg turn & large flick has ZERO single-frame teleport and catches up smoothly
    bool noTeleportOk = true;
    double maxStepDip = 0.0;
    {
        cat::CatController tc(600.0, 400.0, 0.78, false);
        tc.setBounds(2560.0, 1440.0);
        double st = 1000.0;
        // Move right steadily first
        for (int i = 0; i < 15; ++i) {
            st += 16.0;
            tc.pointerMove(600.0 + i * 16.0, 400.0, st);
            tc.update(0.016, st);
        }
        // Sudden 180-degree reversal & large flick 520 DIP to the left
        auto prevOut = tc.update(0.016, st + 16.0);
        st += 16.0;
        tc.pointerMove(320.0, 400.0, st);
        for (int i = 0; i < 45; ++i) {
            st += 16.0;
            auto cur = tc.update(0.016, st);
            double stepD = std::hypot(cur.x - prevOut.x, cur.y - prevOut.y);
            maxStepDip = std::max(maxStepDip, stepD);
            prevOut = cur;
        }
        // Must never teleport (> 60 DIP in one 16ms frame) and must smoothly catch up close to pointer
        if (maxStepDip > 60.0 || prevOut.away > 25.0) noTeleportOk = false;
    }

    // Verify continuous FollowSpeed (0.5x / 1.0x / 2.0x / 3.0x / Classic v1.0.0) across 30/60/120 Hz sweeps
    bool followSpeedOk = true;
    for (int hz : {30, 60, 120}) {
        auto sweepGap = [hz](int speedVal) {
            cat::CatController tc(400.0, 300.0, 0.78, false);
            tc.setBounds(2560.0, 1440.0);
            tc.setFunAnimations(false);
            tc.setFollowSpeed(speedVal);
            double gap = 0.0;
            for (int i = 0; i <= hz / 5; ++i) {
                double t = 1000.0 + i * 1000.0 / hz;
                tc.pointerMove(400.0 + i * 6000.0 / hz, 300.0, t);
                gap = tc.update(1.0 / hz, t).away;
            }
            return gap;
        };
        double slow = sweepGap(50);
        double standard = sweepGap(100);
        double fast = sweepGap(200);
        double turbo = sweepGap(300);
        double classic = sweepGap(cat::kFollowSpeedClassic);
        if (!(classic < 60.0 && classic < fast && turbo < fast && fast < standard && standard < slow)) followSpeedOk = false;
    }
    // Verify SemVer comparison & GitHub redirect tag extraction used by Check for Updates
    if (cat::compareSemVer("1.1.4", "v1.1.5") != -1 ||
        cat::compareSemVer("1.1.5", "v1.1.5") != 0 ||
        cat::compareSemVer("1.2.0", "v1.1.9") != 1 ||
        cat::extractTagFromReleaseUrl("https://github.com/Nemo-TuTu/CatCursor-Native/releases/tag/v1.2.0") != "v1.2.0") {
        followSpeedOk = false;
    }

    // Verify cross-monitor coordinate remapping preserves exact physical desktop coordinates (zero monitor-switch jump)
    bool remapOk = true;
    {
        cat::CatController mc(2500.0, 500.0, 0.78, false);
        mc.setBounds(2560.0, 1440.0);
        auto before = mc.update(0.016, 100.0);
        double oldPhysX = 0.0 + before.x * 1.5;
        double oldPhysY = 0.0 + before.y * 1.5;
        mc.remapMonitor(0.0, 0.0, 1.5, 3840.0, 0.0, 1.0, 1920.0, 1080.0);
        auto after = mc.update(0.0002, 100.2);
        double newPhysX = 3840.0 + after.x * 1.0;
        double newPhysY = 0.0 + after.y * 1.0;
        if (std::hypot(newPhysX - oldPhysX, newPhysY - oldPhysY) > 1.0) remapOk = false;
    }

    // Verify YarnMode suppression + Stretch front-paw push animation for both HideOnFileDrag & Disabled (Issues #5, #6)
    bool yarnModeOk = true;
    {
        if (app.yarnMode != YarnMode::HideOnFileDrag) yarnModeOk = false; // default must be HideOnFileDrag

        auto verifyPushOnly = [&](bool simActiveDrag) {
            if (!app.shouldSuppressYarnDrag(simActiveDrag)) { yarnModeOk = false; return; }
            app.beginFilePush();
            t += 16.0;
            app.renderFrame(t);
            if (app.yarnActive || !app.fileDragging || !app.filePushGrabbed) yarnModeOk = false;
            if (std::strcmp(app.ctrl->update(0.016, t + 16.0).state, "stretch") != 0) yarnModeOk = false;
            app.releaseBallFromInput(center, t + 32.0);
            if (app.fileDragging) yarnModeOk = false;
        };

        // 1) Disabled mode: any drag (sliders/windows/files) suppresses yarn and plays Stretch push pose
        app.yarnMode = YarnMode::Disabled;
        verifyPushOnly(false);

        // 2) HideOnFileDrag mode: real file drag suppresses yarn & plays Stretch; blank desktop drag does NOT suppress yarn!
        app.yarnMode = YarnMode::HideOnFileDrag;
        if (app.shouldSuppressYarnDrag(false)) yarnModeOk = false;
        verifyPushOnly(true);

        // 3) Always mode: does not suppress yarn even during file drag
        app.yarnMode = YarnMode::Always;
        if (app.shouldSuppressYarnDrag(true)) yarnModeOk = false;

        // 4) Left-handed mouse (SM_SWAPBUTTON) + zeroed GetAsyncKeyState resilience + UIPI fallback + no stale textHoverActive
        if (primaryMouseVk() != (GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON)) yarnModeOk = false;
        {
            POINT p0{center.x, center.y};
            POINT p1{center.x + 28, center.y + 14};
            // 4a) Hook press while GetAsyncKeyState returns 0 (e.g. swapped/remapped/anti-keylogger) must STILL spawn yarn!
            app.selfTestPrimaryDown = 0;
            app.prevAsyncPrimaryDown = false;
            app.textHoverActive = true; // stale 320ms hover flag must NOT misclassify a blank-area drag as text selection
            t += 16.0;
            app.onPrimaryButtonDown(p0, t, true);
            if (!app.hasOrigin || app.dragSeenAsyncDown || app.dragOriginIsText) yarnModeOk = false;
            t += 16.0;
            app.pollPointer(p1, t);
            if (!app.dragging || !app.yarnActive || !app.yarnHeld) yarnModeOk = false;
            app.releaseBallFromInput(p1, t + 16.0);
            app.cancelYarnImmediately();
            app.textHoverActive = false;

            // 4b) UIPI/Admin rising-edge hardware fallback (no WM_LBUTTONDOWN) + late hook dedup + hardware release
            app.selfTestPrimaryDown = 0;
            app.prevAsyncPrimaryDown = false;
            t += 32.0;
            app.pollPointer(p0, t);
            app.selfTestPrimaryDown = 1;
            t += 16.0;
            app.pollPointer(p0, t);
            if (!app.hasOrigin || !app.dragSeenAsyncDown || app.dragFromHook) yarnModeOk = false;
            // Late WM_LBUTTONDOWN within 150ms must attach to existing drag without resetting origin
            app.mouseRing.push({WM_LBUTTONDOWN, p0, 0});
            app.handleMouseEvents(t + 8.0);
            if (!app.dragFromHook || !app.hasOrigin) yarnModeOk = false;
            t += 24.0;
            app.pollPointer(p1, t);
            if (!app.dragging || !app.yarnActive || !app.yarnHeld) yarnModeOk = false;
            // Release detected via hardware state drop (e.g. released over elevated Admin window where WM_LBUTTONUP is lost)
            app.selfTestPrimaryDown = 0;
            t += 16.0;
            app.pollPointer(p1, t);
            if (app.hasOrigin || app.dragging || app.yarnHeld) yarnModeOk = false;
            app.cancelYarnImmediately();
            app.selfTestPrimaryDown = -1;
            app.prevAsyncPrimaryDown = false;
        }
    }

    // Verify 3D depth Z-order between catWin and yarnWin (Issue #4)
    bool yarnZOk = true;
    {
        auto isAbove = [](HWND topW, HWND botW) {
            for (HWND cur = GetWindow(topW, GW_HWNDNEXT); cur; cur = GetWindow(cur, GW_HWNDNEXT)) {
                if (cur == botW) return true;
            }
            return false;
        };
        double baseDipX = (center.x - app.monRect.left) / app.dpiScale;
        double baseDipY = (center.y - app.monRect.top) / app.dpiScale;
        app.beginYarn(baseDipX, baseDipY - 80.0);
        app.yarn.x = baseDipX;
        app.yarn.z = (baseDipY - 80.0) / cat::YarnBall::SE;
        app.yarnHeld = false;
        app.yarnReleasedMs = t + 5000.0;
        t += 16.0;
        app.renderFrame(t);
        if (app.yarnZState != 1 || !isAbove(app.catWin.hwnd(), app.yarnWin.hwnd())) yarnZOk = false;

        // Now place yarn clearly below/in front of cat and verify yarn moves above cat
        app.yarn.z = (baseDipY + 120.0) / cat::YarnBall::SE;
        t += 16.0;
        app.renderFrame(t);
        if (app.yarnZState != 2 || !isAbove(app.yarnWin.hwnd(), app.catWin.hwnd())) yarnZOk = false;
        app.cancelYarnImmediately();
    }

    // Verify capture exclusion (WDA_EXCLUDEFROMCAPTURE toggle on both catWin & yarnWin)
    bool captureHideOk = true;
    {
        app.hideFromCapture = true;
        app.applyCaptureVisibility();
        DWORD affCat = 0, affYarn = 0;
        if (!GetWindowDisplayAffinity(app.catWin.hwnd(), &affCat) || affCat != kWdaExcludeFromCapture) captureHideOk = false;
        if (!GetWindowDisplayAffinity(app.yarnWin.hwnd(), &affYarn) || affYarn != kWdaExcludeFromCapture) captureHideOk = false;
        app.hideFromCapture = false;
        app.applyCaptureVisibility();
        if (!GetWindowDisplayAffinity(app.catWin.hwnd(), &affCat) || affCat != kWdaNone) captureHideOk = false;
        if (!GetWindowDisplayAffinity(app.yarnWin.hwnd(), &affYarn) || affYarn != kWdaNone) captureHideOk = false;
    }

    // Verify preferences file (with BOM) + HKCU registry backup persistence (Issue #3) without touching real user prefs
    bool prefsOk = true;
    {
        constexpr wchar_t kTestReg[] = L"Software\\CatCursorSelfTestTmp";
        auto wApp = std::make_unique<App>();
        wApp->coat = cat::CatCoat::Jianzhou;
        wApp->sizeVal = 116;
        wApp->fpsCap = 60;
        wApp->cursorStyle = cat::CursorStyle::Dot;
        wApp->autoPauseFullscreen = false;
        wApp->yarnMode = YarnMode::HideOnFileDrag;
        wApp->hideFromCapture = true;
        wApp->fadeOnTextSelect = false;
        wApp->langMode = LangMode::En;
        wApp->opacityPct = 70;
        wApp->followSpeed = 180;
        wApp->showPawprints = true;
        wApp->showPawPads = false;
        wApp->pauseHotkeyEnabled = true;
        wApp->pauseHotkey = {cat::kHotkeyModCtrl | cat::kHotkeyModShift, 'P'};

        std::wstring tmpPref = getExeDir() + L"\\build\\selftest_prefs.txt";
        CreateDirectoryW((getExeDir() + L"\\build").c_str(), nullptr);
        if (!wApp->savePrefsToFile(tmpPref)) prefsOk = false;
        if (GetFileAttributesW((tmpPref + L".tmp").c_str()) != INVALID_FILE_ATTRIBUTES) prefsOk = false;
        // Verify cursorFaulted guard stops repeated swap attempts without touching desktop cursor
        {
            App faultApp;
            faultApp.cursorFaulted = true;
            if (faultApp.applyCursor(false, true)) prefsOk = false;
        }
        auto rFile = std::make_unique<App>();
        if (!rFile->loadPrefsFromFile(tmpPref) ||
            rFile->coat != wApp->coat || rFile->sizeVal != wApp->sizeVal || rFile->fpsCap != wApp->fpsCap ||
            rFile->cursorStyle != wApp->cursorStyle || rFile->autoPauseFullscreen != wApp->autoPauseFullscreen ||
            rFile->yarnMode != wApp->yarnMode || rFile->hideFromCapture != wApp->hideFromCapture ||
            rFile->fadeOnTextSelect != wApp->fadeOnTextSelect || rFile->langMode != wApp->langMode ||
            rFile->opacityPct != wApp->opacityPct || rFile->followSpeed != wApp->followSpeed ||
            rFile->showPawprints != wApp->showPawprints || rFile->showPawPads != wApp->showPawPads ||
            rFile->pauseHotkeyEnabled != true || rFile->pauseHotkey != wApp->pauseHotkey) {
            prefsOk = false;
        }
        // Verify toggling OFF still preserves customized pauseHotkey across save/load
        wApp->pauseHotkeyEnabled = false;
        if (!wApp->savePrefsToFile(tmpPref)) prefsOk = false;
        auto rFileOff = std::make_unique<App>();
        if (!rFileOff->loadPrefsFromFile(tmpPref) ||
            rFileOff->pauseHotkeyEnabled != false || rFileOff->pauseHotkey != wApp->pauseHotkey) {
            prefsOk = false;
        }
        wApp->pauseHotkeyEnabled = true;
        // Legacy 14-line files and invalid line-15 hotkey values must cleanly default to OFF + Alt+Q
        for (const char* suffix : {"", "-1\n", "3\n", "0\n"}) {
            std::ofstream(std::filesystem::path(tmpPref), std::ios::trunc) << "black\n78\n60\n2\n1\n1\n0\n1\n1\n2\n85\n" << suffix;
            auto legacy = std::make_unique<App>();
            if (!legacy->loadPrefsFromFile(tmpPref) ||
                legacy->cursorStyle != cat::CursorStyle::CatnipWand ||
                legacy->opacityPct != 85 ||
                legacy->followSpeed != cat::kFollowSpeedDefault ||
                legacy->showPawprints != false ||
                legacy->showPawPads != true ||
                legacy->pauseHotkeyEnabled != false ||
                legacy->pauseHotkey != cat::kDefaultPauseHotkey) prefsOk = false;
        }
        // Invalid line-15 (plain key without modifier, macOS Cmd bit on Windows, negative) -> fallback OFF + Alt+Q
        for (const char* badHk : {"-5\n", "81\n", "1638481\n"}) {
            std::ofstream(std::filesystem::path(tmpPref), std::ios::trunc)
                << "black\n78\n60\n0\n1\n1\n0\n1\n1\n0\n100\n100\n0\n1\n" << badHk;
            auto badLoad = std::make_unique<App>();
            if (!badLoad->loadPrefsFromFile(tmpPref) ||
                badLoad->pauseHotkeyEnabled != false ||
                badLoad->pauseHotkey != cat::kDefaultPauseHotkey) prefsOk = false;
        }
        {
            std::ofstream(std::filesystem::path(tmpPref), std::ios::trunc) << "black\n78\n60\n0\n1\n1\n0\n1\n1\n0\n100\n1\n";
            auto legFast = std::make_unique<App>();
            if (!legFast->loadPrefsFromFile(tmpPref) || legFast->followSpeed != 200) prefsOk = false;
            std::ofstream(std::filesystem::path(tmpPref), std::ios::trunc) << "black\n78\n60\n0\n1\n1\n0\n1\n1\n0\n100\n2\n";
            auto legClassic = std::make_unique<App>();
            if (!legClassic->loadPrefsFromFile(tmpPref) || legClassic->followSpeed != cat::kFollowSpeedClassic) prefsOk = false;
        }
        DeleteFileW(tmpPref.c_str());

        if (!wApp->savePrefsToRegistry(kTestReg)) prefsOk = false;
        auto rReg = std::make_unique<App>();
        if (!rReg->loadPrefsFromRegistry(kTestReg) ||
            rReg->coat != wApp->coat || rReg->sizeVal != wApp->sizeVal || rReg->fpsCap != wApp->fpsCap ||
            rReg->cursorStyle != wApp->cursorStyle || rReg->autoPauseFullscreen != wApp->autoPauseFullscreen ||
            rReg->yarnMode != wApp->yarnMode || rReg->hideFromCapture != wApp->hideFromCapture ||
            rReg->fadeOnTextSelect != wApp->fadeOnTextSelect || rReg->langMode != wApp->langMode ||
            rReg->opacityPct != wApp->opacityPct || rReg->followSpeed != wApp->followSpeed ||
            rReg->showPawprints != wApp->showPawprints || rReg->showPawPads != wApp->showPawPads ||
            rReg->pauseHotkeyEnabled != true || rReg->pauseHotkey != wApp->pauseHotkey) {
            prefsOk = false;
        }
        RegDeleteKeyW(HKEY_CURRENT_USER, kTestReg);
        // Verify language resolution rules: En -> true, Zh -> false, Auto -> !isSystemChinese()
        rReg->langMode = LangMode::En;   if (!rReg->useEnglish()) prefsOk = false;
        rReg->langMode = LangMode::Zh;   if (rReg->useEnglish())  prefsOk = false;
        rReg->langMode = LangMode::Auto; if (rReg->useEnglish() != !isSystemChinese()) prefsOk = false;
    }

    // Verify default-OFF Walking Pawprints pool + touchdown spawn + hardware fade-out + 0 handle leak on destroy
    bool pawprintsOk = true;
    {
        if (app.showPawprints != false) pawprintsOk = false;
        for (const auto& s : app.pawPool) if (s.win.hwnd() != nullptr) pawprintsOk = false; // zero HWNDs when OFF!

        DWORD gdiP0 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        DWORD usrP0 = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        app.showPawprints = true;
        int spawnedCount = 0;
        for (int i = 0; i < 65; ++i) {
            t += 16.0;
            POINT wp{center.x - 160 + i * 6, center.y};
            app.pollPointer(wp, t);
            app.renderFrame(t);
            if (app.hasActivePawprints()) ++spawnedCount;
        }
        if (spawnedCount == 0) pawprintsOk = false;
        for (int i = 0; i < 105; ++i) {
            t += 16.0;
            app.renderFrame(t);
        }
        if (app.hasActivePawprints()) pawprintsOk = false;
        app.showPawprints = false;
        app.clearPawprints(true);
        DWORD gdiP1 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        DWORD usrP1 = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        if (gdiP1 != gdiP0 || usrP1 != usrP0) pawprintsOk = false;
    }

    // Verify responsive dizzy triggers (both CW & CCW circle swirls with matching spin direction & tail trail,
    // plus relaxed back-and-forth flick) + resize tug (Issue #8, #12)
    bool dizzyOk = true;
    {
        // 1a) Fast CLOCKWISE circular swirl (ang increasing in screen coords) -> SpinFall rotating CW (yaw decreases, tail trails -X)
        cat::CatController ccCw(500.0, 400.0, 0.78, false);
        ccCw.setBounds(2560.0, 1440.0);
        double ct = 2000.0;
        bool gotSpinCw = false;
        for (int i = 0; i < 42; ++i) {
            ct += 16.0;
            double ang = i * 0.36; // screen CW: (cos, sin) goes right -> down -> left -> up
            ccCw.pointerMove(500.0 + std::cos(ang) * 75.0, 400.0 + std::sin(ang) * 75.0, ct);
            auto out = ccCw.update(0.016, ct);
            if (std::strcmp(out.state, "spinFall") == 0) { gotSpinCw = true; break; }
        }
        // Advance past the 0.05 wind-up into mid-spin (t ~ 0.11 -> 0.19) to verify CW yaw decrease & -X tail trail
        for (int i = 0; i < 24; ++i) { ct += 16.0; ccCw.update(0.016, ct); }
        double yawCwA = ccCw.update(0.016, ct + 16.0).pose.root.yaw;
        ct += 16.0;
        for (int i = 0; i < 18; ++i) { ct += 16.0; ccCw.update(0.016, ct); }
        auto cwMid = ccCw.update(0.016, ct + 16.0);
        if (!gotSpinCw || !(cwMid.pose.root.yaw < yawCwA - 1.5) || !(cwMid.pose.tail.curlSide < -30.0 * cat::DEG)) dizzyOk = false;

        // 1b) Fast COUNTER-CLOCKWISE circular swirl (ang decreasing in screen coords) -> SpinFall rotating CCW (yaw increases, tail trails +X)
        cat::CatController ccCcw(500.0, 400.0, 0.78, false);
        ccCcw.setBounds(2560.0, 1440.0);
        double ct2 = 2000.0;
        bool gotSpinCcw = false;
        for (int i = 0; i < 42; ++i) {
            ct2 += 16.0;
            double ang = -i * 0.36; // screen CCW: right -> up -> left -> down
            ccCcw.pointerMove(500.0 + std::cos(ang) * 75.0, 400.0 + std::sin(ang) * 75.0, ct2);
            auto out = ccCcw.update(0.016, ct2);
            if (std::strcmp(out.state, "spinFall") == 0) { gotSpinCcw = true; break; }
        }
        for (int i = 0; i < 24; ++i) { ct2 += 16.0; ccCcw.update(0.016, ct2); }
        double yawCcwA = ccCcw.update(0.016, ct2 + 16.0).pose.root.yaw;
        ct2 += 16.0;
        for (int i = 0; i < 18; ++i) { ct2 += 16.0; ccCcw.update(0.016, ct2); }
        auto ccwMid = ccCcw.update(0.016, ct2 + 16.0);
        if (!gotSpinCcw || !(ccwMid.pose.root.yaw > yawCcwA + 1.5) || !(ccwMid.pose.tail.curlSide > 30.0 * cat::DEG)) dizzyOk = false;

        // 2) Fast slightly-curved back-and-forth shake (3.5 cycles in 600ms) must trigger SpinFall
        cat::CatController sc2(500.0, 400.0, 0.78, false);
        sc2.setBounds(2560.0, 1440.0);
        double st2 = 2000.0;
        bool gotSpinShake = false;
        for (int i = 0; i < 40; ++i) {
            st2 += 16.0;
            double ph = i * 0.55;
            sc2.pointerMove(500.0 + std::sin(ph) * 90.0, 400.0 + std::cos(ph * 2.0) * 18.0, st2);
            auto out = sc2.update(0.016, st2);
            if (std::strcmp(out.state, "spinFall") == 0) { gotSpinShake = true; break; }
        }
        if (!gotSpinShake) dizzyOk = false;

        // 3) Window-resize helper tug pose engages and drops cleanly
        if (!sc2.setResizeTug(false)) dizzyOk = false;
        cat::CatController rc(500.0, 400.0, 0.78, false);
        rc.setBounds(2560.0, 1440.0);
        if (!rc.setResizeTug(true)) dizzyOk = false;
        auto rout = rc.update(0.016, 2016.0);
        if (std::strcmp(rout.state, "stretch") != 0) dizzyOk = false;
        rc.setResizeTug(false);
    }

    // Verify all 8 new playful animations/triggers (zero-overhead procedural clips & signals)
    bool funAnimsOk = true;
    unsigned funMask = 0;
    {
        // bit 0: Loading cursor trigger -> "loading"
        cat::CatController fc(500.0, 400.0, 0.78, false);
        fc.setBounds(2560.0, 1440.0);
        fc.setSystemLoading(true);
        double ft = 3000.0;
        for (int i = 0; i < 20; ++i) { ft += 16.0; fc.update(0.016, ft); }
        if (std::strcmp(fc.update(0.016, ft + 16.0).state, "loading") == 0) funMask |= (1u << 0);
        else funAnimsOk = false;
        fc.setSystemLoading(false);

        // bit 1: Rapid triple-click -> "meow"
        cat::CatController mc2(500.0, 400.0, 0.78, false);
        mc2.setBounds(2560.0, 1440.0);
        mc2.press(cat::PawSide::Left, 500.0, 400.0, 3100.0);
        mc2.press(cat::PawSide::Left, 500.0, 400.0, 3220.0);
        mc2.press(cat::PawSide::Left, 500.0, 400.0, 3340.0);
        bool sawMeowFx = false;
        for (int i = 0; i < 15; ++i) {
            if (mc2.update(0.016, 3360.0 + i * 16.0).pose.fx.meow > 0.2) { sawMeowFx = true; break; }
        }
        if (sawMeowFx) funMask |= (1u << 1);
        else funAnimsOk = false;

        // bit 2: Realistic continuous 125Hz mouse flick after calm Idle stillness -> PounceWiggle (0.68s readable duration)!
        cat::CatController pc(400.0, 400.0, 0.78, false);
        pc.setBounds(2560.0, 1440.0);
        double pt2 = 4000.0;
        for (int i = 0; i < 30; ++i) { pt2 += 16.0; pc.update(0.016, pt2); }
        bool sawPounceIdle = false;
        for (int i = 1; i <= 25; ++i) {
            pt2 += 8.0; // realistic 125Hz continuous flick (~500 DIP in 200ms)
            pc.pointerMove(400.0 + i * 22.0, 400.0, pt2);
            auto pwOut = pc.update(0.008, pt2);
            if (std::strcmp(pwOut.state, "pounceWiggle") == 0) { sawPounceIdle = true; break; }
        }
        // Verify PounceWiggle stays readable (>0.50s) rather than feeling like a brief stutter (Issue #11)
        if (sawPounceIdle) {
            double holdMs = 0.0;
            for (int i = 0; i < 60; ++i) {
                pt2 += 16.0;
                auto ho = pc.update(0.016, pt2);
                if (std::strcmp(ho.state, "pounceWiggle") == 0) holdMs += 16.0;
                else break;
            }
            if (holdMs < 500.0) sawPounceIdle = false;
        }
        if (sawPounceIdle) funMask |= (1u << 2);
        else funAnimsOk = false;

        // bit 3: Realistic continuous 125Hz mouse flick while cat is Sitting -> PounceWiggle!
        cat::CatController ps(400.0, 400.0, 0.78, false);
        ps.setBounds(2560.0, 1440.0);
        double pst = 4500.0;
        for (int i = 0; i < 80; ++i) { pst += 16.0; ps.update(0.016, pst); } // now Sitting
        bool sawPounceSit = false;
        for (int i = 1; i <= 25; ++i) {
            pst += 8.0;
            ps.pointerMove(400.0 + i * 24.0, 400.0, pst);
            auto pwOut = ps.update(0.008, pst);
            if (std::strcmp(pwOut.state, "pounceWiggle") == 0) { sawPounceSit = true; break; }
        }
        if (sawPounceSit) funMask |= (1u << 3);
        else funAnimsOk = false;

        // Verify waking fast from Sleep stays strictly grounded (zero mid-air float) AND planted in place
        // while standing up (zero belly-slide!), then cleanly transitions to standing chase/pounce!
        {
            cat::CatController sw(500.0, 400.0, 0.78, false);
            sw.setBounds(2560.0, 1440.0);
            double swt = 4700.0;
            for (int i = 0; i < 450; ++i) { swt += 16.0; sw.update(0.016, swt); } // fully asleep
            auto swBase = sw.update(0.016, swt + 16.0);
            swt += 16.0;
            bool sleepWakeClean = true;
            bool leftWake = false;
            for (int i = 1; i <= 30; ++i) {
                swt += 16.0;
                double frac = std::min(1.0, static_cast<double>(i) / 8.0);
                sw.pointerMove(500.0 + 320.0 * frac, 400.0, swt);
                auto swo = sw.update(0.016, swt);
                if (std::strcmp(swo.state, "wake") == 0) {
                    if (swo.pose.root.y > 0.5) sleepWakeClean = false;
                    if (std::hypot(swo.x - swBase.x, swo.y - swBase.y) > 0.5) sleepWakeClean = false;
                } else {
                    leftWake = true;
                    if (std::strcmp(swo.state, "pounceWiggle") == 0 && swo.pose.root.y > 0.5) sleepWakeClean = false;
                }
            }
            if (!sleepWakeClean || !leftWake) funAnimsOk = false;
        }

        // bit 4 & bit 5: Issue #11 head-boop startle rules:
        // - Awake calm Idle & Sitting pokes trigger crisp micro-hop (<=16) + arched back + airplane ears + hiss gasp
        // - Sleeping cats NEVER hover/startle when brushed over; Running chases NEVER freeze/startle mid-sprint!
        auto runHeadBoop = [](int settleFrames, int pokeSteps, bool expectStartle) {
            cat::CatController hc(500.0, 400.0, 0.78, false);
            hc.setBounds(2560.0, 1440.0);
            double ht = 5000.0;
            cat::CatController::FrameOut hBase{};
            for (int i = 0; i < settleFrames; ++i) {
                ht += 16.0;
                hBase = hc.update(0.016, ht);
                if (hBase.pose.root.y > 8.0) return false;
            }
            double yawH = hBase.pose.root.yaw;
            double hx = hBase.pose.chest.x + (hBase.pose.head.x - hBase.pose.chest.x) * 0.85;
            double hy = hBase.pose.chest.y + (hBase.pose.head.y - hBase.pose.chest.y) * 0.85 + hBase.pose.root.y;
            double hz = hBase.pose.chest.z + (hBase.pose.head.z - hBase.pose.chest.z) * 0.85;
            double wxH = hx * std::cos(yawH) + hz * std::sin(yawH);
            double wzH = -hx * std::sin(yawH) + hz * std::cos(yawH);
            double headTargetX = hBase.x + wxH * 0.78;
            double headTargetY = hBase.y + (wzH * cat::CatRig::SE - hy * cat::CatRig::CE) * 0.78;
            double maxHop = 0.0;
            bool sawStartle = false;
            for (int i = 1; i <= pokeSteps + 36; ++i) {
                ht += 8.0;
                double frac = std::min(1.0, static_cast<double>(i) / pokeSteps);
                double px = 500.0 + (headTargetX - 500.0) * frac;
                double py = 400.0 + (headTargetY - 400.0) * frac;
                hc.pointerMove(px, py, ht);
                auto ho = hc.update(0.008, ht);
                if (expectStartle && std::strcmp(ho.state, "pounceWiggle") == 0) return false;
                maxHop = std::max(maxHop, ho.pose.root.y);
                if (ho.pose.earL.splay > 24.0 * cat::DEG && ho.pose.mouth.open > 0.20) sawStartle = true;
            }
            if (expectStartle) return sawStartle && maxHop >= 8.0 && maxHop <= 16.5;
            return !sawStartle;
        };
        // Running chase sweep across the cat's head must NEVER trigger startle
        auto testNoRunStartle = []() {
            cat::CatController rc(300.0, 400.0, 0.78, false);
            rc.setBounds(2560.0, 1440.0);
            double rt = 5500.0;
            rc.update(0.016, rt);
            // Sprint right so cat enters full Run gait
            for (int i = 1; i <= 45; ++i) {
                rt += 16.0;
                rc.pointerMove(300.0 + i * 24.0, 400.0, rt);
                rc.update(0.016, rt);
            }
            // Sweep cursor straight back across the sprinting cat's head
            for (int i = 1; i <= 30; ++i) {
                rt += 8.0;
                rc.pointerMove(1380.0 - i * 26.0, 380.0, rt);
                auto ro = rc.update(0.008, rt);
                if (ro.pose.earL.splay > 24.0 * cat::DEG && ro.pose.mouth.open > 0.20) return false;
            }
            return true;
        };
        // Verify gentle back-and-forth petting directly across the cat's head triggers Purr360 (hearts) with ZERO startle!
        auto testGentlePetPurrNoStartle = []() {
            cat::CatController gp(500.0, 400.0, 0.78, false);
            gp.setBounds(2560.0, 1440.0);
            double gt = 5800.0;
            cat::CatController::FrameOut base{};
            for (int i = 0; i < 20; ++i) { gt += 16.0; base = gp.update(0.016, gt); }
            double yawH = base.pose.root.yaw;
            double hx = base.pose.chest.x + (base.pose.head.x - base.pose.chest.x) * 0.85;
            double hy = base.pose.chest.y + (base.pose.head.y - base.pose.chest.y) * 0.85 + base.pose.root.y;
            double hz = base.pose.chest.z + (base.pose.head.z - base.pose.chest.z) * 0.85;
            double cx = base.x + (hx * std::cos(yawH) + hz * std::sin(yawH)) * 0.78;
            double cy = base.y + ((-hx * std::sin(yawH) + hz * std::cos(yawH)) * cat::CatRig::SE - hy * cat::CatRig::CE) * 0.78;
            // Smoothly glide cursor onto the cat's head first (~120 DIP/s), then pet gently back & forth (~340 DIP/s peak)
            for (int i = 1; i <= 25; ++i) {
                gt += 16.0;
                double f = static_cast<double>(i) / 25.0;
                gp.pointerMove(500.0 + (cx - 500.0) * f, 400.0 + (cy - 400.0) * f, gt);
                auto go = gp.update(0.016, gt);
                if (go.pose.mouth.open > 0.25 && go.pose.earL.splay > 28.0 * cat::DEG) return false;
            }
            bool sawPurr = false;
            for (int i = 1; i <= 95; ++i) {
                gt += 16.0;
                double phase = i * 0.19; // ~0.26s half-cycle, +/-30 DIP = ~355 DIP/s peak gentle petting!
                gp.pointerMove(cx + std::sin(phase) * 30.0, cy, gt);
                auto go = gp.update(0.016, gt);
                if (go.pose.mouth.open > 0.25 && go.pose.earL.splay > 28.0 * cat::DEG) return false;
                if (std::strcmp(go.state, "purr360") == 0) sawPurr = true;
            }
            return sawPurr;
        };
        // Brisk direct poke (10 steps @ 8ms = 80ms, ~560 DIP/s) startles in Idle & Sit;
        // gentle head petting (~355 DIP/s peak) triggers Purr360 with 0 startle; Sleep & Run never startle!
        if (runHeadBoop(20, 10, true) && testGentlePetPurrNoStartle() && runHeadBoop(400, 10, false) && testNoRunStartle()) {
            funMask |= (1u << 4);
        } else {
            funAnimsOk = false;
        }
        if (runHeadBoop(80, 10, true)) funMask |= (1u << 5);
        else funAnimsOk = false;

        // bit 6: Clipboard copy (holds mini note + hop) & Ctrl+V paste (double-paw forward toss) + taskbar perch + 5 clips
        cat::CatController cp(500.0, 400.0, 0.78, false);
        cp.setBounds(2560.0, 1440.0);
        double tt = 6000.0;
        cp.update(0.016, tt);
        bool clipOk = true;
        cp.onClipboardCopy(tt + 32.0);
        auto cpOut = cp.update(0.016, tt + 48.0);
        if (cpOut.clipNoteAlpha < 0.9 || cpOut.clipNoteToss > 0.01) clipOk = false;
        cp.onClipboardPaste(tt + 80.0);
        auto psOut = cp.update(0.016, tt + 96.0);
        if (psOut.clipNoteToss <= 0.0 || std::strcmp(psOut.state, "pawBoth") != 0) clipOk = false;
        tt += 96.0;
        for (int i = 0; i < 32; ++i) { tt += 16.0; psOut = cp.update(0.016, tt); }
        if (psOut.clipNoteAlpha > 0.02 || psOut.clipNoteToss > 0.01) clipOk = false;
        cp.setEdgePerch(true);
        for (cat::ClipId cid : {cat::ClipId::PounceWiggle, cat::ClipId::BigStretch,
                                cat::ClipId::HeadShake, cat::ClipId::GroomPaw, cat::ClipId::TailChase,
                                cat::ClipId::WallStretch}) {
            cp.trigger(cid);
            auto co = cp.update(0.016, tt + 16.0);
            if (!std::isfinite(co.pose.head.y) || !std::isfinite(co.pose.tail.lift)) clipOk = false;
        }
        // Verify upright screen-edge WallStretch triggers automatically after ~1.25s dwell & interrupts cleanly on move!
        {
            cat::CatController wc(18.0, 500.0, 0.78, false);
            wc.setBounds(2560.0, 1440.0);
            wc.setWallEdge(-1);
            double wt = 7000.0;
            bool sawWall = false;
            double maxPawY = 0.0;
            for (int i = 0; i < 200; ++i) {
                wt += 16.0;
                auto wo = wc.update(0.016, wt);
                if (std::strcmp(wo.state, "wallStretch") == 0) {
                    sawWall = true;
                    maxPawY = std::max(maxPawY, std::max(wo.pose.legFL.y, wo.pose.legFR.y));
                }
            }
            // Interrupting mid-stretch with mouse motion must immediately return to Idle without error
            wc.pointerMove(180.0, 500.0, wt + 16.0);
            wc.setWallEdge(0);
            auto wi = wc.update(0.016, wt + 16.0);
            if (!sawWall || maxPawY < 60.0 || std::strcmp(wi.state, "wallStretch") == 0) clipOk = false;
        }
        if (LoadCursorW(nullptr, IDC_WAIT) == LoadCursorW(nullptr, IDC_ARROW)) clipOk = false;
        if (clipOk) funMask |= (1u << 6); else funAnimsOk = false;
    }

    // Verify boot-time / same-HMONITOR resolution & DPI transition self-healing:
    // Simulate booting at 1024x768 @ 1.0 DPI on the same HMONITOR handle, then moving pointer into the real display.
    bool displayChangeOk = true;
    {
        RECT realMon = app.monRect;
        double realDpi = app.dpiScale;
        int realSpriteW = app.catWin.width();

        // Corrupt cached metrics on the SAME curMon handle (exact repro of early auto-start before display/DPI init)
        app.monRect = {realMon.left, realMon.top, realMon.left + 1024, realMon.top + 768};
        app.workRect = app.monRect;
        app.dpiScale = 1.0;
        app.viewW = 1024.0;
        app.viewH = 768.0;
        app.updateSpriteSizes();
        if (app.ctrl) app.ctrl->setBounds(app.viewW, app.viewH);

        // Move cursor beyond the stale 1024x768 box (or force refresh if display itself is <= 1024x768)
        POINT farPt{
            realMon.left + std::min<LONG>((realMon.right - realMon.left) - 80, 1600),
            realMon.top  + std::min<LONG>((realMon.bottom - realMon.top) - 80, 900)
        };
        app.hasPrevPt = false;
        t += 16.0;
        app.pollPointer(farPt, t);
        if (realMon.right - realMon.left <= 1024 || realMon.bottom - realMon.top <= 768) {
            app.updateMonitorFor(farPt, true);
            app.pollPointer(farPt, t);
        }
        if (app.monRect.right != realMon.right || app.monRect.bottom != realMon.bottom ||
            std::fabs(app.dpiScale - realDpi) > 1e-4 || app.catWin.width() != realSpriteW) {
            displayChangeOk = false;
        }
        // Step frames so the cat smoothly runs to farPt without getting clamped inside 1024x768
        for (int i = 0; i < 60; ++i) {
            t += 16.0;
            app.renderFrame(t);
        }
        auto endOut = app.ctrl->update(0.016, t + 16.0);
        double catPhysX = app.monRect.left + endOut.x * app.dpiScale;
        double catPhysY = app.monRect.top  + endOut.y * app.dpiScale;
        if (std::hypot(catPhysX - farPt.x, catPhysY - farPt.y) > 220.0 * app.dpiScale) {
            displayChangeOk = false;
        }
        if (cat::LaserCursor::cursorSizeForDpi(1.5) < 40) {
            displayChangeOk = false;
        }
    }

    // Verify text-selection / I-beam auto-fade (hardware alpha fade down & restore, zero yarn overlap)
    unsigned int textFadeFailMask = 0;
    {
        if (LoadCursorW(nullptr, IDC_IBEAM) == LoadCursorW(nullptr, IDC_ARROW)) textFadeFailMask |= (1u << 0);
        app.fadeOnTextSelect = true;
        // Verify yarn active during hover fades in sync & switches cleanly to textSelecting when entering text
        app.beginYarn(center.x / app.dpiScale, center.y / app.dpiScale);
        app.dragging = true;
        app.switchYarnToTextSelect();
        if (app.yarnActive || app.dragging || !app.textSelecting) textFadeFailMask |= (1u << 1);
        app.textHoverActive = true;
        for (int i = 0; i < 25; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha > 72.0 || app.yarnActive) textFadeFailMask |= (1u << 2);
        app.textSelecting = false;
        for (int i = 0; i < 30; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha < 108.0 || app.catAlpha > 142.0) textFadeFailMask |= (1u << 3);
        app.textHoverActive = false;
        for (int i = 0; i < 40; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha < 250.0) textFadeFailMask |= (1u << 4);
        // Also verify active typing fade (~31%) and custom global opacity ceiling (60% -> ~153)
        app.typingActive = true;
        for (int i = 0; i < 30; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha < 64.0 || app.catAlpha > 92.0) textFadeFailMask |= (1u << 5);
        app.typingActive = false;
        app.opacityPct = 60;
        for (int i = 0; i < 35; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha < 144.0 || app.catAlpha > 162.0) textFadeFailMask |= (1u << 6);
        app.opacityPct = 100;
        for (int i = 0; i < 40; ++i) { t += 16.0; app.renderFrame(t); }
        if (app.catAlpha < 250.0) textFadeFailMask |= (1u << 7);

        // Verify custom spreadsheet '+' & custom I-beam shape classifier (WPS / Excel) + 0 GDI leaks on Win32 HCURSOR
        {
            auto makeBlank = [](int s) { return std::vector<uint32_t>(static_cast<size_t>(s) * s, 0u); };
            auto fillRect = [](std::vector<uint32_t>& buf, int s, int x0, int y0, int x1, int y1, uint32_t col) {
                for (int y = std::max(0, y0); y <= std::min(s - 1, y1); ++y)
                    for (int x = std::max(0, x0); x <= std::min(s - 1, x1); ++x)
                        buf[static_cast<size_t>(y) * s + x] = col;
            };
            auto excelCross = makeBlank(24);
            fillRect(excelCross, 24, 9, 3, 15, 21, 0xFF000000u);
            fillRect(excelCross, 24, 3, 9, 21, 15, 0xFF000000u);
            fillRect(excelCross, 24, 10, 4, 14, 20, 0xFFFFFFFFu);
            fillRect(excelCross, 24, 4, 10, 20, 14, 0xFFFFFFFFu);
            if (!cat::isTextOrSpreadsheetCursorPixels(excelCross.data(), 24, 24, 12.0, 12.0)) textFadeFailMask |= (1u << 8);

            auto customBeam = makeBlank(24);
            fillRect(customBeam, 24, 7, 3, 15, 4, 0xFF000000u);
            fillRect(customBeam, 24, 10, 3, 12, 20, 0xFF000000u);
            fillRect(customBeam, 24, 7, 19, 15, 20, 0xFF000000u);
            if (!cat::isTextOrSpreadsheetCursorPixels(customBeam.data(), 24, 24, 11.0, 11.5)) textFadeFailMask |= (1u << 9);

            auto moveAll = makeBlank(24);
            fillRect(moveAll, 24, 11, 2, 13, 22, 0xFF000000u);
            fillRect(moveAll, 24, 2, 11, 22, 13, 0xFF000000u);
            for (int k = 0; k < 5; ++k) {
                fillRect(moveAll, 24, 12 - k, 2 + k, 12 + k, 2 + k, 0xFF000000u);
                fillRect(moveAll, 24, 12 - k, 22 - k, 12 + k, 22 - k, 0xFF000000u);
                fillRect(moveAll, 24, 2 + k, 12 - k, 2 + k, 12 + k, 0xFF000000u);
                fillRect(moveAll, 24, 22 - k, 12 - k, 22 - k, 12 + k, 0xFF000000u);
            }
            if (cat::isTextOrSpreadsheetCursorPixels(moveAll.data(), 24, 24, 12.0, 12.0)) textFadeFailMask |= (1u << 10);

            auto colSplit = makeBlank(24);
            fillRect(colSplit, 24, 11, 4, 13, 20, 0xFF000000u);
            fillRect(colSplit, 24, 3, 11, 21, 13, 0xFF000000u);
            for (int k = 0; k < 5; ++k) {
                fillRect(colSplit, 24, 3 + k, 12 - k, 3 + k, 12 + k, 0xFF000000u);
                fillRect(colSplit, 24, 21 - k, 12 - k, 21 - k, 12 + k, 0xFF000000u);
            }
            if (cat::isTextOrSpreadsheetCursorPixels(colSplit.data(), 24, 24, 12.0, 12.0)) textFadeFailMask |= (1u << 11);

            // Real Win32 HCURSOR round-trips (both 32-bit masked color cursor and 1-bit monochrome AND/XOR cursor)
            // with warm-up + 10x steady-state 0 GDI/USER handle leak verification.
            BITMAPV5HEADER bi{};
            bi.bV5Size = sizeof(BITMAPV5HEADER);
            bi.bV5Width = 24;
            bi.bV5Height = -24;
            bi.bV5Planes = 1;
            bi.bV5BitCount = 32;
            bi.bV5Compression = BI_BITFIELDS;
            bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00;
            bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
            void* cBits = nullptr;
            HDC scr = GetDC(nullptr);
            HBITMAP hCol = CreateDIBSection(scr, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &cBits, nullptr, 0);
            ReleaseDC(nullptr, scr);
            // Build valid 1-bit AND mask (bit=1 for transparent background, bit=0 for opaque cross)
            // so color cursors also verify cleanly on headless / non-32bpp display surfaces.
            uint8_t mskBits[24 * 4]{};
            for (int y = 0; y < 24; ++y) {
                for (int x = 0; x < 24; ++x) {
                    if ((excelCross[static_cast<size_t>(y) * 24 + x] >> 24) == 0u) {
                        mskBits[y * 4 + (x >> 3)] |= static_cast<uint8_t>(0x80u >> (x & 7));
                    }
                }
            }
            HBITMAP hMsk = CreateBitmap(24, 24, 1, 1, mskBits);
            HCURSOR hTestCur = nullptr;
            if (hCol && cBits && hMsk) {
                std::memcpy(cBits, excelCross.data(), excelCross.size() * 4);
                ICONINFO ciInfo{};
                ciInfo.fIcon = FALSE;
                ciInfo.xHotspot = 12;
                ciInfo.yHotspot = 12;
                ciInfo.hbmColor = hCol;
                ciInfo.hbmMask = hMsk;
                hTestCur = static_cast<HCURSOR>(CreateIconIndirect(&ciInfo));
                if (!hTestCur || !inspectCustomWinCursorAsText(hTestCur)) textFadeFailMask |= (1u << 12);
            } else {
                textFadeFailMask |= (1u << 13);
            }

            // Also verify classic 1-bit monochrome AND/XOR cursor (hbmColor=nullptr, height=2*h, Excel/WPS style)
            uint8_t monoBits[48 * 4]{};
            for (int y = 0; y < 24; ++y) {
                for (int x = 0; x < 24; ++x) {
                    uint32_t c = excelCross[static_cast<size_t>(y) * 24 + x];
                    if ((c >> 24) == 0u) {
                        monoBits[y * 4 + (x >> 3)] |= static_cast<uint8_t>(0x80u >> (x & 7));          // AND=1, XOR=0 (transparent)
                    } else if ((c & 0x00FFFFFFu) != 0u) {
                        monoBits[(y + 24) * 4 + (x >> 3)] |= static_cast<uint8_t>(0x80u >> (x & 7));   // AND=0, XOR=1 (white)
                    }
                }
            }
            HBITMAP hMonoMsk = CreateBitmap(24, 48, 1, 1, monoBits);
            HCURSOR hMonoCur = nullptr;
            if (hMonoMsk) {
                ICONINFO mInfo{};
                mInfo.fIcon = FALSE;
                mInfo.xHotspot = 12;
                mInfo.yHotspot = 12;
                mInfo.hbmMask = hMonoMsk;
                mInfo.hbmColor = nullptr;
                hMonoCur = static_cast<HCURSOR>(CreateIconIndirect(&mInfo));
                if (!hMonoCur || !inspectCustomWinCursorAsText(hMonoCur)) textFadeFailMask |= (1u << 14);
            } else {
                textFadeFailMask |= (1u << 15);
            }

            // Steady-state 10x leak check after first-use Win32 GDI/USER cursor cache warm-up
            DWORD gdiC0 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
            DWORD usrC0 = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
            for (int iter = 0; iter < 10; ++iter) {
                if (hTestCur && !inspectCustomWinCursorAsText(hTestCur)) textFadeFailMask |= (1u << 12);
                if (hMonoCur && !inspectCustomWinCursorAsText(hMonoCur)) textFadeFailMask |= (1u << 14);
            }
            if (GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) != gdiC0 ||
                GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS) != usrC0) {
                textFadeFailMask |= (1u << 16);
            }

            if (hTestCur) DestroyCursor(hTestCur);
            if (hMonoCur) DestroyCursor(hMonoCur);
            if (hCol) DeleteObject(hCol);
            if (hMsk) DeleteObject(hMsk);
            if (hMonoMsk) DeleteObject(hMonoMsk);
        }
    }
    bool textFadeOk = (textFadeFailMask == 0);

    // Verify TranslucentTB-style cascading Fluent MenuFlyout renders cleanly in dark & light themes,
    // opens cascading submenus, dispatches real clicks, and leaks 0 GDI/USER handles.
    bool trayMenuOk = true;
    long menuGdiDelta = 0, menuUsrDelta = 0;
    {
        cat::LiquidGlassMenu tm;
        cat::LiquidGlassMenu::State st = app.getTrayMenuState();
        std::vector<uint32_t> pxDark, pxLight;
        int mw = 0, mh = 0, lw = 0, lh = 0;
        // First render warms up process-wide GDI font / uxtheme cache
        if (!tm.renderPreview(st, App::makeTrayCmdIds(), app.dpiScale, true, pxDark, mw, mh) || mw < 280 || mh < 300) {
            trayMenuOk = false;
        }
        DWORD gdiM0 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        DWORD usrM0 = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        st.langMode = 2; st.isEnglish = true;
        if (!tm.renderPreview(st, App::makeTrayCmdIds(), app.dpiScale, false, pxLight, lw, lh) || lw < 280 || lh < 300) {
            trayMenuOk = false;
        }
        // Verify real Win32 cascading submenu open + click dispatch + main checkmark toggle + zero leaks!
        UINT clickedCmd = 0;
        int clickCount = 0;
        if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                     [&]() { return st; },
                     [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; },
                     false, false)) {
            trayMenuOk = false;
        } else {
            // 1) Hover submenu row 0 ("Cat Coat") -> must open cascading submenu surface
            int subRowX = 0, subRowY = 0;
            if (!tm.getMainSubmenuCenter(0, subRowX, subRowY)) trayMenuOk = false;
            SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(subRowX, subRowY));
            if (!tm.isSubOpen() || !tm.subHwnd()) trayMenuOk = false;
            // 2) Click "Black" inside cascading submenu -> must fire IDM_COAT_BLACK and close both surfaces
            int subItemX = 0, subItemY = 0;
            if (!tm.getSubItemCenterByCmd(IDM_COAT_BLACK, subItemX, subItemY)) trayMenuOk = false;
            SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(subItemX, subItemY));
            SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(subItemX, subItemY));
            if (clickCount != 1 || clickedCmd != IDM_COAT_BLACK || tm.isOpen() || tm.isSubOpen()) trayMenuOk = false;
        }
        // 3) Re-open main menu, click divider between Cursor(2) & Behavior(3) (must stay open),
        //    then hover Settings(4) and click Toggle (IDM_FUN_ANIMS) inside grouped submenu
        if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                     [&]() { return st; },
                     [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; },
                     false, false)) {
            trayMenuOk = false;
        } else {
            int curX = 0, curY = 0, behX = 0, behY = 0, setX = 0, setY = 0;
            if (!tm.getMainSubmenuCenter(2, curX, curY) || !tm.getMainSubmenuCenter(3, behX, behY) ||
                !tm.getMainSubmenuCenter(4, setX, setY)) trayMenuOk = false;
            int divX = curX, divY = (curY + behY) / 2;
            SendMessageW(tm.hwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(divX, divY));
            SendMessageW(tm.hwnd(), WM_LBUTTONUP, 0, MAKELPARAM(divX, divY));
            if (!tm.isOpen()) trayMenuOk = false;
            SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(setX, setY));
            int togX = 0, togY = 0;
            if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_FUN_ANIMS, togX, togY)) trayMenuOk = false;
            SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(togX, togY));
            SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(togX, togY));
            if (clickCount != 2 || clickedCmd != IDM_FUN_ANIMS || tm.isOpen()) trayMenuOk = false;
            tm.close();
        }
        // 4) Open Opacity submenu (subIdx=6), drag continuous slider to 50% (60% opacity), verify live callback & save!
        int sliderPct = 100;
        bool sliderSaved = false;
        if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                     [&]() { st.opacityPct = sliderPct; return st; },
                     [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; },
                     false, false,
                     [&](int pct, bool saveNow) { sliderPct = pct; if (saveNow) sliderSaved = true; })) {
            trayMenuOk = false;
        } else {
            int opRowX = 0, opRowY = 0, slX = 0, slY = 0;
            if (!tm.getMainSubmenuCenter(6, opRowX, opRowY)) trayMenuOk = false;
            SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(opRowX, opRowY));
            if (!tm.isSubOpen() || !tm.subHwnd() || !tm.getSubSliderPoint(0.5, slX, slY)) trayMenuOk = false;
            SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(slX, slY));
            SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(slX, slY));
            if (sliderPct < 58 || sliderPct > 62 || !sliderSaved || !tm.isOpen()) trayMenuOk = false;
            tm.close();
        }
        // 5) Open Behavior & Follow grouped submenu (subIdx=3): drag Follow Speed slider to 60% (~200=2.0x) + Classic + Reset
        {
            int spdVal = 100;
            bool spdSaved = false;
            if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                         [&]() { return app.getTrayMenuState(); },
                         [&](UINT cid, bool) { app.handleCommand(cid); }, false, false, nullptr,
                         [&](int spd, bool saveNow) { app.followSpeed = spdVal = spd; if (saveNow) spdSaved = true; })) {
                trayMenuOk = false;
            } else {
                int fx = 0, fy = 0, slX = 0, slY = 0;
                if (!tm.getMainSubmenuCenter(3, fx, fy)) trayMenuOk = false;
                SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(fx, fy));
                if (!tm.isSubOpen() || !tm.subHwnd() || !tm.getSubSliderPoint(0.6, slX, slY)) trayMenuOk = false;
                SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(slX, slY));
                SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(slX, slY));
                if (spdVal < 190 || spdVal > 210 || !spdSaved || !tm.isOpen()) trayMenuOk = false;
                int cx = 0, cy = 0;
                if (!tm.getSubItemCenterByCmd(IDM_FOLLOW_CLASSIC, cx, cy)) trayMenuOk = false;
                SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
                SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
                if (tm.isOpen() || app.getTrayMenuState().followSpeed != cat::kFollowSpeedClassic) trayMenuOk = false;
                tm.close();
            }
            app.handleCommand(IDM_FOLLOW_RESET);
            if (app.followSpeed != cat::kFollowSpeedDefault) trayMenuOk = false;
        }
        // 6) Verify System Settings grouped submenu (subIdx=4) dispatches toggles, language & Check for Updates cleanly
        if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                     [&]() { return app.getTrayMenuState(); },
                     [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; }, false, false)) {
            trayMenuOk = false;
        } else {
            int sx = 0, sy = 0, ux = 0, uy = 0, rx = 0, ry = 0;
            if (!tm.getMainSubmenuCenter(4, sx, sy)) trayMenuOk = false;
            SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(sx, sy));
            if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_OPEN_REPO, rx, ry)) trayMenuOk = false;
            if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_CHECK_UPDATES, ux, uy)) trayMenuOk = false;
            SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(ux, uy));
            SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(ux, uy));
            if (clickedCmd != IDM_CHECK_UPDATES || tm.isOpen()) trayMenuOk = false;
            tm.close();
            // Also verify GitHub Repository item dispatches cleanly (Issue #24)
            if (tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                        [&]() { return app.getTrayMenuState(); },
                        [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; }, false, false)) {
                SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(sx, sy));
                if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_OPEN_REPO, rx, ry)) trayMenuOk = false;
                SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(rx, ry));
                SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(rx, ry));
                if (clickedCmd != IDM_OPEN_REPO || tm.isOpen()) trayMenuOk = false;
                tm.close();
            } else {
                trayMenuOk = false;
            }
        }
        // 7) Verify Cursor Style submenu (subIdx=2) exposes Black Dot (IDM_CUR_DOT) while keeping CatnipWand default
        if (app.cursorStyle != cat::CursorStyle::CatnipWand) trayMenuOk = false;
        if (!tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                     [&]() { return app.getTrayMenuState(); },
                     [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; }, false, false)) {
            trayMenuOk = false;
        } else {
            int cx = 0, cy = 0;
            if (!tm.getMainSubmenuCenter(2, cx, cy)) trayMenuOk = false;
            SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(cx, cy));
            if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_CUR_DOT, cx, cy)) trayMenuOk = false;
            SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(cx, cy));
            SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(cx, cy));
            if (clickedCmd != IDM_CUR_DOT || tm.isOpen()) trayMenuOk = false;
            tm.close();
        }
        // 8) Verify Issue #17 MyDockFinder resilience (open-grace WA_INACTIVE debounce + top-bar downward anchor)
        //    and Issue #18 Pink Paw Pads toggle inside Settings submenu (subIdx=4)
        {
            POINT topBarPt{app.workRect.right - 80, app.workRect.top + 8};
            if (!tm.open(hInst, topBarPt, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                         [&]() { return app.getTrayMenuState(); },
                         [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; }, false, false)) {
                trayMenuOk = false;
            } else {
                if (!tm.wasJustOpened()) trayMenuOk = false;
                // Transient WA_INACTIVE immediately on open must NOT dismiss the menu!
                SendMessageW(tm.hwnd(), WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
                if (!tm.isOpen()) trayMenuOk = false;
                // Top-anchored trigger must open near the TOP of workRect (below cursor), not jump to bottom!
                RECT mr{};
                int workMidY = (app.workRect.top + app.workRect.bottom) / 2;
                if (!GetWindowRect(tm.hwnd(), &mr) || mr.top >= workMidY) trayMenuOk = false;
                // Verify IDM_PAW_PADS is present and dispatches in Settings submenu
                int sx = 0, sy = 0, padX = 0, padY = 0;
                if (!tm.getMainSubmenuCenter(4, sx, sy)) trayMenuOk = false;
                SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(sx, sy));
                if (!tm.isSubOpen() || !tm.getSubItemCenterByCmd(IDM_PAW_PADS, padX, padY)) trayMenuOk = false;
                SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(padX, padY));
                SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(padX, padY));
                if (clickedCmd != IDM_PAW_PADS || tm.isOpen()) trayMenuOk = false;
                tm.close();
            }
        }
        // 9) Verify Global Pause Shortcut submenu (subIdx=8, right below Pause Cat) + inline recorder panel
        //    (accept, invalid reject, occupied reject, Esc cancel, WA_INACTIVE cancel, top-bar anchor, 0 handle leaks)
        {
            if (tm.open(hInst, center, app.workRect, app.dpiScale, App::makeTrayCmdIds(),
                        [&]() { return app.getTrayMenuState(); },
                        [&](UINT cid, bool) { clickedCmd = cid; ++clickCount; }, false, false)) {
                int bx = 0, by = 0, pkx = 0, pky = 0, tgx = 0, tgy = 0, edx = 0, edy = 0, rsx = 0, rsy = 0;
                // Behavior & Follow (subIdx=3) must stay clean without hotkey items
                if (!tm.getMainSubmenuCenter(3, bx, by)) trayMenuOk = false;
                SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(bx, by));
                if (!tm.isSubOpen() || tm.getSubItemCenterByCmd(IDM_HOTKEY_TOGGLE, tgx, tgy)) trayMenuOk = false;
                // Pause Shortcut submenu (subIdx=8) right below Pause Cat exposes Toggle / Customize / Reset
                if (!tm.getMainSubmenuCenter(8, pkx, pky)) trayMenuOk = false;
                SendMessageW(tm.hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(pkx, pky));
                if (!tm.isSubOpen() ||
                    !tm.getSubItemCenterByCmd(IDM_HOTKEY_TOGGLE, tgx, tgy) ||
                    !tm.getSubItemCenterByCmd(IDM_HOTKEY_EDIT, edx, edy) ||
                    !tm.getSubItemCenterByCmd(IDM_HOTKEY_RESET, rsx, rsy)) {
                    trayMenuOk = false;
                }
                SendMessageW(tm.subHwnd(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(edx, edy));
                SendMessageW(tm.subHwnd(), WM_LBUTTONUP, 0, MAKELPARAM(edx, edy));
                if (clickedCmd != IDM_HOTKEY_EDIT || tm.isOpen()) trayMenuOk = false;
                tm.close();
            } else {
                trayMenuOk = false;
            }

            // Recorder panel tests: invalid key, occupied key, accepted key, Esc cancel, WA_INACTIVE cancel, top-bar anchor
            cat::HotkeySpec acceptedHk{};
            int cancelCount = 0;
            bool rejectNext = true;
            POINT topBarPt{app.workRect.right - 80, app.workRect.top + 8};
            if (!tm.openHotkeyRecorder(hInst, topBarPt, app.workRect, app.dpiScale, false, L"Alt+Q", false, false, false,
                                       [&](const cat::HotkeySpec& hk) -> std::wstring {
                                           if (rejectNext) { rejectNext = false; return L"taken"; }
                                           acceptedHk = hk;
                                           return L"";
                                       },
                                       [&]() { ++cancelCount; })) {
                trayMenuOk = false;
            } else {
                RECT rr{};
                int workMidY = (app.workRect.top + app.workRect.bottom) / 2;
                if (!tm.isRecordingHotkey() || !GetWindowRect(tm.hwnd(), &rr) || rr.top >= workMidY) trayMenuOk = false;
                // Plain 'Q' must be rejected inline and keep recorder open
                SendMessageW(tm.hwnd(), WM_KEYDOWN, 'Q', 0);
                if (!tm.isRecordingHotkey() || tm.recordingError().empty()) trayMenuOk = false;
                // Occupied Alt+P (WM_SYSKEYDOWN with KF_ALTDOWN bit 29) must keep recorder open with error
                SendMessageW(tm.hwnd(), WM_SYSKEYDOWN, 'P', static_cast<LPARAM>(1u << 29));
                if (!tm.isRecordingHotkey() || tm.recordingError() != L"taken") trayMenuOk = false;
                // Accepted F9 must close cleanly without firing cancel
                SendMessageW(tm.hwnd(), WM_KEYDOWN, VK_F9, 0);
                if (tm.isOpen() || acceptedHk != cat::HotkeySpec{0, VK_F9} || cancelCount != 0) trayMenuOk = false;
            }
            // Esc cancel
            if (!tm.openHotkeyRecorder(hInst, center, app.workRect, app.dpiScale, true, L"F9", true, false, false,
                                       [](const cat::HotkeySpec&) { return L""; },
                                       [&]() { ++cancelCount; })) {
                trayMenuOk = false;
            } else {
                SendMessageW(tm.hwnd(), WM_KEYDOWN, VK_ESCAPE, 0);
                if (tm.isOpen() || cancelCount != 1) trayMenuOk = false;
            }
            // Focus-loss (WA_INACTIVE) cancel after open-grace
            if (!tm.openHotkeyRecorder(hInst, center, app.workRect, app.dpiScale, true, L"F9", true, false, false,
                                       [](const cat::HotkeySpec&) { return L""; },
                                       [&]() { ++cancelCount; })) {
                trayMenuOk = false;
            } else {
                tm.expireOpenGraceForTest();
                SendMessageW(tm.hwnd(), WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 0), 0);
                if (tm.isOpen() || cancelCount != 2) trayMenuOk = false;
            }
        }
        if (tm.isOpen() || tm.isSubOpen()) trayMenuOk = false;
        DWORD gdiM1 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        DWORD usrM1 = GetGuiResources(GetCurrentProcess(), GR_USEROBJECTS);
        menuGdiDelta = static_cast<long>(gdiM1) - static_cast<long>(gdiM0);
        menuUsrDelta = static_cast<long>(usrM1) - static_cast<long>(usrM0);
        if (menuGdiDelta != 0 || menuUsrDelta != 0) trayMenuOk = false;
    }

    // Verify Win32 RegisterHotKey lifecycle (default OFF, real register/conflict/unregister round-trip)
    bool hotkeyOk = true;
    {
        if (app.pauseHotkeyEnabled != false || app.pauseHotkey != cat::kDefaultPauseHotkey) hotkeyOk = false;
        if (!cat::isValidHotkey(cat::kDefaultPauseHotkey, false) ||
            cat::isValidHotkey({0, 'Q'}, false) ||
            cat::isValidHotkey({cat::kHotkeyModCmd, 'Q'}, false) ||
            cat::isValidHotkey({cat::kHotkeyModAlt, VK_CAPITAL}, false) ||
            cat::isValidHotkey({cat::kHotkeyModAlt, VK_PROCESSKEY}, false) ||
            cat::isValidHotkey({cat::kHotkeyModAlt, VK_F4}, false) ||
            cat::isValidHotkey({cat::kHotkeyModAlt, VK_TAB}, false) ||
            cat::isValidHotkey({cat::kHotkeyModCtrl | cat::kHotkeyModAlt, VK_DELETE}, false) ||
            !cat::isValidHotkey({0, VK_F12}, false) ||
            cat::formatHotkeyWide(cat::kDefaultPauseHotkey) != L"Alt+Q") {
            hotkeyOk = false;
        }
        WNDCLASSW hkc{};
        hkc.lpfnWndProc = DefWindowProcW;
        hkc.hInstance = hInst;
        hkc.lpszClassName = L"CatCursorHkTestWnd";
        RegisterClassW(&hkc);
        HWND hkWnd1 = CreateWindowExW(0, hkc.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
        HWND hkWnd2 = CreateWindowExW(0, hkc.lpszClassName, L"", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
        if (!hkWnd1 || !hkWnd2) {
            hotkeyOk = false;
        } else {
            App hkApp;
            hkApp.selfTest = true;
            hkApp.msgHwnd = hkWnd1;
            cat::HotkeySpec uncommon{cat::kHotkeyModCtrl | cat::kHotkeyModAlt | cat::kHotkeyModShift, VK_F12};
            // Occupy uncommon combo on hkWnd2 -> hkApp must detect conflict cleanly
            bool occupied = (RegisterHotKey(hkWnd2, 99, App::winHotkeyMods(uncommon.mods), uncommon.key) != FALSE);
            if (occupied) {
                if (hkApp.registerHotkeySpec(uncommon) || hkApp.hotkeyRegistered) hotkeyOk = false;
                UnregisterHotKey(hkWnd2, 99);
            }
            if (!hkApp.registerHotkeySpec(uncommon) || !hkApp.hotkeyRegistered || !hkApp.pauseHotkeyActive) hotkeyOk = false;
            hkApp.suspendPauseHotkey();
            if (hkApp.hotkeyRegistered || hkApp.pauseHotkeyActive) hotkeyOk = false;
            hkApp.msgHwnd = nullptr;
        }
        if (hkWnd1) DestroyWindow(hkWnd1);
        if (hkWnd2) DestroyWindow(hkWnd2);
    }

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));

    bool passed = app.drawn && visible >= 100 && clickThrough && sleepTier == 2 && fsTestOk &&
                  noTeleportOk && followSpeedOk && remapOk && yarnModeOk && yarnZOk && captureHideOk &&
                  prefsOk && pawprintsOk && dizzyOk && funAnimsOk && displayChangeOk && textFadeOk &&
                  trayMenuOk && hotkeyOk;
    std::ofstream log(std::filesystem::path(getExeDir() + L"\\test.log"), std::ios::trunc);
    log << (passed ? "status=ok" : "status=fail")
        << " sprite=" << app.catWin.width() << "x" << app.catWin.height()
        << " dpi=" << app.dpiScale
        << " visible_pixels=" << visible
        << " click_through=" << (clickThrough ? "true" : "false")
        << " sleep_tier=" << sleepTier
        << " fs_detect=" << (fsTestOk ? "true" : "false")
        << " no_teleport=" << (noTeleportOk ? "true" : "false")
        << " follow_speed_ok=" << (followSpeedOk ? "true" : "false")
        << " max_step_dip=" << maxStepDip
        << " remap_ok=" << (remapOk ? "true" : "false")
        << " yarn_mode_ok=" << (yarnModeOk ? "true" : "false")
        << " yarn_z_ok=" << (yarnZOk ? "true" : "false")
        << " capture_hide_ok=" << (captureHideOk ? "true" : "false")
        << " prefs_ok=" << (prefsOk ? "true" : "false")
        << " pawprints_ok=" << (pawprintsOk ? "true" : "false")
        << " dizzy_ok=" << (dizzyOk ? "true" : "false")
        << " fun_anims_ok=" << (funAnimsOk ? "true" : "false")
        << " fun_mask=" << funMask
        << " display_change_ok=" << (displayChangeOk ? "true" : "false")
        << " text_fade_ok=" << (textFadeOk ? "true" : "false")
        << " text_fade_fail_mask=" << textFadeFailMask
        << " tray_menu_ok=" << (trayMenuOk ? "true" : "false")
        << " hotkey_ok=" << (hotkeyOk ? "true" : "false")
        << " menu_gdi_delta=" << menuGdiDelta
        << " menu_user_delta=" << menuUsrDelta
        << " gdi_delta=" << static_cast<long>(gdiAfter - gdiBefore)
        << " user_delta=" << static_cast<long>(usrAfter - usrBefore)
        << " private_kb=" << (pmc.PrivateUsage / 1024)
        << " working_set_kb=" << (pmc.WorkingSetSize / 1024)
        << "\n";

    if (!passed) return 3;
    return 0;
}

int runBench(HINSTANCE hInst, int seconds) {
    App app;
    app.hInst = hInst;
    app.selfTest = true;

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteBench";
    RegisterClassW(&sc);

    if (!app.catWin.create(hInst, sc.lpszClassName) || !app.yarnWin.create(hInst, sc.lpszClassName)) return 1;

    POINT center{GetSystemMetrics(SM_CXSCREEN) / 2, GetSystemMetrics(SM_CYSCREEN) / 2};
    app.updateMonitorFor(center);

    // Trim once after init
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    double start = nowMs();
    double end = start + seconds * 1000.0;
    std::vector<double> renderTimes;
    renderTimes.reserve(static_cast<size_t>(seconds) * 140);
    int frames = 0;
    double cur = start;

    app.coat = cat::CatCoat::Orange; // worst-case coat (with tabby stripes + clip!)
    while ((cur = nowMs()) < end) {
        double phase = (cur - start) / 1000.0;
        POINT p{
            center.x + static_cast<LONG>(std::cos(phase * 2.5) * 360.0),
            center.y + static_cast<LONG>(std::sin(phase * 1.9) * 220.0)
        };
        double t0 = nowMs();
        app.pollPointer(p, t0);
        if (frames == 60) {
            app.beginYarn((p.x - app.monRect.left) / app.dpiScale, (p.y - app.monRect.top) / app.dpiScale);
        } else if (frames == 180) {
            app.releaseYarn(t0);
        }
        app.renderFrame(t0);
        double dtRender = nowMs() - t0;
        renderTimes.push_back(dtRender);
        frames++;

        // Pace to 120 Hz
        Sleep(7);
    }

    std::sort(renderTimes.begin(), renderTimes.end());
    double sum = 0;
    for (double v : renderTimes) sum += v;
    double avg = renderTimes.empty() ? 0 : sum / renderTimes.size();
    double p50 = renderTimes.empty() ? 0 : renderTimes[renderTimes.size() / 2];
    double p95 = renderTimes.empty() ? 0 : renderTimes[static_cast<size_t>(renderTimes.size() * 0.95)];
    double mx  = renderTimes.empty() ? 0 : renderTimes.back();

    PROCESS_MEMORY_COUNTERS_EX pmc{};
    GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc));

    std::ofstream log(std::filesystem::path(getExeDir() + L"\\bench.log"), std::ios::trunc);
    log << "frames=" << frames
        << " avg_ms=" << avg
        << " p50_ms=" << p50
        << " p95_ms=" << p95
        << " max_ms=" << mx
        << " private_kb=" << (pmc.PrivateUsage / 1024)
        << " working_set_kb=" << (pmc.WorkingSetSize / 1024)
        << " peak_ws_kb=" << (pmc.PeakWorkingSetSize / 1024)
        << "\n";
    return 0;
}

void enablePerMonitorDpiAwareness() {
    // 1) Win10 1703+ / Win11: Per-Monitor v2
    if (HMODULE u32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto fn = reinterpret_cast<SetDpiCtxFn>(GetProcAddress(u32, "SetProcessDpiAwarenessContext"))) {
            if (fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
        }
    }
    // 2) Win8.1 / early Win10: Per-Monitor v1 via shcore.dll
    if (HMODULE sh = LoadLibraryW(L"shcore.dll")) {
        using SetDpiAwareFn = HRESULT(WINAPI*)(int);
        if (auto fn = reinterpret_cast<SetDpiAwareFn>(GetProcAddress(sh, "SetProcessDpiAwareness"))) {
            if (SUCCEEDED(fn(2 /* PROCESS_PER_MONITOR_DPI_AWARE */))) return;
        }
    }
    // 3) Win7 / Win8 fallback: System DPI aware
    SetProcessDPIAware();
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, LPWSTR, int) {
    enablePerMonitorDpiAwareness();

    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    auto freeArgs = [&]() { if (argv) LocalFree(argv); };

    if (argc >= 2 && wcscmp(argv[1], L"--restore") == 0) {
        freeArgs();
        return cat::LaserCursor::restore() ? 0 : 1;
    }
    // Ajout Lazuli : ferme proprement le chat en cours (pointeur Windows remis), puis attend la fin (4 s au plus).
    if (argc >= 2 && wcscmp(argv[1], L"--quit") == 0) {
        freeArgs();
        HWND w = FindWindowW(L"CatCursorMsgWnd", nullptr);
        if (!w) return 0;
        DWORD pid = 0;
        GetWindowThreadProcessId(w, &pid);
        HANDLE p = OpenProcess(SYNCHRONIZE, FALSE, pid);
        PostMessageW(w, WM_CLOSE, 0, 0);
        DWORD r = p ? WaitForSingleObject(p, 4000) : WAIT_FAILED;
        if (p) CloseHandle(p);
        return r == WAIT_OBJECT_0 ? 0 : 1;
    }
    if (argc >= 2 && wcscmp(argv[1], L"--reload") == 0) { // 0 : reçu, 1 : aucun chat ouvert
        freeArgs();
        HWND w = FindWindowW(L"CatCursorMsgWnd", nullptr);
        return w && PostMessageW(w, WM_APP_RELOAD, 0, 0) ? 0 : 1;
    }
    if (argc >= 4 && wcscmp(argv[1], L"--preview") == 0) {
        std::wstring out = argv[2], l = argv[3];
        int n = argc >= 5 ? _wtoi(argv[4]) : 4;
        freeArgs();
        std::string look;
        for (wchar_t ch : l) look.push_back(ch < 128 ? static_cast<char>(ch) : '?');
        return runPreview(out, look, n);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--guard") == 0) {
        DWORD pid = static_cast<DWORD>(_wtoi(argv[2]));
        freeArgs();
        return runGuard(pid);
    }
    if (argc >= 2 && wcscmp(argv[1], L"--self-test") == 0) {
        freeArgs();
        return runSelfTest(hInst);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--render-samples") == 0) {
        std::wstring dir = argv[2];
        freeArgs();
        return runRenderSamples(dir);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--render-cursors") == 0) {
        std::wstring outPath = argv[2];
        freeArgs();
        return runRenderCursors(outPath);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--render-menu") == 0) {
        std::wstring outDir = argv[2];
        freeArgs();
        return runRenderMenu(outDir);
    }
    if (argc >= 2 && wcscmp(argv[1], L"--bench") == 0) {
        int sec = (argc >= 3) ? std::max(1, _wtoi(argv[2])) : 4;
        freeArgs();
        return runBench(hInst, sec);
    }
    if (argc >= 3 && wcscmp(argv[1], L"--lazuli") == 0) g_lazuliPid = static_cast<DWORD>(_wtoi(argv[2]));
    freeArgs();

    // Single-instance mutex
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\CatCursor.Windows");
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 2;
    }

    App app;
    g_app = &app;
    app.hInst = hInst;
    app.lastMouseInputTick.store(GetTickCount(), std::memory_order_relaxed);
    app.loadPrefs();
    app.taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    DWORD selfPid = GetCurrentProcessId();
    std::wstring evName = activeEventName(selfPid);
    std::wstring readyName = evName + L".Ready";
    app.activeEvent = CreateEventW(nullptr, TRUE, FALSE, evName.c_str());
    HANDLE hReady = CreateEventW(nullptr, TRUE, FALSE, readyName.c_str());

    // Register window classes
    WNDCLASSW mc{};
    mc.lpfnWndProc = msgWndProc;
    mc.hInstance = hInst;
    mc.lpszClassName = L"CatCursorMsgWnd";
    RegisterClassW(&mc);

    WNDCLASSW sc{};
    sc.lpfnWndProc = spriteWndProc;
    sc.hInstance = hInst;
    sc.lpszClassName = L"CatCursorSpriteWnd";
    RegisterClassW(&sc);

    app.spriteClassName = sc.lpszClassName;
    app.msgHwnd = CreateWindowExW(0, mc.lpszClassName, L"CatCursor", 0, 0, 0, 0, 0, nullptr, nullptr, hInst, nullptr);
    if (!app.msgHwnd || !app.catWin.create(hInst, sc.lpszClassName) || !app.yarnWin.create(hInst, sc.lpszClassName)) {
        CloseHandle(hReady);
        CloseHandle(app.activeEvent);
        CloseHandle(mutex);
        return 1;
    }
    app.applyCaptureVisibility();

    // Spawn lightweight crash-recovery guard process
    {
        std::wstring cmd = L"\"" + getExePath() + L"\" --guard " + std::to_wstring(selfPid);
        std::vector<wchar_t> cmdBuf(cmd.begin(), cmd.end());
        cmdBuf.push_back(L'\0');
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(nullptr, cmdBuf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
            CloseHandle(hReady);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        CloseHandle(pi.hThread);
        app.guardProc = pi.hProcess;
        if (WaitForSingleObject(hReady, 5000) != WAIT_OBJECT_0) {
            TerminateProcess(app.guardProc, 1);
            CloseHandle(app.guardProc);
            CloseHandle(hReady);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        CloseHandle(hReady);
        app.guardWaitThread = CreateThread(nullptr, 0, guardWatcherProc, &app, 0, nullptr);
    }

    if (!app.addTrayIconWithRetry()) app.handleTrayUnavailable();
    if (g_lazuliPid) {
        if (HANDLE t = CreateThread(nullptr, 0, lazuliWatcherProc, app.msgHwnd, 0, nullptr)) CloseHandle(t);
    }
    if (!app.closing) {
        app.clipListening = (AddClipboardFormatListener(app.msgHwnd) != FALSE);
        SetTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK, 500, nullptr);
        app.syncPauseHotkeyRegistration();
    }

    // High-resolution waitable timer (Windows 10 1803+ / Windows 11)
    app.waitTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!app.waitTimer) {
        app.waitTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
    }

    // Check if already in fullscreen/game at startup before hooking/replacing cursor
    app.autoPaused = app.autoPauseFullscreen ? isFullscreenOrGameActive() : false;
    if (app.closing) {
        // Tray icon unavailable: skip mouse hook and cursor swap; let WM_QUIT drain cleanly.
    } else if (app.autoPaused) {
        app.suspended = true;
        app.updateTrayTip(app.trayTipSilent());
    } else {
        if (!app.installMouseHook()) {
            app.closing = true;
            app.suspendPauseHotkey();
            KillTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK);
            app.removeTrayIcon();
            TerminateProcess(app.guardProc, 0);
            CloseHandle(app.guardProc);
            CloseHandle(app.activeEvent);
            CloseHandle(mutex);
            return 1;
        }
        app.prevAsyncPrimaryDown = app.queryPrimaryMouseDown();
        POINT pt{};
        GetCursorPos(&pt);
        double tNow = nowMs();
        app.pollPointer(pt, tNow);
        app.renderFrame(tNow);
        app.armNextTimer(tNow);
    }

    // Shed one-time initialization pages
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));

    // Event-driven high-res message + animation loop
    MSG msg{};
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        if (app.suspended) {
            if (GetMessageW(&msg, nullptr, 0, 0) <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            continue;
        }

        DWORD waitRes = MsgWaitForMultipleObjects(1, &app.waitTimer, FALSE, INFINITE, QS_ALLINPUT);
        if (waitRes == WAIT_OBJECT_0) {
            double now = nowMs();
            app.handleMouseEvents(now);
            POINT curPt{};
            GetCursorPos(&curPt);
            app.pollPointer(curPt, now);
            app.renderFrame(now);
            app.armNextTimer(now);
        }
    }

    // Clean teardown & restore cursor
    app.closing = true;
    app.suspendPauseHotkey();
    app.trayMenu.close();
    if (app.clipListening) { RemoveClipboardFormatListener(app.msgHwnd); app.clipListening = false; }
    KillTimer(app.msgHwnd, IDT_FULLSCREEN_CHECK);
    if (app.waitTimer) { CancelWaitableTimer(app.waitTimer); CloseHandle(app.waitTimer); }
    app.uninstallMouseHook();
    app.restoreCursorForExit();
    cat::LaserCursor::cleanupCache();
    app.removeTrayIcon();
    app.clearPawprints(true);
    app.yarnWin.destroy();
    app.catWin.destroy();
    if (app.guardWaitThread) { CloseHandle(app.guardWaitThread); }
    if (app.guardProc) { CloseHandle(app.guardProc); }
    if (app.activeEvent) { CloseHandle(app.activeEvent); }
    CloseHandle(mutex);
    g_app = nullptr;
    return 0;
}
