#include "media/playback_controller.h"
#include "media/player_source.h"
#include "media/track_identity.h"
#include "logging/runtime_logger.h"
#include "util/dominant_color.h"
#include <algorithm>
#include <utility>

namespace {
constexpr UINT_PTR kTimerLyricDebounce = 3;
constexpr UINT kLyricDebounceMs = 300;
constexpr UINT kSaltLyricDebounceMs = 200;

const wchar_t* coverSourceName(CoverSource source) {
    switch (source) {
    case CoverSource::None:
        return L"none";
    case CoverSource::Smtc:
        return L"smtc";
    case CoverSource::QqApi:
        return L"qq-api";
    case CoverSource::NeteaseApi:
        return L"netease-api";
    case CoverSource::MusicBrainz:
        return L"musicbrainz";
    default:
        return L"unknown";
    }
}

const wchar_t* playerName(SmtcPlayerType player) {
    switch (player) {
    case SmtcPlayerType::QQMusic:
        return L"QQ Music";
    case SmtcPlayerType::NetEase:
        return L"NetEase Music";
    case SmtcPlayerType::Soda:
        return L"Soda Music";
    case SmtcPlayerType::Spotify:
        return L"Spotify";
    case SmtcPlayerType::SaltPlayer:
        return L"Salt Player";
    case SmtcPlayerType::Generic:
        return L"Generic SMTC";
    default:
        return L"Unknown";
    }
}

const wchar_t* statusName(PlaybackStatus s) {
    switch (s) {
    case PlaybackStatus::Playing:
        return L"Playing";
    case PlaybackStatus::Paused:
        return L"Paused";
    case PlaybackStatus::Stopped:
        return L"Stopped";
    default:
        return L"Other";
    }
}
} // namespace

PlaybackController::PlaybackController(
    std::function<SmtcSnapshot()> snapshot,
    std::function<void(const SmtcSnapshot&, PresentationUpdate)> publish,
    std::function<void(const SmtcSnapshot&)> logState, std::function<void()> coverChanged)
    : snapshot_(std::move(snapshot)), publish_(std::move(publish)), logState_(std::move(logState)),
      coverChanged_(std::move(coverChanged)) {}

void PlaybackController::closeSession() {
    if (!state_.currentKey.empty() || state_.lastStatus != PlaybackStatus::Stopped)
        runtime_log::writef(L"[smtc] %s session closed", playerName(state_.lastPlayer_));
    state_.currentKey.clear();
    currentSourceAppId_.clear();
    currentSessionGeneration_ = 0;
    state_.currentTitle.clear();
    state_.currentArtist.clear();
    state_.currentDurationMs = 0;
    state_.lastStatus = PlaybackStatus::Stopped;
    state_.lyricLoading_ = false;
    cancelLyricDebounce();
    ++state_.requestGeneration_;
    releaseCurrentResources();
    state_.hasAlbumColor_ = false;
}

bool PlaybackController::matchesCurrentTrack(const SmtcSnapshot& snap) const {
    return snap.sessionGeneration == currentSessionGeneration_ &&
           snap.sourceAppUserModelId == currentSourceAppId_ &&
           snapshotMatchesTrackKey(snap, state_.currentKey);
}

