#pragma once

#include "app_version.h"
#include "canvas2d.h"
#include "hotkey.h"
#include <windows.h>
#include <dwmapi.h>
#include <uxtheme.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <functional>
#include <string>
#include <vector>

namespace cat {

// Native Windows 11 Fluent cascading MenuFlyout (TranslucentTB-style) for the system tray.
// - Single-column minimalist layout with crisp 1.25px monochrome Fluent line icons,
//   clean checkmarks (✓), radio dots (•), subtle right chevrons (›), and cascading
//   real-time Acrylic submenus.
// - Windows 11 22H2+: uses native DWMWA_SYSTEMBACKDROP_TYPE (DWMSBT_TRANSIENTWINDOW) +
//   DWMWCP_ROUND + DwmExtendFrameIntoClientArea for genuine 120Hz live Acrylic blur,
//   native 8px rounded corners, native 1px border & shadow, while keeping CatCursor.exe
//   at 0 MiB VRAM (no D3D/DXGI/DirectComposition context in our process).
// - Windows 10/8/7: graceful fallback to a matching clean frosted layered MenuFlyout.
// - Zero resident memory overhead: all DIBs, fonts, theme handles, and windows are freed on close.
class LiquidGlassMenu {
public:
    struct State {
        int coat = 2;              // 0=Black, 1=Orange, 2=Calico, 3=Jianzhou
        int sizeVal = 78;          // 55, 78, 116
        int opacityPct = 100;      // 20..100 continuous global opacity ceiling
        int cursorStyle = 0;       // 0=CatnipWand, 1=Native, 3=LaserDot, 4=Dot
        int yarnMode = 1;          // 0=Always, 1=HideOnFileDrag, 2=Disabled
        int followSpeed = 100;     // 50..300 (0.5x..3.0x continuous) or 2=Classic (v1.0.0)
        int fpsCap = 0;            // 0=Auto, 60, 30
        int langMode = 0;          // 0=Auto, 1=Zh, 2=En
        bool isEnglish = false;    // resolved display language
        bool autoPauseFs = true;
        bool funAnims = true;
        bool showPawPads = true;
        bool showPawprints = false;
        bool textFade = true;
        bool hideCapture = false;
        bool autoStart = false;
        bool userPaused = false;
        bool autoPaused = false;
        bool pauseHotkeyEnabled = false;
        bool pauseHotkeyActive = false;
        std::wstring pauseHotkey = L"Alt+Q";
        double liveFps = 0.0;
    };

    using ActionCallback       = std::function<void(UINT cmdId, bool closeAfter)>;
    using OpacityCallback      = std::function<void(int pct, bool saveNow)>;
    using FollowSpeedCallback  = std::function<void(int speedVal, bool saveNow)>;
    using HotkeyAcceptCallback = std::function<std::wstring(const HotkeySpec&)>;
    using HotkeyCancelCallback = std::function<void()>;
    using StateGetter          = std::function<State()>;

    struct CmdIds {
        UINT coatBlack, coatOrange, coatCalico, coatJianzhou;
        UINT sizeSmall, sizeMedium, sizeLarge;
        UINT opacityReset;
        UINT curCatnip, curLaserDot, curDot, curNative;
        UINT yarnHideFile, yarnAlways, yarnOff;
        UINT followReset, followClassic;
        UINT hotkeyToggle, hotkeyEdit, hotkeyReset;
        UINT fpsAuto, fps60, fps30;
        UINT langAuto, langZh, langEn;
        UINT autoFs, funAnims, pawPads, pawprints, textFade, hideCapture, autoStart;
        UINT openRepo;
        UINT checkUpdates;
        UINT togglePause, exitApp;
    };

    ~LiquidGlassMenu() { close(); }

    HWND hwnd() const { return mainSurf_.hwnd; }
    HWND subHwnd() const { return subSurf_.hwnd; }
    bool isOpen() const { return mainSurf_.hwnd != nullptr && IsWindow(mainSurf_.hwnd); }
    bool isSubOpen() const { return subSurf_.hwnd != nullptr && IsWindow(subSurf_.hwnd); }
    bool isRecordingHotkey() const { return isOpen() && recordingHotkey_; }
    const std::wstring& recordingError() const { return recordingError_; }
    void expireOpenGraceForTest() { openedAtMs_ = 0; }

    bool containsScreenPoint(POINT pt) const {
        auto inHwnd = [&](HWND h) {
            if (!h || !IsWindow(h)) return false;
            RECT r{};
            return GetWindowRect(h, &r) && pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
        };
        return inHwnd(mainSurf_.hwnd) || inHwnd(subSurf_.hwnd);
    }

    // Helper for automated self-test: locate center of a main-menu item by cmdId or submenu index.
    bool getMainItemCenterByCmd(UINT cmdId, int& outX, int& outY) const {
        for (const auto& it : mainItems_) {
            if (it.cmdId == cmdId) {
                outX = static_cast<int>(std::lround((it.x + it.w * 0.5) * dpi_));
                outY = static_cast<int>(std::lround((it.y + it.h * 0.5) * dpi_));
                return true;
            }
        }
        return false;
    }

    bool getMainSubmenuCenter(int subIdx, int& outX, int& outY) const {
        for (const auto& it : mainItems_) {
            if (it.kind == RowKind::Submenu && it.subIdx == subIdx) {
                outX = static_cast<int>(std::lround((it.x + it.w * 0.5) * dpi_));
                outY = static_cast<int>(std::lround((it.y + it.h * 0.5) * dpi_));
                return true;
            }
        }
        return false;
    }

    bool getSubItemCenterByCmd(UINT cmdId, int& outX, int& outY) const {
        for (const auto& it : subItems_) {
            if (it.cmdId == cmdId) {
                outX = static_cast<int>(std::lround((it.x + it.w * 0.5) * dpi_));
                outY = static_cast<int>(std::lround((it.y + it.h * 0.5) * dpi_));
                return true;
            }
        }
        return false;
    }

    bool getSubSliderPoint(double frac01, int& outX, int& outY) const {
        for (const auto& it : subItems_) {
            if (it.kind == RowKind::Slider) {
                double tx0 = it.x + 12.0;
                double tx1 = it.x + it.w - 50.0;
                double dipX = tx0 + std::clamp(frac01, 0.0, 1.0) * (tx1 - tx0);
                outX = static_cast<int>(std::lround(dipX * dpi_));
                outY = static_cast<int>(std::lround((it.y + it.h * 0.5) * dpi_));
                return true;
            }
        }
        return false;
    }

    void close() {
        bool wasOpen = (mainSurf_.hwnd != nullptr || subSurf_.hwnd != nullptr);
        bool fireHotkeyCancel = recordingHotkey_ && !recordingAccepted_;
        HotkeyCancelCallback cancelCb = std::move(onHotkeyCancel_);
        onHotkeyAccept_ = nullptr;
        onHotkeyCancel_ = nullptr;
        recordingHotkey_ = false;
        recordingAccepted_ = false;
        recordingError_.clear();
        recordingModPreview_.clear();
        recordingCurrentLabel_.clear();

        if (wasOpen && opacityDirty_ && onOpacity_) {
            opacityDirty_ = false;
            int finalOp = getState_ ? getState_().opacityPct : 100;
            onOpacity_(finalOp, true);
        }
        if (wasOpen && followSpeedDirty_ && onFollowSpeed_) {
            followSpeedDirty_ = false;
            int finalSpd = getState_ ? getState_().followSpeed : 100;
            onFollowSpeed_(finalSpd, true);
        }
        closeSubmenu();
        destroySurface(mainSurf_);
        releaseSharedResources();
        mainHover_ = -1;
        mainPressed_ = -1;
        openSubIdx_ = -1;
        opacityDirty_ = false;
        followSpeedDirty_ = false;
        mainTrackingLeave_ = false;
        useNativeAcrylic_ = false;
        openedAtMs_ = 0;
        reclaimPosted_ = false;
        if (wasOpen) {
            SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
        }
        if (fireHotkeyCancel && cancelCb) {
            cancelCb();
        }
    }

    bool wasJustOpened() const {
        return isOpen() && openedAtMs_ != 0 && (GetTickCount64() - openedAtMs_) < 220;
    }

    bool wasJustDismissedByTray() const {
        return dismissedByTrayMs_ != 0 && (GetTickCount64() - dismissedByTrayMs_) < 260;
    }

    void markDismissedByTray() {
        dismissedByTrayMs_ = GetTickCount64();
    }

    bool isOutsideWorkRect(POINT pt) const {
        return pt.x < workRect_.left || pt.x >= workRect_.right ||
               pt.y < workRect_.top  || pt.y >= workRect_.bottom;
    }

    void setExcludeFromCapture(bool exclude) {
        excludeCapture_ = exclude;
        DWORD aff = exclude ? 0x00000011u : 0x00000000u;
        if (mainSurf_.hwnd) SetWindowDisplayAffinity(mainSurf_.hwnd, aff);
        if (subSurf_.hwnd)  SetWindowDisplayAffinity(subSurf_.hwnd, aff);
    }

    bool open(HINSTANCE hInst, POINT anchorPt, const RECT& workRect, double dpiScale,
              const CmdIds& ids, StateGetter getter, ActionCallback onAction, bool excludeCapture,
              bool showVisible = true, OpacityCallback onOpacity = nullptr,
              FollowSpeedCallback onFollowSpeed = nullptr) {
        close();
        dismissedByTrayMs_ = 0;
        hInst_ = hInst;
        ids_ = ids;
        getState_ = std::move(getter);
        onAction_ = std::move(onAction);
        onOpacity_ = std::move(onOpacity);
        onFollowSpeed_ = std::move(onFollowSpeed);
        opacityDirty_ = false;
        followSpeedDirty_ = false;
        excludeCapture_ = excludeCapture;
        showVisible_ = showVisible;
        workRect_ = workRect;
        dpi_ = std::clamp(dpiScale, 1.0, 3.0);
        darkTheme_ = isSystemDarkMode();

        ensureWindowClass(hInst);

        State st = getState_ ? getState_() : State{};
        bool tryNative = hasWin11DwmAcrylic();
        padDip_ = tryNative ? 0.0 : FALLBACK_SHADOW_PAD;
        buildMainLayout(st);

        int physW = std::max(64, static_cast<int>(std::lround((mainCardW_ + padDip_ * 2.0) * dpi_)));
        int physH = std::max(64, static_cast<int>(std::lround((mainCardH_ + padDip_ * 2.0) * dpi_)));
        int cardPhysW = static_cast<int>(std::lround(mainCardW_ * dpi_));
        int cardPhysH = static_cast<int>(std::lround(mainCardH_ * dpi_));
        int padPhys   = static_cast<int>(std::lround(padDip_ * dpi_));

        POINT cardOrg = computeCardOrigin(anchorPt, cardPhysW, cardPhysH);
        int cardLeft = cardOrg.x;
        int cardTop  = cardOrg.y;

        mainSurf_.winX = cardLeft - padPhys;
        mainSurf_.winY = cardTop - padPhys;
        mainSurf_.physW = physW;
        mainSurf_.physH = physH;
        mainSurf_.isSub = false;

        if (tryNative) {
            mainSurf_.hwnd = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                kClassName, L"CatCursorMenu",
                WS_POPUP,
                mainSurf_.winX, mainSurf_.winY, physW, physH,
                nullptr, nullptr, hInst, this);
            if (mainSurf_.hwnd && applyWin11Acrylic(mainSurf_.hwnd, darkTheme_)) {
                useNativeAcrylic_ = true;
            } else {
                if (mainSurf_.hwnd) { HWND h = mainSurf_.hwnd; mainSurf_.hwnd = nullptr; DestroyWindow(h); }
                tryNative = false;
            }
        }

        if (!tryNative) {
            useNativeAcrylic_ = false;
            padDip_ = FALLBACK_SHADOW_PAD;
            buildMainLayout(st);
            physW = std::max(64, static_cast<int>(std::lround((mainCardW_ + padDip_ * 2.0) * dpi_)));
            physH = std::max(64, static_cast<int>(std::lround((mainCardH_ + padDip_ * 2.0) * dpi_)));
            padPhys = static_cast<int>(std::lround(padDip_ * dpi_));
            mainSurf_.winX = cardLeft - padPhys;
            mainSurf_.winY = cardTop - padPhys;
            mainSurf_.physW = physW;
            mainSurf_.physH = physH;
            mainSurf_.hwnd = CreateWindowExW(
                WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                kClassName, L"CatCursorMenu",
                WS_POPUP,
                mainSurf_.winX, mainSurf_.winY, physW, physH,
                nullptr, nullptr, hInst, this);
            if (!mainSurf_.hwnd) {
                close();
                return false;
            }
        }

