#pragma once
#include <windows.h>
#include <atomic>
#include <memory>
#include <vector>

struct PlacementProbeResult {
    RECT rcTm{};
    std::vector<RECT> buttons;
    std::vector<RECT> kugouWindows;
};

// 探测线程仅持有独立状态；窗口销毁只发停止信号，不等待跨进程 UIA 返回。
class PlacementProbe {
public:
    // 探测线程与 UIA 事件回调共享的独立状态；UIA 事件回调（任意 COM 线程）
    // 只写 dirty 原子标记并唤醒 wake 事件，不做其他操作。
    struct ProbeState {
        std::atomic<bool> stop{false};
        std::atomic<bool> fast{false};
        std::atomic<bool> dirty{false}; // UIA 事件标记布局变化，请求立即重建
        std::atomic<PlacementProbeResult*> out{nullptr};
        std::atomic<HWND> taskbar{nullptr};
        // 自动重置事件：UIA 事件回调置脏后唤醒探测线程，取代轮询分片睡眠
        HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);

        ~ProbeState() {
            delete out.exchange(nullptr);
            if (wake)
                CloseHandle(wake);
        }
    };
    PlacementProbe() = default;
    PlacementProbe(const PlacementProbe&) = delete;
    PlacementProbe& operator=(const PlacementProbe&) = delete;
    ~PlacementProbe() { stop(); }
    void setTaskbar(HWND window) { state_->taskbar = window; }
    void setFast(bool value) { state_->fast = value; }
    void clearResult() { delete state_->out.exchange(nullptr); }
    std::unique_ptr<PlacementProbeResult> take() {
        return std::unique_ptr<PlacementProbeResult>(state_->out.exchange(nullptr));
    }
    void start();
    void stop();

private:
    std::shared_ptr<ProbeState> state_ = std::make_shared<ProbeState>();
    bool running_ = false;
    static void run(const std::shared_ptr<ProbeState>& state);
};