TrackChange PlaybackController::updateTrack(const SmtcSnapshot& snap) {
    const SmtcPlayerType previousPlayer = state_.lastPlayer_;
    state_.lastPlayer_ = snap.player;
    const bool sourceChanged = snap.sessionGeneration != currentSessionGeneration_ ||
                               snap.sourceAppUserModelId != currentSourceAppId_;
    if (sourceChanged) {
        currentSourceAppId_ = snap.sourceAppUserModelId;
        currentSessionGeneration_ = snap.sessionGeneration;
        cancelLyricDebounce();
        ++state_.requestGeneration_;
    }
    const std::wstring key = makeTrackKey(snap);
    // 切入 Spotify 或椒盐音乐时即使曲目文案还没到，也要释放前一个播放器的歌词和封面。
    const bool enteringSampled = player_source::usesMetadataLyricPath(snap.player) &&
                                 snap.player != previousPlayer;
    const bool trackChanged =
        sourceChanged || (key != state_.currentKey && (!snap.title.empty() || enteringSampled));
    // 同一播放器、来源和歌曲文案下的时长补齐保留封面及专辑色。
    // 汽水和元数据路径播放器（Spotify／椒盐音乐）的曲目与时间线分别更新，已知时长也可能需要修正。
    const auto matchesPreviousDurationKey = [&]() {
        if (!player_source::usesMetadataLyricPath(snap.player))
            return true;
        SmtcSnapshot previousDurationSnap = snap;
        previousDurationSnap.durationMs = state_.currentDurationMs;
        previousDurationSnap.timelineStale = false;
        return state_.currentKey == makeTrackKey(previousDurationSnap);
    };
    const bool durationOnlyTrackUpdate =
        trackChanged && !sourceChanged && snap.player == previousPlayer && !snap.timelineStale &&
        (state_.currentDurationMs <= 0 || snap.player == SmtcPlayerType::Soda ||
         player_source::usesMetadataLyricPath(snap.player)) &&
        snap.durationMs > 0 && snap.title == state_.currentTitle &&
        snap.artist == state_.currentArtist &&
        matchesPreviousDurationKey();
    // QQ 的曲目键包含时长，切歌后时间线更新会让 trackChanged 再触发一次；
    // 切歌弹窗只认标题/艺术家身份变化，避免同一首歌弹两次。
    const bool songIdentityChanged = !snap.title.empty() && (snap.title != state_.currentTitle ||
                                                             snap.artist != state_.currentArtist);
    const bool newSmtcThumbnail =
        snap.thumbnail && !snap.thumbnail->empty() &&
        (!state_.lastSmtcThumbnail || state_.lastSmtcThumbnail != snap.thumbnail);
    // 同曲属性事件补齐的新封面也需要重新取色，相同图片无需重复取色。
    const bool nativeCoverChanged =
        (snap.player == SmtcPlayerType::Soda ||
         player_source::usesMetadataLyricPath(snap.player)) &&
        newSmtcThumbnail &&
        (!state_.lastCover_ || (snap.thumbnail != state_.lastCover_ &&
                                *snap.thumbnail != *state_.lastCover_));
    if (snap.status != state_.lastStatus) {
        runtime_log::writef(L"[smtc] %s status: %s", playerName(snap.player),
                            statusName(snap.status));
        state_.lastStatus = snap.status;
    }
    if (trackChanged) {
        // 时长补齐或修正仍需重建歌词请求，但媒体卡片保留当前封面和专辑色。
        releaseCurrentLyrics();
        if (!durationOnlyTrackUpdate)
            releaseCurrentCover();
        state_.currentKey = key;
        state_.currentTitle = snap.title;
        state_.currentArtist = snap.artist;
        state_.currentDurationMs = snap.timelineStale ? 0 : snap.durationMs;
        if (snap.player == SmtcPlayerType::NetEase) {
            runtime_log::writef(L"[smtc] %s track: %s - %s [%s] (%lld ms)", playerName(snap.player),
                                snap.title.c_str(), snap.artist.c_str(), snap.neteaseSongId.c_str(),
                                snap.durationMs);
        } else {
            runtime_log::writef(L"[smtc] %s track: %s - %s (%lld ms)", playerName(snap.player),
                                snap.title.c_str(), snap.artist.c_str(), snap.durationMs);
        }
        if (snap.thumbnail && !snap.thumbnail->empty()) {
            state_.lastCover_ = snap.thumbnail;
            state_.lastCoverSource_ = CoverSource::Smtc;
            logCoverCreated(CoverSource::Smtc, state_.lastCover_);
        }
        if (!durationOnlyTrackUpdate)
            state_.hasAlbumColor_ = false;
        // 跟随专辑开启时不回退配置色：沿用上一首的专辑色直到新封面取色完成，
        // 避免歌词加载窗口期配置色闪一下再切回专辑色
        state_.lyricLoading_ = !player_source::usesMetadataLyricPath(snap.player);
        if (snap.title.empty() && snap.neteaseSongId.empty() && sourceChanged) {
            state_.lyricLoading_ = false;
            state_.lyricRequestStale_ = false;
        } else if (snap.player == SmtcPlayerType::SaltPlayer) {
            cancelLyricDebounce();
            if (!snap.title.empty()) {
                // 椒盐音乐切歌时常先更新时长、几十毫秒后再更新歌名，短防抖合并同一批事件。
                state_.lyricLoading_ = true;
                state_.lyricRequestStale_ = false;
                ++state_.requestGeneration_;
                if (timerWindow_) {
                    state_.lyricDebounceDeadline_ = GetTickCount64() + 2000;
                    state_.lyricDebounceArmed_ =
                        SetTimer(timerWindow_, kTimerLyricDebounce, kSaltLyricDebounceMs, nullptr) !=
                        0;
                }
                if (!state_.lyricDebounceArmed_)
                    startLyricRequest(snap);
            } else {
                state_.lyricRequestStale_ = false;
                ++state_.requestGeneration_;
            }
        } else if (snap.player == SmtcPlayerType::Spotify ||
                   snap.player == SmtcPlayerType::Generic) {
            // Spotify 与 Generic 会话均来自 SMTC 快照，无切歌事件批合并问题，直接请求；
            // 不能落入下方 QQ 防抖分支（onLyricDebounce 只放行 QQ/椒盐）。
            cancelLyricDebounce();
            if (!snap.title.empty()) {
                startLyricRequest(snap);
            } else {
                state_.lyricRequestStale_ = false;
                ++state_.requestGeneration_;
            }
        } else if (snap.player == SmtcPlayerType::NetEase) {
            cancelLyricDebounce();
            startLyricRequest(snap);
            if (!snap.thumbnail || snap.thumbnail->empty())
                requestNeteaseCoverFallback(snap.neteaseSongId);
        } else if (snap.player == SmtcPlayerType::Soda) {
            cancelLyricDebounce();
            startLyricRequest(snap);
        } else if (timerWindow_) {
            // QQ：等 SMTC 切歌事件批合并后再请求；期间 state_.lyricLoading_ 保持 true，
            // 界面停留在「歌词加载中…」而不是闪「暂无歌词」。
            if (state_.lyricDebounceArmed_)
                KillTimer(timerWindow_, kTimerLyricDebounce);
            state_.lyricDebounceDeadline_ = GetTickCount64() + 8000;
            state_.lyricDebounceArmed_ =
                SetTimer(timerWindow_, kTimerLyricDebounce, kLyricDebounceMs, nullptr) != 0;
            if (!state_.lyricDebounceArmed_)
                startLyricRequest(snap); // 定时器创建失败时按原逻辑立即请求
        } else {
            startLyricRequest(snap);
        }
    } else {
        if (!snap.timelineStale && snap.durationMs > 0)
            state_.currentDurationMs = snap.durationMs;
        if (newSmtcThumbnail) {
            if (state_.lastSmtcThumbnail && !state_.lastSmtcThumbnail->empty()) {
                runtime_log::writef(L"[resource][event] cover-released source=smtc bytes=%zu",
                                    state_.lastSmtcThumbnail->size());
            } else if (state_.lastCover_ && !state_.lastCover_->empty() &&
                       state_.lastCover_ != snap.thumbnail) {
                runtime_log::writef(L"[resource][event] cover-released source=%s bytes=%zu",
                                    coverSourceName(state_.lastCoverSource_),
                                    state_.lastCover_->size());
            }
            logCoverCreated(CoverSource::Smtc, snap.thumbnail);
        }
        if (snap.thumbnail && !snap.thumbnail->empty()) {
            state_.lastCover_ = snap.thumbnail;
            state_.lastCoverSource_ = CoverSource::Smtc;
        }
    }
    state_.lastSmtcThumbnail = snap.thumbnail;
    if (nativeCoverChanged)
        state_.hasAlbumColor_ = false;
    // 时间线从残留恢复可信（stale 1→0）：若当前歌词请求是在不可信期间发出的
    // （等待超时被迫发出），用可信时长立即重发，覆盖可能已被时长过滤淘汰的结果。
    if (!trackChanged && snap.player == SmtcPlayerType::QQMusic && state_.lyricRequestStale_ &&
        !snap.timelineStale && !state_.lyricDebounceArmed_ && state_.lyricLoading_ &&
        state_.currentLyrics_.empty()) {
        startLyricRequest(snap);
    }

    return {trackChanged, durationOnlyTrackUpdate, songIdentityChanged};
}

