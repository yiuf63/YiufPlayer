#!/usr/bin/env bash
# ============================================================================
# Muvik 测试运行器
#
# 用法：
#   ./tests/run_tests.sh            # 运行全部单元测试
#   ./tests/run_tests.sh -v         # 显示详细输出
#   ./tests/run_tests.sh parser     # 只运行名字匹配的测试
#
# 设计说明：
#   本项目不依赖 gtest/catch2 等第三方测试框架，测试以独立可执行文件形式存在，
#   由本脚本统一编译并运行。每个测试文件遵循 tests/test_framework.hpp 的约定，
#   失败时以非零退出码返回。
# ============================================================================

set -uo pipefail
cd "$(dirname "$0")/.." || exit 1

ROOT="$(pwd)"
BUILD_DIR="$ROOT/.build-tests"
CXX="${CXX:-c++}"
# 外部追加的 flag（例如 macOS 上指定 -isysroot）。原实现无条件覆盖 CXXFLAGS，
# 传进来会被丢掉 —— 表现为「明明设了 sysroot 还是找不到 <string>」。
EXTRA_CXXFLAGS="${CXXFLAGS:-}"
# **内存安全检查开关。**
#
# 不能直接用 `CXXFLAGS=...` 传 sanitizer —— 上面那段 macOS 回退逻辑要求
# `EXTRA_CXXFLAGS` 为空，一旦设置就跳过回退，在未同意 Xcode 许可的机器上
# 会直接报「You have not agreed to the Xcode license agreements」，
# 而这条报文**不以 error: 开头**，看起来像编译通过。
#
# 所以单独开一个变量，在回退逻辑之后再拼接：
#   MUVIK_TEST_SANITIZE=1 ./tests/run_tests.sh
SANITIZE_FLAGS=""
if [ -n "${MUVIK_TEST_SANITIZE:-}" ]; then
    SANITIZE_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
    echo -e "\033[36m>>> ASan + UBSan 已启用\033[0m"
fi

CXXFLAGS="-std=c++17 -I$ROOT/include -I$ROOT/tests -isystem $ROOT/external/borealis/library/include/borealis/extern -O1 $EXTRA_CXXFLAGS"

# macOS：若系统 clang 因 Xcode 许可协议不可用，自动退到 CommandLineTools
# 并显式给出 sysroot。
#
# 为什么需要这段：`/usr/bin/clang++` 与 `/usr/bin/make` 在未同意 Xcode
# 许可时都会直接报错退出，而报错**不以 "error:" 开头** ——
# 用 `| grep -c error:` 判成功会得到 0，看起来像构建通过了。
# 实测因此用旧二进制测了一整轮，结论全错。
if [ "$(uname)" = "Darwin" ] && [ -z "$EXTRA_CXXFLAGS" ]; then
    CLT="/Library/Developer/CommandLineTools"
    if [ -x "$CLT/usr/bin/clang++" ] && [ -d "$CLT/SDKs" ]; then
        SDK="$CLT/SDKs/MacOSX.sdk"
        if [ -d "$SDK" ]; then
            CXX="$CLT/usr/bin/clang++"
            CXXFLAGS="$CXXFLAGS -isysroot $SDK"
        fi
    fi
fi

# sanitizer 必须在平台 flag 之后拼接，否则会被 CXXFLAGS 的重新赋值覆盖
if [ -n "$SANITIZE_FLAGS" ]; then
    CXXFLAGS="$CXXFLAGS $SANITIZE_FLAGS"
fi
FILTER=""
VERBOSE=0

while [ $# -gt 0 ]; do
    case "$1" in
        -v|--verbose) VERBOSE=1 ;;
        -*) echo "未知选项: $1"; exit 1 ;;
        *)  FILTER="$1" ;;
    esac
    shift
done

mkdir -p "$BUILD_DIR"

