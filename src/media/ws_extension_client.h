#pragma once

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

struct WsExtensionWord {
    int64_t startMs = 0;
    int64_t endMs = 0;
    std::wstring text;
};

struct WsExtensionLyricLine {
    int64_t startMs = 0;
    int64_t endMs = 0;
    std::wstring text;
    std::wstring translation;
    std::vector<WsExtensionWord> words;
};

struct WsExtensionTrack {
    std::wstring id;
    std::wstring source; // "qq" / "kugou" / "netease" 等
    std::wstring rawId;  // QQ songmid / 酷狗 hash / 网易云数字 ID
    int64_t songId = 0;  // QQ 数字歌曲 ID（可选）
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    int64_t durationMs = 0;
    bool isLiked = false;
    std::vector<COLORREF> palette;
};

struct WsExtensionQueueItem {
    std::wstring id;
    std::wstring title;
    std::wstring artist;
    std::wstring album;
    int64_t durationMs = 0;
    bool isLiked = false;
    bool platformLiked = false;
    std::wstring source;
};

struct WsLikeTarget {
    std::wstring target;
    std::wstring label;
    std::wstring platform;
    bool available = true;
    bool isLiked = false;
    std::wstring reason;
    bool operator==(const WsLikeTarget&) const = default;
};

struct WsLikeError {
    std::wstring target;
    std::wstring platform;
    std::wstring trackId;
    std::wstring errorKind;
    std::wstring message;
};

enum class WsRepeatMode { Off = 0, List = 1, One = 2 };

struct WsExtensionSnapshot {
    uint64_t revision = 0;
    bool connected = false;
    bool authFailed = false;
    int protocolVersion = 0;
    bool canLyrics = false;
    bool canLike = false;
    bool canPlatformLike = false;
    bool canQueue = false;
    bool hasTrack = false;
    WsExtensionTrack track;
    bool isPlaying = false;
    int64_t positionMs = 0;
    int64_t durationMs = 0;
    double playbackRate = 1.0;
    uint64_t sampledAtMs = 0; // runtime_log::uiTimeMs 单调时钟
    bool isLiked = false;
    bool platformLiked = false;
    std::vector<WsLikeTarget> likeTargets;
    uint64_t likeTargetsVersion = 0;
    WsRepeatMode repeat = WsRepeatMode::Off;
    bool shuffle = false;
    std::shared_ptr<const std::vector<WsExtensionLyricLine>> lyrics;
    std::shared_ptr<const std::vector<WsExtensionQueueItem>> queue;
    int currentIndex = -1;
    bool hasDominantColor = false;
    COLORREF dominantColor = RGB(49, 194, 124);
    std::vector<COLORREF> palette;

    // 映射为媒体卡片既有 4 态：0 顺序、1 列表循环、2 单曲循环、3 随机播放。
    int playMode() const noexcept {
        if (shuffle)
            return 3;
        if (repeat == WsRepeatMode::List)
            return 1;
        if (repeat == WsRepeatMode::One)
            return 2;
        return 0;
    }

    int64_t interpolatedPositionMs(uint64_t nowMs) const noexcept {
        int64_t pos = std::max<int64_t>(0, positionMs);
        if (isPlaying && nowMs > sampledAtMs && playbackRate > 0.0) {
            const double delta = static_cast<double>(nowMs - sampledAtMs) * playbackRate;
            pos += static_cast<int64_t>(delta);
        }
        if (durationMs > 0)
            pos = std::min(pos, durationMs);
        return pos;
    }
};

struct WsExtensionUpdate {
    std::shared_ptr<const WsExtensionSnapshot> snapshot;
    // true 表示连接态、曲目、歌词、收藏、队列或模式有变化；false 表示纯播放进度更新。
    bool stateChanged = true;
    std::optional<WsLikeError> likeError;
};

// 开放 WebSocket 扩展协议客户端（默认连接 127.0.0.1:<port>，支持自定义地址）。
// 仅在检测到支持该协议的播放器会话且开关开启时运行单一受管工作线程；
// 退出时关闭 WinHTTP 句柄立即唤醒阻塞读并 join。
class WsExtensionClient {
public:
    using UpdateCallback = std::function<void(WsExtensionUpdate)>;

    WsExtensionClient();
    ~WsExtensionClient();

    WsExtensionClient(const WsExtensionClient&) = delete;
    WsExtensionClient& operator=(const WsExtensionClient&) = delete;

    void setUpdateCallback(UpdateCallback cb);
    // 切换目标运行状态；active=false 时停止工作线程。
    // host 为空时默认使用 kDefaultHost；token 为空时不附加 Authorization 请求头。
    void setConfig(bool active, std::wstring host, uint16_t port, std::wstring token);
    void stop();

    bool isConnected() const noexcept { return connected_.load(std::memory_order_acquire); }
    bool authFailed() const noexcept { return authFailed_.load(std::memory_order_acquire); }
    std::shared_ptr<const WsExtensionSnapshot> snapshot() const;

    bool sendCommandJson(const std::string& jsonUtf8);
    bool sendPlay();
    bool sendPause();
    bool sendToggle();
    bool sendNext();
    bool sendPrev();
    bool sendSeek(int64_t positionMs);
    bool sendSetMode(int uiPlayMode);
    bool sendToggleLike(const std::wstring& target = {});
    bool sendSetLike(bool isLiked, const std::wstring& target = {});
    bool sendPlayAtIndex(int index);

    static constexpr const wchar_t* kDefaultHost = L"127.0.0.1";
    static constexpr uint16_t kDefaultPort = 28765;
    static constexpr const wchar_t* kCredentialTarget = L"WindowsTaskbarLyrics/WsExtensionToken";

    // 规范化并校验主机名或 IP 地址；空串合法并返回空（表示回环地址），
    // 允许裸 IPv6 或 [IPv6] 并去除外层方括号，拒绝空白、控制字符、路径符号及 host:port。
    static bool normalizeHost(std::wstring_view input, std::wstring& normalized);

private:
    struct Handles;

    void workerLoop(uint64_t runId, std::wstring host, uint16_t port, std::wstring token);
    void closeActiveHandles();
    void publishSnapshot(const WsExtensionSnapshot& next, bool stateChanged,
                         std::optional<WsLikeError> likeError = std::nullopt);
    bool applyJsonMessage(const std::string& utf8, WsExtensionSnapshot& state, bool& stateChanged,
                          std::optional<WsLikeError>& likeError);

    mutable std::mutex stateMtx_;
    std::shared_ptr<const WsExtensionSnapshot> latest_;
    UpdateCallback onUpdate_;

    std::mutex controlMtx_;
    std::condition_variable controlCv_;
    std::thread worker_;
    std::atomic<uint64_t> runId_{0};
    std::atomic<bool> active_{false};
    std::atomic<bool> stopping_{false};
    std::wstring host_ = kDefaultHost;
    uint16_t port_ = kDefaultPort;
    std::wstring token_;

    std::mutex handleMtx_;
    std::unique_ptr<Handles> handles_;
    std::mutex sendMtx_;

    std::atomic<bool> connected_{false};
    std::atomic<bool> authFailed_{false};
    std::atomic<uint64_t> revision_{0};
};
