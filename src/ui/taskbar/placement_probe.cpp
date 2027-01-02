#include "ui/taskbar/placement_probe.h"
#include "ui/taskbar/platform.h"
#include <wrl/client.h>
#include <iterator>
#include <thread>
using namespace taskbar_detail;
namespace {
constexpr UINT kProbeIntervalMs = 3000;
constexpr UINT kNoSpaceProbeIntervalMs = 1000;
// 事件触发后的防抖：合并连续变化（动画期间事件密集），与模组 kDebounceMs 一致
constexpr UINT kDebounceMs = 150;
// 发布门控失败后的重试：等动画落位帧，与模组 kRetryDelayMs/kRetryMaxCount 一致
constexpr UINT kGateRetryMs = 100;
constexpr int kGateRetryMax = 10;

// UIA 事件转发器：任务栏布局变化（结构变化 / Name、IsOffscreen 属性变化）时置脏并
// 唤醒探测线程，取代固定周期轮询的即时性缺口。回调运行在 UIA 的任意 COM 线程，
// 只允许写原子状态与 SetEvent，不得做探测或其他耗时操作。
class ProbeEventHandler : public IUIAutomationStructureChangedEventHandler,
                          public IUIAutomationPropertyChangedEventHandler {
public:
    explicit ProbeEventHandler(std::shared_ptr<PlacementProbe::ProbeState> state)
        : state_(std::move(state)) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG remaining = --ref_;
        if (remaining == 0)
            delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
        if (!out)
            return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IUIAutomationStructureChangedEventHandler)
            *out = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
        else if (riid == IID_IUIAutomationPropertyChangedEventHandler)
            *out = static_cast<IUIAutomationPropertyChangedEventHandler*>(this);
        else {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement* sender,
                                                          StructureChangeType changeType,
                                                          SAFEARRAY* runtimeIds) override {
        if (changeType != StructureChangeType_ChildRemoved &&
            changeType != StructureChangeType_ChildAdded &&
            changeType != StructureChangeType_ChildrenReordered)
            return S_OK;
        markDirty();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement* sender,
                                                         PROPERTYID propertyId,
                                                         VARIANT newValue) override {
        if (propertyId != UIA_NamePropertyId && propertyId != UIA_IsOffscreenPropertyId)
            return S_OK;
        markDirty();
        return S_OK;
    }

private:
    void markDirty() {
        state_->dirty = true;
        if (state_->wake)
            SetEvent(state_->wake);
    }
    std::shared_ptr<PlacementProbe::ProbeState> state_;
    ULONG ref_ = 1;
};

// 发布门控（对齐 taskbar-actions 模组 ValidateLeftChain / ValidateAppChain）：
// 1) 左链完整性：XAML 产出的按钮必须覆盖任务栏主轴起点（开始按钮恒贴起点）；
//    缺失说明产出残缺（如托盘图标有效但左链按钮瞬态 offscreen），整批拒绝，
//    避免把左段误判为空白导致歌词覆盖开始/搜索框。
// 2) 应用链：应用槽按主轴排序后等 pitch 且宽度 ∈ {pitch-1, pitch}（像素取整允许
//    ±1px 宽度差）；增删动画中间帧 pitch 混乱（实测 27~62px）全部拒绝。
bool validateAppChainLayout(HWND taskbar, const std::vector<RECT>& buttons,
                            const std::vector<bool>& appSlots) {
    if (appSlots.size() != buttons.size())
        return true; // 经典回退路径无 AutomationId 标记，维持原行为不校验
    if (!buttons.empty()) {
        RECT taskbarRect{};
        if (GetWindowRect(taskbar, &taskbarRect)) {
            const bool vertical = (taskbarRect.bottom - taskbarRect.top) >
                                  (taskbarRect.right - taskbarRect.left);
            int firstMajor = vertical ? buttons[0].top : buttons[0].left;
            for (const RECT& r : buttons) {
                const int m = vertical ? r.top : r.left;
                if (m < firstMajor)
                    firstMajor = m;
            }
            const int taskbarStart = vertical ? taskbarRect.top : taskbarRect.left;
            if (firstMajor - taskbarStart > 8)
                return false; // 主轴起点处无按钮：左链残缺，拒绝发布
        }
    }
    std::vector<const RECT*> apps;
    for (size_t i = 0; i < buttons.size(); ++i)
        if (appSlots[i])
            apps.push_back(&buttons[i]);
    if (apps.size() <= 1)
        return true;
    RECT taskbarRect{};
    if (!GetWindowRect(taskbar, &taskbarRect))
        return true;
    const bool vertical = (taskbarRect.bottom - taskbarRect.top) >
                          (taskbarRect.right - taskbarRect.left);
    std::sort(apps.begin(), apps.end(), [vertical](const RECT* a, const RECT* b) {
        return vertical ? a->top < b->top : a->left < b->left;
    });
    const auto major = [vertical](const RECT* r) {
        return vertical ? r->top : r->left;
    };
    const auto width = [vertical](const RECT* r) {
        return vertical ? (r->bottom - r->top) : (r->right - r->left);
    };
    const long pitch = major(apps[1]) - major(apps[0]);
    if (pitch <= 0)
        return false;
    for (size_t i = 0; i < apps.size(); ++i) {
        if (i > 0 && major(apps[i]) - major(apps[i - 1]) != pitch)
            return false;
        const long w = width(apps[i]);
        if (w != pitch && w != pitch - 1)
            return false;
    }
    return true;
}

