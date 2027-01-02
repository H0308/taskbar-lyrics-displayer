#pragma once

#include "ui/lyric_window.h"

#include <cstdint>
#include <functional>
#include <memory>

#include <windows.h>

// 任务栏内嵌、竖向、沉浸与 Dock 控件点击队列按钮时弹出的独立轻量播放队列浮窗。
// 与 VolumePopup / ProgressPopup 同源，复用 anchored_popup 外壳（原生 Acrylic 与自绘回退），
// 运行在宿主专属 UI 线程，仅消费只读按值快照并通过回调上报点选切歌。
class QueuePopup {
public:
    QueuePopup();
    ~QueuePopup();

    QueuePopup(const QueuePopup&) = delete;
    QueuePopup& operator=(const QueuePopup&) = delete;

    bool create(HINSTANCE inst);
    void destroy();

    void setQueue(uint64_t sessionGeneration, std::shared_ptr<const MediaQueueState> queue);
    // 点击队列中的任意曲目后上报（sessionGeneration, index）
    void setCallback(std::function<void(uint64_t, int)> cb);

    // 横向任务栏显示在锚点上方/下方；侧边任务栏贴着任务栏左右显示，并按锚点垂直居中
    void showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight);
    // 在指定屏幕坐标附近弹出（用于右键/托盘菜单触发）：尽量使光标直接落在浮窗内或紧邻边缘，
    // 并在未命中浮窗时保留充裕的宽限时长，避免指针尚未移入就自动关闭。
    void showAtPoint(POINT screenPt);
    void hide();
    bool isVisible() const;
    // 浮窗可见且光标位于浮窗上，或浮窗正持有鼠标捕获（拖动滚动条中）。
    bool holdsPointer(POINT screenPoint) const;

    // 锚点（队列按钮）悬停状态，配合浮窗自身悬停决定延迟隐藏
    void onAnchorEnter();
    void onAnchorLeave();
    void resetRenderDevice();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