void PlaybackController::applyManualLyrics(LyricResult result, const SmtcSnapshot& snap) {
    // 手动覆盖是新的内容事务，使仍在队列中的自动歌词/封面结果失效。
    ++state_.requestGeneration_;
    cancelLyricDebounce(); // 防止挂起的切歌防抖请求到点后覆盖手动选择
    releaseCurrentLyrics();
    state_.currentLyrics_ = std::move(result.lines);
    captureSourceSecondary();
    state_.currentLyricsFromLocal_ = false;
    state_.currentLyricsFromManual_ = true;
    state_.currentLyricOrigin_ = result.info.lyricOrigin;
    state_.currentLyricInfo_ = result.info;
    state_.lyricLoading_ = false;
    updateLyricCapabilities(state_.currentLyrics_);
    logLyricsCreated(L"manual");
    publish_(snap, {.animateTransition = true, .lyricsChanged = true, .refreshSettings = true});
    runtime_log::writef(L"[lyric] manual override applied: %s", state_.currentKey.c_str());
    logState_(snap);
    // 手动选择后同样兜底封面；网易云不依赖手动候选，仍使用当前播放歌曲 ID。
    if (!state_.lastSmtcThumbnail || state_.lastSmtcThumbnail->empty()) {
        if (snap.player == SmtcPlayerType::NetEase)
            requestNeteaseCoverFallback(snap.neteaseSongId);
        else if (snap.player == SmtcPlayerType::QQMusic ||
                 player_source::usesMetadataLyricPath(snap.player)) {
            if (!result.info.albummid.empty())
                requestQqCoverFallback(result.info.albummid, snap.player);
            else
                requestQqCoverInfoFallback(snap);
        }
    }
}

bool PlaybackController::extractAlbumColor() {
    if (state_.hasAlbumColor_ || !state_.lastCover_ || state_.lastCover_->empty())
        return false;
    auto color = extractDominantColor(*state_.lastCover_);
    if (!color)
        return false;
    state_.albumColor_ = *color;
    state_.hasAlbumColor_ = true;
    runtime_log::writef(L"[color] album dominant: #%02X%02X%02X : %s", GetRValue(*color),
                        GetGValue(*color), GetBValue(*color), state_.currentKey.c_str());
    return true;
}

void PlaybackController::logLyricsCreated(const wchar_t* source) {
    if (!state_.currentLyrics_.empty())
        runtime_log::writef(L"[resource][event] lyrics-created source=%s lines=%zu", source,
                            state_.currentLyrics_.size());
}

void PlaybackController::releaseCurrentLyrics() {
    if (!state_.currentLyrics_.empty()) {
        const wchar_t* source = state_.currentLyricsFromManual_  ? L"manual"
                                : state_.currentLyricsFromLocal_ ? L"local"
                                                                 : L"online";
        runtime_log::writef(L"[resource][event] lyrics-released source=%s lines=%zu", source,
                            state_.currentLyrics_.size());
    }
    state_.currentLyrics_.clear();
    state_.sourceTranslations_.clear();
    state_.currentLyricsFromLocal_ = false;
    state_.currentLyricsFromManual_ = false;
    state_.currentLyricOrigin_ = LyricOrigin::Unknown;
    state_.currentLyricInfo_ = {};
    state_.currentLyricsFromCache_ = false;
    state_.currentLyricLoadMs_ = 0;
    state_.lyricDiagnostics_.clear();
    updateLyricCapabilities({});
    resetAiSecondary();
}

void PlaybackController::logCoverCreated(CoverSource source,
                                         const std::shared_ptr<const std::vector<uint8_t>>& cover) {
    if (!cover || cover->empty())
        return;
    const wchar_t* sourceName = coverSourceName(source);
    runtime_log::writef(L"[resource][event] cover-created source=%s bytes=%zu", sourceName,
                        cover->size());
    runtime_log::writef(L"[cover] selected source=%s track=%s bytes=%zu", sourceName,
                        state_.currentKey.c_str(), cover->size());
}

