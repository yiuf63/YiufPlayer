#!/bin/bash
# 打 TrimUI Smart Pro (tg5040 / aarch64) 发布包。
#
# 为什么需要这个脚本：
#   之前的 aarch64 包是**手工组装**的 —— 没有脚本、没有文档，
#   于是它漏了一整套许可证文件（GPL-3.0 §6 要求随附），
#   而没有任何检查会发现。
#
#   `package-steamos.sh` 那一侧补过同样的洞（第 51 轮）。
#   两条分发路径 = 两处都要有。
#
# 用法：
#   ./scripts/package-trimui.sh
#   BUILD_DIR=build-trimui-aarch64 ./scripts/package-trimui.sh

set -euo pipefail

BUILD_DIR="${BUILD_DIR:-build-trimui}"
STAGE="dist/YiufPlayer"
OUT="dist/yiufplayer-tg5040-aarch64.tar.gz"

echo "=== 1/3 检查产物 ==="
if [ ! -f "$BUILD_DIR/yiufplayer" ]; then
    echo "找不到 $BUILD_DIR/yiufplayer" >&2
    echo "先构建：docker build --platform linux/arm64 -f Dockerfile.trimui -t muvik-trimui ." >&2
    echo "        docker run --rm --platform linux/arm64 -v \"\$PWD:/src\" -w /src muvik-trimui" >&2
    exit 1
fi
file "$BUILD_DIR/yiufplayer" | sed 's/^/    /'

# **校验架构。**
#
# 第 52 轮用本机 macOS 二进制测这个脚本时，把原来 99MB 的 aarch64 包
# 覆盖成了 14MB 的残缺包 —— 因为脚本只检查「文件存在」，不检查
# 它是哪个平台的。`dist/` 不受 git 跟踪，那个包恢复不回来。
#
# 这类错误必须由脚本自己拦住：架构不对时直接退出，不产生任何产物。
if ! file -b "$BUILD_DIR/yiufplayer" | grep -q "ARM aarch64"; then
    echo "错误：$BUILD_DIR/yiufplayer 不是 aarch64 Linux 二进制。" >&2
    echo "      实际：$(file -b "$BUILD_DIR/yiufplayer")" >&2
    echo "      这个包是给 TrimUI (tg5040) 用的，打包错误的架构会得到一个" >&2
    echo "      装上去跑不起来的产物。构建方式见本文件头部的说明。" >&2
    exit 1
fi
echo "  ✓ 架构校验通过（ARM aarch64）"

echo "=== 2/3 组装 ==="
# **必须清空旧的组装目录，否则脚本不是幂等的。**
#
# 实测缺陷（第 124 轮）：下面用 `cat >> "$STAGE/README.txt"` 追加
# 许可证段落。目录若残留自上一次打包，README 就会一遍遍追加 ——
# 实测连续打包 12 次后，包内 README 的「许可证与源码」段落重复了 12 次。
#
# 用户打开包第一眼看到的就是这份 README，重复 12 遍显得极不专业；
# 而且它只在「本机重复打包」时出现，CI 干净环境永远复现不了。
# **清掉历史遗留的解包目录。**
#
# 每次打包都会在 dist/ 下留下一个 ~237MB 的解包目录，只清理当次 STAGE
# 的话它们会一直堆积 —— 实测攒到 1.3GB（6 个历史目录），
# 最终把磁盘占满，`package_check` 直接报
# `[Errno 28] No space left on device`。
#
# 只删目录、不删 tar.gz：产物要留着。
for old in dist/YiufPlayer; do
    [ -d "$old" ] && [ "$old" != "$STAGE" ] && rm -rf "$old"
done
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp "$BUILD_DIR/yiufplayer" "$STAGE/"
ln -sf yiufplayer "$STAGE/muvik"

# 资源

cp -R resources "$STAGE/"
rm -rf "$STAGE/resources/romfs"
# 同 package-steamos.sh：开发辅助的 dotfile 不进产物
find "$STAGE/resources" -name ".gitignore" -delete 2>/dev/null || true

