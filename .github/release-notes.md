## Windows任务栏歌词 v3.1.0
把 QQ 音乐、网易云、汽水音乐、Spotify和椒盐音乐的歌词嵌入 Windows 10/11 任务栏——滚动歌词、每日一言、快速打开、滴答清单今日任务、逐字高亮、播放控制、音频频谱，支持 Windows 11 任务栏上、下、左、右四边布局。程序本体为 C++ 原生实现，无 Electron、WebView 和 .NET/WPF 运行时，秉持工具软件应尽可能少占内存的原则。

### 新增功能

- 新增酷狗音乐进度插件
- 新增酷狗歌词优化器，减少部分歌词因文件时间内容异常导致逐字跳变的情况
- 新增自定义封面启动软件 @hgdjnn
- 新增辅助歌词颜色和透明歌词条第二行歌词样式调整
- 新增进度环专辑效果，支持在专辑外框显示当前歌曲进度
- 新增任务栏内容动态凝光背景
- 新增 Segment Heap 支持；更新绘制器释放逻辑以减少内存碎片

### 功能优化与修复

- 优化设置等部分窗口进度条拖动效果，提升流畅度
- 调整音量等控件自绘背景，补充回退机制
- 修复酷狗音乐点击封面无法打开的问题 @Lokkve0126

### 下载与使用

下载软件安装包 `WindowsTaskbarLyrics-3.1.0-Setup.exe` 安装使用，安装向导提供简体中文界面。

如果安装前检测到 WindowsTaskbarLyrics 正在运行，请先通过系统托盘图标退出软件，再点击安装程序中的「重试」继续安装。发布包包含前置依赖时，安装程序会自动安装 Microsoft Visual C++ 运行库。

也可以在软件的「关于」窗口中选择 GitHub 或 Gitee 更新源，检查并安装新版本。

> 网易云音乐需要额外下载 BetterNCM 和 InfLink-rs 插件，具体下载方式可以参考 [README](https://github.com/H0308/taskbar-lyrics-displayer?tab=readme-ov-file)。

> 酷狗音乐需要安装随软件附带的酷狗音乐进度插件，歌词才能随播放进度滚动。可以在安装程序的附加任务中勾选「安装酷狗音乐进度插件」，也可以安装后在「设置 → 识别播放器 → 插件」中安装，具体操作可以参考 [README 中的酷狗音乐适配](https://github.com/H0308/taskbar-lyrics-displayer?tab=readme-ov-file#酷狗音乐适配)。

### 注意事项

首次运行如被 SmartScreen 拦截，点击「更多信息」→「仍要运行」即可

### 自行构建

Visual Studio 2022 + vcpkg + CMake + Ninja，详见 [README](https://github.com/H0308/taskbar-lyrics-displayer?tab=readme-ov-file)。