CoverProvider::ReadyCallback PlaybackController::coverReadyCallback(CoverSource source,
                                                                   bool reportFailure) {
    const std::wstring key = state_.currentKey;
    const uint64_t generation = state_.requestGeneration_;
    const DWORD thread = mainThread_;
    return [thread, key, generation, source, reportFailure](
               std::shared_ptr<const std::vector<uint8_t>> cover) {
        if ((!cover || cover->empty()) && !reportFailure)
            return;
        auto* payload = new CoverPayload{key, generation, source, std::move(cover)};
        if (!PostThreadMessageW(thread, kMsgCoverReady, 1, reinterpret_cast<LPARAM>(payload)))
            delete payload;
    };
}

void PlaybackController::requestQqCoverFallback(const std::wstring& albummid,
                                                SmtcPlayerType player) {
    if (!albummid.empty())
        coverProvider.requestAsync(
            albummid, coverReadyCallback(CoverSource::QqApi,
                                         player_source::usesMetadataLyricPath(player)));
}

void PlaybackController::requestMusicBrainzCover(const SmtcSnapshot& snap) {
    // 椒盐音乐与 Spotify 同样缺少可靠的第三方专辑标识，按专辑名查询 MusicBrainz。
    if (!player_source::usesMetadataLyricPath(snap.player))
        return;
    const auto& artist = snap.albumArtist.empty() ? snap.artist : snap.albumArtist;
    coverProvider.requestMusicBrainzAsync(snap.album, artist,
                                         coverReadyCallback(CoverSource::MusicBrainz));
}

void PlaybackController::requestQqCoverInfoFallback(const SmtcSnapshot& snap) {
    const std::wstring key = state_.currentKey;
    const uint64_t generation = state_.requestGeneration_;
    const DWORD targetThread = mainThread_;
    const int64_t durationMs = snap.timelineStale ? 0 : snap.durationMs;
    provider.requestQqSongInfoAsync(
        snap.title, snap.artist, durationMs, [targetThread, key, generation](const SongInfo& info) {
            auto* payload = new QqCoverInfoPayload{key, generation, info.albummid};
            if (!PostThreadMessageW(targetThread, kMsgQqCoverInfoReady, 0,
                                    reinterpret_cast<LPARAM>(payload)))
                delete payload;
        });
}

void PlaybackController::requestNeteaseCoverFallback(const std::wstring& songId) {
    if (!songId.empty())
        coverProvider.requestNeteaseAsync(songId, coverReadyCallback(CoverSource::NeteaseApi));
}

void PlaybackController::releaseCurrentCover() {
    if (state_.lastCover_ && !state_.lastCover_->empty())
        runtime_log::writef(L"[resource][event] cover-released source=%s bytes=%zu",
                            coverSourceName(state_.lastCoverSource_), state_.lastCover_->size());
    else if (state_.lastSmtcThumbnail && !state_.lastSmtcThumbnail->empty())
        runtime_log::writef(L"[resource][event] cover-released source=smtc bytes=%zu",
                            state_.lastSmtcThumbnail->size());
    state_.lastCover_.reset();
    state_.lastCoverSource_ = CoverSource::None;
    state_.lastSmtcThumbnail.reset();
}

void PlaybackController::releaseCurrentResources() {
    releaseCurrentLyrics();
    releaseCurrentCover();
}

void PlaybackController::updateLyricCapabilities(const std::vector<LyricLine>& lines) {
    state_.currentHasTranslation_ = false;
    state_.currentHasRomanization_ = false;
    for (const auto& line : lines) {
        state_.currentHasTranslation_ = state_.currentHasTranslation_ || !line.translation.empty();
        state_.currentHasRomanization_ =
            state_.currentHasRomanization_ || !line.romanization.empty();
    }
}

void PlaybackController::startLyricRequest(const SmtcSnapshot& snap, bool forceOnline,
                                           bool forceLocal, bool persistOrder) {
    state_.lyricLoading_ = true;
    state_.currentLyricsFromLocal_ = false;
    state_.currentLyricsFromManual_ = false;
    state_.lyricRequestStale_ = snap.timelineStale;
    state_.lyricDiagnostics_.clear();
    state_.currentLyricLoadMs_ = 0;
    resetAiSecondary();
    ++state_.requestGeneration_;
    logState_(snap);
    // 前置识别的播放器先由 AI 识别歌名，结果返回后再带检索词发起请求。
    if (aiTrackMatchSource_ && aiTrackMatchAllowed(snap)) {
        const std::optional<AiTrackMatchOptions> options = aiTrackMatchSource_(snap, true);
        if (options && requestAiTrackMatch(*options, snap)) {
            state_.aiTrackMatch_.identifyFirst = true;
            state_.aiTrackMatch_.forceOnline = forceOnline;
            state_.aiTrackMatch_.forceLocal = forceLocal;
            state_.aiTrackMatch_.persistOrder = persistOrder;
            return;
        }
    }
    dispatchLyricRequest(snap, forceOnline, forceLocal, persistOrder, {});
}

void PlaybackController::dispatchLyricRequest(const SmtcSnapshot& snap, bool forceOnline,
                                              bool forceLocal, bool persistOrder,
                                              const LyricQueryHint& hint) {
    state_.lyricRequestStale_ = snap.timelineStale;
    const int64_t durationMs = snap.timelineStale ? 0 : snap.durationMs;
    auto postLyricResult = lyricResultPoster();
    using Order = LyricProvider::OrderPreference;
    const Order order = forceLocal    ? Order::PreferLocal
                        : forceOnline ? Order::PreferOnline
                                      : Order::Default;
    if (snap.player == SmtcPlayerType::NetEase) {
        provider.requestNeteaseAsync(snap.neteaseSongId, snap.title, snap.artist, snap.album,
                                     durationMs, postLyricResult, order, persistOrder,
                                     snap.sourceAppUserModelId, hint);
    } else if (snap.player == SmtcPlayerType::Soda) {
        provider.requestSodaAsync(snap.title, snap.artist, snap.album, durationMs, postLyricResult,
                                  order, persistOrder, snap.sourceAppUserModelId, hint);
    } else {
        using Source = LyricProvider::RequestSource;
        const Source source = snap.player == SmtcPlayerType::SaltPlayer ? Source::SaltPlayer
                              : snap.player == SmtcPlayerType::Spotify  ? Source::Spotify
                              : snap.player == SmtcPlayerType::Generic  ? Source::Generic
                                                                        : Source::Default;
        provider.requestAsync(snap.title, snap.artist, durationMs, postLyricResult, source,
                              persistOrder, snap.album, order, snap.sourceAppUserModelId, hint);
    }
}

