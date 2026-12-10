#!/usr/bin/env python3
"""守卫生：禁止再调用 borealis 的阻塞式输入实现。

背景（真实事故）：
    borealis 桌面平台的 DesktopImeManager::openForText 实现是
    `std::getline(std::cin, line)`。在 Steam 游戏模式下没有终端可读，
    这一行会**永久阻塞** —— 用户点搜索框，界面直接冻住，只能强制退出。

    项目里曾经有 14 处调用它。只改搜索框那一处是不够的，其余 13 处
    （插件服务器地址、密码、WebDAV 路径、重命名……）同样会冻住。

    Valve 的 Deck Verified 明确要求「任何需要文本输入的场景都必须能
    纯手柄完成，不得卡在桌面输入法」——这是会卡住认证的一项。

所以加这条守卫：出现 `getImeManager()->openForText` 即视为回归。
正确写法是 `muvik::view::openForText`（内部走 EditTextDialog）。

用法：
    python3 scripts/check_no_blocking_ime.py
    退出码 0 = 通过，1 = 发现回归
"""

import pathlib
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
PATTERN = "getImeManager()->openForText"

# 允许出现的白名单：本文件是守卫自身，自然提到这个模式。
# 另外 virtual_keyboard.cpp 的注释里会说明「不要用哪个」，那是文档不是调用。
ALLOW = {
    "scripts/check_no_blocking_ime.py",
}


def main() -> int:
    hits = []
    for sub in ("src", "include"):
        for p in (ROOT / sub).rglob("*"):
            if p.suffix not in (".cpp", ".hpp", ".h", ".mm"):
                continue
            rel = str(p.relative_to(ROOT))
            if rel in ALLOW:
                continue
            try:
                text = p.read_text(encoding="utf-8", errors="ignore")
            except Exception:
                continue
            if PATTERN not in text:
                continue
            for i, line in enumerate(text.split("\n"), 1):
                if PATTERN not in line:
                    continue
                # 跳过注释行。
                #
                # 第一版不区分注释，于是 virtual_keyboard.hpp 里那句
                # 「把 A 换成 B」的说明被误报成调用。守卫误报的代价是
                # 别人会去加白名单，慢慢就失效了 —— 必须精确。
                stripped = line.lstrip()
                if stripped.startswith("//") or stripped.startswith("*") \
                        or stripped.startswith("/*"):
                    continue
                hits.append(f"{rel}:{i}")

    if hits:
        print("✗ 发现阻塞式输入调用（Steam 游戏模式下会永久冻住界面）：")
        for h in hits:
            print(f"    {h}")
        print()
        print("改用 muvik::view::openForText(...)，它走自带的软键盘。")
        print("原因见 src/view/virtual_keyboard.cpp 顶部注释。")
        return 1

    print(f"检查通过（{PATTERN} 无残留）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
