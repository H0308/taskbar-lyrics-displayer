#include "media/ws_extension_client.h"

#include "logging/runtime_logger.h"
#include "logging/ui_timing.h"
#include "util/text_encoding.h"

#include <winhttp.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <string_view>

namespace {

using json = nlohmann::json;

constexpr size_t kMaxMessageBytes = 4u * 1024u * 1024u; // 4 MiB 单帧上限（容许大队列 JSON）
constexpr size_t kReceiveChunkBytes = 16u * 1024u;
constexpr int kBackoffSeconds[] = {1, 2, 4, 8};

int64_t currentUtcMs() {
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER ui{};
    ui.LowPart = ft.dwLowDateTime;
    ui.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff100ns = 116444736000000000ULL;
    if (ui.QuadPart < kEpochDiff100ns)
        return 0;
    return static_cast<int64_t>((ui.QuadPart - kEpochDiff100ns) / 10000ULL);
}

bool parseHexColor(std::string_view text, COLORREF& out) {
    if (!text.empty() && text.front() == '#')
        text.remove_prefix(1);
    if (text.size() != 6)
        return false;
    auto hexDigit = [](char c) -> int {
        if (c >= '0' && c <= '9')
            return c - '0';
        if (c >= 'a' && c <= 'f')
            return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F')
            return 10 + (c - 'A');
        return -1;
    };
    int v[6]{};
    for (int i = 0; i < 6; ++i) {
        v[i] = hexDigit(text[i]);
        if (v[i] < 0)
            return false;
    }
    const BYTE r = static_cast<BYTE>((v[0] << 4) | v[1]);
    const BYTE g = static_cast<BYTE>((v[2] << 4) | v[3]);
    const BYTE b = static_cast<BYTE>((v[4] << 4) | v[5]);
    out = RGB(r, g, b);
    return true;
}

std::wstring readWString(const json& obj, const char* key) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_string())
        return {};
    return text_encoding::toWide(it->get_ref<const std::string&>());
}

int64_t readInt64(const json& obj, const char* key, int64_t fallback = 0) {
    const auto it = obj.find(key);
    if (it == obj.end())
        return fallback;
    if (it->is_number_integer())
        return it->get<int64_t>();
    if (it->is_number_unsigned())
        return static_cast<int64_t>(it->get<uint64_t>());
    if (it->is_number_float())
        return static_cast<int64_t>(std::llround(it->get<double>()));
    return fallback;
}

double readDouble(const json& obj, const char* key, double fallback = 1.0) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_number())
        return fallback;
    const double value = it->get<double>();
    return std::isfinite(value) && value > 0.0 ? value : fallback;
}

bool readBool(const json& obj, const char* key, bool fallback = false) {
    const auto it = obj.find(key);
    if (it == obj.end() || !it->is_boolean())
        return fallback;
    return it->get<bool>();
}

std::wstring toLowerWide(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(towlower(c)); });
    return text;
}

void parseLikeTargets(const json& arr, std::vector<WsLikeTarget>& out) {
    out.clear();
    if (!arr.is_array())
        return;
    out.reserve(arr.size());
    for (const auto& entry : arr) {
        if (!entry.is_object())
            continue;
        WsLikeTarget item;
        item.target = toLowerWide(readWString(entry, "target"));
        if (item.target.empty())
            continue;
        item.label = readWString(entry, "label");
        item.platform = toLowerWide(readWString(entry, "platform"));
        item.available = readBool(entry, "available", true);
        item.isLiked = readBool(entry, "isLiked", false);
        item.reason = readWString(entry, "reason");
        out.push_back(std::move(item));
    }
}

void parsePalette(const json& arr, std::vector<COLORREF>& out) {
    out.clear();
    if (!arr.is_array())
        return;
    for (const auto& entry : arr) {
        if (!entry.is_string())
            continue;
        COLORREF color{};
        if (parseHexColor(entry.get_ref<const std::string&>(), color))
            out.push_back(color);
    }
}