LyricProvider::ReadyCallback PlaybackController::lyricResultPoster() const {
    return [threadId = mainThread_, requestKey = state_.currentKey,
            generation = state_.requestGeneration_](LyricResult result) {
        auto* payload = new LyricPayload{requestKey, generation, std::move(result)};
        if (!PostThreadMessageW(threadId, kMsgLyricReady, 0, reinterpret_cast<LPARAM>(payload)))
            delete payload;
    };
}

void PlaybackController::cancelLyricDebounce() {
    if (state_.lyricDebounceArmed_ && timerWindow_)
        KillTimer(timerWindow_, kTimerLyricDebounce);
    state_.lyricDebounceArmed_ = false;
}

void PlaybackController::onLyricDebounce() {
    if (!state_.lyricDebounceArmed_)
        return;
    state_.lyricDebounceArmed_ = false;
    SmtcSnapshot snap = snapshot_();
    if (!snap.sessionAlive || snap.sessionGeneration != currentSessionGeneration_ ||
        snap.sourceAppUserModelId != currentSourceAppId_ ||
        (snap.player != SmtcPlayerType::QQMusic && snap.player != SmtcPlayerType::SaltPlayer))
        return;
    if (snap.title.empty()) {
        if (snap.player == SmtcPlayerType::SaltPlayer) {
            if (timerWindow_ && GetTickCount64() < state_.lyricDebounceDeadline_) {
                state_.lyricDebounceArmed_ =
                    SetTimer(timerWindow_, kTimerLyricDebounce, kSaltLyricDebounceMs, nullptr) != 0;
                if (state_.lyricDebounceArmed_)
                    return;
            }
            state_.lyricLoading_ = false;
            publish_(snap, {});
            logState_(snap);
        }
        return;
    }
    if (makeTrackKey(snap) != state_.currentKey)
        return;
    if (snap.player == SmtcPlayerType::QQMusic && snap.timelineStale &&
        GetTickCount64() < state_.lyricDebounceDeadline_) {
        // 时间线仍是旧歌残留：durationMs 不可信， lyric 请求的时长过滤会
        // 把正确候选全部淘汰（失败会先闪「暂无歌词」）。继续等新时间线。
        if (timerWindow_)
            state_.lyricDebounceArmed_ =
                SetTimer(timerWindow_, kTimerLyricDebounce, kLyricDebounceMs, nullptr) != 0;
        return;
    }
    startLyricRequest(snap);
}

void PlaybackController::onLyricReady(std::unique_ptr<LyricPayload> payload) {
    if (!payload || payload->key != state_.currentKey ||
        payload->requestGeneration != state_.requestGeneration_)
        return;
    SmtcSnapshot snap = snapshot_();
    if (!matchesCurrentTrack(snap))
        return;

    state_.lyricLoading_ = false;
    std::wstring coverAlbummid;
    state_.currentLyricLoadMs_ = payload->result.elapsedMs;
    state_.lyricDiagnostics_ = payload->result.diagnostics;
    if (payload->result.ok) {
        state_.currentLyrics_ = std::move(payload->result.lines);
        captureSourceSecondary();
        state_.currentLyricsFromLocal_ = payload->result.fromLocal;
        state_.currentLyricsFromManual_ = payload->result.fromManual;
        state_.currentLyricOrigin_ = payload->result.info.lyricOrigin;
        state_.currentLyricInfo_ = payload->result.info;
        state_.currentLyricsFromCache_ = payload->result.fromCache;
        updateLyricCapabilities(state_.currentLyrics_);
        logLyricsCreated(state_.currentLyricsFromManual_  ? L"manual"
                         : state_.currentLyricsFromLocal_ ? L"local"
                                                          : L"online");
        runtime_log::writef(L"[lyric] loaded %zu lines: %s", state_.currentLyrics_.size(),
                            state_.currentKey.c_str());
        coverAlbummid = std::move(payload->result.info.albummid);
    } else {
        if (state_.lyricRequestStale_) {
            // 时间线不可信期间发出的请求：失败大概率是旧时长触发候选的 15 秒
            // 时长过滤，不能据此判定「暂无歌词」。保持「加载中」，等新时间线
            // 可信后由 onSmtcChanged 的重试分支用正确时长重发。
            state_.lyricLoading_ = true;
            publish_(snap, {.refreshSettings = true});
            logState_(snap);
            return;
        }
        // 常规匹配失败后由 AI 识别实际歌名再检索一次；等待期间保持「加载中」。
        if (aiTrackMatchSource_ && aiTrackMatchAllowed(snap)) {
            const std::optional<AiTrackMatchOptions> options = aiTrackMatchSource_(snap, false);
            if (options && requestAiTrackMatch(*options, snap)) {
                publish_(snap, {.refreshSettings = true});
                logState_(snap);
                return;
            }
        }
        releaseCurrentLyrics();
        state_.currentLyricLoadMs_ = payload->result.elapsedMs;
        state_.lyricDiagnostics_ = payload->result.diagnostics;
        runtime_log::writef(L"[lyric] not found: %s", state_.currentKey.c_str());
    }
    // SMTC 没有封面时，使用已匹配的专辑标识或单独查询曲目信息。
    if ((snap.player == SmtcPlayerType::QQMusic ||
         player_source::usesMetadataLyricPath(snap.player)) &&
        (!snap.thumbnail || snap.thumbnail->empty()) &&
        (!state_.lastSmtcThumbnail || state_.lastSmtcThumbnail->empty()) &&
        (!state_.lastCover_ || state_.lastCover_->empty())) {
        if (!coverAlbummid.empty())
            requestQqCoverFallback(coverAlbummid, snap.player);
        else
            requestQqCoverInfoFallback(snap);
    }
    publish_(snap, {.animateTransition = true, .lyricsChanged = true, .refreshSettings = true});
    logState_(snap);
}