        if (!createSharedResources(mainSurf_.hwnd) || !createSurfaceBuffers(mainSurf_, physW, physH)) {
            close();
            return false;
        }
        if (excludeCapture_) {
            SetWindowDisplayAffinity(mainSurf_.hwnd, 0x00000011u);
        }

        renderMainAndPresent();
        openedAtMs_ = GetTickCount64();
        reclaimPosted_ = false;
        if (showVisible_) {
            ShowWindow(mainSurf_.hwnd, SW_SHOW);
            activateForeground(mainSurf_.hwnd);
            if (useNativeAcrylic_) {
                InvalidateRect(mainSurf_.hwnd, nullptr, FALSE);
                UpdateWindow(mainSurf_.hwnd);
            }
        }
        return true;
    }

    // Lightweight inline Fluent/Acrylic hotkey recorder panel (created on-demand, zero hooks, zero leaks).
    bool openHotkeyRecorder(HINSTANCE hInst, POINT anchorPt, const RECT& workRect, double dpiScale,
                            bool isEnglish, const std::wstring& currentLabel, bool currentlyEnabled,
                            bool excludeCapture, bool showVisible,
                            HotkeyAcceptCallback onAccept, HotkeyCancelCallback onCancel) {
        close();
        dismissedByTrayMs_ = 0;
        hInst_ = hInst;
        excludeCapture_ = excludeCapture;
        showVisible_ = showVisible;
        workRect_ = workRect;
        dpi_ = std::clamp(dpiScale, 1.0, 3.0);
        darkTheme_ = isSystemDarkMode();

        recordingHotkey_ = true;
        recordingAccepted_ = false;
        recordingEnglish_ = isEnglish;
        recordingCurrentlyEnabled_ = currentlyEnabled;
        recordingCurrentLabel_ = currentLabel.empty() ? L"Alt+Q" : currentLabel;
        recordingError_.clear();
        recordingModPreview_.clear();
        onHotkeyAccept_ = std::move(onAccept);
        onHotkeyCancel_ = std::move(onCancel);

        ensureWindowClass(hInst);

        bool tryNative = hasWin11DwmAcrylic();
        padDip_ = tryNative ? 0.0 : FALLBACK_SHADOW_PAD;
        mainCardW_ = 356.0;
        mainCardH_ = 166.0;

        int cardPhysW = static_cast<int>(std::lround(mainCardW_ * dpi_));
        int cardPhysH = static_cast<int>(std::lround(mainCardH_ * dpi_));
        int padPhys   = static_cast<int>(std::lround(padDip_ * dpi_));
        int physW     = std::max(64, static_cast<int>(std::lround((mainCardW_ + padDip_ * 2.0) * dpi_)));
        int physH     = std::max(64, static_cast<int>(std::lround((mainCardH_ + padDip_ * 2.0) * dpi_)));
        POINT cardOrg = computeCardOrigin(anchorPt, cardPhysW, cardPhysH);

        mainSurf_.winX = cardOrg.x - padPhys;
        mainSurf_.winY = cardOrg.y - padPhys;
        mainSurf_.physW = physW;
        mainSurf_.physH = physH;
        mainSurf_.isSub = false;

        if (tryNative) {
            mainSurf_.hwnd = CreateWindowExW(
                WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                kClassName, L"CatCursorHotkeyRecorder",
                WS_POPUP,
                mainSurf_.winX, mainSurf_.winY, physW, physH,
                nullptr, nullptr, hInst, this);
            if (mainSurf_.hwnd && applyWin11Acrylic(mainSurf_.hwnd, darkTheme_)) {
                useNativeAcrylic_ = true;
            } else {
                if (mainSurf_.hwnd) { HWND h = mainSurf_.hwnd; mainSurf_.hwnd = nullptr; DestroyWindow(h); }
                tryNative = false;
            }
        }

        if (!tryNative) {
            useNativeAcrylic_ = false;
            padDip_ = FALLBACK_SHADOW_PAD;
            padPhys = static_cast<int>(std::lround(padDip_ * dpi_));
            physW   = std::max(64, static_cast<int>(std::lround((mainCardW_ + padDip_ * 2.0) * dpi_)));
            physH   = std::max(64, static_cast<int>(std::lround((mainCardH_ + padDip_ * 2.0) * dpi_)));
            mainSurf_.winX = cardOrg.x - padPhys;
            mainSurf_.winY = cardOrg.y - padPhys;
            mainSurf_.physW = physW;
            mainSurf_.physH = physH;
            mainSurf_.hwnd = CreateWindowExW(
                WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
                kClassName, L"CatCursorHotkeyRecorder",
                WS_POPUP,
                mainSurf_.winX, mainSurf_.winY, physW, physH,
                nullptr, nullptr, hInst, this);
            if (!mainSurf_.hwnd) {
                recordingHotkey_ = false;
                onHotkeyAccept_ = nullptr;
                onHotkeyCancel_ = nullptr;
                close();
                return false;
            }
        }

        if (!createSharedResources(mainSurf_.hwnd) || !createSurfaceBuffers(mainSurf_, physW, physH)) {
            recordingHotkey_ = false;
            onHotkeyAccept_ = nullptr;
            onHotkeyCancel_ = nullptr;
            close();
            return false;
        }
        if (excludeCapture_) {
            SetWindowDisplayAffinity(mainSurf_.hwnd, 0x00000011u);
        }

        renderRecordingAndPresent();
        openedAtMs_ = GetTickCount64();
        reclaimPosted_ = false;
        if (showVisible_) {
            ShowWindow(mainSurf_.hwnd, SW_SHOW);
            activateForeground(mainSurf_.hwnd);
            if (useNativeAcrylic_) {
                InvalidateRect(mainSurf_.hwnd, nullptr, FALSE);
                UpdateWindow(mainSurf_.hwnd);
            }
        }
        return true;
    }

    // Offline preview renderer: composites BOTH the main MenuFlyout AND an open left-cascading submenu
    // (matching TranslucentTB's exact layout!) onto a clean dark or light backdrop for visual verification.
    bool renderPreview(const State& st, const CmdIds& ids, double dpiScale, bool darkBg,
                       std::vector<uint32_t>& outBgra, int& outW, int& outH, int previewSubIdx = 3) {
        ids_ = ids;
        dpi_ = std::clamp(dpiScale, 1.0, 3.0);
        darkTheme_ = darkBg;
        useNativeAcrylic_ = false;
        padDip_ = FALLBACK_SHADOW_PAD;

        buildMainLayout(st);
        openSubIdx_ = previewSubIdx;
        mainHover_ = findMainRowForSub(previewSubIdx);
        subHover_ = -1;
        buildSubLayout(openSubIdx_, st);

        int mainW = std::max(64, static_cast<int>(std::lround((mainCardW_ + padDip_ * 2.0) * dpi_)));
        int mainH = std::max(64, static_cast<int>(std::lround((mainCardH_ + padDip_ * 2.0) * dpi_)));
        int subW  = std::max(64, static_cast<int>(std::lround((subCardW_  + padDip_ * 2.0) * dpi_)));
        int subH  = std::max(64, static_cast<int>(std::lround((subCardH_  + padDip_ * 2.0) * dpi_)));

        if (!createSharedResources(nullptr) ||
            !createSurfaceBuffers(mainSurf_, mainW, mainH) ||
            !createSurfaceBuffers(subSurf_, subW, subH)) {
            destroySurface(subSurf_);
            destroySurface(mainSurf_);
            releaseSharedResources();
            return false;
        }

        renderSurface(mainSurf_, mainItems_, mainDividers_, mainCardW_, mainCardH_, mainHover_, -1, st, false);
        renderSurface(subSurf_, subItems_, subDividers_, subCardW_, subCardH_, subHover_, -1, st, true);

        // Compose side-by-side bottom-aligned (exact taskbar popup geometry): [Submenu on left] [gap 2 DIP] [Main menu on right]
        int overlap = static_cast<int>(std::lround((padDip_ * 2.0 - 2.0) * dpi_));
        outW = subW + mainW - overlap;
        outH = std::max(mainH, subH);
        outBgra.assign(static_cast<size_t>(outW) * outH, 0);

        // Clean dark or light desktop wallpaper backdrop
        for (int y = 0; y < outH; ++y) {
            double v = static_cast<double>(y) / std::max(1, outH - 1);
            for (int x = 0; x < outW; ++x) {
                double u = static_cast<double>(x) / std::max(1, outW - 1);
                uint32_t r = darkBg ? static_cast<uint32_t>(18 + 14 * u) : static_cast<uint32_t>(224 + 12 * (1.0 - u));
                uint32_t g = darkBg ? static_cast<uint32_t>(20 + 12 * v) : static_cast<uint32_t>(232 + 10 * v);
                uint32_t b = darkBg ? static_cast<uint32_t>(26 + 18 * (1.0 - u)) : static_cast<uint32_t>(244 + 6 * u);
                outBgra[static_cast<size_t>(y) * outW + x] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
            }
        }

        auto blitOver = [&](const uint32_t* src, int sw, int sh, int ox, int oy) {
            for (int y = 0; y < sh; ++y) {
                int dy = oy + y;
                if (dy < 0 || dy >= outH) continue;
                for (int x = 0; x < sw; ++x) {
                    int dx = ox + x;
                    if (dx < 0 || dx >= outW) continue;
                    uint32_t fg = src[static_cast<size_t>(y) * sw + x];
                    uint32_t fa = (fg >> 24) & 0xFFu;
                    if (fa == 0) continue;
                    uint32_t bg = outBgra[static_cast<size_t>(dy) * outW + dx];
                    uint32_t inv = 255u - fa;
                    uint32_t r = std::min(255u, ((fg >> 16) & 0xFFu) + (((bg >> 16) & 0xFFu) * inv + 127u) / 255u);
                    uint32_t g = std::min(255u, ((fg >> 8) & 0xFFu)  + (((bg >> 8) & 0xFFu)  * inv + 127u) / 255u);
                    uint32_t b = std::min(255u, (fg & 0xFFu)         + ((bg & 0xFFu)         * inv + 127u) / 255u);
                    outBgra[static_cast<size_t>(dy) * outW + dx] = (0xFFu << 24) | (r << 16) | (g << 8) | b;
                }
            }
        };

        // Main menu on right (bottom-aligned), submenu on left aligned cleanly to parent row & bottom work area
        int mainOy = outH - mainH;
        int subOy  = 0;
        if (mainHover_ >= 0 && mainHover_ < static_cast<int>(mainItems_.size())) {
            int wantSubOy = mainOy + static_cast<int>(std::lround((mainItems_[mainHover_].y - PAD_V - padDip_) * dpi_));
            subOy = std::clamp(wantSubOy, 0, std::max(0, outH - subH));
        }
        blitOver(mainSurf_.bits, mainW, mainH, subW - overlap, mainOy);
        blitOver(subSurf_.bits, subW, subH, 0, subOy);

        destroySurface(subSurf_);
        destroySurface(mainSurf_);
        releaseSharedResources();
        openSubIdx_ = -1;
        mainHover_ = -1;
        return true;
    }

private:
    static constexpr wchar_t kClassName[] = L"CatCursorLiquidGlassMenu";
    static constexpr UINT WM_APP_RECLAIM_FOCUS = WM_APP + 0x41;
    static constexpr double FALLBACK_SHADOW_PAD = 12.0;
    static constexpr double CARD_R = 8.0; // Windows 11 MenuFlyout native corner radius
    static constexpr double ROW_H  = 31.0;
    static constexpr double HDR_H  = 22.0;
    static constexpr double PAD_V  = 5.0;
    static constexpr double PAD_H  = 4.0;

    enum class RowKind {
        Submenu,
        Toggle,
        Radio,
        Action,
        Slider,
        Header
    };

    enum class IconId {
        None = 0,
        Cat,
        Size,
        Opacity,
        Cursor,
        Interact,
        Settings,
        Pause,
        Keyboard,
        Exit
    };

    struct MenuRow {
        double x, y, w, h;
        RowKind kind;
        IconId icon;
        UINT cmdId;
        int val;
        int subIdx; // >= 0 for Submenu rows
        bool closeAfter;
        const wchar_t* labelZh;
        const wchar_t* labelEn;
    };