# 需要额外源文件与链接参数的测试在此登记
# 格式: 名称|源文件|附加源文件|额外编译参数
# 需要 fmt / borealis 头文件的测试单独处理
BOREALIS_INC="-I$ROOT/external/borealis/library/include -isystem $ROOT/external/borealis/library/include/borealis/extern -I$ROOT/external/borealis/library/include/borealis/extern/nanovg -I$ROOT/external/borealis/library/lib/extern/fmt/include -I$ROOT/external/borealis/library/lib/extern/tweeny/include -I$ROOT/external/borealis/library/lib/extern/yoga/yoga"
QUICKJS_INC="-I$ROOT/external/quickjs"
# 静态库可能位于多个构建目录。**必须都找一遍。**
#
# 原来只查 $ROOT/build —— 本地开发用 `cmake -B build` 所以恰好能过，
# 而 CI 用 `cmake -B build-linux`，于是 FMT_LIB / QUICKJS_LIB 为空，
# 测试链接失败：
#   undefined reference to `fmt::v12::report_error(char const*)'
#   undefined reference to `curl_global_init'  （另一处，见下面 CURL_LIBS）
#
# CI 上「主程序构建成功、单元测试编译失败」的割裂现象就来自这里。
# **选库前必须验架构，不能只看文件在不在。**
#
# 实测（第 110 轮）：容器里同时存在 `build/quickjs/libquickjs.a`（macOS
# 构建的）和 `build-linux/quickjs/libquickjs.a`（Linux 的）。原实现优先
# 查 `build`，于是 Linux 上链接了 Mach-O 归档：
#   undefined reference to `JS_Eval`（8 个符号一个都没有）
# 而 fmt 的报错只是排队噪声，会把人引到错误方向。
#
# 判定办法：用 `nm` 看该归档在当前平台能否解析出符号。能查到才算可用。
_lib_usable() {
    local f="$1"
    [ -f "$f" ] || return 1
    # macOS 上分不清 `nm` 该用哪个：Xcode 许可未同意时系统的
    # `/usr/bin/nm` 会静默失败（输出为空），而 CLT 的版本可用。
    # 上面 CLT 回退只改了 $CXX，没管 $NM —— 补上。
    local NM_BIN="${NM:-nm}"
    if [ "$(uname)" = "Darwin" ] && [ -x "/Library/Developer/CommandLineTools/usr/bin/nm" ]; then
        NM_BIN="/Library/Developer/CommandLineTools/usr/bin/nm"
    fi
    # 只认 ar 归档（前 7 字节固定是 `!<arch>`）
    [ "$(head -c 7 "$f" 2>/dev/null)" = "!<arch>" ] || return 1
    # **nm 能在当前平台解析出已定义符号**才算可用。
    # macOS 的 Mach-O 归档在 Linux 上会报 "file format not recognized"，
    # 一个符号都读不出来 —— 这正是要拦掉的情况。
    # **不能写 `nm ... | grep -q`。**
    #
    # 脚本开了 `set -o pipefail`：`grep -q` 找到第一处就退出，
    # 从而给 `nm` 一个 SIGPIPE，管道的退出码变成 141 ——
    # 于是这个函数恒定返回 1，`_find_lib` 恒返回空，
    # FMT_LIB / QUICKJS_LIB 全为空，4 个插件测试链接失败。
    #
    # 实测：不带 pipefail 时正常、带 pipefail 时恒空。改用临时变量，
    # 先拿完整 nm 输出再匹配，避免管道提前关闭。
    local syms
    syms="$("$NM_BIN" "$f" 2>/dev/null)" || return 1
    case "$syms" in
        *" T "*|*" D "*|*" B "*|*" R "*) return 0 ;;
    esac
    return 1
}

_find_lib() {
    for d in "$ROOT/build" "$ROOT/build-linux" "$ROOT/build-steamos" \
             "$ROOT/build-trimui" "$ROOT/.build-tests"; do
        for f in "$d"/$1; do
            if _lib_usable "$f"; then
                echo "$f"
                return
            fi
        done
    done
}
FMT_LIB="$(_find_lib 'borealis/lib/extern/fmt/libfmt.a')"
[ -z "$FMT_LIB" ] && FMT_LIB="$(_find_lib 'libfmt.a')"
QUICKJS_LIB="$(_find_lib 'quickjs/libquickjs.a')"
[ -z "$QUICKJS_LIB" ] && QUICKJS_LIB="$(_find_lib 'libquickjs.a')"

