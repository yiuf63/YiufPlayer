#!/usr/bin/env python3
"""生成 src/utils/pinyin.cpp 的汉字拼音索引表。

开发期一次性工具：需要 pypinyin（pip install pypinyin）
可选：python3 scripts/gen_pinyin_table.py
运行时应用不依赖 pypinyin，只编译生成的静态表。
"""
from pathlib import Path

from pypinyin import Style, pinyin

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "src" / "utils" / "pinyin.cpp"
START, END = 0x4E00, 0xA000


def main() -> int:
    raw, syllables = [], set()
    for cp in range(START, END):
        arr = pinyin(chr(cp), style=Style.NORMAL, heteronym=False, errors="ignore")
        s = arr[0][0].lower() if arr and arr[0] else ""
        if not s or not all("a" <= c <= "z" for c in s):
            s = ""
        raw.append(s)
        if s:
            syllables.add(s)
    syllables = sorted(syllables)
    index = {s: i + 1 for i, s in enumerate(syllables)}
    vals = [index[s] if s else 0 for s in raw]

    lines = [
        "// 自动生成的汉字拼音表（U+4E00..U+9FFF 基本区）。",
        "//",
        "// 数据来源：pypinyin 0.56.0 常见读音（无声调），用于媒体库离线拼音/首字母搜索。",
        "// 由 scripts/gen_pinyin_table.py 生成；只保存「字 → 音节编号」索引，不依赖运行时库、不联网。",
        '#include "utils/pinyin.hpp"',
        "",
        "#include <algorithm>",
        "#include <cctype>",
        "#include <cstdint>",
        "#include <cstddef>",
        "",
        "namespace muvik::pinyin {",
        "namespace {",
        "",
        "constexpr uint32_t kCjkBase = 0x4E00;",
        f"constexpr size_t kCjkCount = {END - START};",
        "",
        "const char* const kSyllables[] = {",
    ]
    for i in range(0, len(syllables), 12):
        lines.append("    " + ", ".join(f'"{s}"' for s in syllables[i:i + 12]) + ",")
    lines += ["};", "", "// 每个基本区汉字对应 kSyllables 的下标（1 起；0 = 无读音/非汉字）。",
              "const uint16_t kPinyinIndex[kCjkCount] = {"]
    for i in range(0, len(vals), 24):
        lines.append("    " + ", ".join(str(v) for v in vals[i:i + 24]) + ",")
    lines.append("};")
    # 保留生成器末尾的查询实现（取现有文件里 `std::string lowerAscii` 之后的内容）
    existing = OUT.read_text(encoding="utf-8") if OUT.exists() else ""
    marker = "\nstd::string lowerAscii(std::string s) {"
    tail = existing[existing.index(marker):] if marker in existing else "\n} // namespace muvik::pinyin\n"
    OUT.write_text("\n".join(lines) + tail, encoding="utf-8")
    print(f"wrote {OUT} ({len(syllables)} syllables, {len(raw)} chars)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