// 单次完整探测：TrafficMonitor / 任务栏按钮（含应用链校验）/ 酷狗窗口。
// 返回 false 表示应用链校验拒绝（结果不发布，保留上一份有效结果）。
bool probeOnce(const std::shared_ptr<PlacementProbe::ProbeState>& state, IUIAutomation* uia,
               HWND taskbar) {
    auto p = std::make_unique<PlacementProbeResult>();
    if (HWND tm = findTrafficMonitorWnd(taskbar))
        GetWindowRect(tm, &p->rcTm);
    std::vector<bool> appSlots;
    if (!queryTaskbarButtonsUia(uia, taskbar, p->buttons, &appSlots))
        return false; // XAML 探测瞬态失败：不发布，保留上一份有效结果
    if (!validateAppChainLayout(taskbar, p->buttons, appSlots))
        return false;
    queryKugouTaskbarWindows(taskbar, p->kugouWindows);
    delete state->out.exchange(p.release()); // 上一份未被拾取则丢弃
    return true;
}
} // namespace

void PlacementProbe::start() {
    if (running_)
        return;
    if (state_->stop.load()) {
        auto state = std::make_shared<ProbeState>();
        state->taskbar = state_->taskbar.load();
        state->fast = state_->fast.load();
        state_ = std::move(state);
    }
    std::thread([state = state_] { run(state); }).detach();
    running_ = true;
}

void PlacementProbe::stop() {
    state_->stop = true;
    if (state_->wake)
        SetEvent(state_->wake);
    state_->fast = false;
    running_ = false;
    delete state_->out.exchange(nullptr);
}

