#!/bin/bash
# 打一个可直接拷到 Steam Deck / SteamOS 上运行的发布包。
#
# 为什么需要单独打包：
#   容器里编译出来的二进制不能只拷自己 —— 它还要 resources/（字体、图标、
#   i18n、gamepad db），否则界面上一个中文字都显示不出来（见 AGENTS.md 陷阱 1）。
#   另外 SteamOS 上没有 cmake，不能像 deploy-deck.sh 那样在设备上现编译。
#
# 用法：
#   ./scripts/package-steamos.sh                 # 默认 linux/amd64
#   ./scripts/package-steamos.sh x86_64          # 显式指定
#
# 产物：dist/yiufplayer-steamos-<arch>-<日期>.tar.gz
#
# 两种构建模式，默认选 full：
#   full  (THUMBNAILS=ON) —— 有视频缩略图。**现在是默认**。
#                            以前不能用，因为 Debian 容器链接的 libavcodec.so.59
#                            与 SteamOS(Arch) 上 FFmpeg 的 soname 不同，会在 Deck
#                            上启动失败。现在整套 FFmpeg 依赖随包自带（见
#                            scripts/collect-mpv-libs.sh），soname 不匹配不再成立。
#   thin  (THUMBNAILS=OFF) —— 不带缩略图。体积小一点点，网格显示占位画面。
#                            仅作为兜底保留（例如库收集失败时）。

set -euo pipefail
cd "$(dirname "$0")/.."

ARCH="${1:-x86_64}"
MODE="${MODE:-full}"
DATE="$(date +%Y%m%d)"
STAGE="dist/yiufplayer-steamos-${ARCH}-${DATE}"
TARBALL="${STAGE}.tar.gz"

if [ "$MODE" = "full" ]; then
    THUMBNAILS=ON
    BUILD_DIR=build-linux
else
    THUMBNAILS=OFF
    BUILD_DIR=build-steamos
fi

echo "=== 1/4 容器内构建（模式: ${MODE}，缩略图: ${THUMBNAILS}）==="
if ! docker image inspect muvik-linux >/dev/null 2>&1; then
    echo "镜像不存在，先构建（首次约 10 分钟）"
    docker build --platform "linux/amd64" -f Dockerfile.linux -t muvik-linux .
fi
docker run --rm --platform linux/amd64 \
    -v "$PWD:/src" -w /src \
    -e "THUMBNAILS=$THUMBNAILS" -e "BUILD_DIR=$BUILD_DIR" \
    muvik-linux bash scripts/build-linux.sh

if [ ! -f "$BUILD_DIR/yiufplayer" ]; then
    echo "构建失败：找不到 $BUILD_DIR/yiufplayer" >&2
    exit 1
fi

# 架构校验：这个包是给 SteamOS / Steam Deck (x86_64) 的。
# 与 package-trimui.sh 同理 —— 架构不对时直接退出，不产出错误的包。
if ! file -b "$BUILD_DIR/yiufplayer" | grep -q "x86-64"; then
    echo "错误：$BUILD_DIR/yiufplayer 不是 x86-64 Linux 二进制。" >&2
    echo "      实际：$(file -b "$BUILD_DIR/yiufplayer")" >&2
    exit 1
fi
echo "  ✓ 架构校验通过（x86-64）"

echo "=== 2/4 检查产物依赖 ==="
# 关键校验：thin 模式下产物不应**直接**依赖 libav*。
# 注意区分「直接依赖」（objdump -p 的 NEEDED）与「传递依赖」（ldd 展开后
# 由 libmpv 带进来的）。只有直接依赖才会因 SteamOS 的 soname 不同而失败。
#
# 这段必须在**容器里**跑：macOS 自带的 objdump 是 LLVM 版本、不认 ELF，
# 在宿主上执行会得到空结果，从而把「有依赖」误判成「干净」。
DEP_INFO="$(docker run --rm --platform linux/amd64 \
    -v "$PWD:/src" -w /src muvik-linux \
    bash -c "objdump -p '$BUILD_DIR/yiufplayer' | grep NEEDED")"
