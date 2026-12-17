# 发布阻断项清单 / Release Blockers

> **这份文档回答一个问题：现在能不能发布？**
>
> 答案是：**不能。** 下面是必须由**有网络环境的人**完成的事项。
> 每一项目前都有自动化检查守着，做完之后检查会自己变绿。

---

## 项目规模

| 类别 | 规模 |
| :--- | :--- |
| 应用代码 | 7867 行（C++17 / Objective-C++） |
| 测试与工具 | 3009 行（C++ 单测 + Python 脚本） |
| 插件示例 | 1220 行（C ABI 参考实现） |
| 文档 | 3036 行 |
| 对 Borealis 的修改 | 5 处（全部记录在 `external/borealis/PATCHES.md`） |

---

## 当前状态速览

本项目以 **GPL-3.0** 分发（2026-10-29 决定，此前是闭源商业）。
因此「必须自建 LGPL 版 libmpv」**已不再是阻断项**——链接常见的 GPL 版 FFmpeg 完全合法。

| 类别 | 状态 | 阻断发布 |
| :--- | :--- | :---: |
| 功能实现 | 全部完成并有实测证据 | — |
| 自动化测试 | 单测 + 端到端 + 文档一致性 + 发布检查 + 目标覆盖（**各项数以脚本自身输出为准**，见下「发布前最后一遍检查」） | — |
| **源码可获取（GPL-3.0 §6）** | ✅ **已公开**（`github.com/yiuf63/YiufPlayer`，HTTP 200） | — |
| **Flatpak 构建** | 哈希已补齐；**构建仍未执行**（本机无 flatpak-builder） | **是** |
| **Steam Deck 实机** | **未验证** | **是** |
| 人工验收 | 未进行 | 是 |
| **发版流水线（release.yml）** | 已改为 linux/android/trimui 成功即发布（macOS 被取消不再 skip）；macOS arm64 产物仍受 runner 容量影响 —— 见下「阻断项 5」 | **部分缓解**（打 tag 时） |

一条命令看当前状态：

```bash
python3 tests/tools/release_check.py        # 发布模式，退出码 0 才能发
```

---

## 阻断项 1：源码必须可获取（GPL-3.0 §6）【必须】

### 状态：**已解决**（第 177 轮核实）

GPL-3.0 §6 要求分发二进制时能取得对应源码。当前仓库
**`https://github.com/yiuf63/YiufPlayer` 已公开**（HTTP 200，无需登录即可访问）。

> 此前这里写的是「仓库 `yiuf63/muvik` 是**私有**的」——
> 那是旧名与旧状态：`yiuf63/muvik` 现已 404（第 177 轮实测），
> 项目改名为 YiufPlayer 后仓库也已公开。
>
> GPL-3.0 允许收费分发，但要求同时提供完整对应源码。
> 本项目此前是闭源商业授权，这条要求当时不存在；
> 改成 GPL-3.0 之后它才成为发布的前提条件。

### 仍然要确认的（每次发版）

公开仓库地址要让**拿到二进制的人能找到**：随包的 `README.txt` 与
`THIRD-PARTY-NOTICES.md` 里都写了
`https://github.com/yiuf63/YiufPlayer`（`package_check` 有检查守着）。

### 验收标准

```bash
# 仓库必须公开
curl -s -o /dev/null -w "%{http_code}" https://github.com/yiuf63/YiufPlayer
# → 200

# 且产物依赖能在公开的构建里复现：
python3 tests/tools/license_audit.py                 # 列出产物实际链接的库
```

---

## 可选：构建 LGPL 版 libmpv（不是阻断项）

GPL-3.0 之下链接 GPL 版 FFmpeg 合法，所以这一步**只在想让产物更小
（不带 `--enable-gpl` 组件）时才需要**，不做也能发布。

### 怎么做

```bash
# 需要网络（下载 FFmpeg 与 mpv 源码）+ meson + ninja + pkg-config
./scripts/build-lgpl-libmpv.sh /opt/muvik-lgpl

# 用产出的 LGPL 版重新构建
cmake -B build-release \
      -DCMAKE_BUILD_TYPE=Release \
      -DMPV_ROOT=/opt/muvik-lgpl \
      -DCMAKE_PREFIX_PATH=/opt/muvik-lgpl
cmake --build build-release -j
```