void parseTrack(const json& j, bool& hasTrack, WsExtensionTrack& out) {
    if (j.is_null() || !j.is_object()) {
        hasTrack = false;
        out = {};
        return;
    }
    hasTrack = true;
    out = {};
    out.id = readWString(j, "id");
    out.source = toLowerWide(readWString(j, "source"));
    out.rawId = readWString(j, "rawId");
    if (out.rawId.empty())
        out.rawId = readWString(j, "mediaMid");
    out.songId = readInt64(j, "songId", 0);
    out.title = readWString(j, "title");
    out.artist = readWString(j, "artist");
    out.album = readWString(j, "album");
    out.durationMs = std::max<int64_t>(0, readInt64(j, "durationMs", 0));
    out.isLiked = readBool(j, "isLiked", false);
    if (const auto pit = j.find("palette"); pit != j.end())
        parsePalette(*pit, out.palette);
}

std::shared_ptr<const std::vector<WsExtensionLyricLine>> parseLyrics(const json& arr) {
    auto out = std::make_shared<std::vector<WsExtensionLyricLine>>();
    if (!arr.is_array())
        return out;
    out->reserve(arr.size());
    for (const auto& entry : arr) {
        if (!entry.is_object())
            continue;
        WsExtensionLyricLine line;
        line.startMs = std::max<int64_t>(0, readInt64(entry, "startMs", 0));
        line.endMs = std::max<int64_t>(line.startMs, readInt64(entry, "endMs", line.startMs));
        line.text = readWString(entry, "text");
        line.translation = readWString(entry, "translation");
        if (const auto wit = entry.find("words"); wit != entry.end() && wit->is_array()) {
            line.words.reserve(wit->size());
            for (const auto& w : *wit) {
                if (!w.is_object())
                    continue;
                WsExtensionWord word;
                word.startMs = std::max<int64_t>(0, readInt64(w, "startMs", 0));
                word.endMs = std::max<int64_t>(word.startMs, readInt64(w, "endMs", word.startMs));
                word.text = readWString(w, "text");
                line.words.push_back(std::move(word));
            }
        }
        out->push_back(std::move(line));
    }
    return out;
}

std::shared_ptr<const std::vector<WsExtensionQueueItem>> parseQueue(const json& arr) {
    auto out = std::make_shared<std::vector<WsExtensionQueueItem>>();
    if (!arr.is_array())
        return out;
    out->reserve(arr.size());
    for (const auto& entry : arr) {
        if (!entry.is_object())
            continue;
        WsExtensionQueueItem item;
        item.id = readWString(entry, "id");
        item.title = readWString(entry, "title");
        item.artist = readWString(entry, "artist");
        item.album = readWString(entry, "album");
        item.durationMs = std::max<int64_t>(0, readInt64(entry, "durationMs", 0));
        item.isLiked = readBool(entry, "isLiked", false);
        item.platformLiked = readBool(entry, "platformLiked", false);
        item.source = readWString(entry, "source");
        out->push_back(std::move(item));
    }
    return out;
}

void parsePlayMode(const json& obj, WsRepeatMode& repeat, bool& shuffle) {
    if (!obj.is_object())
        return;
    if (const auto rit = obj.find("repeat"); rit != obj.end() && rit->is_string()) {
        const auto& mode = rit->get_ref<const std::string&>();
        if (mode == "one")
            repeat = WsRepeatMode::One;
        else if (mode == "list")
            repeat = WsRepeatMode::List;
        else
            repeat = WsRepeatMode::Off;
    }
    if (const auto sit = obj.find("shuffle"); sit != obj.end() && sit->is_boolean())
        shuffle = sit->get<bool>();
}

void applyTimelineAnchor(const json& msg, WsExtensionSnapshot& state) {
    const uint64_t nowMono = runtime_log::uiTimeMs();
    int64_t pos = std::max<int64_t>(0, readInt64(msg, "positionMs", state.positionMs));
    const int64_t dur = std::max<int64_t>(0, readInt64(msg, "durationMs", state.durationMs));
    const bool playing = readBool(msg, "isPlaying", state.isPlaying);
    const double rate = readDouble(msg, "playbackRate", state.playbackRate);
    const int64_t ts = readInt64(msg, "timestampMs", 0);
    if (playing && ts > 0) {
        const int64_t nowUtc = currentUtcMs();
        const int64_t elapsedUtc = nowUtc - ts;
        // 仅在合理误差窗口内补偿传输延迟，避免系统时间跳变导致进度异常。
        if (elapsedUtc > 0 && elapsedUtc < 5000)
            pos += static_cast<int64_t>(static_cast<double>(elapsedUtc) * rate);
    }
    if (dur > 0)
        pos = std::min(pos, dur);
    state.isPlaying = playing;
    state.positionMs = pos;
    state.durationMs = dur;
    state.playbackRate = rate;
    state.sampledAtMs = nowMono;
}