printf '%s\n' "$DEP_INFO" | sed 's/^/    /'
DIRECT_AV="$(printf '%s\n' "$DEP_INFO" | grep -c 'libav' || true)"
if [ "$MODE" = "thin" ] && [ "$DIRECT_AV" != "0" ]; then
    echo "  ⚠ thin 模式下仍直接依赖 $DIRECT_AV 个 libav* 库" >&2
    echo "  （预期为 0；SteamOS 上可能因 soname 不匹配而启动失败）" >&2
    exit 1
fi
echo "  直接依赖的 libav* 数量: $DIRECT_AV  $([ "$DIRECT_AV" = "0" ] && echo '（SteamOS 安全）')"

echo "=== 3/4 组装发布目录 ==="
# **清掉历史遗留的解包目录。**
#
# 每次打包都会在 dist/ 下留下一个 ~237MB 的解包目录，只清理当次 STAGE
# 的话它们会一直堆积 —— 实测攒到 1.3GB（6 个历史目录），
# 最终把磁盘占满，`package_check` 直接报
# `[Errno 28] No space left on device`。
#
# 只删目录、不删 tar.gz：产物要留着。
for old in dist/yiufplayer-steamos-*; do
    [ -d "$old" ] && [ "$old" != "$STAGE" ] && rm -rf "$old"
done
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$BUILD_DIR/yiufplayer" "$STAGE/"
# 兼容别名：老脚本/文档里还写着 muvik
ln -sf yiufplayer "$STAGE/muvik"
# resources 必须一起带上，否则字体与图标全部缺失
cp -R resources "$STAGE/"
# 去掉不需要进发布包的东西（romfs 是编译期用的中间产物）
rm -rf "$STAGE/resources/romfs"
# **开发辅助文件不该进产物。**
#
# 实测（第 167 轮）：`resources/.gitignore` 被打进了发布包 ——
# 一个 39 字节的 git 忽略规则（列了两个用户自定义字体名）。
# 用户看到包里有 `.gitignore` 会困惑，也说明打包是「整目录照搬」。
# 注意：font/ 下的 LICENSE*.txt / README-FONTS.md 是**许可要求**，
# 必须保留；这里只清掉 dotfile。
find "$STAGE/resources" -name ".gitignore" -delete 2>/dev/null || true

# ── 许可证：GPL-3.0 §6 的硬性要求 ──
#
# 本项目是 GPL-3.0，分发二进制时必须：
#   1. 随附 GPL-3.0 全文
#   2. 随附所链接第三方组件的许可证（libmpv 是 LGPL-2.1、
#      borealis 是 Apache-2.0、curl 是 MIT、QuickJS 是 MIT）
#   3. 说明如何取得源码
#
# **第一版打包漏了这一整块** —— 包里只有二进制和 resources，
# 一个许可证文件都没有。这在法律上不合规，Steam 审核也会看。
#
# 同一类遗漏之前也发生过：`install()` 规则里 `LICENSE-curl-MIT.txt`
# 没随包分发，直到 release_check 加了「引用的许可证文件全部随包分发」
# 才被发现。手动维护的清单总会漏，所以这里直接整目录带过去。
echo "=== 附带许可证 ==="
for f in LICENSE THIRD-PARTY-NOTICES.md; do
    if [ -f "$f" ]; then
        cp "$f" "$STAGE/"
        echo "  $f"
    else
        echo "  ⚠ 缺少 $f（GPL-3.0 分发要求随附）" >&2
    fi
done
if [ -d licenses ]; then
    cp -R licenses "$STAGE/"
    echo "  licenses/ ($(ls licenses | wc -l | tr -d ' ') 个文件)"
else
    echo "  ⚠ 缺少 licenses/ 目录（第三方组件许可证）" >&2
fi
# Steam 库素材与手柄模板。
#
# `steam/grid/` 里是按 AppID 命名的库封面图（用户放进 Steam 的
# userdata/<id>/config/grid/ 就能在库里看到封面），
# `steam/gamepad_template.vdf` 是手柄配置模板。
#
# 实测（第 133 轮）：原来的 release.yml 有 `cp -r steam`，
# 而 package-steamos.sh **没有** —— 两条路径都产不出这些素材，
# 用户在 Steam 库里只能看到一张灰底占位图。
if [ -d steam ]; then
    cp -R steam "$STAGE/"
    echo "  steam/ (gamepad 模板 + $(ls steam/grid 2>/dev/null | wc -l | tr -d ' ') 张库素材)"
