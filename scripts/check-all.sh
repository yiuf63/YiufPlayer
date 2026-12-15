#!/usr/bin/env bash
# ============================================================================
# 全量回归：把所有检查串起来，一条命令跑完。
#
# 为什么需要这个脚本：
#   项目有 6 类检查（单元测试 / 文档一致性 / 头文件完整性 / 资源校验 /
#   UI 端到端 / 发布前清单），分散在不同工具里、CI 只跑了其中 4 个。
#
#   实测教训（第 15 轮）：给程序加了日志落盘这种**全局性改动**之后，
#   只跑了相关的分组测试就以为没问题；实际它让 28 项 UI 检查静默失效
#   （日志不再输出到 stdout）。这类回归只能靠**全量**发现。
#
#   所以：只要动过全局性的东西（日志、主题、输入、启动流程），
#   必须跑这个脚本，不要只跑分组。
#
# 用法：
#   ./scripts/check-all.sh              # 全部
#   ./scripts/check-all.sh --fast       # 跳过耗时的 UI 端到端（约 90 秒那个）
#   ./scripts/check-all.sh --ui         # 只跑 UI 端到端
#
# 退出码：0 = 全过，非 0 = 有失败（失败项在末尾汇总）
# ============================================================================

set -uo pipefail

cd "$(dirname "$0")/.."

FAST=0
ONLY_UI=0
for arg in "$@"; do
    case "$arg" in
        --fast) FAST=1 ;;
        --ui)   ONLY_UI=1 ;;
        *) echo "未知参数: $arg"; exit 2 ;;
    esac
done

# 颜色只在终端里加，重定向到文件时保持纯文本（便于 grep 与 CI 日志）
if [ -t 1 ]; then
    R=$'\033[31m'; G=$'\033[32m'; Y=$'\033[33m'; C=$'\033[36m'; N=$'\033[0m'
else
    R=''; G=''; Y=''; C=''; N=''
fi

FAILED=()
PASSED=()
SKIPPED=()

# 跑一项检查。用法：run_check "名称" 命令...
run_check() {
    local name="$1"; shift
    printf '%s>>> %s%s\n' "$C" "$name" "$N"
    local log
    log=$(mktemp)
    if "$@" >"$log" 2>&1; then
        printf '%s    ✓ 通过%s\n' "$G" "$N"
        PASSED+=("$name")
    else
        local rc=$?
        # 退出码 2 = 环境不可用（如 Xcode 许可未同意），记为跳过而非失败。
        # 否则本地每跑必红，久而久之没人再看这个脚本。
        if [ "$rc" -eq 2 ]; then
            printf '%s    ○ 跳过（环境不可用）%s\n' "$Y" "$N"
            SKIPPED+=("$name（环境不可用）")
            rm -f "$log"
            return 0
        fi
        printf '%s    ✗ 失败（退出码 %d）%s\n' "$R" "$rc" "$N"
        # 失败时把最后 15 行贴出来，不用再去翻日志文件
        sed 's/^/      /' "$log" | tail -15
        FAILED+=("$name")
    fi
    rm -f "$log"
}

skip_check() {
    SKIPPED+=("$1")
    printf '%s>>> %s（跳过：%s）%s\n' "$Y" "$1" "$2" "$N"
}

