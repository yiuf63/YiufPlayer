#!/usr/bin/env bash
# 在 MSYS2 UCRT64 环境中构建 Windows x64 版本。
#
# 用法（在 MSYS2 UCRT64 shell 里）：
#   ./scripts/build-windows.sh
#   MUVIK_WIN_CONSOLE=ON ./scripts/build-windows.sh   # 调试时保留控制台窗口
#   BUILD_DIR=build-win-debug ./scripts/build-windows.sh
#
# 说明：Windows 二进制需在 MSYS2 UCRT64 环境用此脚本现编；
# WebPortal 已接入 WinSock2（CMake 自动链接 ws2_32），其余依赖见 docs/WINDOWS.md。
set -euo pipefail

cd "$(dirname "$0")/.."

BUILD_DIR="${BUILD_DIR:-build-win}"
BUILD_TYPE="${BUILD_TYPE:-Release}"
PREFIX="${UCRT64_PREFIX:-/ucrt64}"
if [ ! -d "$PREFIX" ] && [ -d "C:/msys64/ucrt64" ]; then
    PREFIX="C:/msys64/ucrt64"
fi

if [ -n "${MSYSTEM:-}" ] && [ "$MSYSTEM" != "UCRT64" ]; then
    echo "警告：当前 MSYSTEM=$MSYSTEM，Windows 构建请使用 UCRT64 环境。" >&2
fi

echo "=== 配置（$BUILD_TYPE，前缀 $PREFIX）==="
cmake -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DPLATFORM_DESKTOP=ON \
    -DOPENSSL_ROOT_DIR="${OPENSSL_ROOT_DIR:-$PREFIX}" \
    -DCMAKE_PREFIX_PATH="${CMAKE_PREFIX_PATH:-$PREFIX}" \
    -DMUVIK_WIN_CONSOLE="${MUVIK_WIN_CONSOLE:-OFF}" \
    "$@"

echo "=== 编译 ==="
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
cmake --build "$BUILD_DIR" -j"$JOBS"

echo
echo "完成：$BUILD_DIR/yiufplayer.exe"
echo "运行说明与运行时 DLL 布局见 docs/WINDOWS.md。"
