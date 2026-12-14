#!/bin/sh
# TrimUI Smart Pro / tg5040 启动脚本。
#
# 关键点：
#   1. cd 到自身目录 —— 资源路径是编译期相对路径，工作目录不对会没有文字
#   2. LD_LIBRARY_PATH 指向本包 lib/ —— 本包自带运行库，不依赖固件版本
#   3. XDG_CONFIG_HOME 落到包内 —— SD 卡可能只读，且便于整体备份
#   4. 日志写到 log.txt —— 无终端环境排查只能靠它
# **先 cd 再取 pwd，保证 BIN_PATH 是绝对路径。**
#
# 原来写的是 `BIN_PATH=$(dirname "$0")`，用 `./launch.sh` 调用时
# 得到的是 "."，于是 LD_LIBRARY_PATH / XDG_CONFIG_HOME 都变成相对路径。
# 当前脚本靠后面的 `cd "$BIN_PATH"` 恰好兜住了，但这是**巧合而不是保证**：
# 以后若有人在这两行之间插入其它命令、或改用 `$(cd ... && pwd)` 之类，
# 相对路径就会指向错误的位置（SD 卡上尤其危险 —— 配置会写到别的目录）。
cd "$(dirname "$0")" || exit 1
BIN_PATH="$PWD"
export PATH="/mnt/SDCARD/System/bin:/usr/trimui/bin:$PATH"
export LD_LIBRARY_PATH="$BIN_PATH/lib:/usr/lib64:/lib64:/mnt/SDCARD/System/lib:/usr/trimui/lib:$LD_LIBRARY_PATH"
export XDG_CONFIG_HOME="$BIN_PATH/config"
export MUVIK_RESOURCES="$BIN_PATH/resources"
# SD 卡上固件常把 locale 设成 C，中文文件名会乱码
export LANG="${LANG:-C.UTF-8}"
mkdir -p "$BIN_PATH/config"
if [ -x "./yiufplayer" ]; then
    ./yiufplayer >> log.txt 2>&1
else
    ./muvik >> log.txt 2>&1
fi
sync
