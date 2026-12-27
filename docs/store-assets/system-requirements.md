# 系统需求（Steam 商店页必填）

> **Valve 的 Review Process 要求每个支持的平台都提供最低系统需求**
> （推荐配置可选；商店页声明的平台必须与实际 depot/build 匹配）。
> 来源：[Steamworks Review Process](https://partner.steamgames.com/doc/store/review_process)、
> [Platforms](https://partner.steamgames.com/doc/store/application/platforms)。

当前 Steam 只上 **Linux / SteamOS** depot；下面的 Linux 最低/推荐值可直接填后台，
**不要把 Windows 段填进当前 Steam 商店字段**。每一项都标了来源。

**区分两种来源**：标「实测」的是从产物或运行日志直接取的；
标「建议」的是按经验给的合理下限（没有在每种硬件上跑过）。
Valve 只要求填得准确、不自相矛盾，不要求是精确的基准测试结果。

## 最低配置（Minimum）

| 字段 | 填写内容 | 依据 |
| :--- | :--- | :--- |
| 操作系统 | Linux（SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+） | glibc 下限 2.36，见下「glibc 要求」；实测 Debian 12（glibc 2.36）也能启动 |
| 处理器 | 双核 x86-64 | **建议值**。编译基线是 x86-64，未生成 AVX2 指令（`objdump -d lib/*.so | grep -c 'ymm'` 为 0）；实测空闲 CPU 4%、播放 720p 6%。注：部分库的二进制里能搜到 `avx2` 字样（运行时 CPU 特性检测的字符串），不代表需要该指令集 |
| 内存 | 2 GB | 实测 RSS 152 MB（Deck 空载）/ 197 MB（播放 720p） |
| 显卡 | 支持 OpenGL 3.2 的集成显卡 | 见「图形要求」。程序请求 3.2 core，nanovg 用 GLSL 150（= GL 3.2） |
| 存储空间 | 400 MB | 压缩包 103 MB + 解包后 238 MB（`du -sm` 实测，2026-12-16 打包） |
| 附加说明 | 不需要安装 mpv 或 FFmpeg | 依赖已随包分发（`lib/` 下 213 MB） |

### Windows x64（仅内部参考，**不要填进当前 Steam 商店字段**）

> **2026-12-27**：Steam 审核会测试商店页声明的每个平台，并要求商店页平台与
> Steamworks Supported Operating Systems/depot 一致。当前 Steam 只上 Linux/SteamOS
> depot；Windows 旧包（构建于 `a1ec122`，之后未重编）不在 depot 内，因此
> **商店后台的系统需求只填上面 Linux 最低配置**。以下 Windows 配置仅供未来若加
> Windows depot 时参考，不要复制到 Steam 页面。

Windows x64 版本使用 MSYS2 UCRT64 工具链构建；历史验证可扫描媒体库、FFmpeg 缩略图、
libmpv 播放以及键盘/鼠标/手柄界面操作（详见 [`../WINDOWS.md`](../WINDOWS.md)）。
若将来补充 Windows depot，最低配置填写：

| 字段 | 填写内容 | 依据 |
| :--- | :--- | :--- |
| 操作系统 | Windows 10 / 11（64 位） | UCRT64 目标；依赖 UCRT 系统组件 |
| 处理器 | x64 双核 | 与 Linux 版本相同的 x86-64 基线 |
| 内存 | 2 GB | 与 Linux 版本同一套引擎与缓存策略 |
| 显卡 | 支持 OpenGL 3.2 | 与 Linux 版本相同（Borealis GLFW 3.2 core） |
| 存储空间 | 400 MB | 含随包 DLL 与 resources |

Windows 版本已实现局域网手机配置/控制门户（WinSock2 / `ws2_32`，本轮未在
Windows 上重编二进制；同一套跨平台代码已在 macOS/Linux 实测）。原生插件默认禁用
（需 `MUVIK_ENABLE_NATIVE_PLUGINS=1`）；ZIP 插件安装未做 Windows 实机端到端验证。

## 推荐配置（Recommended）

| 字段 | 填写内容 | 依据 |
| :--- | :--- | :--- |
| 操作系统 | SteamOS 3.x / Ubuntu 24.04+ | |
| 处理器 | 四核 x86-64 | 4K 软解需要更多核 |
| 内存 | 4 GB | |
| 显卡 | 支持 OpenGL 4.6 + 硬件视频解码（VA-API） | Deck 实测 GL 4.6 / Mesa 26.1.2 |
| 存储空间 | 400 MB | 同上（按推荐配置留 400 MB 余量） |

## 图形要求（实测推导）

`external/borealis/library/lib/platforms/glfw/glfw_video.cpp` 里的上下文提示：

```cpp
// external/borealis/library/lib/platforms/glfw/glfw_video.cpp:208
glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);   // 桌面 GL 路径
glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 2);
glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
```

nanovg 的 GL3 后端用的是 GLSL `#version 150 core`（`nanovg_gl.h:529`）——
GLSL 150 对应 **OpenGL 3.2**。所以下限是 3.2，不是 3.3。

（此前这里写 3.3、引用的代码也写成 `MINOR, 3`，与源码不符 —— 第 193 轮核对。）

Steam Deck 实机日志：

```
glfw: GL Vendor: AMD
glfw: GL Renderer: AMD Custom GPU 0932 (radeonsi, vangogh)
glfw: GL Version: 4.6 (Core Profile) Mesa 26.1.2
```

## glibc 要求（从产物二进制实测）

```bash
python3 - <<'PY'
import glob, re, subprocess
best = set()
for so in glob.glob('dist/*/lib/*.so*'):
    out = subprocess.run(['grep','-ao',r'GLIBC_2\.[0-9]+',so],
                         capture_output=True, text=True).stdout
    best |= set(re.findall(r'GLIBC_(2\.\d+)', out))
print(sorted(best, key=lambda s: [int(p) for p in s.split('.')])[-1])
PY
# → 2.36
```

**发布包要求 glibc 2.36。**

先厘清两条构建路径，它们的要求确实不同：

| 构建路径 | 基础环境 | 主程序最高符号 | 是否发布 |
| :--- | :--- | :--- | :--- |
| `scripts/package-steamos.sh`（Docker） | `debian:bookworm-slim` | **GLIBC_2.36** | ✅ 这就是发布包 |
| CI `build.yml` | `ubuntu-24.04` 运行器 | GLIBC_2.38 | ❌ 只做编译验证，产物不上传为发布包 |

CI 那条的二进制依赖 7 个 `__isoc23_*@GLIBC_2.38` 符号（新版工具链把
`strtol`/`sscanf` 映射到 ISO C23 变体），但**它不会进入发布包** ——
发布包由 Docker 里的 Debian 12 工具链构建。

所以商店页按 **2.36** 填。写 2.38 会把 Debian 12（2.36，实测能启动）
这类**实际能运行**的系统排除在外，白白缩小用户面。
（Ubuntu 22.04 是 2.35，本来就低于下限，不在此列 —— 此前把它和
Debian 12 并列写在这里是错的。）

> ⚠️ 若将来改为用 CI 产物直接发布，这个下限必须同步抬到 2.38。

上面那段脚本只扫了 `lib/*.so`，**漏掉了主程序二进制本身**。
CI 那条（ubuntu-24.04 工具链）的主程序确实带了 7 个
`__isoc23_*@GLIBC_2.38` 符号（`strtol`/`sscanf` 的 ISO C23 变体）。

**但那是 CI 产物，不进发布包。** 发布包由 Docker 里的 Debian 12 工具链构建，
实测（第 192 轮）发布包整包的最高符号是 **GLIBC_2.36**：

| 文件 | 最高 GLIBC |
| :--- | :--- |
| `lib/libarchive.so.13.6.2` | **2.36** |
| `yiufplayer`（主程序） | 2.35 |
| `lib/libavcodec.so.59` | 2.35 |

即 **发布包要求 glibc 2.36**（下限；Debian 12 有 2.36，够用）。

### 实测：Debian 12 上能启动（此前误判成「不能」）

第 192 轮在 `debian:bookworm-slim`（glibc 2.36）容器里装齐桌面运行库后，
`ldd` 无 not found，程序正常输出启动日志（资源目录 / I18N / 日志文件）。
**发布包在 Debian 12 上能跑。**

此前这张表把 Debian 12 / Ubuntu 22.04 标成 ❌「缺 `__isoc23_*`」——
那是**拿 CI 产物的符号去推发布包**，结论下错了。
裸 `debian:bookworm-slim` 缺的是 X11/GL/dbus 等**桌面系统库**（SteamOS 自带），
不是 glibc 版本问题 —— 一度被误读成「跑不了」。

对应关系：

| 发行版 | glibc | 能否运行 |
| :--- | :--- | :--- |
| Ubuntu 24.04 / Debian 13 | 2.39 / 2.41 | ✅ |
| Debian 12 | 2.36 | ✅（实测能启动） |
| Ubuntu 22.04 | 2.35 | ❌ glibc 2.35 < 2.36 |
| SteamOS 3.5 | 2.37 | ✅ glibc 够（2.37 ≥ 2.36） |
| SteamOS 3.6+ | 2.39 | ✅ |

所以「最低配置」的操作系统一栏写
**SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+**，是保守写法
（覆盖了实测过的 SteamOS 3.6+ 与 Ubuntu 24.04+）；Debian 12 实测能启动，
但 glibc 2.36 正好卡在下限，不建议在商店页把它写成「支持」。
写 Ubuntu 22.04 会让用户装完打不开（glibc 2.35 不够）。

## 支持的语言（Steam 商店页要填这一栏）

| 项 | 填写 |
| :--- | :--- |
| 界面 | 简体中文、English |
| 完全音频 | 不适用（无配音，播放用户自己的媒体） |
| 字幕 | 不适用（同上；播放器本身不产生字幕） |

### 为什么只有两种

`src/utils/i18n.cpp` 的 `detectSystemLanguage()` 只返回 `zh-Hans` 或
`en-US`，`resources/i18n/` 下也只有这两个目录含应用翻译文件
（`muvik.json`）。

**不能按「资源目录存在」判断**：初始提交里曾带着 `fr` / `ru` 两个目录，
里面只有 borealis 框架的 `brls.json`，没有应用自己的翻译 ——
按目录判断就会在商店页声明支持法语/俄语，实际打开仍是中英界面。
这两个目录已删除，并加了检查（`check_docs.py` 的「支持语言」小节）。

## 不需要填的项

Valve 的配置表里这些可以留空或选「不支持」：

| 项 | 填写 |
| :--- | :--- |
| DirectX 版本 | 不适用（Linux 原生，无 DXVK） |
| 需要第三方账号 | 否 |
| 需要联网激活 | 否 |
| 支持 Cloud Saves | 否（未接入 Steamworks SDK） |
| 支持成就 | 否 |
| 单人 / 多人 | 单人（播放本地媒体） |