if [ "$ONLY_UI" -eq 0 ]; then
    # ── 编译 ──
    # 0 警告是硬性要求（第三方头文件已标 SYSTEM，见 CMakeLists）
    run_check "构建（0 警告）" bash -c '
        cmake --build build -j"$(sysctl -n hw.ncpu 2>/dev/null || nproc)" 2>&1 \
            | tee /tmp/checkall_build.log >/dev/null
        w=$(grep -c "warning:" /tmp/checkall_build.log || true)
        e=$(grep -c "error:" /tmp/checkall_build.log || true)
        echo "警告 $w / 错误 $e"
        [ "$w" -eq 0 ] && [ "$e" -eq 0 ]
    '

    # ── 单元测试 ──
    run_check "单元测试" ./tests/run_tests.sh

    # ── 静态检查 ──
    run_check "文档与实现一致性" python3 tests/tools/check_docs.py
    run_check "头文件完整性" python3 scripts/check_includes.py
    # Python 工具自身：语法、SyntaxWarning、finally 里的 return。
    # 上一轮往 verify_ui.py 插检查时缩进多 4 格，整段落进 finally ——
    # Python 只发一条 warning，照跑不误，但 finally 的 return 会吞异常。
    run_check "Python 工具检查" python3 scripts/check_python_syntax.py
    run_check "字体格式" python3 scripts/check_font.py
    run_check "禁止阻塞式输入" python3 scripts/check_no_blocking_ime.py
    # 平台分支守卫：Android 不链接 libcurl，webdav_client 的桩实现
    # 若漏了某个被外部调用的方法，只有 Android 链接才会报错。
    run_check "Android 桩实现完整" python3 scripts/check_android_symbols.py
    # 商店素材：尺寸、产品名、截图不重复。需要 pillow+numpy，
    # 缺依赖时脚本自行返回 2（记为跳过）。
    run_check "商店素材合规" python3 scripts/check_store_assets.py
    # 直接打开 dist/ 的 tar 包看内容 —— release_check 验的是 CMake
    # install 出来的目录树，那是**另一条分发路径**，不是用户拿到的包。
    # dist/ 不存在时报 SKIP（返回 2），不是失败。
    run_check "发布包内容" python3 tests/tools/package_check.py

    # 发布前清单：只在有安装规则可验证时跑
    run_check "发布前清单" python3 tests/tools/release_check.py --dev
fi

# ── UI 端到端（最慢，约 90 秒）──
#
# 解释器不写死路径：原来固定 /tmp/venv_np/bin/python，那个目录被系统
# 清理掉之后这项就永远走「跳过」，而跳过不会让人注意到。
# 现在按顺序找一个真的能 import numpy+PIL 的解释器。
find_py_with_deps() {
    for py in python3 /tmp/venv_np2/bin/python /tmp/venv_np/bin/python \
              "$HOME/.venvs/ui/bin/python"; do
        if command -v "$py" >/dev/null 2>&1 && \
           "$py" -c "import numpy, PIL" >/dev/null 2>&1; then
            echo "$py"
            return 0
        fi
    done
    return 1
}

if [ "$FAST" -eq 0 ] || [ "$ONLY_UI" -eq 1 ]; then
    # 内容齐全 ≠ 能运行。真在 Xvfb 里把包启动一次（两次：中/英），
    # 验证 run.sh 的 LD_LIBRARY_PATH、资源定位、GL 上下文、抓帧、
    # 语言链路。需要 yiuf-xvfb 镜像；没有则返回 2 → SKIP。
    #
    # 放在 --fast 跳过的分组里：它要起两次 GUI，约 15 秒，
    # 属于「打包后跑一次」而非「每次改代码都跑」的检查。
    run_check "发布包可运行" ./scripts/check_package_runs.sh

    if UI_PY=$(find_py_with_deps); then
        # 名称里不写死项数 —— 写死过「109 项」，实际早已是 114，
        # 这种数字一旦过期就会长期误导（没人会去核对）。
        run_check "UI 端到端" "$UI_PY" tests/tools/verify_ui.py
    else
        skip_check "UI 端到端" "缺 numpy/Pillow"
    fi
else
    skip_check "UI 端到端" "--fast"
fi

# ── 汇总 ──
echo
echo "════════════════════════════════════════════════════"
printf '通过 %s%d%s  失败 %s%d%s  跳过 %s%d%s\n' \
    "$G" "${#PASSED[@]}" "$N" "$R" "${#FAILED[@]}" "$N" "$Y" "${#SKIPPED[@]}" "$N"

if [ "${#FAILED[@]}" -gt 0 ]; then
    echo
    printf '%s失败项：%s\n' "$R" "$N"
    for f in "${FAILED[@]}"; do
        printf '  - %s\n' "$f"
    done
    exit 1
fi

if [ "${#SKIPPED[@]}" -gt 0 ]; then
    echo
    printf '%s跳过项（不代表通过）：%s\n' "$Y" "$N"
    for s in "${SKIPPED[@]}"; do
        printf '  - %s\n' "$s"
    done
fi

echo
printf '%s全部通过%s\n' "$G" "$N"