void applyColors(const json& msg, WsExtensionSnapshot& state) {
    if (const auto dit = msg.find("dominantColor"); dit != msg.end() && dit->is_string()) {
        COLORREF color{};
        if (parseHexColor(dit->get_ref<const std::string&>(), color)) {
            state.hasDominantColor = true;
            state.dominantColor = color;
        }
    }
    if (const auto pit = msg.find("palette"); pit != msg.end()) {
        parsePalette(*pit, state.palette);
        if (!state.hasDominantColor && !state.palette.empty()) {
            state.hasDominantColor = true;
            state.dominantColor = state.palette.front();
        }
    }
}

void closeWinHttpHandle(HINTERNET& handle) {
    if (handle) {
        WinHttpCloseHandle(handle);
        handle = nullptr;
    }
}

} // namespace

struct WsExtensionClient::Handles {
    HINTERNET session = nullptr;
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;
    HINTERNET websocket = nullptr;

    void closeAll() {
        closeWinHttpHandle(websocket);
        closeWinHttpHandle(request);
        closeWinHttpHandle(connect);
        closeWinHttpHandle(session);
    }
};

WsExtensionClient::WsExtensionClient() : latest_(std::make_shared<WsExtensionSnapshot>()) {}

WsExtensionClient::~WsExtensionClient() {
    stop();
}

void WsExtensionClient::setUpdateCallback(UpdateCallback cb) {
    std::lock_guard<std::mutex> lk(stateMtx_);
    onUpdate_ = std::move(cb);
}

bool WsExtensionClient::normalizeHost(std::wstring_view input, std::wstring& normalized) {
    const size_t begin = input.find_first_not_of(L" \t\r\n");
    if (begin == std::wstring_view::npos) {
        normalized.clear();
        return true;
    }
    std::wstring_view trimmed =
        input.substr(begin, input.find_last_not_of(L" \t\r\n") - begin + 1);
    if (trimmed.front() == L'[' || trimmed.back() == L']') {
        if (trimmed.size() <= 2 || trimmed.front() != L'[' || trimmed.back() != L']')
            return false;
        trimmed = trimmed.substr(1, trimmed.size() - 2);
        if (trimmed.empty())
            return false;
        // 方括号包裹仅用于 IPv6 字面量。
        if (trimmed.find(L':') == std::wstring_view::npos)
            return false;
    }
    if (trimmed.size() > 255)
        return false;
    size_t colonCount = 0;
    for (wchar_t ch : trimmed) {
        if (ch <= 0x20 || ch == 0x7F || ch == L'/' || ch == L'\\' || ch == L'?' ||
            ch == L'#' || ch == L'@' || ch == L'[' || ch == L']')
            return false;
        if (ch == L':')
            ++colonCount;
    }
    // 单个冒号视为误填 host:port；IPv6 至少包含两个冒号。
    if (colonCount == 1)
        return false;
    normalized.assign(trimmed);
    return true;
}

