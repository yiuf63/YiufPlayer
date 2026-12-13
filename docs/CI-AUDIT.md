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

### 2. ~~TrimUI job 传了不存在的 cmake 选项~~ —— **这一条是错的，已撤回**

上一轮我写：「`-DUSE_SDL2=ON -DUSE_SYSTEM_SDL2=ON` 在 CMakeLists 里不存在，
只警告不失败，所以从未生效」，并把这两个选项删掉了。

**这个结论完全错误。** 错在只 grep 了顶层 `CMakeLists.txt` 的 `option(`，
没查 `external/borealis/library/CMakeLists.txt`。实际：

```
CMakeLists.txt:404:                    if (USE_SDL2 AND NOT ANDROID)
external/borealis/library/CMakeLists.txt:69:  if (UNIX AND NOT APPLE AND NOT USE_SDL2)
external/borealis/library/CMakeLists.txt:76:  if (USE_SDL2)
external/borealis/library/CMakeLists.txt:77:  if (USE_SYSTEM_SDL2)
```

`USE_SDL2` 不仅存在，它还是**选择 borealis 平台后端的开关**。
更糟的是：删掉它之后，构建走了 GLFW 分支，才会连带需要 X11 和
Wayland —— 我上一轮「补 X11/Wayland 依赖」是在给一个错误方向打补丁。

已在 commit 中恢复这两个选项，并移除 X11 / Wayland / wayland-protocols /
libxkbcommon 这些**因为走错分支才需要**的依赖。

#### 判断依据：TrimUI 实际用什么后端

