#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace diagnostics {

enum class HealingCategory : size_t {
    UiHang = 0,
    D3dDeviceLost = 1,
    SmtcHostRestart = 2,
    WasapiRebuild = 3,
    TaskbarReattach = 4,
    PlacementFallback = 5,
    PluginRetry = 6,
    SettingsFallback = 7,
    Count = 8,
};

inline constexpr size_t kHealingCategoryCount = static_cast<size_t>(HealingCategory::Count);

enum class HealingOutcome {
    Recovered,
    Degraded,
    Suppressed,
    Failed,
};

struct HealingEvent {
    std::string timestamp;
    HealingCategory category = HealingCategory::UiHang;
    HealingOutcome outcome = HealingOutcome::Recovered;
    std::string action;
    std::string detail;
};

struct SelfHealingSnapshot {
    std::array<uint64_t, kHealingCategoryCount> categoryCounts{};
    uint64_t totalEvents = 0;
    std::vector<HealingEvent> recentEvents;
    bool startedAfterUiHang = false;
    std::string previousHangSummary;
};

struct LastHangRecord {
    std::string timestamp;
    std::string role;
    uint64_t threadId = 0;
    uint64_t hungMs = 0;
    bool restartLaunched = false;
    bool suppressed = false;
};

const char* healingCategoryName(HealingCategory category) noexcept;
const char* healingCategoryLabel(HealingCategory category) noexcept;
const char* healingOutcomeName(HealingOutcome outcome) noexcept;

namespace self_healing {

// 线程安全的固定容量自愈事件账本：只记录低频恢复/降级事件，不涉及磁盘或 UI 操作。
void record(HealingCategory category, HealingOutcome outcome, std::string action,
            std::string detail = {});
void setStartupRecoveryContext(bool startedAfterUiHang, std::string previousHangSummary);
SelfHealingSnapshot snapshot();
void reset();

} // namespace self_healing

// 看门狗强制结束进程前写入极简故障摘要，供下一次启动关联到自愈报告。
bool writeLastHangRecord(const std::filesystem::path& path, const LastHangRecord& record);
std::optional<LastHangRecord> consumeLastHangRecord(const std::filesystem::path& path);

} // namespace diagnostics
