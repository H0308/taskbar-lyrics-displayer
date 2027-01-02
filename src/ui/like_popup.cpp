#include "like_popup.h"

#include "logging/runtime_logger.h"
#include "ui/anchored_popup.h"
#include "ui/fluent_theme.h"
#include "ui/media_control_icons.h"
#include "util/com_release.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <ShellScalingApi.h>
#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <string>

namespace {

constexpr wchar_t kWndClassName[] = L"QQMusicLyricLikePopup";
constexpr UINT_PTR kHideTimer = 1;
constexpr UINT_PTR kIdleReleaseTimer = 2;
constexpr UINT kHideDelayMs = 320;
constexpr UINT kIdleReleaseMs = 15000;

constexpr float kWidthDip = 228.0f;
constexpr float kHeaderHeightDip = 28.0f;
constexpr float kListTopDip = kHeaderHeightDip + 2.0f;
constexpr float kRowHeightDip = 32.0f;
constexpr float kRowCornerDip = 6.0f;
constexpr float kPaddingX = 10.0f;
constexpr float kBottomPadDip = 6.0f;
constexpr float kHeartRadiusDip = 6.8f;
constexpr float kHeartCenterOffsetDip = 18.0f;
constexpr float kLabelLeftOffsetDip = 34.0f;
constexpr float kRightSlotReserveDip = 28.0f;
constexpr float kReasonMaxWidthDip = 72.0f;
constexpr int kPopupGapPx = 6;

constexpr float kHeartLikedR = 0.95f;
constexpr float kHeartLikedG = 0.30f;
constexpr float kHeartLikedB = 0.40f;

bool containsRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

void drawClippedText(ID2D1RenderTarget* rt, const std::wstring& text, IDWriteTextFormat* fmt,
                     const D2D1_RECT_F& rect, ID2D1Brush* brush) {
    if (text.empty() || !fmt || !brush)
        return;
    rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush,
                  D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
}

void drawCheckmark(ID2D1RenderTarget* rt, const D2D1_POINT_2F& center, ID2D1Brush* brush) {
    if (!rt || !brush)
        return;
    ID2D1Factory* factory = nullptr;
    rt->GetFactory(&factory);
    ID2D1StrokeStyle* style = nullptr;
    if (factory) {
        factory->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                                        D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
            nullptr, 0, &style);
        factory->Release();
    }
    const D2D1_POINT_2F p0{center.x - 4.8f, center.y + 0.2f};
    const D2D1_POINT_2F p1{center.x - 1.3f, center.y + 3.6f};
    const D2D1_POINT_2F p2{center.x + 5.0f, center.y - 3.4f};
    rt->DrawLine(p0, p1, brush, 1.6f, style);
    rt->DrawLine(p1, p2, brush, 1.6f, style);
    releaseCom(style);
}

} // namespace

struct LikePopup::Impl {
    HWND hwnd = nullptr;
    bool visible = false;
    bool anchorHover = false;
    bool popupHover = false;
    bool trackingLeave = false;

    uint64_t sessionGeneration = 0;
    std::shared_ptr<const MediaLikeTargets> targets;
    std::function<void(uint64_t, int)> onSelectTarget;

    RECT lastAnchorRect{};
    bool lastVertical = false;
    bool lastPopupOnRight = false;
    bool hasLastAnchor = false;

    int hoverRow = -1;
    int pressedRow = -1;

    anchored_popup::Surface surface;
    media_control::Geometry controlGeometry;
    uint64_t geometryGeneration = 0;
    IDWriteTextFormat* fmtHeader = nullptr;
    IDWriteTextFormat* fmtLabel = nullptr;
    IDWriteTextFormat* fmtReason = nullptr;
    IDWriteInlineObject* trimLabel = nullptr;
    IDWriteInlineObject* trimReason = nullptr;
    uint64_t fontRevision = 0;
    ULONGLONG resourceReleaseAt = 0;

    float dip(int px) const { return surface.dip(px); }
    std::size_t itemCount() const { return targets ? targets->size() : 0; }

