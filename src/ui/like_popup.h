#pragma once

#include "ui/lyric_window.h"

#include <cstdint>
#include <functional>
#include <memory>

#include <windows.h>

// 点击爱心按钮且存在多个收藏目标时弹出的独立轻量浮窗。
// 与 VolumePopup / ProgressPopup / QueuePopup 同源，复用 anchored_popup 外壳
// （原生 Acrylic 与自绘回退底板），运行在调用方专属 UI 线程，仅消费只读按值快照。
class LikePopup {
public:
    LikePopup();
    ~LikePopup();

    LikePopup(const LikePopup&) = delete;
    LikePopup& operator=(const LikePopup&) = delete;

    bool create(HINSTANCE inst);
    void destroy();

    void setTargets(uint64_t sessionGeneration,
                    std::shared_ptr<const MediaLikeTargets> targets);
    // 点击任意可用收藏目标后上报（sessionGeneration, index）
    void setCallback(std::function<void(uint64_t, int)> cb);

    // 横向锚点显示在按钮上方/下方；侧边任务栏贴任务栏左右显示并垂直居中
    void showNear(const RECT& anchorRect, bool verticalTaskbar, bool popupOnRight);
    void hide();
    bool isVisible() const;
    // 浮窗可见且光标位于浮窗上，或浮窗正持有鼠标捕获。
    bool holdsPointer(POINT screenPoint) const;

    // 锚点（爱心按钮）悬停状态，配合浮窗自身悬停决定延迟隐藏
    void onAnchorEnter();
    void onAnchorLeave();
    void resetRenderDevice();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