bool PlaybackController::aiTrackMatchAllowed(const SmtcSnapshot& snap) const {
    return !state_.currentKey.empty() && !state_.lyricRequestStale_ && !snap.timelineStale &&
           !snap.title.empty() &&
           state_.aiTrackMatch_.requestGeneration != state_.requestGeneration_;
}

bool PlaybackController::canStartAiTrackMatch() const {
    if (state_.lyricLoading_ || !state_.currentLyrics_.empty() || state_.currentKey.empty())
        return false;
    const SmtcSnapshot snap = snapshot_();
    return matchesCurrentTrack(snap) && aiTrackMatchAllowed(snap);
}

bool PlaybackController::startAiTrackMatch() {
    if (!aiTrackMatchSource_ || !canStartAiTrackMatch())
        return false;
    const SmtcSnapshot snap = snapshot_();
    const std::optional<AiTrackMatchOptions> options = aiTrackMatchSource_(snap, false);
    if (!options || !requestAiTrackMatch(*options, snap))
        return false;
    publish_(snap, {.lyricsChanged = true, .refreshSettings = true});
    logState_(snap);
    return true;
}

bool PlaybackController::requestAiTrackMatch(const AiTrackMatchOptions& options,
                                             const SmtcSnapshot& snap) {
    if (options.service.apiKey.empty())
        return false;
    state_.aiTrackMatch_ = AiTrackMatchState{state_.requestGeneration_, true};
    state_.lyricLoading_ = true;

    AiTrackMatchRequest request;
    request.service = options.service;
    request.title = snap.title;
    request.artist = snap.artist;
    request.album = snap.album;
    request.albumArtist = snap.albumArtist;
    request.sourceApp = snap.sourceAppUserModelId;
    request.durationMs = snap.durationMs;
    request.cacheDir = options.cacheDir;
    auto postResult = [threadId = mainThread_, key = state_.currentKey,
                       generation = state_.requestGeneration_](AiTrackMatchResult result) {
        auto* payload = new AiTrackMatchPayload{key, generation, std::move(result)};
        if (!PostThreadMessageW(threadId, kMsgAiTrackMatchReady, 0,
                                reinterpret_cast<LPARAM>(payload)))
            delete payload;
    };
    runtime_log::writef(L"[lyric][ai-match] request title=\"%ls\" artist=\"%ls\": %s",
                        snap.title.c_str(), snap.artist.c_str(), state_.currentKey.c_str());
    aiTrackMatchProvider_.requestAsync(std::move(request), std::move(postResult));
    return true;
}

void PlaybackController::onAiTrackMatchReady(std::unique_ptr<AiTrackMatchPayload> payload) {
    if (!payload || payload->key != state_.currentKey ||
        payload->requestGeneration != state_.requestGeneration_ ||
        state_.aiTrackMatch_.requestGeneration != payload->requestGeneration ||
        !state_.aiTrackMatch_.pending)
        return;
    state_.aiTrackMatch_.pending = false;
    const SmtcSnapshot snap = snapshot_();
    if (!matchesCurrentTrack(snap))
        return;
    if (state_.aiTrackMatch_.identifyFirst) {
        // 前置识别：识别成功时带检索词请求（检索词未命中会再按原始元数据查找），失败直接回退。
        LyricQueryHint hint;
        if (payload->result.found)
            hint = {payload->result.title, payload->result.artist};
        else
            runtime_log::writef(L"[lyric][ai-match] identify-first fallback: %s",
                                state_.currentKey.c_str());
        dispatchLyricRequest(snap, state_.aiTrackMatch_.forceOnline,
                             state_.aiTrackMatch_.forceLocal, state_.aiTrackMatch_.persistOrder,
                             hint);
        return;
    }
    if (!payload->result.found) {
        finishAiTrackMatchMiss();
        return;
    }
    // 重试沿用本次请求代次和曲目键，结果经 onLyricReady 统一接收；再次失败即显示无歌词。
    const int64_t durationMs = snap.timelineStale ? 0 : snap.durationMs;
    provider.requestOnlineQueryAsync(snap.player, snap.title, snap.artist, snap.album, durationMs,
                                     snap.neteaseSongId, payload->result.title,
                                     payload->result.artist, lyricResultPoster());
}

void PlaybackController::discardAiTrackMatch() {
    if (!state_.aiTrackMatch_.pending ||
        state_.aiTrackMatch_.requestGeneration != state_.requestGeneration_)
        return;
    state_.aiTrackMatch_.pending = false;
    runtime_log::writef(L"[lyric][ai-match] discarded: %s", state_.currentKey.c_str());
    if (state_.aiTrackMatch_.identifyFirst) {
        const SmtcSnapshot snap = snapshot_();
        if (matchesCurrentTrack(snap))
            dispatchLyricRequest(snap, state_.aiTrackMatch_.forceOnline,
                                 state_.aiTrackMatch_.forceLocal,
                                 state_.aiTrackMatch_.persistOrder, {});
        return;
    }
    finishAiTrackMatchMiss();
}

