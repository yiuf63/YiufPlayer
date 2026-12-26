# Yiuf Player 🎬🎮

> 界面截图见 [`docs/store-assets/screenshots/`](docs/store-assets/screenshots/)（由 `scripts/gen_store_screenshots.py` 从真实帧缓冲抓帧生成，可用 `MUVIK_FRAMEGRAB` 自行复现）。

**专为 Steam Deck、掌机与大屏设计的沉浸式手柄优先媒体播放器。**

[![License: GPL v3](https://img.shields.io/badge/License-GPLv3-blue.svg)](LICENSE)
[![Platform: SteamOS | Linux | macOS | Android | Windows](https://img.shields.io/badge/Platform-SteamOS%20%7C%20Linux%20%7C%20macOS%20%7C%20Android%20%7C%20Windows-green.svg)](docs/WINDOWS.md)
[![C++17](https://img.shields.io/badge/Language-C%2B%2B17-orange.svg)](CMakeLists.txt)
[![Binary Size](https://img.shields.io/badge/Binary-7.6MB-brightgreen.svg)](build-linux/yiufplayer)

[English](README.md) | [简体中文](README_zh.md)

---

## 🌟 为什么选择 Yiuf Player？

在 **Steam Deck**、**ROG Ally**、**Legion Go** 等掌上游戏机，或是客厅 HTPC 与 Android 平板/TV 上，使用手柄看电影、追番或听歌一直缺乏顺手优雅的体验：

* **传统桌面播放器（VLC / MPC / IINA）**：完全为键鼠操作设计。用手柄摇杆或触控板去对准几像素宽的进度条与下拉菜单，体验极为别扭繁琐。
* **重量级家庭影院套件（Kodi）**：最初作为完整操作系统设计，包含数百兆历史包袱，冷启动耗时数秒，在掌机只想随手看一集离线番剧时显得沉重缓慢。其触控与软键盘体验也与现代掌机系统严重割裂。
* **流媒体客户端（Plex / Emby）**：在飞机、高铁等无网络离线环境下，直接播放 SD 卡中的本地资源门槛高，且常绑定账号登录。

**Yiuf Player** 将主机级 60FPS 流畅渲染引擎 [Borealis](https://github.com/dragonflylee/borealis) 与业界顶尖的解码内核 [libmpv](https://mpv.io) 深度融合，专为掌机场景量身定做：

* **秒级瞬启**：纯原生 C++17 二进制文件（约 7.6 MB），首帧在一秒内出现（Apple Silicon 上端到端实测 350–420 ms，含建窗口与 GL 初始化）。
* **原生手柄与掌机优先**：为十字键、双摇杆、肩键、扳机键与完整触控手势全面优化，告别模拟鼠标。
* **深度契合 SteamOS**：自动识别 MicroSD 存储卡、内置手柄软键盘，附带无缝整合的 Steam 封面网格图。
* **开源纯净**：基于 GNU GPL-3.0 协议完全开源，无任何遥测或强制登录。
* **v4「放映室」界面**：内容优先首页（继续观看 → 我的媒体库 → 最近添加）、左分类右内容的设置双栏、右侧选集/更多抽屉、自适应对话框与空态主动作。
* **QuickJS 沙箱扩展**：支持用普通 JavaScript 编写网络视频源与刮削器插件，无需编译 C++ 即可扩展功能。

---

## ✨ 核心特性

### 🎮 手柄与掌机操控系统
* **全手柄按键导航**：十字键、双摇杆、ABXY 动作键、肩键及线性扳机键（LT / RT）全链路自动焦点寻路。
* **自适应按键图元**：根据连接的手柄类型自动切换 **Xbox / Steam Deck**、**PlayStation** 与 **Nintendo Switch** 提示图标。
* **内置手柄软键盘**：在任意输入框按 A 键呼出屏幕键盘（borealis `EditTextDialog`）—— 三层浮层：页面在主题遮罩下保留上下文，高处是紧凑的悬浮编辑条，底部是带安全边距与 12 列键位的悬浮键盘外壳，提示栏合并在外壳内，互不重叠；B 取消、X 退格、Y 空格、LB/RB 移光标、START 提交，三种布局（字母 / 大写 / 符号）。**全平台一致可用，不依赖 Steam 的 `steam://open/keyboard`**。

  > 旧版 README 曾声称通过 `steam://open/keyboard?Mode=0` 呼出 SteamOS 原生键盘。那条路径在 borealis 的 `GLFWImeManager` 里，而我们**刻意不走 IME**（桌面 IME 在游戏模式下会阻塞在 `std::getline(std::cin)`）。此处已更正。

### ⌨️ 桌面键盘与鼠标
* **完整键鼠操作**：鼠标悬停即聚焦、左键激活、右键返回、中键等同手柄 X（影片信息 / 音轨），滚轮滚动媒体库 / 文件 / 历史 / 设置 / 选集列表。
* **播放器鼠标**：移动唤出 OSD，停止移动约 2.5 秒自动隐藏指针；单击画面显示 / 隐藏控制栏，双击播放 / 暂停；点击 OSD 按钮与拖动进度条都可用；播放时指针自动隐藏、菜单中保持可见。
* **桌面键盘快捷键**：Tab / Shift+Tab 或 Q / E 切标签，方向键或 WASD 导航，Enter / 空格确定，Esc / Backspace 返回，F11 / Alt+Enter / Cmd+F 全屏，Ctrl+Q / Cmd+Q 退出；播放器支持空格、←/→、Q/E、↑/↓、F、M、S、A、[/]、C、Z、L、-/=。
* **物理键盘直接输入**：搜索 / 路径 / 账号等文本对话框可以直接打字（含中文），Enter 提交、Esc 取消、Backspace 退格、←/→ 移动光标、Home/End 跳转、Ctrl/Cmd+V 粘贴；屏幕软键盘按键也可用鼠标点击。
* **提示图元跟随最近输入设备**：手柄显示手柄图标，键盘显示 Enter/Esc 等，鼠标显示左键/右键/中键，退出文本输入后自动恢复。

| 键盘按键 | 通用 / 列表 | 播放视频 |
| :--- | :--- | :--- |
| **Tab / Shift+Tab、E / Q** | 下一个 / 上一个标签页 | — |
| **方向键、W / A / S / D** | 移动焦点 | ↑ 选集抽屉；↓ 控制栏；←/→ 快退 / 快进 10 秒 |
| **Enter / 空格** | 确定 / 进入 | 空格播放 / 暂停；Enter 确认 OSD |
| **Esc / Backspace** | 返回 / 关闭对话框 | 退出播放 / 关闭控制栏 |
| **X / Y** | 影片信息 / 重新扫描 | A 音轨 / S 字幕（X/Y 在播放页见左） |
| **F11 / Alt+Enter / Cmd+F** | 全屏 / 窗口切换 | 同左（另可按 F） |
| **Ctrl+Q / Cmd+Q** | 退出 | 同左 |
| **Q / E** | 切标签 | 快退 / 快进 15 秒 |
| **M / S / A** | — | 静音 / 字幕 / 音轨 |
| **[ / ] / C** | — | 倍速降 / 升一档 / 循环倍速（`1.0x → 1.25x → 1.5x → 2.0x → 0.75x`） |
| **Z / L / - / =** | — | 画面比例 / 触控锁 / 音量 −5% / +5% |

| 鼠标操作 | 作用 |
| :--- | :--- |
| **移动** | 悬停聚焦并高亮；播放器内唤出 OSD，空闲约 2.5 秒隐藏指针 |
| **左键** | 激活卡片 / 按钮 / 顶部标签 / 软键盘按键；播放器内单击切换 OSD，双击播放 / 暂停 |
| **右键** | 返回上一级 / 关闭对话框 |
| **中键** | 等同手柄 X（列表影片信息 / 播放器音轨） |
| **滚轮** | 滚动媒体库 / 文件 / 历史 / 设置 / 选集列表 |
| **拖动** | 播放器进度条 seek；左 / 右半屏垂直拖动调亮度 / 音量 |

### 👆 触控与手势交互
* **双击屏幕**：播放 / 暂停切换。
* **单击屏幕**：显示 / 隐藏 OSD 控制栏与状态指示。
* **左半屏垂直滑动**：无级平滑调节屏幕硬件背光 / 亮度。
* **右半屏垂直滑动**：无级平滑调节音频音量（0% – 100%）。
* **水平横向滑动**：毫秒级精准时间轴搜寻，带实时预览气泡。
* **长按屏幕**：临时 2.0x 倍速快进（跳过片头利器），松手立即恢复原速。
* **触控锁定**：按 START 或在 OSD「更多」抽屉里开启（防躺姿压屏误触）；锁定后**双击 A 键**解锁。

### 📦 全能全格式解码（基于 libmpv）
* **视频格式**：MP4, MKV, WebM, MOV, M4V, TS, M2TS, AVI, FLV, WMV, VOB, RMVB, 3GP, OGV, ISO 等，支持全平台硬件解码加速（VAAPI / VideoToolbox / MediaCodec）。
* **音频格式**：FLAC, WAV, APE, ALAC, AIFF, DSD (DSF/DFF), MP3, M4A, AAC, OGG, OPUS, WMA 等无损与高解析度音频。
* **外挂与内嵌字幕**：SRT, ASS, SSA, WebVTT, PGS 图形字幕, SUB/IDX, SMI, LRC 等，支持像素级 libass 样式特效与毫秒级字幕时间轴平移校准。

### 🎧 独立后台音频播放引擎
* 音乐与播客由全局独立的 `AudioPlayer` 引擎调度，离开播放页面或在媒体库浏览时音乐持续播放不中断。
* 纯音频播放模式采用 `vid=no`，0% GPU / GL 额外功耗，自动抑制 macOS App Nap 并支持设备熄屏待机播放。
* 主界面常驻全局「正在播放」轻量迷你控制条。

### 🌐 原生内置 NAS 与 WebDAV 网络串流（开箱即用）
* **原生网络存储连接**：无需编写或编译任何插件，界面一键直连群晖 Synology、威联通 QNAP、Nextcloud 或 AList 服务器。
* **AList 聚合网盘无缝支持**：通过 AList 的 WebDAV 接口（默认端口 `:5244/dav`），直接秒播挂载在 115、夸克、阿里云盘、百度网盘与 OneDrive 上的海量影视资源。
* **硬件加速流式播放**：基于 `libmpv` 强大的网络串流引擎，支持毫秒级时间轴跳跃拖拽、外挂与内嵌字幕加载以及断点记忆。

### 🧩 QuickJS 沙箱插件扩展（刮削器与视频源）
* 运行于隔离安全的 16MB QuickJS JavaScript 独立沙箱。
* **刮削插件**：联网搜索并获取影视元数据、剧情简介、评分及海报封面（如 TMDB、Bangumi、豆瓣）。
* **视频源插件**：扩展挂载远程 WebDAV、局域网 NAS 或流媒体服务器。
* 完备的宿主通信 API：`host.http`（自定义 HTTP 头与超时的网络请求）、`host.getConfig`、`host.storage`（插件独立 KV 存储）、`host.crypto`（MD5/SHA256/Base64）。详见开发文档 [`docs/PLUGIN-DEV.md`](docs/PLUGIN-DEV.md)。

---

## 🕹️ 手柄默认键位表（Xbox / Steam Deck 标准）

| 按键 | 视频播放界面 | 媒体库 / 文件浏览界面 |
| :--- | :--- | :--- |
| **A** | 播放 / 暂停（确认 OSD 控件） | 进入目录 / 播放选中项 |
| **B** | 退出播放（立即返回；只关闭**你主动唤出**的控制栏） | 返回上一层目录 / 取消 |
| **十字键 左 / 右** | 快退 / 快进（-10s / +10s） | 网格光标移动 |
| **LT / RT（扳机键）**| 音量减 / 音量加（-5% / +5%） | — |
| **LB / RB（肩键）**  | 跳转（-15s / +15s） | — |
| **十字键 上** | 打开右侧选集抽屉（A 切换、B 关闭） | — |
| **十字键 下** | 唤出 / 聚焦 OSD 控制栏（更多设置内含 A-B/睡眠/字幕样式/音轨/画面/锁定） | 向下滚动浏览 |
| **左摇杆** | 在 OSD 控件间移动 | 网格光标移动 |
| **X** | 打开音轨选择菜单 | 触发影视元数据刮削 |
| **Y** | 打开字幕选择与样式菜单 | 重新扫描当前媒体库 |
| **SELECT（Back）** | — | 视图与排序菜单 |
| **R3（按下右摇杆）** | 循环切换播放倍速（`1.0x → 1.25x → 1.5x → 2.0x → 0.75x`） | — |
| **L3（按下左摇杆）** | 循环切换画面比例（原始比例 → 16:10 铺满 → 16:9 → 4:3 → 智能裁切） | — |
| **START** | 开关触控锁 | 跳到「设置」标签页 |

> 表格里的「—」表示该界面上**没有绑定**这个键。
> 早先这里写着「列表快速翻页」「切换上一个 / 下一个标签页」「光标跳到顶部搜索按钮」，
> 但媒体库与文件浏览界面从未注册过对应的处理函数，按下去什么都不会发生。
> 现在表格只列真实注册过的绑定（可用 `grep registerAction src/activity/` 核对）。

---

## 📥 安装与运行

> **当前状态：还没有预编译发布包。** 构建脚本可用、能产出可运行的包，
> 但**未在 Steam Deck 实机验证过**（见下方「验证状态」）。请按下面步骤自行构建。

### Steam Deck (SteamOS)

```bash
# 在你的电脑上（需要 Docker）：
./scripts/package-steamos.sh
# -> dist/yiufplayer-steamos-x86_64-<日期>.tar.gz

# 拷到 Deck 上运行：
scp dist/yiufplayer-steamos-*.tar.gz deck@steamdeck:~
ssh deck@steamdeck 'tar xzf yiufplayer-steamos-*.tar.gz'
```

解压后可以：

- 直接跑：`./run.sh /path/to/video.mp4`
- 或注册到 Steam：切到 **桌面模式**，`cd` 进解压目录执行 `python3 add_to_steam.py`，
  之后在 **游戏模式 → 非 Steam 游戏** 里就能找到。

**这个包故意不带视频缩略图**：链接 FFmpeg 会把 Debian 的 `libavcodec.so.59`
写进二进制，而 SteamOS 是 Arch、FFmpeg soname 不同，装上去会直接报
`error while loading shared libraries` 起不来。代价是影片卡片显示自动生成的
占位画面。若只在自己的 Ubuntu 桌面上分发，可用 `MODE=full ./scripts/package-steamos.sh`
保留缩略图。

### Linux 桌面与其它 Linux 掌机（Arch / Ubuntu / Fedora）
解压后运行 `./run.sh`（或 `./yiufplayer`）。确保装有 `libmpv` 与 `libcurl` ——
**默认构建不需要 FFmpeg**：
```bash
# Ubuntu / Debian
sudo apt install libmpv2 libcurl4

# Arch / Manjaro
sudo pacman -S mpv curl
```

### macOS (Apple Silicon arm64)
暂无预编译包，本地构建：
```bash
brew install mpv ffmpeg fmt tinyxml2
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
./build/yiufplayer
```

### Windows (x64，MSYS2 UCRT64)
使用 MSYS2 UCRT64 工具链（GCC / MinGW-w64、CMake、Ninja、pkgconf、libmpv、FFmpeg、libcurl）构建；可直接运行 `./scripts/build-windows.sh`。依赖包、配置/编译命令、运行时 DLL 布局与当前限制见 [`docs/WINDOWS.md`](docs/WINDOWS.md)。局域网手机配置/控制门户已支持 Windows（WinSock2 / `ws2_32`）。

### Android (arm64-v8a)
暂无预编译 APK，且 Android 版尚未在设备上验证。工具链要求见 `android/README.md`。

---

## 🛠️ 从源码构建

### 环境要求
* 支持 C++17 的现代编译器（GCC 9+、Clang 10+ 或 AppleClang）
* CMake 3.18+
* `libmpv` 开发库与头文件
* OpenGL 或 OpenGL ES 3.0+
* `libcurl`

### 本地编译步骤

```bash
# 克隆仓库
git clone https://github.com/yiuf63/YiufPlayer.git
cd YiufPlayer

# 配置与编译
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j$(nproc 2>/dev/null || sysctl -n hw.ncpu)

# 启动运行
./build/yiufplayer
```

### Linux 容器化交叉构建（Steam Deck 目标）
```bash
docker build --platform linux/amd64 -f Dockerfile.linux -t yiufplayer-linux .
docker run --rm -v "$PWD:/src" -w /src yiufplayer-linux bash scripts/build-linux.sh
```

---

## 🧪 自动化测试与质量保障

Yiuf Player 包含完善的质量验证套件，覆盖业务逻辑、内存安全与界面渲染：

```bash
# 运行全部独立单元测试（项数见最后一行输出）
./tests/run_tests.sh

# 运行端到端 UI 与无头 GL 帧缓冲冒烟测试
python3 tests/tools/verify_ui.py --only functional

# 运行文档与代码一致性核对
python3 tests/tools/check_docs.py
```

---

## 📄 开源许可证与致谢

Yiuf Player 采用 **[GNU General Public License v3.0](LICENSE)** 协议分发。

### 第三方组件声明
* **[Borealis](https://github.com/dragonflylee/borealis)**：专为游戏手柄设计的 Apache-2.0 UI 引擎。
* **[libmpv](https://mpv.io)**：LGPL-2.1+ / GPL-3.0 跨平台音视频播放核心。
* **[QuickJS](https://bellard.org/quickjs/)**: Fabrice Bellard 开发的 MIT 许可极简 JavaScript 引擎。
* **[FFmpeg](https://ffmpeg.org)**：LGPL-2.1+ / GPL-3.0 顶级多媒体框架。
* 完整第三方授权与声明清单见 [`THIRD-PARTY-NOTICES.md`](THIRD-PARTY-NOTICES.md)。

### 特别鸣谢
衷心感谢 **[wiliwili](https://github.com/xfangfang/wiliwili)**、**[Kodi](https://kodi.tv)** 与 **[mpv](https://mpv.io)** 项目，它们为掌机与手柄交互范式、现代化播放器架构提供了宝贵的灵感与参考。