void WsExtensionClient::setConfig(bool active, std::wstring host, uint16_t port,
                                  std::wstring token) {
    std::wstring normalizedHost;
    if (!normalizeHost(host, normalizedHost) || normalizedHost.empty())
        normalizedHost = kDefaultHost;
    if (port == 0)
        port = kDefaultPort;
    std::thread oldWorker;
    {
        std::lock_guard<std::mutex> lk(controlMtx_);
        if (stopping_.load(std::memory_order_acquire))
            return;
        if (active == active_.load(std::memory_order_acquire) &&
            (!active || (normalizedHost == host_ && port == port_ && token == token_)))
            return;
        active_.store(active, std::memory_order_release);
        host_ = std::move(normalizedHost);
        port_ = port;
        token_ = std::move(token);
        const uint64_t newRunId = runId_.fetch_add(1, std::memory_order_acq_rel) + 1;
        const std::wstring newHost = host_;
        const std::wstring newToken = token_;
        oldWorker = std::move(worker_);
        closeActiveHandles();
        controlCv_.notify_all();
        if (active) {
            authFailed_.store(false, std::memory_order_release);
            // 先回收上一个工作线程再启动新线程，避免两个线程并发写状态。
            if (oldWorker.joinable()) {
                controlMtx_.unlock();
                oldWorker.join();
                controlMtx_.lock();
                if (stopping_.load(std::memory_order_acquire) ||
                    runId_.load(std::memory_order_acquire) != newRunId ||
                    !active_.load(std::memory_order_acquire))
                    return;
            }
            worker_ =
                std::thread(&WsExtensionClient::workerLoop, this, newRunId, newHost, port_, newToken);
            return;
        }
    }
    if (oldWorker.joinable())
        oldWorker.join();
    WsExtensionSnapshot disconnected;
    disconnected.connected = false;
    disconnected.authFailed = false;
    connected_.store(false, std::memory_order_release);
    authFailed_.store(false, std::memory_order_release);
    publishSnapshot(disconnected, true);
}

void WsExtensionClient::stop() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lk(controlMtx_);
        stopping_.store(true, std::memory_order_release);
        active_.store(false, std::memory_order_release);
        runId_.fetch_add(1, std::memory_order_acq_rel);
        toJoin = std::move(worker_);
        closeActiveHandles();
        controlCv_.notify_all();
    }
    if (toJoin.joinable())
        toJoin.join();
    connected_.store(false, std::memory_order_release);
}

void WsExtensionClient::closeActiveHandles() {
    std::unique_ptr<Handles> old;
    // 与 sendCommandJson 保持一致的锁序：sendMtx_ -> handleMtx_，防止发送期间关闭句柄。
    std::lock_guard<std::mutex> sendLk(sendMtx_);
    {
        std::lock_guard<std::mutex> lk(handleMtx_);
        old = std::move(handles_);
    }
    if (old)
        old->closeAll();
}

std::shared_ptr<const WsExtensionSnapshot> WsExtensionClient::snapshot() const {
    std::lock_guard<std::mutex> lk(stateMtx_);
    return latest_;
}

void WsExtensionClient::publishSnapshot(const WsExtensionSnapshot& next, bool stateChanged,
                                        std::optional<WsLikeError> likeError) {
    auto copy = std::make_shared<WsExtensionSnapshot>(next);
    copy->revision = ++revision_;
    UpdateCallback cb;
    {
        std::lock_guard<std::mutex> lk(stateMtx_);
        latest_ = copy;
        cb = onUpdate_;
    }
    if (cb)
        cb(WsExtensionUpdate{std::move(copy), stateChanged, std::move(likeError)});
}

