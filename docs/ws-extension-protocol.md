# 开放本机 WebSocket 扩展协议接入指南

本文档说明第三方音乐播放器或社区桥接插件如何通过开放本机 WebSocket 扩展协议接入 **Windows 任务栏歌词**，以获得更精确的时间轴同步（含倍速播放）、按平台歌曲 ID 直取原生逐字歌词、专辑主色、红心收藏与播放队列面板能力。首个内置实现为 **Pure Music**。

## 设计原则与适用范围

- **默认本机回环、支持自定义地址**：默认连接 `ws://127.0.0.1:<port>`（默认端口 `28765`），也支持通过设置指定自定义 IPv4、主机名或 IPv6（可带 `[...]` 包裹）地址；连接始终直连（不走系统代理）。
- **按需启停、零空转**：仅当 Windows SMTC 检测到支持该协议的播放器会话且用户在「设置 → 播放器 → 本机扩展协议（WebSocket）」中启用开关时，才会建立连接；会话消失超过约 3 秒后自动断开并回收工作线程。使用其他播放器时不会创建后台线程或发起连接。
- **能力驱动显隐**：红心收藏按钮与播放队列面板严格依据服务端 `state_snapshot.capabilities` 动态显隐，未声明对应能力的播放器不会出现多余控件。
- **优雅降级**：服务端未开启、断开或校验失败时，任务栏歌词自动退回标准 SMTC 展示与控制，不影响正常使用。

## 用户设置与鉴权

在「设置 → 播放器 → 本机扩展协议（WebSocket）」中提供四项通用配置：

- **启用本机扩展协议**（配置键 `wsExtensionEnabled`，默认 `true`）：总开关。关闭后不连接任何扩展服务，同时设置行副标题实时显示当前连接或鉴权失败状态。
- **服务地址**（配置键 `wsExtensionHost`，默认为空，表示 `127.0.0.1`）：支持 IPv4、主机名以及裸或方括号包裹的 IPv6 地址（不含协议前缀与端口号）；留空即回退到本机回环地址 `127.0.0.1`，修改后立即重连。
- **监听端口**（配置键 `wsExtensionPort`，默认 `28765`，范围 `1–65535`）：与播放器 WS 服务端口保持一致；修改后立即重连。
- **访问令牌（Token）**：可选。留空表示免鉴权连接；填写后保存在 **Windows 凭据管理器**（目标名 `WindowsTaskbarLyrics/WsExtensionToken`），绝不写入明文配置文件或运行日志。配置非空令牌后，客户端在握手请求头附加 `Authorization: Bearer <TOKEN>`。若服务端返回 HTTP `401 Unauthorized`，客户端将停止盲目高频重试，并在设置页提示鉴权失败，待修改令牌、地址、端口或重新开启开关后再试。

## 协议规范（v2）

所有消息均为 UTF-8 JSON 文本帧，字段使用 `camelCase`，单帧上限 `4 MiB`。

### 下行事件（播放器 → 任务栏歌词）

通过外层 `type` 字段区分消息类型：

| `type` | 触发时机 | 关键字段 |
| --- | --- | --- |
| `state_snapshot` | 连接建立后立即下发 | `protocolVersion`（v2 为 `2`）、`capabilities`（可选数组，支持 `"lyrics"`、`"like"`、`"platform_like"`、`"queue"`）、`track`、`isPlaying`、`positionMs`、`durationMs`、`playbackRate`、`isLiked`、`platformLiked`、`likeTargets`、`playMode`、`lyrics`、`queue`、`currentIndex`、`dominantColor`、`palette`、`timestampMs` |
| `track_changed` | 切歌、歌词补推就绪或主色更新 | `track`、`lyrics`、`currentIndex`、`durationMs`、`isLiked`、`platformLiked`、`likeTargets`、`dominantColor`、`palette`、`timestampMs` |
| `playback_changed` | 播放、暂停、拖拽进度或倍速变化 | `isPlaying`、`positionMs`、`durationMs`、`playbackRate`、`timestampMs` |
| `like_changed` | 本应用收藏态变更 | `trackId`、`isLiked`、`timestampMs` |
| `platform_like_changed` | 来源平台账号收藏态变更、缓存刷新或账号退出 | `platform`、`trackId`、`isLiked`、`timestampMs` |
| `like_error` | 请求修改平台收藏失败 | `target`、`platform?`、`trackId`、`errorKind`、`message`、`timestampMs` |
| `queue_changed` | 播放队列或播放模式变更 | `queue`、`currentIndex`、`playMode`、`timestampMs` |
| `pong` | 响应心跳 | `timestampMs` |

#### 对象字段约定