### 验收标准（只在做这一步时才需要）

```bash
python3 tests/tools/license_audit.py --strict     # 退出码 0（产物不含 GPL 组件）
python3 tests/tools/release_check.py              # 退出码 0
./build-release/yiufplayer                   # 能正常播放
```

**注意**：脚本已内置两道防线，不要绕过它们——

- `configure` 明确带 `--disable-gpl --disable-version3 --disable-nonfree`
- pkg-config 被锁定在 `$PREFIX` 内（`PKG_CONFIG_LIBDIR`），
  一旦 LGPL FFmpeg 缺失会**立刻失败**，而不是静默链回系统 GPL 版

如果构建成功但 `license_audit.py --strict` 仍报 GPL，说明有别的路径混进来了，
先查 `otool -L`（macOS）或 `ldd`（Linux）的完整依赖链。

---

## 阻断项 2：Flatpak 构建 【必须，哈希已补齐】

### 哈希状态：已解决（2026-12-17）

`flatpak/org.muvik.Muvik.yaml` 里 FFmpeg 7.1 与 mpv 0.39.0 的
`sha256` 原先是占位符。已执行 `./scripts/update-flatpak-sources.sh`
从官方归档下载并回填了真实哈希：

```
ffmpeg-7.1.tar.xz      40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6
mpv-0.39.0.tar.gz      2ca92437affb62c2b559b4419ea4785c70d023590500e8a52e95ea3ab4554683
```

### 仍然阻断：完整构建尚未执行

本机是 macOS，没有 `flatpak` / `flatpak-builder`
（Homebrew 也没有该公式），无法执行 `flatpak-builder`。
首次构建需在 Linux 主机上完成：

```bash
flatpak install flathub org.freedesktop.Sdk//24.08 \
                       org.freedesktop.Platform//24.08 \
                       org.freedesktop.Sdk.Extension.llvm18//24.08
flatpak-builder --user --install --force-clean build-flatpak \
    flatpak/org.muvik.Muvik.yaml
```

### 验收标准

```bash
# 1. 无占位符残留
grep -c "REPLACE_WITH_REAL" flatpak/*.yaml     # 必须为 0
# 2. manifest YAML 可解析
python3 -c "import yaml; yaml.safe_load(open('flatpak/org.muvik.Muvik.yaml'))"

# 3. 记录 Flatpak 内 FFmpeg 的实际许可证
#    不要用 strings 抓 "GPL version" —— FFmpeg 源码里也有这个字面量，
#    会误判。正确做法是调用官方 API avutil_license()。
#    GPL-3.0 之下 GPL 或 LGPL 都可接受，但必须**如实写进 THIRD-PARTY-NOTICES.md**，
#    因为分发时要按 §6 提供对应源码。
flatpak run --command=sh org.muvik.Muvik -c \
  'python3 -c "
import ctypes, glob
so = glob.glob(\"/app/lib/libavutil.so*\")[0]
lib = ctypes.CDLL(so)
lib.avutil_license.restype = ctypes.c_char_p
print(lib.avutil_license().decode())
"'
# 把输出结果登记到 THIRD-PARTY-NOTICES.md

# 4. 能启动并播放
flatpak run org.muvik.Muvik /path/to/video.mp4
```

---

## 阻断项 3：Steam Deck / SteamOS 实机验证 【必须】

### 为什么阻断

本项目**从未在 Steam Deck 上运行过**。macOS 上的所有结论都是推导，
以下各项在 Linux/SteamOS 上**完全未验证**：