else
    echo "  ⚠ 缺少 steam/ 目录（Steam 库素材与手柄模板）" >&2
fi
# 源码获取方式：GPL-3.0 §6 要求能取得对应源码


# 自带 libmpv 与完整依赖闭包。
#
# 为什么必须自带：SteamOS 是不可变系统，不保证装过 mpv；即使装过，
# 每次系统更新也会重置 /usr。让用户自己装依赖在产品上走不通。
#
# 不精简：Steam depot 体积不是硬约束，而「某个库缺失导致特定场景崩」
# 是很贵的一类 bug。约 213MB 的库换来零依赖风险。
echo "=== 收集并内置动态库 ==="
# **必须在容器里收集**。
#
# 组装阶段跑在宿主（macOS）上，而 macOS 既没有 ldd，也没有 Linux 的
# libmpv —— 第一版直接在本机调脚本，结果是「自带库: 0 个」，包照样打出来
# 但里面没有库，装到 Deck 上等于什么都没做。
#
# 容器的镜像里有完整的 libmpv 依赖链，收集出的就是目标平台的库。
if [ ! -f "scripts/collect-mpv-libs.sh" ]; then
    echo "错误：找不到 scripts/collect-mpv-libs.sh" >&2
    exit 1
fi
docker run --rm --platform linux/amd64 \
    -v "$PWD:/src:ro" \
    -v "$PWD/$STAGE:/stage" \
    muvik-linux \
    bash -c 'cd /stage && bash /src/scripts/collect-mpv-libs.sh /stage /stage/yiufplayer'
if [ ! -d "$STAGE/lib" ] || [ -z "$(ls -A "$STAGE/lib" 2>/dev/null)" ]; then
    echo "错误：库收集结果为空，产物无法在目标机运行。" >&2
    exit 1
fi

cat > "$STAGE/run.sh" <<'LAUNCH'
#!/bin/sh
# 启动脚本：把资源路径与动态库路径都固定到本目录。
#
# 两件事都必须在这里做，因为从 Steam 快捷方式启动时工作目录不可控：
#
# 1. 资源路径 —— borealis 把资源路径编译成了相对路径 "./resources/"，
#    程序靠 ResourceLocator 在启动时找资源目录并切换工作目录。
#
# 2. 动态库路径 —— SteamOS 是不可变系统，不保证装过 mpv；
#    即使装过，每次系统更新也会重置 /usr。所以 libmpv 与 FFmpeg
#    整套依赖都在 lib/ 里自带，靠 LD_LIBRARY_PATH 生效。
cd "$(dirname "$0")" || exit 1
export MUVIK_RESOURCES="$PWD/resources"
if [ -d "$PWD/lib" ]; then
    # 放在最前面：包内库优先于系统库，避免跟系统上恰好装过的版本混用
    # （混用的后果是符号版本不匹配，表现为启动即崩）
    export LD_LIBRARY_PATH="$PWD/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
exec ./yiufplayer "$@"
LAUNCH
chmod +x "$STAGE/run.sh"

cat > "$STAGE/README.txt" <<'READMEEOF'
Yiuf Player — SteamOS / Linux 发布包
=====================================

## 首次运行前（二选一）

### A. 直接跑（想先看看能不能起来）
    ./run.sh /path/to/video.mp4

如果报 "error while loading shared libraries"，说明缺运行库，
见下面「系统依赖」。