void PlaybackController::finishAiTrackMatchMiss() {
    LyricResult result;
    result.elapsedMs = state_.currentLyricLoadMs_;
    result.diagnostics = state_.lyricDiagnostics_;
    onLyricReady(std::make_unique<LyricPayload>(
        LyricPayload{state_.currentKey, state_.requestGeneration_, std::move(result)}));
}

void PlaybackController::onQqCoverInfoReady(std::unique_ptr<QqCoverInfoPayload> payload) {
    if (!payload || payload->key != state_.currentKey ||
        payload->requestGeneration != state_.requestGeneration_)
        return;
    SmtcSnapshot snap = snapshot_();
    if (!matchesCurrentTrack(snap) ||
        (snap.thumbnail && !snap.thumbnail->empty()) ||
        (state_.lastSmtcThumbnail && !state_.lastSmtcThumbnail->empty()) ||
        (state_.lastCover_ && !state_.lastCover_->empty()))
        return;
    if (payload->albummid.empty()) {
        runtime_log::writef(L"[cover][QQ] no albummid from song-info: %s",
                            state_.currentKey.c_str());
        requestMusicBrainzCover(snap);
        return;
    }
    requestQqCoverFallback(payload->albummid, snap.player);
}

void PlaybackController::onCoverReady(std::unique_ptr<CoverPayload> payload) {
    if (!payload || payload->key != state_.currentKey ||
        payload->requestGeneration != state_.requestGeneration_)
        return; // 已切歌或重新加载，丢弃过期封面
    SmtcSnapshot snap = snapshot_();
    if (!matchesCurrentTrack(snap))
        return;
    if ((snap.thumbnail && !snap.thumbnail->empty()) ||
        (state_.lastSmtcThumbnail && !state_.lastSmtcThumbnail->empty()))
        return; // SMTC 已提供有效封面，优先使用
    if (!payload->cover || payload->cover->empty()) {
        if (payload->source == CoverSource::QqApi && !state_.lastCover_)
            requestMusicBrainzCover(snap);
        return;
    }
    if (payload->source == CoverSource::MusicBrainz && state_.lastCover_)
        return;
    state_.lastCover_ = payload->cover;
    state_.lastCoverSource_ = payload->source;
    logCoverCreated(payload->source, state_.lastCover_);
    publish_(snap, {.animateTransition = true});
    coverChanged_();
    logState_(snap);
}

void PlaybackController::reloadCurrentLyrics(bool forceOnline, bool forceLocal,
                                             bool persistOrder) {
    const SmtcSnapshot snap = snapshot_();
    if (!snap.sessionAlive || snap.sessionGeneration != currentSessionGeneration_ ||
        snap.sourceAppUserModelId != currentSourceAppId_ || state_.currentKey.empty() ||
        (snap.title.empty() && snap.neteaseSongId.empty()) || snap.timelineStale ||
        makeTrackKey(snap) != state_.currentKey ||
        (forceOnline && !state_.currentLyricsFromLocal_) ||
        (forceLocal && (state_.currentLyricsFromLocal_ || state_.currentLyricsFromManual_)))
        return;

    runtime_log::writef(L"[action][lyrics] reload force-online=%d force-local=%d persist-order=%d",
                        forceOnline ? 1 : 0, forceLocal ? 1 : 0, persistOrder ? 1 : 0);
    cancelLyricDebounce();
    releaseCurrentLyrics();
    state_.lyricLoading_ = true;
    startLyricRequest(snap, forceOnline, forceLocal, persistOrder);
    publish_(snap, {.lyricsChanged = true, .refreshSettings = true});
}

AiSecondaryTaskState& PlaybackController::aiSecondaryTaskMutable(AiSecondaryKind kind) {
    return kind == AiSecondaryKind::Translation ? state_.aiTranslation_ : state_.aiRomanization_;
}

const AiSecondaryTaskState& PlaybackController::aiSecondaryTask(AiSecondaryKind kind) const {
    return kind == AiSecondaryKind::Translation ? state_.aiTranslation_ : state_.aiRomanization_;
}

void PlaybackController::resetAiSecondary() {
    state_.aiTranslation_ = {};
    state_.aiRomanization_ = {};
}

void PlaybackController::captureSourceSecondary() {
    state_.sourceTranslations_.clear();
    state_.sourceTranslations_.reserve(state_.currentLyrics_.size());
    for (const auto& line : state_.currentLyrics_)
        state_.sourceTranslations_.push_back(line.translation);
}

bool PlaybackController::sourceHasTranslation() const {
    return std::any_of(state_.sourceTranslations_.begin(), state_.sourceTranslations_.end(),
                       [](const std::wstring& text) { return !text.empty(); });
}

bool PlaybackController::canRequestAiSecondary(AiSecondaryKind kind,
                                               const AiSecondaryOptions& options) const {
    if (state_.lyricLoading_ || state_.currentKey.empty() || state_.currentLyrics_.empty())
        return false;
    if (aiSecondaryTask(kind).pending)
        return false;
    if (kind == AiSecondaryKind::Translation) {
        const bool applied =
            std::any_of(state_.currentLyrics_.begin(), state_.currentLyrics_.end(),
                        [](const LyricLine& line) { return line.translationAi; });
        if (applied || (!options.alwaysTranslate && sourceHasTranslation()))
            return false;
    } else if (state_.currentHasRomanization_) {
        return false;
    }
    return ai_secondary::eligible(state_.currentLyrics_, kind, options.language, options.style);
}