bool WsExtensionClient::applyJsonMessage(const std::string& utf8, WsExtensionSnapshot& state,
                                         bool& stateChanged,
                                         std::optional<WsLikeError>& likeError) {
    const json msg = json::parse(utf8, nullptr, false);
    if (msg.is_discarded() || !msg.is_object())
        return false;
    const auto typeIt = msg.find("type");
    if (typeIt == msg.end() || !typeIt->is_string())
        return false;
    const std::string& type = typeIt->get_ref<const std::string&>();

    if (type == "pong")
        return false;

    if (type == "state_snapshot") {
        stateChanged = true;
        state.connected = true;
        state.authFailed = false;
        state.protocolVersion = static_cast<int>(readInt64(msg, "protocolVersion", 0));
        state.canLyrics = false;
        state.canLike = false;
        state.canPlatformLike = false;
        state.canQueue = false;
        if (const auto cit = msg.find("capabilities"); cit != msg.end() && cit->is_array()) {
            for (const auto& cap : *cit) {
                if (!cap.is_string())
                    continue;
                const auto& name = cap.get_ref<const std::string&>();
                if (name == "lyrics")
                    state.canLyrics = true;
                else if (name == "like")
                    state.canLike = true;
                else if (name == "platform_like")
                    state.canPlatformLike = true;
                else if (name == "queue")
                    state.canQueue = true;
            }
        }
        if (const auto tit = msg.find("track"); tit != msg.end())
            parseTrack(*tit, state.hasTrack, state.track);
        else {
            state.hasTrack = false;
            state.track = {};
        }
        state.isLiked = readBool(msg, "isLiked", state.hasTrack ? state.track.isLiked : false);
        state.platformLiked = readBool(msg, "platformLiked", false);
        state.likeTargets.clear();
        if (const auto ltit = msg.find("likeTargets"); ltit != msg.end())
            parseLikeTargets(*ltit, state.likeTargets);
        if (!state.platformLiked) {
            for (const auto& target : state.likeTargets) {
                if (target.target != L"app" && target.isLiked) {
                    state.platformLiked = true;
                    break;
                }
            }
        }
        ++state.likeTargetsVersion;
        if (const auto mit = msg.find("playMode"); mit != msg.end())
            parsePlayMode(*mit, state.repeat, state.shuffle);
        if (const auto lit = msg.find("lyrics"); lit != msg.end())
            state.lyrics = parseLyrics(*lit);
        else
            state.lyrics.reset();
        if (const auto qit = msg.find("queue"); qit != msg.end())
            state.queue = parseQueue(*qit);
        else
            state.queue.reset();
        state.currentIndex = static_cast<int>(readInt64(msg, "currentIndex", -1));
        state.hasDominantColor = false;
        state.palette.clear();
        applyColors(msg, state);
        if (!state.hasDominantColor && state.hasTrack && !state.track.palette.empty()) {
            state.hasDominantColor = true;
            state.dominantColor = state.track.palette.front();
            state.palette = state.track.palette;
        }
        applyTimelineAnchor(msg, state);
        if (state.durationMs <= 0 && state.hasTrack && state.track.durationMs > 0)
            state.durationMs = state.track.durationMs;
        return true;
    }

    if (type == "track_changed") {
        stateChanged = true;
        if (const auto tit = msg.find("track"); tit != msg.end())
            parseTrack(*tit, state.hasTrack, state.track);
        if (const auto lit = msg.find("lyrics"); lit != msg.end())
            state.lyrics = parseLyrics(*lit);
        state.currentIndex = static_cast<int>(readInt64(msg, "currentIndex", state.currentIndex));
        if (const auto lik = msg.find("isLiked"); lik != msg.end() && lik->is_boolean())
            state.isLiked = lik->get<bool>();
        else if (state.hasTrack)
            state.isLiked = state.track.isLiked;
        state.platformLiked = readBool(msg, "platformLiked", false);
        if (const auto ltit = msg.find("likeTargets"); ltit != msg.end())
            parseLikeTargets(*ltit, state.likeTargets);
        else
            state.likeTargets.clear();
        if (!state.platformLiked) {
            for (const auto& target : state.likeTargets) {
                if (target.target != L"app" && target.isLiked) {
                    state.platformLiked = true;
                    break;
                }
            }
        }
        ++state.likeTargetsVersion;
        state.hasDominantColor = false;
        state.palette.clear();
        applyColors(msg, state);
        if (!state.hasDominantColor && state.hasTrack && !state.track.palette.empty()) {
            state.hasDominantColor = true;
            state.dominantColor = state.track.palette.front();
            state.palette = state.track.palette;
        }
        if (const auto dur = msg.find("durationMs"); dur != msg.end())
            state.durationMs = std::max<int64_t>(0, readInt64(msg, "durationMs", 0));
        else if (state.hasTrack && state.track.durationMs > 0)
            state.durationMs = state.track.durationMs;
        state.positionMs = std::min(state.positionMs, state.durationMs > 0 ? state.durationMs : state.positionMs);
        state.sampledAtMs = runtime_log::uiTimeMs();
        return true;
    }

    if (type == "playback_changed") {
        const bool wasPlaying = state.isPlaying;
        const int64_t oldDuration = state.durationMs;
        const double oldRate = state.playbackRate;
        applyTimelineAnchor(msg, state);
        stateChanged = (wasPlaying != state.isPlaying) || (oldDuration != state.durationMs) ||
                       (std::fabs(oldRate - state.playbackRate) > 1e-4);
        return true;
    }

    if (type == "like_changed") {
        stateChanged = true;
        const std::wstring trackId = readWString(msg, "trackId");
        const bool liked = readBool(msg, "isLiked", state.isLiked);
        if (trackId.empty() || !state.hasTrack || state.track.id == trackId) {
            state.isLiked = liked;
            if (state.hasTrack)
                state.track.isLiked = liked;
            for (auto& target : state.likeTargets) {
                if (target.target == L"app")
                    target.isLiked = liked;
            }
            ++state.likeTargetsVersion;
        }
        if (state.queue && !trackId.empty()) {
            auto updated = std::make_shared<std::vector<WsExtensionQueueItem>>(*state.queue);
            bool modified = false;
            for (auto& item : *updated) {
                if (item.id == trackId && item.isLiked != liked) {
                    item.isLiked = liked;
                    modified = true;
                }
            }
            if (modified)
                state.queue = std::move(updated);
        }
        return true;
    }

    if (type == "platform_like_changed") {
        stateChanged = true;
        const std::wstring platform = toLowerWide(readWString(msg, "platform"));
        const std::wstring trackId = readWString(msg, "trackId");
        const bool liked = readBool(msg, "isLiked", false);
        if (trackId.empty() || !state.hasTrack || state.track.id == trackId) {
            for (auto& target : state.likeTargets) {
                const bool match = (!platform.empty() && (target.platform == platform ||
                                                          target.target == platform)) ||
                                   (platform.empty() && target.target != L"app");
                if (match)
                    target.isLiked = liked;
            }
            if (platform.empty() || !state.hasTrack || state.track.source == platform)
                state.platformLiked = liked;
            ++state.likeTargetsVersion;
        }
        if (state.queue && !trackId.empty()) {
            auto updated = std::make_shared<std::vector<WsExtensionQueueItem>>(*state.queue);
            bool modified = false;
            for (auto& item : *updated) {
                if (item.id == trackId &&
                    (platform.empty() || toLowerWide(item.source) == platform) &&
                    item.platformLiked != liked) {
                    item.platformLiked = liked;
                    modified = true;
                }
            }
            if (modified)
                state.queue = std::move(updated);
        }
        return true;
    }

    if (type == "like_error") {
        stateChanged = false;
        WsLikeError err;
        err.target = toLowerWide(readWString(msg, "target"));
        err.platform = toLowerWide(readWString(msg, "platform"));
        err.trackId = readWString(msg, "trackId");
        err.errorKind = readWString(msg, "errorKind");
        err.message = readWString(msg, "message");
        likeError = std::move(err);
        return true;
    }

    if (type == "queue_changed") {
        stateChanged = true;
        if (const auto qit = msg.find("queue"); qit != msg.end())
            state.queue = parseQueue(*qit);
        state.currentIndex = static_cast<int>(readInt64(msg, "currentIndex", state.currentIndex));
        if (const auto mit = msg.find("playMode"); mit != msg.end())
            parsePlayMode(*mit, state.repeat, state.shuffle);
        return true;
    }

    return false;
}

