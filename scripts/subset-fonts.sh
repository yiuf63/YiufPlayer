#!/bin/bash
# 从完整 Noto Sans SC 生成项目用的子集字体。
#
# 为什么需要脚本而不是直接提交结果：
#   子集是 GB2312 范围的，用户实际遇到生僻字时（显示成方块）需要能
#   自己扩充。把过程脚本化，就不用猜当初怎么做的。
#
# 用法：
#   ./scripts/subset-fonts.sh <完整字体目录>
#
# 输入需要 TrueType 轮廓的可变字体 NotoSansSC-VF.ttf
# （https://github.com/googlefonts/noto-cjk 的 Sans/Variable/TTF/Subset/，
#  OFL 1.1 授权）。
#
# ⚠ 不要用 Sans/SubsetOTF/ 下的 .otf —— 那是 CFF 轮廓，
# nanoVG 的 stb_truetype 不认，字会全部画不出来（详见 README-FONTS.md）。

set -e
cd "$(dirname "$0")/.."

SRC="${1:-}"
if [ -z "$SRC" ]; then
    echo "用法: $0 <含 NotoSansSC-*.otf 的目录>"
    echo "下载地址: https://github.com/notofonts/noto-cjk/tree/main/Sans/SubsetOTF/SC"
    exit 1
fi

PY="${PYTHON:-python3}"
command -v "$PY" >/dev/null || { echo "需要 python3"; exit 1; }
"$PY" -c "import fontTools" 2>/dev/null || {
    echo "需要 fontTools：$PY -m pip install fonttools"; exit 1; }

# 1) 生成 GB2312 字符表（不依赖网络：用 Python 内置 codec 枚举）
"$PY" - <<'PYGEN'
chars = []
for hi in range(0xA1, 0xF8):
    for lo in range(0xA1, 0xFF):
        try:
            chars.append(bytes([hi, lo]).decode('gb2312'))
        except Exception:
            pass
open('/tmp/_gb2312_chars.txt', 'w').write(''.join(chars))
print(f"GB2312 字符 {len(chars)} 个")
PYGEN

# 2) 子集化
# 只生成 Bold：界面只用 Regular + Strong 两级，
# Medium 生成了也没有引用，白占 1.7MB
for pair in "Bold:font-bold"; do
    weight="${pair%%:*}"
    out="${pair##*:}"
    inner="$SRC/NotoSansSC-VF.ttf"
    [ -f "$inner" ] || { echo "缺少 $inner"; exit 1; }
    "$PY" - <<PYSUB
import sys
sys.path.insert(0, '')
from fontTools import subset
chars = open('/tmp/_gb2312_chars.txt').read()
ascii_set = ''.join(chr(c) for c in range(0x20, 0x7f))
uni = sorted(set(ord(c) for c in chars + ascii_set))
subset.main([
    "$inner",
    "--output-file=resources/font/$out.otf",
    "--unicodes=" + ",".join(f"U+{c:04X}" for c in uni),
    "--layout-features=*", "--no-hinting", "--desubroutinize",
])
PYSUB
    size=$(du -h "resources/font/$out.otf" | cut -f1)
    echo "  生成 resources/font/$out.otf ($size)"
done

rm -f /tmp/_gb2312_chars.txt
echo "完成"