bool PlaybackController::requestAiSecondary(AiSecondaryKind kind, const AiServiceConfig& service,
                                            const AiSecondaryOptions& options, bool cacheOnly,
                                            bool retryFailed) {
    if (!canRequestAiSecondary(kind, options))
        return false;
    AiSecondaryTaskState& task = aiSecondaryTaskMutable(kind);
    if ((task.failed && !retryFailed) || (cacheOnly && task.cacheChecked))
        return false;
    task.pending = true;
    task.cacheOnly = cacheOnly;
    task.failed = false;
    task.error.clear();
    task.generation = ++state_.aiGeneration_;

    AiSecondaryRequest request;
    request.service = service;
    request.kind = kind;
    request.language = options.language;
    request.style = options.style;
    request.cacheOnly = cacheOnly;
    request.title = state_.currentTitle;
    request.artist = state_.currentArtist;
    request.cacheDir = options.cacheDir;
    request.lines.reserve(state_.currentLyrics_.size());
    for (const auto& line : state_.currentLyrics_)
        request.lines.push_back(line.text);
    auto postResult = [threadId = mainThread_, key = state_.currentKey,
                       requestGeneration = state_.requestGeneration_,
                       aiGeneration = task.generation,
                       hash = ai_secondary::contentHash(state_.currentLyrics_),
                       kind](AiSecondaryResult result) {
        auto* payload = new AiSecondaryPayload{key,  requestGeneration, aiGeneration,
                                               hash, kind,              std::move(result)};
        if (!PostThreadMessageW(threadId, kMsgAiSecondaryReady, 0,
                                reinterpret_cast<LPARAM>(payload)))
            delete payload;
    };
    runtime_log::writef(L"[lyric][ai] request kind=%ls style=%S cache-only=%d retry=%d lines=%zu: %s",
                        kind == AiSecondaryKind::Translation ? L"translation" : L"romanization",
                        aiTranslationStyleCode(options.style), cacheOnly ? 1 : 0,
                        retryFailed ? 1 : 0, request.lines.size(), state_.currentKey.c_str());
    aiProvider_.requestAsync(std::move(request), std::move(postResult));
    return true;
}

void PlaybackController::onAiSecondaryReady(std::unique_ptr<AiSecondaryPayload> payload) {
    if (!payload || payload->key != state_.currentKey ||
        payload->requestGeneration != state_.requestGeneration_)
        return;
    AiSecondaryTaskState& task = aiSecondaryTaskMutable(payload->kind);
    if (!task.pending || task.generation != payload->aiGeneration)
        return;
    task.pending = false;
    const bool cacheOnly = task.cacheOnly;
    task.cacheOnly = false;
    SmtcSnapshot snap = snapshot_();
    if (!matchesCurrentTrack(snap) ||
        payload->contentHash != ai_secondary::contentHash(state_.currentLyrics_))
        return;
    if (payload->result.cacheMiss) {
        // 仅查缓存未命中不算失败；同一首歌在配置变化前不再重复查缓存。
        task.cacheChecked = cacheOnly;
        publish_(snap, {.refreshSettings = true});
        return;
    }

    const bool translation = payload->kind == AiSecondaryKind::Translation;
    size_t filled = 0;
    if (payload->result.ok) {
        for (const auto& text : payload->result.lines)
            filled += text.empty() ? 0 : 1;
    }
    if (filled == 0) {
        task.failed = true;
        task.error = payload->result.ok ? L"AI 没有返回可用内容" : payload->result.error;
        publish_(snap, {.refreshSettings = true});
        return;
    }
    // 请求只在该类型整首缺失或「始终使用 AI 翻译」时发出，结果整首替换当前显示内容；
    // 来源翻译保留在 sourceTranslations_，撤销 AI 结果时恢复。
    auto& texts = payload->result.lines;
    for (size_t i = 0; i < state_.currentLyrics_.size(); ++i) {
        LyricLine& line = state_.currentLyrics_[i];
        std::wstring text = i < texts.size() ? std::move(texts[i]) : std::wstring();
        const bool fromAi = !text.empty();
        (translation ? line.translation : line.romanization) = std::move(text);
        (translation ? line.translationAi : line.romanizationAi) = fromAi;
    }
    updateLyricCapabilities(state_.currentLyrics_);
    runtime_log::writef(L"[lyric][ai] applied kind=%ls lines=%zu source=%ls: %s",
                        translation ? L"translation" : L"romanization", filled,
                        payload->result.fromCache ? L"cache" : L"service",
                        state_.currentKey.c_str());
    publish_(snap, {.lyricsChanged = true, .refreshSettings = true});
    logState_(snap);
}

bool PlaybackController::discardAiSecondary(bool translation, bool romanization) {
    bool removed = false;
    for (size_t i = 0; i < state_.currentLyrics_.size(); ++i) {
        LyricLine& line = state_.currentLyrics_[i];
        if (translation) {
            const std::wstring& source =
                i < state_.sourceTranslations_.size() ? state_.sourceTranslations_[i]
                                                      : std::wstring();
            if (line.translationAi || line.translation != source) {
                line.translation = source;
                line.translationAi = false;
                removed = true;
            }
        }
        if (romanization && line.romanizationAi) {
            line.romanization.clear();
            line.romanizationAi = false;
            removed = true;
        }
    }
    if (translation)
        state_.aiTranslation_ = {};
    if (romanization)
        state_.aiRomanization_ = {};
    if (!removed)
        return false;
    updateLyricCapabilities(state_.currentLyrics_);
    const SmtcSnapshot snap = snapshot_();
    publish_(snap, {.lyricsChanged = true, .refreshSettings = true});
    logState_(snap);
    return true;
}
