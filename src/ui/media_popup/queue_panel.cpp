#include "ui/media_popup/queue_panel.h"

#include <algorithm>
#include <cmath>

namespace media_popup_detail {
namespace {
constexpr float kPanelTopDip = 44.0f;
constexpr float kPanelBottomGapDip = 6.0f;
constexpr float kHorizontalPaddingDip = 20.0f;
constexpr float kScrollBarReserveDip = 12.0f;
constexpr float kScrollBarWidthDip = 3.0f;
constexpr float kScrollBarHitWidthDip = 14.0f;
constexpr float kScrollBarMinThumbDip = 22.0f;
constexpr float kLocateBtnSizeDip = 26.0f;
constexpr float kLocateBtnInsetDip = 6.0f;
} // namespace

QueuePanelLayout queuePanelLayout(float width, float controlsTop) {
    QueuePanelLayout layout;
    const float bottom = std::max(kPanelTopDip, controlsTop - kPanelBottomGapDip);
    // 右侧固定预留滚动条槽位，避免滚动条出现/加宽时列表文字抖动或被遮挡。
    layout.list = D2D1::RectF(
        kHorizontalPaddingDip, kPanelTopDip,
        std::max(kHorizontalPaddingDip, width - kHorizontalPaddingDip - kScrollBarReserveDip),
        bottom);
    layout.viewHeight = std::max(0.0f, layout.list.bottom - layout.list.top);
    return layout;
}

D2D1_RECT_F queueRowRect(const QueuePanelLayout& layout, std::size_t index, float scroll) {
    const float top = layout.list.top + kQueueRowHeightDip * static_cast<float>(index) - scroll;
    return D2D1::RectF(layout.list.left, top, layout.list.right, top + kQueueRowHeightDip);
}

int queueRowAt(const QueuePanelLayout& layout, std::size_t count, float x, float localY,
               float scroll) {
    const auto& list = layout.list;
    if (x < list.left || x > list.right || localY < list.top || localY >= list.bottom)
        return -1;
    const float index = std::floor((localY - list.top + scroll) / kQueueRowHeightDip);
    if (index < 0.0f || index >= static_cast<float>(count))
        return -1;
    return static_cast<int>(index);
}

float queueMaxScroll(const QueuePanelLayout& layout, std::size_t count) {
    const float contentH = static_cast<float>(count) * kQueueRowHeightDip;
    return std::max(0.0f, contentH - layout.viewHeight);
}

float queueScrollForIndex(const QueuePanelLayout& layout, std::size_t count, int index) {
    if (index < 0 || count == 0)
        return 0.0f;
    const float rowCenter = (static_cast<float>(index) + 0.5f) * kQueueRowHeightDip;
    const float target = rowCenter - layout.viewHeight * 0.5f;
    return std::clamp(target, 0.0f, queueMaxScroll(layout, count));
}

QueueScrollBarLayout queueScrollBarLayout(const QueuePanelLayout& layout, std::size_t count,
                                          float scroll) {
    QueueScrollBarLayout bar;
    bar.maxScroll = queueMaxScroll(layout, count);
    if (bar.maxScroll <= 0.0f || layout.viewHeight <= 0.0f)
        return bar;
    const float contentH = static_cast<float>(count) * kQueueRowHeightDip;
    const float trackTop = layout.list.top + 2.0f;
    const float trackBottom = std::max(trackTop, layout.list.bottom - 2.0f);
    const float trackH = trackBottom - trackTop;
    const float thumbH = std::clamp(trackH * (layout.viewHeight / contentH),
                                    kScrollBarMinThumbDip, trackH);
    const float usable = std::max(0.0f, trackH - thumbH);
    const float ratio = std::clamp(scroll / bar.maxScroll, 0.0f, 1.0f);
    const float thumbTop = trackTop + ratio * usable;
    const float trackCenterX = layout.list.right + 8.0f;
    bar.track = D2D1::RectF(trackCenterX - kScrollBarWidthDip * 0.5f, trackTop,
                            trackCenterX + kScrollBarWidthDip * 0.5f, trackBottom);
    bar.thumb = D2D1::RectF(trackCenterX - kScrollBarWidthDip * 0.5f, thumbTop,
                            trackCenterX + kScrollBarWidthDip * 0.5f, thumbTop + thumbH);
    bar.hit = D2D1::RectF(trackCenterX - kScrollBarHitWidthDip * 0.5f, trackTop,
                          trackCenterX + kScrollBarHitWidthDip * 0.5f, trackBottom);
    return bar;
}

float queueScrollFromPointer(const QueueScrollBarLayout& bar, float localY, float grabOffset) {
    if (bar.maxScroll <= 0.0f)
        return 0.0f;
    const float trackH = bar.track.bottom - bar.track.top;
    const float thumbH = bar.thumb.bottom - bar.thumb.top;
    const float usable = trackH - thumbH;
    if (usable <= 0.0f)
        return 0.0f;
    const float ratio = std::clamp((localY - grabOffset - bar.track.top) / usable, 0.0f, 1.0f);
    return ratio * bar.maxScroll;
}

bool isQueueCurrentVisible(const QueuePanelLayout& layout, std::size_t count, int currentIndex,
                           float scroll) {
    if (currentIndex < 0 || static_cast<std::size_t>(currentIndex) >= count)
        return true;
    const D2D1_RECT_F row = queueRowRect(layout, static_cast<std::size_t>(currentIndex), scroll);
    return row.top >= layout.list.top - 2.0f && row.bottom <= layout.list.bottom + 2.0f;
}

D2D1_RECT_F queueLocateButtonRect(const QueuePanelLayout& layout) {
    const float right = layout.list.right - kLocateBtnInsetDip;
    const float bottom = layout.list.bottom - kLocateBtnInsetDip;
    return D2D1::RectF(right - kLocateBtnSizeDip, bottom - kLocateBtnSizeDip, right, bottom);
}
} // namespace media_popup_detail