void WsExtensionClient::workerLoop(uint64_t runId, std::wstring host, uint16_t port,
                                   std::wstring token) {
    size_t backoffIndex = 0;
    bool authFailureLogged = false;
    runtime_log::writef(L"[ws-ext] worker started host=%s port=%u token=%s",
                        host.c_str(), static_cast<unsigned>(port),
                        token.empty() ? L"empty" : L"configured");

    auto shouldStop = [&]() noexcept {
        return stopping_.load(std::memory_order_acquire) ||
               !active_.load(std::memory_order_acquire) ||
               runId_.load(std::memory_order_acquire) != runId;
    };

    auto sleepBackoff = [&](int seconds) {
        std::unique_lock<std::mutex> lk(controlMtx_);
        controlCv_.wait_for(lk, std::chrono::seconds(seconds), shouldStop);
    };

    while (!shouldStop()) {
        auto h = std::make_unique<Handles>();
        h->session = WinHttpOpen(L"WindowsTaskbarLyrics/1.0",
                                 WINHTTP_ACCESS_TYPE_NO_PROXY,
                                 WINHTTP_NO_PROXY_NAME,
                                 WINHTTP_NO_PROXY_BYPASS, 0);
        if (!h->session) {
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }
        h->connect = WinHttpConnect(h->session, host.c_str(), port, 0);
        if (!h->connect) {
            h->closeAll();
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }
        h->request = WinHttpOpenRequest(h->connect, L"GET", L"/", nullptr,
                                        WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (!h->request) {
            h->closeAll();
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }
        if (!WinHttpSetOption(h->request, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)) {
            h->closeAll();
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }

        // 将当前请求句柄暴露给 stop()/setConfig()，以便随时中断阻塞连接或读取。
        HINTERNET reqHandle = h->request;
        HINTERNET sessionHandle = h->session;
        HINTERNET connectHandle = h->connect;
        {
            std::lock_guard<std::mutex> lk(handleMtx_);
            if (shouldStop()) {
                h->closeAll();
                break;
            }
            handles_ = std::move(h);
        }

        std::wstring authHeader;
        if (!token.empty())
            authHeader = L"Authorization: Bearer " + token + L"\r\n";
        const BOOL sent = WinHttpSendRequest(
            reqHandle,
            authHeader.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : authHeader.c_str(),
            authHeader.empty() ? 0 : static_cast<DWORD>(authHeader.size()),
            WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        const BOOL received = sent && WinHttpReceiveResponse(reqHandle, nullptr);
        if (!received) {
            closeActiveHandles();
            if (shouldStop())
                break;
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }

        DWORD statusCode = 0;
        DWORD statusSize = sizeof(statusCode);
        WinHttpQueryHeaders(reqHandle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize,
                            WINHTTP_NO_HEADER_INDEX);
        if (statusCode == HTTP_STATUS_DENIED) {
            closeActiveHandles();
            connected_.store(false, std::memory_order_release);
            authFailed_.store(true, std::memory_order_release);
            WsExtensionSnapshot failed;
            failed.connected = false;
            failed.authFailed = true;
            publishSnapshot(failed, true);
            if (!authFailureLogged) {
                authFailureLogged = true;
                runtime_log::writef(L"[ws-ext] unauthorized (HTTP 401) host=%s port=%u; pausing retry",
                                    host.c_str(), static_cast<unsigned>(port));
            }
            // 收到 401 停止盲目重试，等待配置变更或停用。
            std::unique_lock<std::mutex> lk(controlMtx_);
            controlCv_.wait(lk, shouldStop);
            break;
        }
        if (statusCode != HTTP_STATUS_SWITCH_PROTOCOLS) {
            closeActiveHandles();
            if (shouldStop())
                break;
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }

        HINTERNET ws = WinHttpWebSocketCompleteUpgrade(reqHandle, 0);
        if (!ws) {
            closeActiveHandles();
            if (shouldStop())
                break;
            sleepBackoff(kBackoffSeconds[backoffIndex]);
            backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
            continue;
        }

        // 升级完成后不再保留原始 HTTP 请求句柄，释放资源并将 ws 登记进 handles_。
        {
            std::lock_guard<std::mutex> lk(handleMtx_);
            if (shouldStop() || !handles_) {
                WinHttpCloseHandle(ws);
                break;
            }
            closeWinHttpHandle(handles_->request);
            handles_->websocket = ws;
            (void)sessionHandle;
            (void)connectHandle;
        }

        backoffIndex = 0;
        authFailureLogged = false;
        authFailed_.store(false, std::memory_order_release);
        connected_.store(true, std::memory_order_release);
        runtime_log::writef(L"[ws-ext] connected %s:%u", host.c_str(), static_cast<unsigned>(port));

        WsExtensionSnapshot currentState;
        currentState.connected = true;
        currentState.sampledAtMs = runtime_log::uiTimeMs();
        publishSnapshot(currentState, true);

        std::string message;
        message.reserve(4096);
        std::vector<BYTE> chunk(kReceiveChunkBytes);
        bool oversized = false;

        while (!shouldStop()) {
            DWORD bytesRead = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE bufferType{};
            const DWORD err = WinHttpWebSocketReceive(
                ws, chunk.data(), static_cast<DWORD>(chunk.size()), &bytesRead, &bufferType);
            if (err != ERROR_SUCCESS ||
                bufferType == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE)
                break;
            if (bufferType == WINHTTP_WEB_SOCKET_UTF8_FRAGMENT_BUFFER_TYPE ||
                bufferType == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                if (!oversized) {
                    if (message.size() + bytesRead > kMaxMessageBytes) {
                        oversized = true;
                        message.clear();
                        runtime_log::writef(L"[ws-ext] message exceeded %zu bytes; dropped",
                                            kMaxMessageBytes);
                    } else if (bytesRead > 0) {
                        message.append(reinterpret_cast<const char*>(chunk.data()), bytesRead);
                    }
                }
                if (bufferType == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) {
                    if (!oversized && !message.empty()) {
                        bool stateChanged = false;
                        std::optional<WsLikeError> likeError;
                        if (applyJsonMessage(message, currentState, stateChanged, likeError))
                            publishSnapshot(currentState, stateChanged, std::move(likeError));
                    }
                    message.clear();
                    oversized = false;
                }
            }
        }

        const bool wasActive = !shouldStop();
        connected_.store(false, std::memory_order_release);
        closeActiveHandles();
        WsExtensionSnapshot disconnected;
        disconnected.connected = false;
        disconnected.authFailed = false;
        publishSnapshot(disconnected, true);
        runtime_log::writef(L"[ws-ext] disconnected 127.0.0.1:%u", static_cast<unsigned>(port));
        if (!wasActive)
            break;
        sleepBackoff(kBackoffSeconds[backoffIndex]);
        backoffIndex = std::min(backoffIndex + 1, std::size(kBackoffSeconds) - 1);
    }
    runtime_log::writef(L"[ws-ext] worker exited port=%u", static_cast<unsigned>(port));
}

bool WsExtensionClient::sendCommandJson(const std::string& jsonUtf8) {
    if (!connected_.load(std::memory_order_acquire) || jsonUtf8.empty())
        return false;
    std::lock_guard<std::mutex> sendLk(sendMtx_);
    HINTERNET ws = nullptr;
    {
        std::lock_guard<std::mutex> handleLk(handleMtx_);
        if (!handles_ || !handles_->websocket)
            return false;
        ws = handles_->websocket;
    }
    const DWORD err = WinHttpWebSocketSend(
        ws, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE,
        const_cast<char*>(jsonUtf8.data()), static_cast<DWORD>(jsonUtf8.size()));
    return err == ERROR_SUCCESS;
}

bool WsExtensionClient::sendPlay() { return sendCommandJson(R"({"cmd":"play"})"); }
bool WsExtensionClient::sendPause() { return sendCommandJson(R"({"cmd":"pause"})"); }
bool WsExtensionClient::sendToggle() { return sendCommandJson(R"({"cmd":"toggle"})"); }
bool WsExtensionClient::sendNext() { return sendCommandJson(R"({"cmd":"next"})"); }
bool WsExtensionClient::sendPrev() { return sendCommandJson(R"({"cmd":"prev"})"); }
bool WsExtensionClient::sendToggleLike(const std::wstring& target) {
    json j = {{"cmd", "toggle_like"}};
    if (!target.empty())
        j["target"] = text_encoding::toUtf8(target);
    return sendCommandJson(j.dump());
}

bool WsExtensionClient::sendSetLike(bool isLiked, const std::wstring& target) {
    json j = {{"cmd", "set_like"}, {"isLiked", isLiked}};
    if (!target.empty())
        j["target"] = text_encoding::toUtf8(target);
    return sendCommandJson(j.dump());
}

bool WsExtensionClient::sendSeek(int64_t positionMs) {
    json j = {{"cmd", "seek"}, {"positionMs", std::max<int64_t>(0, positionMs)}};
    return sendCommandJson(j.dump());
}

bool WsExtensionClient::sendSetMode(int uiPlayMode) {
    const char* repeat = "off";
    bool shuffle = false;
    if (uiPlayMode == 1)
        repeat = "list";
    else if (uiPlayMode == 2)
        repeat = "one";
    else if (uiPlayMode == 3) {
        repeat = "list";
        shuffle = true;
    }
    json j = {{"cmd", "set_mode"}, {"repeat", repeat}, {"shuffle", shuffle}};
    return sendCommandJson(j.dump());
}

bool WsExtensionClient::sendPlayAtIndex(int index) {
    if (index < 0)
        return false;
    json j = {{"cmd", "play_at_index"}, {"index", index}};
    return sendCommandJson(j.dump());
}
