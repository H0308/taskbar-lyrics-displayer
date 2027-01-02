#include "queue_popup.h"

#include "logging/runtime_logger.h"
#include "ui/anchored_popup.h"
#include "ui/fluent_theme.h"
#include "ui/taskbar/frame_scheduler.h"
#include "util/com_release.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <ShellScalingApi.h>
#include <windowsx.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>

namespace {

constexpr wchar_t kWndClassName[] = L"QQMusicLyricQueuePopup";
constexpr UINT_PTR kHideTimer = 1;
constexpr UINT_PTR kIdleReleaseTimer = 2;
constexpr UINT kScrollFrameMessage = WM_APP + 1;
constexpr UINT kHideDelayMs = 320;
constexpr UINT kMenuOpenGraceMs = 2500;
constexpr UINT kIdleReleaseMs = 15000;

constexpr float kWheelScrollFrequency = 28.0f;
constexpr float kLocateScrollFrequency = 18.0f;
constexpr float kWheelNotchRows = 2.5f;
constexpr float kScrollSettlePosDip = 0.15f;
constexpr float kScrollSettleVelDipPerSec = 2.0f;

constexpr float kWidthDip = 300.0f;
constexpr float kHeightDip = 252.0f;
constexpr float kHeaderHeightDip = 34.0f;
constexpr float kPaddingX = 12.0f;
constexpr float kListTopDip = kHeaderHeightDip + 4.0f;
constexpr float kListBottomInsetDip = 6.0f;
constexpr float kRowHeightDip = 32.0f;
constexpr float kRowCornerDip = 6.0f;
constexpr float kScrollBarReserveDip = 12.0f;
constexpr float kScrollBarWidthDip = 3.0f;
constexpr float kScrollBarHitWidthDip = 14.0f;
constexpr float kScrollBarMinThumbDip = 22.0f;
constexpr float kLocateBtnSizeDip = 24.0f;
constexpr int kPopupGapPx = 6;

bool containsRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

void drawLocateIcon(ID2D1RenderTarget* rt, const D2D1_POINT_2F& center, float radius,
                    ID2D1Brush* brush) {
    if (!rt || !brush)
        return;
    rt->DrawEllipse(D2D1::Ellipse(center, radius * 0.62f, radius * 0.62f), brush, 1.25f);
    rt->FillEllipse(D2D1::Ellipse(center, 1.6f, 1.6f), brush);
    const float inner = radius * 0.62f;
    const float outer = radius * 0.98f;
    rt->DrawLine(D2D1::Point2F(center.x, center.y - outer),
                 D2D1::Point2F(center.x, center.y - inner), brush, 1.25f);
    rt->DrawLine(D2D1::Point2F(center.x, center.y + inner),
                 D2D1::Point2F(center.x, center.y + outer), brush, 1.25f);
    rt->DrawLine(D2D1::Point2F(center.x - outer, center.y),
                 D2D1::Point2F(center.x - inner, center.y), brush, 1.25f);
    rt->DrawLine(D2D1::Point2F(center.x + inner, center.y),
                 D2D1::Point2F(center.x + outer, center.y), brush, 1.25f);
}

void drawClippedText(ID2D1RenderTarget* rt, const std::wstring& text, IDWriteTextFormat* fmt,
                     const D2D1_RECT_F& rect, ID2D1Brush* brush) {
    if (text.empty() || !fmt || !brush)
        return;
    rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush,
                  D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
}

} // namespace

struct QueuePopup::Impl {
    HWND hwnd = nullptr;
    bool visible = false;
    bool anchorHover = false;
    bool popupHover = false;
    bool trackingLeave = false;

    uint64_t sessionGeneration = 0;
    std::shared_ptr<const MediaQueueState> queue;
    std::function<void(uint64_t, int)> onPlayAtIndex;

    float scroll = 0.0f;
    float scrollFrom = 0.0f;
    float scrollTo = 0.0f;
    float scrollSpeed = 0.0f;
    float scrollFrequency = kWheelScrollFrequency;
    bool scrollAnimating = false;
    std::chrono::steady_clock::time_point scrollStarted{};
    taskbar_detail::FrameScheduler scrollFrames;
    bool scrollFramesRunning = false;
    double scrollFrameIntervalMs = 0.0;

    int hoverRow = -1;
    int pressedRow = -1;
    bool hoverLocate = false;
    bool pressedLocate = false;
    bool hoverScrollBar = false;
    bool scrollDragging = false;
    float scrollDragGrabOffset = 0.0f;

