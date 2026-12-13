#!/bin/bash
# 真的把 dist/ 里的发布包跑起来，确认它能在目标平台启动并渲染。
#
# ## 为什么需要
#
# `tests/tools/package_check.py` 验的是「包里有什么」—— 架构、依赖库、
# 许可证、资源。但**内容齐全不等于能运行**：
#
#   · run.sh 设的 LD_LIBRARY_PATH 是否真的能找到 libmpv
#   · 资源定位在「解包到任意目录」后是否仍正确
#   · 动态库 soname 是否与二进制期望的一致
#   · 启动失败时是干净退出还是崩溃
#
# 这些只有实际启动才知道。
#
# ## 为什么用 Xvfb
#
# 容器没有显示服务。Xvfb 提供一个虚拟 X11 显示，
# 让 GLFW 能创建窗口、程序能走完整启动路径并抓帧。
# 渲染走 llvmpipe（软件 GL），慢但不影响「能否启动」的判定。
#
# ## 退出码
#   0 = 通过    1 = 失败    2 = 环境不可用（缺镜像，按 SKIP 处理）

set -uo pipefail

IMAGE="${IMAGE:-yiuf-xvfb:latest}"
TGZ_GLOB="${1:-dist/yiufplayer-steamos-x86_64-*.tar.gz}"

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "镜像 $IMAGE 不存在，构建："
    echo "  docker build --platform linux/amd64 -f Dockerfile.verify -t yiuf-verify ."
    echo "  # 再加 Xvfb，见 docs 或历史提交"
    exit 2
fi

TGZ=$(ls -1 $TGZ_GLOB 2>/dev/null | tail -1)
if [ -z "$TGZ" ]; then
    echo "找不到发布包（$TGZ_GLOB），先打包"
    exit 2
fi

echo "验证：$TGZ"

docker run --rm --platform linux/amd64 \
    -v "$(pwd)/$TGZ:/pkg.tar.gz:ro" \
    "$IMAGE" bash -c '
set -uo pipefail
rm -rf /tmp/pk && mkdir -p /tmp/pk && cd /tmp/pk
tar xzf /pkg.tar.gz
DIR=$(ls -d */ | head -1)
cd "$DIR" || exit 1

FAIL=0
chk() {
    if [ "$2" -eq 0 ]; then printf "  \033[32m✓\033[0m %s\n" "$1"
    else printf "  \033[31m✗\033[0m %s  \033[90m(%s)\033[0m\n" "$1" "${3:-}"; FAIL=1; fi
}

# 默认语言启动
xvfb-run -a --server-args="-screen 0 1280x720x24" \
  env XDG_CONFIG_HOME=/tmp/pk/c1 MUVIK_WINDOW=1280x720 \
      MUVIK_FRAMEGRAB=/tmp/pk/z.ppm MUVIK_FRAMEGRAB_AT_MS=2500 \
      timeout 30 ./run.sh > /tmp/pk/z.log 2>&1
RC=$?
[ $RC -eq 0 ]; chk "启动并干净退出（退出码 0）" $? "rc=$RC"

grep -q "资源目录:" /tmp/pk/z.log
chk "资源定位成功" $? "$(grep -a -m1 "资源目录:" /tmp/pk/z.log || echo 无)"

grep -q "GL Renderer:" /tmp/pk/z.log
chk "创建 GL 上下文" $? "$(grep -a -m1 "GL Renderer:" /tmp/pk/z.log | cut -c1-50 || echo 无)"

[ -s /tmp/pk/z.ppm ]
chk "抓帧有内容" $? "$(stat -c%s /tmp/pk/z.ppm 2>/dev/null || echo 0) 字节"

# 英文启动（验证 locale 同步链路在发布包里也通）
xvfb-run -a --server-args="-screen 0 1280x720x24" \
  env XDG_CONFIG_HOME=/tmp/pk/c2 MUVIK_WINDOW=1280x720 MUVIK_LANG=en-US \
      MUVIK_FRAMEGRAB=/tmp/pk/e.ppm MUVIK_FRAMEGRAB_AT_MS=2500 \
      timeout 30 ./run.sh > /tmp/pk/e.log 2>&1
grep -q "Set app locale: en-US" /tmp/pk/e.log
chk "语言切换在发布包里生效" $? "$(grep -a -m1 "Set app locale" /tmp/pk/e.log || echo 无)"

exit $FAIL
'

RC=$?
exit $RC
