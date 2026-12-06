#pragma once
#include "model/presentation_update.h"
#include "app/messages.h"
#include "media/smtc_monitor.h"
#include "lyric/cover_provider.h"
#include "lyric/ai_secondary_lyric.h"
#include "lyric/ai_track_match.h"
#include "lyric/lyric_provider.h"
#include <functional>
#include <optional>

enum class CoverSource { None, Smtc, QqApi, NeteaseApi, MusicBrainz };

struct CoverPayload {
    std::wstring key;
    uint64_t requestGeneration = 0;
    CoverSource source = CoverSource::Smtc;
    std::shared_ptr<const std::vector<uint8_t>> cover;
};

struct QqCoverInfoPayload {
    std::wstring key;
    uint64_t requestGeneration = 0;
    std::wstring albummid;
};

struct LyricPayload {
    std::wstring key;
    uint64_t requestGeneration = 0;
    LyricResult result;
};

struct AiSecondaryPayload {
    std::wstring key;
    uint64_t requestGeneration = 0;
    uint64_t aiGeneration = 0;
    uint64_t contentHash = 0;
    AiSecondaryKind kind = AiSecondaryKind::Translation;
    AiSecondaryResult result;
};

struct AiTrackMatchPayload {
    std::wstring key;
    uint64_t requestGeneration = 0;
    AiTrackMatchResult result;
};

// 每个歌词请求代次最多识别一次；代次变化即视为未尝试，无需在各切歌路径单独清理。
struct AiTrackMatchState {
    uint64_t requestGeneration = 0;
    bool pending = false;
    // 前置识别：识别完成后再按以下参数发起歌词请求；失败时回退为原始元数据请求。
    bool identifyFirst = false;
    bool forceOnline = false;
    bool forceLocal = false;
    bool persistOrder = false;
};

struct AiTrackMatchOptions {
    AiServiceConfig service;
    std::wstring cacheDir;
};

// 当前歌词的单类 AI 补全状态；歌词内容变化时整体重置。
struct AiSecondaryTaskState {
    bool pending = false;
    bool cacheOnly = false;    // 在途请求只查缓存
    bool cacheChecked = false; // 本首歌已按当前配置查过缓存且未命中
    bool failed = false;
    uint64_t generation = 0;
    std::wstring error;
};

struct AiSecondaryOptions {
    AiTargetLanguage language = AiTargetLanguage::SimplifiedChinese;
    AiTranslationStyle style = AiTranslationStyle::Standard;
    bool alwaysTranslate = false; // 有来源翻译时也改用 AI 翻译
    std::wstring cacheDir;
};

struct PlaybackState {
    std::wstring currentKey;
    std::wstring currentTitle;
    std::wstring currentArtist;
    int64_t currentDurationMs = 0;
    PlaybackStatus lastStatus = PlaybackStatus::Stopped;
    SmtcPlayerType lastPlayer_ = SmtcPlayerType::Unknown;
    bool lyricLoading_ = false;
    bool lyricDebounceArmed_ = false;     // QQ / 椒盐音乐切歌请求防抖定时器已挂起
    ULONGLONG lyricDebounceDeadline_ = 0; // 防抖续等截止时刻（QQ 等新时间线，椒盐音乐等空标题恢复）
    bool lyricRequestStale_ = false;      // 当前在途/最近一次歌词请求是否发于时间线不可信期间
    std::vector<LyricLine> currentLyrics_;
    std::vector<std::wstring> sourceTranslations_; // 歌词来源自带的翻译，按行对应，撤销 AI 翻译时恢复
    bool currentLyricsFromLocal_ = false;
    bool currentLyricsFromManual_ = false;
    LyricOrigin currentLyricOrigin_ = LyricOrigin::Unknown;
    SongInfo currentLyricInfo_;
    bool currentLyricsFromCache_ = false;
    int64_t currentLyricLoadMs_ = 0;
    std::vector<LyricRequestDiagnostic> lyricDiagnostics_;
    uint64_t requestGeneration_ = 0;
    std::shared_ptr<const std::vector<uint8_t>> lastSmtcThumbnail;
    bool currentHasTranslation_ = false;
    bool currentHasRomanization_ = false;
    AiSecondaryTaskState aiTranslation_;
    AiSecondaryTaskState aiRomanization_;
    uint64_t aiGeneration_ = 0;
    AiTrackMatchState aiTrackMatch_;
    bool hasAlbumColor_ = false; // 当前曲目是否已提取到主色调（切歌后失效）
    COLORREF albumColor_ = RGB(49, 194, 124);
    std::shared_ptr<const std::vector<uint8_t>>
        lastCover_; // 当前曲目有效封面（SMTC 优先，API 兜底）
    CoverSource lastCoverSource_ = CoverSource::None;
};

struct TrackChange {
    bool trackChanged = false;
    bool durationOnly = false;
    bool songIdentityChanged = false;
};

// 独占当前曲目的状态及请求代次；窗口只能读取快照或提交明确的操作。
class PlaybackController {
public:
    // 仅在需要发起识别时调用，返回含 API Key 的配置；未开启或服务不可用时返回空。
    // identifyFirst 为 true 时只对设置为前置识别的播放器返回配置。
    using AiTrackMatchSource =
        std::function<std::optional<AiTrackMatchOptions>(const SmtcSnapshot&, bool identifyFirst)>;