namespace media_popup_paint {
namespace {
using namespace media_popup_detail;

constexpr float kTextInsetDip = 10.0f;
constexpr float kCurrentTextInsetDip = 13.0f;
constexpr float kRowCornerDip = 6.0f;
constexpr float kHeartLikedR = 0.95f;
constexpr float kHeartLikedG = 0.30f;
constexpr float kHeartLikedB = 0.40f;

void drawSingleLine(ID2D1DeviceContext* rt, const std::wstring& text, IDWriteTextFormat* fmt,
                    const D2D1_RECT_F& rect, ID2D1Brush* brush) {
    if (text.empty() || !fmt || !brush)
        return;
    rt->DrawTextW(text.c_str(), static_cast<UINT32>(text.size()), fmt, rect, brush,
                  D2D1_DRAW_TEXT_OPTIONS_CLIP | D2D1_DRAW_TEXT_OPTIONS_NO_SNAP);
}

void drawLocateIcon(ID2D1DeviceContext* rt, const D2D1_POINT_2F& center, float radius,
                    ID2D1Brush* brush) {
    if (!rt || !brush)
        return;
    // 简洁准星定位图标：外圆环 + 四向短刻度 + 实心中心点。
    rt->DrawEllipse(D2D1::Ellipse(center, radius * 0.62f, radius * 0.62f), brush, 1.3f);
    rt->FillEllipse(D2D1::Ellipse(center, 1.7f, 1.7f), brush);
    const float inner = radius * 0.62f;
    const float outer = radius * 0.98f;
    rt->DrawLine(D2D1::Point2F(center.x, center.y - outer),
                 D2D1::Point2F(center.x, center.y - inner), brush, 1.3f);
    rt->DrawLine(D2D1::Point2F(center.x, center.y + inner),
                 D2D1::Point2F(center.x, center.y + outer), brush, 1.3f);
    rt->DrawLine(D2D1::Point2F(center.x - outer, center.y),
                 D2D1::Point2F(center.x - inner, center.y), brush, 1.3f);
    rt->DrawLine(D2D1::Point2F(center.x + inner, center.y),
                 D2D1::Point2F(center.x + outer, center.y), brush, 1.3f);
}
} // namespace

void drawQueuePanel(const PagePaintContext& context, ID2D1DeviceContext* rt,
                    const QueuePanelPaint& panel) {
    auto* brushText = context.resources.brushText;
    auto* brushSecondary = context.resources.brushSecondary;
    auto* brushControl = context.resources.brushControl;
    auto* brushAccent = context.resources.brushAccent;
    const auto& list = panel.layout.list;
    if (!rt || !panel.fmtTitle || !panel.fmtArtist || !brushText || !brushSecondary ||
        list.bottom <= list.top)
        return;
    if (panel.items.empty()) {
        drawText(rt, L"当前播放队列为空", panel.fmtArtist, list, brushSecondary);
        return;
    }

    const bool lightSurface = usesBlackTextForControls(context, PopupPage::Media);
    const int first = std::max(0, static_cast<int>(std::floor(panel.scroll / kQueueRowHeightDip)));
    const int last = std::min(
        static_cast<int>(panel.items.size()) - 1,
        static_cast<int>(std::ceil((panel.scroll + panel.layout.viewHeight) / kQueueRowHeightDip)));

    rt->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    for (int i = first; i <= last; ++i) {
        const auto& item = panel.items[static_cast<std::size_t>(i)];
        const D2D1_RECT_F row = queueRowRect(panel.layout, static_cast<std::size_t>(i), panel.scroll);
        const bool isCurrent = i == panel.currentIndex;
        const bool hovered = i == panel.hoverRow;
        const bool pressed = i == panel.pressedRow;
        if (isCurrent && brushControl) {
            const D2D1_RECT_F bg = D2D1::RectF(row.left, row.top + 1.5f, row.right, row.bottom - 1.5f);
            const D2D1_COLOR_F saved = brushControl->GetColor();
            brushControl->SetColor(lightSurface ? D2D1::ColorF(1.0f, 1.0f, 1.0f, pressed ? 0.34f : hovered ? 0.42f : 0.30f)
                                                : D2D1::ColorF(1.0f, 1.0f, 1.0f, pressed ? 0.16f : hovered ? 0.20f : 0.13f));
            rt->FillRoundedRectangle(D2D1::RoundedRect(bg, kRowCornerDip, kRowCornerDip),
                                     brushControl);
            brushControl->SetColor(lightSurface ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.08f)
                                                : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
            rt->DrawRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(bg.left + 0.5f, bg.top + 0.5f, bg.right - 0.5f,
                                              bg.bottom - 0.5f),
                                  kRowCornerDip - 0.5f, kRowCornerDip - 0.5f),
                brushControl, 0.8f);
            brushControl->SetColor(saved);
            // 左侧细竖指示条，保持标题使用高对比度主文字色与加粗字重。
            ID2D1Brush* indicator = brushText;
            const D2D1_RECT_F bar = D2D1::RectF(bg.left + 4.5f, bg.top + 7.5f, bg.left + 7.2f,
                                                bg.bottom - 7.5f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(bar, 1.35f, 1.35f), indicator);
        } else if (hovered || pressed) {
            const D2D1_RECT_F bg = D2D1::RectF(row.left, row.top + 1.5f, row.right, row.bottom - 1.5f);
            drawAdaptiveControlSurface(context, rt, bg, kRowCornerDip, pressed, PopupPage::Media,
                                       hovered || pressed);
        }