PLUGIN_SRCS="src/utils/atomic_file.cpp src/plugin/plugin_manager.cpp src/plugin/plugin_config_store.cpp src/plugin/js_plugin.cpp src/plugin/js_runtime.cpp src/utils/crypto_utils.cpp src/utils/app_paths.cpp src/utils/media_name_parser.cpp src/utils/network_utils.cpp src/utils/url_redact.cpp"
# curl 链接参数：优先 pkg-config，失败时退回 -lcurl。
#
# 为什么需要兜底：`$(pkg-config --libs libcurl)` 失败时**静默返回空串**，
# 于是 plugin_manager.cpp 的 curl_* 符号在链接期全部 undefined：
#   undefined reference to `curl_global_init' / `curl_easy_init' ...
# 而主程序那边走的是 CMake 的 FindCURL，两者互不影响 —— 所以会出现
# 「主程序构建成功、单元测试编译失败」这种割裂现象。
#
# 实测：GitHub 的 ubuntu-24.04 runner 上就这样红过一次。
# tinyxml2：webdav_client.cpp 用 tinyxml2 解析 PROPFIND 响应。
# 主程序随 borealis 链接（external/borealis/library/CMakeLists.txt），
# 单元测试单独编译该源文件时需要显式把 tinyxml2 的源码与头文件加进来。
TINYXML2_INC="-I$ROOT/external/borealis/library/include/borealis/extern/tinyxml2"
TINYXML2_SRC="$ROOT/external/borealis/library/lib/extern/tinyxml2/tinyxml2.cpp"

CURL_LIBS="$(pkg-config --libs libcurl 2>/dev/null)"
if [ -z "$CURL_LIBS" ]; then
    # pkg-config 没给出来（缺 .pc 或没装 pkg-config），退回裸库名。
    CURL_LIBS="-lcurl"
fi
PLUGIN_FLAGS="$BOREALIS_INC $QUICKJS_INC $FMT_LIB $QUICKJS_LIB $CURL_LIBS -ldl -lpthread"

