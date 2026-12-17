# Flatpak 构建说明

## 前置条件

```bash
# 安装构建工具与运行时
flatpak install flathub org.freedesktop.Sdk//24.08 \
                       org.freedesktop.Platform//24.08 \
                       org.freedesktop.Sdk.Extension.llvm18//24.08
```

## 源码哈希（已回填）

manifest 里 FFmpeg 7.1 与 mpv 0.39.0 的 `sha256` 已由
`./scripts/update-flatpak-sources.sh` 下载真实归档计算并回填
（2026-12-17）。升级版本或更换归档地址后重新运行该脚本即可：

```bash
./scripts/update-flatpak-sources.sh
```

> 不要手写哈希：手填容易出错，且错误值会让 `flatpak-builder` 报
> 一个费解的校验失败。

## 构建

```bash
flatpak-builder --user --install --force-clean \
    build-flatpak flatpak/org.muvik.Muvik.yaml
```

## 运行

```bash
flatpak run org.muvik.Muvik
```

在 Steam Deck 的 Gaming Mode 中，通过 Steam 的「添加非 Steam 游戏」添加
`org.muvik.Muvik`，即可用手柄直接启动。

## 许可证合规（重要）

本 manifest 产出**不含 GPL-only 组件**的构建：

| 组件 | 关键选项 | 作用 |
| :--- | :--- | :--- |
| FFmpeg | `--disable-gpl` | 禁用 GPL-only 组件 |
| FFmpeg | `--disable-version3` | 防止部分组件升级到 GPLv3 |
| FFmpeg | `--disable-nonfree` | 禁用不可再分发组件 |
| mpv | `-Dgpl=false` | 不编译 GPL-only 源文件 |

本项目已改为 **GPL-3.0 分发**，所以即使上面某项被移除、产物受 GPL 约束，
**也不再与许可证冲突**（此前闭源时才是致命问题）。

保留这些选项的理由是让产物依赖更轻、分发义务更简单：
LGPL 配置的 FFmpeg 只需提供 FFmpeg 自身的源码，不需要按 GPL §6 处理整个依赖链。

Yiuf Player 构建时会调用 `avutil_license()` 打印实际许可证（见
`cmake/license_probe.cpp`）。它现在**只记录、不中止构建**；
manifest 里不再需要 `-DALLOW_GPL_LINKAGE=OFF`（该开关已随闭源约束一并移除）。

### 构建后复核

不要用 `strings ... | grep GPL`：FFmpeg 源码里也有该字面量，会误判。
用官方 API `avutil_license()` 取真实许可证：

```bash
flatpak run --command=sh org.muvik.Muvik -c \
  'python3 -c "
import ctypes, glob
so = glob.glob(\"/app/lib/libavutil.so*\")[0]
lib = ctypes.CDLL(so)
lib.avutil_license.restype = ctypes.c_char_p
print(lib.avutil_license().decode())
"'
```

## 已知限制

- **未执行完整构建**：本 manifest 的字段与选项经过静态校验
  （YAML 可解析、关键 GPL 选项存在、两处 sha256 为真实归档哈希），
  但当前开发机是 macOS，没有 `flatpak` / `flatpak-builder`
  （Homebrew 也没有 flatpak-builder 公式），因此仍未跑过
  `flatpak-builder`。首次构建请在 Linux 主机上按上面命令执行，
  并按「构建后复核」用 `avutil_license()` 记下实际许可证。
- `--filesystem=host` 已移除，改为按需挂载 `xdg-videos` / `xdg-music` /
  `/run/media` 等。这减少了沙箱暴露面，但用户若把媒体放在非常规路径，
  需要自行用 Flatseal 等工具授权。
- 首次启动若字体缺失，检查资源目录是否正确安装到
  `/app/share/yiufplayer/resources`（`CMakeLists.txt` 的
  `install(DIRECTORY ... DESTINATION share/yiufplayer)`）。
  程序会在启动日志打印 `资源目录: <path>`，可据此排查。
  （第 178 轮更正：此前写的是 `/app/share/muvik/resources` —— 旧目录名。）