| 项 | 风险 |
| :--- | :--- |
| 手柄按键映射 | macOS 用 GLFW 手柄后端，SteamOS 走 Steam Input，映射可能不同 |
| 触控手势 | Steam Deck 触屏的坐标/压力与 macOS 不同 |
| GL 渲染路径 | macOS 是 Metal/OpenGL 兼容层，SteamOS 是原生 Mesa GL |
| 资源路径 | 已在 macOS 上验证过「从任意目录启动」，但 Steam 启动器的工作目录行为未知 |
| 音频后端 | macOS 用 CoreAudio，SteamOS 用 PulseAudio/PipeWire |
| 硬件解码 | 未验证 VAAPI |
| 休眠唤醒 | 掌机频繁睡眠，唤醒后 mpv/GL 上下文是否存活未知 |

### 怎么做

```bash
# 1. 装完后先看资源定位
MUVIK_FRAMEGRAB=/tmp/g.ppm \
MUVIK_FRAMEGRAB_START=120 \
  ./yiufplayer
# 日志里应有：资源目录: /path/to/resources

# 2. 跑端到端验证（Linux 上帧缓冲读取走同一套 glReadPixels）
python3 tests/tools/verify_ui.py

# 3. 手柄逐项试：A / 十字键 / LT RT / LB RB / X / Y / R3 / L3 / ↑ / START
#    对照 docs/使用指南.md 的按键表

# 4. 触控手势：单击 / 双击 / 左半屏上下滑 / 右半屏上下滑 / 水平滑
```

### 验收标准

- `verify_ui.py` 在实机上全绿（或至少 `basic/tabs/video/subtitle/audio/gestures` 全绿）
- 手柄 14 个按键全部符合文档
- 五项触控手势全部符合文档
- 连续播放 1 小时不崩溃、内存不持续增长
- 合盖休眠 → 唤醒后能继续播放

---

## 阻断项 4：人工验收 【必须】

以下是我**无法自动验证**的，需要人实际操作：

| 项 | 怎么看 |
| :--- | :--- |
| 画面流畅度 | 播放 30fps / 60fps 视频，肉眼有无卡顿、撕裂 |
| 音画同步 | 说话场景是否对得上 |
| 字幕可读性 | 字号、位置、与画面亮度对比是否合适 |
| 手势手感 | 滑动灵敏度（当前按屏幕高度比例）是否顺手 |
| OSD 停留时长 | 操作后控制栏显示多久消失，是否合适 |
| 扫描大目录 | 添加 `~/Videos` 之类大目录，观察扫描耗时与进度提示 |
| 刮削真实效果 | 用真实影视文件测文件名解析是否准确 |
| 插件真实场景 | 用真实 WebDAV / 网盘插件浏览、播放 |

**这些不是"锦上添花"，是产品能不能用的判断依据。** 自动化只能证明「没坏」，
证明不了「好用」。

---

## 阻断项 5：发版流水线的 macOS runner 容量 【已缓解，仅发版时】

### 为什么曾经阻断

`release.yml` 的 `publish-release` 原先是：

    needs: [build-linux, build-macos, build-android, build-trimui]

而 `build-macos` 跑在 **`runs-on: macos-15`（arm64 池）**。
GitHub 自 2026-11 起 macOS arm64 runner 容量严重不足 —— 排队约 15 分钟后
被自动取消，annotation 是

    The job was not acquired by Runner of type hosted

**实测（第 146 轮）**：另 3 个 job 全部成功，只有 macOS 被取消，
于是 `publish-release` 被 skip —— **整条发版走不完，一个 Release 都不会建**。
（2026-12-14 两次 workflow_dispatch 仍是同样结果：macOS cancelled，
publish-release skipped。）

`build.yml` 已改用 `macos-15-intel` 绕开（那个池是独立容量），但
**发布包必须是 arm64**（README 写明 Apple Silicon），不能照搬。

### 已做的修复（方案 3 的改良版）

保留 `needs: [build-linux, build-macos, build-android, build-trimui]`
（让 macOS 产物可用时能被下载），但把 `publish-release` 的 `if:` 改为
「Linux / Android / TrimUI 三个必需产物成功，且确实是 tag 或显式给了
`tag_name`」——不再要求 `build-macos` 成功。汇集产物时 macOS zip
存在就附上，不存在则打印警告并继续发布。

