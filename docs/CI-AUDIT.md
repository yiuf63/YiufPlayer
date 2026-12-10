# CI 工作流审计（2026-12）

两个工作流最后一次修改是 2026-11-15，此后仓库有 25+ 次提交。
本文记录逐项核对的结果。

## 无法在本地完整验证的部分

GitHub Actions 只能在 GitHub 上跑。本机能做的是：

| 能做 | 不能做 |
| :--- | :--- |
| YAML 语法校验 | 真实 runner 上的执行结果 |
| 引用的每个脚本/文件是否存在 | `brew install` 的实际解析结果 |
| 每个检查脚本能否通过 | QEMU 模拟 arm64 的耗时 |
| cmake 选项是否真实存在 | Android SDK/NDK 下载 |
| 依赖包名是否正确 | macOS runner 的 Xcode 版本 |

**所以下文的结论分两类：标注「静态确认」的只保证代码层面成立，
标注「实测」的才是跑过验证的。**

---

## 发现并修复的三个缺陷

### 1. CI 漏装 `libswscale-dev` → 缩略图能力被静默关闭（静态确认）

`CMakeLists.txt` 里四个 FFmpeg 检测都是**非 REQUIRED**：

```cmake
pkg_check_modules(AVFORMAT libavformat)
pkg_check_modules(AVCODEC libavcodec)
pkg_check_modules(AVUTIL libavutil)
pkg_check_modules(SWSCALE libswscale)      # ← CI 漏了这个
```

任何一个缺失，CMake 只会打印一行 STATUS：

```
-- FFmpeg 抽帧：未找到 avformat/avcodec/avutil/swscale，缩略图退回占位画面
```

**构建照常成功。** 后果是 CI 产出的 Linux 包一直没有视频缩略图，
而 CI 是绿的 —— 这类「静默降级」没人会注意到。

修复：
- `build.yml` 的 apt 依赖补上 `libswscale-dev`
- 两个工作流都新增「断言缩略图能力未被静默关闭」步骤

断言逻辑区分三种结局，只有两种合法：

| 配置日志 | 判定 |
| :--- | :--- |
| `FFmpeg 抽帧：启用` | ✓ 通过 |
| `已按 MUVIK_ENABLE_THUMBNAILS=OFF 关闭` | ✓ 通过（显式选择，thin 模式合法） |
| `未找到 … 退回占位画面` | ✗ **失败**（意外降级） |

**已验证断言本身能被证伪**：用三种模拟日志分别喂给检查逻辑，
降级和显式关闭都正确报错、齐全时正确通过。

### 2. TrimUI job 传了不存在的 cmake 选项（实测）

```yaml
-DUSE_SDL2=ON           # ← CMakeLists 里没有这个选项
-DUSE_SYSTEM_SDL2=ON    # ← 同上
```

实测 CMake 对未使用的手工变量**只警告不失败**：

```
CMake Warning (unused-cli):
  Manually-specified variables were not used by the project:
    USE_SDL2
    USE_SYSTEM_SDL2
```

所以原 job 的 SDL2 配置**从未生效**。实际生效的是 `-DMUVIK_USE_GLES3=ON`。
本项目也没有 SDL2 平台后端（只有 GLFW），`libsdl2-dev` 是多余依赖。

修复：删掉两个无效选项和 `libsdl2-dev`。

### 3. TrimUI job 的 cmake 版本不足以配置（静态确认）

```cmake
cmake_minimum_required(VERSION 3.18)     # 项目要求
```

而 `ubuntu:20.04` 自带 **3.16.3**（实测容器内 `cmake --version`）。

原 job 已有 `pip3 install cmake` 补救，`/usr/local/bin` 在 PATH 中优先于
`/usr/bin`，所以这一步是有效的。**补了 `cmake --version` 打印**，
出问题时能立刻看到用的是哪个版本。

---

## 核对通过的部分

| 项 | 状态 |
| :--- | :--- |
| YAML 语法（两个文件） | ✓ 实测 |
| 引用的 8 个脚本/文件都存在 | ✓ 实测 |
| `check_docs.py` / `check_font.py` / `check_includes.py` | ✓ 实测退出码 0 |
| `USE_SYSTEM_GLFW=OFF` 已加且注释了原因 | ✓ |
| `ldd -r | grep undefined && exit 1` 逻辑 | ✓ 实测可证伪 |
| Android `compileSdk 34` / `ndkVersion 28.2.13676358` 与 CI 一致 | ✓ |
| Ubuntu 20.04 apt 源仍可用 | ✓ 实测 HTTP 200 |
| TrimUI 依赖可在 arm64 容器装齐（含 mpv/sdl2/ffmpeg） | ✓ 实测 |

`ldd -r` 那条的写法容易被误认为有问题：

```bash
ldd -r build-linux/yiufplayer 2>&1 | grep "undefined symbol" && exit 1 || true
```

实测确认：有 undefined 时退出 1，没有时正常继续。逻辑正确。

---

## 已知的冗余（不修）

CI 里 `brew install tinyxml2` 和 `apt install libtinyxml2-dev` 是多余的——
`tinyxml2` 已经内嵌在 `external/borealis/library/lib/extern/tinyxml2`，
随 borealis 一起静态编译。

多装不会出错，属于冗余而非缺陷。改动的收益低于风险（碰 CI 依赖列表
需要重新验证一整轮），保持现状。

---

## 仍然无法验证的关键项

| 项 | 为什么无法验证 |
| :--- | :--- |
| macOS runner 上的实际构建 | 需要 GitHub runner |
| Android 完整构建 | 需要下载 NDK ~1GB |
| QEMU arm64 编译耗时 | 实测 `pip3 install cmake` 在 QEMU 下 10 分钟未完成；整包构建可能超过 GitHub 的 6 小时上限 |
| release.yml 的 publish 步骤 | 需要真实 tag 与 token |

**TrimUI job 的耗时风险值得注意**：QEMU 全量模拟 arm64 编译整个 C++ 项目
（含 borealis、nanovg、glfw 等），在 GitHub 的免费 runner 上很可能超时。
若将来该 job 反复超时，应改用真正的交叉编译工具链
（`aarch64-linux-gnu-g++` + `-DCMAKE_TOOLCHAIN_FILE`），而不是 QEMU。

这一点没有实测数据（跑完整构建要几小时），**属于推测，不是结论**。