    float heightDip() const {
        return kListTopDip + static_cast<float>(itemCount()) * kRowHeightDip + kBottomPadDip;
    }

    D2D1_RECT_F rowRect(std::size_t index) const {
        const float top = kListTopDip + static_cast<float>(index) * kRowHeightDip;
        return D2D1::RectF(kPaddingX, top, kWidthDip - kPaddingX, top + kRowHeightDip);
    }

    int rowAt(float xDip, float yDip) const {
        const std::size_t count = itemCount();
        if (count == 0 || xDip < kPaddingX || xDip > kWidthDip - kPaddingX)
            return -1;
        const float idx = std::floor((yDip - kListTopDip) / kRowHeightDip);
        if (idx < 0.0f || idx >= static_cast<float>(count))
            return -1;
        return static_cast<int>(idx);
    }

    bool rowAvailable(int index) const {
        return targets && index >= 0 && static_cast<std::size_t>(index) < targets->size() &&
               (*targets)[static_cast<std::size_t>(index)].available;
    }

    void cancelIdleRelease() {
        if (hwnd)
            KillTimer(hwnd, kIdleReleaseTimer);
        resourceReleaseAt = 0;
    }

    void scheduleIdleRelease() {
        if (!hwnd || visible || !surface.hasResources() || resourceReleaseAt != 0)
            return;
        resourceReleaseAt = GetTickCount64() + kIdleReleaseMs;
        if (!SetTimer(hwnd, kIdleReleaseTimer, kIdleReleaseMs, nullptr)) {
            resourceReleaseAt = 0;
            releaseResources();
        }
    }

    void releaseGeometry() {
        media_control::release(controlGeometry);
        geometryGeneration = 0;
    }

    void releaseResources() {
        cancelIdleRelease();
        releaseGeometry();
        surface.releaseResources();
    }

    void resetRenderDevice() {
        releaseResources();
        if (visible)
            render();
    }

    void releaseFormats() {
        releaseCom(trimLabel);
        releaseCom(trimReason);
        releaseCom(fmtHeader);
        releaseCom(fmtLabel);
        releaseCom(fmtReason);
    }

    bool ensureGeometry(ID2D1RenderTarget* rt) {
        const uint64_t gen = surface.deviceGeneration();
        if (geometryGeneration == gen && controlGeometry.heart[0] && controlGeometry.heart[1])
            return true;
        releaseGeometry();
        if (!rt)
            return false;
        ID2D1Factory* factory = nullptr;
        rt->GetFactory(&factory);
        if (!factory)
            return false;
        const bool ok = media_control::create(factory, controlGeometry);
        factory->Release();
        if (ok)
            geometryGeneration = gen;
        return ok;
    }

    bool ensureFormats() {
        const auto rev = fluent::uiFontRevision();
        if (fmtHeader && fmtLabel && fmtReason && fontRevision == rev)
            return true;
        releaseFormats();
        IDWriteFactory* dwrite = surface.dwrite();
        if (!dwrite)
            return false;
        auto createFormat = [&](float size, DWRITE_FONT_WEIGHT weight,
                                DWRITE_TEXT_ALIGNMENT align,
                                IDWriteTextFormat** fmt, IDWriteInlineObject** trim) -> bool {
            if (FAILED(fluent::createUiTextFormat(dwrite, size, weight, fmt)) || !*fmt)
                return false;
            (*fmt)->SetTextAlignment(align);
            (*fmt)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            (*fmt)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            fluent::applyUiFontFallback(*fmt);
            if (trim) {
                DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
                if (FAILED(dwrite->CreateEllipsisTrimmingSign(*fmt, trim)) ||
                    FAILED((*fmt)->SetTrimming(&trimming, *trim)))
                    return false;
            }
            return true;
        };
        if (!createFormat(fluent::font_sizes::mediaPopup::source, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                          DWRITE_TEXT_ALIGNMENT_LEADING, &fmtHeader, nullptr) ||
            !createFormat(fluent::font_sizes::mediaPopup::source, DWRITE_FONT_WEIGHT_NORMAL,
                          DWRITE_TEXT_ALIGNMENT_LEADING, &fmtLabel, &trimLabel) ||
            !createFormat(fluent::font_sizes::mediaPopup::artist, DWRITE_FONT_WEIGHT_NORMAL,
                          DWRITE_TEXT_ALIGNMENT_TRAILING, &fmtReason, &trimReason)) {
            releaseFormats();
            return false;
        }
        fontRevision = rev;
        return true;
    }

