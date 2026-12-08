#pragma once

#include "settings_icons.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <type_traits>
#include <vector>

// Win11 风格自绘弹出菜单：圆角、阴影、悬停高亮、勾选标记、多级子菜单与原地刷新。
namespace fluent {

using NativeMenuIcon = std::shared_ptr<std::remove_pointer_t<HICON>>;

struct FluentMenuItem {
    int id = 0;
    std::wstring text;
    settings_icon::Kind icon = settings_icon::Kind::None;
    // 可选的应用原生图标；存在时优先于线性矢量图标绘制。
    NativeMenuIcon nativeIcon;
    bool checked = false;
    bool keepOpen = false;
    bool enabled = true;
    bool separator = false;
    std::vector<FluentMenuItem> submenu;
    std::wstring rightText;
};

class FluentMenu {
public:
    using Callback = std::function<void(int)>;

    // 在屏幕坐标 pt 处弹出菜单；选中有效项时回调其 id，取消不回调。
    // 菜单为非阻塞式，由主消息循环驱动。返回本次菜单的序号，供 refresh 识别；创建失败返回 0。
    static uint64_t show(HWND owner, POINT screenPt, std::vector<FluentMenuItem> items, Callback cb);

    // 菜单 serial 仍打开时，用结构相同的新菜单项原地更新文字、勾选和可用状态（含已展开的子菜单）。
    // 结构不同（行数、分隔线或子菜单有无变化）的层级保持不变。
    static void refresh(uint64_t serial, const std::vector<FluentMenuItem>& items);
    static bool isOpen(uint64_t serial);

    // 关闭当前打开的菜单（如果有）
    static void dismiss();
};

} // namespace fluent
