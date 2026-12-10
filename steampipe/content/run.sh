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