TESTS=(
    "app_paths|tests/unit/test_app_paths.cpp|src/utils/app_paths.cpp|"
    "ab_loop|tests/unit/test_ab_loop.cpp|src/utils/ab_loop.cpp|"
    "resume_hero|tests/unit/test_resume_hero.cpp|src/utils/resume_labels.cpp src/utils/i18n.cpp src/utils/app_paths.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|$BOREALIS_INC -DTESTING_WITHOUT_BOREALIS"
    "pixel_format|tests/unit/test_pixel_format.cpp|src/utils/pixel_format.cpp|"
    "sleep_timer|tests/unit/test_sleep_timer.cpp|src/utils/sleep_timer.cpp|"
    "subtitle_style|tests/unit/test_subtitle_style.cpp|src/utils/subtitle_style.cpp src/utils/ui_settings.cpp src/utils/app_paths.cpp src/utils/atomic_file.cpp|"
    "ui_settings|tests/unit/test_ui_settings.cpp|src/utils/ui_settings.cpp src/utils/atomic_file.cpp|src/utils/app_paths.cpp|"
    "atomic_file|tests/unit/test_atomic_file.cpp|src/utils/atomic_file.cpp|"
    "task_cancel|tests/unit/test_task_cancel.cpp||"
    "series_detector|tests/unit/test_series_detector.cpp|src/model/series_detector.cpp src/model/metadata_store.cpp src/utils/playback_history.cpp src/utils/url_redact.cpp src/utils/app_paths.cpp src/utils/atomic_file.cpp|"
    "media_name_parser|tests/unit/test_media_name_parser.cpp|src/utils/media_name_parser.cpp src/utils/video_probe.cpp|"
    "scene_tile|tests/unit/test_scene_tile.cpp||$BOREALIS_INC"
    "setup_selection|tests/unit/test_setup_selection.cpp||"
    "scraper_binding|tests/unit/test_scraper_binding.cpp|src/model/scraper_binding.cpp src/utils/app_paths.cpp src/utils/atomic_file.cpp|"
    "nfo_parser|tests/unit/test_nfo_parser.cpp|src/model/nfo_parser.cpp|"
    "font_scale|tests/unit/test_font_scale.cpp|src/utils/font_scale.cpp src/utils/ui_settings.cpp src/ui/design.cpp src/theme/muvik_theme.cpp src/utils/app_paths.cpp src/utils/resource_locator.cpp src/utils/i18n.cpp src/utils/atomic_file.cpp|$BOREALIS_INC -DTESTING_WITHOUT_BOREALIS"
    "library_view_options|tests/unit/test_library_view_options.cpp|src/model/library_view_options.cpp src/utils/pinyin.cpp src/utils/playback_history.cpp src/utils/url_redact.cpp src/utils/app_paths.cpp src/utils/i18n.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|-DTESTING_WITHOUT_BOREALIS"
    "metadata_store|tests/unit/test_metadata_store.cpp|src/model/metadata_store.cpp src/utils/atomic_file.cpp src/utils/app_paths.cpp|"
    "media_library|tests/unit/test_media_library.cpp|src/model/media_library.cpp src/utils/scanner.cpp src/utils/app_paths.cpp src/utils/i18n.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|-DTESTING_WITHOUT_BOREALIS"
    "concurrency|tests/unit/test_concurrency.cpp|src/model/media_library.cpp src/model/metadata_store.cpp src/utils/scanner.cpp src/utils/app_paths.cpp src/utils/playback_history.cpp src/utils/url_redact.cpp src/utils/i18n.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|-lpthread -DTESTING_WITHOUT_BOREALIS"
    "crash_log|tests/unit/test_crash_log.cpp|src/utils/crash_log.cpp src/utils/app_paths.cpp|-DTESTING_WITHOUT_BOREALIS"
    "plugin_config|tests/unit/test_plugin_config.cpp|src/plugin/plugin_config_store.cpp src/utils/atomic_file.cpp src/utils/app_paths.cpp|"
    "playback_history|tests/unit/test_playback_history.cpp|src/utils/playback_history.cpp src/utils/url_redact.cpp src/utils/app_paths.cpp src/utils/atomic_file.cpp|"
    "display_mode|tests/unit/test_display_mode.cpp|src/utils/display_mode.cpp src/utils/app_paths.cpp src/utils/i18n.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|-DTESTING_WITHOUT_BOREALIS"
    "pc_input|tests/unit/test_pc_input.cpp|src/utils/pc_input.cpp|$BOREALIS_INC -DTESTING_WITHOUT_BOREALIS"
    "keyboard_layout|tests/unit/test_keyboard_layout.cpp||$BOREALIS_INC"
    "input_settings|tests/unit/test_input_settings.cpp|src/utils/input_settings.cpp src/utils/app_paths.cpp src/utils/atomic_file.cpp|-DTESTING_WITHOUT_BOREALIS"
    "keymap|tests/unit/test_keymap.cpp|src/utils/keymap.cpp src/utils/input_settings.cpp src/utils/app_paths.cpp src/utils/resource_locator.cpp src/utils/i18n.cpp src/utils/atomic_file.cpp|-DTESTING_WITHOUT_BOREALIS"
    "i18n|tests/unit/test_i18n.cpp|src/utils/i18n.cpp src/utils/app_paths.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|$BOREALIS_INC -DTESTING_WITHOUT_BOREALIS"
    "theme|tests/unit/test_theme.cpp|src/theme/muvik_theme.cpp src/ui/design.cpp src/utils/app_paths.cpp src/utils/i18n.cpp src/utils/resource_locator.cpp src/utils/atomic_file.cpp|$BOREALIS_INC -DTESTING_WITHOUT_BOREALIS"
    "workshop_dlc|tests/unit/test_workshop_dlc.cpp|$PLUGIN_SRCS|$PLUGIN_FLAGS"
    "scraper|tests/unit/test_scraper.cpp|$PLUGIN_SRCS|$PLUGIN_FLAGS"
    "js_plugin|tests/unit/test_js_plugin.cpp|$PLUGIN_SRCS|$PLUGIN_FLAGS"
    "network_source|tests/unit/test_network_source.cpp|src/model/network_source.cpp src/utils/webdav_client.cpp src/utils/url_redact.cpp src/utils/crypto_utils.cpp src/utils/app_paths.cpp $TINYXML2_SRC src/utils/atomic_file.cpp|$BOREALIS_INC $TINYXML2_INC $CURL_LIBS -DTESTING_WITHOUT_BOREALIS"
)

PASS=0
FAIL=0
FAILED_NAMES=()

