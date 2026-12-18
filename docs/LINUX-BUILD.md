# Linux / SteamOS 构建

目标是在 **Steam Deck（SteamOS，x86_64 + Arch）** 上运行。
开发机是 macOS，因此用容器产出 Linux 二进制。

## 方式一：容器构建（推荐）

```bash
# 1. 构建镜像（只需一次，约 10 分钟，取决于网速）
docker build --platform linux/amd64 -f Dockerfile.linux -t muvik-linux .

# 2. 编译（源码挂载进去，产物落在 build-linux/）
docker run --rm -v "$PWD:/src" -w /src muvik-linux
```

产物：`build-linux/yiufplayer`（另有一个 `muvik` 软链指向它，为兼容旧文档保留）

## 方式二：在 Linux 主机上直接构建

先装依赖（Debian/Ubuntu）：

```bash
sudo apt-get install -y \
  build-essential cmake ninja-build pkg-config \
  libmpv-dev libavutil-dev libavformat-dev libavcodec-dev \
  libcurl4-openssl-dev libgl1-mesa-dev libglu1-mesa-dev \
  libglfw3-dev libfmt-dev libtinyxml2-dev libdbus-1-dev \
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev
```

然后：

```bash
./scripts/build-linux.sh
```

## SteamOS 上的运行时依赖

SteamOS 是只读根文件系统，需要先解锁再装包：

```bash
sudo steamos-readonly disable
sudo pacman -Sy --needed mpv ffmpeg glfw mesa libcurl fmt tinyxml2
sudo steamos-readonly enable
```

> ⚠️ SteamOS 的系统更新会重置 pacman 安装的包，升级后需要重装。

## 打发布包（给 Steam Deck 用）

```bash
./scripts/package-steamos.sh
# 产物：dist/yiufplayer-steamos-x86_64-<日期>.tar.gz
```

包里带 `yiufplayer` + `resources/` + `run.sh` + `add_to_steam.py` + 说明。
拷到 Deck 解压后 `./run.sh` 即可。

### 视频缩略图：**默认开启**（第 175 轮更正）

> 本节此前写的是「默认关闭缩略图，因为容器链接的 FFmpeg soname 与
> SteamOS 不同，会启动失败」。**那已经过时了** ——
> `package-steamos.sh` 现在的默认是 `MODE=full`（带缩略图），
> 也不再依赖系统 FFmpeg：整套 libav* 都随包自带。

当前状态（`package-steamos.sh` 第 28 行）：

    MODE="${MODE:-full}"     # 默认 full = 有视频缩略图

| 模式 | 缩略图 | 构建目录 | 说明 |
| :--- | :--- | :--- | :--- |
| `full`（**默认**） | 有 | `build-linux/` | 随包自带 12 个 libav* 库，不依赖 SteamOS 的 FFmpeg |
| `thin` | 无 | `build-steamos/` | 仅作兜底（例如库收集失败时） |

实测 `dist/yiufplayer-steamos-*/lib/` 里有 12 个 `libav*` 库，
所以「soname 不匹配」这个顾虑已经不成立 —— 包内的库优先于系统库
（`run.sh` 里 `LD_LIBRARY_PATH` 指向包内）。

需要不带缩略图的版本时：

```bash
MODE=thin ./scripts/package-steamos.sh
```

> 判断标准仍然成立：`objdump -p yiufplayer | grep NEEDED` 里**直接列出**的
> `libav*` 才致命。`ldd` 展开后看到的那些是由 `libmpv.so` 自己带进来的
> 传递依赖，不受影响 —— 这两个概念别混。

## 为什么不用交叉编译

macOS → Linux 交叉编译需要目标平台的 `libmpv`、`libGL`、X11 等预编译库。
这些在容器里天然就有，所以用容器比搭交叉工具链省事得多。

## 已知注意事项

### 1. GLFW 必须用子模块里的定制分支

borealis 用的是 `xfangfang/glfw` 定制分支，多了
`GLFW_SOFT_FULLSCREEN` / `GLFW_TOUCH` / `GLFW_IME` / `glfwSetTouchCallback`
等扩展。系统 `libglfw3-dev` 没有这些符号，用它会编译失败：

```
error: 'GLFW_SOFT_FULLSCREEN' was not declared in this scope
```

因此构建脚本**强制** `-DUSE_SYSTEM_GLFW=OFF`，并会先校验子模块里
确实含 `GLFW_SOFT_FULLSCREEN`，否则直接退出并提示 clone 方法。

（本文档早期版本写的是 `-DUSE_SYSTEM_GLFW=ON`「用系统库」，
那是错的，已改正。）

### 2. 音频后端

Linux 上 mpv 的后端设置为：

```
pulse,pipewire,alsa
```

按顺序回退。掌机上 pipwire 比 pulse 更常见，放在前面也可以；
写死单一后端会在部分环境直接没有声音（Android 上踩过这个坑）。