        const float width = row.right - row.left;
        const float artistW = std::min(116.0f, width * 0.34f);
        const float leftInset = isCurrent ? kCurrentTextInsetDip : kTextInsetDip;
        const D2D1_RECT_F titleRect = D2D1::RectF(
            row.left + leftInset, row.top, row.right - artistW - 14.0f, row.bottom);
        const D2D1_RECT_F artistRect = D2D1::RectF(
            row.right - artistW - 8.0f, row.top, row.right - kTextInsetDip, row.bottom);
        IDWriteTextFormat* titleFmt = (isCurrent && panel.fmtTitleCurrent)
                                          ? panel.fmtTitleCurrent
                                          : panel.fmtTitle;
        drawSingleLine(rt, item.title, titleFmt, titleRect, brushText);
        drawSingleLine(rt, item.artist, panel.fmtArtist, artistRect, brushSecondary);
    }
    rt->PopAxisAlignedClip();

    // 滚动条（支持鼠标悬停加粗与拖拽）
    const QueueScrollBarLayout bar = queueScrollBarLayout(panel.layout, panel.items.size(),
                                                          panel.scroll);
    if (bar.maxScroll > 0.0f && brushSecondary) {
        const float cx = (bar.thumb.left + bar.thumb.right) * 0.5f;
        const bool active = panel.hoverScrollBar || panel.draggingScrollBar;
        const float halfW = active ? 2.5f : 1.5f;
        const D2D1_COLOR_F saved = brushSecondary->GetColor();
        if (active) {
            D2D1_COLOR_F trackColor = saved;
            trackColor.a *= 0.16f;
            brushSecondary->SetColor(trackColor);
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(cx - halfW, bar.track.top, cx + halfW,
                                              bar.track.bottom),
                                  halfW, halfW),
                brushSecondary);
        }
        D2D1_COLOR_F thumbColor = saved;
        thumbColor.a *= panel.draggingScrollBar ? 0.90f : (panel.hoverScrollBar ? 0.72f : 0.48f);
        brushSecondary->SetColor(thumbColor);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(cx - halfW, bar.thumb.top, cx + halfW,
                                          bar.thumb.bottom),
                              halfW, halfW),
            brushSecondary);
        brushSecondary->SetColor(saved);
    }

    // 回到正在播放歌曲的浮动定位按钮（仅当当前曲目滚动出可视区时显示）
    if (panel.showLocateButton && brushControl) {
        const D2D1_RECT_F btn = queueLocateButtonRect(panel.layout);
        const D2D1_COLOR_F saved = brushControl->GetColor();
        brushControl->SetColor(lightSurface
                                   ? D2D1::ColorF(1.0f, 1.0f, 1.0f,
                                                  panel.pressedLocateButton ? 0.72f : panel.hoverLocateButton ? 0.88f : 0.78f)
                                   : D2D1::ColorF(0.14f, 0.15f, 0.18f,
                                                  panel.pressedLocateButton ? 0.80f : panel.hoverLocateButton ? 0.92f : 0.82f));
        rt->FillRoundedRectangle(D2D1::RoundedRect(btn, 13.0f, 13.0f), brushControl);
        brushControl->SetColor(lightSurface ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f)
                                            : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f));
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(btn.left + 0.5f, btn.top + 0.5f, btn.right - 0.5f,
                                          btn.bottom - 0.5f),
                              12.5f, 12.5f),
            brushControl, 0.85f);
        brushControl->SetColor(saved);
        (void)brushAccent;
        const D2D1_POINT_2F center{(btn.left + btn.right) * 0.5f, (btn.top + btn.bottom) * 0.5f};
        drawLocateIcon(rt, center, 7.2f, brushText);
    }
}