### B. 装成正式版（推荐）
    # 1. 拷到用户目录
    mkdir -p ~/yiufplayer
    cp -R ./* ~/yiufplayer/

    # 2. 注册到 Steam（在 Desktop Mode 下执行）
    cd ~/yiufplayer
    python3 add_to_steam.py

    # 3. 回到 Gaming Mode，在「非 Steam 游戏」里能找到 Yiuf Player

## 系统依赖：不需要安装任何东西

libmpv 与整套 FFmpeg 依赖（约 213MB）都在本包的 `lib/` 目录里，
`run.sh` 会通过 LD_LIBRARY_PATH 指过去。

**不要按网上教程去装 mpv。** SteamOS 是不可变系统，用 pacman 装的包
会在每次系统更新后被重置；本包不依赖系统里的 mpv。

只有 glibc、libGL、ALSA、X11 这类系统基础设施用系统自带的
（自带它们会导致 ABI 冲突）。

## 媒体库缩略图

本包含视频抽帧能力，影片卡片显示真实截图。

## Steam 库里显示封面（可选）

`steam/` 目录里是 Steam 库封面图与手柄配置模板：

    steam/grid/                4 张封面（poster 600×900 / capsule 920×430 /
                               hero 1920×620 / logo 透明）
    steam/gamepad_template.vdf 手柄配置模板

**封面怎么用** —— 注册快捷方式后，在 Desktop Mode 运行：

    python3 install_steam_grid.py

它从本包的 `steam/grid/` 取那 4 张图，按 Steam 的命名规则写进
`userdata/<账户>/config/grid/`（文件名用**无符号**快捷方式 ID），
库里就能看到封面而不是灰底。

不装也可以：Steam 会显示灰底占位卡片，不影响启动与播放。

## 校验这个包

    ls lib/ | head        # 应该看到 libmpv.so.2 和一堆 libav*/libass*
    ./run.sh              # 不带参数直接启动
    objdump -p yiufplayer | grep NEEDED

## 已知限制（诚实说明）

- **本包是交叉编译产物**：macOS 上用 Debian 容器产出，编译通过、符号完整。
- **已在 Steam Deck 实机验证过一次**（2026-12-13）：Steam 启动、手柄、
  触屏、播放、退出均正常，有 Steam 侧日志佐证。
  但那之后程序有数十处改动，**当前这个构建尚未在实机上重跑**。
  若你遇到问题，很可能正是这些新改动引入的 —— 请把终端输出贴给我们。
- 硬件解码（VAAPI）与休眠唤醒在已有的实机记录里**没有专项验证**。
- 若启动后黑屏或无响应，请把终端输出贴出来；`run.sh` 已把资源路径显式设好。
READMEEOF

# ── 在 README 里追加源码获取说明（GPL-3.0 §6 要求）──
# 必须在 README 生成**之后**做，否则文件还不存在。
cat >> "$STAGE/README.txt" <<'SRCEOF'

## 许可证与源码

本程序以 GNU General Public License v3.0 分发，全文见随包的 `LICENSE`。
第三方组件（libmpv / FFmpeg / borealis / curl / QuickJS 等）的许可证
见 `licenses/` 目录与 `THIRD-PARTY-NOTICES.md`。

**完整源码**（GPL-3.0 §6 要求能取得对应源码）：

    https://github.com/yiuf63/YiufPlayer

本包内 `lib/` 下的动态库来自对应上游项目的发行版，
其许可证原文均在 `licenses/` 中。
SRCEOF
echo "  README.txt 已补源码获取说明"

cp scripts/add_to_steam.py "$STAGE/" 2>/dev/null || true "$STAGE/" 2>/dev/null || true
cp scripts/install_steam_grid.py "$STAGE/" 2>/dev/null || true

echo "=== 4/4 打包 ==="
# 这个包是要送到 Linux 的，所以必须在打包侧就把 macOS 的 extended
# attributes 清干净。三个 flag 各管一件事，缺一不可：
#
#   COPYFILE_DISABLE=1  → 不生成 `._filename` 旁文件（资源目录里出现
#                         `._scroll.json` 这类空文件时，程序按 *.json
#                         遍历会刷一屏 json parse error）
#   --no-xattrs         → 不写入 `LIBARCHIVE.xattr.com.apple.provenance`
#                         这类属性头（实测 font-bold.ttf 带这个属性，
#                         解包时 GNU tar 报 "Ignoring unknown extended
#                         header keyword"，很吵且无意义）
#   --exclude           → 双保险，防止残留在 staging 目录里的垃圾文件
COPYFILE_DISABLE=1 tar --no-xattrs -czf "$TARBALL" -C dist \
    --exclude='._*' --exclude='.DS_Store' "$(basename "$STAGE")"
ls -lh "$TARBALL"
echo
echo "完成。拷到 Steam Deck 后："
echo "  scp $TARBALL deck@steamdeck:~"
echo "  ssh deck@steamdeck 'tar xzf $(basename "$TARBALL") && cd $(basename "$STAGE") && ./run.sh'"