### 3. 窗口尺寸

Steam Deck 是 **1280×800（16:10）**。项目不假设屏幕尺寸，
布局按逻辑 1280×906 等比缩放，实测 640×360 / 1024×600 / 1280×720 /
1280×800 / 1920×1080 五种分辨率布局形状一致。

调试时可用环境变量指定：

```bash
MUVIK_WINDOW=1280x800 ./build-linux/yiufplayer
```

### 4. 验证方法

没有 Steam Deck 实机时，可以做的检查（**都不等于「能跑」**）：

```bash
# 1) 有没有未定义符号（链接是否完整）
docker run --rm -v "$PWD:/src" -w /src muvik-linux \
  bash -c 'ldd -r build-linux/yiufplayer 2>&1 | grep -c "undefined symbol"'
# 期望 0

# 2) 直接依赖哪些库（跨发行版兼容性看这个）
docker run --rm -v "$PWD:/src" -w /src muvik-linux \
  bash -c 'objdump -p build-linux/yiufplayer | grep NEEDED'

# 3) 需要的最高 glibc 版本（SteamOS 3.x 是 2.38+，一般够）
docker run --rm -v "$PWD:/src" -w /src muvik-linux \
  bash -c 'objdump -T build-linux/yiufplayer | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1'
```

**容器里跑不起来界面**：macOS arm64 跑 amd64 容器走 QEMU，Xvfb 的 GLX
不完整，会崩在 `glfw: failed to initialize`（退出码 134）。
这是环境限制，不是代码问题 —— 但也意味着**渲染、手柄、触屏、硬解、
休眠唤醒在 Linux 上一个都没验证过**。真正的验证只能上实机。

### 5. 部署到 Deck 的两种方式

| 方式 | 脚本 | 适用 |
| :--- | :--- | :--- |
| 推源码，在 Deck 上编译 | `scripts/deploy-deck.sh` | 你在开发、想快速迭代 |
| 推编译好的发布包 | `scripts/package-steamos.sh` + scp | 给别人用 / 不想在 Deck 上装编译工具链 |

`deploy-deck.sh` 的设计理由：Deck 本身就是 x86_64 Linux，在它上面编译能
100% 对齐 Arch + AMD Mesa + 真实硬解，这是容器做不到的。
它**只同步源码**（rsync 增量 < 1 秒），在设备上增量编译（配 ccache 约 10-30 秒）：

```bash
DECK_HOST=deck@steamdeck.local ./scripts/deploy-deck.sh --run
```

前置（Deck 上执行一次）：

```bash
sudo steamos-readonly disable
sudo pacman -S --needed base-devel cmake ninja pkgconf git rsync \
     mpv ffmpeg mesa libcurl fmt tinyxml2 dbus
sudo steamos-readonly enable
# 推荐 distrobox，系统更新不会重置：
distrobox create -n deckdev -i archlinux:latest && distrobox enter deckdev
```

## 容器构建（2026-12-19，视觉改版后）

用 `Dockerfile.linux`（linux/amd64，Colima 容器内 qemu 仿真）重新编译：

```
./scripts/build-linux.sh → build-linux/yiufplayer 8,103,144 字节 ELF x86-64
项目源码告警 0（外部 borealis/fmt 头文件仍由 SYSTEM include 隔离）
ldd -r 未定义符号 0
最高 glibc 符号 GLIBC_2.35，依赖 libavformat/libavcodec/libavutil/libswscale 59/59/57/6
```

Steam Deck 实机此时离线（`192.168.31.49` ARP incomplete，SSH 不可达），
本次未再部署到 Deck；下方 2026-12-19 实机记录是改版前一次构建的验证。

## Steam Deck 上验证（2026-12-19，实机）

环境：Steam Deck LCD（`steamdeck`，SteamOS holo，Linux 7.2.15-valve1，x86_64，
glibc 2.43，AMD Custom GPU 0932 / Mesa 26.1.2，1280×800），源码 commit
`5ef86a35620745f1c014b61f32a970ecf1113c01`。

### 怎么在没有 sudo 的 Deck 上构建

Deck 的 `sudo` 需要密码，且系统未装 cmake / pkgconf / devel 头文件
（`libmpv-dev`、X11 头等都不存在）；系统自带的 `mpv` 包也没有装。
但 Deck 已装 **podman 6.0.2** 且预缓存了 `ubuntu:latest`（80MB），
用户目录可写，因此走 rootless 容器构建，不碰 SteamOS 只读根：