void drawQueueButton(const PagePaintContext& context, ID2D1DeviceContext* rt,
                     const D2D1_RECT_F& rect, bool enabled, bool active, bool hovered,
                     bool pressed) {
    if (!rt)
        return;
    if (hovered || pressed || active)
        drawAdaptiveControlSurface(context, rt, rect, 18.0f, pressed || active, PopupPage::Media,
                                   hovered || pressed || active);
    // 激活态使用主文字色而非低对比度主题色，保证在任意专辑背景下清晰可读。
    ID2D1Brush* brush = enabled ? context.resources.brushText : context.resources.brushDisabled;
    const D2D1_POINT_2F center{(rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f};
    media_control::drawQueue(rt, center, 8.0f, brush, active);
}

void drawHeartButton(const PagePaintContext& context, ID2D1DeviceContext* rt,
                     const D2D1_RECT_F& rect, bool enabled, bool liked, bool hovered,
                     bool pressed) {
    if (!rt)
        return;
    if (hovered || pressed)
        drawAdaptiveControlSurface(context, rt, rect, 18.0f, pressed, PopupPage::Media);
    const D2D1_POINT_2F center{(rect.left + rect.right) * 0.5f, (rect.top + rect.bottom) * 0.5f};
    if (liked && enabled && context.resources.brushText) {
        const D2D1_COLOR_F saved = context.resources.brushText->GetColor();
        context.resources.brushText->SetColor(
            D2D1::ColorF(kHeartLikedR, kHeartLikedG, kHeartLikedB, 1.0f));
        media_control::drawHeart(rt, context.resources.controlGeometry, center, 8.0f,
                                 context.resources.brushText, true);
        context.resources.brushText->SetColor(saved);
        return;
    }
    ID2D1Brush* brush = enabled ? context.resources.brushText : context.resources.brushDisabled;
    media_control::drawHeart(rt, context.resources.controlGeometry, center, 8.0f, brush, false);
}
} // namespace media_popup_paint
