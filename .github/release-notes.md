## Windows任务栏歌词 v3.5.2
把 QQ 音乐、网易云、汽水音乐、Spotify、椒盐音乐、酷狗音乐与 Pure Music 的歌词嵌入 Windows 10/11 任务栏——滚动歌词、每日一言、快速打开、滴答清单今日任务、逐字高亮、播放控制、音频频谱，支持 Windows 11 任务栏上、下、左、右四边布局。程序本体为 C++ 原生实现，无 Electron、WebView 和 .NET/WPF 运行时，秉持工具软件应尽可能少占内存的原则。

### 新增功能

- 新增开放本机 WebSocket 扩展协议客户端与接入文档（默认连接 `127.0.0.1:28765`，支持自定义服务地址、端口与可选访问令牌；令牌仅保存在 Windows 凭据管理器中；仅在 SMTC 命中支持该协议的播放器且开关开启时按需连接，会话消失约 3 秒后断开并回收线程）
- 新增 Pure Music 播放器内置识别（`com.local.puremusic` / `com.local.puremusic.dev`、`pure-music.exe`），接入扩展快照合并（倍速时间轴、专辑主色与调色板、双轨收藏状态与能力位），并支持按平台歌曲 ID 直取原生逐字歌词（QQ QRC、酷狗 KRC、网易云 YRC），支持动态显隐的红心收藏按钮与多目标收藏浮窗、媒体卡片播放队列面板与独立播放队列浮窗；右键菜单与托盘菜单同步支持收藏目标子菜单与播放队列入口

### 优化与修复

- 修复部分图标显示异常的问题

### 下载与使用

下载软件安装包 `WindowsTaskbarLyrics-3.5.2-Setup.exe` 安装使用，安装向导提供简体中文界面。

如果安装前检测到 WindowsTaskbarLyrics 正在运行，请先通过系统托盘图标退出软件，再点击安装程序中的「重试」继续安装。发布包包含前置依赖时，安装程序会自动安装 Microsoft Visual C++ 运行库。

也可以在软件的「关于」窗口中选择 GitHub 或 Gitee 更新源，检查并安装新版本。

### 注意事项

首次运行如被 SmartScreen 拦截，点击「更多信息」→「仍要运行」即可

### 自行构建

Visual Studio 2022 + vcpkg + CMake + Ninja，详见 [README](https://github.com/H0308/taskbar-lyrics-displayer?tab=readme-ov-file)。
