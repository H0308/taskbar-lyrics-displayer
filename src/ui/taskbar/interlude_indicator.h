#pragma once

#include "lyric/lyric_types.h"
#include "model/display_types.h"

#include <d2d1_1.h>

#include <cstdint>
#include <span>

namespace taskbar_detail {

struct InterludeInput {
    bool enabled = false;
    bool animations = true;
    bool minimal = false;
    bool playing = false;
    DisplayScene scene = DisplayScene::Lyrics;
    std::span<const LyricLine> lines;
    int currentLine = -1;
    int64_t positionMs = 0;
    bool showsTrackInfoBeforeLyrics = true;
};

struct InterludeState {
    bool active = false;       // 是否处于长前奏或长间奏的三点展示区间
    bool isPrelude = false;    // true 表示长前奏分段接力，false 表示行间长间奏
    int nextLine = -1;         // 即将进入的下一句行号（供双行预览）
    float progress = 0.0f;     // [0, 1] 间奏区间整体推进进度
    float opacity = 0.0f;      // [0, 1] 三点整体淡入淡出透明度
    float textOpacity = 1.0f;  // [0, 1] 原前奏歌名或上一句歌词的交叉淡出透明度
    float breathPhase = 0.0f;  // 呼吸脉动相位（秒），绑定播放时间，暂停时自动冻结
};

// 判定当前播放时刻是否处于长前奏或长间奏的三点呼吸脉动区间；不修改歌词数据。
// 长前奏采用分段接力：前 3 秒保留前奏歌名文案，剩余前奏达到 3 秒以上再平滑切入三点。
// 行间长间奏：有逐字时间轴时按尾字结束到下一句间隔 >= 5 秒触发；行级歌词仅认显式空行（>= 4 秒）。
InterludeState evaluateInterlude(const InterludeInput& input);

struct InterludeDrawInput {
    ID2D1DeviceContext* rt = nullptr;
    D2D1_RECT_F area{};
    LyricAlignment alignment = LyricAlignment::Center;
    bool vertical = false;
    float fontSize = 16.0f;
    InterludeState state{};
    ID2D1Brush* activeBrush = nullptr;
    ID2D1Brush* dimBrush = nullptr;
    bool animate = true;
};

void drawInterludeDots(const InterludeDrawInput& input);

} // namespace taskbar_detail
