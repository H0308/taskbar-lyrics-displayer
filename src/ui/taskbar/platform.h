#pragma once
#include "ui/taskbar_host.h"
#include <uiautomation.h>

namespace taskbar_detail {

// Windows 任务栏发现与占用区域探测，不持有渲染器或歌词状态。
bool isTaskbarCenterAlign();
bool isValidTaskbarEdge(UINT edge);
UINT queryTaskbarEdge(HWND taskbar, const RECT& taskbarRect);
bool isVerticalTaskbarEdge(UINT edge);
int taskbarCrossPixels(const RECT& rect, UINT edge);
HWND findTrafficMonitorWnd(HWND taskbar);
void queryKugouTaskbarWindows(HWND taskbar, std::vector<RECT>& out);
IUIAutomationCondition* createStringPropertyCondition(IUIAutomation* uia,
                                                      PROPERTYID propertyId,
                                                      const wchar_t* value);
// 探测任务栏 XAML 部件的屏幕包围矩形。appSlots 非空时按 AutomationId（Appid: 前缀）
// 标记每个按钮是否为应用图标槽位（与 out 一一对应），供发布门控识别应用链。
void queryTaskbarButtonsUia(IUIAutomation* uia, HWND taskbar, std::vector<RECT>& out,
                            std::vector<bool>* appSlots = nullptr);

} // namespace taskbar_detail
