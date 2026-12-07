#pragma once

#include "lyric/ai_secondary_lyric.h"
#include "lyric/ai_track_match.h"
#include "lyric/lyric_provider.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// 手动搜索 AI 入口的当前可用性与翻译设置，不含 API Key。
struct ManualSearchAiSettings {
    bool serviceConfigured = false; // 接口地址、模型和 API Key 均已配置
    bool secondaryEnabled = false;  // AI 翻译 / AI 罗马音：开关开启且服务已配置
    bool trackMatchEnabled = false; // 「AI 辅助识别歌曲」开关，控制「AI 填充」是否显示
    AiTargetLanguage language = AiTargetLanguage::SimplifiedChinese;
    AiTranslationStyle style = AiTranslationStyle::Standard;
};

// 用户发起 AI 请求时读取的服务配置（含 API Key，只按值传递）与缓存目录。
struct ManualSearchAiService {
    AiServiceConfig service;
    std::wstring secondaryCacheDir;
    std::wstring trackMatchCacheDir;
};

// 由应用提供的 AI 能力；提供者生命周期长于对话框，回调只在主线程调用。
struct ManualSearchAiServices {
    AiSecondaryLyricProvider* secondaryProvider = nullptr;
    AiTrackMatchProvider* trackMatchProvider = nullptr;
    std::function<ManualSearchAiSettings()> settings;
    // 服务未配置或读取凭据失败时返回空。
    std::function<std::optional<ManualSearchAiService>()> loadService;
};

// 手动搜索/选择歌词对话框
class ManualSearchDialog {
public:
    // 用户在预览中选用的 AI 辅助歌词，与 LyricResult::lines 按行对应；为空表示使用接口内容。
    struct AiSecondaryLines {
        std::vector<std::wstring> translation;
        std::vector<std::wstring> romanization;
        AiTargetLanguage translationLanguage = AiTargetLanguage::SimplifiedChinese;
        AiTranslationStyle translationStyle = AiTranslationStyle::Standard;
    };
    // result 为候选原始歌词（含时间调整），AI 内容单独传递以便保留来源辅助歌词。
    using ApplyCallback = std::function<void(LyricResult result, AiSecondaryLines ai)>;

    ManualSearchDialog();
    ~ManualSearchDialog();

    ManualSearchDialog(const ManualSearchDialog&) = delete;
    ManualSearchDialog& operator=(const ManualSearchDialog&) = delete;

    // provider 必须比对话框生命周期长
    bool create(HINSTANCE inst, HWND parent, LyricProvider* provider,
                const std::wstring& targetTitle, const std::wstring& targetArtist,
                int64_t targetDurationMs, SmtcPlayerType targetPlayer,
                const std::wstring& targetNeteaseSongId, const std::wstring& targetAlbum,
                const std::wstring& targetSourceAppId = {});
    void show();
    void destroy();
    bool isOpen() const;
    HWND hwnd() const;

    // 由主线程在收到工作线程消息后调用
    void onCandidatesReady(const std::vector<SearchCandidate>& cands);
    void onPreviewLyricReady(int idx, bool ok, const std::vector<LyricLine>& lines,
                             const SongInfo& info);

    // 同步当前播放进度（用于预览面板高亮/滚动）
    void setPlaybackPosition(int64_t positionMs);

    // 切歌时更新搜索目标；同曲目的进度、时长更新不覆盖手动输入。
    void setTargetSong(const std::wstring& title, const std::wstring& artist,
                       int64_t durationMs, SmtcPlayerType player, const std::wstring& neteaseSongId,
                       const std::wstring& album, const std::wstring& sourceAppId = {});

    void setApplyCallback(ApplyCallback cb);
    // 需在 create 之前设置。
    void setAiServices(ManualSearchAiServices services);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