    anchored_popup::Surface surface;
    IDWriteTextFormat* fmtHeader = nullptr;
    IDWriteTextFormat* fmtTitle = nullptr;
    IDWriteTextFormat* fmtTitleCurrent = nullptr;
    IDWriteTextFormat* fmtArtist = nullptr;
    IDWriteInlineObject* trimTitle = nullptr;
    IDWriteInlineObject* trimTitleCurrent = nullptr;
    IDWriteInlineObject* trimArtist = nullptr;
    uint64_t fontRevision = 0;
    ULONGLONG resourceReleaseAt = 0;

    float dip(int px) const { return surface.dip(px); }
    std::size_t itemCount() const { return queue ? queue->items.size() : 0; }
    int currentIndex() const { return queue ? queue->currentIndex : -1; }

    D2D1_RECT_F listRect() const {
        return D2D1::RectF(kPaddingX, kListTopDip,
                           kWidthDip - kPaddingX - kScrollBarReserveDip,
                           kHeightDip - kListBottomInsetDip);
    }

    D2D1_RECT_F locateButtonRect() const {
        const float right = kWidthDip - kPaddingX;
        const float cy = kHeaderHeightDip * 0.5f;
        return D2D1::RectF(right - kLocateBtnSizeDip, cy - kLocateBtnSizeDip * 0.5f,
                           right, cy + kLocateBtnSizeDip * 0.5f);
    }

    float maxScroll() const {
        const auto list = listRect();
        const float viewH = std::max(0.0f, list.bottom - list.top);
        const float contentH = static_cast<float>(itemCount()) * kRowHeightDip;
        return std::max(0.0f, contentH - viewH);
    }

    float scrollForIndex(int index) const {
        const std::size_t count = itemCount();
        if (index < 0 || count == 0)
            return 0.0f;
        const auto list = listRect();
        const float viewH = std::max(0.0f, list.bottom - list.top);
        const float center = (static_cast<float>(index) + 0.5f) * kRowHeightDip;
        return std::clamp(center - viewH * 0.5f, 0.0f, maxScroll());
    }

    struct ScrollBar {
        D2D1_RECT_F track{};
        D2D1_RECT_F thumb{};
        D2D1_RECT_F hit{};
        float max = 0.0f;
    };

    ScrollBar scrollBar() const {
        ScrollBar bar;
        bar.max = maxScroll();
        if (bar.max <= 0.0f)
            return bar;
        const auto list = listRect();
        const float viewH = std::max(0.0f, list.bottom - list.top);
        const float contentH = static_cast<float>(itemCount()) * kRowHeightDip;
        const float trackTop = list.top + 2.0f;
        const float trackBottom = std::max(trackTop, list.bottom - 2.0f);
        const float trackH = trackBottom - trackTop;
        const float thumbH = std::clamp(trackH * (viewH / contentH), kScrollBarMinThumbDip, trackH);
        const float usable = std::max(0.0f, trackH - thumbH);
        const float ratio = std::clamp(scroll / bar.max, 0.0f, 1.0f);
        const float thumbTop = trackTop + ratio * usable;
        const float cx = list.right + 7.5f;
        bar.track = D2D1::RectF(cx - kScrollBarWidthDip * 0.5f, trackTop,
                                cx + kScrollBarWidthDip * 0.5f, trackBottom);
        bar.thumb = D2D1::RectF(cx - kScrollBarWidthDip * 0.5f, thumbTop,
                                cx + kScrollBarWidthDip * 0.5f, thumbTop + thumbH);
        bar.hit = D2D1::RectF(cx - kScrollBarHitWidthDip * 0.5f, trackTop,
                              cx + kScrollBarHitWidthDip * 0.5f, trackBottom);
        return bar;
    }

    float scrollFromPointer(const ScrollBar& bar, float yDip) const {
        if (bar.max <= 0.0f)
            return 0.0f;
        const float trackH = bar.track.bottom - bar.track.top;
        const float thumbH = bar.thumb.bottom - bar.thumb.top;
        const float usable = trackH - thumbH;
        if (usable <= 0.0f)
            return 0.0f;
        return std::clamp((yDip - scrollDragGrabOffset - bar.track.top) / usable, 0.0f, 1.0f) *
               bar.max;
    }

    bool locateEnabled() const {
        return maxScroll() > 0.0f && currentIndex() >= 0 &&
               static_cast<std::size_t>(currentIndex()) < itemCount();
    }