    PlaybackController(std::function<SmtcSnapshot()> snapshot,
                       std::function<void(const SmtcSnapshot&, PresentationUpdate)> publish,
                       std::function<void(const SmtcSnapshot&)> logState,
                       std::function<void()> coverChanged);
    const PlaybackState& state() const { return state_; }
    LyricProvider& lyricProvider() { return provider; }
    AiSecondaryLyricProvider& aiSecondaryProvider() { return aiProvider_; }
    void setTimerWindow(HWND window) { timerWindow_ = window; }
    void setAiTrackMatchSource(AiTrackMatchSource source) {
        aiTrackMatchSource_ = std::move(source);
    }
    TrackChange updateTrack(const SmtcSnapshot& snap);
    bool matchesCurrentTrack(const SmtcSnapshot& snap) const;
    void closeSession();
    void applyManualLyrics(LyricResult result, const SmtcSnapshot& snap);
    bool extractAlbumColor();
    void logLyricsCreated(const wchar_t* source);
    void releaseCurrentLyrics();
    void logCoverCreated(CoverSource source,
                         const std::shared_ptr<const std::vector<uint8_t>>& cover);
    void releaseCurrentCover();
    void releaseCurrentResources();
    void updateLyricCapabilities(const std::vector<LyricLine>& lines);
    void startLyricRequest(const SmtcSnapshot& snap, bool forceOnline = false,
                           bool forceLocal = false, bool persistOrder = false);
    void cancelLyricDebounce();
    void onLyricDebounce();
    void onLyricReady(std::unique_ptr<LyricPayload> payload);
    // 当前歌曲已判定无歌词且本代次未识别过时，可补做 AI 识别（用于开启设置后立即生效）。
    bool canStartAiTrackMatch() const;
    bool startAiTrackMatch();
    void onAiTrackMatchReady(std::unique_ptr<AiTrackMatchPayload> payload);
    // 作废在途识别：前置识别改按原始元数据请求歌词，失败后识别按无歌词结束本次请求。
    void discardAiTrackMatch();
    void onQqCoverInfoReady(std::unique_ptr<QqCoverInfoPayload> payload);
    void onCoverReady(std::unique_ptr<CoverPayload> payload);
    void reloadCurrentLyrics(bool forceOnline = false, bool forceLocal = false,
                             bool persistOrder = false);
    const AiSecondaryTaskState& aiSecondaryTask(AiSecondaryKind kind) const;
    // 翻译：未应用 AI 结果，且来源没有翻译或开启了始终使用 AI 翻译；
    // 罗马音：整首缺失。另需歌词已加载、没有在途请求且原文语言适用。
    bool canRequestAiSecondary(AiSecondaryKind kind, const AiSecondaryOptions& options) const;
    // cacheOnly 只读缓存；retryFailed 为 false 时不重复请求本首歌已失败的类型。返回是否已发起请求。
    bool requestAiSecondary(AiSecondaryKind kind, const AiServiceConfig& service,
                            const AiSecondaryOptions& options, bool cacheOnly, bool retryFailed);
    void onAiSecondaryReady(std::unique_ptr<AiSecondaryPayload> payload);
    // 撤销 AI 内容（翻译恢复为来源翻译）并作废在途请求；返回显示内容是否变化。
    bool discardAiSecondary(bool translation, bool romanization);

private:
    LyricProvider::ReadyCallback lyricResultPoster() const;
    void dispatchLyricRequest(const SmtcSnapshot& snap, bool forceOnline, bool forceLocal,
                              bool persistOrder, const LyricQueryHint& hint);
    bool aiTrackMatchAllowed(const SmtcSnapshot& snap) const;
    bool requestAiTrackMatch(const AiTrackMatchOptions& options, const SmtcSnapshot& snap);
    void finishAiTrackMatchMiss();
    CoverProvider::ReadyCallback coverReadyCallback(CoverSource source, bool reportFailure = false);
    void requestQqCoverFallback(const std::wstring& albummid, SmtcPlayerType player);
    void requestQqCoverInfoFallback(const SmtcSnapshot& snap);
    void requestNeteaseCoverFallback(const std::wstring& songId);
    void requestMusicBrainzCover(const SmtcSnapshot& snap);
    AiSecondaryTaskState& aiSecondaryTaskMutable(AiSecondaryKind kind);
    void resetAiSecondary();
    void captureSourceSecondary();
    bool sourceHasTranslation() const;

    PlaybackState state_;
    std::wstring currentSourceAppId_;
    uint64_t currentSessionGeneration_ = 0;
    DWORD mainThread_ = GetCurrentThreadId();
    HWND timerWindow_ = nullptr;
    std::function<SmtcSnapshot()> snapshot_;
    std::function<void(const SmtcSnapshot&, PresentationUpdate)> publish_;
    std::function<void(const SmtcSnapshot&)> logState_;
    std::function<void()> coverChanged_;
    AiTrackMatchSource aiTrackMatchSource_;
    LyricProvider provider;
    CoverProvider coverProvider;
    AiSecondaryLyricProvider aiProvider_;
    AiTrackMatchProvider aiTrackMatchProvider_;
};