# lib：aarch64 的运行库
#
# **必须在 aarch64 容器里收集**，不能只拷构建目录里现成的。
# 第一版只做了 `cp -R $BUILD_DIR/lib`，而那个目录根本不存在 ——
# 打出来的包只有 14MB（正常约 99MB），装到机器上必然缺库。
# 宿主是 macOS，没有 ldd、也没有 Linux 的 libmpv，只能靠容器。
if [ ! -f "scripts/collect-mpv-libs.sh" ]; then
    echo "错误：找不到 scripts/collect-mpv-libs.sh" >&2
    exit 1
fi
echo "=== 收集 aarch64 依赖 ==="
if ! docker image inspect muvik-trimui >/dev/null 2>&1; then
    echo "镜像 muvik-trimui 不存在，先构建（约 10 分钟）：" >&2
    echo "  docker build --platform linux/arm64 -f Dockerfile.trimui -t muvik-trimui ." >&2
    exit 1
fi
docker run --rm --platform linux/arm64 \
    -v "$PWD:/src:ro" \
    -v "$PWD/$STAGE:/stage" \
    muvik-trimui \
    bash -c 'cd /stage && bash /src/scripts/collect-mpv-libs.sh /stage /stage/yiufplayer'
if [ ! -d "$STAGE/lib" ] || [ -z "$(ls -A "$STAGE/lib" 2>/dev/null)" ]; then
    echo "错误：库收集结果为空，产物无法在目标机运行。" >&2
    exit 1
fi
echo "  自带库: $(ls "$STAGE/lib" | wc -l | tr -d ' ') 个, $(du -sh "$STAGE/lib" | cut -f1)"

# TrimUI 的应用描述与启动脚本
cat > "$STAGE/config.json" <<'JSONEOF'
{
  "label": "Yiuf Player",
  "label.ch.lang": "Yiuf Player",
  "icon": "icon.png",
  "launch": "launch.sh",
  "description": "手柄优先的媒体播放器 (libmpv + Borealis)"
}
JSONEOF
cp "$STAGE/resources/icon/icon.png" "$STAGE/icon.png" 2>/dev/null || \
    cp resources/icon/icon.png "$STAGE/icon.png" 2>/dev/null || true
cp scripts/trimui-launch.sh "$STAGE/launch.sh"
chmod +x "$STAGE/launch.sh"

# ── 许可证（GPL-3.0 §6）──
# 与 package-steamos.sh 同一套要求：GPL 全文 + 第三方许可证 + 源码链接。
echo "=== 附带许可证 ==="
for f in LICENSE THIRD-PARTY-NOTICES.md; do
    if [ -f "$f" ]; then cp "$f" "$STAGE/"; echo "  $f"
    else echo "  ⚠ 缺少 $f（GPL-3.0 分发要求随附）" >&2; fi
done
if [ -d licenses ]; then
    cp -R licenses "$STAGE/"
    echo "  licenses/ ($(ls licenses | wc -l | tr -d ' ') 个文件)"
fi
cat >> "$STAGE/README.txt" <<'SRCEOF'

## 许可证与源码

本程序以 GNU General Public License v3.0 分发，全文见随包的 `LICENSE`。
第三方组件（libmpv / FFmpeg / borealis / curl / QuickJS 等）的许可证
见 `licenses/` 目录与 `THIRD-PARTY-NOTICES.md`。

**完整源码**（GPL-3.0 §6 要求能取得对应源码）：

    https://github.com/yiuf63/YiufPlayer
SRCEOF
echo "  README.txt 已补源码获取说明"

echo "=== 3/3 打包 ==="
COPYFILE_DISABLE=1 tar --no-xattrs -czf "$OUT" -C dist YiufPlayer 2>/dev/null || \
    tar -czf "$OUT" -C dist YiufPlayer
ls -lh "$OUT"
