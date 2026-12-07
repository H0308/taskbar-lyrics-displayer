#include "ui/settings/sections.h"
#include "ui/settings/section_labels.h"
#include "ui/settings/section_metrics.h"
#include "ui/settings/ai_section.h"
#include "ui/settings/lyric_section.h"
#include "ui/settings/spectrum_section.h"
#include <algorithm>

namespace settings_ui {
Row& SettingsSections::addRow(int page, int id, ControlKind kind, const wchar_t* text,
                              const wchar_t* hint, float controlW, float height) {
    return RowBuilder(rows[page]).addRow(id, kind, text, hint, controlW, height);
}

Row& SettingsSections::addToggle(int page, int id, const wchar_t* text, bool checked) {
    return RowBuilder(rows[page]).addToggle(id, text, checked);
}

Row& SettingsSections::addRadio(int page, int id, const wchar_t* text, const wchar_t* hint,
                                std::vector<std::wstring> options, int selected, bool enabled,
                                float height) {
    return RowBuilder(rows[page])
        .addRadio(id, text, hint, std::move(options), selected, enabled, height);
}

Row& SettingsSections::addModeGrid(int page, int id, const wchar_t* text, const wchar_t* hint,
                                   std::vector<std::wstring> options,
                                   std::vector<std::wstring> optionHints, int selected,
                                   bool enabled, float height) {
    Row& row = addRow(page, id, ControlKind::ModeGrid, text, hint, 0.0f, height);
    row.options = std::move(options);
    row.optionHints = std::move(optionHints);
    row.selected = selected;
    row.enabled = enabled;
    return row;
}

Row& SettingsSections::addSlider(int page, int id, const wchar_t* text, int value, bool enabled,
                                 const wchar_t* hint, float height) {
    return RowBuilder(rows[page]).addSlider(id, text, value, enabled, hint, height);
}

Row& SettingsSections::addButton(int page, int id, const wchar_t* text, const wchar_t* hint,
                                 const wchar_t* controlText, float height) {
    return RowBuilder(rows[page]).addButton(id, text, hint, controlText, height);
}

Row& SettingsSections::addHeader(int page, const wchar_t* text) {
    return RowBuilder(rows[page]).addHeader(text);
}

void SettingsSections::createDisplayRows() {
    const bool minimal = minimalModeActive();
    addHeader(0, L"主题");
    addRadio(0, kIdTaskbarTheme, L"任务栏内容主题",
             L"“系统”和“应用”分别跟随 Windows 的系统模式与应用模式。",
             {L"系统", L"应用", L"浅色", L"深色"}, themeModeIndex(state.taskbarThemeMode), true,
             kRowTallH);
    addRadio(0, kIdWindowTheme, L"对话框与悬浮窗主题",
             L"独立设置普通对话框与悬浮窗的深浅色，不影响任务栏内容。",
             {L"系统", L"应用", L"浅色", L"深色"}, themeModeIndex(state.windowThemeMode), true,
             kRowTallH);
    addHeader(0, L"字体");
    Row& font = addButton(0, kIdPickFont, L"通用字体", kFontSettingNotice, L"选择字体…", kRowTallH);
    font.valueText = state.fontDesc;
    addRadio(0, kIdUiFontSource, L"界面字体来源", L"",
             {L"独立选择", L"跟随通用字体", L"默认"}, static_cast<int>(state.uiFontSource),
             true, kRowTallH);
    Row& uiFont = addButton(0, kIdPickUiFont, L"界面字体", L"",
                            L"设置字体…", kRowTallH);
    uiFont.valueText = state.uiFontDesc;
    uiFont.enabled = state.uiFontSource == UiFontSource::Independent;
    addHeader(0, L"歌曲信息与封面");
    addToggle(0, kIdSongInfo, L"显示歌曲信息", state.songInfoVisible);
    Row& albumCover = addRow(0, kIdAlbumCover, ControlKind::Toggle, L"显示专辑封面",
                             L"点击专辑封面可以打开当前音乐播放器。", 40.0f, kRowTallH);
    albumCover.checked = state.albumCoverVisible;
    Row& platformIcon = addToggle(0, kIdPlatformIcon, L"显示平台图标", state.platformIconVisible);
    platformIcon.enabled = state.albumCoverVisible;
    addRadio(0, kIdCoverEffect, L"专辑封面效果", nullptr, {L"默认", L"黑胶唱片"},
             minimal ? 0 : (state.coverEffectVinyl ? 1 : 0), state.albumCoverVisible && !minimal,
             kCoverEffectRowH);
    addHeader(0, L"菜单交互");
    Row& taskbarContextMenu = addRow(
        0, kIdTaskbarContextMenu, ControlKind::Toggle, L"右键显示任务栏歌词菜单",
        L"关闭后，右键任务栏歌词不再弹出菜单；托盘图标的右键菜单不受影响。", 40.0f, kRowTallH);
    taskbarContextMenu.checked = state.taskbarContextMenu;
}

void SettingsSections::createTaskbarModeRows() {
    const bool vertical = state.editingMonitorVertical;
    const bool monitorActive = !state.multiMonitorConnected || state.monitorEnabled;
    addHeader(kTaskbarModePage, L"显示器配置");
    Row& taskbarMonitor = addButton(
        kTaskbarModePage, kIdTaskbarMonitor, L"当前配置显示器",
        state.multiMonitorConnected
            ? L"以下展示模式、背景与资源监视配置均仅对当前选中的显示器生效。"
            : L"当前仅连接一台显示器；连接多台显示器后可分别为每台显示器设置不同模式与效果。",
        state.taskbarMonitorLabel.c_str(), kRowTallH);
    taskbarMonitor.enabled = state.multiMonitorConnected;
    Row& monitorEnabled = addRow(
        kTaskbarModePage, kIdMonitorEnabled, ControlKind::Toggle, L"在此显示器显示",
        state.multiMonitorConnected
            ? (state.monitorDisableAllowed
                   ? L"关闭后仅隐藏该显示器，并保留它当前的模式与效果设置。"
                   : L"至少保留一台显示器显示；如需全部关闭，请使用右键菜单中的「关闭任务栏歌词」。")
            : L"单显示器下如需关闭，请使用右键菜单中的「关闭任务栏歌词」。",
        40.0f, kRowTallH);
    monitorEnabled.checked = monitorActive;
    monitorEnabled.enabled =
        state.multiMonitorConnected && (!monitorActive || state.monitorDisableAllowed);
    Row& applyAll = addButton(
        kTaskbarModePage, kIdApplyMonitorToAll, L"同步到全部显示器",
        L"将当前显示器的模式、内嵌歌词长度、背景、Dock 位置与资源监视配置应用到全部已连接显示器。",
        L"应用到全部", kRowTallH);
    applyAll.enabled = state.multiMonitorConnected;
    addHeader(kTaskbarModePage, L"展示模式");
    addRadio(kTaskbarModePage, kIdTaskbarViewMode, L"任务栏歌词展示模式", nullptr,
             {L"内嵌", L"沉浸", L"Dock 模式", L"悬浮"}, std::clamp(state.taskbarViewMode, 0, 3),
             monitorActive, kRowTallH);
    addRadio(kTaskbarModePage, kIdAppBarEdge, L"Dock 位置", nullptr,
             {L"顶部", L"底部"}, std::clamp(state.appBarEdge, 0, 1),
             monitorActive && state.taskbarViewMode == 2, kRowH);
    addHeader(kTaskbarModePage, L"内嵌模式");
    addSlider(kTaskbarModePage, kIdEmbeddedLength, L"", 0,
              monitorActive && state.editingMonitorHasTaskbar && state.taskbarViewMode == 0,
              L"", kRowTallH);
    updateEmbeddedLengthRow();
    addHeader(kTaskbarModePage, L"悬浮模式");
    const bool floatingActive = monitorActive && state.taskbarViewMode == 3;
    addRadio(kTaskbarModePage, kIdFloatingStyle, L"悬浮样式", nullptr,
             {L"透明歌词条", L"胶囊"}, std::clamp(state.floatingStyle, 0, 1),
             floatingActive, kRowH);
    Row& floatingScale =
        addSlider(kTaskbarModePage, kIdFloatingBarScale, L"歌词条缩放", state.floatingBarScale,
                  floatingActive && state.floatingStyle == 0, nullptr, kRowH);
    floatingScale.minValue = kFloatingBarScaleMin;
    floatingScale.maxValue = kFloatingBarScaleMax;
    floatingScale.value =
        std::clamp(state.floatingBarScale, kFloatingBarScaleMin, kFloatingBarScaleMax);
    addSlider(kTaskbarModePage, kIdFloatingBackgroundOpacity, L"背景不透明度",
              state.floatingBackgroundOpacity, floatingActive, nullptr, kRowH);
    Row& floatingInvert = addRow(kTaskbarModePage, kIdFloatingInvertBackground,
                                 ControlKind::Toggle, L"背景颜色反转", nullptr, 40.0f, kRowH);
    floatingInvert.checked = state.floatingInvertBackground;
    floatingInvert.enabled = floatingActive;
    addRadio(kTaskbarModePage, kIdFloatingCapsuleOrientation, L"胶囊布局",
             L"竖向胶囊沿用侧边任务栏的竖排歌词，适合放在屏幕左右两侧。",
             {L"横向", L"竖向"}, state.floatingCapsuleVertical ? 1 : 0,
             floatingActive && state.floatingStyle == 1, kRowTallH);
    Row& floatingAutoHide = addRow(
        kTaskbarModePage, kIdFloatingCapsuleAutoHide, ControlKind::Toggle, L"贴边自动折叠",
        L"横向胶囊贴住屏幕顶部或底部、竖向胶囊贴住左侧或右侧时，鼠标离开后折叠为只显示一句歌词"
        L"的灵动岛，悬停时展开；不贴边时保持完整胶囊，不会自动吸附。",
        40.0f, kRowTallH);
    floatingAutoHide.checked = state.floatingCapsuleAutoHide;
    floatingAutoHide.enabled = floatingActive && state.floatingStyle == 1;
    Row& floatingTopmost = addRow(kTaskbarModePage, kIdFloatingTopmost, ControlKind::Toggle,
                                  L"窗口置顶", nullptr, 40.0f, kRowH);
    floatingTopmost.checked = state.floatingTopmost;
    floatingTopmost.enabled = floatingActive;
    Row& floatingIgnoreFullscreen = addRow(
        kTaskbarModePage, kIdFloatingIgnoreFullscreen, ControlKind::Toggle,
        L"不受全屏自动切换影响",
        L"「性能 → 全屏应用时自动切换模式」不再作用于此显示器的悬浮窗口。", 40.0f, kRowTallH);
    floatingIgnoreFullscreen.checked = state.floatingIgnoreFullscreen;
    floatingIgnoreFullscreen.enabled = floatingActive;
    Row& floatingLocked = addRow(kTaskbarModePage, kIdFloatingLocked, ControlKind::Toggle,
                                 L"锁定悬浮歌词", nullptr, 40.0f, kRowH);
    floatingLocked.checked = state.floatingLocked;
    floatingLocked.enabled = floatingActive;
    addHeader(kTaskbarModePage, L"沉浸模式背景");
    addRadio(kTaskbarModePage, kIdImmersiveBackgroundAdjustment, L"调整方式", nullptr,
             {L"模糊程度", L"不透明度"}, std::clamp(state.immersiveBackgroundAdjustment, 0, 1),
             monitorActive && !vertical && state.editingMonitorHasTaskbar &&
                 state.taskbarViewMode == 1 && state.backgroundBlurSupported,
             kRowH);
    addSlider(kTaskbarModePage, kIdImmersiveBackgroundBlur,
              backgroundAdjustmentLabel(true, state.immersiveBackgroundAdjustment),
              state.immersiveBackgroundBlur,
              monitorActive && !vertical && state.editingMonitorHasTaskbar &&
                  state.taskbarViewMode == 1 && state.backgroundBlurSupported,
              backgroundAdjustmentHint(state.backgroundBlurSupported),
              kRowTallH);
    addHeader(kTaskbarModePage, L"Dock 背景");
    addRadio(kTaskbarModePage, kIdDockBackgroundAdjustment, L"调整方式", nullptr,
             {L"模糊程度", L"不透明度"}, std::clamp(state.dockBackgroundAdjustment, 0, 1),
             monitorActive && state.taskbarViewMode == 2 && state.backgroundBlurSupported, kRowH);
    addSlider(
        kTaskbarModePage, kIdDockBackgroundBlur,
        backgroundAdjustmentLabel(false, state.dockBackgroundAdjustment), state.dockBackgroundBlur,
        monitorActive && state.taskbarViewMode == 2 && state.backgroundBlurSupported,
        backgroundAdjustmentHint(state.backgroundBlurSupported),
        kRowTallH);
    addHeader(kTaskbarModePage, L"资源监视");
    Row& embeddedResources = addRow(
        kTaskbarModePage, kIdEmbeddedResourceMonitor, ControlKind::Toggle, L"内嵌模式显示资源监视",
        L"仅内嵌模式生效。按下方已勾选的监控项顺序显示，多页可用滚轮切换。",
        40.0f, kRowTallH);
    embeddedResources.checked = state.embeddedResourceMonitor;
    embeddedResources.enabled = monitorActive && state.taskbarViewMode == 0;
    addRadio(kTaskbarModePage, kIdDockResourcePlacement, L"资源监视位置", nullptr,
             vertical ? std::vector<std::wstring>{L"顶部", L"底部"}
                      : std::vector<std::wstring>{L"左侧", L"右侧"},
             std::clamp(state.dockResourcePlacement, 0, 1),
             monitorActive && state.taskbarViewMode == 0 && state.embeddedResourceMonitor, kRowH);
    Row& resourceMetrics = addButton(
        kTaskbarModePage, kIdDockResourceMetrics, L"显示监控项", L"", L"选择监控项…", kRowTallH);
    resourceMetrics.options = {L"CPU 使用率", L"内存使用率", L"上行速度",
                               L"下行速度",   L"GPU 使用率", L"CPU 频率"};
    Row& dockResourceSmallFont =
        addRow(kTaskbarModePage, kIdDockResourceSmallFont, ControlKind::Toggle, L"紧凑显示",
               L"缩小资源监视字号，收紧双行布局的行距。", 40.0f, kRowTallH);
    dockResourceSmallFont.checked = state.dockResourceSmallFont;
    Row& dockResourceHideLabels =
        addRow(kTaskbarModePage, kIdDockResourceHideLabels, ControlKind::Toggle, L"隐藏监控标签",
               L"常态仅显示数值以节省空间；翻页、开启或移入资源区时短暂提示指标名称。",
               40.0f, kRowTallH);
    dockResourceHideLabels.checked = state.dockResourceHideLabels;
    const bool resourceExtrasEnabled =
        state.taskbarViewMode == 2 ||
        (state.taskbarViewMode == 0 && state.embeddedResourceMonitor);
    resourceMetrics.enabled = resourceExtrasEnabled;
    if (auto* row = findRow(kIdDockResourceSmallFont))
        row->enabled = resourceExtrasEnabled;
    if (auto* row = findRow(kIdDockResourceHideLabels))
        row->enabled = resourceExtrasEnabled;
}

void SettingsSections::createIdleRows() {
    const bool vertical = state.verticalTaskbar;
    addHeader(kIdlePage, L"空闲内容");
    Row& idleText = addRow(kIdlePage, kIdIdleTextEnabled, ControlKind::Toggle, L"显示空闲文字",
                           L"控制每日一言或欢迎语的显示，不影响资源监视、快捷启动和滴答清单。",
                           40.0f, kRowTallH);
    idleText.checked = state.idleTextEnabled;
    addRadio(kIdlePage, kIdIdleQuote, L"空闲文字类型", nullptr,
             {L"每日一言", L"欢迎语"}, idleTextMode(), state.idleTextEnabled, kRowH);
    addButton(
        kIdlePage, kIdIdleCustomWelcome, L"自定义欢迎语",
        L"选择欢迎语时显示自定义内容，最多 20 个字符且不能为纯空格；留空则恢复按时间和日期类型生成的默认欢迎语。",
        L"编辑…", kRowTallH);
    addRadio(kIdlePage, kIdIdleQuoteSource, L"每日一言来源",
             idleQuoteSourceHint(state.idleQuoteSource), {L"一言", L"今日诗词", L"网易云热评"},
             state.idleQuoteSource, state.idleTextEnabled && idleTextMode() == 0, kRowTallH);
    addRadio(kIdlePage, kIdIdleQuoteRefreshInterval, L"每日一言更新频率", nullptr,
             {L"每天", L"每 12 小时", L"每小时"}, state.idleQuoteRefreshInterval,
             state.idleTextEnabled && idleTextMode() == 0, kRowTallH);
    addRadio(kIdlePage, kIdIdleQuoteAlignment, L"每日一言字体对齐方式",
             L"仅影响任务栏和悬浮卡片中的每日一言，不影响正常歌词对齐。",
             {L"左对齐", L"居中", L"右对齐"}, vertical ? 0 : state.idleQuoteAlignment,
             state.idleTextEnabled && idleTextMode() == 0 && !vertical, kRowH);
    addHeader(kIdlePage, L"快捷启动");
    Row& quickStart = addRow(kIdlePage, kIdQuickStartEnabled, ControlKind::Toggle, L"启用快捷启动",
                             L"控制已配置应用的快捷启动入口，不影响空闲文字、资源监视和今日任务。",
                             40.0f, kRowTallH);
    quickStart.checked = state.quickStartEnabled;
    Row& idleApps = addRow(
        kIdlePage, kIdIdleApps, ControlKind::AppList, L"可打开的应用",
        L"可拖动应用条目调整快速启动顺序；通过文件选择器添加本地 EXE，最多添加 10 个应用；开关统一控制名称显示。",
        0.0f,
        kIdleAppsBaseH +
            static_cast<float>(std::max<size_t>(1, state.idleApps.size())) * kIdleAppItemH);
    idleApps.checked = state.idleAppNamesVisible;
    idleApps.height = idleApps.minHeight;
    idleApps.enabled = state.quickStartEnabled;
    updateIdleRowsEnabled();
    addHeader(kIdlePage, L"滴答清单");
    Row& tickTickEnabled =
        addRow(kIdlePage, kIdTickTickEnabled, ControlKind::Toggle, L"启用滴答清单",
               L"开启后自动同步今日任务，并提供独立的今日任务入口。", 40.0f, kRowTallH);
    tickTickEnabled.checked = state.tickTickEnabled;
    addButton(kIdlePage, kIdTickTickApiToken, L"API 口令",
              L"在滴答清单网页版的「设置 → 账号与安全 → API 口令」中创建后填写。",
              state.tickTickApiTokenConfigured ? L"已配置" : L"编辑…", kRowTallH);
    addButton(kIdlePage, kIdTickTickConnect, L"连接滴答清单",
              L"验证普通用户 API 口令，并读取今天的未完成任务。",
              state.tickTickConnected ? L"重新连接" : L"连接…", kRowTallH);
    addButton(kIdlePage, kIdTickTickRefresh, L"同步今日任务",
              L"从滴答清单读取今天的未完成任务，并刷新卡片内容。",
              state.tickTickSyncing ? L"同步中…" : L"立即同步", kRowH);
    addButton(kIdlePage, kIdTickTickDisconnect, L"断开连接", L"删除本机保存的滴答清单 API 口令。",
              L"断开", kRowH);
    updateTickTickRows();
}

void SettingsSections::createBackgroundRows() {
    const bool minimal = minimalModeActive();
    addHeader(0, L"背景效果");
    Row& progressBackground = addRow(
        0, kIdProgressBackground, ControlKind::Toggle, L"播放进度背景",
        L"从窗口左缘到歌词右缘，按播放进度填充专辑主题色；与频谱的背景波浪互斥", 40.0f, kRowTallH);
    progressBackground.checked = minimal ? false : state.progressBackground;
    addSlider(0, kIdProgressBackgroundOpacity, L"进度背景不透明度", state.progressBackgroundOpacity,
              !minimal && state.progressBackground);
    addRadio(
        0, kIdTaskbarBackground, L"任务栏内容背景",
        L"封面模糊将专辑封面高斯模糊后铺满背景；纯色跟随任务栏深浅色；画在最底层，可与播放进度背景、背景波浪叠加",
        {L"无", L"封面模糊", L"纯色"}, minimal ? 0 : state.taskbarBackground, !minimal, kRowTallH);
    addSlider(0, kIdCoverBackgroundOpacity, L"封面背景不透明度", state.coverBackgroundOpacity,
              !minimal && state.taskbarBackground == 1);
    addRadio(
        0, kIdIdleQuoteBackground, L"任务栏内容动态背景",
        L"选择任务栏动态背景效果；作用范围在下方单独设置，关闭的内容区域不绘制背景，悬浮卡片不使用此效果，极简模式下暂时关闭。",
        {L"无", L"落叶", L"闪烁星星", L"二进制", L"流光粒子"}, state.idleQuoteBackground, !minimal,
        kIdleQuoteBackgroundRowH);
    addModeGrid(
        0, kIdIdleQuoteBackgroundScope, L"动态背景作用范围",
        L"仅歌词覆盖已显示的封面、歌曲信息、歌词和频谱区域；仅待机内容覆盖每日一言和资源监视区域，各区域关闭后不绘制；都启用时覆盖整个任务栏内容窗口。",
        {L"都不启用", L"仅待机内容启用", L"仅歌词启用", L"都启用"},
        {L"不显示动态背景", L"每日一言和资源监视区域", L"封面、歌曲信息、歌词和频谱区域", L"整个任务栏内容区域"},
        state.idleQuoteBackgroundScope, !minimal && state.idleQuoteBackground != 0, kModeGridMinH);
}

void SettingsSections::createMediaControlRows() {
    const bool minimal = minimalModeActive();
    const bool forcedHoverByMinimal = minimal && state.hoverControlStyle == 1;
    addHeader(kMediaPopupPage, L"播放控件");
    addToggle(kMediaPopupPage, kIdHoverControls, L"显示播放控件", state.hoverControls);
    addRadio(
        kMediaPopupPage, kIdHoverControlStyle, L"控件样式",
        L"内嵌控件直接嵌入任务栏，仅提供播放操作，可在下方切换悬浮显示或常驻显示；媒体卡片还显示歌词进度，其打开方式由“悬浮卡片”中的“悬浮卡片展开方式”决定，点击应用图标或名称可打开播放器。只有支持的播放器才会显示播放模式控制按钮。",
        {L"内嵌控件", L"媒体卡片"}, minimal ? 0 : state.hoverControlStyle,
        state.hoverControls && !minimal, kHoverControlStyleRowH);
    addRadio(
        kMediaPopupPage, kIdInlineControlDisplayMode, L"内嵌显示方式", nullptr,
        {L"悬浮显示", L"常驻显示"},
        (state.verticalTaskbar || forcedHoverByMinimal)
            ? 0
            : std::clamp(state.inlineControlDisplayMode, 0, 1),
        state.hoverControls && !state.verticalTaskbar && state.hoverControlStyle == 0 &&
            !forcedHoverByMinimal,
        kRowTallH);
}

void SettingsSections::createPlayerRows() {
    addHeader(kPlayerPage, L"通用识别");
    Row& genericSmtc = addRow(
        kPlayerPage, kIdGenericSmtcEnabled, ControlKind::Toggle, L"通用 SMTC 识别",
        L"开启后可识别浏览器及其他支持 Windows 系统媒体控制（SMTC）的应用；关闭后仅识别已深度适配的音乐播放器。",
        40.0f, kRowTallH);
    genericSmtc.checked = state.genericSmtcEnabled;
    addRadio(kPlayerPage, kIdGenericSmtcFilterMode, L"识别范围", nullptr,
             {L"全部应用", L"仅白名单", L"排除黑名单"},
             std::clamp(state.genericSmtcFilterMode, 0, 2), state.genericSmtcEnabled, kRowH);
    const int mode = std::clamp(state.genericSmtcFilterMode, 0, 2);
    const wchar_t* listTitle = mode == 1   ? L"白名单应用"
                               : mode == 2 ? L"黑名单应用"
                                           : L"规则应用列表";
    const wchar_t* listHint =
        mode == 1
            ? L"仅识别列表中的通用 SMTC 应用。"
        : mode == 2
            ? L"忽略列表中的通用 SMTC 应用，其余支持的软件正常识别。"
            : L"切换为“仅白名单”或“排除黑名单”后可管理需要指定识别或排除的软件。";
    const size_t visibleCount = mode == 0 ? 0 : state.genericSmtcRules.size();
    Row& genericApps = addRow(
        kPlayerPage, kIdGenericSmtcApps, ControlKind::AppList, listTitle, listHint, 0.0f,
        kIdleAppsBaseH + static_cast<float>(std::max<size_t>(1, visibleCount)) * kIdleAppItemH);
    genericApps.height = genericApps.minHeight;
    genericApps.enabled = state.genericSmtcEnabled && mode != 0;
}

void SettingsSections::createFloatingCardRows() {
    const bool minimal = minimalModeActive();
    addHeader(kFloatingCardPage, L"行为");
    addRadio(
        kFloatingCardPage, kIdFloatingCardTrigger, L"悬浮卡片展开方式", nullptr,
        {L"悬浮展开", L"点击展开"}, state.floatingCardTrigger, !minimal, kRowTallH);
    addHeader(kFloatingCardPage, L"背景");
    addRadio(kFloatingCardPage, kIdFloatingCardBackground, L"悬浮卡片背景",
             L"音乐控件、每日一言和快捷启动卡片共用纯色或 Windows 磨砂玻璃背景。",
             {L"纯色", L"磨砂玻璃"}, state.floatingCardBackground, !minimal, kRowTallH);
    Row& floatingCardBackgroundColor =
        addButton(kFloatingCardPage, kIdFloatingCardBackgroundColor, L"悬浮卡片背景颜色",
                  L"磨砂背景未使用有效专辑色时，媒体卡片、每日一言和快捷启动卡片共用此颜色。",
                  colorText(state.floatingCardBackgroundColor).c_str(), kRowTallH);
    floatingCardBackgroundColor.enabled = !minimal && state.floatingCardBackground == 1;
    Row& floatingCardFollowAlbum = addRow(
        kFloatingCardPage, kIdFloatingCardFollowAlbum, ControlKind::Toggle, L"磨砂玻璃颜色跟随专辑",
        L"播放音乐且提取到有效专辑色时，磨砂卡片使用专辑色；无播放时使用上面的自定义颜色。", 40.0f,
        kRowTallH);
    floatingCardFollowAlbum.checked = state.floatingCardFollowAlbum;
    addHeader(kFloatingCardPage, L"文字");
    Row& floatingCardAutoTextContrast = addRow(
        kFloatingCardPage, kIdFloatingCardAutoTextContrast, ControlKind::Toggle,
        L"磨砂卡片字体颜色动态变化",
        L"根据卡片背后内容的明暗，自动切换黑色或白色文字；媒体卡片、每日一言和快捷启动卡片共用此设置。",
        40.0f, kRowTallH);
    floatingCardAutoTextContrast.checked = state.floatingCardAutoTextContrast;
    updateFloatingCardRowsEnabled();
}

void SettingsSections::createSongToastRows() {
    const bool minimal = minimalModeActive();
    addHeader(kSongToastPage, L"内容动画");
    Row& songTransition = addRow(
        kSongToastPage, kIdSongTransitionEnabled, ControlKind::Toggle, L"切歌动画",
        L"切歌时在任务栏和媒体卡片中滑入新内容。关闭后直接显示。", 40.0f, kRowTallH);
    songTransition.checked = state.songTransitionEnabled;
    addHeader(kSongToastPage, L"切歌弹窗");
    Row& songToast =
        addRow(kSongToastPage, kIdSongToast, ControlKind::Toggle, L"切歌时弹出歌曲信息",
               L"在所选显示器短暂弹出封面、标题和艺术家；弹窗磨砂半透明，"
               L"始终不响应鼠标操作",
               40.0f, kRowTallH);
    songToast.checked = minimal ? false : state.songToastEnabled;
    songToast.enabled = !minimal;
    Row& songToastDuration =
        addSlider(kSongToastPage, kIdSongToastDuration, L"切歌弹窗显示时长",
                  state.songToastDurationSec, !minimal && state.songToastEnabled);
    songToastDuration.minValue = 1;
    songToastDuration.maxValue = 10;
    songToastDuration.valueSuffix = L" 秒";
    Row& songToastSkipFullscreen = addToggle(kSongToastPage, kIdSongToastSkipFullscreen,
                                             L"全屏应用时关闭弹窗", state.songToastSkipFullscreen);
    songToastSkipFullscreen.enabled = !minimal && state.songToastEnabled;
    addHeader(kSongToastPage, L"弹出位置");
    addRadio(kSongToastPage, kIdSongToastMonitor, L"显示器选择",
             L"在每次弹窗出现时确定显示器，不随鼠标移动。", {L"主显示器", L"当前鼠标所在显示器"},
             state.songToastFollowMouseMonitor ? 1 : 0, !minimal && state.songToastEnabled,
             kRowTallH);
    addRadio(kSongToastPage, kIdSongToastPosition, L"切歌弹窗位置", nullptr, {L"中上", L"中下"},
             state.songToastPosition, !minimal && state.songToastEnabled, kSongToastPositionRowH);
    addHeader(kSongToastPage, L"效果预览");
    Row& songToastPreview =
        addButton(kSongToastPage, kIdSongToastPreview, L"预览切歌弹窗",
                  L"使用当前歌曲，按所选显示器、位置和停留时间展示；需要开启弹窗且当前有歌曲。",
                  L"预览弹窗", kRowTallH);
    songToastPreview.enabled =
        !minimal && state.songToastEnabled && state.songToastPreviewAvailable;
}

void SettingsSections::createPerformanceRows() {
    addHeader(kPerformancePage, L"渲染与资源占用");
    addRadio(kPerformancePage, kIdFrameRate, L"动画帧率",
             L"高刷新率跟随当前显示器；低渲染模式固定约 30 FPS。选择会保存。",
             {L"30 Hz", L"60 Hz", L"高刷新率"}, std::clamp(state.frameRate, 0, 2),
             state.renderMode != static_cast<int>(RenderMode::Low) &&
                 state.renderMode != static_cast<int>(RenderMode::Stopped), kRowTallH);
    addModeGrid(kPerformancePage, kIdRenderMode, L"性能模式",
                L"模式仅本次运行有效，重启软件后恢复正常模式",
                {L"正常", L"低渲染", L"完全停止", L"极简"},
                {L"完整视觉效果", L"降低帧率，节省 GPU", L"停止渲染，保留监听",
                 L"横向歌词，关闭逐字与转场"},
                std::clamp(state.renderMode, 0, kRenderModeMinimal), true, kModeGridMinH);
    addHeader(kPerformancePage, L"全屏应用");
    Row& fullscreenMode = addRow(
        kPerformancePage, kIdFullscreenRenderModeEnabled, ControlKind::Toggle,
        L"全屏应用时自动切换模式",
        L"前台存在全屏应用时自动切换到指定性能模式，退出全屏后恢复原模式。", 40.0f, kRowTallH);
    fullscreenMode.checked = state.fullscreenRenderModeEnabled;
    Row& fullscreenMonitor = addButton(
        kPerformancePage, kIdFullscreenRenderModeMonitor, L"目标显示器",
        L"选择“全部显示器”时任意显示器出现全屏应用均会切换；选择指定显示器时仅监测并切换该显示器的歌词。",
        state.fullscreenRenderModeMonitorLabel.c_str(), kRowTallH);
    fullscreenMonitor.enabled = state.fullscreenRenderModeEnabled;
    addRadio(kPerformancePage, kIdFullscreenRenderMode, L"全屏时目标模式", nullptr,
             {L"低渲染", L"完全停止", L"极简"}, std::clamp(state.fullscreenRenderMode, 0, 2),
             state.fullscreenRenderModeEnabled, kRowH);
    addHeader(kPerformancePage, L"存储");
    addButton(kPerformancePage, kIdCacheCleanup, L"清除缓存", L"", L"选择内容…", kRowTallH);
    updateCacheCleanupRow();
}

void SettingsSections::create() {
    createDisplayRows();
    createTaskbarModeRows();
    createIdleRows();
    createBackgroundRows();
    createMediaControlRows();
    createPlayerRows();
    createFloatingCardRows();
    createSongToastRows();
    createPerformanceRows();
    rows[kSpectrumPage] = settings_ui::createSpectrumRows(state);
    rows[kLyricsPage] = settings_ui::createLyricRows(state);
    rows[kAiPage] = settings_ui::createAiRows(state);
    updateProgressBackgroundRowsEnabled();
    updateCompactLyricRows();
    updateImmersiveRowsEnabled();
}

} // namespace settings_ui
