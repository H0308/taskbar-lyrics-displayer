#include "ui/settings/ai_section.h"
#include "lyric/ai_secondary_types.h"
#include "ui/settings/ids.h"
#include "ui/settings/section_metrics.h"
#include <algorithm>

namespace settings_ui {
namespace {

bool aiServiceConfigured(const SettingsState& state) {
    return !state.aiBaseUrl.empty() && !state.aiModel.empty() && state.aiApiKeyConfigured;
}

float playerListHeight(size_t count) {
    return kIdleAppsBaseH + static_cast<float>(std::max<size_t>(1, count)) * kIdleAppItemH;
}

} // namespace

std::vector<Row> createAiRows(const SettingsState& state) {
    std::vector<Row> rows;
    RowBuilder builder(rows);
    builder.addHeader(L"AI 服务");
    builder.addButton(kIdAiBaseUrl, L"接口地址", L"未配置", L"编辑…", kRowTallH);
    builder.addButton(kIdAiApiKey, L"API Key", L"保存在 Windows 凭据管理器，不写入设置文件。",
                      L"编辑…", kRowTallH);
    builder.addButton(kIdAiModel, L"模型", L"未配置", L"选择…", kRowTallH);
    builder.addButton(kIdAiTestConnection, L"测试连接", L"", L"测试", kRowTallH);
    builder.addHeader(L"翻译与罗马音");
    builder.addRow(
        kIdAiSecondaryEnabled, ControlKind::Toggle, L"AI 生成翻译/罗马音",
        L"通过 OpenAI 兼容接口生成辅助歌词，并在行首显示 AI 标识；会发送歌名、歌手和歌词原文。",
        40.0f, kRowTallH);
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
    builder.addHeader(L"歌词匹配");
    builder.addRow(
        kIdAiTrackMatchEnabled, ControlKind::Toggle, L"AI 辅助识别歌曲",
        L"常规匹配找不到歌词时，由 AI 从播放信息中识别实际歌名后在线重试一次；会发送歌名、歌手、专辑和来源应用标识。",
        40.0f, kRowTallH);
    builder.addRow(
        kIdAiTrackMatchFirstPlayers, ControlKind::AppList, L"优先使用 AI 识别的播放器",
        L"列表中的播放器每首歌先由 AI 识别歌名再检索，识别失败或未命中时回退到常规匹配；结果会缓存。",
        0.0f, playerListHeight(state.aiTrackMatchFirstPlayers.size()));
    updateAiRows(rows, state);
    return rows;
}

void updateAiRows(std::vector<Row>& rows, const SettingsState& s) {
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
    if (auto* row = findRow(kIdAiTrackMatchEnabled)) {
        row->checked = s.aiTrackMatchEnabled;
        row->enabled = s.aiTrackMatchEnabled || aiServiceConfigured(s);
    }
    if (auto* row = findRow(kIdAiTrackMatchFirstPlayers)) {
        row->minHeight = playerListHeight(s.aiTrackMatchFirstPlayers.size());
        row->height = row->minHeight;
        row->enabled = s.aiTrackMatchEnabled;
    }
    if (auto* row = findRow(kIdAiTestConnection)) {
        const bool configured = aiServiceConfigured(s);
        setHint(*row, !s.aiConnectionStatus.empty() ? s.aiConnectionStatus
                      : configured ? std::wstring(L"发送一条简短请求，确认接口地址、模型和 API Key 可用。")
                                   : std::wstring(L"请先配置接口地址、模型和 API Key。"));
        row->controlText = s.aiConnectionTesting ? L"测试中…" : L"测试";
        row->enabled = configured && !s.aiConnectionTesting;
    }
}

bool handleAiCommand(int id, Row& value, std::vector<Row>& rows, SettingsState& state,
                     const SettingsActions& actions, int option) {
    Row* row = &value;
    switch (id) {
    case kIdAiSecondaryEnabled:
        row->checked = !row->checked;
        state.aiSecondaryEnabled = row->checked;
        updateAiRows(rows, state);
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
    case kIdAiTrackMatchEnabled:
        row->checked = !row->checked;
        state.aiTrackMatchEnabled = row->checked;
        updateAiRows(rows, state);
        if (actions.onAiTrackMatchEnabled)
            actions.onAiTrackMatchEnabled(row->checked);
        break;
    case kIdAiTrackMatchFirstPlayers:
        if (option >= 0) {
            if (static_cast<size_t>(option) < state.aiTrackMatchFirstPlayers.size() &&
                actions.onRemoveAiTrackMatchFirstPlayer)
                actions.onRemoveAiTrackMatchFirstPlayer(option);
        } else if (state.aiTrackMatchFirstPlayers.size() < kMaxGenericSmtcRules &&
                   actions.onAddAiTrackMatchFirstPlayer) {
            actions.onAddAiTrackMatchFirstPlayer();
        }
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
    default:
        return false;
    }
    return true;
}

} // namespace settings_ui