    struct Surface {
        HWND hwnd = nullptr;
        HDC dc = nullptr;
        HBITMAP dib = nullptr;
        HGDIOBJ oldBmp = nullptr;
        uint32_t* bits = nullptr;
        int winX = 0, winY = 0;
        int physW = 0, physH = 0;
        bool isSub = false;
        Canvas2D canvas;
    };

    struct DwmApi {
        using DwmSetAttrFn   = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        using DwmExtendFn    = HRESULT(WINAPI*)(HWND, const MARGINS*);
        using OpenThemeFn    = HTHEME(WINAPI*)(HWND, LPCWSTR);
        using CloseThemeFn   = HRESULT(WINAPI*)(HTHEME);
        using DrawThemeTxtFn = HRESULT(WINAPI*)(HTHEME, HDC, int, int, LPCWSTR, int, DWORD, LPRECT, const DTTOPTS*);

        DwmSetAttrFn setAttr = nullptr;
        DwmExtendFn extendFrame = nullptr;
        OpenThemeFn openTheme = nullptr;
        CloseThemeFn closeTheme = nullptr;
        DrawThemeTxtFn drawThemeTextEx = nullptr;

        static const DwmApi& get() {
            static DwmApi api = []() {
                DwmApi a;
                if (HMODULE hd = LoadLibraryW(L"dwmapi.dll")) {
                    a.setAttr     = reinterpret_cast<DwmSetAttrFn>(GetProcAddress(hd, "DwmSetWindowAttribute"));
                    a.extendFrame = reinterpret_cast<DwmExtendFn>(GetProcAddress(hd, "DwmExtendFrameIntoClientArea"));
                }
                if (HMODULE hu = LoadLibraryW(L"uxtheme.dll")) {
                    a.openTheme       = reinterpret_cast<OpenThemeFn>(GetProcAddress(hu, "OpenThemeData"));
                    a.closeTheme      = reinterpret_cast<CloseThemeFn>(GetProcAddress(hu, "CloseThemeData"));
                    a.drawThemeTextEx = reinterpret_cast<DrawThemeTxtFn>(GetProcAddress(hu, "DrawThemeTextEx"));
                }
                return a;
            }();
            return api;
        }
    };

    static bool isSystemDarkMode() {
        DWORD val = 0, cb = sizeof(val), type = 0;
        if (RegGetValueW(HKEY_CURRENT_USER,
                         L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                         L"AppsUseLightTheme", RRF_RT_REG_DWORD, &type, &val, &cb) == ERROR_SUCCESS) {
            return val == 0;
        }
        return true;
    }

    static bool hasWin11DwmAcrylic() {
        const auto& api = DwmApi::get();
        return api.setAttr != nullptr && api.extendFrame != nullptr &&
               api.openTheme != nullptr && api.drawThemeTextEx != nullptr;
    }

    static bool applyWin11Acrylic(HWND hwnd, bool isDark) {
        const auto& api = DwmApi::get();
        if (!api.setAttr || !api.extendFrame) return false;
        BOOL dark = isDark ? TRUE : FALSE;
        int corner = 2;   // DWMWCP_ROUND (8 DIP native rounded corners + subtle border + shadow)
        int backdrop = 3; // DWMSBT_TRANSIENTWINDOW (Win11 real-time Transient Acrylic)
        MARGINS margins{-1, -1, -1, -1};
        api.setAttr(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        api.setAttr(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &corner, sizeof(corner));
        if (FAILED(api.extendFrame(hwnd, &margins))) return false;
        if (FAILED(api.setAttr(hwnd, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop)))) return false;
        return true;
    }