    void render() {
        if (!hwnd || !visible)
            return;
        D2D1_SIZE_F size{};
        ID2D1RenderTarget* rt = surface.beginDraw(hwnd, size);
        if (!rt)
            return;
        if (!ensureFormats()) {
            surface.endDraw();
            return;
        }
        ensureGeometry(rt);
        const auto& br = surface.brushes();
        const bool dark = surface.darkTheme();

        drawClippedText(rt, L"添加到我喜欢", fmtHeader,
                        D2D1::RectF(kPaddingX + 2.0f, 0.0f, kWidthDip - kPaddingX,
                                    kHeaderHeightDip),
                        br.secondary);

        {
            const D2D1_COLOR_F saved = br.stroke->GetColor();
            br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.09f)
                                     : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f));
            rt->DrawLine(D2D1::Point2F(kPaddingX, kHeaderHeightDip),
                         D2D1::Point2F(kWidthDip - kPaddingX, kHeaderHeightDip),
                         br.stroke, 0.8f);
            br.stroke->SetColor(saved);
        }

        const std::size_t count = itemCount();
        for (std::size_t i = 0; i < count; ++i) {
            const auto& item = (*targets)[i];
            const D2D1_RECT_F row = rowRect(i);
            const D2D1_RECT_F bg = D2D1::RectF(row.left, row.top + 1.5f,
                                               row.right, row.bottom - 1.5f);
            const bool hovered = item.available && static_cast<int>(i) == hoverRow;
            const bool pressed = item.available && static_cast<int>(i) == pressedRow;
            if (hovered || pressed) {
                const D2D1_COLOR_F saved = br.stroke->GetColor();
                br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f,
                                                        pressed ? 0.14f : 0.08f)
                                         : D2D1::ColorF(0.0f, 0.0f, 0.0f,
                                                        pressed ? 0.10f : 0.055f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(bg, kRowCornerDip, kRowCornerDip),
                                         br.stroke);
                br.stroke->SetColor(saved);
            }

            const float cy = (row.top + row.bottom) * 0.5f;
            const D2D1_POINT_2F heartCenter{row.left + kHeartCenterOffsetDip, cy};
            if (item.isLiked && item.available) {
                const D2D1_COLOR_F saved = br.text->GetColor();
                br.text->SetColor(D2D1::ColorF(kHeartLikedR, kHeartLikedG, kHeartLikedB, 1.0f));
                media_control::drawHeart(rt, controlGeometry, heartCenter, kHeartRadiusDip,
                                         br.text, true);
                br.text->SetColor(saved);
            } else {
                media_control::drawHeart(rt, controlGeometry, heartCenter, kHeartRadiusDip,
                                         item.available ? br.text : br.secondary, item.isLiked);
            }

            const bool showReason = !item.available && !item.reason.empty();
            const float rightReserve = showReason ? (kReasonMaxWidthDip + 10.0f)
                                                  : kRightSlotReserveDip;
            const D2D1_RECT_F labelRect = D2D1::RectF(row.left + kLabelLeftOffsetDip, row.top,
                                                      row.right - rightReserve, row.bottom);
            drawClippedText(rt, item.label, fmtLabel, labelRect,
                            item.available ? br.text : br.secondary);

            if (showReason) {
                const D2D1_RECT_F reasonRect = D2D1::RectF(
                    row.right - kReasonMaxWidthDip - 6.0f, row.top, row.right - 6.0f, row.bottom);
                drawClippedText(rt, item.reason, fmtReason, reasonRect, br.secondary);
            } else if (item.available && item.isLiked) {
                drawCheckmark(rt, D2D1::Point2F(row.right - 14.0f, cy), br.text);
            }
        }

        surface.endDraw();
    }

    void showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
        if (!hwnd)
            return;
        if (itemCount() == 0) {
            hide();
            return;
        }
        lastAnchorRect = anchorRect;
        lastVertical = verticalTaskbar;
        lastPopupOnRight = popupOnRight;
        hasLastAnchor = true;

        cancelIdleRelease();
        KillTimer(hwnd, kHideTimer);
        if (HMONITOR monitor = MonitorFromRect(&anchorRect, MONITOR_DEFAULTTONEAREST)) {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) &&
                dpiX != 0)
                surface.setDpi(dpiX);
        }
        surface.syncBackdrop(hwnd);
        const float s = surface.scale();
        const SIZE popup{static_cast<LONG>(std::lround(kWidthDip * s)),
                         static_cast<LONG>(std::lround(heightDip() * s))};
        const POINT pt = anchored_popup::placeNear(
            anchorRect, verticalTaskbar, popupOnRight, popup,
            static_cast<int>(std::lround(static_cast<float>(kPopupGapPx) * s)));
        const bool wasVisible = visible;
        visible = true;
        SetWindowPos(hwnd, HWND_TOPMOST, pt.x, pt.y, popup.cx, popup.cy,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        render();
        if (!wasVisible)
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }

    void hide() {
        if (!hwnd) {
            visible = false;
            return;
        }
        KillTimer(hwnd, kHideTimer);
        hoverRow = -1;
        pressedRow = -1;
        if (GetCapture() == hwnd)
            ReleaseCapture();
        popupHover = false;
        trackingLeave = false;
        if (!visible)
            return;
        visible = false;
        ShowWindow(hwnd, SW_HIDE);
        scheduleIdleRelease();
    }

    void scheduleHide() {
        if (!hwnd || !visible || anchorHover || popupHover || pressedRow >= 0)
            return;
        SetTimer(hwnd, kHideTimer, kHideDelayMs, nullptr);
    }

    void trackLeave() {
        if (trackingLeave || !hwnd)
            return;
        TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
        if (TrackMouseEvent(&tme))
            trackingLeave = true;
    }

    LRESULT handle(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
        LRESULT frameResult = 0;
        if (anchored_popup::handleFrameMessage(msg, wp, frameResult))
            return frameResult;

        switch (msg) {
        case WM_NCDESTROY:
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd = nullptr;
            return DefWindowProcW(h, msg, wp, lp);
        case WM_TIMER:
            if (wp == kHideTimer) {
                KillTimer(h, kHideTimer);
                if (!anchorHover && !popupHover && pressedRow < 0)
                    hide();
                return 0;
            }
            if (wp == kIdleReleaseTimer) {
                releaseResources();
                return 0;
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                POINT pt{};
                if (GetCursorPos(&pt) && ScreenToClient(h, &pt)) {
                    const int row = rowAt(dip(pt.x), dip(pt.y));
                    if (rowAvailable(row)) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                }
            }
            return DefWindowProcW(h, msg, wp, lp);
        case WM_MOUSEMOVE: {
            popupHover = true;
            KillTimer(h, kHideTimer);
            trackLeave();
            const int row = rowAt(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp)));
            const int nextHover = rowAvailable(row) ? row : -1;
            if (nextHover != hoverRow) {
                hoverRow = nextHover;
                render();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingLeave = false;
            popupHover = false;
            hoverRow = -1;
            if (visible)
                render();
            scheduleHide();
            return 0;
        case WM_LBUTTONDOWN: {
            const int row = rowAt(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp)));
            if (rowAvailable(row)) {
                pressedRow = row;
                SetCapture(h);
                render();
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (pressedRow >= 0) {
                const int row = pressedRow;
                pressedRow = -1;
                if (GetCapture() == h)
                    ReleaseCapture();
                const int hit = rowAt(dip(GET_X_LPARAM(lp)), dip(GET_Y_LPARAM(lp)));
                render();
                if (hit == row && rowAvailable(row) && onSelectTarget)
                    onSelectTarget(sessionGeneration, row);
                return 0;
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            pressedRow = -1;
            if (visible)
                render();
            scheduleHide();
            return 0;
        case WM_THEMECHANGED:
        case WM_DWMCOMPOSITIONCHANGED:
            surface.syncBackdrop(h);
            if (visible)
                render();
            return 0;
        case WM_SETTINGCHANGE:
            releaseFormats();
            if (visible)
                render();
            return 0;
        case WM_DPICHANGED: {
            const UINT nextDpi = LOWORD(wp);
            if (nextDpi != 0)
                surface.setDpi(nextDpi);
            if (visible)
                render();
            return 0;
        }
        default:
            break;
        }
        return DefWindowProcW(h, msg, wp, lp);
    }
};