    float currentSpringOffset() const {
        const float maxS = maxScroll();
        if (!scrollAnimating)
            return std::clamp(scroll, 0.0f, maxS);
        const float elapsed =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - scrollStarted)
                .count();
        const float disp = scrollFrom - scrollTo;
        return std::clamp(
            scrollTo + (disp + (scrollSpeed + scrollFrequency * disp) * elapsed) *
                           std::exp(-scrollFrequency * elapsed),
            0.0f, maxS);
    }

    float currentSpringVelocity() const {
        if (!scrollAnimating)
            return 0.0f;
        const float elapsed =
            std::chrono::duration<float>(std::chrono::steady_clock::now() - scrollStarted)
                .count();
        const float disp = scrollFrom - scrollTo;
        return (scrollSpeed - scrollFrequency * (scrollSpeed + scrollFrequency * disp) * elapsed) *
               std::exp(-scrollFrequency * elapsed);
    }

    void stopScrollFrames() {
        if (!scrollFramesRunning)
            return;
        scrollFrames.stop();
        scrollFramesRunning = false;
        MSG message{};
        while (hwnd && PeekMessageW(&message, hwnd, kScrollFrameMessage,
                                    kScrollFrameMessage, PM_REMOVE)) {
        }
    }

    double queryFrameIntervalMs() {
        if (scrollFrameIntervalMs > 0.0)
            return scrollFrameIntervalMs;
        double hz = 60.0;
        if (hwnd)
            hz = taskbar_detail::queryDisplayRefreshHz(
                MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST));
        scrollFrameIntervalMs = 1000.0 / std::max(24.0, hz);
        return scrollFrameIntervalMs;
    }

    void setScrollImmediate(float pos) {
        scrollAnimating = false;
        stopScrollFrames();
        const float clamped = std::clamp(pos, 0.0f, maxScroll());
        scroll = scrollFrom = scrollTo = clamped;
        scrollSpeed = 0.0f;
    }

    void startScrollFrames() {
        if (!hwnd || !visible) {
            setScrollImmediate(scrollTo);
            return;
        }
        const double intervalMs = queryFrameIntervalMs();
        if (scrollFramesRunning) {
            scrollFrames.setSchedule(intervalMs, true);
            return;
        }
        scrollFramesRunning =
            scrollFrames.start(hwnd, kScrollFrameMessage, intervalMs, true);
        if (!scrollFramesRunning)
            setScrollImmediate(scrollTo);
    }

    void refreshHoverFromCursor() {
        if (!hwnd || !visible || scrollDragging)
            return;
        POINT pt{};
        if (!GetCursorPos(&pt) || !ScreenToClient(hwnd, &pt))
            return;
        const float x = dip(pt.x);
        const float y = dip(pt.y);
        RECT rc{};
        if (!GetClientRect(hwnd, &rc) || pt.x < 0 || pt.y < 0 || pt.x >= rc.right ||
            pt.y >= rc.bottom) {
            hoverLocate = false;
            hoverScrollBar = false;
            hoverRow = -1;
            return;
        }
        const auto bar = scrollBar();
        hoverLocate = locateEnabled() && containsRect(locateButtonRect(), x, y);
        hoverScrollBar = bar.max > 0.0f && containsRect(bar.hit, x, y);
        hoverRow = (hoverLocate || hoverScrollBar) ? -1 : rowAt(x, y);
    }

    void scrollBy(float delta) {
        const float maxS = maxScroll();
        if (maxS <= 0.0f || std::fabs(delta) < 0.01f)
            return;
        BOOL animEnabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animEnabled, 0);
        const float position = currentSpringOffset();
        const float base =
            (scrollAnimating && delta * (scrollTo - position) > 0.0f) ? scrollTo : position;
        const float next = std::clamp(base + delta, 0.0f, maxS);
        if (std::fabs(next - position) < 0.01f && !scrollAnimating)
            return;
        if (!animEnabled || !visible || !hwnd) {
            setScrollImmediate(next);
            refreshHoverFromCursor();
            if (visible)
                render();
            return;
        }
        const float curVel = currentSpringVelocity();
        scrollFrequency = kWheelScrollFrequency;
        scrollFrom = position;
        scrollTo = next;
        scrollSpeed = (delta * curVel < 0.0f) ? 0.0f : curVel;
        const float maxSpeed = scrollFrequency * std::fabs(scrollTo - scrollFrom);
        scrollSpeed = std::clamp(scrollSpeed, -maxSpeed, maxSpeed);
        scrollStarted = std::chrono::steady_clock::now();
        scrollAnimating = true;
        scroll = position;
        startScrollFrames();
        refreshHoverFromCursor();
        render();
    }

    void scrollToTarget(float target, float frequency) {
        const float maxS = maxScroll();
        const float clamped = std::clamp(target, 0.0f, maxS);
        BOOL animEnabled = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animEnabled, 0);
        const float position = currentSpringOffset();
        if (scrollAnimating && std::fabs(clamped - scrollTo) < 0.05f &&
            std::fabs(frequency - scrollFrequency) < 0.05f)
            return;
        if (std::fabs(clamped - position) < 0.05f && !scrollAnimating) {
            setScrollImmediate(clamped);
            return;
        }
        if (!animEnabled || !visible || !hwnd || frequency <= 0.0f) {
            setScrollImmediate(clamped);
            refreshHoverFromCursor();
            if (visible)
                render();
            return;
        }
        const float delta = clamped - position;
        const float curVel = currentSpringVelocity();
        scrollFrequency = frequency;
        scrollFrom = position;
        scrollTo = clamped;
        scrollSpeed = (delta * curVel < 0.0f) ? 0.0f : curVel;
        const float maxSpeed = scrollFrequency * std::fabs(scrollTo - scrollFrom);
        scrollSpeed = std::clamp(scrollSpeed, -maxSpeed, maxSpeed);
        scrollStarted = std::chrono::steady_clock::now();
        scrollAnimating = true;
        scroll = position;
        startScrollFrames();
        refreshHoverFromCursor();
        render();
    }

    bool advanceScroll() {
        if (!scrollAnimating)
            return false;
        const float maxS = maxScroll();
        if (maxS <= 0.0f) {
            setScrollImmediate(0.0f);
            refreshHoverFromCursor();
            return true;
        }
        const float pos = currentSpringOffset();
        const float vel = currentSpringVelocity();
        if (std::fabs(pos - scrollTo) < kScrollSettlePosDip &&
            std::fabs(vel) < kScrollSettleVelDipPerSec) {
            setScrollImmediate(scrollTo);
        } else {
            scroll = pos;
        }
        refreshHoverFromCursor();
        return true;
    }

    int rowAt(float xDip, float yDip) const {
        const auto list = listRect();
        if (!containsRect(list, xDip, yDip))
            return -1;
        const float idx = std::floor((yDip - list.top + scroll) / kRowHeightDip);
        if (idx < 0.0f || idx >= static_cast<float>(itemCount()))
            return -1;
        return static_cast<int>(idx);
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

    void releaseResources() {
        cancelIdleRelease();
        surface.releaseResources();
    }

    void resetRenderDevice() {
        releaseResources();
        if (visible)
            render();
    }

    void releaseFormats() {
        releaseCom(trimTitle);
        releaseCom(trimTitleCurrent);
        releaseCom(trimArtist);
        releaseCom(fmtHeader);
        releaseCom(fmtTitle);
        releaseCom(fmtTitleCurrent);
        releaseCom(fmtArtist);
    }

    bool ensureFormats() {
        const auto rev = fluent::uiFontRevision();
        if (fmtHeader && fmtTitle && fmtTitleCurrent && fmtArtist && fontRevision == rev)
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
            !createFormat(fluent::font_sizes::mediaPopup::artist, DWRITE_FONT_WEIGHT_NORMAL,
                          DWRITE_TEXT_ALIGNMENT_LEADING, &fmtTitle, &trimTitle) ||
            !createFormat(fluent::font_sizes::mediaPopup::artist, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                          DWRITE_TEXT_ALIGNMENT_LEADING, &fmtTitleCurrent, &trimTitleCurrent) ||
            !createFormat(fluent::font_sizes::mediaPopup::source, DWRITE_FONT_WEIGHT_NORMAL,
                          DWRITE_TEXT_ALIGNMENT_TRAILING, &fmtArtist, &trimArtist)) {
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
        const auto& br = surface.brushes();
        const bool dark = surface.darkTheme();

        // 顶栏：标题 + 曲目数 + 右侧「定位当前」按钮
        std::wstring header = L"播放队列";
        if (itemCount() > 0)
            header += L" · " + std::to_wstring(itemCount());
        const float locateW = locateEnabled() ? (kLocateBtnSizeDip + 6.0f) : 0.0f;
        drawClippedText(rt, header, fmtHeader,
                        D2D1::RectF(kPaddingX, 0.0f, kWidthDip - kPaddingX - locateW,
                                    kHeaderHeightDip),
                        br.text);
        if (locateEnabled()) {
            const D2D1_RECT_F btn = locateButtonRect();
            if (hoverLocate || pressedLocate) {
                const D2D1_COLOR_F saved = br.stroke->GetColor();
                br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f,
                                                        pressedLocate ? 0.16f : 0.10f)
                                         : D2D1::ColorF(0.0f, 0.0f, 0.0f,
                                                        pressedLocate ? 0.12f : 0.07f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(btn, 12.0f, 12.0f), br.stroke);
                br.stroke->SetColor(saved);
            }
            const D2D1_POINT_2F c{(btn.left + btn.right) * 0.5f, (btn.top + btn.bottom) * 0.5f};
            drawLocateIcon(rt, c, 6.8f, br.text);
        }

        // 顶栏分隔线
        {
            const D2D1_COLOR_F saved = br.stroke->GetColor();
            br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.09f)
                                     : D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f));
            rt->DrawLine(D2D1::Point2F(kPaddingX, kHeaderHeightDip),
                         D2D1::Point2F(kWidthDip - kPaddingX, kHeaderHeightDip),
                         br.stroke, 0.8f);
            br.stroke->SetColor(saved);
        }

        const auto list = listRect();
        const std::size_t count = itemCount();
        if (count == 0) {
            DWRITE_TEXT_ALIGNMENT savedAlign = fmtArtist->GetTextAlignment();
            fmtArtist->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            drawClippedText(rt, L"当前播放队列为空", fmtArtist, list, br.secondary);
            fmtArtist->SetTextAlignment(savedAlign);
            surface.endDraw();
            return;
        }

        const float viewH = std::max(0.0f, list.bottom - list.top);
        const int first = std::max(0, static_cast<int>(std::floor(scroll / kRowHeightDip)));
        const int last = std::min(static_cast<int>(count) - 1,
                                  static_cast<int>(std::ceil((scroll + viewH) / kRowHeightDip)));
        const int curIdx = currentIndex();
        const float artistW = 86.0f;

        rt->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        for (int i = first; i <= last; ++i) {
            const auto& item = queue->items[static_cast<std::size_t>(i)];
            const float top = list.top + static_cast<float>(i) * kRowHeightDip - scroll;
            const D2D1_RECT_F row = D2D1::RectF(list.left, top, list.right, top + kRowHeightDip);
            const D2D1_RECT_F bg = D2D1::RectF(row.left, row.top + 1.5f, row.right,
                                               row.bottom - 1.5f);
            const bool isCurrent = i == curIdx;
            const bool hovered = i == hoverRow;
            const bool pressed = i == pressedRow;
            if (isCurrent) {
                const D2D1_COLOR_F saved = br.stroke->GetColor();
                br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f,
                                                        pressed ? 0.17f : hovered ? 0.21f : 0.13f)
                                         : D2D1::ColorF(0.0f, 0.0f, 0.0f,
                                                        pressed ? 0.11f : hovered ? 0.14f : 0.08f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(bg, kRowCornerDip, kRowCornerDip),
                                         br.stroke);
                br.stroke->SetColor(saved);
                // 左侧细竖指示条，配合主文字色加粗标题保证清晰可读。
                const D2D1_RECT_F bar = D2D1::RectF(bg.left + 4.0f, bg.top + 7.5f,
                                                    bg.left + 6.7f, bg.bottom - 7.5f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(bar, 1.35f, 1.35f), br.text);
            } else if (hovered || pressed) {
                const D2D1_COLOR_F saved = br.stroke->GetColor();
                br.stroke->SetColor(dark ? D2D1::ColorF(1.0f, 1.0f, 1.0f,
                                                        pressed ? 0.12f : 0.07f)
                                         : D2D1::ColorF(0.0f, 0.0f, 0.0f,
                                                        pressed ? 0.08f : 0.05f));
                rt->FillRoundedRectangle(D2D1::RoundedRect(bg, kRowCornerDip, kRowCornerDip),
                                         br.stroke);
                br.stroke->SetColor(saved);
            }
            const float leftInset = isCurrent ? 12.0f : 8.0f;
            const D2D1_RECT_F titleRect = D2D1::RectF(row.left + leftInset, row.top,
                                                      row.right - artistW - 10.0f, row.bottom);
            const D2D1_RECT_F artistRect = D2D1::RectF(row.right - artistW - 4.0f, row.top,
                                                       row.right - 6.0f, row.bottom);
            drawClippedText(rt, item.title, isCurrent ? fmtTitleCurrent : fmtTitle, titleRect,
                            br.text);
            drawClippedText(rt, item.artist, fmtArtist, artistRect, br.secondary);
        }
        rt->PopAxisAlignedClip();

        // 滚动条
        const ScrollBar bar = scrollBar();
        if (bar.max > 0.0f) {
            const float cx = (bar.thumb.left + bar.thumb.right) * 0.5f;
            const bool active = hoverScrollBar || scrollDragging;
            const float halfW = active ? 2.5f : 1.5f;
            const D2D1_COLOR_F saved = br.secondary->GetColor();
            if (active) {
                D2D1_COLOR_F trackC = saved;
                trackC.a *= 0.16f;
                br.secondary->SetColor(trackC);
                rt->FillRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(cx - halfW, bar.track.top,
                                                  cx + halfW, bar.track.bottom),
                                      halfW, halfW),
                    br.secondary);
            }
            D2D1_COLOR_F thumbC = saved;
            thumbC.a *= scrollDragging ? 0.90f : (hoverScrollBar ? 0.72f : 0.48f);
            br.secondary->SetColor(thumbC);
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(cx - halfW, bar.thumb.top,
                                              cx + halfW, bar.thumb.bottom),
                                  halfW, halfW),
                br.secondary);
            br.secondary->SetColor(saved);
        }

        surface.endDraw();
    }

    void syncMonitorDpi(HMONITOR monitor) {
        if (!monitor)
            return;
        UINT dpiX = 96;
        UINT dpiY = 96;
        if (SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX != 0)
            surface.setDpi(dpiX);
    }

    SIZE popupPixelSize() const {
        const float s = surface.scale();
        return SIZE{static_cast<LONG>(std::lround(kWidthDip * s)),
                    static_cast<LONG>(std::lround(kHeightDip * s))};
    }

    void prepareScrollForShow(bool wasVisible) {
        scrollFrameIntervalMs = 0.0;
        visible = true;
        if (!wasVisible)
            setScrollImmediate(scrollForIndex(currentIndex()));
        else if (scrollAnimating)
            scrollTo = std::clamp(scrollTo, 0.0f, maxScroll());
        else
            setScrollImmediate(std::clamp(scroll, 0.0f, maxScroll()));
    }

    void showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
        if (!hwnd)
            return;
        cancelIdleRelease();
        KillTimer(hwnd, kHideTimer);
        syncMonitorDpi(MonitorFromRect(&anchorRect, MONITOR_DEFAULTTONEAREST));
        surface.syncBackdrop(hwnd);
        const SIZE popup = popupPixelSize();
        const POINT pt = anchored_popup::placeNear(
            anchorRect, verticalTaskbar, popupOnRight, popup,
            static_cast<int>(std::lround(static_cast<float>(kPopupGapPx) * surface.scale())));
        const bool wasVisible = visible;
        prepareScrollForShow(wasVisible);
        SetWindowPos(hwnd, HWND_TOPMOST, pt.x, pt.y, popup.cx, popup.cy,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        render();
        if (!wasVisible)
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    }

    void showAtPoint(POINT screenPt) {
        if (!hwnd)
            return;
        cancelIdleRelease();
        KillTimer(hwnd, kHideTimer);
        HMONITOR monitor = MonitorFromPoint(screenPt, MONITOR_DEFAULTTONEAREST);
        syncMonitorDpi(monitor);
        surface.syncBackdrop(hwnd);
        const SIZE popup = popupPixelSize();
        RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        if (monitor) {
            MONITORINFO info{};
            info.cbSize = sizeof(info);
            if (GetMonitorInfoW(monitor, &info))
                work = info.rcWork;
        }
        const int popupW = static_cast<int>(popup.cx);
        const int popupH = static_cast<int>(popup.cy);
        const int x = std::clamp(static_cast<int>(screenPt.x) - popupW / 2,
                                 static_cast<int>(work.left),
                                 std::max(static_cast<int>(work.left),
                                          static_cast<int>(work.right) - popupW));
        const int y = std::clamp(static_cast<int>(screenPt.y) - popupH / 2,
                                 static_cast<int>(work.top),
                                 std::max(static_cast<int>(work.top),
                                          static_cast<int>(work.bottom) - popupH));
        const bool wasVisible = visible;
        prepareScrollForShow(wasVisible);
        anchorHover = false;
        hoverRow = -1;
        hoverLocate = false;
        hoverScrollBar = false;
        SetWindowPos(hwnd, HWND_TOPMOST, x, y, popup.cx, popup.cy,
                     SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        POINT nowCursor{};
        const RECT popupRect{x, y, x + popupW, y + popupH};
        const bool inside = GetCursorPos(&nowCursor) && PtInRect(&popupRect, nowCursor);
        if (inside) {
            popupHover = true;
            const float lx = dip(nowCursor.x - x);
            const float ly = dip(nowCursor.y - y);
            const auto bar = scrollBar();
            hoverLocate = locateEnabled() && containsRect(locateButtonRect(), lx, ly);
            hoverScrollBar = bar.max > 0.0f && containsRect(bar.hit, lx, ly);
            hoverRow = (hoverLocate || hoverScrollBar) ? -1 : rowAt(lx, ly);
            trackLeave();
        } else {
            popupHover = false;
            trackingLeave = false;
        }
        render();
        if (!wasVisible)
            ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        if (!inside)
            SetTimer(hwnd, kHideTimer, kMenuOpenGraceMs, nullptr);
    }

    void hide() {
        if (!hwnd) {
            scrollAnimating = false;
            stopScrollFrames();
            visible = false;
            return;
        }
        KillTimer(hwnd, kHideTimer);
        scrollAnimating = false;
        stopScrollFrames();
        hoverRow = -1;
        pressedRow = -1;
        hoverLocate = false;
        pressedLocate = false;
        hoverScrollBar = false;
        if (scrollDragging) {
            scrollDragging = false;
            if (GetCapture() == hwnd)
                ReleaseCapture();
        }
        popupHover = false;
        trackingLeave = false;
        if (!visible)
            return;
        visible = false;
        ShowWindow(hwnd, SW_HIDE);
        scheduleIdleRelease();
    }

    void scheduleHide() {
        if (!hwnd || !visible || anchorHover || popupHover || scrollDragging)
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
            scrollAnimating = false;
            stopScrollFrames();
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd = nullptr;
            return DefWindowProcW(h, msg, wp, lp);
        case kScrollFrameMessage:
            scrollFrames.acknowledge();
            if (!scrollFramesRunning || !visible || scrollDragging) {
                scrollAnimating = false;
                stopScrollFrames();
                return 0;
            }
            if (advanceScroll())
                render();
            return 0;
        case WM_TIMER:
            if (wp == kHideTimer) {
                KillTimer(h, kHideTimer);
                if (!anchorHover && !popupHover && !scrollDragging)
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
                    const float x = dip(pt.x);
                    const float y = dip(pt.y);
                    const auto bar = scrollBar();
                    if ((locateEnabled() && containsRect(locateButtonRect(), x, y)) ||
                        (bar.max > 0.0f && containsRect(bar.hit, x, y)) ||
                        rowAt(x, y) >= 0) {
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
            const float x = dip(GET_X_LPARAM(lp));
            const float y = dip(GET_Y_LPARAM(lp));
            if (scrollDragging) {
                setScrollImmediate(scrollFromPointer(scrollBar(), y));
                render();
                return 0;
            }
            const auto bar = scrollBar();
            const bool nextLocate = locateEnabled() && containsRect(locateButtonRect(), x, y);
            const bool nextBar = bar.max > 0.0f && containsRect(bar.hit, x, y);
            const int nextRow = (nextLocate || nextBar) ? -1 : rowAt(x, y);
            if (nextLocate != hoverLocate || nextBar != hoverScrollBar || nextRow != hoverRow) {
                hoverLocate = nextLocate;
                hoverScrollBar = nextBar;
                hoverRow = nextRow;
                render();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            trackingLeave = false;
            popupHover = false;
            hoverRow = -1;
            hoverLocate = false;
            hoverScrollBar = false;
            if (visible)
                render();
            scheduleHide();
            return 0;
        case WM_LBUTTONDOWN: {
            const float x = dip(GET_X_LPARAM(lp));
            const float y = dip(GET_Y_LPARAM(lp));
            const auto bar = scrollBar();
            if (bar.max > 0.0f && containsRect(bar.hit, x, y)) {
                scrollDragging = true;
                if (y >= bar.thumb.top && y <= bar.thumb.bottom) {
                    scrollDragGrabOffset = y - bar.thumb.top;
                    setScrollImmediate(scroll);
                } else {
                    scrollDragGrabOffset = (bar.thumb.bottom - bar.thumb.top) * 0.5f;
                    setScrollImmediate(scrollFromPointer(bar, y));
                }
                SetCapture(h);
                render();
                return 0;
            }
            if (locateEnabled() && containsRect(locateButtonRect(), x, y)) {
                pressedLocate = true;
                SetCapture(h);
                render();
                return 0;
            }
            const int row = rowAt(x, y);
            if (row >= 0) {
                pressedRow = row;
                SetCapture(h);
                render();
                return 0;
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            const float x = dip(GET_X_LPARAM(lp));
            const float y = dip(GET_Y_LPARAM(lp));
            if (scrollDragging) {
                scrollDragging = false;
                if (GetCapture() == h)
                    ReleaseCapture();
                render();
                scheduleHide();
                return 0;
            }
            if (pressedLocate) {
                pressedLocate = false;
                if (GetCapture() == h)
                    ReleaseCapture();
                if (locateEnabled() && containsRect(locateButtonRect(), x, y)) {
                    scrollToTarget(scrollForIndex(currentIndex()), kLocateScrollFrequency);
                    return 0;
                }
                render();
                return 0;
            }
            if (pressedRow >= 0) {
                const int row = pressedRow;
                pressedRow = -1;
                if (GetCapture() == h)
                    ReleaseCapture();
                render();
                if (row == rowAt(x, y) && onPlayAtIndex &&
                    static_cast<std::size_t>(row) < itemCount())
                    onPlayAtIndex(sessionGeneration, row);
                return 0;
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            const int delta = GET_WHEEL_DELTA_WPARAM(wp);
            scrollBy(-static_cast<float>(delta) / WHEEL_DELTA * kRowHeightDip * kWheelNotchRows);
            return 0;
        }
        case WM_CAPTURECHANGED:
            scrollDragging = false;
            pressedLocate = false;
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
            scrollFrameIntervalMs = 0.0;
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

QueuePopup::QueuePopup() : impl_(std::make_unique<Impl>()) {}

QueuePopup::~QueuePopup() {
    destroy();
}

bool QueuePopup::create(HINSTANCE inst) {
    if (impl_->hwnd)
        return true;
    impl_->hwnd = anchored_popup::createWindow(inst, kWndClassName,
                                               anchored_popup::windowProc<Impl>, impl_.get());
    if (!impl_->hwnd)
        return false;
    const UINT dpi = GetDpiForWindow(impl_->hwnd);
    impl_->surface.setDpi(dpi != 0 ? dpi : GetDpiForSystem());
    if (!impl_->surface.syncBackdrop(impl_->hwnd))
        runtime_log::writef(L"[queue-popup] native Acrylic unavailable, using fallback surface");
    if (!impl_->surface.initialize()) {
        runtime_log::writef(L"[queue-popup] renderer initialization failed");
        destroy();
        return false;
    }
    return true;
}

void QueuePopup::destroy() {
    if (!impl_)
        return;
    impl_->hide();
    if (impl_->hwnd) {
        DestroyWindow(impl_->hwnd);
        impl_->hwnd = nullptr;
    }
    impl_->releaseFormats();
    impl_->surface.releaseAll();
}

void QueuePopup::setQueue(uint64_t sessionGeneration, std::shared_ptr<const MediaQueueState> queue) {
    if (!impl_)
        return;
    const bool sameQueue = queue && impl_->queue ? *queue == *impl_->queue : queue == impl_->queue;
    if (impl_->sessionGeneration == sessionGeneration && sameQueue)
        return;
    const bool wasEmpty = impl_->itemCount() == 0;
    impl_->sessionGeneration = sessionGeneration;
    impl_->queue = std::move(queue);
    if (wasEmpty && impl_->visible) {
        impl_->setScrollImmediate(impl_->scrollForIndex(impl_->currentIndex()));
    } else {
        const float maxS = impl_->maxScroll();
        if (maxS <= 0.0f) {
            impl_->setScrollImmediate(0.0f);
        } else if (impl_->scrollAnimating) {
            impl_->scrollTo = std::clamp(impl_->scrollTo, 0.0f, maxS);
            impl_->scroll = std::clamp(impl_->scroll, 0.0f, maxS);
        } else {
            impl_->setScrollImmediate(std::clamp(impl_->scroll, 0.0f, maxS));
        }
    }
    if (impl_->visible)
        impl_->render();
}

void QueuePopup::setCallback(std::function<void(uint64_t, int)> cb) {
    if (impl_)
        impl_->onPlayAtIndex = std::move(cb);
}

void QueuePopup::showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight) {
    if (impl_)
        impl_->showNear(anchorRect, verticalTaskbar, popupOnRight);
}

void QueuePopup::showAtPoint(POINT screenPt) {
    if (impl_)
        impl_->showAtPoint(screenPt);
}

void QueuePopup::hide() {
    if (impl_)
        impl_->hide();
}

bool QueuePopup::isVisible() const {
    return impl_ && impl_->visible;
}

bool QueuePopup::holdsPointer(POINT screenPoint) const {
    return impl_ && impl_->visible && anchored_popup::holdsPointer(impl_->hwnd, screenPoint);
}

void QueuePopup::onAnchorEnter() {
    if (!impl_)
        return;
    impl_->anchorHover = true;
    if (impl_->hwnd)
        KillTimer(impl_->hwnd, kHideTimer);
}

void QueuePopup::onAnchorLeave() {
    if (!impl_ || !impl_->anchorHover)
        return;
    impl_->anchorHover = false;
    impl_->scheduleHide();
}

void QueuePopup::resetRenderDevice() {
    if (impl_)
        impl_->resetRenderDevice();
}