    static void ensureWindowClass(HINSTANCE hInst) {
        static bool registered = false;
        if (registered) return;
        WNDCLASSW wc{};
        wc.lpfnWndProc = wndProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        RegisterClassW(&wc);
        registered = true;
    }

    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        LiquidGlassMenu* self = reinterpret_cast<LiquidGlassMenu*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<LiquidGlassMenu*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return DefWindowProcW(hwnd, msg, wp, lp);
        }
        if (!self) return DefWindowProcW(hwnd, msg, wp, lp);
        return self->handleMessage(hwnd, msg, wp, lp);
    }

    // Reliably transfer foreground focus even when triggered via 3rd-party tray hosts (e.g. MyDockFinder)
    // whose process holds Windows' foreground lock; attaches only for this call and immediately detaches.
    static void activateForeground(HWND hwnd) {
        if (!hwnd || !IsWindow(hwnd)) return;
        HWND fg = GetForegroundWindow();
        DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
        DWORD curTid = GetCurrentThreadId();
        bool attached = (fgTid != 0 && fgTid != curTid && AttachThreadInput(curTid, fgTid, TRUE) != FALSE);
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        BringWindowToTop(hwnd);
        SetForegroundWindow(hwnd);
        SetActiveWindow(hwnd);
        SetFocus(hwnd);
        if (attached) {
            AttachThreadInput(curTid, fgTid, FALSE);
        }
    }

    static bool isWindowTaskbarOrTray(HWND h) {
        if (!h) return false;
        HWND root = GetAncestor(h, GA_ROOT);
        if (!root) root = h;
        wchar_t cls[128]{};
        if (GetClassNameW(root, cls, static_cast<int>(std::size(cls))) <= 0) return false;
        return wcscmp(cls, L"Shell_TrayWnd") == 0 ||
               wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
               wcscmp(cls, L"NotifyIconOverflowWindow") == 0 ||
               wcscmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0;
    }

    LRESULT handleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        const bool isSub = (hwnd == subSurf_.hwnd);
        switch (msg) {
            case WM_ERASEBKGND:
                return 1;
            case WM_MOUSEACTIVATE:
                if (isSub) return MA_NOACTIVATE;
                return MA_ACTIVATE;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC hdc = BeginPaint(hwnd, &ps);
                Surface& sf = isSub ? subSurf_ : mainSurf_;
                if (useNativeAcrylic_ && sf.dc && sf.bits) {
                    BitBlt(hdc, 0, 0, sf.physW, sf.physH, sf.dc, 0, 0, SRCCOPY);
                }
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_ACTIVATE:
                if (LOWORD(wp) == WA_INACTIVE) {
                    HWND other = reinterpret_cast<HWND>(lp);
                    if (other != nullptr && (other == subSurf_.hwnd || other == mainSurf_.hwnd)) return 0;
                    if (!isSub && openedAtMs_ != 0 && (GetTickCount64() - openedAtMs_) < 220) {
                        // Debounce transient WA_INACTIVE fired right on popup by 3rd-party docks (e.g. MyDockFinder);
                        // schedule a single deferred foreground reclaim so later outside clicks still dismiss cleanly.
                        if (showVisible_ && !reclaimPosted_) {
                            reclaimPosted_ = true;
                            PostMessageW(hwnd, WM_APP_RECLAIM_FOCUS, 0, 0);
                        }
                        return 0;
                    }
                    POINT pt{};
                    GetCursorPos(&pt);
                    if (isWindowTaskbarOrTray(WindowFromPoint(pt)) || isOutsideWorkRect(pt)) {
                        dismissedByTrayMs_ = GetTickCount64();
                    }
                    close();
                }
                return 0;
            case WM_APP_RECLAIM_FOCUS:
                reclaimPosted_ = false;
                if (!isSub && showVisible_ && isOpen() && openedAtMs_ != 0 && (GetTickCount64() - openedAtMs_) < 300) {
                    if (GetForegroundWindow() != mainSurf_.hwnd) {
                        activateForeground(mainSurf_.hwnd);
                    }
                }
                return 0;
            case WM_CAPTURECHANGED:
                if (isSub) {
                    if (subDraggingSlider_) {
                        subDraggingSlider_ = false;
                        if (opacityDirty_ && onOpacity_) {
                            opacityDirty_ = false;
                            int curOp = getState_ ? getState_().opacityPct : 100;
                            onOpacity_(curOp, true);
                        }
                        if (followSpeedDirty_ && onFollowSpeed_) {
                            followSpeedDirty_ = false;
                            int curSpd = getState_ ? getState_().followSpeed : 100;
                            onFollowSpeed_(curSpd, true);
                        }
                    }
                    if (subPressed_ != -1) {
                        subPressed_ = -1;
                        if (isSubOpen()) renderSubAndPresent();
                    }
                } else {
                    if (mainPressed_ != -1) {
                        mainPressed_ = -1;
                        if (isOpen()) renderMainAndPresent();
                    }
                }
                return 0;
            case WM_KEYDOWN:
            case WM_SYSKEYDOWN:
                if (!isSub && recordingHotkey_) {
                    handleRecordingKeyDown(msg, wp, lp);
                    return 0;
                }
                if (msg == WM_KEYDOWN && wp == VK_ESCAPE) {
                    if (isSubOpen()) {
                        closeSubmenu();
                        openSubIdx_ = -1;
                        if (isOpen()) renderMainAndPresent();
                    } else {
                        close();
                    }
                    return 0;
                }
                break;
            case WM_KEYUP:
            case WM_SYSKEYUP:
                if (!isSub && recordingHotkey_) {
                    updateRecordingModPreview(false);
                    return 0;
                }
                break;
            case WM_CHAR:
            case WM_SYSCHAR:
                if (!isSub && recordingHotkey_) {
                    return 0; // suppress system bell on Alt+key while recording
                }
                break;
            case WM_MOUSEMOVE: {
                if (!isSub && recordingHotkey_) return 0;
                double dx = static_cast<short>(LOWORD(lp)) / dpi_;
                double dy = static_cast<short>(HIWORD(lp)) / dpi_;
                if (isSub) {
                    if (subDraggingSlider_ && subPressed_ >= 0 && subPressed_ < static_cast<int>(subItems_.size())) {
                        applySliderDrag(subItems_[subPressed_], dx, false);
                        renderSubAndPresent();
                        return 0;
                    }
                    int idx = hitTest(subItems_, dx, dy);
                    if (idx != subHover_) {
                        subHover_ = idx;
                        renderSubAndPresent();
                    }
                    if (!subTrackingLeave_) {
                        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                        TrackMouseEvent(&tme);
                        subTrackingLeave_ = true;
                    }
                } else {
                    int idx = hitTest(mainItems_, dx, dy);
                    if (idx != mainHover_) {
                        mainHover_ = idx;
                        if (idx >= 0 && mainItems_[idx].kind == RowKind::Submenu) {
                            int targetSub = mainItems_[idx].subIdx;
                            if (targetSub != openSubIdx_) {
                                openSubmenu(targetSub, idx);
                            }
                        } else if (idx >= 0 && openSubIdx_ != -1) {
                            closeSubmenu();
                            openSubIdx_ = -1;
                        }
                        if (isOpen()) renderMainAndPresent();
                    }
                    if (!mainTrackingLeave_) {
                        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                        TrackMouseEvent(&tme);
                        mainTrackingLeave_ = true;
                    }
                }
                return 0;
            }
            case WM_MOUSELEAVE:
                if (isSub) {
                    subTrackingLeave_ = false;
                    if (!subDraggingSlider_ && (subHover_ != -1 || subPressed_ != -1)) {
                        subHover_ = -1;
                        subPressed_ = -1;
                        if (isSubOpen()) renderSubAndPresent();
                    }
                } else {
                    mainTrackingLeave_ = false;
                    // Keep the parent submenu row highlighted while pointer moves into the open child submenu
                    int keepRow = (openSubIdx_ != -1) ? findMainRowForSub(openSubIdx_) : -1;
                    if (mainHover_ != keepRow || mainPressed_ != -1) {
                        mainHover_ = keepRow;
                        mainPressed_ = -1;
                        if (isOpen()) renderMainAndPresent();
                    }
                }
                return 0;
            case WM_LBUTTONDOWN: {
                double dx = static_cast<short>(LOWORD(lp)) / dpi_;
                double dy = static_cast<short>(HIWORD(lp)) / dpi_;
                if (!isSub && recordingHotkey_) {
                    if (dx < padDip_ || dx > padDip_ + mainCardW_ ||
                        dy < padDip_ || dy > padDip_ + mainCardH_) {
                        close();
                    }
                    return 0;
                }
                if (isSub) {
                    int idx = hitTest(subItems_, dx, dy);
                    if (idx >= 0) {
                        subPressed_ = idx;
                        SetCapture(hwnd);
                        if (subItems_[idx].kind == RowKind::Slider) {
                            subDraggingSlider_ = true;
                            applySliderDrag(subItems_[idx], dx, false);
                        }
                        renderSubAndPresent();
                    }
                } else {
                    int idx = hitTest(mainItems_, dx, dy);
                    if (idx >= 0) {
                        if (mainItems_[idx].kind == RowKind::Submenu) {
                            int targetSub = mainItems_[idx].subIdx;
                            if (targetSub != openSubIdx_) {
                                openSubmenu(targetSub, idx);
                                renderMainAndPresent();
                            }
                        } else {
                            mainPressed_ = idx;
                            SetCapture(hwnd);
                            renderMainAndPresent();
                        }
                    } else if (dx < padDip_ || dx > padDip_ + mainCardW_ ||
                               dy < padDip_ || dy > padDip_ + mainCardH_) {
                        close();
                    }
                }
                return 0;
            }
            case WM_LBUTTONUP: {
                if (!isSub && recordingHotkey_) return 0;
                double dx = static_cast<short>(LOWORD(lp)) / dpi_;
                double dy = static_cast<short>(HIWORD(lp)) / dpi_;
                if (isSub) {
                    if (subDraggingSlider_) {
                        int sliderIdx = subPressed_;
                        subDraggingSlider_ = false;
                        subPressed_ = -1;
                        if (GetCapture() == hwnd) ReleaseCapture();
                        if (sliderIdx >= 0 && sliderIdx < static_cast<int>(subItems_.size())) {
                            applySliderDrag(subItems_[sliderIdx], dx, true);
                        }
                        if (isSubOpen()) renderSubAndPresent();
                        return 0;
                    }
                    int wasPressed = subPressed_;
                    subPressed_ = -1;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    int idx = hitTest(subItems_, dx, dy);
                    if (idx >= 0 && idx == wasPressed) {
                        UINT cmd = subItems_[idx].cmdId;
                        bool shouldClose = subItems_[idx].closeAfter;
                        auto cb = onAction_;
                        if (shouldClose) {
                            close();
                            if (cb) cb(cmd, true);
                        } else {
                            if (cb) cb(cmd, false);
                            if (isSubOpen()) renderSubAndPresent();
                            if (isOpen()) renderMainAndPresent();
                        }
                    } else if (isSubOpen()) {
                        renderSubAndPresent();
                    }
                } else {
                    int wasPressed = mainPressed_;
                    mainPressed_ = -1;
                    if (GetCapture() == hwnd) ReleaseCapture();
                    int idx = hitTest(mainItems_, dx, dy);
                    if (idx >= 0 && idx == wasPressed) {
                        UINT cmd = mainItems_[idx].cmdId;
                        bool shouldClose = mainItems_[idx].closeAfter;
                        auto cb = onAction_;
                        if (shouldClose) {
                            close();
                            if (cb) cb(cmd, true);
                        } else {
                            if (cb) cb(cmd, false);
                            if (isOpen()) renderMainAndPresent();
                        }
                    } else if (isOpen()) {
                        renderMainAndPresent();
                    }
                }
                return 0;
            }
            case WM_RBUTTONUP:
                close();
                return 0;
            case WM_NCDESTROY:
                if (hwnd == subSurf_.hwnd) subSurf_.hwnd = nullptr;
                else if (hwnd == mainSurf_.hwnd) mainSurf_.hwnd = nullptr;
                SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
                return 0;
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    int findMainRowForSub(int subIdx) const {
        for (int i = 0; i < static_cast<int>(mainItems_.size()); ++i) {
            if (mainItems_[i].kind == RowKind::Submenu && mainItems_[i].subIdx == subIdx) return i;
        }
        return -1;
    }

    static int hitTest(const std::vector<MenuRow>& rows, double dipX, double dipY) {
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const auto& it = rows[i];
            if (it.kind == RowKind::Header) continue;
            if (dipX >= it.x && dipX <= it.x + it.w && dipY >= it.y && dipY <= it.y + it.h) {
                return i;
            }
        }
        return -1;
    }

    POINT computeCardOrigin(POINT anchorPt, int cardPhysW, int cardPhysH) const {
        int margin = static_cast<int>(std::lround(8.0 * dpi_));
        int gap = static_cast<int>(std::lround(8.0 * dpi_));
        int cardLeft = anchorPt.x - cardPhysW / 2;
        cardLeft = std::clamp(cardLeft, static_cast<int>(workRect_.left) + margin,
                              std::max(static_cast<int>(workRect_.left) + margin,
                                       static_cast<int>(workRect_.right) - cardPhysW - margin));

        // Open BELOW cursor when triggered from a top-anchored bar (e.g. MyDockFinder top bar or top taskbar),
        // and ABOVE cursor when triggered from a bottom-anchored taskbar (standard Windows 11/10).
        int workMidY = (static_cast<int>(workRect_.top) + static_cast<int>(workRect_.bottom)) / 2;
        int cardTop = 0;
        if (anchorPt.y < workMidY) {
            cardTop = std::max(static_cast<int>(workRect_.top) + margin, static_cast<int>(anchorPt.y) + gap);
        } else {
            cardTop = static_cast<int>(anchorPt.y) - cardPhysH - gap;
            if (cardTop < workRect_.top + margin) {
                cardTop = std::max(static_cast<int>(workRect_.top) + margin, static_cast<int>(anchorPt.y) + gap);
            }
        }
        if (cardTop + cardPhysH > workRect_.bottom - margin) {
            cardTop = std::max(static_cast<int>(workRect_.top) + margin,
                               static_cast<int>(workRect_.bottom) - cardPhysH - margin);
        }
        return {cardLeft, cardTop};
    }

    void updateRecordingModPreview(bool altFromLparam) {
        std::wstring prev;
        if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) prev += L"Ctrl+";
        if ((GetKeyState(VK_MENU) & 0x8000) != 0 || altFromLparam) prev += L"Alt+";
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) prev += L"Shift+";
        if (!prev.empty()) prev += L"\u2026";
        if (prev != recordingModPreview_) {
            recordingModPreview_ = std::move(prev);
            if (isOpen()) renderRecordingAndPresent();
        }
    }

    void handleRecordingKeyDown(UINT msg, WPARAM wp, LPARAM lp) {
        if (!recordingHotkey_) return;
        uint16_t vk = static_cast<uint16_t>(wp & 0xFFFFu);
        uint32_t lpFlags = static_cast<uint32_t>(lp);
        // When Windows Chinese IME is active, WM_KEYDOWN may deliver VK_PROCESSKEY (0xE5);
        // recover the underlying virtual key directly from the hardware scan code in lParam bits 16..23.
        if (vk == VK_PROCESSKEY) {
            UINT sc = (lpFlags >> 16) & 0xFFu;
            UINT mapped = MapVirtualKeyW(sc, MAPVK_VSC_TO_VK);
            if (mapped != 0 && mapped <= 0xFEu) {
                vk = static_cast<uint16_t>(mapped);
            }
        }
        bool altDown = ((GetKeyState(VK_MENU) & 0x8000) != 0) ||
                       (msg == WM_SYSKEYDOWN && ((lpFlags & (1u << 29)) != 0));
        if (vk == VK_ESCAPE) {
            close();
            return;
        }
        if (isModifierKey(vk)) {
            updateRecordingModPreview(altDown || vk == VK_MENU);
            return;
        }
        if ((lpFlags & 0x40000000u) != 0) return; // ignore auto-repeat

        bool winDown = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);
        if (winDown) {
            recordingError_ = recordingEnglish_
                ? L"Win key shortcuts are reserved by Windows; use Ctrl / Alt / Shift."
                : L"Win 组合键由系统保留，请改用 Ctrl / Alt / Shift";
            renderRecordingAndPresent();
            return;
        }

        uint32_t mods = 0;
        if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) mods |= kHotkeyModCtrl;
        if (altDown) mods |= kHotkeyModAlt;
        if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) mods |= kHotkeyModShift;

        HotkeySpec hk{mods, vk};
        if (!isValidHotkey(hk, false)) {
            recordingError_ = recordingEnglish_
                ? L"Use Ctrl / Alt / Shift + key, or a function key (e.g. F1\u2013F12)."
                : L"需搭配 Ctrl / Alt / Shift + 普通键，或单按功能键（如 F1\u2013F12）";
            renderRecordingAndPresent();
            return;
        }

        if (onHotkeyAccept_) {
            std::wstring err = onHotkeyAccept_(hk);
            if (err.empty()) {
                recordingAccepted_ = true;
                close();
            } else {
                recordingError_ = std::move(err);
                renderRecordingAndPresent();
            }
        }
    }

    void buildMainLayout(const State& st) {
        mainItems_.clear();
        mainDividers_.clear();

        mainCardW_ = st.isEnglish ? 204.0 : 184.0;
        if (st.pauseHotkeyEnabled && st.pauseHotkeyActive && !st.pauseHotkey.empty()) {
            double pauseLblW = st.isEnglish ? 82.0 : 62.0;
            double hintW = std::min(170.0, static_cast<double>(st.pauseHotkey.size()) * 7.2 + 10.0);
            double needW = 34.0 + pauseLblW + 14.0 + hintW + 12.0 + PAD_H * 2.0;
            mainCardW_ = std::max(mainCardW_, std::min(needW, 310.0));
        }
        const double ox = padDip_;
        const double oy = padDip_;
        const double itemX = ox + PAD_H;
        const double itemW = mainCardW_ - PAD_H * 2.0;
        double y = oy + PAD_V;

        auto addRow = [&](RowKind kind, IconId icon, UINT cmdId, int val, int subIdx, bool closeAfter,
                          const wchar_t* zh, const wchar_t* en) {
            mainItems_.push_back({itemX, y, itemW, ROW_H, kind, icon, cmdId, val, subIdx, closeAfter, zh, en});
            y += ROW_H;
        };
        auto addDiv = [&]() {
            mainDividers_.push_back(y + 4.0);
            y += 9.0;
        };

        // Compact 8-row TranslucentTB-style main menu:
        // Group 1: High-frequency appearance controls
        addRow(RowKind::Submenu, IconId::Cat,      0, 0, 0, false, L"猫咪花色",   L"Cat Coat");
        addRow(RowKind::Submenu, IconId::Size,     0, 0, 1, false, L"猫咪尺寸",   L"Cat Size");
        addRow(RowKind::Submenu, IconId::Opacity,  0, 0, 6, false, L"全局透明度", L"Opacity");
        addRow(RowKind::Submenu, IconId::Cursor,   0, 0, 2, false, L"指针样式",   L"Cursor Style");

        addDiv();

        // Group 2: Two clean grouped 2-level submenus (zero awkward 3-level aiming!)
        addRow(RowKind::Submenu, IconId::Interact, 0, 0, 3, false, L"互动与跟随", L"Behavior & Follow");
        addRow(RowKind::Submenu, IconId::Settings, 0, 0, 4, false, L"设置",       L"Settings");

        addDiv();

        // Group 3: Pause + Pause Shortcut + Exit
        addRow(RowKind::Action,  IconId::Pause,    ids_.togglePause, 0, -1, true,  L"暂停猫猫",   L"Pause Cat");
        addRow(RowKind::Submenu, IconId::Keyboard, 0,                0,  8, false, L"暂停快捷键", L"Pause Shortcut");
        addRow(RowKind::Action,  IconId::Exit,     ids_.exitApp,     1, -1, true,  L"退出",       L"Exit");

        y += PAD_V;
        mainCardH_ = y - oy;
    }

    void buildSubLayout(int subIdx, const State& st) {
        const bool isEnglish = st.isEnglish;
        subItems_.clear();
        subDividers_.clear();

        const double ox = padDip_;
        const double oy = padDip_;
        double y = oy + PAD_V;
        auto finishSub = [&](double wDip) {
            subCardW_ = wDip;
            y += PAD_V;
            subCardH_ = y - oy;
        };

        if (subIdx == 3) {
            // Grouped submenu: Behavior & Follow (continuous Follow Speed slider + Classic + Drag Yarn Ball)
            double wDip = isEnglish ? 216.0 : 208.0;
            double itemX = ox + PAD_H;
            double itemW = wDip - PAD_H * 2.0;
            auto addHdr = [&](const wchar_t* zh, const wchar_t* en) {
                subItems_.push_back({itemX, y, itemW, HDR_H, RowKind::Header, IconId::None, 0, 0, -1, false, zh, en});
                y += HDR_H;
            };
            auto addRadio = [&](UINT cmd, int val, int grp, const wchar_t* zh, const wchar_t* en) {
                subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Radio, IconId::None, cmd, val, grp, true, zh, en});
                y += ROW_H;
            };
            auto addDiv = [&]() {
                subDividers_.push_back(y + 4.0);
                y += 9.0;
            };

            addHdr(L"跟随指针速度", L"Follow Speed");
            subItems_.push_back({itemX, y, itemW, 34.0, RowKind::Slider, IconId::None, 0, 0, 7, false, L"", L""});
            y += 34.0;
            addRadio(ids_.followReset,   100, 7, L"恢复默认 (1.0×)",     L"Reset to 1.0×");
            addRadio(ids_.followClassic,   2, 7, L"经典跟手",            L"Classic");
            addDiv();
            addHdr(L"拖动毛线球", L"Drag Yarn Ball");
            addRadio(ids_.yarnHideFile, 1, 3, L"拖动文件时隐藏", L"Hide on File Drag");
            addRadio(ids_.yarnAlways,   0, 3, L"始终显示",       L"Always Show");
            addRadio(ids_.yarnOff,      2, 3, L"仅伸爪推动",     L"Off (Push Pose Only)");
            finishSub(wDip);
            return;
        }

        if (subIdx == 8) {
            // Compact submenu right beside Pause/Resume: Global Pause Shortcut toggle / customize / reset
            double hkChars = static_cast<double>(st.pauseHotkey.empty() ? 5 : st.pauseHotkey.size());
            bool taken = st.pauseHotkeyEnabled && !st.pauseHotkeyActive;
            double needHkW = (isEnglish ? 136.0 : 112.0) + hkChars * 7.2 +
                             (taken ? (isEnglish ? 48.0 : 64.0) : 0.0) + 46.0;
            double wDip = std::clamp(std::max(isEnglish ? 204.0 : 186.0, needHkW), 186.0, 326.0);
            double itemX = ox + PAD_H;
            double itemW = wDip - PAD_H * 2.0;
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Toggle, IconId::None, ids_.hotkeyToggle, 7, -1, true, L"", L""});
            y += ROW_H;
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Action, IconId::None, ids_.hotkeyEdit,   4, -1, true, L"自定义快捷键…", L"Customize Shortcut…"});
            y += ROW_H;
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Action, IconId::None, ids_.hotkeyReset,  5, -1, true, L"", L""});
            y += ROW_H;
            finishSub(wDip);
            return;
        }

        if (subIdx == 4) {
            // Grouped submenu: Settings (Frame Rate Cap + 6 toggles + Language + Check for Updates)
            double wDip = isEnglish ? 236.0 : 210.0;
            double itemX = ox + PAD_H;
            double itemW = wDip - PAD_H * 2.0;
            auto addHdr = [&](const wchar_t* zh, const wchar_t* en) {
                subItems_.push_back({itemX, y, itemW, HDR_H, RowKind::Header, IconId::None, 0, 0, -1, false, zh, en});
                y += HDR_H;
            };
            auto addRadio = [&](UINT cmd, int val, int grp, const wchar_t* zh, const wchar_t* en) {
                subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Radio, IconId::None, cmd, val, grp, true, zh, en});
                y += ROW_H;
            };
            auto addToggle = [&](UINT cmd, int val, const wchar_t* zh, const wchar_t* en) {
                subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Toggle, IconId::None, cmd, val, -1, true, zh, en});
                y += ROW_H;
            };
            auto addDiv = [&]() {
                subDividers_.push_back(y + 4.0);
                y += 9.0;
            };

            addHdr(L"刷新率上限", L"Frame Rate Cap");
            addRadio(ids_.fpsAuto,  0, 4, L"自动高刷", L"Auto (Adaptive)");
            addRadio(ids_.fps60,   60, 4, L"60 FPS",  L"60 FPS");
            addRadio(ids_.fps30,   30, 4, L"30 FPS",  L"30 FPS");
            addDiv();
            addToggle(ids_.autoFs,      0, L"全屏/游戏自动静默",     L"Auto-Pause in Fullscreen");
            addToggle(ids_.funAnims,    1, L"趣味互动彩蛋",          L"Playful Animations");
            addToggle(ids_.pawPads,     6, L"小粉肉垫",              L"Pink Paw Pads");
            addToggle(ids_.pawprints,   5, L"走路脚印",              L"Walking Pawprints");
            addToggle(ids_.textFade,    2, L"选字/输入时自动半透明", L"Auto-Fade on Text Select");
            addToggle(ids_.hideCapture, 3, L"截图/录屏时隐藏",       L"Hide from Screen Capture");
            addToggle(ids_.autoStart,   4, L"开机自启动",            L"Launch at Startup");
            addDiv();
            addHdr(L"语言 / Language", L"Language / 语言");
            addRadio(ids_.langAuto, 0, 5, L"跟随系统", L"Auto (System)");
            addRadio(ids_.langZh,   1, 5, L"简体中文", L"简体中文");
            addRadio(ids_.langEn,   2, 5, L"English",  L"English");
            addDiv();
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Action, IconId::None, ids_.checkUpdates, 2, -1, true, L"", L""});
            y += ROW_H;
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Action, IconId::None, ids_.openRepo, 3, -1, true, L"项目主页 (GitHub)", L"GitHub Repository"});
            y += ROW_H;
            finishSub(wDip);
            return;
        }

        if (subIdx == 6) {
            // Global Opacity (20%..100% live Fluent slider + Reset to 100%)
            double wDip = 208.0;
            double itemX = ox + PAD_H;
            double itemW = wDip - PAD_H * 2.0;
            subItems_.push_back({itemX, y, itemW, 34.0, RowKind::Slider, IconId::None, 0, 0, 6, false, L"", L""});
            y += 34.0;
            subDividers_.push_back(y + 4.0);
            y += 9.0;
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Radio, IconId::None, ids_.opacityReset, 100, 6, true, L"恢复默认 (100%)", L"Reset to 100%"});
            y += ROW_H;
            finishSub(wDip);
            return;
        }

        struct SubOpt { UINT cmdId; int val; const wchar_t* zh; const wchar_t* en; };
        std::vector<SubOpt> opts;
        double wDip = 148.0;

        switch (subIdx) {
            case 0: // Cat Coat
                wDip = isEnglish ? 136.0 : 126.0;
                opts = {
                    {ids_.coatBlack,    0, L"黑猫",   L"Black"},
                    {ids_.coatOrange,   1, L"橘猫",   L"Orange"},
                    {ids_.coatCalico,   2, L"三花猫", L"Calico"},
                    {ids_.coatJianzhou, 3, L"简州猫", L"Jianzhou"},
                };
                break;
            case 1: // Cat Size
                wDip = isEnglish ? 124.0 : 104.0;
                opts = {
                    {ids_.sizeSmall,   55, L"小", L"Small"},
                    {ids_.sizeMedium,  78, L"中", L"Medium"},
                    {ids_.sizeLarge,  116, L"大", L"Large"},
                };
                break;
            case 2: // Cursor Style
                wDip = isEnglish ? 204.0 : 164.0;
                opts = {
                    {ids_.curCatnip,   0, L"绿色逗猫棒",   L"Catnip Wand"},
                    {ids_.curLaserDot, 3, L"小红点激光笔", L"Red Laser Dot"},
                    {ids_.curDot,      4, L"黑色圆点",     L"Black Dot"},
                    {ids_.curNative,   1, L"保留系统指针", L"Native Windows Cursor"},
                };
                break;
            default:
                break;
        }

        double itemX = ox + PAD_H;
        double itemW = wDip - PAD_H * 2.0;
        for (const auto& o : opts) {
            subItems_.push_back({itemX, y, itemW, ROW_H, RowKind::Radio, IconId::None, o.cmdId, o.val, subIdx, true, o.zh, o.en});
            y += ROW_H;
        }
        finishSub(wDip);
    }

    void closeSubmenu() {
        subDraggingSlider_ = false;
        destroySurface(subSurf_);
        subItems_.clear();
        subDividers_.clear();
        subHover_ = -1;
        subPressed_ = -1;
        subTrackingLeave_ = false;
    }

    static double sliderFracFromX(const MenuRow& it, double dipX) {
        double tx0 = it.x + 12.0;
        double tx1 = it.x + it.w - 50.0;
        return std::clamp((dipX - tx0) / std::max(1.0, tx1 - tx0), 0.0, 1.0);
    }

    static int opacityFromSliderX(const MenuRow& it, double dipX) {
        return std::clamp(static_cast<int>(std::lround(20.0 + sliderFracFromX(it, dipX) * 80.0)), 20, 100);
    }

    static int followSpeedFromSliderX(const MenuRow& it, double dipX) {
        // 50%..300% (0.5x..3.0x) snapped cleanly in 10% (0.1x) increments
        int raw = static_cast<int>(std::lround((50.0 + sliderFracFromX(it, dipX) * 250.0) / 10.0)) * 10;
        return std::clamp(raw, 50, 300);
    }

    void applySliderDrag(const MenuRow& it, double dipX, bool saveNow) {
        if (it.subIdx == 7) {
            int spd = followSpeedFromSliderX(it, dipX);
            followSpeedDirty_ = !saveNow;
            if (onFollowSpeed_) onFollowSpeed_(spd, saveNow);
        } else {
            int pct = opacityFromSliderX(it, dipX);
            opacityDirty_ = !saveNow;
            if (onOpacity_) onOpacity_(pct, saveNow);
        }
    }

    void openSubmenu(int subIdx, int parentRowIdx) {
        closeSubmenu();
        if (!isOpen() || parentRowIdx < 0 || parentRowIdx >= static_cast<int>(mainItems_.size())) return;

        State st = getState_ ? getState_() : State{};
        openSubIdx_ = subIdx;
        buildSubLayout(subIdx, st);

        int physW = std::max(64, static_cast<int>(std::lround((subCardW_ + padDip_ * 2.0) * dpi_)));
        int physH = std::max(64, static_cast<int>(std::lround((subCardH_ + padDip_ * 2.0) * dpi_)));
        int cardPhysW = static_cast<int>(std::lround(subCardW_ * dpi_));
        int cardPhysH = static_cast<int>(std::lround(subCardH_ * dpi_));
        int padPhys   = static_cast<int>(std::lround(padDip_ * dpi_));
        int mainCardLeft = mainSurf_.winX + padPhys;
        int mainCardRight = mainCardLeft + static_cast<int>(std::lround(mainCardW_ * dpi_));
        int gapPx = static_cast<int>(std::lround(2.0 * dpi_));
        int margin = static_cast<int>(std::lround(8.0 * dpi_));

        // Prefer opening to the LEFT when near right screen edge (exact TranslucentTB bottom-right behavior!)
        int subCardLeft = mainCardLeft - cardPhysW - gapPx;
        if (subCardLeft < workRect_.left + margin) {
            int rightCandidate = mainCardRight + gapPx;
            if (rightCandidate + cardPhysW <= workRect_.right - margin) {
                subCardLeft = rightCandidate;
            } else {
                subCardLeft = static_cast<int>(workRect_.left) + margin;
            }
        }

        // Align first submenu row with hovered parent row
        const auto& prow = mainItems_[parentRowIdx];
        int rowTopScreen = mainSurf_.winY + static_cast<int>(std::lround(prow.y * dpi_));
        int subCardTop = rowTopScreen - static_cast<int>(std::lround(PAD_V * dpi_));
        subCardTop = std::clamp(subCardTop, static_cast<int>(workRect_.top) + margin,
                                std::max(static_cast<int>(workRect_.top) + margin,
                                         static_cast<int>(workRect_.bottom) - cardPhysH - margin));

        subSurf_.winX = subCardLeft - padPhys;
        subSurf_.winY = subCardTop - padPhys;
        subSurf_.physW = physW;
        subSurf_.physH = physH;
        subSurf_.isSub = true;

        DWORD ex = (useNativeAcrylic_ ? 0u : WS_EX_LAYERED) | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        subSurf_.hwnd = CreateWindowExW(
            ex, kClassName, L"CatCursorSubMenu",
            WS_POPUP,
            subSurf_.winX, subSurf_.winY, physW, physH,
            mainSurf_.hwnd, nullptr, hInst_, this);
        if (!subSurf_.hwnd) {
            openSubIdx_ = -1;
            return;
        }
        if (useNativeAcrylic_) {
            applyWin11Acrylic(subSurf_.hwnd, darkTheme_);
        }
        if (excludeCapture_) {
            SetWindowDisplayAffinity(subSurf_.hwnd, 0x00000011u);
        }
        if (!createSurfaceBuffers(subSurf_, physW, physH)) {
            closeSubmenu();
            openSubIdx_ = -1;
            return;
        }

        renderSubAndPresent();
        if (showVisible_) {
            ShowWindow(subSurf_.hwnd, SW_SHOWNOACTIVATE);
            if (useNativeAcrylic_) {
                InvalidateRect(subSurf_.hwnd, nullptr, FALSE);
                UpdateWindow(subSurf_.hwnd);
            }
        }
    }

    bool createSharedResources(HWND themeHwnd) {
        releaseSharedResources();
        HDC scr = GetDC(nullptr);
        textDC_ = CreateCompatibleDC(scr);
        ReleaseDC(nullptr, scr);
        if (!textDC_) return false;

        const auto& api = DwmApi::get();
        if (api.openTheme) {
            hTheme_ = api.openTheme(themeHwnd, L"Window");
            if (!hTheme_ && themeHwnd) hTheme_ = api.openTheme(nullptr, L"Window");
        }
        fontMenu_ = CreateFontW(
            -static_cast<int>(std::lround(12.2 * dpi_)), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        fontTitle_ = CreateFontW(
            -static_cast<int>(std::lround(13.6 * dpi_)), 0, 0, 0, FW_SEMIBOLD,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        fontHeader_ = CreateFontW(
            -static_cast<int>(std::lround(10.5 * dpi_)), 0, 0, 0, FW_NORMAL,
            FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
        return fontMenu_ != nullptr && fontTitle_ != nullptr && fontHeader_ != nullptr;
    }

    void releaseSharedResources() {
        const auto& api = DwmApi::get();
        if (hTheme_ && api.closeTheme) {
            api.closeTheme(hTheme_);
            hTheme_ = nullptr;
        }
        if (fontMenu_) { DeleteObject(fontMenu_); fontMenu_ = nullptr; }
        if (fontTitle_) { DeleteObject(fontTitle_); fontTitle_ = nullptr; }
        if (fontHeader_) { DeleteObject(fontHeader_); fontHeader_ = nullptr; }
        if (textDC_) {
            if (oldTextBmp_) SelectObject(textDC_, oldTextBmp_);
            DeleteDC(textDC_);
            textDC_ = nullptr;
            oldTextBmp_ = nullptr;
        }
        if (textDib_) { DeleteObject(textDib_); textDib_ = nullptr; }
        textBits_ = nullptr;
        textW_ = textH_ = 0;
    }

    bool ensureTextScratch(int w, int h) {
        if (textDib_ && textW_ >= w && textH_ >= h) return true;
        if (textDC_ && oldTextBmp_) { SelectObject(textDC_, oldTextBmp_); oldTextBmp_ = nullptr; }
        if (textDib_) { DeleteObject(textDib_); textDib_ = nullptr; }
        textBits_ = nullptr;
        textW_ = std::max(w, textW_);
        textH_ = std::max(h, textH_);
        HDC scr = GetDC(nullptr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = textW_;
        bi.bmiHeader.biHeight = -textH_;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* ptr = nullptr;
        textDib_ = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &ptr, nullptr, 0);
        ReleaseDC(nullptr, scr);
        if (!textDib_ || !ptr) return false;
        oldTextBmp_ = SelectObject(textDC_, textDib_);
        textBits_ = static_cast<uint32_t*>(ptr);
        return true;
    }

    bool createSurfaceBuffers(Surface& sf, int w, int h) {
        releaseSurfaceBuffers(sf);
        HDC scr = GetDC(nullptr);
        sf.dc = CreateCompatibleDC(scr);
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = w;
        bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        void* ptr = nullptr;
        sf.dib = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &ptr, nullptr, 0);
        ReleaseDC(nullptr, scr);
        if (!sf.dc || !sf.dib || !ptr) {
            releaseSurfaceBuffers(sf);
            return false;
        }
        sf.oldBmp = SelectObject(sf.dc, sf.dib);
        sf.bits = static_cast<uint32_t*>(ptr);
        sf.physW = w;
        sf.physH = h;
        sf.canvas.resize(w, h, sf.bits);
        return ensureTextScratch(w, h);
    }

    void releaseSurfaceBuffers(Surface& sf) {
        if (sf.dc) {
            if (sf.oldBmp) SelectObject(sf.dc, sf.oldBmp);
            DeleteDC(sf.dc);
            sf.dc = nullptr;
            sf.oldBmp = nullptr;
        }
        if (sf.dib) { DeleteObject(sf.dib); sf.dib = nullptr; }
        sf.bits = nullptr;
        sf.canvas.resize(0, 0, nullptr);
    }

    void destroySurface(Surface& sf) {
        if (sf.hwnd) {
            HWND h = sf.hwnd;
            sf.hwnd = nullptr;
            DestroyWindow(h);
        }
        releaseSurfaceBuffers(sf);
    }

    static void traceRoundRect(Canvas2D& c, double x, double y, double w, double h, double r) {
        r = std::min(r, std::min(w, h) * 0.5);
        c.beginPath();
        c.moveTo(x + r, y);
        c.lineTo(x + w - r, y);
        c.arc(x + w - r, y + r, r, -PI * 0.5, 0.0);
        c.lineTo(x + w, y + h - r);
        c.arc(x + w - r, y + h - r, r, 0.0, PI * 0.5);
        c.lineTo(x + r, y + h);
        c.arc(x + r, y + h - r, r, PI * 0.5, PI);
        c.lineTo(x, y + r);
        c.arc(x + r, y + r, r, PI, PI * 1.5);
        c.closePath();
    }

    void drawTextAA(Surface& sf, const wchar_t* text, double dipX, double dipY, double dipW, double dipH,
                    RGBA col, UINT alignFlags, HFONT customFont = nullptr) {
        HFONT useFont = customFont ? customFont : fontMenu_;
        if (!text || !text[0] || !textDC_ || !textBits_ || !sf.bits || !useFont) return;
        if (!ensureTextScratch(sf.physW, sf.physH)) return;

        int rx0 = std::clamp(static_cast<int>(std::floor(dipX * dpi_)) - 2, 0, sf.physW);
        int ry0 = std::clamp(static_cast<int>(std::floor(dipY * dpi_)) - 2, 0, sf.physH);
        int rx1 = std::clamp(static_cast<int>(std::ceil((dipX + dipW) * dpi_)) + 2, 0, sf.physW);
        int ry1 = std::clamp(static_cast<int>(std::ceil((dipY + dipH) * dpi_)) + 2, 0, sf.physH);
        if (rx1 <= rx0 || ry1 <= ry0) return;

        for (int y = ry0; y < ry1; ++y) {
            std::memset(textBits_ + static_cast<size_t>(y) * textW_ + rx0, 0, static_cast<size_t>(rx1 - rx0) * 4);
        }

        RECT rc{
            static_cast<LONG>(std::lround(dipX * dpi_)),
            static_cast<LONG>(std::lround(dipY * dpi_)),
            static_cast<LONG>(std::lround((dipX + dipW) * dpi_)),
            static_cast<LONG>(std::lround((dipY + dipH) * dpi_))
        };

        const auto& api = DwmApi::get();
        HGDIOBJ oldF = SelectObject(textDC_, useFont);
        bool usedTheme = false;
        if (hTheme_ && api.drawThemeTextEx) {
            DTTOPTS opt{};
            opt.dwSize = sizeof(opt);
            opt.dwFlags = DTT_COMPOSITED | DTT_TEXTCOLOR;
            opt.crText = RGB(col.r, col.g, col.b);
            usedTheme = SUCCEEDED(api.drawThemeTextEx(
                hTheme_, textDC_, 0, 0, text, -1,
                DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | alignFlags, &rc, &opt));
        }
        if (!usedTheme) {
            SetBkMode(textDC_, TRANSPARENT);
            SetTextColor(textDC_, RGB(255, 255, 255));
            DrawTextW(textDC_, text, -1, &rc, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | alignFlags);
        }
        SelectObject(textDC_, oldF);
        GdiFlush();

        const uint32_t mulA = col.a;
        for (int y = ry0; y < ry1; ++y) {
            uint32_t* dstRow = sf.bits + static_cast<size_t>(y) * sf.physW;
            const uint32_t* srcRow = textBits_ + static_cast<size_t>(y) * textW_;
            for (int x = rx0; x < rx1; ++x) {
                uint32_t sp = srcRow[x];
                uint32_t sa = usedTheme ? ((sp >> 24) & 0xFFu) : ((sp >> 8) & 0xFFu);
                if (sa == 0) continue;
                uint32_t effA = (sa * mulA + 127u) / 255u;
                if (effA == 0) continue;

                uint32_t sr, sg, sb;
                if (usedTheme) {
                    sr = (((sp >> 16) & 0xFFu) * mulA + 127u) / 255u;
                    sg = (((sp >> 8)  & 0xFFu) * mulA + 127u) / 255u;
                    sb = ((sp         & 0xFFu) * mulA + 127u) / 255u;
                } else {
                    sr = (col.r * effA + 127u) / 255u;
                    sg = (col.g * effA + 127u) / 255u;
                    sb = (col.b * effA + 127u) / 255u;
                }
                uint32_t dst = dstRow[x];
                uint32_t inv = 255u - effA;
                uint32_t oa  = std::min(255u, effA + (((dst >> 24) & 0xFFu) * inv + 127u) / 255u);
                uint32_t or_ = std::min(255u, sr   + (((dst >> 16) & 0xFFu) * inv + 127u) / 255u);
                uint32_t og  = std::min(255u, sg   + (((dst >> 8)  & 0xFFu) * inv + 127u) / 255u);
                uint32_t ob  = std::min(255u, sb   + ((dst         & 0xFFu) * inv + 127u) / 255u);
                dstRow[x] = (oa << 24) | (or_ << 16) | (og << 8) | ob;
            }
        }
    }

    bool isRowActive(const MenuRow& it, const State& st) const {
        if (it.kind == RowKind::Toggle) {
            switch (it.val) {
                case 0: return st.autoPauseFs;
                case 1: return st.funAnims;
                case 2: return st.textFade;
                case 3: return st.hideCapture;
                case 4: return st.autoStart;
                case 5: return st.showPawprints;
                case 6: return st.showPawPads;
                case 7: return st.pauseHotkeyEnabled;
            }
        } else if (it.kind == RowKind::Radio) {
            switch (it.subIdx) {
                case 0: return st.coat == it.val;
                case 1: return st.sizeVal == it.val;
                case 2: return st.cursorStyle == it.val;
                case 3: return st.yarnMode == it.val;
                case 4: return st.fpsCap == it.val;
                case 5: return st.langMode == it.val;
                case 6: return st.opacityPct == it.val;
                case 7: return st.followSpeed == it.val;
            }
        }
        return false;
    }

    // Crisp 1.2px monochrome Windows 11 Segoe Fluent Icons style vector glyphs (matching TranslucentTB!)
    static void drawFluentIcon(Canvas2D& c, IconId id, double cx, double cy, RGBA col, bool userPaused) {
        c.setStrokeStyle(col);
        c.setFillStyle(col);
        c.setLineWidth(1.22);
        switch (id) {
            case IconId::Cat: {
                // Minimalist cat-head contour with pointy ears + two tiny dot eyes
                c.beginPath();
                c.moveTo(cx - 5.2, cy + 0.4);
                c.lineTo(cx - 4.8, cy - 5.2);
                c.lineTo(cx - 1.6, cy - 2.6);
                c.lineTo(cx + 1.6, cy - 2.6);
                c.lineTo(cx + 4.8, cy - 5.2);
                c.lineTo(cx + 5.2, cy + 0.4);
                c.quadraticCurveTo(cx + 5.2, cy + 5.2, cx, cy + 5.2);
                c.quadraticCurveTo(cx - 5.2, cy + 5.2, cx - 5.2, cy + 0.4);
                c.closePath();
                c.stroke();
                c.beginPath();
                c.arc(cx - 1.9, cy + 1.0, 0.85, 0.0, TAU);
                c.arc(cx + 1.9, cy + 1.0, 0.85, 0.0, TAU);
                c.fill();
                break;
            }
            case IconId::Size: {
                // Diagonal double arrow ⤢ (matching TranslucentTB's maximize/size icon)
                c.beginPath();
                c.moveTo(cx - 4.5, cy + 4.5); c.lineTo(cx + 4.5, cy - 4.5);
                c.moveTo(cx + 0.8, cy - 4.5); c.lineTo(cx + 4.5, cy - 4.5); c.lineTo(cx + 4.5, cy - 0.8);
                c.moveTo(cx - 0.8, cy + 4.5); c.lineTo(cx - 4.5, cy + 4.5); c.lineTo(cx - 4.5, cy + 0.8);
                c.stroke();
                break;
            }
            case IconId::Opacity: {
                // Minimalist half-filled circle (Fluent contrast/opacity glyph)
                c.beginPath(); c.arc(cx, cy, 5.2, 0.0, TAU); c.stroke();
                c.beginPath();
                c.arc(cx, cy, 5.0, -PI * 0.5, PI * 0.5);
                c.closePath();
                c.fill();
                break;
            }
            case IconId::Cursor: {
                // Crisp pointer outline
                c.beginPath();
                c.moveTo(cx - 3.6, cy - 5.2);
                c.lineTo(cx - 3.6, cy + 4.6);
                c.lineTo(cx - 0.8, cy + 2.2);
                c.lineTo(cx + 1.4, cy + 5.4);
                c.lineTo(cx + 3.0, cy + 4.5);
                c.lineTo(cx + 0.9, cy + 1.4);
                c.lineTo(cx + 4.4, cy + 1.1);
                c.closePath();
                c.stroke();
                break;
            }
            case IconId::Interact: {
                // Minimalist cat paw-print (3 separate crisp toe pads + rounded palm outline)
                c.beginPath(); c.arc(cx - 4.0, cy - 1.5, 1.15, 0.0, TAU); c.fill();
                c.beginPath(); c.arc(cx,       cy - 4.0, 1.15, 0.0, TAU); c.fill();
                c.beginPath(); c.arc(cx + 4.0, cy - 1.5, 1.15, 0.0, TAU); c.fill();
                c.beginPath(); c.ellipse(cx, cy + 2.4, 2.9, 2.1, 0.0, 0.0, TAU); c.stroke();
                break;
            }
            case IconId::Settings: {
                // Crisp Windows 11 Fluent gear glyph (inner ring + outer ring + 6 radial teeth)
                c.beginPath(); c.arc(cx, cy, 1.85, 0.0, TAU); c.stroke();
                c.beginPath(); c.arc(cx, cy, 4.15, 0.0, TAU); c.stroke();
                c.beginPath();
                for (int k = 0; k < 6; ++k) {
                    double a = k * (TAU / 6.0);
                    double ca = std::cos(a), sa = std::sin(a);
                    c.moveTo(cx + ca * 4.2, cy + sa * 4.2);
                    c.lineTo(cx + ca * 5.6, cy + sa * 5.6);
                }
                c.stroke();
                break;
            }
            case IconId::Pause: {
                if (userPaused) {
                    // Clean play triangle (Resume)
                    c.beginPath();
                    c.moveTo(cx - 3.2, cy - 4.6);
                    c.lineTo(cx + 4.4, cy);
                    c.lineTo(cx - 3.2, cy + 4.6);
                    c.closePath();
                    c.stroke();
                } else {
                    // Clean pause bars ||
                    c.beginPath();
                    c.moveTo(cx - 2.4, cy - 4.4); c.lineTo(cx - 2.4, cy + 4.4);
                    c.moveTo(cx + 2.4, cy - 4.4); c.lineTo(cx + 2.4, cy + 4.4);
                    c.stroke();
                }
                break;
            }
            case IconId::Keyboard: {
                // Crisp Windows 11 Segoe Fluent minimalist keyboard glyph (rounded frame + key dots + spacebar)
                traceRoundRect(c, cx - 5.6, cy - 3.7, 11.2, 7.4, 1.5);
                c.stroke();
                c.beginPath();
                c.arc(cx - 3.0, cy - 1.2, 0.65, 0.0, TAU);
                c.arc(cx,       cy - 1.2, 0.65, 0.0, TAU);
                c.arc(cx + 3.0, cy - 1.2, 0.65, 0.0, TAU);
                c.fill();
                c.beginPath();
                c.moveTo(cx - 2.8, cy + 1.4);
                c.lineTo(cx + 2.8, cy + 1.4);
                c.stroke();
                break;
            }
            case IconId::Exit: {
                // Classic Fluent power icon ⏻ (exact match to TranslucentTB bottom row!)
                c.beginPath();
                c.arc(cx, cy + 0.6, 4.9, -PI * 0.30, PI * 1.30);
                c.stroke();
                c.beginPath();
                c.moveTo(cx, cy - 5.4);
                c.lineTo(cx, cy - 0.5);
                c.stroke();
                break;
            }
            default:
                break;
        }
    }

    static void drawCheckmark(Canvas2D& c, double cx, double cy, RGBA col) {
        c.setStrokeStyle(col);
        c.setLineWidth(1.3);
        c.beginPath();
        c.moveTo(cx - 4.0, cy + 0.2);
        c.lineTo(cx - 1.2, cy + 3.0);
        c.lineTo(cx + 4.2, cy - 2.9);
        c.stroke();
    }

    static void drawChevron(Canvas2D& c, double cx, double cy, RGBA col) {
        c.setStrokeStyle(col);
        c.setLineWidth(1.15);
        c.beginPath();
        c.moveTo(cx - 2.0, cy - 3.6);
        c.lineTo(cx + 1.8, cy);
        c.lineTo(cx - 2.0, cy + 3.6);
        c.stroke();
    }

    void renderSurface(Surface& sf, const std::vector<MenuRow>& rows, const std::vector<double>& divs,
                       double cardW, double cardH, int hoverIdx, int pressedIdx, const State& st, bool isSub) {
        if (!sf.bits) return;
        std::memset(sf.bits, 0, static_cast<size_t>(sf.physW) * sf.physH * 4);
        auto& c = sf.canvas;
        c.resetState();
        c.save();
        c.scale(dpi_, dpi_);

        const double cx = padDip_, cy = padDip_;

        if (!useNativeAcrylic_) {
            // Win10/Win7 fallback & offline preview: clean TranslucentTB dark/light frosted surface
            for (int s = 4; s >= 1; --s) {
                double spread = s * 2.0;
                double dy = s * 1.0;
                double alpha = (darkTheme_ ? 0.11 : 0.045) * (5.0 - s) / 4.0;
                c.setFillStyle(RGBA::fromFloatAlpha(0, 0, 0, alpha));
                traceRoundRect(c, cx - spread * 0.5, cy + dy - spread * 0.15, cardW + spread, cardH + spread * 0.7, CARD_R + spread * 0.25);
                c.fill();
            }
            traceRoundRect(c, cx, cy, cardW, cardH, CARD_R);
            c.setFillStyle(darkTheme_ ? RGBA::fromFloatAlpha(38, 39, 42, 0.93)
                                      : RGBA::fromFloatAlpha(249, 249, 251, 0.94));
            c.fill();
            traceRoundRect(c, cx + 0.5, cy + 0.5, cardW - 1.0, cardH - 1.0, CARD_R - 0.5);
            c.setStrokeStyle(darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.085)
                                        : RGBA::fromFloatAlpha(0, 0, 0, 0.085));
            c.setLineWidth(1.0);
            c.stroke();
        }
        // When useNativeAcrylic_ == true, background stays alpha=0 so DWM's live 120Hz real-time
        // Transient Acrylic + native 8px rounded corners + native 1px Fluent border + shadow shine through!

        const RGBA colText    = darkTheme_ ? RGBA::fromFloatAlpha(246, 246, 248, 0.96) : RGBA::fromFloatAlpha(24, 24, 27, 0.94);
        const RGBA colHeader  = darkTheme_ ? RGBA::fromFloatAlpha(188, 192, 200, 0.72) : RGBA::fromFloatAlpha(96, 100, 108, 0.78);
        const RGBA colIcon    = darkTheme_ ? RGBA::fromFloatAlpha(232, 234, 238, 0.88) : RGBA::fromFloatAlpha(38, 40, 46, 0.86);
        const RGBA colChevron = darkTheme_ ? RGBA::fromFloatAlpha(210, 214, 220, 0.65) : RGBA::fromFloatAlpha(76, 80, 88, 0.65);
        const RGBA colHover   = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.068): RGBA::fromFloatAlpha(0, 0, 0, 0.045);
        const RGBA colPress   = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.105): RGBA::fromFloatAlpha(0, 0, 0, 0.075);
        const RGBA colDiv     = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.08) : RGBA::fromFloatAlpha(0, 0, 0, 0.075);

        // 1px Fluent full-width horizontal separators
        for (double dy : divs) {
            c.setFillStyle(colDiv);
            c.beginPath();
            c.moveTo(cx + 1.0, dy);
            c.lineTo(cx + cardW - 1.0, dy);
            c.lineTo(cx + cardW - 1.0, dy + 0.9);
            c.lineTo(cx + 1.0, dy + 0.9);
            c.closePath();
            c.fill();
        }

        // Menu items
        const double gutterW = isSub ? 28.0 : 34.0;
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const auto& it = rows[i];
            if (it.kind == RowKind::Header) {
                const wchar_t* hdr = st.isEnglish ? it.labelEn : it.labelZh;
                drawTextAA(sf, hdr, it.x + 12.0, it.y + 1.0, it.w - 20.0, it.h, colHeader, DT_LEFT, fontHeader_);
                continue;
            }
            if (it.kind == RowKind::Slider) {
                bool isSpeed = (it.subIdx == 7);
                double frac = 1.0;
                wchar_t valBuf[24]{};
                if (isSpeed) {
                    bool isClassic = (st.followSpeed == 2);
                    int spd = isClassic ? 300 : std::clamp(st.followSpeed, 50, 300);
                    frac = isClassic ? 1.0 : (static_cast<double>(spd - 50) / 250.0);
                    if (isClassic) {
                        wcscpy_s(valBuf, st.isEnglish ? L"Classic" : L"经典");
                    } else {
                        swprintf_s(valBuf, L"%.1f\x00D7", spd / 100.0);
                    }
                } else {
                    int pct = std::clamp(st.opacityPct, 20, 100);
                    frac = static_cast<double>(pct - 20) / 80.0;
                    swprintf_s(valBuf, L"%d%%", pct);
                }
                double tx0 = it.x + 12.0;
                double tx1 = it.x + it.w - 50.0;
                double trackY = it.y + it.h * 0.5;
                double thumbX = tx0 + frac * (tx1 - tx0);
                bool activeSlider = (subDraggingSlider_ && i == pressedIdx) || (i == hoverIdx);

                const RGBA colTrack  = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.24) : RGBA::fromFloatAlpha(0, 0, 0, 0.20);
                const RGBA colAccent = darkTheme_ ? RGBA::fromHex(0x60CDFF) : RGBA::fromHex(0x0067C0);
                const RGBA colThumbOuter = darkTheme_ ? RGBA::fromHex(0x454548) : RGBA::fromHex(0xFFFFFF);
                const RGBA colThumbEdge  = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.16) : RGBA::fromFloatAlpha(0, 0, 0, 0.18);

                // Unfilled track pill
                traceRoundRect(c, tx0, trackY - 1.7, tx1 - tx0, 3.4, 1.7);
                c.setFillStyle(colTrack);
                c.fill();

                // Filled accent track
                if (thumbX > tx0 + 1.0) {
                    traceRoundRect(c, tx0, trackY - 1.7, thumbX - tx0, 3.4, 1.7);
                    c.setFillStyle(colAccent);
                    c.fill();
                }

                // Win11 Fluent thumb (outer circle + border + accent inner dot)
                double outerR = subDraggingSlider_ ? 7.0 : 6.6;
                double innerR = subDraggingSlider_ ? 4.4 : (activeSlider ? 4.0 : 3.4);
                c.beginPath(); c.arc(thumbX, trackY, outerR, 0.0, TAU);
                c.setFillStyle(colThumbOuter); c.fill();
                c.setStrokeStyle(colThumbEdge); c.setLineWidth(0.9); c.stroke();
                c.beginPath(); c.arc(thumbX, trackY, innerR, 0.0, TAU);
                c.setFillStyle(colAccent); c.fill();

                drawTextAA(sf, valBuf, tx1 + 4.0, it.y, 44.0, it.h, colText, DT_RIGHT);
                continue;
            }

            bool openParent = (!isSub && it.kind == RowKind::Submenu && it.subIdx == openSubIdx_);
            bool hovered = (i == hoverIdx) || openParent;
            bool pressed = (i == pressedIdx);

            if (pressed || hovered) {
                traceRoundRect(c, it.x, it.y + 1.0, it.w, it.h - 2.0, 4.0);
                c.setFillStyle(pressed ? colPress : colHover);
                c.fill();
            }

            double iconCx = it.x + (isSub ? 14.0 : 17.0);
            double iconCy = it.y + it.h * 0.5;
            if (it.kind == RowKind::Toggle) {
                if (isRowActive(it, st)) {
                    drawCheckmark(c, iconCx, iconCy, colIcon);
                }
            } else if (it.kind == RowKind::Radio) {
                if (isRowActive(it, st)) {
                    c.setFillStyle(colIcon);
                    c.beginPath();
                    c.arc(iconCx, iconCy, 2.25, 0.0, TAU);
                    c.fill();
                }
            } else if (it.icon != IconId::None) {
                drawFluentIcon(c, it.icon, iconCx, iconCy, colIcon, st.userPaused);
            }

            if (it.kind == RowKind::Submenu) {
                drawChevron(c, it.x + it.w - 13.0, iconCy, colChevron);
            }

            const wchar_t* lbl = st.isEnglish ? it.labelEn : it.labelZh;
            wchar_t dynBuf[128]{};
            if (it.kind == RowKind::Toggle && it.val == 7) {
                const wchar_t* hkW = st.pauseHotkey.empty() ? L"Alt+Q" : st.pauseHotkey.c_str();
                if (st.pauseHotkeyEnabled && !st.pauseHotkeyActive) {
                    swprintf_s(dynBuf, st.isEnglish ? L"Enable Shortcut (%s \u00B7 Taken)"
                                                    : L"启用快捷键 (%s \u00B7 已被占用)", hkW);
                } else {
                    swprintf_s(dynBuf, st.isEnglish ? L"Enable Shortcut (%s)"
                                                    : L"启用快捷键 (%s)", hkW);
                }
                lbl = dynBuf;
            } else if (it.kind == RowKind::Action && it.val == 0) {
                lbl = st.userPaused ? (st.isEnglish ? L"Resume Cat" : L"恢复猫猫")
                                    : (st.isEnglish ? L"Pause Cat"  : L"暂停猫猫");
            } else if (it.kind == RowKind::Action && it.val == 2) {
                wchar_t wVer[24]{};
                size_t vi = 0;
                for (; cat::kAppVersion[vi] && vi + 1 < std::size(wVer); ++vi) wVer[vi] = static_cast<wchar_t>(cat::kAppVersion[vi]);
                wVer[vi] = L'\0';
                swprintf_s(dynBuf, st.isEnglish ? L"Check for Updates (v%s)" : L"检查更新 (v%s)", wVer);
                lbl = dynBuf;
            } else if (it.kind == RowKind::Action && it.val == 5) {
                std::wstring defW = formatHotkeyWide(kDefaultPauseHotkey);
                swprintf_s(dynBuf, st.isEnglish ? L"Reset to Default (%s)" : L"恢复默认 (%s)", defW.c_str());
                lbl = dynBuf;
            }
            bool showPauseHint = (!isSub && it.kind == RowKind::Action && it.val == 0 &&
                                  st.pauseHotkeyEnabled && st.pauseHotkeyActive && !st.pauseHotkey.empty());
            double rightPad = (it.kind == RowKind::Submenu) ? 24.0 : 10.0;
            if (showPauseHint) {
                double hintW = std::min(170.0, static_cast<double>(st.pauseHotkey.size()) * 7.2 + 10.0);
                drawTextAA(sf, st.pauseHotkey.c_str(), it.x + it.w - hintW - 10.0, it.y, hintW, it.h, colHeader, DT_RIGHT);
                rightPad = hintW + 16.0;
            }
            drawTextAA(sf, lbl, it.x + gutterW, it.y, it.w - gutterW - rightPad, it.h, colText, DT_LEFT);
        }

        c.restore();
    }

    void renderRecordingAndPresent() {
        if (!mainSurf_.hwnd || !mainSurf_.bits) return;
        Surface& sf = mainSurf_;
        std::memset(sf.bits, 0, static_cast<size_t>(sf.physW) * sf.physH * 4);
        auto& c = sf.canvas;
        c.resetState();
        c.save();
        c.scale(dpi_, dpi_);

        const double cx = padDip_, cy = padDip_;
        const double cardW = mainCardW_, cardH = mainCardH_;

        if (!useNativeAcrylic_) {
            for (int s = 4; s >= 1; --s) {
                double spread = s * 2.0;
                double dy = s * 1.0;
                double alpha = (darkTheme_ ? 0.11 : 0.045) * (5.0 - s) / 4.0;
                c.setFillStyle(RGBA::fromFloatAlpha(0, 0, 0, alpha));
                traceRoundRect(c, cx - spread * 0.5, cy + dy - spread * 0.15, cardW + spread, cardH + spread * 0.7, CARD_R + spread * 0.25);
                c.fill();
            }
            traceRoundRect(c, cx, cy, cardW, cardH, CARD_R);
            c.setFillStyle(darkTheme_ ? RGBA::fromFloatAlpha(38, 39, 42, 0.94)
                                      : RGBA::fromFloatAlpha(249, 249, 251, 0.95));
            c.fill();
            traceRoundRect(c, cx + 0.5, cy + 0.5, cardW - 1.0, cardH - 1.0, CARD_R - 0.5);
            c.setStrokeStyle(darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.09)
                                        : RGBA::fromFloatAlpha(0, 0, 0, 0.09));
            c.setLineWidth(1.0);
            c.stroke();
        }

        const RGBA colText    = darkTheme_ ? RGBA::fromFloatAlpha(246, 246, 248, 0.96) : RGBA::fromFloatAlpha(24, 24, 27, 0.94);
        const RGBA colMuted   = darkTheme_ ? RGBA::fromFloatAlpha(192, 196, 204, 0.76) : RGBA::fromFloatAlpha(90, 94, 102, 0.80);
        const RGBA colSubtle  = darkTheme_ ? RGBA::fromFloatAlpha(176, 180, 188, 0.58) : RGBA::fromFloatAlpha(110, 114, 122, 0.68);
        const RGBA colError   = darkTheme_ ? RGBA::fromHex(0xFF8080) : RGBA::fromHex(0xC42B1C);
        const RGBA colAccent  = darkTheme_ ? RGBA::fromHex(0x60CDFF) : RGBA::fromHex(0x0067C0);
        const RGBA colBoxFill = darkTheme_ ? RGBA::fromFloatAlpha(255, 255, 255, 0.055) : RGBA::fromFloatAlpha(0, 0, 0, 0.035);

        const wchar_t* title = recordingEnglish_ ? L"Set Pause Shortcut" : L"设置全局暂停快捷键";
        drawTextAA(sf, title, cx + 18.0, cy + 12.0, cardW - 36.0, 22.0, colText, DT_LEFT, fontTitle_);

        wchar_t curLine[128]{};
        if (recordingEnglish_) {
            swprintf_s(curLine, L"Current: %s%s", recordingCurrentLabel_.c_str(),
                       recordingCurrentlyEnabled_ ? L"" : L" (Disabled)");
        } else {
            swprintf_s(curLine, L"当前：%s%s", recordingCurrentLabel_.c_str(),
                       recordingCurrentlyEnabled_ ? L"" : L"（未启用）");
        }
        drawTextAA(sf, curLine, cx + 18.0, cy + 35.0, cardW - 36.0, 18.0, colMuted, DT_LEFT, fontHeader_);

        // Subtle highlighted capture box
        traceRoundRect(c, cx + 18.0, cy + 59.0, cardW - 36.0, 34.0, 6.0);
        c.setFillStyle(colBoxFill);
        c.fill();
        traceRoundRect(c, cx + 18.5, cy + 59.5, cardW - 37.0, 33.0, 5.5);
        c.setStrokeStyle(recordingError_.empty() ? colAccent : colError);
        c.setLineWidth(1.0);
        c.stroke();

        const wchar_t* promptTxt = !recordingModPreview_.empty()
            ? recordingModPreview_.c_str()
            : (recordingEnglish_ ? L"Press a new shortcut combination\u2026" : L"请直接按下新的快捷键组合\u2026");
        drawTextAA(sf, promptTxt, cx + 26.0, cy + 59.0, cardW - 52.0, 34.0, colText, DT_CENTER);

        if (!recordingError_.empty()) {
            drawTextAA(sf, recordingError_.c_str(), cx + 18.0, cy + 97.0, cardW - 36.0, 18.0, colError, DT_LEFT, fontHeader_);
        }

        const wchar_t* ruleHint = recordingEnglish_
            ? L"Use Ctrl / Alt / Shift + key, or a function key (e.g. F1\u2013F12)"
            : L"需搭配 Ctrl / Alt / Shift + 普通键，或单按功能键（如 F1\u2013F12）";
        const wchar_t* cancelHint = recordingEnglish_
            ? L"Press Esc or click outside to cancel"
            : L"按 Esc 或点击外部取消";
        drawTextAA(sf, ruleHint,   cx + 18.0, cy + 120.0, cardW - 36.0, 16.0, colMuted,  DT_LEFT, fontHeader_);
        drawTextAA(sf, cancelHint, cx + 18.0, cy + 139.0, cardW - 36.0, 16.0, colSubtle, DT_LEFT, fontHeader_);

        c.restore();
        presentSurface(sf);
    }

    void presentSurface(Surface& sf) {
        if (!sf.hwnd || !sf.dc || !sf.bits) return;
        if (useNativeAcrylic_) {
            if (IsWindowVisible(sf.hwnd)) {
                InvalidateRect(sf.hwnd, nullptr, FALSE);
                UpdateWindow(sf.hwnd);
            }
        } else {
            POINT ptDst{sf.winX, sf.winY};
            POINT ptSrc{0, 0};
            SIZE sz{sf.physW, sf.physH};
            BLENDFUNCTION bf{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            UpdateLayeredWindow(sf.hwnd, nullptr, &ptDst, &sz, sf.dc, &ptSrc, 0, &bf, ULW_ALPHA);
        }
    }

    void renderMainAndPresent() {
        if (!mainSurf_.hwnd || !getState_) return;
        renderSurface(mainSurf_, mainItems_, mainDividers_, mainCardW_, mainCardH_, mainHover_, mainPressed_, getState_(), false);
        presentSurface(mainSurf_);
    }

    void renderSubAndPresent() {
        if (!subSurf_.hwnd || !getState_) return;
        renderSurface(subSurf_, subItems_, subDividers_, subCardW_, subCardH_, subHover_, subPressed_, getState_(), true);
        presentSurface(subSurf_);
    }

    HINSTANCE hInst_ = nullptr;
    HTHEME hTheme_ = nullptr;
    CmdIds ids_{};
    StateGetter getState_;
    ActionCallback onAction_;
    OpacityCallback onOpacity_;
    FollowSpeedCallback onFollowSpeed_;
    RECT workRect_{};
    bool excludeCapture_ = false;
    bool useNativeAcrylic_ = false;
    bool showVisible_ = true;
    bool subDraggingSlider_ = false;
    bool opacityDirty_ = false;
    bool followSpeedDirty_ = false;

    double dpi_ = 1.0;
    double padDip_ = 0.0;
    double mainCardW_ = 212.0, mainCardH_ = 400.0;
    double subCardW_  = 148.0, subCardH_  = 130.0;
    bool darkTheme_ = true;

    Surface mainSurf_;
    Surface subSurf_;
    std::vector<MenuRow> mainItems_;
    std::vector<double> mainDividers_;
    std::vector<MenuRow> subItems_;
    std::vector<double> subDividers_;

    int mainHover_ = -1, mainPressed_ = -1;
    int subHover_  = -1, subPressed_  = -1;
    int openSubIdx_ = -1;
    bool mainTrackingLeave_ = false;
    bool subTrackingLeave_ = false;
    ULONGLONG dismissedByTrayMs_ = 0;
    ULONGLONG openedAtMs_ = 0;
    bool reclaimPosted_ = false;

    HDC textDC_ = nullptr;
    HBITMAP textDib_ = nullptr;
    HGDIOBJ oldTextBmp_ = nullptr;
    uint32_t* textBits_ = nullptr;
    int textW_ = 0, textH_ = 0;
    HFONT fontMenu_ = nullptr;
    HFONT fontTitle_ = nullptr;
    HFONT fontHeader_ = nullptr;

    bool recordingHotkey_ = false;
    bool recordingAccepted_ = false;
    bool recordingEnglish_ = false;
    bool recordingCurrentlyEnabled_ = false;
    std::wstring recordingCurrentLabel_;
    std::wstring recordingError_;
    std::wstring recordingModPreview_;
    HotkeyAcceptCallback onHotkeyAccept_;
    HotkeyCancelCallback onHotkeyCancel_;
};

} // namespace cat