# ── 并行预编译 ──
#
# 每个测试都是独立编译一个二进制，25 个串行编译约 110 秒，
# 占了 check-all 一半以上的时间。先并行编译再串行执行，
# 总时长降到约 30 秒。
#
# 执行必须串行：测试之间有共享环境变量（MUVIK_TEST_DAV 等），
# 并行跑会互相干扰。
compile_one() {
    local entry="$1"
    local name src extra flags
    IFS='|' read -r name src extra flags <<< "$entry"
    if [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]]; then
        return 0
    fi
    local out="$BUILD_DIR/$name"
    # **先删旧产物再编译。**
    #
    # 不删的话编译失败时上一轮的二进制还在，后面「产物存在」的检查
    # 会放行，然后运行的是**过期的旧版本** —— 实测注入一行语法错误，
    # 仍然显示「通过 1 失败 0」。
    rm -f "$out"
    # **库必须放在源文件之后** —— GNU ld 按出现顺序解析未定义符号，
    # 库在前时后面源文件引入的符号无法解析（macOS 的 ld64 更宽容，
    # 所以这个问题只在 Linux 上暴露）。
    $CXX $CXXFLAGS -o "$out" "$src" $extra $flags 2>"$BUILD_DIR/$name.err"
}
export -f compile_one
export CXX CXXFLAGS BUILD_DIR FILTER

JOBS=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)
printf "\033[90m>>> 并行编译 %d 个测试（%d 线程）\033[0m\n" "${#TESTS[@]}" "$JOBS"
# **不要用 `xargs -I{}` 并行编译。**
#
# `-I` 会把每个条目替换进命令行并加引号，条目一长就撞上
# `xargs: command line cannot be assembled, too long` ——
# 而且是**静默跳过**那条，测试会无故报「编译失败（无错误输出）」。
# 实测：font_scale 那行加上 ui_settings.cpp 后就有 257 字符，
# 在 macOS 上只是偶发，CI 的 Linux 上稳定失败。
#
# 改成后台进程 + 限流，命令行长度只受单个条目影响。
_compile_all() {
    local running=0
    for entry in "${TESTS[@]}"; do
        compile_one "$entry" &
        running=$((running + 1))
        if [ "$running" -ge "$JOBS" ]; then
            wait -n 2>/dev/null || wait
            running=$((running - 1))
        fi
    done
    wait
}
_compile_all

for entry in "${TESTS[@]}"; do
    IFS='|' read -r name src extra flags <<< "$entry"
    if [ -n "$FILTER" ] && [[ "$name" != *"$FILTER"* ]]; then
        continue
    fi

    out="$BUILD_DIR/$name"
    # 编译已在前面的并行阶段完成，这里只确认产物在
    if [ ! -x "$out" ]; then
        printf "\033[31m>>> %s 编译失败\033[0m\n" "$name"
        # 打印实际编译错误 —— 只说「产物缺失」会让人以为是配置问题
        if [ -s "$BUILD_DIR/$name.err" ]; then
            sed 's/^/    /' "$BUILD_DIR/$name.err" | head -15
        else
            echo "    （无错误输出，检查 .build-tests/$name.err）"
        fi
        FAIL=$((FAIL+1)); FAILED_NAMES+=("$name(编译)")
        continue
    fi
    printf "\033[36m>>> 运行 %s\033[0m\n" "$name"
    echo "$out" >/dev/null
    # scraper 与 network_source 测试若存在本地 WebDAV 服务则自动启用其浏览用例
    export MUVIK_TEST_DAV=""
    export MUVIK_TEST_DAV_TLS=""
    if ([ "$name" = "scraper" ] || [ "$name" = "network_source" ]) && [ -f "$ROOT/tests/tools/dav_test_server.py" ]; then
        DAVROOT=$(mktemp -d)
        mkdir -p "$DAVROOT/电影" && : > "$DAVROOT/电影/sample.mp4"
        python3 "$ROOT/tests/tools/dav_test_server.py" "$DAVROOT" 18099 u p >/dev/null 2>&1 &
        DAV_PID=$!
        # **自签名 HTTPS 服务**：验证客户端默认校验证书（第 196 轮）。
        # 证书由 openssl 现场生成，只剩 1 天有效期 —— 测试只跑一次，够用。
        DAVTLS_PID=""
        DAVTLS_DIR=""
        if command -v openssl >/dev/null 2>&1; then
            DAVTLS_DIR=$(mktemp -d)
            if openssl req -x509 -newkey rsa:2048 -keyout "$DAVTLS_DIR/key.pem" \
                 -out "$DAVTLS_DIR/cert.pem" -days 1 -nodes \
                 -subj "/CN=localhost" >/dev/null 2>&1; then
                python3 "$ROOT/tests/tools/dav_test_server.py" "$DAVROOT" 18098 u p \
                    --tls "$DAVTLS_DIR/cert.pem" "$DAVTLS_DIR/key.pem" >/dev/null 2>&1 &
                DAVTLS_PID=$!
            fi
        fi
        sleep 1
        if curl -s -o /dev/null -X PROPFIND -H "Depth: 1" -u u:p http://127.0.0.1:18099/ 2>/dev/null; then
            export MUVIK_TEST_DAV="http://127.0.0.1:18099/"
        fi
        # HTTPS 用 -k：证书是自签的，这里只验证服务活着
        if curl -sk -o /dev/null -X PROPFIND -H "Depth: 1" -u u:p https://127.0.0.1:18098/ 2>/dev/null; then
            export MUVIK_TEST_DAV_TLS="https://127.0.0.1:18098/"
        fi
    fi

    if [ "$VERBOSE" -eq 1 ]; then
        "$out"; rc=$?
    else
        "$out" >"$BUILD_DIR/$name.log" 2>&1; rc=$?
    fi
    if [ -n "${DAV_PID:-}" ]; then
        kill "$DAV_PID" 2>/dev/null; wait "$DAV_PID" 2>/dev/null
        rm -rf "$DAVROOT" 2>/dev/null
        DAV_PID=""
    fi
    if [ -n "${DAVTLS_PID:-}" ]; then
        kill "$DAVTLS_PID" 2>/dev/null; wait "$DAVTLS_PID" 2>/dev/null
        DAVTLS_PID=""
    fi
    if [ -n "${DAVTLS_DIR:-}" ]; then
        rm -rf "$DAVTLS_DIR" 2>/dev/null
        DAVTLS_DIR=""
    fi

    if [ $rc -eq 0 ]; then
        PASS=$((PASS+1))
        printf "\033[32m    通过\033[0m\n"
    else
        FAIL=$((FAIL+1)); FAILED_NAMES+=("$name")
        printf "\033[31m    失败\033[0m\n"
        [ "$VERBOSE" -eq 0 ] && grep -E "FAIL|RESULT" "$BUILD_DIR/$name.log" | head -10 | sed 's/^/    /'
    fi
