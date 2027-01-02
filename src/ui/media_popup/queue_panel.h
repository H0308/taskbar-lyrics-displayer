#pragma once

#include "ui/media_popup/page_painter.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <cstddef>
#include <span>

// 媒体卡片播放队列面板（仅在扩展协议声明支持 queue 能力时可用）。
// 面板覆盖来源行与播放按钮之间的区域，与歌词面板、音量面板互斥；
// 坐标均为卡片局部 DIP（不含 cardOriginDip），不保存宿主指针。
namespace media_popup_detail {
inline constexpr float kQueueRowHeightDip = 32.0f;

struct QueuePanelLayout {
    D2D1_RECT_F list{};
    float viewHeight = 0.0f;
};

struct QueueScrollBarLayout {
    D2D1_RECT_F track{};
    D2D1_RECT_F thumb{};
    D2D1_RECT_F hit{};
    float maxScroll = 0.0f;
};

QueuePanelLayout queuePanelLayout(float width, float controlsTop);
D2D1_RECT_F queueRowRect(const QueuePanelLayout& layout, std::size_t index, float scroll);
int queueRowAt(const QueuePanelLayout& layout, std::size_t count, float x, float localY,
               float scroll);
float queueMaxScroll(const QueuePanelLayout& layout, std::size_t count);
float queueScrollForIndex(const QueuePanelLayout& layout, std::size_t count, int index);
QueueScrollBarLayout queueScrollBarLayout(const QueuePanelLayout& layout, std::size_t count,
                                          float scroll);
float queueScrollFromPointer(const QueueScrollBarLayout& bar, float localY, float grabOffset);
// 正在播放的曲目是否完全位于当前可视区。
bool isQueueCurrentVisible(const QueuePanelLayout& layout, std::size_t count, int currentIndex,
                           float scroll);
// 回到正在播放歌曲的浮动定位按钮（仅在当前曲目离开可视区时展示）。
D2D1_RECT_F queueLocateButtonRect(const QueuePanelLayout& layout);
} // namespace media_popup_detail

namespace media_popup_paint {
struct QueuePanelPaint {
    const media_popup_detail::QueuePanelLayout& layout;
    std::span<const MediaQueueItem> items;
    IDWriteTextFormat* fmtTitle;
    IDWriteTextFormat* fmtTitleCurrent;
    IDWriteTextFormat* fmtArtist;
    float scroll;
    int currentIndex;
    int hoverRow;
    int pressedRow;
    bool hoverScrollBar;
    bool draggingScrollBar;
    bool showLocateButton;
    bool hoverLocateButton;
    bool pressedLocateButton;
};

void drawQueuePanel(const PagePaintContext& context, ID2D1DeviceContext* rt,
                    const QueuePanelPaint& panel);
void drawQueueButton(const PagePaintContext& context, ID2D1DeviceContext* rt,
                     const D2D1_RECT_F& rect, bool enabled, bool active, bool hovered,
                     bool pressed);
void drawHeartButton(const PagePaintContext& context, ID2D1DeviceContext* rt,
                     const D2D1_RECT_F& rect, bool enabled, bool liked, bool hovered,
                     bool pressed);
} // namespace media_popup_paint
