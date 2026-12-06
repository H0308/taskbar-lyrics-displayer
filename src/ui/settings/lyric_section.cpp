#include "ui/settings/lyric_section.h"
#include "lyric/ai_secondary_types.h"
#include "lyric/custom_local_lyric_index.h"
#include "ui/settings/ids.h"
#include "ui/settings/section_metrics.h"
#include <algorithm>

namespace settings_ui {
namespace {

bool hasGenericCustomLocalRule(const std::vector<GenericSmtcAppRule>& rules) {
    for (const auto& rule : rules) {
        if (lyric_detail::parseBuiltinPlayerRuleSourceId(rule.sourceId) != SmtcPlayerType::Unknown)
            continue;
        bool matchesBuiltinProc = false;
        if (!rule.processName.empty()) {
            const std::vector<GenericSmtcAppRule> single{rule};
            for (SmtcPlayerType builtin : {SmtcPlayerType::QQMusic, SmtcPlayerType::NetEase,
                                           SmtcPlayerType::Soda, SmtcPlayerType::Spotify,
                                           SmtcPlayerType::SaltPlayer}) {
                if (lyric_detail::matchesCustomLocalPlayerRules(builtin, {}, {}, single)) {
                    matchesBuiltinProc = true;
                    break;
                }
            }
        }
        if (!matchesBuiltinProc)
            return true;
    }
    return false;
}

// 临时限制只让开关置灰，勾选状态仍显示保存的偏好。
bool lyricEffectRowEnabled(const SettingsState& state, int effect) {
    const bool vertical = state.verticalTaskbar;
    if (state.renderMode == kRenderModeMinimal)
        return false;
    switch (static_cast<LyricEffect>(effect)) {
    case LyricEffect::Stardust:
        return vertical || !state.doubleLineLyrics;
    case LyricEffect::WordWave:
    case LyricEffect::EasterEggs:
        return !vertical && !state.compactTaskbar;
    case LyricEffect::PopIn:
        return !vertical;
    default:
        return true;
    }
}

std::wstring secondaryTypeHint(const SettingsState& state) {
    if (!state.secondaryAiStatus.empty())
        return state.secondaryAiStatus;
    return state.secondaryAvailability == SecondaryLyricAvailability::Loading
               ? L"正在检查翻译和罗马音…"
           : state.secondaryAvailability == SecondaryLyricAvailability::Unavailable
               ? L"当前歌曲无翻译或罗马音"
               : L"";
}

bool aiServiceConfigured(const SettingsState& state) {
    return !state.aiBaseUrl.empty() && !state.aiModel.empty() && state.aiApiKeyConfigured;
}

void updateAiSecondaryRows(std::vector<Row>& rows, const SettingsState& s) {
    auto findRow = [&](int id) { return settings_ui::findRow(rows, id); };
    auto setHint = [](Row& row, const std::wstring& hint) {
        row.hint = hint;
        row.showHint = !row.hint.empty();
        row.minHeight = row.showHint ? kRowTallH : kRowH;
        row.height = row.minHeight;
    };
    if (auto* row = findRow(kIdAiSecondaryEnabled))
        row->checked = s.aiSecondaryEnabled;
    if (auto* row = findRow(kIdAiSecondaryAutoRequest)) {
        row->checked = s.aiSecondaryAutoRequest;
        row->enabled = s.aiSecondaryEnabled;
    }
    if (auto* row = findRow(kIdAiAlwaysTranslate)) {
        row->checked = s.aiAlwaysTranslate;
        row->enabled = s.aiSecondaryEnabled;
    }
    if (auto* row = findRow(kIdAiTargetLanguage)) {
        row->controlText = aiTargetLanguageLabel(static_cast<AiTargetLanguage>(
            std::clamp(s.aiTargetLanguage, 0, kAiTargetLanguageCount - 1)));
        row->enabled = s.aiSecondaryEnabled;
    }
    if (auto* row = findRow(kIdAiTranslationStyle)) {
        row->controlText = aiTranslationStyleLabel(static_cast<AiTranslationStyle>(
            std::clamp(s.aiTranslationStyle, 0, kAiTranslationStyleCount - 1)));
        row->enabled = s.aiSecondaryEnabled;
    }
    if (auto* row = findRow(kIdAiBaseUrl))
        setHint(*row, s.aiBaseUrl.empty() ? std::wstring(L"未配置") : s.aiBaseUrl);
    if (auto* row = findRow(kIdAiModel)) {
        const bool canFetch = !s.aiBaseUrl.empty() && s.aiApiKeyConfigured;
        setHint(*row, !s.aiModelStatus.empty() ? s.aiModelStatus
                      : !s.aiModel.empty()     ? s.aiModel
                      : canFetch ? std::wstring(L"未选择，点击从接口获取可用模型")
                                 : std::wstring(L"请先配置接口地址和 API Key"));
        row->controlText = s.aiModelsLoading ? L"获取中…" : L"选择…";
        row->enabled = canFetch && !s.aiModelsLoading;
    }
    if (auto* row = findRow(kIdAiApiKey))
        row->controlText = s.aiApiKeyConfigured ? L"已配置" : L"编辑…";
    if (auto* row = findRow(kIdAiTestConnection)) {
        const bool configured = aiServiceConfigured(s);
        setHint(*row, !s.aiConnectionStatus.empty() ? s.aiConnectionStatus
                      : configured ? std::wstring(L"发送一条简短请求，确认接口地址、模型和 API Key 可用。")
                                   : std::wstring(L"请先配置接口地址、模型和 API Key。"));
        row->controlText = s.aiConnectionTesting ? L"测试中…" : L"测试";
        row->enabled = configured && !s.aiConnectionTesting;
    }
}

std::vector<InfoLine> buildLyricSourceOrderLines(const SettingsState& s) {
    const bool customEnabled = s.customLocalLyricsEnabled;
    const bool customHasDir = !s.customLocalLyricsPath.empty();
    const bool customOnlySelected = std::clamp(s.customLocalLyricsScope, 0, 1) == 1;
    const bool qqLocalEnabled = s.qqLocalLyricsEnabled;
    const bool qqLocalHasDir = !s.qqLocalLyricsPath.empty();

    auto appendCustomStep = [&](std::vector<InfoStep>& steps, bool applies,
                                const wchar_t* activeLabel) {
        if (!customEnabled || !applies)
            return;
        if (customHasDir)
            steps.push_back({activeLabel, InfoBadgeTone::AccentSoft});
        else
            steps.push_back({L"自定义本地（未选目录）", InfoBadgeTone::Muted});
    };

    auto builtinCustomApplies = [&](SmtcPlayerType player) {
        if (!customOnlySelected)
            return true;
        return lyric_detail::matchesCustomLocalPlayerRules(player, {}, {},
                                                           s.customLocalLyricsPlayers);
    };

    std::vector<InfoLine> lines;
    lines.reserve(6);

    // 1. QQ 音乐
    {
        InfoLine line{L"QQ 音乐", false, {{L"手动搜索", InfoBadgeTone::Neutral}}};
        appendCustomStep(line.steps, builtinCustomApplies(SmtcPlayerType::QQMusic),
                         L"自定义本地");
        if (qqLocalEnabled) {
            line.steps.push_back(qqLocalHasDir
                                     ? InfoStep{L"QQ 本地歌词", InfoBadgeTone::AccentSoft}
                                     : InfoStep{L"QQ 本地（未选目录）", InfoBadgeTone::Muted});
        }
        line.steps.push_back({L"在线歌词", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    // 2. 网易云音乐
    {
        InfoLine line{L"网易云音乐", false, {{L"手动搜索", InfoBadgeTone::Neutral}}};
        appendCustomStep(line.steps, builtinCustomApplies(SmtcPlayerType::NetEase),
                         L"自定义本地");
        line.steps.push_back({L"在线（网易云优先）", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    // 3. 汽水音乐
    {
        InfoLine line{L"汽水音乐", false, {{L"手动搜索", InfoBadgeTone::Neutral}}};
        appendCustomStep(line.steps, builtinCustomApplies(SmtcPlayerType::Soda), L"自定义本地");
        line.steps.push_back({L"在线（汽水优先）", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    // 4. Spotify
    {
        InfoLine line{L"Spotify", false, {{L"手动搜索", InfoBadgeTone::Neutral}}};
        appendCustomStep(line.steps, builtinCustomApplies(SmtcPlayerType::Spotify),
                         L"自定义本地");
        line.steps.push_back({L"在线歌词", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    // 5. 椒盐音乐
    {
        InfoLine line{L"椒盐音乐", false, {{L"手动搜索", InfoBadgeTone::Neutral}}};
        appendCustomStep(line.steps, builtinCustomApplies(SmtcPlayerType::SaltPlayer),
                         L"自定义本地");
        line.steps.push_back({L"在线歌词", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    // 6. 其他通用识别播放器
    {
        const bool genericOn = s.genericSmtcEnabled;
        InfoLine line{genericOn ? L"其他通用播放器" : L"其他通用播放器（未开启）",
                      !genericOn,
                      {{L"手动搜索", InfoBadgeTone::Neutral}}};
        if (customEnabled) {
            if (!customOnlySelected) {
                appendCustomStep(line.steps, true, L"自定义本地");
            } else if (hasGenericCustomLocalRule(s.customLocalLyricsPlayers)) {
                appendCustomStep(line.steps, true, L"自定义本地（已指定）");
            }
        }
        line.steps.push_back({L"在线歌词", InfoBadgeTone::Neutral});
        lines.push_back(std::move(line));
    }

    return lines;
}

} // namespace

std::vector<Row> createLyricRows(const SettingsState& state) {
    std::vector<Row> rows;
    RowBuilder builder(rows);
    const bool vertical = state.verticalTaskbar;
    const bool minimal = state.renderMode == kRenderModeMinimal;
    builder.addHeader(L"排版");
    builder.addToggle(kIdDoubleLine, L"双行歌词", vertical ? false : state.doubleLineLyrics)
        .enabled = !vertical;
    builder.addRadio(kIdAlignment, L"歌词对齐", nullptr, {L"左对齐", L"居中", L"右对齐"},
                     vertical ? 0 : state.lyricAlignment, !vertical && state.taskbarViewMode == 0,
                     kRowH);
    builder.addHeader(L"颜色与效果");
    builder.addButton(kIdFontColor, L"歌词字体颜色与效果", nullptr, L"打开…");
    builder.addToggle(kIdFollowAlbum, L"歌词已播放颜色跟随专辑", state.followAlbum);
    Row& gradient = builder.addRow(
        kIdLyricPlayedGradient, ControlKind::Toggle, L"歌词已播放色渐变",
        L"以歌词已播放色为基色，由底部深色连续过渡到顶部浅色。", 40.0f, kRowTallH);
    gradient.checked = state.lyricPlayedGradient;
    Row& simulateKaraoke = builder.addRow(
        kIdSimulateWordByWord, ControlKind::Toggle, L"逐行歌词模拟逐字效果",
        L"对无逐字时间轴的逐行歌词，按当前行估算时长模拟逐字推进，并联动歌词特效；极简模式下停用。",
        40.0f, kRowTallH);
    simulateKaraoke.checked = state.simulateWordByWordLyrics;
    simulateKaraoke.enabled = !minimal;
    builder.addHeader(L"歌词特效");
    const wchar_t* lyricEffectNames[kLyricEffectCount] = {L"星尘跟唱", L"跟唱流光", L"笔触下划线",
                                                          L"字间涟漪", L"逐字浮波", L"歌词彩蛋",
                                                          L"长音辉光", L"唱词聚光", L"逐字弹入"};
    const wchar_t* lyricEffectHints[kLyricEffectCount] = {
        L"仅单行逐字歌词生效，歌词下沉、星星跳动旋转并带流星粒子拖尾；与逐字浮波及翻译/罗马音互斥。",
        L"需要逐字歌词，仅作用于当前演唱行。",
        L"需要逐字歌词，仅作用于当前演唱行。",
        L"需要逐字歌词，仅作用于当前演唱行。",
        L"支持单行和双行逐字歌词，整行长波轻柔起伏，逐字下沉后缓慢浮起；与星尘跟唱及逐字弹入互斥。",
        L"仅横向逐字歌词生效，小任务栏及极简模式下停用。",
        L"需要逐字歌词，拖长的字在演唱时逐渐亮起柔光，唱完后缓慢淡出。",
        L"需要逐字歌词，正在演唱的字背后有一团柔光随进度移动，换字时轻微拉长。",
        L"仅横向逐字歌词生效，每个字唱到时轻微放大后回弹；与逐字浮波互斥。"};
    for (int i = 0; i < kLyricEffectCount; ++i) {
        Row& effect = builder.addRow(
            kIdLyricEffectFirst + i, ControlKind::Toggle, lyricEffectNames[i], lyricEffectHints[i],
            40.0f, kRowTallH);
        effect.checked = (state.lyricEffects & (1u << i)) != 0;
        effect.enabled = lyricEffectRowEnabled(state, i);
    }
    builder.addHeader(L"翻译与罗马音");
    builder.addToggle(kIdSecondaryOn, L"开启翻译/罗马音", state.secondaryEnabled);
    const std::wstring secondaryHint = secondaryTypeHint(state);
    builder.addRadio(kIdSecondaryType, L"辅助歌词类型", secondaryHint.c_str(), {L"翻译", L"罗马音"},
                     state.preferRomanization ? 1 : 0,
                     state.secondaryEnabled &&
                         state.secondaryAvailability == SecondaryLyricAvailability::Available,
                     secondaryHint.empty() ? kRowH : kRowTallH);
    builder.addHeader(L"AI 补全");
    Row& aiEnabled = builder.addRow(
        kIdAiSecondaryEnabled, ControlKind::Toggle, L"AI 生成翻译/罗马音",
        L"通过 OpenAI 兼容接口生成辅助歌词，并在行首显示 AI 标识；会发送歌名、歌手和歌词原文。",
        40.0f, kRowTallH);
    aiEnabled.checked = state.aiSecondaryEnabled;
    builder.addRow(kIdAiSecondaryAutoRequest, ControlKind::Toggle, L"加载歌词后自动请求",
                   L"关闭后只使用已缓存的结果，可在右键菜单「辅助歌词」中手动生成；结果按歌词内容和翻译版本缓存。",
                   40.0f, kRowTallH);
    builder.addRow(kIdAiAlwaysTranslate, ControlKind::Toggle, L"始终使用 AI 翻译",
                   L"开启后即使歌词来源自带翻译，也改用 AI 按所选版本翻译；罗马音仍只在来源缺失时补全。",
                   40.0f, kRowTallH);
    builder.addButton(kIdAiTargetLanguage, L"翻译目标语言", nullptr, L"简体中文");
    builder.addButton(kIdAiTranslationStyle, L"翻译版本",
                      L"标准、诗意按目标语言输出；方言版本输出对应方言，选择繁体中文时用繁体书写。中文原唱不翻译成方言。",
                      L"标准", kRowTallH);
    builder.addButton(kIdAiBaseUrl, L"接口地址", L"未配置", L"编辑…", kRowTallH);
    builder.addButton(kIdAiApiKey, L"API Key", L"保存在 Windows 凭据管理器，不写入设置文件。",
                      L"编辑…", kRowTallH);
    builder.addButton(kIdAiModel, L"模型", L"未配置", L"选择…", kRowTallH);
    builder.addButton(kIdAiTestConnection, L"测试连接", L"", L"测试", kRowTallH);
    builder.addHeader(L"本地歌词");
    Row& sourceOrder = builder.addRow(
        kIdLyricSourceOrderPreview, ControlKind::Info, L"当前歌词读取顺序",
        L"随本地歌词与生效范围实时更新；在线通用顺序为 酷狗 → QQ 音乐 → LRCLIB → 网易云 → 汽水。",
        0.0f, kRowTallH + kInfoPanelTopGap + infoPanelHeight(6) + kInfoPanelBottomPad);
    sourceOrder.options = {L"歌词读取顺序", L"QQ 音乐", L"网易云音乐", L"汽水音乐",
                           L"Spotify",     L"椒盐音乐", L"通用播放器"};
    Row& customLocalEnabled = builder.addRow(
        kIdCustomLocalLyricsEnabled, ControlKind::Toggle, L"使用自定义本地歌词",
        L"优先从指定目录匹配 .lrc 与音频内嵌歌词（不递归子目录），可设置全部应用或仅指定播放器生效。",
        40.0f, kRowTallH);
    customLocalEnabled.checked = state.customLocalLyricsEnabled;
    const std::wstring customLocalPathHint = state.customLocalLyricsPath.empty()
                                                 ? std::wstring(L"未配置")
                                                 : state.customLocalLyricsPath;
    Row& customLocalPath = builder.addButton(kIdCustomLocalLyricsPath, L"本地歌词目录",
                                             customLocalPathHint.c_str(), L"选择文件夹…", kRowTallH);
    customLocalPath.enabled = state.customLocalLyricsEnabled;
    const int customScope = std::clamp(state.customLocalLyricsScope, 0, 1);
    builder.addRadio(kIdCustomLocalLyricsScope, L"生效范围", nullptr,
                     {L"全部应用", L"仅指定播放器"}, customScope,
                     state.customLocalLyricsEnabled, kRowH);
    const wchar_t* playersHint =
        customScope == 1
            ? L"仅当以下播放器处于播放状态时，优先读取自定义本地歌词目录。"
            : L"切换为“仅指定播放器”后可指定需要读取本地歌词的播放器。";
    const size_t visiblePlayers =
        customScope == 1 ? state.customLocalLyricsPlayers.size() : 0;
    Row& customPlayers = builder.addRow(
        kIdCustomLocalLyricsPlayers, ControlKind::AppList, L"指定播放器", playersHint, 0.0f,
        kIdleAppsBaseH + static_cast<float>(std::max<size_t>(1, visiblePlayers)) * kIdleAppItemH);
    customPlayers.height = customPlayers.minHeight;
    customPlayers.enabled = state.customLocalLyricsEnabled && customScope == 1;
    builder.addToggle(kIdQqLocalLyricsEnabled, L"使用 QQ 音乐本地歌词", state.qqLocalLyricsEnabled);
    const std::wstring localPathHint =
        state.qqLocalLyricsPath.empty() ? std::wstring(L"未配置") : state.qqLocalLyricsPath;
    Row& localPath = builder.addButton(kIdQqLocalLyricsPath, L"QQ 音乐本地歌词目录",
                                       localPathHint.c_str(), L"选择文件夹…", kRowTallH);
    localPath.enabled = state.qqLocalLyricsEnabled;
    Row& persistOrder = builder.addRow(
        kIdQqLocalLyricsPersistOrder, ControlKind::Toggle, L"记住本地歌词版本选择",
        L"记住每首歌切换后的本地/在线版本；关闭后不保存新记录，但仍读取已有记录", 40.0f, kRowTallH);
    persistOrder.checked = state.qqLocalLyricsPersistOrder;
    persistOrder.enabled = state.customLocalLyricsEnabled || state.qqLocalLyricsEnabled;

    updateLyricRows(rows, state);
    return rows;
}

void updateLyricRows(std::vector<Row>& rows, const SettingsState& s) {
    auto findRow = [&](int id) { return settings_ui::findRow(rows, id); };
    const bool vertical = s.verticalTaskbar;
    const bool minimal = s.renderMode == kRenderModeMinimal;
    if (auto* row = findRow(kIdFollowAlbum))
        row->checked = s.followAlbum;
    if (auto* row = findRow(kIdLyricPlayedGradient))
        row->checked = s.lyricPlayedGradient;
    if (auto* row = findRow(kIdSimulateWordByWord)) {
        row->checked = s.simulateWordByWordLyrics;
        row->enabled = !minimal;
    }
    if (auto* row = findRow(kIdDoubleLine)) {
        row->checked = vertical ? false : s.doubleLineLyrics;
        row->enabled = !vertical;
    }
    for (int i = 0; i < kLyricEffectCount; ++i) {
        if (auto* row = findRow(kIdLyricEffectFirst + i)) {
            row->checked = (s.lyricEffects & (1u << i)) != 0;
            row->enabled = lyricEffectRowEnabled(s, i);
        }
    }
    if (auto* row = findRow(kIdAlignment)) {
        row->selected = vertical ? 0 : s.lyricAlignment;
        row->enabled = !vertical && s.taskbarViewMode == 0;
    }
    if (auto* row = findRow(kIdSecondaryOn))
        row->checked = s.secondaryEnabled;
    if (auto* row = findRow(kIdSecondaryType)) {
        row->hint = secondaryTypeHint(s);
        row->showHint = !row->hint.empty();
        row->minHeight = row->showHint ? kRowTallH : kRowH;
        row->height = row->minHeight;
        row->selected = s.preferRomanization ? 1 : 0;
        row->enabled = s.secondaryEnabled &&
                       s.secondaryAvailability == SecondaryLyricAvailability::Available;
    }
    updateAiSecondaryRows(rows, s);
    if (auto* row = findRow(kIdCustomLocalLyricsEnabled))
        row->checked = s.customLocalLyricsEnabled;
    if (auto* row = findRow(kIdCustomLocalLyricsPath)) {
        row->hint =
            s.customLocalLyricsPath.empty() ? std::wstring(L"未配置") : s.customLocalLyricsPath;
        row->showHint = true;
        row->minHeight = kRowTallH;
        row->height = row->minHeight;
        row->enabled = s.customLocalLyricsEnabled;
    }
    const int customScope = std::clamp(s.customLocalLyricsScope, 0, 1);
    if (auto* row = findRow(kIdCustomLocalLyricsScope)) {
        row->selected = customScope;
        row->enabled = s.customLocalLyricsEnabled;
    }
    if (auto* row = findRow(kIdCustomLocalLyricsPlayers)) {
        row->hint = customScope == 1
                        ? L"仅当以下播放器处于播放状态时，优先读取自定义本地歌词目录。"
                        : L"切换为“仅指定播放器”后可指定需要读取本地歌词的播放器。";
        row->showHint = true;
        const size_t visibleCount = customScope == 1 ? s.customLocalLyricsPlayers.size() : 0;
        row->minHeight =
            kIdleAppsBaseH + static_cast<float>(std::max<size_t>(1, visibleCount)) * kIdleAppItemH;
        row->height = row->minHeight;
        row->enabled = s.customLocalLyricsEnabled && customScope == 1;
    }
    if (auto* row = findRow(kIdQqLocalLyricsEnabled))
        row->checked = s.qqLocalLyricsEnabled;
    if (auto* row = findRow(kIdQqLocalLyricsPersistOrder)) {
        row->checked = s.qqLocalLyricsPersistOrder;
        row->enabled = s.customLocalLyricsEnabled || s.qqLocalLyricsEnabled;
    }
    if (auto* row = findRow(kIdQqLocalLyricsPath)) {
        row->hint = s.qqLocalLyricsPath.empty() ? std::wstring(L"未配置") : s.qqLocalLyricsPath;
        row->showHint = true;
        row->minHeight = kRowTallH;
        row->height = row->minHeight;
        row->enabled = s.qqLocalLyricsEnabled;
    }
    if (auto* row = findRow(kIdLyricSourceOrderPreview)) {
        row->infoLines = buildLyricSourceOrderLines(s);
        row->minHeight =
            kRowTallH + kInfoPanelTopGap + infoPanelHeight(row->infoLines.size()) +
            kInfoPanelBottomPad;
        row->height = row->minHeight;
    }

    updateCompactLyricRows(rows, s);
}

void updateCompactLyricRows(std::vector<Row>& rows, const SettingsState& state) {
    auto findRow = [&](int id) { return settings_ui::findRow(rows, id); };
    const wchar_t* compactHint = L"小任务栏下暂时停用，恢复正常大小后自动恢复；已保留开关偏好。";
    for (int id : {kIdDoubleLine, kIdSecondaryOn}) {
        if (auto* row = findRow(id)) {
            row->hint = state.compactTaskbar ? compactHint : L"";
            row->showHint = state.compactTaskbar;
            row->minHeight = row->showHint ? kRowTallH : kRowH;
            row->height = row->minHeight;
            if (state.compactTaskbar)
                row->enabled = false;
        }
    }
    if (auto* row = findRow(kIdLyricEffectFirst)) {
        row->hint =
            state.compactTaskbar
                ? compactHint
                : L"仅单行逐字歌词生效，歌词下沉、星星跳动旋转并带流星粒子拖尾；与逐字浮波及翻译/罗马音互斥。";
        if (state.compactTaskbar)
            row->enabled = false;
    }
    if (state.compactTaskbar) {
        if (auto* row = findRow(kIdSecondaryType))
            row->enabled = false;
    }
}

bool handleLyricCommand(int id, Row& value, std::vector<Row>& rows, SettingsState& state,
                        const SettingsActions& actions, int option) {
    Row* row = &value;
    auto findRow = [&](int rowId) { return settings_ui::findRow(rows, rowId); };
    switch (id) {
    case kIdFontColor:
        if (actions.onFontColorEffect)
            actions.onFontColorEffect();
        break;
    case kIdLyricPlayedGradient:
        row->checked = !row->checked;
        state.lyricPlayedGradient = row->checked;
        if (actions.onLyricPlayedGradient)
            actions.onLyricPlayedGradient(row->checked);
        break;
    case kIdSimulateWordByWord:
        row->checked = !row->checked;
        state.simulateWordByWordLyrics = row->checked;
        if (actions.onSimulateWordByWordLyrics)
            actions.onSimulateWordByWordLyrics(row->checked);
        break;
    case kIdFollowAlbum:
        row->checked = !row->checked;
        if (actions.onFollowAlbum)
            actions.onFollowAlbum(row->checked);
        break;
    case kIdLyricEffectFirst:
    case kIdLyricEffectFirst + 1:
    case kIdLyricEffectFirst + 2:
    case kIdLyricEffectFirst + 3:
    case kIdLyricEffectFirst + 4:
    case kIdLyricEffectFirst + 5:
    case kIdLyricEffectFirst + 6:
    case kIdLyricEffectFirst + 7:
    case kIdLyricEffectFirst + 8:
        row->checked = !row->checked;
        state.lyricEffects = withLyricEffect(state.lyricEffects,
            static_cast<LyricEffect>(row->id - kIdLyricEffectFirst), row->checked);
        updateLyricRows(rows, state);
        if (actions.onLyricEffect)
            actions.onLyricEffect(row->id - kIdLyricEffectFirst, row->checked);
        break;
    case kIdDoubleLine:
        row->checked = !row->checked;
        state.doubleLineLyrics = row->checked;
        updateLyricRows(rows, state);
        if (actions.onDoubleLineLyrics)
            actions.onDoubleLineLyrics(row->checked);
        break;
    case kIdAlignment:
        if (actions.onLyricAlignment)
            actions.onLyricAlignment(row->selected);
        break;
    case kIdSecondaryOn:
        row->checked = !row->checked;
        if (actions.onSecondaryEnabled)
            actions.onSecondaryEnabled(row->checked);
        if (auto* type = findRow(kIdSecondaryType))
            type->enabled = row->checked &&
                            state.secondaryAvailability == SecondaryLyricAvailability::Available;
        break;
    case kIdSecondaryType:
        if (actions.onPreferRomanization)
            actions.onPreferRomanization(row->selected == 1);
        break;
    case kIdAiSecondaryEnabled:
        row->checked = !row->checked;
        state.aiSecondaryEnabled = row->checked;
        updateLyricRows(rows, state);
        if (actions.onAiSecondaryEnabled)
            actions.onAiSecondaryEnabled(row->checked);
        break;
    case kIdAiSecondaryAutoRequest:
        row->checked = !row->checked;
        state.aiSecondaryAutoRequest = row->checked;
        if (actions.onAiSecondaryAutoRequest)
            actions.onAiSecondaryAutoRequest(row->checked);
        break;
    case kIdAiTargetLanguage:
        if (actions.onPickAiTargetLanguage)
            actions.onPickAiTargetLanguage();
        break;
    case kIdAiTranslationStyle:
        if (actions.onPickAiTranslationStyle)
            actions.onPickAiTranslationStyle();
        break;
    case kIdAiAlwaysTranslate:
        row->checked = !row->checked;
        state.aiAlwaysTranslate = row->checked;
        if (actions.onAiAlwaysTranslate)
            actions.onAiAlwaysTranslate(row->checked);
        break;
    case kIdAiBaseUrl:
        if (actions.onEditAiBaseUrl)
            actions.onEditAiBaseUrl();
        break;
    case kIdAiModel:
        if (actions.onPickAiModel)
            actions.onPickAiModel();
        break;
    case kIdAiApiKey:
        if (actions.onEditAiApiKey)
            actions.onEditAiApiKey();
        break;
    case kIdAiTestConnection:
        if (actions.onTestAiConnection)
            actions.onTestAiConnection();
        break;
    case kIdCustomLocalLyricsEnabled:
        row->checked = !row->checked;
        state.customLocalLyricsEnabled = row->checked;
        updateLyricRows(rows, state);
        if (actions.onCustomLocalLyricsEnabled)
            actions.onCustomLocalLyricsEnabled(row->checked);
        break;
    case kIdCustomLocalLyricsPath:
        if (actions.onPickCustomLocalLyricsPath)
            actions.onPickCustomLocalLyricsPath();
        break;
    case kIdCustomLocalLyricsScope:
        state.customLocalLyricsScope = std::clamp(row->selected, 0, 1);
        updateLyricRows(rows, state);
        if (actions.onCustomLocalLyricsScope)
            actions.onCustomLocalLyricsScope(state.customLocalLyricsScope);
        break;
    case kIdCustomLocalLyricsPlayers:
        if (option >= 0) {
            if (static_cast<size_t>(option) < state.customLocalLyricsPlayers.size() &&
                actions.onRemoveCustomLocalLyricsPlayer)
                actions.onRemoveCustomLocalLyricsPlayer(option);
        } else if (state.customLocalLyricsPlayers.size() < kMaxGenericSmtcRules &&
                   actions.onAddCustomLocalLyricsPlayer) {
            actions.onAddCustomLocalLyricsPlayer();
        }
        break;
    case kIdQqLocalLyricsEnabled:
        row->checked = !row->checked;
        state.qqLocalLyricsEnabled = row->checked;
        updateLyricRows(rows, state);
        if (actions.onQqLocalLyricsEnabled)
            actions.onQqLocalLyricsEnabled(row->checked);
        break;
    case kIdQqLocalLyricsPersistOrder:
        row->checked = !row->checked;
        if (actions.onQqLocalLyricsPersistOrder)
            actions.onQqLocalLyricsPersistOrder(row->checked);
        break;
    case kIdQqLocalLyricsPath:
        if (actions.onPickQqLocalLyricsPath)
            actions.onPickQqLocalLyricsPath();
        break;
    default:
        return false;
    }
    return true;
}
} // namespace settings_ui