```bash
# 1) 源码同步到 Deck（macOS 开发机执行）
rsync -az --delete --exclude 'build*/' --exclude '.git/' \
    --exclude 'android/app/build/' --exclude 'android/.gradle/' \
    --exclude '*.o' --exclude '*.ppm' ./ deck@steamdeck.local:~/yiufplayer/

# 2) 启动持久容器并挂载源码（Deck 上执行）
podman run -d --name deckbuild -v /home/deck/yiufplayer:/src -w /src \
    ubuntu:latest sleep infinity

# 3) 装依赖（Ubuntu 24.04 容器内；与 Dockerfile.linux 的包列表一致）
podman exec deckbuild bash -c \
    'apt-get update -qq && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
       build-essential cmake ninja-build pkg-config git ca-certificates python3 \
       libmpv-dev libavutil-dev libavformat-dev libavcodec-dev libswscale-dev \
       libcurl4-openssl-dev libgl1-mesa-dev libglu1-mesa-dev libglfw3-dev \
       libfmt-dev libtinyxml2-dev libdbus-1-dev \
       libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev'

# 4) 编译（THUMBNAILS 默认 ON）
podman exec deckbuild bash -c 'cd /src && ./scripts/build-linux.sh'
```

注意：`archlinux:latest` 镜像当前在 Deck 上拉取会失败
（`registry-1.docker.io` EOF），所以直接用本机已有的 `ubuntu:latest`。
`scripts/collect-mpv-libs.sh` 依赖 `python3`，容器里要一并装上（上面已含）；
默认 `ubuntu:latest` 不带 python3，否则会收集到 0 个库。

### 实测结果

- 编译通过：`build-linux/yiufplayer`，8,283,768 字节，ELF x86-64。
- 直接依赖：`libcurl.so.4`、`libmpv.so.2`、`libavformat.so.60`、
  `libavcodec.so.60`、`libavutil.so.58`、`libswscale.so.7`、
  `libdbus-1.so.3`、`libstdc++.so.6`、`libm/libgcc_s/libc`；最高 glibc 符号
  **GLIBC_2.38**（SteamOS glibc 2.43），`ldd -r` 未定义符号 0。
- 运行时闭包：容器内 `scripts/collect-mpv-libs.sh` 收集到 186 个库
  （约 220MB，含 175 个 SONAME 软链），随包放在 `lib/`，不依赖系统 mpv/ffmpeg。
- 实机启动（`DISPLAY=:0`，Xwayland，`MUVIK_WINDOW=1280x800`）：
  `./run.sh` 启动首帧 359ms；GL 用 AMD radeonsi，识别到
  `Steam Virtual Gamepad`；抓帧 1280×800 界面正常（英文欢迎页、顶部标签栏、底栏）。
- 实机视频：`./run.sh /tmp/deck_test.mp4`（640×360 AVC + AAC），
  播放页渲染彩条画面、OSD、进度条正常，`MUVIK_MUTE=1` 下退出码 0。
- 实机音频：`./run.sh /tmp/deck_cover.mp3` + `MUVIK_OPEN_NOW_PLAYING=1`，
  日志确认读取 `title/artist/album` 并起播，全屏正在播放页打开。
  （容器/无音频设备的测试环境里 `playing` 前 2 秒曾为否，属设备初始化延迟。）

产物在 Deck 上（最后一次编译已清理项目自身 3 条 Linux 告警后重新打包）：

```
~/deck-player-build/yiufplayer/                       # 解包目录（245MB）
~/deck-player-build/yiufplayer/yiufplayer             # sha256 190ab6b36cf8df13f20c8a4a54e6fc060d2e7a93e246d82db2ef94a35ad882bb
~/deck-player-build/yiufplayer-steamos-x86_64-20261219.tar.gz  # 105MB
                                                       # sha256 763d49fa60878ba13b193fb34bed9ffba47c4c0f102979e485c41a9a24487984
```

### 编译告警与遗留

- 项目自身在 Linux 上原有 3 条告警（`plugin_installer.cpp` 两处未检查
  `system()` 返回值、`top_tab_bar.cpp` 的 `sound` 参数未用），已改用
  `fs::create_directories` 与 `(void)sound` 清理；第三方 borealis/fmt 的
  告警由 SYSTEM include 隔离，项目代码 0 告警。
- `docs/package-steamos.sh` 依赖 Docker 与 macOS 本机；Deck 上当前是手工
  组包（二进制 + lib 闭包 + resources + 许可证 + `run.sh`），尚未跑
  `MODE=full ./scripts/package-steamos.sh`。Flatpak manifest 也尚未在 Deck
  上构建（需要 `flatpak-builder`，Deck 未安装且无 sudo 安装条件）。
- 产物已链接 FFmpeg（`libavformat/libavcodec/libavutil/libswscale`），
  但尚未单独验证 Deck 上的视频缩略图抽帧与网格卡片显示。
- Steam 快捷方式 / 手柄配置 / 触屏 / 硬解（VAAPI）与休眠唤醒未做专项验证；
  要正式发布仍需跑一次完整 `package-steamos.sh` 与 Flatpak 构建。
