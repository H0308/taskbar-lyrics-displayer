## Windows任务栏歌词 v3.4.0
把 QQ 音乐、网易云、汽水音乐、Spotify和椒盐音乐的歌词嵌入 Windows 10/11 任务栏——滚动歌词、每日一言、快速打开、滴答清单今日任务、逐字高亮、播放控制、音频频谱，支持 Windows 11 任务栏上、下、左、右四边布局。程序本体为 C++ 原生实现，无 Electron、WebView 和 .NET/WPF 运行时，秉持工具软件应尽可能少占内存的原则。

### 新增功能

- 新增伴听宠物开关
- 性能设置新增省内存渲染开关 @hyrinx

### 功能优化与修复

- 优化文本渲染配置，使用固定 gamma 值并调整抗锯齿模式
- 优化梦幻波浪频谱在歌曲暂停时的展示效果
- 修复今日诗词token无重试导致诗词可能获取失败的问题
- 大尺寸对话框关闭前先缩窗，消除销毁瞬间内存峰值 @hyrinx

### 下载与使用

下载软件安装包 `WindowsTaskbarLyrics-3.4.0-Setup.exe` 安装使用，安装向导提供简体中文界面。

如果安装前检测到 WindowsTaskbarLyrics 正在运行，请先通过系统托盘图标退出软件，再点击安装程序中的「重试」继续安装。发布包包含前置依赖时，安装程序会自动安装 Microsoft Visual C++ 运行库。

也可以在软件的「关于」窗口中选择 GitHub 或 Gitee 更新源，检查并安装新版本。

### 注意事项

首次运行如被 SmartScreen 拦截，点击「更多信息」→「仍要运行」即可

### 自行构建

Visual Studio 2022 + vcpkg + CMake + Ninja，详见 [README](https://github.com/H0308/taskbar-lyrics-displayer?tab=readme-ov-file)。