结果：macOS arm64 runner 被容量取消时，Release 仍会创建并附上
Linux / Android / TrimUI 三个包；macOS 包待容量恢复或换方案后再补。
注意：整次 workflow run 的状态仍会因 build-macos 被 cancelled 而显示
未成功，但 Release 已产出。

### 仍然要 owner 决定的

- 是否接受「某些 Release 暂时没有 macOS 包」；若不接受，需改用
  自托管 Apple Silicon runner 或等 GitHub arm64 容量恢复后重跑。

### 验收标准

```bash
gh run list --workflow release.yml --limit 3   # 最近一次 tag 运行
# → 即使 macOS 被取消，Release 也应被创建（含 3 个包）
# 若 macOS 构建成功，则 Release 应含 4 个包
```

---

## 已完成、无需重复的部分

以下均有实测证据，发布前**不需要**重做（除非改了相关代码）：

| 项 | 证据 |
| :--- | :--- |
| 界面渲染 | `verify_ui.py` 基础组，读 GL 帧缓冲 |
| 视频播放 | 彩色像素 71.5% vs UI 基线 1.4%，唯一色 67542 vs 1317 |
| 内嵌字幕 | 有字幕 3890 白像素 vs 关闭 210 |
| 音频 / 后台播放 | 播放推进、进度落盘、App Nap 抑制 |
| 触控手势 | 五项注入测试全部 PASS |
| 四标签页 + 递归扫描 | 四页差异 6.0%–10.3%，扫到三层嵌套 |
| 自动连播 | 三集连续，每集播满时长 |
| 插件系统 | 真实 WebDAV PROPFIND，目录与视频列举正确 |
| ZIP 安装 | 真实编译产物构造的包，装完能被加载 |
| 性能 | 空闲 CPU 4.0%、播放 5.9%、内存 155MB |
| 内存安全 | ASan 全流程 10 项干净（修过 2 个 use-after-free） |
| 稳定性 | 378 轮启停无崩溃，6.5 分钟内存零增长 |
| 多分辨率 | 640×360 ~ 1920×1080 布局一致，4:3 视频零变形 |
| 对话框渲染 | 三个页面各自验证 |

---

## 发布前最后一遍检查

```bash
# 全部五套（各项数以脚本自身输出为准；下面只写组名）
./tests/run_tests.sh                    # 单元测试
python3 tests/tools/verify_ui.py        # 端到端（渲染/播放/字幕/手势/插件…）
python3 tests/tools/check_docs.py       # 文档与实现一致性
python3 tests/tools/release_check.py    # 发布前清单（发布模式）
python3 tests/tools/goal_check.py       # 需求覆盖

# 许可证
python3 tests/tools/license_audit.py     # 列出产物实际依赖（GPL 下不再阻断）
```

**全部退出码为 0 才能发布。** 任何一项失败都不要跳过——
这些检查存在的意义就是拦下「看起来能用但不能发」的构建。

---

## 已知但暂不阻断的问题

| 问题 | 影响 | 说明 |
| :--- | :--- | :--- |
| `network_provider.dylib` 被拒绝加载 | 无 | 旧的 C++ ABI 插件，loader 正确拒绝。属预期行为 |
| ThreadSanitizer 未跑 | 未知 | macOS 上跑不起来，建议在 Linux 补做数据竞争检测 |
| 一次未复现的测试失败 | 未知 | 全量跑时出现过 1 次「失败 1 / 55」，之后 7 次全绿。已加失败明细输出 |

最后一项值得说明：**我没有把它当成已解决**。如果它再次出现，
`verify_ui.py` 现在会打印具体是哪一项、实际数值多少。

---

## 文档索引

| 需要什么 | 看哪里 |
| :--- | :--- |
| 用户怎么用 | `docs/使用指南.md` |
| 怎么构建 | `README.md` |
| 项目约定与陷阱 | `AGENTS.md` |
| 第三方许可证义务 | `THIRD-PARTY-NOTICES.md` |
| 对 Borealis 的修改 | `external/borealis/PATCHES.md` |
| Flatpak 怎么构建 | `flatpak/README.md` |
| 怎么给项目写测试 | `tests/README.md` |
| 怎么给项目写插件 | `examples/webdav_plugin/` |
