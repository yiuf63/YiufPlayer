# Windows 构建说明（MSYS2 UCRT64 / MinGW-w64）

Windows 版本使用 MSYS2 的 UCRT64 工具链和 MSYS2 运行时库构建。已验证可扫描媒体库、生成 FFmpeg 缩略图、通过 libmpv 播放本地视频/音频，并可使用键盘、鼠标与手柄操作界面。

## 依赖（MSYS2 UCRT64）

在 MSYS2 中安装（`pacman -S --needed`）：

- `mingw-w64-ucrt-x86_64-gcc`、`binutils`、`cmake`、`ninja`、`pkgconf`
- `mingw-w64-ucrt-x86_64-mpv`（libmpv + 头文件）、`mingw-w64-ucrt-x86_64-ffmpeg`
- `mingw-w64-ucrt-x86_64-curl`
- `mingw-w64-ucrt-x86_64-glfw`（当前 Borealis 使用内置 GLFW 源码；保留该包便于未来切换 `USE_SYSTEM_GLFW`）

## 配置与编译

在 MSYS2 UCRT64 环境中（或等价地把 `/ucrt64/bin` 放在 `PATH` 前、设置 `PKG_CONFIG_PATH=/ucrt64/lib/pkgconfig:/ucrt64/share/pkgconfig`、`MSYSTEM=UCRT64`）：

```sh
# 方式一：脚本（推荐，等价于下面的手写命令）
./scripts/build-windows.sh

# 方式二：手写
cmake -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DPLATFORM_DESKTOP=ON \
  -DOPENSSL_ROOT_DIR=C:/msys64/ucrt64 \
  -DCMAKE_PREFIX_PATH=C:/msys64/ucrt64
cmake --build build-win
```

说明：MSYS2 UCRT64 的 `find_package(CURL)` 依赖 OpenSSL 4；若系统同时安装了 MINGW64 的旧版 OpenSSL，需要显式传 `OPENSSL_ROOT_DIR` 指向 UCRT64 前缀。

默认生成 Windows GUI 子系统程序（不弹命令行窗口）。调试时可用 `-DMUVIK_WIN_CONSOLE=ON` 重新配置，生成控制台子系统版本以查看 stdout 日志。

## 运行

- 构建后 `build-win/` 下会生成 `yiufplayer.exe`、`muvik.exe`，并复制 `resources/` 到 exe 同级目录。
- `libmpv-2.dll` 等 UCRT64 运行时 DLL 在 MSYS2 环境内可从 `/ucrt64/bin` 加载；分发到未安装 MSYS2 的机器时，需要把所有非系统 DLL 与 exe 放在同一目录（见发版包）。
- 默认全屏启动；窗口模式可用 `MUVIK_WINDOW=1280x720` 环境变量指定尺寸。
- 配置/日志目录：`%APPDATA%\yiufplayer`；日志文件 `%APPDATA%\yiufplayer\yiufplayer.log`。

## Windows 适配要点

- CMake：新增 WIN32 平台分支（OpenGL 用 `OpenGL::GL` / `opengl32`，不链接 `dl`），POST_BUILD 用复制资源目录替代 POSIX 符号链接，Windows 默认 GUI 子系统。
- 路径：`AppPaths` 使用 `%APPDATA%\yiufplayer` 与 `%USERPROFILE%`；`ResourceLocator::executableDir` 使用 `GetModuleFileNameW`；文件页列出本地磁盘盘符。
- 动态库：原生插件与存储提供者改用 `LoadLibraryA`/`GetProcAddress`/`FreeLibrary`，插件扩展名接受 `.dll`。
- POSIX 兼容：`atomic_file` 用 `_open/_write/_commit/_close` + `MoveFileExA`；`crash_log` 用 `localtime_s` 和 `signal()`；`plugin_installer` 用 `CreateProcessW` 管道 + `SearchPathW` 查找可执行文件（不经过 cmd.exe / shell，不使用 `.cmd/.bat`）；`video_probe.hpp` 补 `<cstdint>`。
- WebPortal（局域网手机扫码配置/控制面板）：已接入 WinSock2（`winsock2.h` / `WSAStartup` / `select` / `WSAGetLastError`），CMake 在 WIN32 分支自动链接 `ws2_32`；临时上传文件改用 `CreateFileA(CREATE_NEW)`，不再依赖 `mkstemps`。安全模型与 POSIX 相同（每进程随机 128 位令牌、所有 `/api/*` 必须携带令牌），支持媒体库浏览/搜索、播放控制、状态、插件配置、遥控与 ZIP 上传。**本轮未在 Windows 上重新编译/运行二进制**；同一套代码已在 macOS 与 Linux 容器上通过 `verify_ui --only portal` 实测全部 API。
- 原生插件（含存储提供者）默认禁用，需设置 `MUVIK_ENABLE_NATIVE_PLUGINS=1` 后通过 DLL 加载。
- ZIP 插件安装：Windows 上使用 `CreateProcessW` 直接调用解压工具（`unzip` / `busybox` / `bsdtar` / `7z`，仅接受 `.exe`/`.com`），不经 shell；候选工具不包含 Windows 自带 `tar.exe`，且未做 Windows 实机 ZIP 安装端到端验证。