查 [官方固件 release notes](https://github.com/trimui/firmware_smartpro)：

> Update SDL2 to 2.30.8, fix USB controller keyboard hotplug issue.

以及[用户实测](https://msx.org/forum/msx-talk/emulation/openmsx-for-trimui-smart-pro-handheld?page=1)：

> I added a call to SDL_GetRendererInfo() and it returns "opengles2".

**结论：TrimUI Smart Pro 用 SDL2 + OpenGL ES，没有 X11 也没有 Wayland。**
所以 `-DUSE_SDL2=ON -DUSE_SYSTEM_SDL2=ON` 不但有效，而且正是必需的。

硬件：Allwinner A133P / PowerVR GE8300 / 1280×720
（[handhelds.wiki](https://handhelds.wiki/index.php?title=TrimUI_Smart_Pro)）。

#### 实测：SDL2 后端能配置 + 编译 + 链接

```
-- SDL2
-- Find SDL2: -L/usr/lib/x86_64-linux-gnu -lSDL2
-- Configuring done
[156/156] Linking CXX executable yiufplayer
7,381,160 字节
```

构建步骤从 205 降到 156（不再编译内置 GLFW 与 X11/Wayland 后端）。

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

---

## 全量回归脚本（第 16 轮新增）

```bash
./scripts/check-all.sh          # 全部 8 类检查
./scripts/check-all.sh --fast   # 跳过 UI 端到端（约 90 秒那个）
./scripts/check-all.sh --ui     # 只跑 UI 端到端
```

### 为什么需要它

项目有 6 类检查分散在不同工具里，CI 只跑了其中 4 个，
`verify_ui` 和 `release_check` **从来没在 CI 里跑过**。

更关键的教训来自第 15 轮：给程序加日志落盘这种全局性改动后，
只跑了相关分组测试就以为没问题，实际它让 28 项 UI 检查静默失效
（日志不再输出到 stdout）。**这类回归只能靠全量发现。**

| 检查 | 数量 | 之前 CI 有吗 |
| :--- | :--- | :--- |
| 构建（0 警告） | — | 编译有，警告数没查 |
| 单元测试 | 24 组 | ✓ |
| 文档与实现一致性 | 53 项 | ✓ |
| 头文件完整性 | 126 文件 | ✓ |
| 字体格式 | — | ✓ |
| 禁止阻塞式输入 | — | ✓ |
| 发布前清单 | 31 项 | **✗ 本轮补上** |
| UI 端到端 | 见 `verify_ui.py --list` | **✗ 仍未接入**（需显示环境） |

UI 端到端需要真实 GL 上下文，GitHub 的 macOS runner 上是否能跑未验证，
所以没接入 CI，只在本地全量回归里跑。

### 顺带修掉三个「工具失败被误读成数据为空」

`license_audit.py` 用 `otool`/`nm` 查依赖，但**不检查返回码**。
macOS 上未同意 Xcode 许可时这两个命令直接退出、stdout 为空，
于是：

```
✗ 链接了 libmpv（未找到）          ← 看起来像产物把 mpv 静态链接了
```

实际只是工具跑不起来。修复后：

```
✗ 依赖审计工具可用（otool 不可用：Xcode 许可未同意。）
```

并让 `release_check.py` 把这种情况标为「跳过」而非「失败」。

同一类问题还有两处：

1. `default_bin` 的三元表达式两个分支写成同一个值（恒等式），
   等于没有回退逻辑 —— 这是 AGENTS.md 陷阱 30 记过的同一种错误。
2. `release_check.py` 搜 `✗ 依赖审计工具可用` 匹配不到，因为
   audit 输出带 ANSI 颜色码，`✗` 与空格之间夹着 `\x1b[0m`。
   必须先剥颜色码再判断。

---

## CI 最终状态（第 17 轮，全部转绿）

```
Linux 构建（x86_64）:    success (374s)
静态检查（macOS 侧备用）: success (22s)
Android 构建（arm64）:   success (250s)
```

### 从红到绿修掉的问题

| # | 问题 | 性质 |
| :--- | :--- | :--- |
| 1 | macOS runner `macos-14` 已于 2026-11-02 下线，job 一秒被取消 | 环境变更 |
| 2 | macOS arm64 池容量不足，排队 15 分钟取消（`timeout-minutes` 对排队不生效） | 环境 |
| 3 | `brew install mpv` 在 Intel runner 上要 30+ 分钟 | 环境成本 |
| 4 | 漏装 `libswscale-dev`，缩略图能力被静默关闭 | 依赖缺失 |
| 5 | Android 的 WebDAV 桩漏了 `isCredentialError` | **代码缺陷** |
| 6 | curl 用生成器表达式链接，Linux 上全部符号未定义 | **代码缺陷** |
| 7 | 单元测试的库排在源文件前，链接失败 | **代码缺陷** |
| 8 | 静态库只找 `build/`，不找 `build-linux/` | **代码缺陷** |
| 9 | 插件安装器写死 `unzip`，容器/CI 无此命令 | **产品缺陷** |
| 10 | 测试用 `zip` 命令造包、硬编码开发者主目录 | 测试缺陷 |
| 11 | CI 装 brew 的 fmt，与内置 fmt 12.1.0 版本冲突 | 依赖冲突 |
| 12 | `release_check` 只配置不编译，干净目录必然失败 | 测试缺陷 |
| 13 | `stdbuf` 是 GNU 工具，macOS 没有 | 测试缺陷 |

### 其中 4 个是真代码缺陷

第 5、6、7、9 条只在特定环境暴露，本地开发机全都能过：

- **WebDAV 桩缺失**：Android 不链接 curl，桩里漏了一个方法。
  桌面/Linux 走真实实现，完全看不到。
- **curl 生成器表达式**：`$<...:CURL::libcurl>` 在某些 CMake 版本下
  不展开到链接行。macOS 走 APPLE 分支，路径不同。
- **测试链接顺序**：macOS 的 ld64 对库顺序宽容，Linux 的 ld 不宽容。
- **插件安装器依赖 unzip**：这是产品缺陷 —— SteamOS / 嵌入式设备
  的 unzip 预装情况不确定，用户装了插件包却报「文件损坏」。

### 最终的分工

| job | 职责 | 耗时 |
| :--- | :--- | :--- |
| Linux | 构建 0 警告 + 24 组单元测试 + 文档/头文件/字体/守卫 + 发布前清单 28 项 | 374s |
| Android | APK 构建 | 250s |
| macOS 侧 | 静态检查（不编译 —— 见上表第 3 条） | 22s |

macOS 的编译验证改由开发者本机覆盖：CI 上花 30 分钟装 mpv 只为重复
本机每天在做的事，性价比不成立。这是**已知且有意接受的缺口**。


---

## 关于「检查项数」为什么不写死在文档里

早期文档里写「verify_ui（79 项）」「（109 项）」「release_check（31 项）」，
后来检查一直在增加，这些数字全部过期了，而且**没有任何机制会提醒**
（`check_docs.py` 核对的是功能描述与代码的一致性，不核对项数）。

写死数字的代价：读者以为「79 项通过」就是全部，实际早就不止；
维护者每次加检查都要回来改三四个文档，漏一个就多一处错误。

现在统一改成「见 `verify_ui.py --list`」这类可执行的引用。
真正需要知道项数时跑一次就有准确答案。


---

## 三道检查覆盖三条不同的产出路径（第 53 轮）

同一个「产物」其实有三个形态，各由不同的检查覆盖：

| 检查 | 验的对象 | 谁在用 |
| :--- | :--- | :--- |
| `verify_ui.py` | 开发构建 `build/yiufplayer` | 开发者本机 |
| `release_check.py` | CMake `install()` 出来的目录树 | Linux 发行版包 |
| `package_check.py` | **`dist/*.tar.gz`** | **Steam / TrimUI 用户** |

第三条是最后补的。补之前连续两轮在这条路径上出问题：

- 第 51 轮：包里一个许可证文件都没有（GPL-3.0 §6 违规）
- 第 52 轮：aarch64 包被错误架构的二进制覆盖，14MB、0 个依赖库

**两次脚本都打印了「完成」。** 因为 `package-steamos.sh` 压根不进
`release_check` 的检查范围，而那些问题只有打开包看才能发现。

`package_check.py` 的判据全部是「打开 tar 看里面有什么」：

1. 架构正确（`file -b` 解出来的主程序 vs 包名标的目标平台）
2. 依赖库齐全（>100 个 soname，且含 libmpv / libavcodec）
3. 许可证齐全（LICENSE + THIRD-PARTY-NOTICES + licenses/≥3 + README 源码链接）
4. 资源完整（font / i18n / icon 各自至少 N 个）
5. 不含示例资源与中间产物（romfs/、pokemon/、demo.json…）

**反向验证**：造一个只有二进制和 1 个字体、没有 lib/ 和许可证的包，
立即 7 项失败，其中 `自带依赖库 (0 个)` 正是第 52 轮那个残包的特征。

已接入 `check-all.sh`（`dist/` 不存在时按 SKIP 处理，不算失败）。
