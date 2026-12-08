#pragma once
#include "ui/settings_dialog.h"
#include "ui/settings_icons.h"
#include "ui/settings/ids.h"
#include <algorithm>
#include <string>

namespace settings_ui {
// 显示器选择按钮同时带出该显示器的展示模式，便于在其他页面确认当前按哪种模式配置。
inline std::wstring monitorScopeText(const SettingsState& state, bool monitorActive) {
    static constexpr const wchar_t* kModeNames[] = {L"内嵌", L"沉浸", L"Dock 模式", L"悬浮"};
    if (!state.multiMonitorConnected)
        return state.taskbarMonitorLabel;
    return state.taskbarMonitorLabel + L" · " +
           (monitorActive ? kModeNames[std::clamp(state.taskbarViewMode, 0, 3)] : L"未启用");
}

inline fluent::ThemeMode themeModeFromIndex(int index) {
    switch (index) {
    case 1:
        return fluent::ThemeMode::FollowApp;
    case 2:
        return fluent::ThemeMode::Light;
    case 3:
        return fluent::ThemeMode::Dark;
    case 0:
    default:
        return fluent::ThemeMode::FollowSystem;
    }
}

inline int themeModeIndex(fluent::ThemeMode mode) {
    switch (mode) {
    case fluent::ThemeMode::FollowApp:
        return 1;
    case fluent::ThemeMode::Light:
        return 2;
    case fluent::ThemeMode::Dark:
        return 3;
    case fluent::ThemeMode::FollowSystem:
    default:
        return 0;
    }
}

inline const wchar_t* idleQuoteSourceHint(int source) {
    if (source == 1)
        return L"今日诗词会根据客户端网络 IP、时间等信息进行推荐，并在本地保存接口 Token。";
    if (source == 2)
        return L"通过一言的网易云分类获取每日一句";
    return L"默认使用一言获取每日一言。";
}

inline const wchar_t* backgroundAdjustmentHint(bool supported) {
    if (!supported)
        return L"背景模糊层初始化失败，请查看运行日志中的 dock-backdrop 信息。";
    return L"";
}

inline const wchar_t* backgroundAdjustmentLabel(bool immersive, int mode) {
    if (immersive)
        return mode == 1 ? L"沉浸模式背景不透明度" : L"沉浸模式背景模糊程度";
    return mode == 1 ? L"背景不透明度" : L"背景模糊程度";
}

inline constexpr const wchar_t* kFontSettingNotice =
    L"用于任务栏歌词、每日一言、歌曲信息、沉浸模式时间/日期和 Dock、内嵌模式资源监视。";
inline settings_icon::Kind iconForRow(int id) {
    switch (id) {
    case kIdTaskbarTheme:
    case kIdWindowTheme:
        return settings_icon::Kind::Theme;
    case kIdPickFont:
    case kIdPickUiFont:
    case kIdDockResourceSmallFont:
        return settings_icon::Kind::Font;
    case kIdUiFontSource:
        return settings_icon::Kind::Follow;
    case kIdSongInfo:
        return settings_icon::Kind::SongInfo;
    case kIdAlbumCover:
        return settings_icon::Kind::AlbumCover;
    case kIdPlatformIcon:
    case kIdGenericSmtcEnabled:
        return settings_icon::Kind::Platform;
    case kIdCoverEffect:
        return settings_icon::Kind::Vinyl;
    case kIdProgressBackground:
        return settings_icon::Kind::Progress;
    case kIdProgressBackgroundOpacity:
    case kIdCoverBackgroundOpacity:
        return settings_icon::Kind::Opacity;
    case kIdTaskbarBackground:
        return settings_icon::Kind::Background;
    case kIdIdleQuoteBackground:
        return settings_icon::Kind::DynamicBackground;
    case kIdIdleQuoteBackgroundScope:
    case kIdGenericSmtcFilterMode:
        return settings_icon::Kind::Scope;
    case kIdRenderMode:
    case kIdFullscreenRenderMode:
        return settings_icon::Kind::RenderMode;
    case kIdFrameRate:
        return settings_icon::Kind::Refresh;
    case kIdCacheCleanup:
        return settings_icon::Kind::Folder;
    case kIdTaskbarContextMenu:
    case kIdTaskbarViewMode:
    case kIdFloatingStyle:
    case kIdSongTransitionEnabled:
    case kIdTaskbarMonitor:
    case kIdMonitorEnabled:
    case kIdApplyMonitorToAll:
    case kIdFullscreenRenderModeMonitor:
        return settings_icon::Kind::Display;
    case kIdAppBarEdge:
    case kIdDockResourcePlacement:
        return settings_icon::Kind::Position;
    case kIdFloatingLocked:
    case kIdFloatingTopmost:
        return settings_icon::Kind::Persist;
    case kIdFloatingCapsuleAutoHide:
    case kIdFloatingCapsuleOrientation:
        return settings_icon::Kind::Position;
    case kIdFloatingBarScale:
        return settings_icon::Kind::Font;
    case kIdEmbeddedLength:
        return settings_icon::Kind::Alignment;
    case kIdFloatingBackgroundOpacity:
        return settings_icon::Kind::Opacity;
    case kIdFloatingInvertBackground:
        return settings_icon::Kind::Contrast;
    case kIdFloatingIgnoreFullscreen:
        return settings_icon::Kind::Fullscreen;
    case kIdImmersiveBackgroundBlur:
    case kIdDockBackgroundBlur:
    case kIdImmersiveBackgroundAdjustment:
    case kIdDockBackgroundAdjustment:
        return settings_icon::Kind::Background;
    case kIdEmbeddedResourceMonitor:
    case kIdDockResourceMetrics:
    case kIdDockResourceHideLabels:
        return settings_icon::Kind::Performance;
    case kIdHoverControls:
        return settings_icon::Kind::Hover;
    case kIdHoverControlStyle:
        return settings_icon::Kind::Control;
    case kIdInlineControlDisplayMode:
    case kIdFloatingCardTrigger:
        return settings_icon::Kind::Trigger;
    case kIdFloatingCardBackground:
        return settings_icon::Kind::Background;
    case kIdFloatingCardBackgroundColor:
    case kIdSpectrumColorMode:
    case kIdSpectrumColor:
    case kIdLyricPlayedGradient:
    case kIdFontColor:
        return settings_icon::Kind::Color;
    case kIdSimulateWordByWord:
    case kIdAiSyllableTimingEnabled:
        return settings_icon::Kind::WordByWord;
    case kIdFloatingCardFollowAlbum:
    case kIdFollowAlbum:
        return settings_icon::Kind::Follow;
    case kIdFloatingCardAutoTextContrast:
        return settings_icon::Kind::Contrast;
    case kIdSpectrum:
    case kIdSpectrumStyle:
        return settings_icon::Kind::Spectrum;
    case kIdSpectrumEffectFirst:
    case kIdSpectrumEffectFirst + 1:
    case kIdSpectrumEffectFirst + 2:
    case kIdSpectrumEffectFirst + 3:
    case kIdSpectrumGradient:
        return settings_icon::Kind::Gradient;
    case kIdSpectrumBackground:
        return settings_icon::Kind::Wave;
    case kIdSpectrumOpacity:
        return settings_icon::Kind::Opacity;
    case kIdLyricEffectFirst:
    case kIdLyricEffectFirst + 1:
    case kIdLyricEffectFirst + 2:
    case kIdLyricEffectFirst + 3:
    case kIdLyricEffectFirst + 4:
    case kIdLyricEffectFirst + 5:
    case kIdLyricEffectFirst + 6:
    case kIdLyricEffectFirst + 7:
    case kIdLyricEffectFirst + 8:
    case kIdAiEasterEggsEnabled:
        return settings_icon::Kind::Lyrics;
    case kIdSongToast:
    case kIdSongToastPreview:
        return settings_icon::Kind::Toast;
    case kIdSongToastMonitor:
        return settings_icon::Kind::Display;
    case kIdSongToastDuration:
        return settings_icon::Kind::Duration;
    case kIdSongToastSkipFullscreen:
    case kIdFullscreenRenderModeEnabled:
        return settings_icon::Kind::Fullscreen;
    case kIdSongToastPosition:
        return settings_icon::Kind::Position;
    case kIdIdleTextEnabled:
        return settings_icon::Kind::Idle;
    case kIdQuickStartEnabled:
        return settings_icon::Kind::QuickLaunch;
    case kIdIdleQuote:
    case kIdIdleCustomWelcome:
        return settings_icon::Kind::Quote;
    case kIdIdleQuoteSource:
        return settings_icon::Kind::Language;
    case kIdIdleQuoteRefreshInterval:
        return settings_icon::Kind::Refresh;
    case kIdIdleApps:
    case kIdGenericSmtcApps:
    case kIdCustomLocalLyricsPlayers:
    case kIdAiTrackMatchFirstPlayers:
        return settings_icon::Kind::Apps;
    case kIdTickTickApiToken:
        return settings_icon::Kind::Api;
    case kIdTickTickConnect:
        return settings_icon::Kind::Connect;
    case kIdTickTickRefresh:
        return settings_icon::Kind::Sync;
    case kIdTickTickDisconnect:
        return settings_icon::Kind::Disconnect;
    case kIdTickTickEnabled:
        return settings_icon::Kind::Apps;
    case kIdDoubleLine:
    case kIdSecondaryOn:
        return settings_icon::Kind::DoubleLine;
    case kIdAlignment:
    case kIdIdleQuoteAlignment:
        return settings_icon::Kind::Alignment;
    case kIdSecondaryType:
        return settings_icon::Kind::Language;
    case kIdAiSecondaryEnabled:
    case kIdAiTranslationStyle:
        return settings_icon::Kind::Language;
    case kIdAiServiceEnabled:
        return settings_icon::Kind::Ai;
    case kIdAiAlwaysTranslate:
        return settings_icon::Kind::Trigger;
    case kIdAiTrackMatchEnabled:
        return settings_icon::Kind::Search;
    case kIdAiBaseUrl:
    case kIdAiModel:
    case kIdAiApiKey:
        return settings_icon::Kind::Api;
    case kIdAiTestConnection:
        return settings_icon::Kind::Connect;
    case kIdQqLocalLyricsEnabled:
    case kIdCustomLocalLyricsEnabled:
        return settings_icon::Kind::LocalLyrics;
    case kIdCustomLocalLyricsScope:
        return settings_icon::Kind::Platform;
    case kIdQqLocalLyricsPath:
    case kIdCustomLocalLyricsPath:
        return settings_icon::Kind::Folder;
    case kIdQqLocalLyricsPersistOrder:
        return settings_icon::Kind::Persist;
    case kIdLyricSourceOrderPreview:
        return settings_icon::Kind::Scope;
    default:
        return settings_icon::Kind::None;
    }
}

} // namespace settings_ui
