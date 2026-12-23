#include "diagnostics/self_healing.h"

#include <windows.h>
#include <nlohmann/json.hpp>

#include <cstdio>
#include <deque>
#include <fstream>
#include <mutex>
#include <utility>

namespace diagnostics {
namespace {

constexpr size_t kMaxRecentHealingEvents = 100;

std::string currentLocalTimestamp() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    char buf[40]{};
    std::snprintf(buf, sizeof(buf), "%04u-%02u-%02u %02u:%02u:%02u.%03u", st.wYear, st.wMonth,
                  st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    return buf;
}

struct LedgerState {
    std::mutex mutex;
    std::array<uint64_t, kHealingCategoryCount> categoryCounts{};
    uint64_t totalEvents = 0;
    std::deque<HealingEvent> recentEvents;
    bool startedAfterUiHang = false;
    std::string previousHangSummary;
};

LedgerState& ledger() {
    static LedgerState state;
    return state;
}

} // namespace

const char* healingCategoryName(HealingCategory category) noexcept {
    switch (category) {
    case HealingCategory::UiHang:
        return "ui_hang";
    case HealingCategory::D3dDeviceLost:
        return "d3d_device_lost";
    case HealingCategory::SmtcHostRestart:
        return "smtc_host_restart";
    case HealingCategory::WasapiRebuild:
        return "wasapi_rebuild";
    case HealingCategory::TaskbarReattach:
        return "taskbar_reattach";
    case HealingCategory::PlacementFallback:
        return "placement_fallback";
    case HealingCategory::PluginRetry:
        return "plugin_retry";
    case HealingCategory::SettingsFallback:
        return "settings_fallback";
    default:
        return "unknown";
    }
}

const char* healingCategoryLabel(HealingCategory category) noexcept {
    switch (category) {
    case HealingCategory::UiHang:
        return "UI 线程卡死自愈";
    case HealingCategory::D3dDeviceLost:
        return "D3D/DComp 设备丢失与重建";
    case HealingCategory::SmtcHostRestart:
        return "SMTC 子进程守护重启";
    case HealingCategory::WasapiRebuild:
        return "WASAPI 频谱回环重建";
    case HealingCategory::TaskbarReattach:
        return "任务栏窗口重建与重附着";
    case HealingCategory::PlacementFallback:
        return "任务栏空间不足避让/降级";
    case HealingCategory::PluginRetry:
        return "播放器插件异常与降级";
    case HealingCategory::SettingsFallback:
        return "配置文件读取异常回退";
    default:
        return "未知自愈事件";
    }
}

const char* healingOutcomeName(HealingOutcome outcome) noexcept {
    switch (outcome) {
    case HealingOutcome::Recovered:
        return "recovered";
    case HealingOutcome::Degraded:
        return "degraded";
    case HealingOutcome::Suppressed:
        return "suppressed";
    case HealingOutcome::Failed:
        return "failed";
    default:
        return "unknown";
    }
}

namespace self_healing {

void record(HealingCategory category, HealingOutcome outcome, std::string action,
            std::string detail) {
    const size_t index = static_cast<size_t>(category);
    if (index >= kHealingCategoryCount)
        return;
    HealingEvent event;
    event.timestamp = currentLocalTimestamp();
    event.category = category;
    event.outcome = outcome;
    event.action = std::move(action);
    event.detail = std::move(detail);

    auto& state = ledger();
    std::lock_guard<std::mutex> lock(state.mutex);
    ++state.categoryCounts[index];
    ++state.totalEvents;
    if (state.recentEvents.size() >= kMaxRecentHealingEvents)
        state.recentEvents.pop_front();
    state.recentEvents.push_back(std::move(event));
}

void setStartupRecoveryContext(bool startedAfterUiHang, std::string previousHangSummary) {
    auto& state = ledger();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.startedAfterUiHang = startedAfterUiHang;
    state.previousHangSummary = std::move(previousHangSummary);
}

SelfHealingSnapshot snapshot() {
    auto& state = ledger();
    std::lock_guard<std::mutex> lock(state.mutex);
    SelfHealingSnapshot out;
    out.categoryCounts = state.categoryCounts;
    out.totalEvents = state.totalEvents;
    out.recentEvents.assign(state.recentEvents.begin(), state.recentEvents.end());
    out.startedAfterUiHang = state.startedAfterUiHang;
    out.previousHangSummary = state.previousHangSummary;
    return out;
}

void reset() {
    auto& state = ledger();
    std::lock_guard<std::mutex> lock(state.mutex);
    state.categoryCounts = {};
    state.totalEvents = 0;
    state.recentEvents.clear();
    state.startedAfterUiHang = false;
    state.previousHangSummary.clear();
}

} // namespace self_healing

bool writeLastHangRecord(const std::filesystem::path& path, const LastHangRecord& record) {
    if (path.empty())
        return false;
    try {
        std::error_code ec;
        if (path.has_parent_path())
            std::filesystem::create_directories(path.parent_path(), ec);
        nlohmann::json doc{
            {"timestamp", record.timestamp.empty() ? currentLocalTimestamp() : record.timestamp},
            {"role", record.role},
            {"threadId", record.threadId},
            {"hungMs", record.hungMs},
            {"restartLaunched", record.restartLaunched},
            {"suppressed", record.suppressed},
        };
        const std::string bytes = doc.dump();
        std::filesystem::path tmp = path;
        tmp += L".tmp";
        HANDLE handle = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
        if (handle == INVALID_HANDLE_VALUE)
            return false;
        DWORD written = 0;
        const BOOL ok = WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &written,
                                  nullptr);
        const bool complete = ok != FALSE && written == bytes.size();
        if (complete)
            FlushFileBuffers(handle);
        CloseHandle(handle);
        if (!complete) {
            DeleteFileW(tmp.c_str());
            return false;
        }
        if (!MoveFileExW(tmp.c_str(), path.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(tmp.c_str());
            return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::optional<LastHangRecord> consumeLastHangRecord(const std::filesystem::path& path) {
    if (path.empty())
        return std::nullopt;
    try {
        std::error_code ec;
        if (!std::filesystem::exists(path, ec) || ec)
            return std::nullopt;
        std::ifstream file(path, std::ios::binary);
        if (!file)
            return std::nullopt;
        const auto doc = nlohmann::json::parse(file, nullptr, false);
        file.close();
        std::filesystem::remove(path, ec);
        if (doc.is_discarded() || !doc.is_object())
            return std::nullopt;
        LastHangRecord record;
        record.timestamp = doc.value("timestamp", std::string{});
        record.role = doc.value("role", std::string{});
        record.threadId = doc.value("threadId", uint64_t{0});
        record.hungMs = doc.value("hungMs", uint64_t{0});
        record.restartLaunched = doc.value("restartLaunched", false);
        record.suppressed = doc.value("suppressed", false);
        return record;
    } catch (...) {
        return std::nullopt;
    }
}

} // namespace diagnostics