- **`track`**（可为 `null`）：
  - `id`（string）：播放器内稳定曲目 ID，例如 `"qq:001234567890"`。客户端据此生成独立曲目键（如 `puremusic:<id>`），用于绑定手动歌词覆盖、在线缓存与 AI 缓存。
  - `source`（string）：来源平台标识（忽略大小写），常见值为 `"qq"`、`"kugou"`、`"netease"`。
  - `rawId`（string，可选）：原始平台歌曲 ID（QQ 为 `songmid`，酷狗为 `hash`，网易云为数字歌曲 ID）；兼容回退读取 `mediaMid`。
  - `songId`（number，可选）：QQ 音乐数字歌曲 ID，存在时优先用于直取 QQ QRC 原生逐字歌词。
  - `title`、`artist`、`album`（string）、`durationMs`（number）、`isLiked`（boolean）、`palette`（可选 `string[]`，如 `"#c73a58"`）。
- **`lyrics`**：`[{ startMs, endMs, text, translation?, words?: [{ startMs, endMs, text }] }]`。
  - 若存在逐字 `words`，客户端直接转换并应用（零额外网络请求）；若仅含整行歌词或为空，客户端先用整行歌词即时预览，同时按 `(source, rawId, songId)` 直取原生逐字歌词（QQ QRC / 酷狗 KRC / 网易云 YRC）并在同代次内原地平滑升级；直取失败时保留整行歌词兜底。
  - 用户手动搜索应用的歌词与自定义本地目录歌词始终优先于扩展协议下发内容。
- **`queue`**：精简队列项数组 `[{ id, title, artist, album, durationMs, isLiked, platformLiked, source }]`，避免大队列产生冗余 JSON。点击任务栏或媒体卡片上的队列按钮时在按钮附近弹出播放队列浮窗；从右键或托盘菜单打开时在当前指针位置附近弹出并保留移入宽限时长。
- **双轨收藏与 `likeTargets`**：`isLiked` 与 `like_changed` 仅表示「本应用 · 我喜欢」，`platformLiked` 与 `platform_like_changed` 表示来源平台账号收藏态。任务栏歌词客户端按 `isLiked || platformLiked` 点亮实心红心；`likeTargets` 描述可选目标（`target`、`label`、`platform?`、`available`、`isLiked`、`reason?`），单目标时直接切换，多目标时点击红心按钮会弹出与队列/音量同源的独立轻量收藏浮窗（右键与托盘菜单提供子菜单选择），收到 `like_error` 时记录运行日志并弹出系统托盘通知。
- **`playMode`**：`{ "repeat": "off" | "list" | "one", "shuffle": boolean }`。
- **时间轴插值**：收到时间线锚点时记录本机单调时钟。暂停态固定在 `positionMs`；播放态按 `min(durationMs, positionMs + (nowMs - timestampMs) * playbackRate)` 本地推进（传输延迟补偿仅在 `0 < elapsedUtc < 5000 ms` 窗口内生效，防止系统授时跳变）。

### 上行控制指令（任务栏歌词 → 播放器）

| 指令 | 说明 |
| --- | --- |
| `{"cmd":"play"}` / `{"cmd":"pause"}` / `{"cmd":"toggle"}` | 播放 / 暂停 / 切换播放态 |
| `{"cmd":"next"}` / `{"cmd":"prev"}` | 下一首 / 上一首 |
| `{"cmd":"seek","positionMs":68500}` | 跳转至指定毫秒位置 |
| `{"cmd":"set_mode","repeat":"off"|"list"|"one","shuffle":false}` | 设置播放模式 |
| `{"cmd":"toggle_like","target":"app"}` | 切换指定（或当前）曲目收藏；省略 `target` 默认操作 `"app"`，可选 `"platform"` 或具体平台 ID（依赖 `"like"` / `"platform_like"` 能力） |
| `{"cmd":"set_like","target":"qq","isLiked":true}` | 显式设置目标收藏夹状态；省略 `target` 默认操作 `"app"` |
| `{"cmd":"play_at_index","index":3}` | 切换至队列指定下标曲目（依赖 `"queue"` 能力） |
| `{"cmd":"ping"}` | 心跳保活 |

## 新增内置支持播放器

当前内置识别为支持本机扩展协议的播放器为 **[Pure Music](https://github.com/H0308/pure-music)**（`SmtcPlayerType::PureMusic`，会话标识 `com.local.puremusic` / `com.local.puremusic.dev`，进程名 `pure-music.exe`）。若未来需接入更多实现同一协议的播放器，仅需完成两处注册：

1. 在 `src/media/smtc_monitor.h`（保持 `Generic` 位于枚举末项）与 `src/media/player_source.{h,cpp}` 中注册播放器类型、会话 ID 与进程名，并纳入 `player_source::supportsWsExtension`。
2. 在 `src/media/smtc_host.cpp` 与 `src/media/smtc_monitor.cpp` 注册通用采样适配器，并在 `src/media/track_identity.cpp`、`src/lyric/custom_local_lyric_index.cpp` 与 `src/app/application_dialogs.cpp` 同步对应分支。
