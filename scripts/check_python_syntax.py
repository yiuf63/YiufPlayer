#!/usr/bin/env python3
"""检查 Python 工具脚本自身的三类缺陷。

为什么需要这个脚本（第 210 轮）：

1. **`return` 出现在 `finally` 块里。**
   上一轮往 `verify_ui.py` 插入一段检查时，把整段的缩进多打了 4 个空格 ——
   它落进了 `finally:` 里。Python 只发一条 SyntaxWarning，代码照跑，
   于是没人注意。后果是 `finally` 里的 `return` 会**吞掉异常**
   （异常被丢弃，调用方看不到真实错误），排查会非常困难。
   而且 `finally` 里的 `return` 也会让后面的清理代码结构变得可疑。

2. **SyntaxWarning（非法转义序列等）。**
   `check_docs.py` 的 docstring 里写了 `\\``（想表达反引号）——
   这是非法转义，Python 3.12+ 会升级成 SyntaxError。
   平时只打印一条 warning，很容易被输出淹没。

3. **文件无法解析。** 最基础的一条。

用法：
    python3 scripts/check_python_syntax.py
"""

import ast
import pathlib
import sys
import warnings

ROOT = pathlib.Path(__file__).resolve().parent.parent
TARGETS = []
for pat in ("tests/tools/*.py", "scripts/*.py"):
    TARGETS.extend(sorted(ROOT.glob(pat)))


def check_file(path: pathlib.Path):
    """返回 (ok, [问题描述])。"""
    problems = []
    try:
        src = path.read_text(encoding="utf-8")
    except Exception as exc:                    # noqa: BLE001
        return False, [f"读取失败: {exc}"]

    # ① 语法 + SyntaxWarning
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter("always")
        try:
            tree = ast.parse(src, filename=str(path))
        except SyntaxError as exc:
            return False, [f"语法错误: {exc}"]
    for w in caught:
        if issubclass(w.category, SyntaxWarning):
            problems.append(f"第 {w.lineno} 行 SyntaxWarning: {w.message}")

    # ② finally 里的 return
    for node in ast.walk(tree):
        if isinstance(node, ast.Try) and node.finalbody:
            for stmt in node.finalbody:
                for inner in ast.walk(stmt):
                    if isinstance(inner, ast.Return):
                        problems.append(
                            f"第 {inner.lineno} 行: finally 块里有 return"
                            "（会吞掉异常，且说明缩进可能错了）")
    return not problems, problems


def main():
    # 本脚本自己也在 TARGETS 里（自洽检查）
    files = [p for p in TARGETS]
    bad = 0
    for p in files:
        ok, problems = check_file(p)
        rel = p.relative_to(ROOT)
        if not ok:
            bad += 1
            print(f" ✗ {rel}")
            for msg in problems:
                print(f"     {msg}")
    if bad:
        print(f"Python 工具检查失败：{bad} / {len(files)} 个文件有问题")
        return 1
    print(f"Python 工具检查通过（{len(files)} 个文件：无语法错误、"
          f"无 SyntaxWarning、finally 无 return）")
    return 0


if __name__ == "__main__":
    sys.exit(main())