LikePopup::LikePopup() : impl_(std::make_unique<Impl>()) {}

LikePopup::~LikePopup() {
    destroy();
}

bool LikePopup::create(HINSTANCE inst) {
    if (impl_->hwnd)
        return true;
    impl_->hwnd = anchored_popup::createWindow(inst, kWndClassName,
                                               anchored_popup::windowProc<Impl>, impl_.get());
    if (!impl_->hwnd)
        return false;
    const UINT dpi = GetDpiForWindow(impl_->hwnd);
    impl_->surface.setDpi(dpi != 0 ? dpi : GetDpiForSystem());
    if (!impl_->surface.syncBackdrop(impl_->hwnd))
        runtime_log::writef(L"[like-popup] native Acrylic unavailable, using fallback surface");
    if (!impl_->surface.initialize()) {
        runtime_log::writef(L"[like-popup] renderer initialization failed");
        destroy();
        return false;
    }
    return true;
}

void LikePopup::destroy() {
    if (!impl_)
        return;
    impl_->hide();
    if (impl_->hwnd) {
        DestroyWindow(impl_->hwnd);
        impl_->hwnd = nullptr;
    }
    impl_->releaseGeometry();
    impl_->releaseFormats();
    impl_->surface.releaseAll();
}

void LikePopup::setTargets(uint64_t sessionGeneration,
                           std::shared_ptr<const MediaLikeTargets> targets) {
    if (!impl_)
        return;
    const bool same = targets && impl_->targets ? *targets == *impl_->targets
                                                : targets == impl_->targets;
    if (impl_->sessionGeneration == sessionGeneration && same)
        return;
    const std::size_t oldCount = impl_->itemCount();
    impl_->sessionGeneration = sessionGeneration;
    impl_->targets = std::move(targets);
    const std::size_t newCount = impl_->itemCount();
    if (!impl_->visible)
        return;
    if (newCount == 0) {
        impl_->hide();
        return;
    }
    if (newCount != oldCount && impl_->hasLastAnchor)
        impl_->showNear(impl_->lastAnchorRect, impl_->lastVertical, impl_->lastPopupOnRight);
    else
        impl_->render();
}

void LikePopup::setCallback(std::function<void(uint64_t, int)> cb) {
    if (impl_)
        impl_->onSelectTarget = std::move(cb);
}

void LikePopup::showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
    if (impl_)
        impl_->showNear(anchorRect, verticalTaskbar, popupOnRight);
}

void LikePopup::hide() {
    if (impl_)
        impl_->hide();
}

bool LikePopup::isVisible() const {
    return impl_ && impl_->visible;
}

bool LikePopup::holdsPointer(POINT screenPoint) const {
    return impl_ && impl_->visible && anchored_popup::holdsPointer(impl_->hwnd, screenPoint);
}

void LikePopup::onAnchorEnter() {
    if (!impl_)
        return;
    impl_->anchorHover = true;
    if (impl_->hwnd)
        KillTimer(impl_->hwnd, kHideTimer);
}

void LikePopup::onAnchorLeave() {
    if (!impl_)
        return;
    impl_->anchorHover = false;
    impl_->scheduleHide();
}

void LikePopup::resetRenderDevice() {
    if (impl_)
        impl_->resetRenderDevice();
}