done

# 需要 fmt 的安装器测试（独立编译，避免污染主流程）
if [ -z "$FILTER" ] || [[ "plugin_installer" == *"$FILTER"* ]]; then
    printf "\033[36m>>> 编译 plugin_installer\033[0m\n"
    out="$BUILD_DIR/plugin_installer"
    if $CXX $CXXFLAGS $BOREALIS_INC -o "$out" \
        tests/unit/test_plugin_installer.cpp \
        src/plugin/plugin_installer.cpp $PLUGIN_SRCS \
        $PLUGIN_FLAGS \
        2>"$BUILD_DIR/plugin_installer.err"; then
        if [ "$VERBOSE" -eq 1 ]; then
            "$out" | grep -v INFO; rc=${PIPESTATUS[0]}
        else
            "$out" >"$BUILD_DIR/plugin_installer.log" 2>&1; rc=$?
        fi
        if [ $rc -eq 0 ]; then
            PASS=$((PASS+1)); printf "\033[32m    通过\033[0m\n"
        else
            FAIL=$((FAIL+1)); FAILED_NAMES+=("plugin_installer")
            printf "\033[31m    失败\033[0m\n"
            [ "$VERBOSE" -eq 0 ] && grep -E "FAIL|RESULT" "$BUILD_DIR/plugin_installer.log" | head -10 | sed 's/^/    /'
        fi
    else
        FAIL=$((FAIL+1)); FAILED_NAMES+=("plugin_installer(编译)")
        printf "\033[31m    编译失败\033[0m\n"
        sed 's/^/    /' "$BUILD_DIR/plugin_installer.err" | head -15
    fi
fi

echo
echo "============================================================"
printf " 通过: \033[32m%d\033[0m   失败: " "$PASS"
if [ "$FAIL" -eq 0 ]; then
    printf "\033[32m0\033[0m\n"
else
    printf "\033[31m%d\033[0m\n" "$FAIL"
fi
if [ "$FAIL" -ne 0 ]; then
    printf " 失败项: %s\n" "${FAILED_NAMES[*]}"
fi
echo "============================================================"

[ "$FAIL" -eq 0 ] || exit 1
