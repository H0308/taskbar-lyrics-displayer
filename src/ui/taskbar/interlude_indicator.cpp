#include "ui/taskbar/interlude_indicator.h"

#include "ui/taskbar/word_wave_renderer.h"

#include <algorithm>
#include <cmath>
#include <cwctype>

namespace taskbar_detail {
namespace {

constexpr int64_t kPreludeHoldMs = 3000;
constexpr int64_t kPreludeMinRemainingMs = 3000;
constexpr int64_t kPreludeNoTrackMinMs = 5000;
constexpr int64_t kInterludeKaraokeMinGapMs = 5000;
constexpr int64_t kInterludeEmptyLineMinGapMs = 4000;
constexpr int64_t kInterludeLeadInDelayMs = 800;
constexpr int64_t kInterludeLeadOutGapMs = 150;
constexpr float kCrossfadeMs = 300.0f;
constexpr float kFadeOutMs = 400.0f;

float smoothStep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

bool isBlankText(const std::wstring& text) {
    return std::all_of(text.begin(), text.end(), [](wchar_t ch) { return std::iswspace(ch) != 0; });
}

InterludeState makeActiveState(int64_t positionMs, int64_t startMs, int64_t nextLineMs,
                               bool isPrelude, int nextLine, bool hadVisibleText) {
    InterludeState state;
    const int64_t visibleEndMs = nextLineMs - kInterludeLeadOutGapMs;
    if (visibleEndMs <= startMs || positionMs < startMs)
        return state;
    const float elapsed = static_cast<float>(positionMs - startMs);
    const float duration = static_cast<float>(visibleEndMs - startMs);
    const float fadeIn = smoothStep(elapsed / kCrossfadeMs);
    // 临近下一句前 kFadeOutMs 开始收束淡出，最后 kInterludeLeadOutGapMs 以及
    // 切行前可能出现的时间差内持续保持 active=true、opacity=0、textOpacity=0，
    // 避免旧歌词或前奏歌名在切换前短暂闪回；真正切到下一行后 evaluateInterlude 会自然退出。
    const float remaining = static_cast<float>(visibleEndMs - positionMs);
    const float fadeOut = remaining <= 0.0f ? 0.0f : smoothStep(remaining / kFadeOutMs);
    state.active = true;
    state.isPrelude = isPrelude;
    state.nextLine = nextLine;
    state.progress = std::clamp(elapsed / duration, 0.0f, 1.0f);
    state.opacity = fadeIn * fadeOut;
    state.textOpacity = hadVisibleText ? (1.0f - fadeIn) : 0.0f;
    state.breathPhase = elapsed * 0.001f;
    return state;
}

} // namespace

InterludeState evaluateInterlude(const InterludeInput& input) {
    if (!input.enabled || input.minimal || input.scene != DisplayScene::Lyrics ||
        input.lines.empty())
        return {};

    // 长前奏：首句尚未开始（currentLine < 0）
    if (input.currentLine < 0) {
        const int64_t firstMs = input.lines[0].ms;
        if (input.showsTrackInfoBeforeLyrics) {
            // 前 3 秒保留歌名文案，剩余前奏 >= 3 秒（总前奏 >= 6 秒）再接力三点脉动。
            if (firstMs < kPreludeHoldMs + kPreludeMinRemainingMs)
                return {};
            return makeActiveState(input.positionMs, kPreludeHoldMs, firstMs, true, 0, true);
        }
        if (firstMs < kPreludeNoTrackMinMs)
            return {};
        return makeActiveState(input.positionMs, 0, firstMs, true, 0, false);
    }

    const size_t current = static_cast<size_t>(input.currentLine);
    if (current + 1 >= input.lines.size())
        return {};

    const LyricLine& line = input.lines[current];
    const int64_t nextStartMs = input.lines[current + 1].ms;
    const int nextLine = input.currentLine + 1;

    // 显式空行：行级与逐字歌词均适用。
    if (isBlankText(line.text)) {
        if (nextStartMs - line.ms < kInterludeEmptyLineMinGapMs)
            return {};
        return makeActiveState(input.positionMs, line.ms, nextStartMs, false, nextLine, false);
    }

    // 有逐字时间轴时，按最后一个有效词结束到下一句起始的真实空闲时长判定。
    if (!line.chars.empty()) {
        const int64_t endTime = std::max(line.ms, WordWaveRenderer::endTime(line));
        if (nextStartMs - endTime < kInterludeKaraokeMinGapMs)
            return {};
        const int64_t startMs = endTime + kInterludeLeadInDelayMs;
        return makeActiveState(input.positionMs, startMs, nextStartMs, false, nextLine, true);
    }

    return {};
}

void drawInterludeDots(const InterludeDrawInput& input) {
    auto* rt = input.rt;
    if (!rt || !input.state.active || input.state.opacity <= 0.005f)
        return;
    ID2D1Brush* activeBrush = input.activeBrush ? input.activeBrush : input.dimBrush;
    ID2D1Brush* dimBrush = input.dimBrush ? input.dimBrush : activeBrush;
    if (!activeBrush || !dimBrush)
        return;

    const float areaW = input.area.right - input.area.left;
    const float areaH = input.area.bottom - input.area.top;
    if (areaW <= 0.0f || areaH <= 0.0f)
        return;

    const float baseRadius = std::clamp(input.fontSize * 0.17f, 2.4f, 4.2f);
    // 临近结束淡出时三点轻微向中心收束，衔接下一句歌词入场。
    const float gather = 0.85f + 0.15f * input.state.opacity;
    const float step = baseRadius * 3.6f * gather;
    const float totalSpan = step * 2.0f + baseRadius * 2.0f;

    float centerX = (input.area.left + input.area.right) * 0.5f;
    float centerY = (input.area.top + input.area.bottom) * 0.5f;
    if (!input.vertical) {
        if (input.alignment == LyricAlignment::Left)
            centerX = input.area.left + totalSpan * 0.5f + 2.0f;
        else if (input.alignment == LyricAlignment::Right)
            centerX = input.area.right - totalSpan * 0.5f - 2.0f;
    }

    const float prevActiveOpacity = activeBrush->GetOpacity();
    const float prevDimOpacity = dimBrush->GetOpacity();
    const float stage = input.state.progress * 3.0f;

    for (int i = 0; i < 3; ++i) {
        const float offset = (static_cast<float>(i) - 1.0f) * step;
        const D2D1_POINT_2F pt = input.vertical ? D2D1::Point2F(centerX, centerY + offset)
                                                : D2D1::Point2F(centerX + offset, centerY);
        const float fill = std::clamp(stage - static_cast<float>(i), 0.0f, 1.0f);
        const bool isCurrent = fill > 0.0f && fill < 1.0f;
        const float breath =
            input.animate
                ? 0.5f + 0.5f * std::sin(input.state.breathPhase * 3.6f - static_cast<float>(i) * 0.9f)
                : 0.5f;
        const float pulseScale =
            !input.animate ? 1.0f
            : isCurrent    ? (0.90f + 0.28f * breath)
            : fill >= 1.0f ? (0.98f + 0.06f * breath)
                           : (0.86f + 0.10f * breath);
        const float radius = baseRadius * pulseScale * (0.88f + 0.12f * input.state.opacity);

        // 底层柔和呼吸圆点
        const float baseAlpha = (0.30f + 0.14f * breath) * input.state.opacity;
        dimBrush->SetOpacity(prevDimOpacity * baseAlpha);
        rt->FillEllipse(D2D1::Ellipse(pt, radius, radius), dimBrush);

        // 点亮充能层：随间奏推进依次亮起，当前段叠加呼吸起伏。
        if (fill > 0.005f) {
            const float litAlpha =
                (isCurrent ? (0.45f + 0.55f * fill) * (0.78f + 0.22f * breath)
                           : (0.88f + 0.12f * breath)) *
                input.state.opacity;
            activeBrush->SetOpacity(prevActiveOpacity * litAlpha);
            rt->FillEllipse(D2D1::Ellipse(pt, radius, radius), activeBrush);
        }
    }

    dimBrush->SetOpacity(prevDimOpacity);
    activeBrush->SetOpacity(prevActiveOpacity);
}

} // namespace taskbar_detail