void PlacementProbe::run(const std::shared_ptr<ProbeState>& state) {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(initialized))
        return;
    Microsoft::WRL::ComPtr<IUIAutomation> uia;
    CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(uia.GetAddressOf()));
    // 事件订阅：绑定到当前任务栏的 TaskbarFrame 子树；任务栏窗口切换时重新订阅。
    Microsoft::WRL::ComPtr<IUIAutomationElement> subscribedFrame;
    HWND subscribedTaskbar = nullptr;
    Microsoft::WRL::ComPtr<ProbeEventHandler> handler;
    auto syncSubscription = [&](HWND taskbar) {
        if (subscribedTaskbar == taskbar &&
            (taskbar == nullptr || subscribedFrame))
            return; // 已订阅同一任务栏，避免每轮循环重复注销/重订阅
        if (!uia)
            return;
        if (subscribedFrame) {
            uia->RemoveStructureChangedEventHandler(subscribedFrame.Get(), handler.Get());
            uia->RemovePropertyChangedEventHandler(subscribedFrame.Get(), handler.Get());
            subscribedFrame.Reset();
            subscribedTaskbar = nullptr;
            if (handler)
                handler.Reset(); // 释放探测线程侧引用，UIA 侧引用由 Remove 释放
        }
        if (!taskbar || state->stop.load())
            return;
        Microsoft::WRL::ComPtr<IUIAutomationElement> tb;
        if (FAILED(uia->ElementFromHandle(taskbar, tb.GetAddressOf())) || !tb)
            return;
        IUIAutomationCondition* frameCond = createStringPropertyCondition(
            uia.Get(), UIA_AutomationIdPropertyId, L"TaskbarFrame");
        if (!frameCond)
            return;
        Microsoft::WRL::ComPtr<IUIAutomationElement> frame;
        tb->FindFirst(TreeScope_Descendants, frameCond, frame.GetAddressOf());
        frameCond->Release();
        if (!frame)
            return;
        if (!handler) {
            handler.Attach(new ProbeEventHandler(state)); // 引用计数初值 1，由 ComPtr 接管
        }
        // 属性事件只订阅 TaskbarFrame 的直接子级（应用按钮均为其直接子级）：
        // 独立进程跨进程订阅 Subtree 会让整个 XAML 树的任何属性变化都回调，
        // 事件风暴饱和 UIA 通道导致探测查询超时失败；Children 事件量可控。
        PROPERTYID watched[] = {UIA_NamePropertyId, UIA_IsOffscreenPropertyId};
        SAFEARRAY* watchedArr =
            SafeArrayCreateVector(VT_I4, 0, static_cast<ULONG>(std::size(watched)));
        if (!watchedArr)
            return;
        for (long i = 0; i < static_cast<long>(std::size(watched)); ++i)
            SafeArrayPutElement(watchedArr, &i, &watched[i]);
        const HRESULT hrStruct = uia->AddStructureChangedEventHandler(
            frame.Get(), TreeScope_Subtree, nullptr, handler.Get());
        const HRESULT hrProp = uia->AddPropertyChangedEventHandler(
            frame.Get(), TreeScope_Children, nullptr, handler.Get(), watchedArr);
        SafeArrayDestroy(watchedArr);
        if (SUCCEEDED(hrStruct) && SUCCEEDED(hrProp)) {
            subscribedFrame = frame; // 持引用保活订阅
            subscribedTaskbar = taskbar;
        }
    };

    // 启动立即首探：保持原轮询版「启动即产出结果」的就绪时序，
    // 否则显示抑制要多等一个兜底周期（3s）才解除
    {
        const HWND initialTaskbar = state->taskbar.load();
        if (initialTaskbar)
            probeOnce(state, uia.Get(), initialTaskbar);
    }

    while (!state->stop.load()) {
        const HWND taskbar = state->taskbar.load();
        syncSubscription(taskbar);
        if (!taskbar) {
            WaitForSingleObject(state->wake, 200);
            continue;
        }
        // 事件驱动为主：布局变化事件唤醒后防抖重建；兜底轮询保持既有间隔，
        // 覆盖事件丢失场景（如应用关闭动画期间 StructureChanged 缺发）。
        const UINT fallback =
            state->fast.load() ? kNoSpaceProbeIntervalMs : kProbeIntervalMs;
        const bool dirty = state->dirty.exchange(false);
        const DWORD woke = dirty ? WAIT_OBJECT_0
                                 : WaitForSingleObject(state->wake, fallback);
        if (state->stop.load())
            break;
        if (woke == WAIT_OBJECT_0) {
            // 事件触发路径：防抖合并连续变化后探测，门控失败按固定间隔重试
            Sleep(kDebounceMs);
            state->dirty.exchange(false); // 丢弃防抖期间积压的重复事件
            for (int retry = 0; retry < kGateRetryMax && !state->stop.load(); ++retry) {
                if (probeOnce(state, uia.Get(), taskbar))
                    break;
                Sleep(kGateRetryMs);
            }
        } else {
            // 兜底轮询路径：同样过门控，失败不发布，等下一轮兜底或事件
            probeOnce(state, uia.Get(), taskbar);
        }
    }
    syncSubscription(nullptr);
    uia.Reset();
    CoUninitialize();
}
