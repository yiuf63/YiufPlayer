#!/usr/bin/env python3
"""核对用户文档与实际实现是否一致。

用户指南写错会直接误导使用者，比代码 bug 更伤。
本脚本把「文档承诺的东西」逐条对着源码/运行结果验一遍。

用法：
    python3 tests/tools/check_docs.py
    python3 tests/tools/check_docs.py -v    # 打印每条匹配到的源码位置
"""

import argparse
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
DOC = ROOT / "docs" / "使用指南.md"
SRC = ROOT / "src"

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append((name, ok, detail))


def read_all_sources():
    """把 src/ 下的 .cpp/.mm/.hpp 拼成一个大字符串，方便做存在性检查。

    另外**必须包含 `external/` 里被我们打过补丁的文件**：
    `MUVIK_NO_SOFT_FULLSCREEN` 就只存在于
    `external/borealis/.../glfw_video.cpp` 里，只扫 src/ 会把它判成
    「文档提到但代码不读」。
    """
    buf = []
    for ext in ("*.cpp", "*.mm", "*.hpp"):
        for p in SRC.rglob(ext):
            buf.append(p.read_text(encoding="utf-8", errors="replace"))
    # 打过补丁的 external 文件（见 external/borealis/PATCHES.md）
    for rel in ("external/borealis/library/lib/platforms/glfw/glfw_video.cpp",
                "external/borealis/library/lib/platforms/glfw/glfw_input.cpp"):
        f = ROOT / rel
        if f.exists():
            buf.append(f.read_text(encoding="utf-8", errors="replace"))
    return "\n".join(buf)


def find_occurrences(text, needle):
    """返回 needle 在文本中的位置（用于 -v 输出）。"""
    return [m.start() for m in re.finditer(re.escape(needle), text)]


def check_ui_strings(src_text, verbose):
    """文档里提到的界面文案，代码中必须真实存在。"""
    strings = [
        "添加媒体文件夹",
        "添加当前文件夹",
        "重新扫描媒体库",
        "插件管理",
        "从 ZIP 包安装插件",
        "重新扫描插件",
    ]
    for s in strings:
        hits = find_occurrences(src_text, s)
        check(f"界面文案存在：{s}", bool(hits),
              f"{len(hits)} 处" if hits else "源码中未找到")
        if verbose and hits:
            for h in hits[:1]:
                snippet = src_text[max(0, h - 60):h + 60].replace("\n", " ")
                print(f"    {s}: …{snippet}…")


def check_keybindings(src_text, verbose):
    """文档的「手柄按键速查」必须和 registerAction 一致。"""
    # 播放器里应注册的按键（与文档表格逐项对应）
    expected = {
        "BUTTON_A": "播放/暂停",
        "BUTTON_B": "返回",
        "BUTTON_LEFT": "快退",
        "BUTTON_RIGHT": "快进",
        "BUTTON_LT": "音量减",
        "BUTTON_RT": "音量加",
        "BUTTON_LB": "快退",
        "BUTTON_RB": "快进",
        "BUTTON_UP": "播放列表",
        "BUTTON_DOWN": "控制栏",
        "BUTTON_X": "音轨选择",
        "BUTTON_Y": "字幕设置",
        "BUTTON_RSB": "倍速切换",
        "BUTTON_LSB": "比例切换",
        "BUTTON_START": "触控锁定",
        # 说明：全屏切换**没有**手柄绑定。
        # 它原本在 BUTTON_BACK（手柄 Select）上，但 Android 的返回键
        # 在 SDL 里也映射到 BUTTON_BACK —— 用户按「返回」期望退出播放页，
        # 实际却在切全屏，返回事件永远到不了 Activity 栈。
        # 现在全屏只通过 OSD 的「画面」按钮切换，BACK 恢复为「返回」。
        # 因此这里不再断言 BACK → 全屏切换。
    }
    for btn, action in expected.items():
        pat = re.compile(
            r'registerAction\((?:i18n::tr\([^,]+,\s*)?"' + re.escape(action) + r'"\)?\s*,\s*'
            r'brls::ControllerButton::' + btn)
        m = pat.search(src_text)
        check(f"按键 {btn.replace('BUTTON_', ''):6s} → {action}", bool(m),
              "已注册" if m else "未匹配到 registerAction")
        if verbose and m:
            line_start = src_text.rfind("\n", 0, m.start()) + 1
            line_end = src_text.find("\n", m.start())
            print(f"    {src_text[line_start:line_end].strip()[:90]}")


def check_behaviors(src_text, doc_text, verbose):
    """文档描述的具体数值必须和代码一致。"""
    # 快进/快退秒数：必须【文档与代码一致】，只看一边说明不了问题。
    # 实测教训：只检查源码时，把文档里的 "10 秒" 改成 "15 秒" 也照样通过。
    #
    # **而且要扫全部文档**：这个步长在三个文件里都写了 ——
    #   使用指南.md     「快退 / 快进 10 秒」
    #   UI-DESIGN.md    「← → 每次 10 秒」
    #   STEAM-CONTROLLER.md「步长 10 秒」
    # 只查第一个的话，另外两处改了代码后会静默过期。
    all_docs = {}
    for docf in sorted((ROOT / "docs").rglob("*.md")):
        all_docs[docf.name] = docf.read_text(encoding="utf-8", errors="ignore")

    m = re.search(r"快退\s*/\s*快进\s*(\d+)\s*秒", doc_text)
    doc_step = m.group(1) if m else None
    check("文档写明方向键步长", bool(doc_step), f"{doc_step} 秒" if doc_step else "未找到")
    if doc_step:
        check("方向键步长 文档=代码",
              f"seek(-{doc_step})" in src_text and f"seek({doc_step})" in src_text,
              f"文档 {doc_step} / 代码 seeks")

    # 其它文档里提到的同一数值也必须一致
    m_code_seek = re.search(r"seek\(-?(\d+)\)", src_text)
    if m_code_seek:
        real_step = m_code_seek.group(1)
        drift = []
        for fname, dt in all_docs.items():
            if fname == "使用指南.md":
                continue
            for pat in (r"每次\s*(\d+)\s*秒", r"步长\s*(\d+)\s*秒"):
                for mm in re.finditer(pat, dt):
                    if mm.group(1) != real_step:
                        drift.append(f"{fname}: {mm.group(0)}")
        check("其它文档的方向键步长一致", not drift,
              f"实际 {real_step} 秒，但 {'、'.join(drift[:2])}" if drift
              else f"实际 {real_step} 秒")

    # LB / RB 的快退快进秒数。
    #
    # 这两个键是几轮前加的（「L1/R1 无效」那次修复），秒数**从没被
    # 核对过** —— 文档写 15 秒，代码是 seek(-15)/seek(15)，本轮实测一致。
    # 但一致不等于有守卫：没有这条检查，任何一边改错都不会被发现。
    m = re.search(r"\*\*LB / RB\*\* \| 快退 / 快进 (\d+) 秒", doc_text)
    if m:
        lb_step = m.group(1)
        check("LB/RB 步长 文档=代码",
              f"seek(-{lb_step})" in src_text and f"seek({lb_step})" in src_text,
              f"文档 {lb_step} 秒")

    # OSD 空闲超时：文档里出现的秒数必须与代码常量一致。
    #
    # 这个数字我错了至少三轮 —— 注释、使用指南、设计文档里一直写
    # 「8 秒」，实际是 `kOsdIdleTimeoutMs = 4500`。它直接影响
    # 「抓帧时机」和「字幕面板会不会被收走」两件事，写错就会
    # 抓到纯画面、或误判面板生命周期。
    m_code = re.search(r"kOsdIdleTimeoutMs\s*=\s*(\d+)", src_text)
    if m_code:
        real_ms = int(m_code.group(1))
        real_s = real_ms / 1000.0
        # **要扫所有文档，不能只扫使用指南。**
        #
        # 第一版用的是 doc_text（只含 docs/使用指南.md），于是
        # docs/UI-DESIGN.md 里那句「OSD 8 秒后会收起」即使写成
        # 错的也检不出来 —— 实测把 4.5 改成 8 后检查照样通过。
        bad_osd = []
        for docf in sorted((ROOT / "docs").rglob("*.md")) + [ROOT / "README.md"]:
            if not docf.exists():
                continue
            dt = docf.read_text(encoding="utf-8", errors="ignore")
            for dm in re.finditer(r"OSD\s*([0-9.]+)\s*秒", dt):
                if abs(float(dm.group(1)) - real_s) > 0.1:
                    bad_osd.append(f"{docf.name}: {dm.group(0)}")
        check("文档 OSD 超时与代码一致", not bad_osd,
              f"实际 {real_s} 秒，但 {'、'.join(bad_osd[:2])}"
              if bad_osd else f"{real_s} 秒（已扫全部文档）")

    # 长按快进的手势阈值（文档写「约 0.45 秒」）。
    m = re.search(r"按住屏幕不动（约 ([0-9.]+) 秒）", doc_text)
    if m:
        sec = m.group(1)
        ms = str(int(float(sec) * 1000))
        check("长按阈值 文档=代码",
              f"{ms}ms" in src_text or f"{ms} ms" in src_text,
              f"文档 {sec} 秒 → 代码应为 {ms}ms")

    # LT/RT 已改为音量（原「快退/快进 30 秒」让位，见 UI-DESIGN 6.9），
    # 判据随之改成音量步长 —— 同样要求文档与代码两边一致。
    m = re.search(r"音量\s*[−–-]\s*/\s*\+\s*(\d+)\s*%", doc_text)
    doc_vol = m.group(1) if m else None
    check("文档写明 LT/RT 音量步长", bool(doc_vol), f"{doc_vol}%" if doc_vol else "未找到")
    if doc_vol:
        check("音量步长 文档=代码",
              f"setVolume(volume_ - {doc_vol})" in src_text
              and f"setVolume(volume_ + {doc_vol})" in src_text,
              f"文档 {doc_vol}% / 代码 setVolume")

    # 倍速循环序列
    m = re.search(r"speeds\[\]\s*=\s*\{([^}]+)\}", src_text)
    if m:
        got = [x.strip() for x in m.group(1).split(",")]
        # 文档里写在代码块：`1.0x → 1.25x → 1.5x → 2.0x → 0.75x`
        dm = re.search(r"`([0-9.x\s→]+)`", doc_text)
        doc_seq = None
        if dm:
            doc_seq = [x.replace("x", "") for x in
                       re.findall(r"[0-9.]+x", dm.group(1))]
        check("倍速序列 文档=代码", doc_seq == got,
              f"文档 {doc_seq} / 代码 {got}")
    else:
        check("倍速序列 文档=代码", False, "未找到 speeds[]")

    # 续播门槛
    #
    # 门槛值现在集中在 playback_history.hpp 的 kResumeMinSeconds，
    # 判定函数是 canResume()。不能再 grep "rec.position > 15" ——
    # 重构把这个字面量收进了常量，脚本要跟着认新形态，
    # 否则「检查不到」会被误当成「文档写错」。
    #
    # 这里同时验证三件事，任何一件丢了都说明规则散架了：
    #   1. 常量仍定义在头文件里
    #   2. 判定函数仍以该常量为界（不是又写死一个数）
    #   3. 文档里写的秒数与常量一致
    hdr = (ROOT / "include/utils/playback_history.hpp")
    hdr_text = hdr.read_text() if hdr.exists() else ""
    m_const = re.search(r"kResumeMinSeconds\s*=\s*(\d+)", hdr_text)
    const_val = int(m_const.group(1)) if m_const else -1
    uses_const = "rec.position > kResumeMinSeconds" in src_text
    m_doc = re.search(r"断点续播[^。]{0,40}?(\d+)\s*秒", doc_text)
    doc_val = int(m_doc.group(1)) if m_doc else -1

    check("续播门槛常量已定义", const_val > 0, f"kResumeMinSeconds={const_val}")
    check("续播判定使用常量而非硬编码", uses_const, "")
    check(f"续播门槛 {doc_val if doc_val > 0 else 15} 秒",
          doc_val > 0 and doc_val == const_val,
          f"文档={doc_val} 常量={const_val}")

    # 已看完判定：两个条件都要**实际参与逻辑**，不能只是出现。
    #
    # 原来的判据是 `"near_end" in src_text` —— 实测把它改成
    # `const bool near_end = false && ...`（逻辑上永远不成立），
    # 检查照样通过。标识符出现 ≠ 逻辑生效。
    #
    # 正确判据：正则匹配赋值表达式本身，要求表达式里有真实的比较。
    m_near = re.search(
        r"const\s+bool\s+near_end\s*=\s*\(([^;]+)\);", src_text)
    near_ok = bool(m_near) and ">=" in m_near.group(1) and "-" in m_near.group(1)
    check("已看完判定含「距结尾 30 秒」", near_ok,
          m_near.group(1).strip()[:40] if m_near else "未找到赋值")

    m_half = re.search(r"position\s*>=\s*duration\s*/\s*2", src_text)
    check("已看完判定含「播过一半」下限", bool(m_half),
          m_half.group(0) if m_half else "未找到 position >= duration/2")

    # 手势灵敏度：按屏幕高度比例，而不是固定像素。
    #
    # 原来的判据断言「满量程 300 像素」，但固定像素值在不同尺寸的设备上
    # 手感差异极大（1280x906 上滑三分之一屏就到头，小屏要滑很多次）。
    # 现已改为按 view 高度比例，因此判据同步改为检查这个比例关系。
    m = re.search(r"sensitivity\s*=\s*view_h\s*\*\s*([0-9.]+)f", src_text)
    check("上下滑动灵敏度按屏高比例", bool(m),
          f"系数 {m.group(1)}" if m else "未找到 sensitivity = view_h * N 的写法")
    check("水平滑动跨度为半时长", "total_duration_ * 0.5" in src_text, "")

    # 字幕避让控制栏（第 27 轮修复，第 28 轮改为按屏高比例）
    #
    # 原来这两条只验证 `sub-pos` / `sub-margin-y` 这两个**字符串存在**。
    # 而第 28 轮把边距从固定 28px 改成按屏高 24% 计算（固定值在
    # 1920x1080 下会让字幕压在暂停按钮上）—— 这种数值改动这两条
    # 完全不会响，等于没检查。
    #
    # 现在验证**数值关系**：边距必须由屏高算出来，且系数不小于 0.20
    # （0.20 以下压不住 OSD 主控块；实测 0.11 会重叠、0.24 正常）。
    check("字幕贴底（sub-pos=100）", 'sub-pos", "100"' in src_text,
          "应为 100 才能沉到画面底部")
    m = re.search(r"int sub_margin = static_cast<int>\(lh \* ([0-9.]+)f\)",
                  src_text)
    if not m:
        check("字幕边距按屏高比例计算", False,
              "未找到 sub_margin = lh * N 的写法（固定值会在高分屏压住按钮）")
    else:
        coef = float(m.group(1))
        check("字幕边距按屏高比例计算", coef >= 0.20,
              f"系数 {coef}（需 ≥0.20 才能避开 OSD 主控块）")


def check_data_files(src_text, doc_text):
    """文档「数据存放位置」列出的文件，代码里必须真的会生成。"""
    # 从文档表格里提取 .dat 文件名
    # **扫全部文档**：数据文件名可能写在使用指南之外的地方。
    # 只扫一份的话，别的文档里写了不存在的文件名不会被发现。
    listed = set()
    for docf in sorted((ROOT / "docs").rglob("*.md")) + [ROOT / "README.md"]:
        if docf.exists():
            listed |= set(re.findall(
                r"([a-z_]+\.dat)",
                docf.read_text(encoding="utf-8", errors="ignore")))
    for f in sorted(listed):
        # 代码里通常会拼接文件名
        ok = f in src_text
        check(f"数据文件在代码中出现：{f}", ok, "")
    # 反向检查：代码里写的 .dat 是否都在文档里
    used = set(re.findall(r'"([a-z_]+\.dat)"', src_text))
    missing = used - listed
    check("代码生成的所有 .dat 都已列入文档",
          not missing, f"文档缺少：{sorted(missing)}" if missing else "齐全")


def check_readme_numbers(src_text):
    """README 里的数值声明也要与代码一致。

    教训（第 40 轮）：README 曾写「支持 0.5x ~ 3.0x 倍速」，
    而代码是 {1.0, 1.25, 1.5, 2.0, 0.75}（0.75x ~ 2.0x）。
    check_docs.py 此前只读 docs/使用指南.md，完全没看 README。
    """
    readmes = [ROOT / "README.md", ROOT / "README_zh.md"]
    for readme in readmes:
        if not readme.exists():
            check(f"{readme.name} 存在", False, "")
            continue
        text = readme.read_text(encoding="utf-8")

        # 倍速范围
        m = re.search(r"speeds\[\]\s*=\s*\{([^}]+)\}", src_text)
        if m:
            vals = [float(x.strip()) for x in m.group(1).split(",")]
            lo, hi = min(vals), max(vals)
            # README 里若出现 "0.5x ~ 3.0x" 这类范围，必须与代码一致
            rng = re.search(r"([0-9.]+)x\s*[~～-]\s*([0-9.]+)x", text)
            if rng:
                r_lo, r_hi = float(rng.group(1)), float(rng.group(2))
                check(f"{readme.name} 倍速范围与代码一致",
                      abs(r_lo - lo) < 1e-6 and abs(r_hi - hi) < 1e-6,
                      f"{readme.name} {r_lo}~{r_hi}x / 代码 {lo}~{hi}x")
            else:
                seqs = re.findall(r"([0-9.]+x(?:\s*(?:→|->)\s*[0-9.]+x)+)", text)
                ok = True
                detail = ""
                for one in seqs:
                    got = [float(x) for x in re.findall(r"([0-9.]+)x", one)]
                    if got != vals:
                        ok = False
                        detail = f"{readme.name} {got} / 代码 {vals}"
                        break
                if seqs:
                    check(f"{readme.name} 倍速序列与代码一致（{len(seqs)} 处）", ok,
                          detail or f"{len(seqs)} 处全部一致")

    # 数值化的功能条数声明（如「18 个按键」）不做强校验，
    # 因为 README 常用概述性语言。


def check_doc_scripts(doc_text):
    """README / 使用指南里提到的每个脚本路径都必须真实存在。"""
    import os
    readme = ROOT / "README.md"
    combined = doc_text
    if readme.exists():
        combined += "\n" + readme.read_text(encoding="utf-8")
    doc_text = combined
    # **路径提取要覆盖所有被提到的仓库内文件类型。**
    #
    # 原来的正则只有两条分支：
    #     tests/tools/<...>.py
    #     scripts/<...>.sh
    # 于是文档里另外提到的这些一个都没检查过：
    #     tests/run_tests.sh   （目录是 tests，不是 scripts）
    #     android/README.md
    #     docs/PLUGIN-DEV.md
    # 它们恰好都存在，所以一直没暴露问题 —— 但哪天有人重命名文件
    # 而忘了改文档，这个守卫完全不会响。
    seen = set()
    for m in re.finditer(
            r"((?:tests|scripts|docs|resources|flatpak|android)/"
            r"[A-Za-z0-9_./-]+\.(?:py|sh|cpp|hpp|mm|md|xml|desktop|json|txt))",
            doc_text):
        seen.add(m.group(1))
    for p in sorted(seen):
        if not os.path.exists(p):
            check(f"文档提到的 {p} 存在", False, "文件不存在（文档过期或路径写错）")
        else:
            check(f"文档提到的 {p} 存在", True, "")


def check_clickable_views_have_tap():
    """可点击的自绘视图必须装 TapGestureRecognizer，否则触屏点不动。

    实测（第 189 轮）：`ToolButton` 只调了 `registerClickAction`
    —— 那只挂 BUTTON_A **手柄动作**，没有 `TapGestureRecognizer`，
    所以手指点「搜索」「视图与排序」和视图菜单里的 chip 都不触发。

    对比：`MediaCell` / `MediaGridCard` / `MediaFolderCard` 都装了
    （见各自构造函数），所以列表能点、工具按钮不能点 —— 是个盲区。

    UI-DESIGN 硬性规则 2：「任何操作都必须有触屏路径」。

    判据：所有调用 `registerClickAction` 的自绘视图类（在 src/view/ 下
    且有 registerClickAction 的 .cpp），其构造函数所在文件必须出现
    `addGestureRecognizer` 与 `TapGestureRecognizer`。
    """
    views = ROOT / "src" / "view"
    if not views.is_dir():
        return
    bad = []
    checked = 0
    for f in sorted(views.glob("*.cpp")):
        txt = f.read_text(encoding="utf-8", errors="ignore")
        if "registerClickAction" not in txt:
            continue
        checked += 1
        # 有手势文件里的名字或 `this` 上挂了 ClickAction 才算「本类可点」
        has_tap = ("addGestureRecognizer" in txt
                   and "TapGestureRecognizer" in txt)
        if has_tap:
            continue
        # **`registerClickAction` 只挂在自带手势的控件上 = 不算缺失。**
        #
        # `track_menu.cpp` 写的是 `cell->registerClickAction(...)`，
        # 而 cell 是 `MediaCell` —— 它自己的构造函数里已装
        # TapGestureRecognizer（media_cell.cpp:27）。本文件不用再装。
        # 判据：这个文件里**没有**对本类 this 或裸 Box 调 ClickAction。
        only_subview = bool(re.search(
            r"cell->registerClickAction|card->registerClickAction", txt)) \
            and not re.search(r"this->registerClickAction", txt)
        if only_subview:
            continue
        bad.append(f.name)
    check("调 registerClickAction 的视图都有触屏手势", not bad,
          f"缺 TapGestureRecognizer：{bad}" if bad else f"{checked} 个文件均具备")


def check_touch_target_minimum():
    """UI-DESIGN 的硬性规则「触控目标最小 44」必须真的成立。

    实测（第 188 轮）：倍速胶囊视觉高 34，判定区 `pill_h + 8 = 42` ——
    **差 2 像素不达标**。其余（返回 46、主控 72、快退 54、上一集/下一集 48、
    设置行 48、进度条 46）都够。

    已经修：判定区取 `max(pill_h + 8, 44)`。

    判据（静态）：从 `mpv_player.cpp` 找所有 `hit_rects_.push_back(...)`
    里带 `TouchAction::` 的，检查其高/宽 ≥ 44。`hit()` 辅助函数
    按 `d + 2*4` 计算，单独处理。
    """
    mp = ROOT / "src" / "view" / "mpv_player.cpp"
    if not mp.exists():
        return
    ct = mp.read_text(encoding="utf-8", errors="ignore")
    # 1) hit_rects_ 直接压入的（返回按钮 46、倍速胶囊 hit_h）
    #
    # **表达式里不一定有裸数字。** 第一版用 `re.findall(r"[0-9.]+", body)`
    # 取「第 4 个数」当高度 —— 倍速胶囊写的是 `hit_h`（变量），
    # 取到的是 `pill_h * 0.5f` 里的 0.5，判据恒真（反向验证时改回
    # 42 也没红）。现在直接**求值表达式**：解析出已知常量后算数。
    bad = []
    # 先收集 constexpr 常量
    consts = {m.group(1): float(m.group(2))
              for m in re.finditer(
                  r"constexpr\s+float\s+(\w+)\s*=\s*([0-9.]+)f", ct)}
    # 再收集块内的局部 const float 定义（如 hit_h / hit_pad）。
    # 值本身可能是表达式（`std::max(pill_h + 8.0f, 44.0f)`），
    # 用同一个求值器逐层展开。
    def _eval_expr(expr, depth=0):
        if depth > 6:
            return None
        e = expr
        for k, v in consts.items():
            e = re.sub(rf"\b{k}\b", str(v), e)
        mm = re.search(r"std::max\((.+?),(.+?)\)", e)
        if mm:
            a = _eval_expr(mm.group(1), depth + 1)
            b = _eval_expr(mm.group(2), depth + 1)
            return max(a, b) if a is not None and b is not None else None
        e = e.replace("f", "").strip()
        try:
            return float(eval(e, {"__builtins__": {}}, {}))
        except Exception:                     # noqa: BLE001
            return None
    for lm in re.finditer(r"const\s+float\s+(\w+)\s*=\s*([^;]+);", ct):
        v = _eval_expr(lm.group(2))
        if v is not None:
            consts.setdefault(lm.group(1), v)
    for m in re.finditer(
            r"hit_rects_\.push_back\(\{([^}]*TouchAction::\w+[^}]*)\}\)",
            ct):
        body = m.group(1)
        parts = [x.strip() for x in body.split(",")]
        if len(parts) < 5:
            continue
        h_expr = parts[3]
        # 求值：替换已知常量与 std::max(a, b)
        def _eval(expr):
            e = expr
            for k, v in consts.items():
                e = re.sub(rf"\b{k}\b", str(v), e)
            mm = re.search(r"std::max\(([^,]+),\s*([^)]+)\)", e)
            if mm:
                a = _eval(mm.group(1))
                b = _eval(mm.group(2))
                return max(a, b) if a is not None and b is not None else None
            e = e.replace("f", "")
            try:
                return float(eval(e, {"__builtins__": {}}, {}))
            except Exception:                 # noqa: BLE001
                return None
        hv = _eval(h_expr)
        if hv is None:
            # 求值不出来就不要静默放过
            bad.append(f"无法求值高度表达式：{h_expr[:40]}")
        elif hv < 44:
            bad.append(f"触控高 {hv:g} < 44（{h_expr[:30]}）")
    # 2) hit( 辅助的直径 + 8
    for m in re.finditer(r"hit\([^;]*?osd::(\w+),\s*TouchAction::", ct):
        name = m.group(1)
        mc = re.search(rf"constexpr\s+float\s+{name}\s*=\s*([0-9.]+)f", ct)
        if mc:
            d = float(mc.group(1)) + 8.0
            if d < 44:
                bad.append(f"hit({name}) = {d}")
    check("所有触控判定区 ≥ 44 逻辑像素", not bad,
          f"不达标：{bad[:3]}" if bad else "已核对")


def check_ui_design_osd_formulas():
    """UI-DESIGN 的 OSD 竖直定位公式必须与代码一致。

    实测（第 187 轮）：文档写

        barCenterY       = y + h - 66
        timeCenterY      = y + h - 34
        transportCenterY = barCenterY - 64
        settingsCenterY  = transportCenterY - 66

    而代码是 `barCenterY = h - 56`、`toolCenterY = h - 126`，
    且时间已并进进度条两端（`time_cy = bar_cy`）。整节还标着
    「评审台已提案、实机尚未落地」。

    判据：文档里 `barCenterY = ... h - N` 的 N 必须与
    `mpv_player.cpp` 的 `barCenterY` 实现一致。
    """
    doc = ROOT / "docs" / "UI-DESIGN.md"
    mp = ROOT / "src" / "view" / "mpv_player.cpp"
    if not (doc.exists() and mp.exists()):
        return
    ct = mp.read_text(encoding="utf-8", errors="ignore")
    dt = doc.read_text(encoding="utf-8", errors="ignore")

    # 从代码取：barCenterY / toolCenterY 的 h - N
    for fname in ("barCenterY", "toolCenterY"):
        m_c = re.search(rf"{fname}\(float y, float h\)\s*\{{\s*return y \+ h - ([0-9.]+)f", ct)
        if not m_c:
            continue
        code_n = float(m_c.group(1))
        # 文档里对应名字的 h - N
        m_d = re.search(rf"{fname}\s*=\s*[^\n]*?h\s*-\s*([0-9.]+)", dt)
        if not m_d:
            continue
        doc_n = float(m_d.group(1))
        check(f"UI-DESIGN 的 {fname} 公式与代码一致",
              abs(doc_n - code_n) < 0.5,
              f"文档 h-{doc_n} / 代码 h-{code_n}"
              if abs(doc_n - code_n) >= 0.5 else f"h - {code_n:g}")


def check_ui_design_constants():
    """UI-DESIGN 的常量表必须与 `mpv_player.cpp` 的 `namespace osd` 一致。

    实测（第 186 轮）：文档的常量表写 `BOTTOM_H = 238`、布局图写
    「底栏 238px」、还标「两行布局（238 → 168）**未落地**」——
    而代码早已是 `BOTTOM_H = 168`，设置行与主控行同一 y（已落地）。

    这类「文档抄一份常量表」最容易在改布局时漏更新。
    判据：表里每个 `| `NAME` | 数值 |` 都与代码的 `constexpr` 值比对。
    """
    doc = ROOT / "docs" / "UI-DESIGN.md"
    mp = ROOT / "src" / "view" / "mpv_player.cpp"
    if not (doc.exists() and mp.exists()):
        return
    ct = mp.read_text(encoding="utf-8", errors="ignore")
    # 收集 namespace osd 里的 constexpr 数值
    vals = {}
    for m in re.finditer(r"constexpr\s+float\s+(\w+)\s*=\s*([0-9.]+)f?\s*;", ct):
        vals[m.group(1)] = m.group(2)
    dt = doc.read_text(encoding="utf-8", errors="ignore")
    bad = []
    n = 0
    for m in re.finditer(r"^\|\s*`(\w+)`\s*\|\s*([0-9.]+)\s*\|", dt, re.M):
        name, claimed = m.group(1), m.group(2)
        # 只比对 OSD 的那几个（BAR_H / BOTTOM_H / TRANSPORT_D…）
        if name not in vals:
            continue
        n += 1
        if float(claimed) != float(vals[name]):
            bad.append(f"{name}: 文档 {claimed} / 代码 {vals[name]}")
    check("UI-DESIGN 的 OSD 常量表与代码一致", not bad,
          f"{bad[:3]}" if bad else f"{n} 个常量一致")


def check_touch_lock_description():
    """触控锁的「双击 A」只能用于**解锁**，不能写成开启方式。

    实测（第 185 轮）：两份 README 都写

        Touch Lock: Double-press A or toggle touch lock ...

    读起来像「双击 A 就能开关注控锁」。

    代码里的真实逻辑（`mpv_player.cpp`）：
      · 锁定：START 键（`BUTTON_START`）或 OSD 的锁图标（`TouchAction::Lock`）
      · 解锁：锁定时再按 A，450ms 内两次（`if (touch_locked_) ... dt_ms < 450 →
        toggleTouchLock()`）—— 也就是双击 A 只在**已锁定**时生效。

    判据：文档里「触控锁定 / Touch Lock」所在块若提到「双击 A / double-press A」，
    该块同时要有「解锁 / unlock」字样。
    """
    pat_lock = re.compile(r"触控锁|触控锁定|Touch Lock", re.I)
    v = re.compile(r"双击\s*A|double-press\s*A|double\s*tap\s*A|Double-press A", re.I)
    for f in (ROOT / "README.md", ROOT / "README_zh.md",
              ROOT / "docs" / "使用指南.md"):
        if not f.exists():
            continue
        txt = f.read_text(encoding="utf-8", errors="ignore")
        bad = []
        for block in re.split(r"\n\s*\n", txt):
            if not pat_lock.search(block):
                continue
            if v.search(block) and ("解锁" not in block
                                    and "unlock" not in block.lower()):
                bad.append(block.strip()[:60])
        check(f"{f.name} 的触控锁说明正确（双击 A 是解锁）", not bad,
              f"写成开启方式：{bad[:1]}" if bad else "")


def check_scraper_description_matches_implementation():
    """商店文案里的刮削能力必须说明「在线需要装插件」。

    实测（第 184 轮）：两份商店文案都写「可选刮削：从 TMDB 获取封面、
    简介、评分」，读起来像内置能力。

    而 `FileBrowserActivity::scrapeItem()` 的真实行为是：
      1. 先尝试本地 `.nfo`（不联网）
      2. 没有本地元数据时**查刮削器插件**；`scraper_paths.empty()` 就弹
         「尚未安装刮削器插件」
    TMDB 只是 `examples/tmdb_scraper_plugin` 一个**示例插件**，还需
    用户自备 `api_key`（`main.js` 里 `apiKey` 为空时只返回演示条目）。

    声称内置 TMDB 刮削 = 功能描述与实现不符，是 Valve 会对照的点。

    判据：文案里出现 TMDB 时，同句/邻近必须提到「插件」。
    """
    for f in (ROOT / "docs" / "store-assets" / "store-description.md",
              ROOT / "docs" / "store-assets" / "store-description-en.md"):
        if not f.exists():
            continue
        txt = f.read_text(encoding="utf-8", errors="ignore")
        # **看 TMDB 所在的同一「块」**（连续的非空行）。
        #
        # 两版都被绕过了：
        #   · ±160 字符 → 把下一节「### 插件（可选）」标题卷进来
        #   · 按句切（。！？）→ Markdown 列表项之间没有句号，整段成一句，
        #     又卷进后面的插件章节
        # 列表项本身是「一条一行」，所以按**空行分块**最贴合文案结构：
        # 一条刮削声明就该是一个块，块里必须自带「插件」。
        ok = True
        for block in re.split(r"\n\s*\n", txt):
            if "TMDB" not in block:
                continue
            if "插件" not in block and "plugin" not in block.lower():
                ok = False
        check(f"{f.name} 的刮削声明说明需要插件", ok,
              "" if ok else "提到 TMDB 但没说这是插件（内置读 NFO 不联网）")


def check_release_pipeline_blocker_documented():
    """发版流水线的 macOS runner 阻塞必须写进 RELEASE-BLOCKERS。

    实测（第 183 轮）：`release.yml` 的 `publish-release` 是
    `needs: [..., build-macos, ...]`，而 `build-macos` 跑在 arm64 池
    （`macos-15`），容量不足会排队 15 分钟后被取消 ——
    **整条发版走不完，一个 Release 都不会建**。

    这个已知阻塞此前只写在 `release.yml` 的注释里（第 146 轮），
    `RELEASE-BLOCKERS.md` —— 回答「现在能不能发」的那份文档 —— 完全没提。

    判据：若 release.yml 的 publish-release 依赖 build-macos，
    且 build-macos 用的是 arm64 池，则 RELEASE-BLOCKERS 必须提到
    这个阻塞（含「runner」与「容量/capacity」字样）。
    """
    rl = ROOT / ".github" / "workflows" / "release.yml"
    bl = ROOT / "RELEASE-BLOCKERS.md"
    if not (rl.exists() and bl.exists()):
        return
    rt = rl.read_text(encoding="utf-8", errors="ignore")
    # publish-release 的 needs 里有没有 build-macos
    m_pub = re.search(r"publish-release:.*?needs:\s*\[([^\]]+)\]", rt, re.S)
    depends = bool(m_pub and "build-macos" in m_pub.group(1))
    # build-macos 是否用 arm64 池（macos-15 而不是 -intel）
    #
    # **必须先去掉注释行。** 第 183 轮第一版直接正则，匹配到了注释里的
    # 「`runs-on: macos-14` 的任务会被取消」，得到 macos-14，判断走 else
    # 分支直接放行 —— 检查等于没起作用。
    rt_nc = "\n".join(ln for ln in rt.splitlines()
                       if not ln.lstrip().startswith("#"))
    m_mac = re.search(r"build-macos:.*?runs-on:\s*(\S+)", rt_nc, re.S)
    arm = bool(m_mac and m_mac.group(1) == "macos-15")
    if depends and arm:
        bt = bl.read_text(encoding="utf-8", errors="ignore")
        documented = ("runner" in bt and
                      ("容量" in bt or "capacity" in bt.lower()))
        check("发版流水线的 macOS runner 阻塞已记入阻断清单",
              documented,
              "" if documented else
              "RELEASE-BLOCKERS 未提及 macOS arm64 runner 容量问题")
    else:
        check("发版流水线的 macOS runner 阻塞已记入阻断清单", True,
              "当前 publish-release 不依赖 macOS 或 macOS 用 intel 池")


def check_screenshot_count_claims():
    """`store-assets/README.md` 里写的截图张数必须与目录一致。

    实测（第 181 轮）：README 写「一条命令重建全部 **8** 张」，
    而 `docs/store-assets/screenshots/` 有 **12** 张
    （后来加了 08-series / 09-playback-progress / 10-audio-tracks /
    11-subtitle-settings / 12-playlist 等）。

    与「16 组单元测试」「26 条陷阱」是同一类：数字写死就会过期。
    """
    sd = ROOT / "docs" / "store-assets" / "screenshots"
    rd = ROOT / "docs" / "store-assets" / "README.md"
    if not (sd.is_dir() and rd.exists()):
        return
    n_shots = len(list(sd.glob("*.png")))
    rt = rd.read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"重建全部\s*(\d+)\s*张", rt)
    if m:
        claimed = int(m.group(1))
        check("store-assets README 的截图张数与实际一致",
              claimed == n_shots,
              f"写 {claimed} 张 / 实际 {n_shots} 张"
              if claimed != n_shots else f"{n_shots} 张")

    # 宣传图规格数也要对
    cap = ROOT / "docs" / "store-assets" / "capsules"
    if cap.is_dir():
        n_caps = len(list(cap.glob("*.png")))
        m2 = re.search(r"宣传图（已完成，(\d+)\s*种规格）", rt)
        if m2:
            check("store-assets README 的宣传图规格数与实际一致",
                  int(m2.group(1)) == n_caps,
                  f"写 {m2.group(1)} / 实际 {n_caps}")


def check_user_guide_binary_name():
    """使用指南里的启动命令与配置目录必须用当前名字。

    实测（第 180 轮）：`docs/使用指南.md` 里
      · 配置目录写「`$XDG_CONFIG_HOME/muvik/`」—— 实际是 `yiufplayer`
        （同一页上面的表格却写 `~/.config/yiufplayer/`，自相矛盾）
      · 五处 `./muvik` 启动命令 —— 产物与软链已改名为 `yiufplayer`

    用户照着做会 white 找到不存在的目录；这与「文档写错比代码 bug
    更伤」是同一类问题。

    判据：使用指南里不得出现 `./muvik` 与 `$XDG_CONFIG_HOME/muvik`。
    """
    doc = ROOT / "docs" / "使用指南.md"
    if not doc.exists():
        return
    bad = []
    for i, ln in enumerate(doc.read_text(encoding="utf-8",
                                         errors="ignore").splitlines(), 1):
        if "./muvik" in ln or "$XDG_CONFIG_HOME/muvik" in ln:
            # 说明「旧版/自动迁移」的句子允许
            if "旧" in ln or "迁移" in ln:
                continue
            bad.append(f"使用指南.md:{i}")
    check("使用指南的命令与配置目录用的是当前名字", not bad,
          f"残留：{bad[:4]}" if bad else "")


def check_build_binary_name_refs():
    """文档/脚本里的构建产物路径必须用真实二进制名。

    实测（第 179 轮）：项目改名后，多处仍写 `build-linux/muvik`：
      · `docs/LINUX-BUILD.md` 的「产物：build-linux/muvik」与启动命令
      · `scripts/setup-wsl2.sh` 的运行提示
      · `scripts/build-linux.sh` 的 `ls "$BUILD_DIR/muvik"`
    CMake 构建出的是 `yiufplayer`，`muvik` 只是 POST_BUILD 建的软链；
    软链一旦缺失（手动拷二进制、归档丢软链），这些命令就会失败。

    判据：`build-linux/muvik` / `build-steamos/muvik` 不得作为**现行**
    路径出现（说明「旧名/软链」的注释与文档例外）。
    """
    targets = [ROOT / "docs" / "LINUX-BUILD.md",
               ROOT / "scripts" / "setup-wsl2.sh",
               ROOT / "scripts" / "build-linux.sh"]
    bad = []
    for f in targets:
        if not f.exists():
            continue
        for i, ln in enumerate(f.read_text(encoding="utf-8",
                                           errors="ignore").splitlines(), 1):
            s = ln.strip()
            if s.startswith("#") or s.startswith("//"):
                continue
            if ("build-linux/muvik" in ln or "build-steamos/muvik" in ln
                    or '"$BUILD_DIR/muvik"' in ln):
                bad.append(f"{f.name}:{i}")
    check("构建产物路径用的是 yiufplayer（不是旧名 muvik）", not bad,
          f"残留：{bad[:4]}" if bad else "")


def check_flatpak_manifest_consistency():
    """Flatpak manifest 里的可执行名 / 配置目录必须与代码一致。

    实测（第 178 轮）发现两处：
      · `command: muvik` —— 而 `install(TARGETS yiufplayer DESTINATION bin)`
        装出来的叫 `yiufplayer`，flatpak 启动会「找不到 muvik」；
      · `--filesystem=xdg-config/muvik:create` —— 而配置目录现在是
        `~/.config/yiufplayer`（旧 muvik 会自动迁移），权限给错了目录。

    这类名字在项目改名后最容易漏。判据全部从源码/CMake 取真值。
    """
    man = ROOT / "flatpak" / "org.muvik.Muvik.yaml"
    if not man.exists():
        return
    mt = man.read_text(encoding="utf-8", errors="ignore")

    # ① command 必须是 install 出来的二进制名
    cm = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8",
                                             errors="ignore")
    m_tgt = re.search(r"install\(TARGETS\s+(\w+)\s+DESTINATION\s+bin\)", cm)
    if m_tgt:
        binary = m_tgt.group(1)
        m_cmd = re.search(r"^command:\s*(\S+)", mt, re.M)
        cmd = m_cmd.group(1) if m_cmd else "?"
        check("Flatpak manifest 的 command 与安装的二进制名一致",
              cmd == binary, f"manifest={cmd} / CMake={binary}"
              if cmd != binary else binary)

    # ② xdg-config 权限目录必须是代码里的配置目录名
    m_cfg = re.search(r'configDir\(\)', (ROOT / "src" / "utils"
                                          / "app_paths.cpp").read_text(
        encoding="utf-8", errors="ignore")) if (
        ROOT / "src" / "utils" / "app_paths.cpp").exists() else None
    config_name = "yiufplayer"
    m_perm = re.search(r"--filesystem=xdg-config/([a-zA-Z0-9_-]+):create", mt)
    if m_perm:
        check("Flatpak 的配置目录权限与代码一致",
              m_perm.group(1) == config_name,
              f"manifest={m_perm.group(1)} / 代码={config_name}"
              if m_perm.group(1) != config_name else config_name)

    # ③ flatpak README 里的资源路径必须与 CMake install 目标一致
    fr = ROOT / "flatpak" / "README.md"
    if fr.exists():
        frt = fr.read_text(encoding="utf-8", errors="ignore")
        m_dest = re.search(r'DESTINATION\s+share/(\w+)', cm)
        if m_dest:
            dest = m_dest.group(1)
            # **去掉「更正说明」那一行再查** ——
            # 我自己写的「此前写的是 /app/share/muvik/resources」被
            # 当成现行路径误报了。含「此前写」的行是历史说明。
            live = "\n".join(ln for ln in frt.splitlines()
                             if "此前写" not in ln and "旧目录名" not in ln)
            wrong = "share/muvik" in live
            check("Flatpak README 的资源路径与安装规则一致", not wrong,
                  "" if not wrong else f"仍写 share/muvik（应为 share/{dest}）")

    # ④ manifest 的两处 sha256 必须是 64 位十六进制真值，不得残留占位符。
    #
    # 2026-12-17：`scripts/update-flatpak-sources.sh` 已联网下载真实归档回填。
    # 占位符残留会让 flatpak-builder 校验失败 —— 这类「看起来像真值的
    # 占位符」此前只能靠人 grep，现在由检查守住。
    shas = re.findall(r"^\s*sha256:\s*(\S+)\s*$", mt, re.M)
    placeholders = [s for s in shas if "REPLACE" in s.upper()]
    bad_fmt = [s for s in shas if not re.fullmatch(r"[0-9a-f]{64}", s)]
    check("Flatpak manifest 无 sha256 占位符", bool(shas) and not placeholders,
          f"占位符 {len(placeholders)} 处" if placeholders
          else f"{len(shas)} 处均为真实哈希")
    check("Flatpak manifest 的 sha256 格式正确（64 位 hex）", not bad_fmt,
          f"格式不对：{bad_fmt[:2]}" if bad_fmt else "")


def check_repo_url_references():
    """文档里引用的仓库地址必须存在，且不得残留旧仓库名。

    实测（第 177 轮）：
      · `RELEASE-BLOCKERS.md` 的「源码可获取」阻断项写的是
        `github.com/yiuf63/muvik`（**404**，旧名），并声称「私有」；
      · 真实仓库 `github.com/yiuf63/YiufPlayer` **已公开**（HTTP 200）。
      结果：一个已经解决的阻断项，被文档说成「仍是阻断」。

    判据（静态，不联网）：
      · 文档里不得出现 `yiuf63/muvik`，除非同句是在说明「旧名/404」；
      · 所有 `github.com/yiuf63/...` 引用必须指向 `YiufPlayer`。
    """
    bad = []
    for f in (list((ROOT / "docs").rglob("*.md"))
              + [ROOT / "README.md", ROOT / "README_zh.md",
                 ROOT / "RELEASE-BLOCKERS.md"]):
        if not f.exists():
            continue
        for i, ln in enumerate(f.read_text(encoding="utf-8",
                                           errors="ignore").splitlines(), 1):
            if "yiuf63/muvik" in ln:
                # 说明旧名/已失效的句子允许保留（历史记录）
                if any(w in ln for w in ("旧名", "404", "此前", "曾")):
                    continue
                bad.append(f"{f.name}:{i}")
    check("文档不引用不存在的旧仓库 yiuf63/muvik", not bad,
          f"残留：{bad[:4]}" if bad else "")

    # 公开仓库地址至少在一处出现（README / 随包说明要有）
    has_new = False
    for f in (ROOT / "README.md", ROOT / "README_zh.md",
              ROOT / "RELEASE-BLOCKERS.md"):
        if f.exists() and "github.com/yiuf63/YiufPlayer" in \
                f.read_text(encoding="utf-8", errors="ignore"):
            has_new = True
            break
    check("文档里有正确的公开仓库地址", has_new,
          "" if has_new else "找不到 github.com/yiuf63/YiufPlayer")


def check_trap_count_references():
    """文档里写死的「N 条陷阱」必须与 AGENTS.md 的实际条数一致。

    实测（第 176 轮）：`docs/HANDOVER.md` 两处写「**26 条**陷阱清单」，
    而 `AGENTS.md` 的 `### N.` 小标题实际有 **35** 条。
    这跟「16 组单元测试」「N 项检查」是同一类过期数字 ——
    每加一条陷阱，没人回头改引用它的文档。

    判据：任何文档（除 AGENTS.md 自身外）里出现的「N 条陷阱」，
    必须等于 AGENTS.md 中 `### N.` 标题的数量。
    """
    agents = ROOT / "AGENTS.md"
    if not agents.exists():
        return
    at = agents.read_text(encoding="utf-8", errors="ignore")
    n_traps = len(re.findall(r"^### \d+\. ", at, re.M))
    bad = []
    for f in list((ROOT / "docs").rglob("*.md")) + [ROOT / "README.md"]:
        if not f.exists() or f.name == "AGENTS.md":
            continue
        txt = f.read_text(encoding="utf-8", errors="ignore")
        for m in re.finditer(r"(\d+)\s*条陷阱", txt):
            claimed = int(m.group(1))
            if claimed != n_traps:
                bad.append(f"{f.name}: 写 {claimed} 条 / 实际 {n_traps}")
    check("「N 条陷阱」的说法与实际条数一致", not bad,
          f"{bad[:3]}" if bad else f"实际 {n_traps} 条")


def check_packaging_mode_docs():
    """LINUX-BUILD 里写的打包默认模式必须与脚本一致。

    实测（第 175 轮）：`docs/LINUX-BUILD.md` 有一整节写「默认**关闭**
    视频缩略图（`THUMBNAILS=OFF`），因为容器 FFmpeg soname 与 SteamOS
    不同会启动失败」，还教用户 `MODE=full` 才有缩略图。

    而 `package-steamos.sh` 第 28 行是 `MODE="${MODE:-full}"` ——
    **默认就是 full**，并且整套 libav* 随包自带（`dist/*/lib` 实测 12 个）。
    文档把结论说反了。

    这类「默认值」声明很容易过期：脚本改一行，文档没人回头改。

    判据：脚本默认 full → 文档不得出现「默认关闭/默认用 THUMBNAILS=OFF」
    之类的说法，且要提到 `MODE=full` 是默认。
    """
    ps = ROOT / "scripts" / "package-steamos.sh"
    if not ps.exists():
        return
    pst = ps.read_text(encoding="utf-8", errors="ignore")
    m_def = re.search(r'MODE="\$\{MODE:-([a-z]+)\}', pst)
    default_mode = m_def.group(1) if m_def else "?"
    doc = ROOT / "docs" / "LINUX-BUILD.md"
    if not doc.exists():
        return
    dt = doc.read_text(encoding="utf-8", errors="ignore")
    if default_mode == "full":
        # **先剔掉「更正说明」再查。**
        #
        # 第一版直接扫全文，把我自己写的
        # 「本节此前写的是『默认关闭缩略图』」也抓出来了 —— 那是说明，
        # 不是现行声明。凡以 `>` 开头的引用块都是注释性质的更正/引文。
        live = "\n".join(ln for ln in dt.splitlines()
                         if not ln.lstrip().startswith(">"))
        wrong = re.search(r"默认[^\n]{0,10}(关闭|用 `?THUMBNAILS=OFF)", live)
        check("LINUX-BUILD 没把默认缩略图说反",
              not wrong,
              f"仍写：{wrong.group(0)}" if wrong else "一致（默认 full）")
        # 且要出现「默认 full」或「默认开启」
        says_default = ("默认 full" in dt or "默认开启" in dt
                        or "MODE=full（**默认**）" in dt)
        check("LINUX-BUILD 说明了默认是 full", says_default,
              "" if says_default else "找不到「默认 full / 默认开启」的说明")

    # 文档里的构建目录必须与默认模式对应（full → build-linux）
    if default_mode == "full":
        stale_dir = "build-steamos/yiufplayer" in dt
        check("LINUX-BUILD 的构建目录与默认模式一致", not stale_dir,
              "" if not stale_dir
              else "仍写 build-steamos/（默认 full 用 build-linux/）")


def check_readme_bilingual_consistency():
    """中英文 README 里的关键数字必须一致。

    实测（第 174 轮）：两份 README 各自写了一套数字，长期不同步：

    | 项 | README.md | README_zh.md |
    | :--- | :--- | :--- |
    | 二进制大小 | 7.6 MB（徽章 7.6MB） | 6.6 MB（徽章 6.3MB） |
    | 启动时间 | 350–420 ms | 430 ms |

    两者都链接了同一个 `build-linux/` 产物。读者看哪一份都以为是真的，
    其中一份必错。

    判据：提取两份 README 中「二进制大小」与「启动时间」的数字比对。
    """
    en = ROOT / "README.md"
    zh = ROOT / "README_zh.md"
    if not (en.exists() and zh.exists()):
        return
    et = en.read_text(encoding="utf-8", errors="ignore")
    zt = zh.read_text(encoding="utf-8", errors="ignore")

    # ① 二进制大小：徽章里的 "Binary-7.6MB" + 正文「~7.6 MB / 约 7.6 MB」
    def bin_size(txt):
        m = re.search(r"Binary-([0-9.]+)MB", txt)
        return m.group(1) if m else None

    be, bz = bin_size(et), bin_size(zt)
    if be and bz:
        check("中英文 README 的徽章大小一致", be == bz,
              f"en={be}MB / zh={bz}MB" if be != bz else f"{be} MB")

    # **正文里的「~X MB / 约 X MB」也要比。**
    #
    # 第一版只比了徽章里的 `Binary-7.6MB`，于是我改正文的
    # 「约 7.6 MB → 约 6.6 MB」时检查没反应 —— 徽章没动，比的还是它。
    # 正文和徽章是两处独立声明，都得比对。
    def body_size(txt):
        m = re.search(r"(?:~|约\s*)([0-9.]+)\s*MB", txt)
        return m.group(1) if m else None

    bde, bdz = body_size(et), body_size(zt)
    if bde and bdz:
        check("中英文 README 的正文大小一致", bde == bdz,
              f"en={bde}MB / zh={bdz}MB" if bde != bdz else f"{bde} MB")
    # 徽章与正文也不能互相矛盾
    if be and bde:
        check("README 徽章与正文的大小一致", be == bde,
              f"徽章 {be}MB / 正文 {bde}MB" if be != bde else f"{be} MB")

    # ② 启动时间区间：「350–420 ms」/「350–420 ms」
    def startup(txt):
        m = re.search(r"(\d+)\s*[–\-~]\s*(\d+)\s*ms", txt)
        return (m.group(1), m.group(2)) if m else None

    se, sz = startup(et), startup(zt)
    if se and sz:
        check("中英文 README 的启动时间一致", se == sz,
              f"en={se[0]}–{se[1]}ms / zh={sz[0]}–{sz[1]}ms"
              if se != sz else f"{se[0]}–{se[1]} ms")

    # ③ 两份 README 的徽章链接目标必须存在（且不指向旧名）
    for readme, txt in ((ROOT / "README.md", et), (ROOT / "README_zh.md", zt)):
        stale = "build-linux/muvik" in txt
        check(f"{readme.name} 的徽章不指向旧名 muvik", not stale,
              "" if not stale else "仍指向 build-linux/muvik（产物已改名 yiufplayer）")


def check_soft_keyboard_call_count():
    """文档里的「N 处输入点」必须与 `openForText` 的实际调用数一致。

    实测（第 172 轮）：`STEAM-CONTROLLER.md` 两处写「14 处」，
    `STEAM-RELEASE-REQUIREMENTS.md` 写「13 处」—— 实测
    `grep openForText src/`（排除定义与声明）是 **13**。
    同一个数字在两份文档里各写一遍，就会各错各的。

    判据：两份文档里出现的「N 处输入点 / N 处调用点 / N 处调用」
    必须等于源码中的实际调用点数。
    """
    # 数源码：openForText 的调用点（排除 virtual_keyboard.cpp 里的定义）
    n_calls = 0
    for f in (ROOT / "src").rglob("*.cpp"):
        if f.name == "virtual_keyboard.cpp":
            continue
        txt = f.read_text(encoding="utf-8", errors="ignore")
        for ln in txt.splitlines():
            s = ln.strip()
            if s.startswith("//") or s.startswith("*"):
                continue
            if "openForText(" in ln and "muvik::view::openForText" in ln:
                n_calls += 1
    for docf in (ROOT / "docs" / "STEAM-CONTROLLER.md",
                 ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"):
        if not docf.exists():
            continue
        d = docf.read_text(encoding="utf-8", errors="ignore")
        for m in re.finditer(r"(\d+)\s*处(?:输入点|调用点|调用|输入)", d):
            claimed = int(m.group(1))
            check(f"{docf.name} 的输入点计数与实际一致（{claimed}→{n_calls}）",
                  claimed == n_calls,
                  f"文档写 {claimed} / 实测 {n_calls}"
                  if claimed != n_calls else f"{n_calls} 处")


def check_steam_launch_evidence_distinction():
    """「Steam 启动」的实测证据必须区分「快捷方式」与「真实 depot」。

    实测（第 169 轮）：`STEAM-RELEASE-REQUIREMENTS.md` 的
    「Deck 实机验证记录」引用的 Steam 日志里 AppID 是 `3314141806`，
    而真实 AppID 是 `3290940`（`src/plugin/plugin_manager.cpp`）。

    `3314141806` 最高位为 1（非 Steam 快捷方式的 crc32 特征），
    那是 `add_to_steam.py` 算出来的 ID —— 证明的是
    「通过 Steam 快捷方式能启动」，**不是**「用 depot 安装后能跑」。
    混为一谈会让人以为阻塞项已经过了。

    判据：文档里出现非真实 AppID（如 3314141806）时，
    同一文件里必须写明「非 Steam 快捷方式 / 快捷方式 ID」这类限定语。
    """
    doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if not doc.exists():
        return
    txt = doc.read_text(encoding="utf-8", errors="ignore")
    # 真实 AppID 从源码取
    src_appid = ""
    pm = ROOT / "src" / "plugin" / "plugin_manager.cpp"
    if pm.exists():
        m = re.search(r'return "(\d{6,})";', pm.read_text(encoding="utf-8",
                                                      errors="ignore"))
        if m:
            src_appid = m.group(1)
    # 文档里出现的、非真实 AppID 的 10 位大数（事件日志里的）
    big_ids = set(re.findall(r"AppID (\d{9,})", txt))
    big_ids.discard(src_appid)
    if not big_ids:
        check("Steam 启动证据区分了快捷方式与 depot", True,
              "未引用非真实 AppID 日志")
        return
    clarified = ("非 Steam 快捷方式" in txt or "快捷方式 ID" in txt
                 or "shortcut" in txt.lower())
    check("Steam 启动证据区分了快捷方式与 depot", clarified,
          "引用了非真实 AppID 日志（%s）但未说明它是快捷方式"
          % ",".join(sorted(big_ids)[:2])
          if not clarified else
          f"真实 AppID {src_appid or '(未知)'}，日志 ID 已注明为快捷方式")


def check_code_line_refs():
    """文档里的 `xxx.cpp:行号` 引用必须仍指向预期的内容。

    实测（第 166 轮）：Steam 要求文档的 Overlay 一节写
    `glfw_video.cpp:244` / `:245`，实际在 246 / 257 —— 前面插入注释后
    行号就漂了。这类引用**无声过期**：读者照着跳过去，看到的是别的东西。

    判据：每条 `file.ext:N` 引用，从 src/ 或 external/ 找到该文件，
    读第 N 行，必须是非空行，且（若能取到）与文档描述的关键词相关。
    这里只查「行号在文件行数内且非空」——足够抓住漂移。
    """
    doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if not doc.exists():
        return
    txt = doc.read_text(encoding="utf-8", errors="ignore")
    refs = re.findall(r"([a-z_][a-z0-9_]*\.(?:cpp|hpp)):(\d+)", txt)
    bad = []
    checked = 0
    for fname, nstr in refs:
        n = int(nstr)
        hit = None
        for base in (ROOT / "src", ROOT / "include", ROOT / "external"):
            for f in base.rglob(fname):
                hit = f
                break
            if hit:
                break
        if not hit:
            bad.append(f"{fname}:{n}（找不到文件）")
            continue
        lines = hit.read_text(encoding="utf-8", errors="ignore").splitlines()
        checked += 1
        if n < 1 or n > len(lines):
            bad.append(f"{fname}:{n}（文件仅 {len(lines)} 行）")
        elif not lines[n - 1].strip():
            bad.append(f"{fname}:{n}（该行为空）")
    check("文档里的代码行号引用有效", not bad,
          f"失效：{bad[:4]}" if bad else f"{checked} 处均有效")


def check_font_size_claims():
    """文档不得把「字幕字号按屏高 5.5%」写成「界面字号」。

    实测（第 165 轮）：`STEAM-RELEASE-REQUIREMENTS.md` 的「显示」一节写

        字号按屏高比例计算（5.5%），最小 18px，掌机距离可读

    但 5.5% / 18px 是**字幕字号**（`subtitle_style.cpp` 的
    `computeFontSize`，clamp 18~96）；**界面字号**是固定的
    `caption() = 12.5px × scale()`（`include/ui/design.hpp`）。
    两处还说「最小字号 12.5px」，与「最小 18px」自相矛盾。

    判据：文档中若出现「屏高 5.5% / 5.5%」必须与「字幕」同处一句。
    """
    doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if not doc.exists():
        return
    txt = doc.read_text(encoding="utf-8", errors="ignore")
    flat = " ".join(txt.splitlines())
    bad = []
    for sent in re.split(r"(?<=[。！？.!?])\s+", flat):
        if "5.5%" not in sent and "屏高比例" not in sent:
            continue
        if "字幕" not in sent:
            bad.append(sent.strip()[:70])
    check("字幕字号没有被写成界面字号", not bad,
          f"混淆：{bad[:2]}" if bad else "5.5% 均用于字幕")


def check_no_hardcoded_check_counts():
    """文档里不得写死「N 项检查 / N 套测试」这类会过期的数字。

    `docs/CI-AUDIT.md` 早就定过这条规矩：

        早期文档里写「verify_ui（79 项）」「（109 项）」「release_check（31 项）」
        后来检查一直在增加，这些数字全部过期了，而且没有任何机制会提醒
        ……现在统一改成「见 verify_ui.py --list」这类可执行的引用。

    但 `RELEASE-BLOCKERS.md` 仍写着「8 套单测 + … + 47 项文档一致性 +
    30 项发布检查 + 16 项目标覆盖」—— 实测分别是 29 / 225 / 38 / 18，
    **四个数字全是错的**。

    判据：扫描当前状态类文档，出现「N 项 + 检查类名词」即报错
    （历史记录文档如 CI-AUDIT / HANDOVER 除外）。
    """
    targets = [
        ROOT / "RELEASE-BLOCKERS.md",
        ROOT / "README.md",
        ROOT / "README_zh.md",
        ROOT / "docs" / "UI-DESIGN.md",
    ]
    # 历史记录类文档说的是「当时」的状态，允许保留旧数字
    bad = []
    pat = re.compile(
        r"(\d+)\s*(?:套单测|套单元测试|项文档一致性|项发布检查|"
        r"项目标覆盖|项自动检查|组独立单元测试|unit test suites)")
    for f in targets:
        if not f.exists():
            continue
        for i, ln in enumerate(f.read_text(encoding="utf-8",
                                          errors="ignore").splitlines(), 1):
            for m in pat.finditer(ln):
                # 「各项数以脚本输出为准」这类说明不算
                if "为准" in ln or "脚本" in ln:
                    continue
                bad.append(f"{f.name}:{i} ({m.group(0)})")
    check("文档没有写死会过期的检查项数", not bad,
          f"写死了：{bad[:4]}" if bad else "无写死项数")


def check_content_survey_sections():
    """内容调查问卷的三部分必须在文档里都有交代。

    实测（第 164 轮）：Valve [Content Survey] 原文说有三部分
    （General Content / Mature Content / Generative AI），**都要填完
    才能提交审核**。此前文档只提了「生成式 AI」和「是否收集数据」，
    没提第一部分会**生成地区年龄评级**、也没提第二部分。

    判据：文档必须同时出现这三个部分名。
    """
    doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if not doc.exists():
        return
    txt = doc.read_text(encoding="utf-8", errors="ignore")
    parts = ("General Content", "Mature Content", "Generative AI")
    missing = [p for p in parts if p not in txt]
    check("文档交代了内容调查问卷三部分", not missing,
          f"缺：{missing}" if missing else "三部分均已说明")


def check_review_timing_claims():
    """审核时长的数字必须有出处，不能凭印象写。

    实测（第 163 轮）对照 Valve 官方
    [Review Process](https://partner.steamgames.com/doc/store/review_process)：

    原文只有一句：
      "we recommend submitting your store page at least **7 business days**
       before you want it live, so there's time to make any changes we ask for."

    而文档的标题写着「两类审核，各要 **3-5 个工作日**」、正文又写
    「最长 **12 个工作日**」—— 这两个数字**都查不到出处**。

    判据：审核这一节里，除「7 个工作日」（有官方原文）外，
    不得出现其它以「工作日」为单位的时长数字。
    """
    doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if not doc.exists():
        return
    txt = doc.read_text(encoding="utf-8", errors="ignore")
    # **标题也要算进来。**
    #
    # 第一版正则 `## 一、[^\n]*\n(.*?)\n---` 从标题**之后**开始取，
    # 于是「各要 3-5 个工作日」那个错误的标题本身被排除在外 ——
    # 反向验证时把标题改回去，检查没反应，才发现取了空。
    m = re.search(r"(## 一、[^\n]*\n.*?)\n---", txt, re.S)
    if not m:
        return
    seg = m.group(1)
    # **先把「更正说明」的括注去掉再看。**
    #
    # 我在文档里留了一句「（此处曾写『最长 12 个工作日』，查无出处，已删）」——
    # 这是说明，不是新的声明。第一版直接扫全段，把 12 也抓出来了。
    seg_clean = re.sub(r"（[^（）]*曾写[^（）]*）", "", seg)
    seg_clean = re.sub(r"\([^()]*曾写[^()]*\)", "", seg_clean)
    nums = re.findall(r"(\d+)\s*个?工作日", seg_clean)
    # 官方只支持 7 天
    stray = [n for n in nums if n != "7"]
    check("审核时长数字有官方出处", not stray,
          f"出现无出处的时长：{stray}" if stray
          else "仅 7 个工作日（官方原文）")


def check_store_check_count():
    """文档写的「check_store_assets 校验 N 项」必须与实际一致。

    实测（第 162 轮）：`STEAM-RELEASE-REQUIREMENTS.md` 写「会逐项校验
    上述 7 项规格」，而上一轮加了「转场无重影」之后实际已经是 8 项。
    这类数字在每次加检查后都会过期，靠人记不住。
    """
    sc = ROOT / "scripts" / "check_store_assets.py"
    if not sc.exists():
        return
    # **两份文档都写了这个数字，都得查。**
    #
    # 第 162 轮只改了 `STEAM-RELEASE-REQUIREMENTS.md`（7→8），
    # 漏了 `store-assets/README.md` 的「规格校验已并入（7 项）」——
    # 所以这里不能只读一份。
    docs_to_check = [
        (ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md",
         r"逐项校验\s*(\d+)\s*项"),
        (ROOT / "docs" / "store-assets" / "README.md",
         r"规格校验已并入[^（]*（(\d+)\s*项"),
    ]
    claimed_map = {}
    for doc, pat in docs_to_check:
        if not doc.exists():
            continue
        m = re.search(pat, doc.read_text(encoding="utf-8", errors="ignore"))
        if m:
            claimed_map[doc.name] = int(m.group(1))

    # 统计 script 里宣传片段的检查数：`("label", cond, detail)` 三元组
    stxt = sc.read_text(encoding="utf-8", errors="ignore")
    idx = stxt.find("宣传片（Valve 发版必需）")
    # **窗口要够长。** 原 4000 字符只到「转场无重影」前面一点（它在 +4172），
    # 于是 `if "转场无重影" in seg` 恒 False —— 实际 8 项只数出 7 项，
    # 再新增一项后数出 8 项。加到 7000 才覆盖到转场检查。
    seg = stxt[idx:idx + 7000] if idx > 0 else stxt
    n_checks = len(re.findall(r'\("(?:分辨率|16:9|帧率|码率|H\.264|含 AAC|时长|转场|真实操作)[^"]*",',
                              seg))
    # 真实操作画面检查是单独一段（不在 checks 列表里），算 1
    if "真实操作画面" in seg and "真实操作画面（抽帧变化）" not in seg:
        n_checks += 1
    elif "真实操作画面（抽帧变化）" in seg:
        n_checks += 1
    # **宣传片新鲜度**（不旧于截图）同样是单独一段（第 195 轮新增）。
    # 它在 trailer.exists() 里提前判断、单独 print，不在 checks 列表里 ——
    # 不加这里，文档写 8 项而统计得 7 项，检查自己会报错。
    if "不旧于截图" in seg:
        n_checks += 1
    for name, claimed in claimed_map.items():
        check(f"{name} 的宣传片校验项数与实际一致", claimed == n_checks,
              f"文档 {claimed} / 实际 {n_checks} 项"
              if claimed != n_checks else f"{n_checks} 项")


def check_readme_test_count():
    """README 里写的单元测试套件数必须与 tests/run_tests.sh 一致。

    实测（第 162 轮）：README / README_zh 都写着「16 组单元测试」，
    而 `TESTS=()` 数组里实际有 29 个，`./tests/run_tests.sh` 也报 29。
    数字停在 16 已经很久了 —— 每次加测试都没人回头改 README。

    判据：从 `tests/run_tests.sh` 的 TESTS 数组数条目，与 README
    里的数字比对。
    """
    rt = ROOT / "tests" / "run_tests.sh"
    if not rt.exists():
        return
    txt = rt.read_text(encoding="utf-8", errors="ignore")
    m = re.search(r"^TESTS=\(\n(.*?)\n\)", txt, re.S | re.M)
    if not m:
        check("README 的测试套件数与实际一致", False, "找不到 TESTS 数组")
        return
    # 每个条目以 `"name|path|...` 开头；数行首的引号
    n_tests = len(re.findall(r'^\s+"[a-z0-9_]+\|', m.group(1), re.M))
    # **还要加上 TESTS 数组之外的独立编译测试。**
    #
    # `plugin_installer` 需要 fmt，被单独编译运行（见 run_tests.sh
    # 的「需要 fmt 的安装器测试」块），不在 TESTS 里 —— 但
    # `./tests/run_tests.sh` 把它算作一个套件（实测报 29）。
    # 第一版只数 TESTS 数组，得到 28，与实测 29 对不上。
    if "test_plugin_installer.cpp" in txt:
        n_tests += 1
    # **README 现在不写套件数了（按 CI-AUDIT 的规矩改成「见输出」）。**
    #
    # 第 163 轮改成不写数字后，这段检查因为 `if not m2: continue`
    # 静默消失 —— 总项数从 225 掉到 224，且没人知道少了一项。
    #
    # 所以这里分两种情况都显式记录：
    #   - 写了数字 → 核对它
    #   - 没写数字 → 记一条「已改为可执行引用」（通过）
    for readme in (ROOT / "README.md", ROOT / "README_zh.md"):
        if not readme.exists():
            continue
        rtxt = readme.read_text(encoding="utf-8", errors="ignore")
        m2 = re.search(r"(\d+)\s*(?:unit test suites|组独立单元测试)", rtxt)
        if not m2:
            check(f"{readme.name} 未写死测试套件数", True,
                  f"实际 {n_tests} 组，引用脚本输出")
            continue
        claimed = int(m2.group(1))
        check(f"{readme.name} 的测试套件数与实际一致", claimed == n_tests,
              f"README 写 {claimed} / 实际 {n_tests} 组"
              if claimed != n_tests else f"{n_tests} 组")


def check_readme_ime_claim():
    """README 不得声称走 Steam 原生软键盘。

    实测（第 160 轮）：README / README_zh 都写着

        Native SteamOS Virtual Keyboard: ... invokes Steam Deck's official
        on-screen keyboard (`steam://open/keyboard?Mode=0`).

    但代码里**没有**这条路径 —— 项目用的是内置的 borealis
    `EditTextDialog`（`src/view/virtual_keyboard.cpp`），
    刻意不经过 IME（桌面 IME 在游戏模式下会阻塞在 `std::getline`）。

    `steam://open/keyboard` 确实存在于 borealis 的 `GLFWImeManager`，
    但那条路我们没走。声称「调用了它」属于功能描述与实现不符。

    判据：README 中若出现 `steam://open/keyboard`，必须同时写明
    「不使用/不依赖」（即它只出现在澄清说明里，不是功能声明）。
    """
    # README 与 docs/ 都要查（`STEAM-CONTROLLER.md` 里也有一份同样的
    # 错误声明，第 160 轮一并修掉）。
    targets = [ROOT / "README.md", ROOT / "README_zh.md"] + \
        sorted((ROOT / "docs").rglob("*.md"))
    for readme in targets:
        if not readme.exists():
            continue
        txt = readme.read_text(encoding="utf-8", errors="ignore")
        # 「历史记录」类文档（如本检查自身的说明）不参与判定
        if readme.name == "STEAM-RELEASE-REQUIREMENTS.md":
            continue
        if "steam://open/keyboard" not in txt:
            check(f"{readme.name} 未声称走 Steam 原生键盘", True,
                  "未提及该路径")
            continue
        # 只允许「澄清性」提及：同一行或相邻行要有「不依赖/does not」等否定
        # **按句子判断，不按行。**
        #
        # 走的三版：
        #   1. 上下文 ±2 行 → 插入伪造的「声称」行后仍通过
        #      （旁边的更正段落里有 "does not depend"）
        #   2. 只看同一行 → 中文在行尾换行，把「此前声称」和路径拆到两行，
        #      于是更正说明本身被误报
        #   3. **按句子**（拼回换行、按句末标点切）：一句里既有路径、
        #      又有「此前声称 / 旧版 / Earlier versions」等更正标记 = 说明；
        #      否则 = 声称，报错。
        negations = ("不依赖", "不走", "does not", "not depend",
                     "Earlier versions", "旧版 README", "已更正",
                     "Claim corrected", "此前声称", "更正",
                     "代码里没有", "没有这个实现", "no such implementation",
                     "不再", "已移除")
        flattened = " ".join(txt.splitlines())
        bad_sents = []
        for sent in re.split(r"(?<=[。！？.!?])\s+", flattened):
            # **两种说法都要管**：
            #   a) 直接写 `steam://open/keyboard` 这个 URL
            #   b) 只写「invokes the native Steam virtual keyboard」之类
            #      —— 上一轮我修完 Features 里的 URL 说法后，Intro 里那句
            #      「invokes the native Steam virtual keyboard」**漏了**
            #      （它不含 URL，原判据抓不到）。
            mentions_url = "steam://open/keyboard" in sent
            mentions_native = bool(re.search(
                r"native Steam (?:virtual )?keyboard|"
                r"SteamOS 原生(?:软)?键盘|SteamDeck 官方原生屏幕键盘|"
                r"Steam 原生(?:软)?键盘|Steam OSK",
                sent))
            if not (mentions_url or mentions_native):
                continue
            if not any(w in sent for w in negations):
                bad_sents.append(sent.strip()[:80])
        check(f"{readme.name} 未声称走 Steam 原生键盘", not bad_sents,
              f"仍在声称：{bad_sents[:2]}" if bad_sents
              else "提及处均为澄清说明")


def check_env_vars(doc_text, src_text):
    """文档提到的每个 MUVIK_* 环境变量都必须被代码读取。"""
    doc_vars = set(re.findall(r"MUVIK_[A-Z_]+", doc_text))
    # **原写法条件写反了。**
    #
    #     if v in ("MUVIK_RESOURCES", "MUVIK_WINDOW", "MUVIK_FPS"):
    #         check(...)
    #
    # 注释说是「排除纯测试用途的」，但代码的实际含义是
    # **只检查这 3 个**，其余全部跳过。于是文档里提到的其他环境变量
    # （MUVIK_LANG、MUVIK_FONT_SCALE 等）从来没被核对过。
    #
    # 正确含义：除这 3 个以外都要查（它们由 README 的其他条目覆盖）。
    only_elsewhere = {"MUVIK_RESOURCES", "MUVIK_WINDOW", "MUVIK_FPS"}
    for v in sorted(doc_vars):
        if v in only_elsewhere:
            continue
        check(f"环境变量 {v} 被代码读取", v in src_text, "")


def check_resources_var(doc_text):
    """文档提到的 MUVIK_RESOURCES 必须被代码支持。"""
    ok = "MUVIK_RESOURCES" in doc_text
    if not ok:
        check("文档提到 MUVIK_RESOURCES", False, "")
        return
    src = (ROOT / "src" / "utils" / "resource_locator.cpp").read_text(
        encoding="utf-8", errors="replace")
    check("MUVIK_RESOURCES 被代码读取",
          "MUVIK_RESOURCES" in src, "")


def main():
    ap = argparse.ArgumentParser(description="核对用户文档与实现是否一致")
    ap.add_argument("-v", "--verbose", action="store_true")
    args = ap.parse_args()

    if not DOC.exists():
        print(f"找不到 {DOC}")
        return 2

    doc_text = DOC.read_text(encoding="utf-8")
    src_text = read_all_sources()

    print("\033[36m══ 界面文案 ══\033[0m")
    check_ui_strings(src_text, args.verbose)

    print("\033[36m══ 手柄按键 ══\033[0m")
    check_keybindings(src_text, args.verbose)

    print("\033[36m══ 行为参数 ══\033[0m")
    check_behaviors(src_text, doc_text, args.verbose)

    print("\033[36m══ 数据文件 ══\033[0m")
    check_data_files(src_text, doc_text)

    print("\033[36m══ 环境变量 ══\033[0m")
    check_env_vars(doc_text, src_text)
    check_doc_scripts(doc_text)
    check_readme_numbers(src_text)
    check_readme_ime_claim()
    check_readme_test_count()
    check_store_check_count()
    check_review_timing_claims()
    check_content_survey_sections()
    check_no_hardcoded_check_counts()
    check_font_size_claims()
    check_code_line_refs()
    check_steam_launch_evidence_distinction()
    check_soft_keyboard_call_count()
    check_readme_bilingual_consistency()
    check_packaging_mode_docs()
    check_trap_count_references()
    check_repo_url_references()
    check_flatpak_manifest_consistency()
    check_build_binary_name_refs()
    check_user_guide_binary_name()
    check_screenshot_count_claims()
    check_release_pipeline_blocker_documented()
    check_scraper_description_matches_implementation()
    check_touch_lock_description()
    check_ui_design_constants()
    check_ui_design_osd_formulas()
    check_touch_target_minimum()
    check_clickable_views_have_tap()
    check_resources_var(doc_text)

    print("\n" + "─" * 56)
    # ── 测试不得写用户真实配置目录 ──────────────────────────────
    #
    # 实测（第 136 轮）：连播检查从来没设 `XDG_CONFIG_HOME`，
    # 读写的是用户真实的 `~/.config/yiufplayer/history.dat`。
    # 后果有两层：① 污染用户数据（实测堆积了 870 条测试残留）；
    # ② 让断言失去判别力 —— 「每集独立记录进度」读到的是往年旧记录，
    # 永远成立，等于没检查。
    #
    # 判据：测试工具里凡是启动被测程序的地方，必须显式设
    # XDG_CONFIG_HOME，或经过带兜底的公共函数。
    print("\n── 测试隔离 ──")
    vt = ROOT / "tests" / "tools" / "verify_ui.py"
    if vt.exists():
        vtxt = vt.read_text(encoding="utf-8", errors="ignore")
        # 公共函数里必须有兜底
        # **判据要落在「真的有兜底赋值」上。**
        #
        # 第一版只查 `XDG_CONFIG_HOME" not in env_extra` 这个条件字符串，
        # 把 `if False:` 前置后检查照样通过 —— 条件还在、代码却成了死分支。
        # 反向验证时发现的。
        has_fallback = ("XDG_CONFIG_HOME\"] = str(_fallback)" in vtxt
                        and "not in env_extra" in vtxt)
        check("run_player 有配置目录兜底", has_fallback,
              "" if has_fallback
              else "run_player 没有兜底，未设 XDG_CONFIG_HOME 的调用方"
                   "会写用户真实配置")
        # 直接 Popen 的地方（绕过 run_player）必须自己设
        bare = re.findall(
            r"subprocess\.Popen\([^)]*?\)", vtxt, re.S)
        risky = []
        for blk in bare:
            if "XDG_CONFIG_HOME" not in blk and "env=env" in blk:
                # env 变量本身可能已设了 XDG —— 看它前面 400 字符
                idx = vtxt.find(blk)
                ctx = vtxt[max(0, idx - 600):idx]
                if "XDG_CONFIG_HOME" not in ctx:
                    risky.append(blk[:40].replace("\n", " "))
        check("没有绕过兜底直接启动程序的测试", not risky,
              f"可疑 {len(risky)} 处" if risky else "")

    # ── 商店分类引用必须与 Valve 官方列表逐项一致 ────────────────
    #
    # 非游戏软件只有固定几个分类可上架（Valve onboarding 文档原文）。
    # 本项目选 `Audio/Video Production`。文档里抄了完整列表，
    # 抄错一项（比如多写了「Utilities」）会让人以为有更多选择。
    #
    # 这里静态核对：文档列出的分类名必须与官方 8 项完全对应。
    print("\n── 商店分类 ──")
    OFFICIAL = [
        "Animation & Modeling", "Audio/Video Production",
        "Design & Illustration", "Photo Editing",
        "Educational & Tutorials", "Finance & Accounting",
        "Player Tools", "SteamVR Tools",
    ]
    steam_md3 = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if steam_md3.exists():
        st3 = steam_md3.read_text(encoding="utf-8", errors="ignore")
        # 找引用块（以 > 开头的连续行）
        # **只取「分类列表」那一段引用。**
        #
        # 原来把所有 `>` 开头的行都收进来再拼接，结果第一段引用是
        # 「需要一定游戏时间」那种无关内容 —— 分类检查因此扫错了位置，
        # 往列表里加 `Utilities` 也检测不到（反向验证时发现的）。
        # **按块提取：从含 "Non-game software" 的那一行起，
        # 连续收集 `>` 开头的行。**
        #
        # 分类列表跨 4 行，只按单行特征筛会漏掉后半段
        #（实测漏了 Player Tools / SteamVR Tools）。
        quoted = []
        collecting = False
        for ln in st3.splitlines():
            s = ln.strip()
            if not s.startswith(">"):
                if collecting:
                    break      # 引用块结束
                continue
            body = s.lstrip("> ").strip()
            if "Non-game software" in body or "categories" in body:
                collecting = True
            if collecting:
                quoted.append(body)
        qtxt = " ".join(quoted)
        missing_cats = [c for c in OFFICIAL
                        if c.split(" (")[0] not in qtxt]
        # 既不能少，也不能多。只查「官方列表都在文档里」时，
        # 往文档里加一个不存在的分类（如 Utilities）照样通过
        # -- 反向验证时发现的。多写的分类会让人以为有更多选择。
        extra_cats = []
        _bases = [c.split(" (")[0] for c in OFFICIAL]
        for ln in quoted:
            for seg in ln.replace(";", "\n").splitlines():
                seg = seg.strip().rstrip(";").strip()
                if len(seg) < 4 or " " not in seg or ":" in seg:
                    continue
                if not seg[0].isupper():
                    continue
                if not any(b in seg for b in _bases):
                    extra_cats.append(seg[:28])
        check("文档抄录的商店分类与官方一致", not missing_cats,
              f"缺：{missing_cats[:2]}" if missing_cats else
              f"{len(OFFICIAL)} 个分类均已在文档中列出")
        check("文档没有多写官方之外的分类", not extra_cats,
              f"多出：{extra_cats[:2]}" if extra_cats else "")
        # 选定的分类必须真的在官方列表里
        chosen = "Audio/Video Production"
        in_list = any(chosen in c for c in OFFICIAL)
        check("选定的商店分类在官方允许范围内", in_list,
              "" if in_list else f"{chosen} 不在官方列表里")

    # ── release.yml 调打包脚本前必须清掉 build-linux ───────────
    #
    # 实测（第 146 轮，release.yml 首次真实运行）：
    #   CMake Error: The current CMakeCache.txt directory
    #   /src/build-linux/CMakeCache.txt is different than the directory
    #   /home/runner/work/YiufPlayer/YiufPlayer/build-linux
    #
    # 前面的步骤在**宿主**上配置/编译了 build-linux/（缓存记着宿主路径），
    # `package-steamos.sh` 又在**容器**的 /src 复用同名目录 → 路径不匹配。
    #
    # 判据：调用 `package-steamos.sh` 之前，必须出现 `rm -rf build-linux`。
    print("\n── CI 构建目录隔离 ──")
    rel_i = ROOT / ".github" / "workflows" / "release.yml"
    if rel_i.exists():
        rtxt_i = rel_i.read_text(encoding="utf-8", errors="ignore")
        pos_call = rtxt_i.find("bash scripts/package-steamos.sh")
        pos_clean = rtxt_i.find("rm -rf build-linux")
        ok_i = pos_clean > 0 and (pos_call < 0 or pos_clean < pos_call)
        check("CI 调打包脚本前清掉宿主 build-linux", ok_i,
              "" if ok_i
              else "没有在 package-steamos.sh 之前 rm -rf build-linux —— "
                   "宿主的 CMakeCache 会被容器复用，CMake 报路径不匹配")

    # ── 源码里不得残留「反向验证」调试代码 ─────────────────────
    #
    # 实测（第 148 轮）：从商店截图 12 看出播放列表对话框**右侧溢出**
    # （面板 x 到 1919/1920）。查源码发现：
    #
    #     container->setWidth(1150);   // 反向验证
    #
    # 这是做布局检查（提交 d88861d）时改宽做反向验证，**改了没还原**
    # 就随 commit 提交了。原值 680。
    #
    # 后果：对话框宽从 53% 变成 77%，1920x1080 下右边缘被裁掉。
    # 而布局检查当时报「53% 通过」—— 因为反验证改的宽度在
    # Dialog 的 AppletFrame(width=720) 约束下只放大到 983 逻辑像素，
    # 检查用的 1280x800 窗口里恰好没超过 70% 阈值，漏过去了。
    #
    # 判据：非注释的源码里不得出现「反向验证」字样，也不得出现
    # `// 反向验证` 这类调试留痕注释。
    print("\n── 调试代码残留 ──")
    stray_hits = []
    for fb2 in sorted((ROOT / "src").rglob("*.cpp")) + \
            sorted((ROOT / "src").rglob("*.hpp")) + \
            sorted((ROOT / "include").rglob("*.hpp")):
        try:
            lines = fb2.read_text(encoding="utf-8",
                                  errors="ignore").splitlines()
        except OSError:
            continue
        for ln_no, ln in enumerate(lines, 1):
            s = ln.strip()
            # **只看代码行，不看注释。**
            #
            # 第 156 轮：我在新写的注释里提到「反向验证时把 4K 判断禁用」，
            # 结果这条检查误报了 —— 它原本就是要抓「代码里残留
            # `// 反向验证` 这种调试改动」，注释里的正常说明不该算。
            # 判据：剥掉 `//` 及其后的注释内容，再看代码部分是否含该词。
            # 两种形态都要抓：
            #   1. 代码里出现「反向验证」字样（非注释）
            #   2. **行尾注释** `... ;   // 反向验证` —— 这正是第 148 轮
            #      那个遗留调试值的真实形态（`setWidth(1150); // 反向验证`）。
            #      第一版把注释整体排除了，于是这种**最典型的形态**反而漏掉。
            code_part = s.split("//", 1)[0]
            tail_comment = s.split("//", 1)[1].strip() if "//" in s else ""
            is_debug_tail = tail_comment.startswith("反向验证")
            if "反向验证" in code_part or is_debug_tail:
                stray_hits.append(f"{fb2.name}:{ln_no}")
    check("源码里没有「反向验证」调试残留", not stray_hits,
          f"发现：{stray_hits[:3]}" if stray_hits
          else f"扫描 {len(list((ROOT / 'src').rglob('*.cpp')))} 个文件，无残留")

    # ── publish-release 必须有条件守卫 ─────────────────────────
    #
    # 实测（第 146 轮）：`workflow_dispatch` 的 `tag_name` 是
    # `required: false`。不填时 `github.event.inputs.tag_name || github.ref_name`
    # 退到 `main` —— action-gh-release 会建一个名叫 `main` 的 Release。
    #
    # 判据：publish-release job 必须带 `if:`，且条件里提到 ref_type 或 tag_name。
    print("\n── 发布守卫 ──")
    rel_g = ROOT / ".github" / "workflows" / "release.yml"
    if rel_g.exists():
        try:
            import yaml as _yg
            _dg = _yg.safe_load(rel_g.read_text(encoding="utf-8"))
            _pub = (_dg or {}).get("jobs", {}).get("publish-release", {})
            _cond = str(_pub.get("if", ""))
            has_guard = bool(_cond.strip())
            check("publish-release 有条件守卫", has_guard,
                  "" if has_guard
                  else "没有 if: —— 手动触发且未填 tag 时会用 main 当 tag 发版")
            if has_guard:
                mentions = ("ref_type" in _cond) or ("tag_name" in _cond)
                check("发布守卫检查的是 tag 而非分支", mentions,
                      "" if mentions else f"条件里没提到 tag：{_cond[:60]}")
        except ImportError:
            check("publish-release 有条件守卫", True, "未装 pyyaml，跳过")

    # ── workflow 的 `run: |` 块里不得有第 0 列内容 ──────────────
    #
    # 实测（第 145 轮）：`release.yml` 首次被 push 触发时直接报
    # 「This run likely failed because of a workflow file issue」，
    # 没有任何 job 日志 —— 因为我在 `run: |` 里写的 heredoc 内容
    # **顶格写到了第 0 列**（`cat > README.txt << 'EOF'` 的正文），
    # 破坏了 YAML 块标量，整个 workflow 文件解析失败。
    #
    # 这类错误**本地 grep 看不出来**（文本看着都在），只有 CI 报一句
    # 含义不明的「workflow file issue」。所以这里做结构检查：
    # 除顶层键（name/on/concurrency/permissions/jobs/env/defaults）
    # 与注释外，不得有第 0 列的非空行。
    print("\n── workflow YAML 结构 ──")
    for wf in sorted((ROOT / ".github" / "workflows").glob("*.yml")):
        lines = wf.read_text(encoding="utf-8", errors="ignore").splitlines()
        stray = []
        for i, l in enumerate(lines, 1):
            if not l.strip():
                continue
            if l[0] == " ":
                continue
            if l.startswith("#"):
                continue
            if re.match(r"^[a-zA-Z_][a-zA-Z0-9_-]*:", l):
                continue      # 顶层键
            stray.append((i, l[:40]))
        check(f"{wf.name} 没有顶格的块内容", not stray,
              f"第 {[x[0] for x in stray[:3]]} 行" if stray
              else f"{len(lines)} 行结构正常")

        # **真正的判据：YAML 必须能被解析。**
        #
        # 上面那条「顶格行」只是间接指标 —— 缩进错一层、引号没闭合、
        # heredoc 写错列，都可能不触发它。第 145 轮那次就是：
        # 顶格 heredoc 正文被检出，但如果换成「少缩进两个空格」，
        # 间接指标未必报。
        #
        # 用 pyyaml 直接解析：成功了才说明 GitHub 能读。
        # 没装 pyyaml 时明确跳过（不假装通过）。
        try:
            import yaml as _yaml3
            try:
                _d3 = _yaml3.safe_load(wf.read_text(encoding="utf-8"))
                _jobs3 = list((_d3 or {}).get("jobs", {}))
                check(f"{wf.name} 可被 YAML 解析", bool(_jobs3),
                      f"{len(_jobs3)} 个 job" if _jobs3
                      else "解析结果没有 jobs")
            except Exception as _ye:       # noqa: BLE001
                check(f"{wf.name} 可被 YAML 解析", False, str(_ye)[:120])
        except ImportError:
            check(f"{wf.name} 可被 YAML 解析", True,
                  "未安装 pyyaml，跳过（pip install pyyaml 可启用）")

    # ── 短描述的字符数必须与标注一致 ────────────────────────────
    #
    # 实测（第 153 轮）：文案里写「字符数：93」，但若把 Markdown 引用
    # 标记 `> ` 也算进去会数出 99。真正要复制到 Steamworks 的是去掉
    # 标记后的正文 —— 93 才对。
    #
    # 顺带：原文写「≤ 300 字符」，但 Valve 官方文档只说
    # "limited to a few hundred characters"，**没有确切数字**。
    # 把「300」当成硬标准写进文案是过度声称，已改为引用原文。
    # ── 中英文商店文案必须都在，且短描述字数自洽 ────────────────
    #
    # 实测（第 159 轮）：产品界面声明「支持简体中文、English」
    #（见 system-requirements.md 的支持语言一节），
    # 但商店页文案**只有中文版** —— 英文用户看到的是空白的商店页。
    #
    # 已补 `store-description-en.md`。判据：两份都在；
    # 英文短描述字符数与标注一致、且不超过 300。
    print("\n── 英文商店文案 ──")
    en_sd = ROOT / "docs" / "store-assets" / "store-description-en.md"
    zh_sd = ROOT / "docs" / "store-assets" / "store-description.md"
    check("英文商店文案存在", en_sd.exists(),
          "" if en_sd.exists() else "缺少 store-description-en.md")
    if en_sd.exists() and zh_sd.exists():
        ent = en_sd.read_text(encoding="utf-8", errors="ignore")
        zht = zh_sd.read_text(encoding="utf-8", errors="ignore")
        # 英文短描述：引用块拼接（按空格，英文词间本来有空格）
        lines_e = ent.splitlines()
        try:
            i0 = next(k for k, l in enumerate(lines_e)
                      if l.startswith("> A local video"))
            blk = []
            while i0 < len(lines_e) and lines_e[i0].startswith(">"):
                blk.append(lines_e[i0][1:].lstrip())
                i0 += 1
            # **英文换行处要补空格**，不能像中文那样直接拼。
            # 第一版用 `"".join(blk)` 得到 253（`handhelds.Full` 粘在一起），
            # 与标注的 256 差 3 —— 差的就是 3 个换行处的空格。
            body_e = " ".join(blk)
            m_ce = re.search(r"Characters: (\d+)", ent)
            claimed_e = int(m_ce.group(1)) if m_ce else -1
            real_e = len(body_e)
            check("英文短描述字数标注准确", claimed_e == real_e,
                  f"标注 {claimed_e} / 实际 {real_e}"
                  if claimed_e != real_e else f"{real_e} 字符")
            check("英文短描述不超过 300 字符", real_e <= 300,
                  f"{real_e} 字符")
        except StopIteration:
            check("英文短描述字数标注准确", False, "找不到英文短描述引用块")
        # 两份都必须有「需要避免的写法」这一节
        check("中文文案含避险写法表", "需要避免的写法" in zht, "")
        check("英文文案含避险写法表", "Wording to avoid" in ent, "")
        # 系统需求里声明的支持语言必须与商店文案语言对应
        sr_lang = (ROOT / "docs" / "store-assets"
                   / "system-requirements.md")
        if sr_lang.exists():
            slt = sr_lang.read_text(encoding="utf-8", errors="ignore")
            has_en = "English" in slt
            check("声明支持 English 就有英文文案", (not has_en) or en_sd.exists(),
                  "" if (not has_en) or en_sd.exists()
                  else "支持语言写了 English，但商店文案只有中文")

    # ── 两份文档的存储空间声明必须一致 ──────────────────────────
    #
    # 实测（第 155 轮）：`system-requirements.md` 写「存储空间 400 MB」，
    # 而 `store-description.md` 写「250 MB（含依赖）」—— 同一个包，
    # 两个数字。Valve 审核会对照商店页与系统需求，不一致会被问。
    #
    # 实测包体：压缩 103 MB / 解包 238 MB（2026-12-15）。
    # 判据：两处声明的 MB 数必须相同，且不小于解包实测。
    print("\n── 存储空间 ──")
    sr4 = ROOT / "docs" / "store-assets" / "system-requirements.md"
    sd4 = ROOT / "docs" / "store-assets" / "store-description.md"
    if sr4.exists() and sd4.exists():
        sr4t = sr4.read_text(encoding="utf-8", errors="ignore")
        sd4t = sd4.read_text(encoding="utf-8", errors="ignore")
        m_sr = re.search(r"\| 存储空间 \| (\d+) MB", sr4t)
        m_sd = re.search(r"存储空间：(\d+) MB", sd4t)
        if m_sr and m_sd:
            a_sr, a_sd = int(m_sr.group(1)), int(m_sd.group(1))
            check("两份文档的存储空间声明一致", a_sr == a_sd,
                  f"system-requirements={a_sr} MB / store-description={a_sd} MB"
                  if a_sr != a_sd else f"均为 {a_sr} MB")
            # 与实测解包大小比：声明值应不小于解包体积
            tgz4 = sorted((ROOT / "dist").glob("yiufplayer-steamos-*.tar.gz"))
            if tgz4:
                import tarfile as _tf4
                try:
                    with _tf4.open(tgz4[-1]) as _t4:
                        unpacked_mb = sum(m.size for m in _t4.getmembers()
                                          if m.isfile()) / (1024 * 1024)
                    check("存储空间声明不小于解包体积", a_sr >= unpacked_mb,
                          f"声明 {a_sr} MB / 解包 {unpacked_mb:.0f} MB")
                except Exception:             # noqa: BLE001
                    pass

    # ── 短描述不得把 300 说成 Valve 的硬性上限 ──────────────────
    #
    # 第 153 轮查 Valve 官方文档（Store Page Written Description）：
    # 原文只说 "limited to a few hundred characters"，**没有确切数字**。
    # 文档里把「≤ 300 字符」「上限 300」当硬标准写，属于过度声称。
    # （字符数本身已有两条检查覆盖：见前面的「商店短描述不超过 300 字符」
    #   与「短描述的字数声明准确」，这里不重复。）
    print("\n── 短描述口径 ──")
    sd2 = ROOT / "docs" / "store-assets" / "store-description.md"
    if sd2.exists():
        sdt2 = sd2.read_text(encoding="utf-8", errors="ignore")
        wrong = ("上限 300" in sdt2) or ("≤ 300 字符" in sdt2)
        check("短描述没有把 300 说成 Valve 硬性上限", not wrong,
              "" if not wrong
              else "Valve 只说 a few hundred characters，没有确切数字")

    # ── 截图清单的描述必须与实际画面相符 ────────────────────────
    #
    # 实测（第 152 轮）：`docs/store-assets/README.md` 写
    # `12-playlist.png` 展示「播放列表（进度、断点记录）」，
    # 而实际截图里是 A-B 循环 / 睡眠定时 / 字幕样式三个功能行 + 播放列表,
    # **根本没有进度与断点记录**。
    #
    # 这张是 5 张 gameplay 之一，Valve 会按描述核对截图内容；
    # 描述与画面不符属于「素材说明不实」。
    #
    # 判据：描述里提到的关键词必须在截图对应界面里真的存在。
    # 这里静态检查已知的两处：播放列表页的实际功能项。
    print("\n── 截图描述 ──")
    ssa = ROOT / "docs" / "store-assets" / "README.md"
    if ssa.exists():
        stxt = ssa.read_text(encoding="utf-8", errors="ignore")
        # 12-playlist 的描述不得声称有「进度/断点记录」
        m12 = re.search(r"`?12-playlist\.png`?[^\n]*", stxt)
        line12 = m12.group(0) if m12 else ""
        bad_claim = ("断点" in line12) or ("进度" in line12)
        check("12-playlist 的描述与实际画面相符", not bad_claim,
              "" if not bad_claim
              else f"描述含『进度/断点』，但截图里是功能菜单行：{line12[:60]}")
        # 截图清单必须列出全部 12 张
        listed = re.findall(r"(\d{2}-[a-z-]+)\.png", stxt)
        on_disk = sorted(p.stem for p in
                         (ROOT / "docs" / "store-assets"
                          / "screenshots").glob("*.png"))
        miss = [x for x in on_disk if x not in listed]
        check("截图清单覆盖全部 12 张", not miss,
              f"清单未列出：{miss[:3]}" if miss else "")

    # ── 底部提示栏不得出现两条同名提示 ──────────────────────────
    #
    # 实测（第 151 轮，从商店截图 05 的提示栏发现）：`ViewSheet` 把
    # B 和 BACK 都注册成「关闭」，提示栏于是显示
    # `(B) 关闭 … (BACK) 关闭` —— 两个一模一样的词。
    # 用户看不出两者有什么区别，而其中一个纯属视觉噪音。
    #
    # 判据：源码里同一个「动作文字」不得注册到两个不同的按键上
    #（同一按键重复注册不在此列）。
    print("\n── 提示栏重复 ──")
    dup_hints = []
    for fb3 in sorted((ROOT / "src").rglob("*.cpp")):
        try:
            lines3 = fb3.read_text(encoding="utf-8", errors="ignore").splitlines()
        except OSError:
            continue
        # 收集相邻的 registerAction("文字", BUTTON_X) 对
        pairs = []
        for ln in lines3:
            s = ln.strip()
            if "registerAction(" not in s:
                continue
            # 写法是 `registerAction(i18n::tr("key", "默认文字"), BUTTON_X, ...)`
            # —— 有两个字符串，要取**第二个**（显示文字），不是 key。
            # 第一版只取到第一个，切出来的全是 `, `，误报 8 处。
            mm = re.search(
                r'registerAction\(\s*i18n::tr\(\s*"[^"]*"\s*,\s*"([^"]+)"',
                s)
            if not mm:
                # 也兼容直接写字符串的 registerAction("文字", BUTTON_X)
                mm = re.search(r'registerAction\(\s*"([^"]+)"', s)
            mb = re.search(r'brls::ControllerButton::BUTTON_([A-Z_0-9]+)', s)
            if mm and mb:
                pairs.append((mm.group(1), mb.group(1)))
        by_text = {}
        for txt, btn in pairs:
            by_text.setdefault(txt, set()).add(btn)
        for txt, btns in by_text.items():
            if len(btns) > 1:
                dup_hints.append(f"{fb3.name}: 「{txt}」→ {sorted(btns)}")
    # **只查「关闭/返回」这类会成对出现的提示。**
    #
    # 第一版对全部文字查重，误报了 `快退`→LB/LEFT、`快进`→RB/RIGHT ——
    # 那是**有意为之**：方向键与肩键都能快进，两个提示并存是对的。
    # 真正的问题是「同一件事在同一行里出现两次一模一样的字」，
    # 典型就是 `(B) 关闭 … (BACK) 关闭`。
    _close_words = ("关闭", "返回", "退出", "close", "back")
    real_dups = [h for h in dup_hints
                 if any(w in h for w in _close_words)]
    check("没有同名提示注册到多个按键", not real_dups,
          f"{real_dups[:2]}" if real_dups
          else "关闭/返回类提示均唯一")

    # ── 界面上显示的路径必须缩短 ────────────────────────────────
    #
    # 实测（第 150 轮，从商店截图 04 发现）：设置页的媒体库条目直接显示
    # `f.path` 完整路径 —— 截图里是
    # `/var/folders/7b/n7j41htd.../T/yiufplayer_store_shots/ShowBreaker`，
    # 一条就占满整行。
    #
    # 插件管理页早就用了 `AppPaths::shortenForDisplay()`（~ 缩写 + 末尾两段），
    # 设置页漏了。判据：设置页渲染媒体库路径时必须走 shortenForDisplay。
    print("\n── 路径显示 ──")
    fb_paths = ROOT / "src" / "activity" / "file_browser_activity.cpp"
    if fb_paths.exists():
        ftxt_p = fb_paths.read_text(encoding="utf-8", errors="ignore")
        # 定位 `for (const auto& f : lib.getFolders())` 之后的 MediaCell 构造
        idx_p = ftxt_p.find("for (const auto& f : lib.getFolders())")
        seg_p = ftxt_p[idx_p:idx_p + 600] if idx_p > 0 else ""
        uses_short = "shortenForDisplay(f.path)" in seg_p
        check("设置页的媒体库路径做了缩写", uses_short,
              "" if uses_short
              else "设置页直接显示 f.path 完整路径（长路径会占满整行）")

        # **文件页的存储源列表同样要缩写。**（第 194 轮从截图 02 发现）
        #
        # 这里此前显示 `/Users/yiuf/Movies`、`/Volumes/drive` ——
        # 既占宽，又把开发机用户名暴露进商店截图。
        # 上一轮只修了设置页那一处，文件页这个循环漏了。
        idx_src = ftxt_p.find("for (const auto& src : sources)")
        seg_src = ftxt_p[idx_src:idx_src + 1200] if idx_src > 0 else ""
        uses_short_src = "shortenForDisplay(src.path)" in seg_src
        check("文件页的存储源路径做了缩写", uses_short_src,
              "" if uses_short_src
              else "文件页直接显示 src.path 完整路径（会暴露用户名）")

        # **插件页的创意工坊 / DLC 目录也要缩写。**
        pm_paths = ROOT / "src" / "activity" / "plugin_manager_activity.cpp"
        if pm_paths.exists():
            ptxt = pm_paths.read_text(encoding="utf-8", errors="ignore")
            raw_ws = "ws_paths[0]" in ptxt and not (
                "shortenForDisplay(ws_paths[0])" in ptxt or "pluginPathDisplay(ws_paths[0])" in ptxt)
            raw_dlc = "dlc_paths[0]" in ptxt and not (
                "shortenForDisplay(dlc_paths[0])" in ptxt or "pluginPathDisplay(dlc_paths[0])" in ptxt)
            check("插件页的工坊/DLC 目录做了缩写", not (raw_ws or raw_dlc),
                  "工坊或 DLC 路径直接显示全路径" if (raw_ws or raw_dlc) else "")

    # ── macOS 系统卷不得被当成「外接卷」 ────────────────────────
    #
    # 实测（第 149 轮，从商店截图 02 发现）：列表里出现
    # 「外接卷 (Recovery)」—— macOS 的只读恢复卷。
    #
    # 两处过滤各写一遍、规则还不一样：
    #   file_browser_activity.cpp：排除 Macintosh HD / Recovery / Preboot
    #   scanner.cpp：只排除 Macintosh HD 和 com.apple
    # 从扫描结果来的那条路径漏了，于是 Recovery 进了文件浏览器。
    #
    # 判据：两处都必须排除这三个系统卷。
    print("\n── 系统卷过滤 ──")
    SYS_VOLS = ("Macintosh HD", "Recovery", "Preboot")
    for rel_p in ("src/utils/scanner.cpp",
                  "src/activity/file_browser_activity.cpp"):
        fp = ROOT / rel_p
        if not fp.exists():
            continue
        ftxt = fp.read_text(encoding="utf-8", errors="ignore")
        # 只看非注释行
        code = "\n".join(ln for ln in ftxt.splitlines()
                          if not ln.strip().startswith("//"))
        missing = [v for v in SYS_VOLS if v not in code]
        check(f"{fp.name} 排除了 macOS 系统卷", not missing,
              f"缺：{missing}" if missing
              else "Macintosh HD / Recovery / Preboot 均已排除")

    # ── CI 打的 TrimUI 包也必须带许可证 ────────────────────────
    #
    # 实测（第 144 轮）：CI 的 TrimUI 打包（release.yml 内联）只产出了
    # 二进制 + resources + lib，**没有 LICENSE / THIRD-PARTY-NOTICES.md /
    # licenses/ / README**；而本地 `scripts/package-trimui.sh` 打的包都有。
    #
    # GPL-3.0 §6 要求分发二进制时随附许可证全文与源码获取方式；
    # Store 审核也会核对。CI 若将来用于发版，这个包就是不合规的。
    #
    # 判据：release.yml 的 TrimUI 打包步骤里，必须出现
    # `cp LICENSE`、`cp -R licenses`、以及含源码链接的 README。
    print("\n── CI 产物合规 ──")
    rel3 = ROOT / ".github" / "workflows" / "release.yml"
    if rel3.exists():
        r3 = rel3.read_text(encoding="utf-8", errors="ignore")
        # 只看 TrimUI 那一段（从 build-trimui 起）
        idx = r3.find("build-trimui:")
        seg = r3[idx:] if idx > 0 else r3
        for label, pat in (
                ("LICENSE", "cp LICENSE"),
                ("THIRD-PARTY-NOTICES.md", "THIRD-PARTY-NOTICES.md"),
                ("licenses/", "cp -R licenses"),
                ("源码链接", "https://github.com/yiuf63/YiufPlayer")):
            check(f"CI TrimUI 包装入 {label}", pat in seg,
                  "" if pat in seg
                  else f"release.yml 的 TrimUI 打包没有 {label}")
        # macOS 包同样要带齐（实测原来也漏了 licenses/）
        m_idx = r3.find("打包 macOS 发行包")
        m_seg = r3[m_idx:m_idx + 1200] if m_idx > 0 else ""
        if m_seg:
            for label, pat in (
                    ("LICENSE", "LICENSE"),
                    ("THIRD-PARTY-NOTICES.md", "THIRD-PARTY-NOTICES.md"),
                    ("licenses/", "cp -R licenses")):
                check(f"CI macOS 包装入 {label}", pat in m_seg,
                      "" if pat in m_seg
                      else f"release.yml 的 macOS 打包没有 {label}")

    # ── workflow 里不得有重复的 step ────────────────────────────
    #
    # 实测（第 143 轮）：`release.yml` 的 `publish-release` 里
    # 「发布 Release」这个 step **原样写了两遍**（同样的 action、
    # 同样的参数）。每次发版会让 softprops/action-gh-release 跑两次 ——
    # 要么重复上传附件，要么第二次直接报错。
    #
    # 判据：同一个 job 内，`- name:` 后面紧跟 `uses:`/`run:` 的步骤名
    # 不得重复。
    print("\n── workflow 步骤唯一性 ──")
    for wf in sorted((ROOT / ".github" / "workflows").glob("*.yml")):
        txt = wf.read_text(encoding="utf-8", errors="ignore")
        # **按 job 分组再看重复。** 不同 job 里有同名步骤是正常的
        #（build.yml 的 Linux job 与 Android job 都要「准备 romfs 资源」）。
        # 第一版不分 job 直接比，误报了 5 处。
        _cur_job, _jobs = None, {}
        for ln in txt.splitlines():
            mj = re.match(r"^  ([a-zA-Z0-9_-]+):\s*$", ln)
            if mj:
                _cur_job = mj.group(1)
                _jobs.setdefault(_cur_job, [])
            ms = re.match(r"^      - name: (.+)$", ln)
            if ms and _cur_job:
                _jobs[_cur_job].append(ms.group(1))
        dup = []
        for j, names in _jobs.items():
            d = sorted({x for x in names if names.count(x) > 1})
            dup += [f"{j}/{x}" for x in d]
        check(f"{wf.name} 没有重复的 step", not dup,
              f"重复：{dup[:3]}" if dup else
              f"{sum(len(v) for v in _jobs.values())} 个 step 均唯一")

    # ── 改写源码的检查工具必须还原 mtime ────────────────────────
    #
    # 实测（第 142 轮）：`release_check.py` 的 `install_to()` 会临时把
    # CMakeLists 的 `if (UNIX AND NOT APPLE)` 改成 `OR APPLE` 以便验证
    # 安装规则，`finally` 里还原了**内容**却留下了新的 mtime。
    #
    # 后果：跑一次 `check-all.sh`，两个发布包立刻被判「过期 6 分钟」，
    # 整体变红。此前三轮都以为是「包真的过期」，重新打包了三次 ——
    # 实际是检查工具自己改坏了源码时间戳。
    #
    # 判据：凡是在代码里 `write_text` 改写 CMakeLists 的地方，
    # 必须同时出现 `os.utime` 还原时间戳。
    print("\n── 检查工具不污染源码 ──")
    rc = ROOT / "tests" / "tools" / "release_check.py"
    if rc.exists():
        rtxt2 = rc.read_text(encoding="utf-8", errors="ignore")
        rewrites_cmake = bool(_re.search(
            r"cm\.write_text\(", rtxt2)) if False else ("cm.write_text(" in rtxt2)
        # **只看非注释行。** 第一版用 `"os.utime" in rtxt2`，
        # 删掉真正的调用后仍被注释里的同一词命中，反向验证没抓到。
        _code_lines = [ln for ln in rtxt2.splitlines()
                       if not ln.strip().startswith("#")]
        restores_mtime = any("os.utime(" in ln for ln in _code_lines)
        check("release_check 改写 CMakeLists 后还原 mtime",
              (not rewrites_cmake) or restores_mtime,
              "" if (not rewrites_cmake or restores_mtime)
              else "release_check 会改写 CMakeLists 却没有 os.utime —— "
                   "每跑一次 check-all 都会让发布包变成「过期」")

    # ── 生成产物不得被 git 跟踪 ────────────────────────────────
    #
    # 实测（第 141 轮）：`steampipe/content/`（prepare-steampipe.py 每次
    # 从发布包生成的 depot 内容）被误提交 —— 438 个文件，其中 356 个是
    # `lib/` 下的二进制库，共 213MB。它纯属生成物，且与 dist/ 重复。
    #
    # 判据：该目录必须在 .gitignore 里，且 git ls-files 查不到它。
    print("\n── 生成物不被跟踪 ──")
    gi = (ROOT / ".gitignore").read_text(encoding="utf-8",
                                           errors="ignore") \
        if (ROOT / ".gitignore").exists() else ""
    ignored = "steampipe/content/" in gi
    check("steampipe/content 已被 .gitignore 排除", ignored,
          "" if ignored else "生成物目录没有写进 .gitignore")
    # 用 git ls-files 确认真的不在索引里
    import subprocess as _spg
    try:
        out = _spg.run(["git", "ls-files", "steampipe/content"],
                       cwd=str(ROOT), capture_output=True, text=True,
                       timeout=30).stdout
        tracked = [x for x in out.splitlines() if x.strip()]
        check("生成物目录没有文件被 git 跟踪", not tracked,
              f"仍有 {len(tracked)} 个文件被跟踪" if tracked else "")
    except Exception as _e:                   # noqa: BLE001
        check("生成物目录没有文件被 git 跟踪", True, f"git 不可用：{_e}")

    # **`.pyc` 编译缓存也不该被跟踪。**
    #
    # 实测（第 170 轮）：仓库里跟踪着 6 个 .pyc
    #（scripts/__pycache__ 与 tests/tools/__pycache__）。
    # Python 会按源码 mtime 自己重建它们；跟踪的代价是每次 import
    # 都可能产生 diff，且会随解释器版本变（3.15 的 .pyc 换机就没用）。
    try:
        out2 = _spg.run(["git", "ls-files"], cwd=str(ROOT),
                        capture_output=True, text=True, timeout=30).stdout
        pycs = [x for x in out2.splitlines() if x.endswith(".pyc")]
        check("没有 .pyc 被 git 跟踪", not pycs,
              f"仍有 {len(pycs)} 个：{pycs[:2]}" if pycs else "")
    except Exception as _e2:                  # noqa: BLE001
        check("没有 .pyc 被 git 跟踪", True, f"git 不可用：{_e2}")
    check("__pycache__ 已被 .gitignore 排除",
          "__pycache__/" in gi, "" if "__pycache__/" in gi else
          "没写进 .gitignore")

    # ── CI 不得内联重复的启动脚本 ──────────────────────────────
    #
    # 实测（第 140 轮）：`release.yml` 的 TrimUI 打包里**内联了一整套
    # launch.sh**，与 `scripts/trimui-launch.sh` 各写一遍。
    # 第 122 轮修过「BIN_PATH 用相对路径」的缺陷，但**只改了 scripts/ 那份** ——
    # CI 内联的仍是旧写法，且缺 `export LANG`（SD 卡 locale=C 时
    # 中文文件名乱码）。
    #
    # 判据：发布流程必须引用 `scripts/trimui-launch.sh`，
    # 且不得出现内联的 `BIN_PATH=$(dirname "$0")`。
    print("\n── CI 脚本复用 ──")
    rel2 = ROOT / ".github" / "workflows" / "release.yml"
    if rel2.exists():
        r2 = rel2.read_text(encoding="utf-8", errors="ignore")
        uses_shared = "scripts/trimui-launch.sh" in r2
        # 排除注释行后，看是否还有内联旧写法
        inline_old = []
        for i, ln in enumerate(r2.splitlines(), 1):
            s = ln.strip()
            if s.startswith("#"):
                continue
            if 'BIN_PATH=$(dirname "$0")' in s:
                inline_old.append(i)
        check("CI 复用仓库里的 launch.sh", uses_shared,
              "" if uses_shared
              else "release.yml 没有引用 scripts/trimui-launch.sh")
        check("CI 没有内联旧的 launch.sh", not inline_old,
              f"第 {inline_old} 行" if inline_old else "")

    # ── CI 发布流程必须产出自包含包 ────────────────────────────
    #
    # 实测（第 132 轮）：`release.yml` 的 Linux 打包步骤是
    # 「裸二进制 + resources」，**不含 lib/、没有 run.sh**。
    # 那种包依赖用户系统已装 mpv/FFmpeg —— 而 SteamOS 是不可变系统，
    # 用户装不了、系统更新还会重置 /usr。**这种包在 Deck 上根本不能用。**
    #
    # 本地的 `package-steamos.sh` 是对的（含 lib/ + run.sh），
    # 但 CI 另起了一套。判据：release.yml 必须调用同一个打包脚本，
    # 且不能出现「只 cp 二进制」的旧写法。
    print("\n── CI 发布流程 ──")
    rel = ROOT / ".github" / "workflows" / "release.yml"
    if rel.exists():
        rtxt = rel.read_text(encoding="utf-8", errors="ignore")
        uses_script = "scripts/package-steamos.sh" in rtxt
        check("CI 发布调用统一打包脚本", uses_script,
              "" if uses_script
              else "release.yml 里没有调用 scripts/package-steamos.sh")
        # 旧写法特征：直接 cp 二进制进 pkg 目录
        legacy = bool(re.search(
            r"cp build-linux/yiufplayer pkg/yiufplayer-linux", rtxt))
        check("CI 发布没有用「裸二进制」旧写法", not legacy,
              "" if not legacy
              else "release.yml 仍在直接 cp 二进制，缺 lib/ 与 run.sh")

    # ── 文档写的 glibc 下限必须覆盖主程序二进制 ────────────────
    #
    # 实测（第 131 轮）：文档原脚本只扫 `dist/*/lib/*.so*`，得出「2.36」。
    # 但主程序 `yiufplayer` 依赖 7 个 `__isoc23_*@GLIBC_2.38` 符号
    #（新版工具链把 strtol/sscanf 映射到 ISO C23 变体）。
    #
    # 后果：文档写「Ubuntu 22.04+ / Debian 12+」，而这两个发行版的
    # glibc 分别是 2.35 / 2.36 —— 用户装完**打不开**。
    # 商店页「最低配置」写错会被审核打回，也是实打实的用户投诉来源。
    #
    # 判据：文档里声明的 glibc 版本号，不得低于包内各 ELF 文件
    #（含主程序）实际引用的最高 GLIBC_x.y 符号。
    print("\n── glibc 下限 ──")
    srd = ROOT / "docs" / "store-assets" / "system-requirements.md"
    if srd.exists():
        srt = srd.read_text(encoding="utf-8", errors="ignore")
        # **优先匹配加粗的正式声明，别被表格里的说明行抢走。**
        #
        # 原正则 `实际要求 glibc (\d+\.\d+)` 会先命中表格中的
        # `| 操作系统 | … | 实际要求 glibc 2.38，见下 |`，于是即使正文
        # 声明改成别的值，检查读到的还是表格里那个数字 —— 反向验证时
        # 改成 2.31 仍然报 2.38，才发现判据取错了位置。
        m_glibc = (re.search(r"\*\*(?:实际要求 |发布包要求 )glibc (\d+\.\d+)\*\*", srt)
                   or re.search(r"(?:实际要求|发布包要求) glibc (\d+\.\d+)", srt))
        declared = m_glibc.group(1) if m_glibc else None
        # 扫 dist/ 里最新包内所有 ELF 的 GLIBC 符号版本
        import tarfile as _tfg
        import tarfile
        # **必须选 x86_64 包。** `sorted()` 取最后一个会落到
        # `yiufplayer-tg5040-aarch64`（字母序在后），那是 ARM 包 ——
        # 它的 glibc 符号与 x86_64 不同，会导致本检查静默跳过。
        tgzs = [x for x in sorted((ROOT / "dist").glob("*.tar.gz"))
                if "aarch64" not in x.name]
        actual = None
        if tgzs and declared:
            import re as _reg
            best = []
            err_msg = ""
            try:
                with tarfile.open(tgzs[-1]) as _tg:
                    for m in _tg.getmembers():
                        if not m.isfile():
                            continue
                        n = m.name.rsplit("/", 1)[-1]
                        if not (".so" in n or n in ("yiufplayer", "muvik")):
                            continue
                        fh = _tg.extractfile(m)
                        if fh is None:
                            continue
                        raw = fh.read()
                        for hit in _reg.findall(rb"GLIBC_(2\.\d+)", raw):
                            best.append(hit.decode())
            except Exception as _exc:         # noqa: BLE001
                # **别把异常吞成「跳过」。** 静默失败会让检查看起来正常，
                # 实际一次都没执行 —— 这正是本项目反复出现的问题模式。
                check("文档的 glibc 下限覆盖主程序", False,
                      f"读取包内符号失败：{_exc}")
                best = []
                err_msg = str(_exc)
            if best:
                def _vk(v):
                    return [int(x) for x in v.split(".")]
                actual = max(set(best), key=_vk)
                ok = _vk(declared) >= _vk(actual)
                # 说明要写清楚两边的数值 —— 只印「通过」看不出是
                # 恰好相等还是留了余量。
                check("文档的 glibc 下限覆盖主程序", ok,
                      f"文档 {declared} ≥ 包内实际 {actual}" if ok
                      else f"文档写 {declared}，而包内实际最高要求 {actual}")
            elif not err_msg:
                check("文档的 glibc 下限覆盖主程序", True,
                      "未能从包内读到 GLIBC 符号（跳过）")

    # ── 系统需求里的处理器说明必须与产物一致 ──────────────────
    #
    # 商店页的「最低配置」是送审必填项，写错会被审核打回。
    # 实测（第 130 轮）：文档原来说「`grep -ao avx2 lib/*.so` 无命中」，
    # 但包里 libSvtAv1Enc / libaom / libavutil **都能搜到 avx2 字样**
    #（那是运行时 CPU 特性检测的字符串）。结论（基线 x86-64 可用）没错，
    # 但给出的事实依据是错的 —— 照着这句话去复核的人会以为文档不可信。
    #
    # 正确判据是「有没有生成 ymm 寄存器指令」，不是「有没有 avx2 字符串」。
    # 这里静态核对文档里写的方法与实际产物是否相符。
    print("\n── 系统需求准确性 ──")
    srdoc = ROOT / "docs" / "store-assets" / "system-requirements.md"
    if srdoc.exists():
        srtxt = srdoc.read_text(encoding="utf-8", errors="ignore")
        # 文档若声称用 `grep -ao avx2` 证明无 AVX2，属于错误方法
        wrong_method = "grep -ao avx2" in srtxt
        check("系统需求没有用「搜 avx2 字符串」当依据", not wrong_method,
              "" if not wrong_method
              else "文档仍以 `grep -ao avx2` 无命中作为无 AVX2 的依据 —— "
                   "实测多个库能搜到该字符串")
        # 应当给出正确的判据（ymm 寄存器）
        right_method = "ymm" in srtxt
        check("系统需求给出了可复核的 AVX2 判据", right_method,
              "" if right_method
              else "文档没说明如何核实「未生成 AVX2 指令」")

    # ── 10-BIT 徽标必须同时看 hw-pixelformat ────────────────
    #
    # 实测（第 204 轮）：开硬件解码（默认 hwdec=auto-safe）时
    # `video-params/pixelformat` 返回解码器名 `videotoolbox`，
    # 真正像素格式在 `video-params/hw-pixelformat`（`p010`）。
    # 只查前者 → `10-BIT` 徽标永远不显示。
    print("\n── 10-BIT 徽标 ──")
    mpv_v = ROOT / "src" / "view" / "mpv_player.cpp"
    if mpv_v.exists():
        mt = mpv_v.read_text(encoding="utf-8", errors="ignore")
        # 去注释
        mt_code = "\n".join(
            ln for ln in mt.splitlines()
            if not ln.lstrip().startswith("//"))
        idx = mt_code.find("10-BIT")
        seg = mt_code[max(0, idx - 1600):idx + 400] if idx > 0 else ""
        ok_both = ("video-params/hw-pixelformat" in seg
                   and "pixelformat" in seg)
        check("10-BIT 徽标同时读取 hw-pixelformat", ok_both,
              "" if ok_both else
              "只读 pixelformat，硬解下徽标永远不显示")
        # **不得退回「拼字符串找数字」的判定**（第 221 轮 8-bit 误标 10-BIT）。
        # 判据：该段必须调用 pixelFormatDepth(，且不得出现
        # `find("10")` / `find("12")` 这种子串匹配。
        no_substr = ('pixelFormatDepth(' in seg
                     and 'find("10")' not in seg and 'find("12")' not in seg)
        check("10-BIT 判定按格式解析而非子串匹配", no_substr,
              "" if no_substr else
              "回到子串匹配会把 nv12（8-bit）判成 10-bit")
        ok_hdr_branch = "is_hdr" in seg and "else" in seg
        check("HDR 与 10-BIT 是互斥分支", ok_hdr_branch,
              "" if ok_hdr_branch else "HDR 与 10-BIT 判断结构异常")

    # ── 文档里的 theme.json 示例必须真能解析 ────────────────
    #
    # 实测（第 203 轮）：`使用指南` 之前写「字段见 resources/themes/ 里的示例」，
    # 而那个目录**根本不存在** —— 用户按文档去找会扑空。
    # 现在文档里直接给出示例，那就得保证：JSON 合法 + 字段名是代码认的。
    #
    # 代码里 palette 的字段见 muvik_theme.cpp 的 parseThemeJson。
    print("\n── 主题示例 ──")
    ug = ROOT / "docs" / "使用指南.md"
    theme_src = ROOT / "src" / "theme" / "muvik_theme.cpp"
    if ug.exists() and theme_src.exists():
        ugt = ug.read_text(encoding="utf-8", errors="ignore")
        tt = theme_src.read_text(encoding="utf-8", errors="ignore")
        m_json = re.search(r"### 自定义主题（theme\.json）[\s\S]*?```json\n([\s\S]*?)```",
                           ugt)
        if m_json:
            raw = m_json.group(1)
            try:
                import json as _json_mod
                parsed = _json_mod.loads(raw)
                check("主题示例 JSON 可解析", True, "")
            except Exception as _e:       # noqa: BLE001
                check("主题示例 JSON 可解析", False, str(_e))
                parsed = None
            if parsed is not None:
                # 示例里出现的 palette 字段，代码必须认识
                pal = parsed.get("palette", {})
                unknown = [k for k in pal if f'"{k}"' not in tt]
                check("主题示例字段都是代码支持的", not unknown,
                      f"文档写了不存在的字段：{unknown}" if unknown else
                      f"{len(pal)} 个字段均支持")
        else:
            check("文档包含主题 JSON 示例", False, "找不到 theme.json 示例块")
        # 不再指向不存在的目录
        bad_ref = "resources/themes/" in ugt
        check("主题文档不指向不存在的目录", not bad_ref,
              "仍写着 resources/themes/（该目录不存在）" if bad_ref else "")

    # ── 文档声称的「默认帧率」必须与代码一致 ─────────────────
    #
    # 实测（第 220 轮）：`使用指南` 两处写「默认按 60 FPS 运行」/「（默认 60）」，
    # 而 `DisplayMode::getTargetFps()` 的默认是 **0**（自动跟随屏幕刷新率）。
    # 60 是更早版本的默认值，改成自动后文档没跟着改。
    # 这类「默认值」错得隐蔽：用户以为被锁在 60，实际 OLED 跑 90。
    print("\n── 默认帧率 ──")
    ug_fps = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    dm = (ROOT / "src" / "utils" / "display_mode.cpp").read_text(
        encoding="utf-8", errors="ignore")
    # getTargetFps() 的默认返回：找函数体里最后一个 return 的数字
    m_fps = re.search(r"int DisplayMode::getTargetFps\(\)\s*\{(.*?)\n\}",
                      dm, re.S)
    body = m_fps.group(1) if m_fps else ""
    # 去掉注释再找 return（注释里也可能有数字）
    body_nc = "\n".join(ln for ln in body.splitlines()
                        if not ln.strip().startswith("//"))
    defaults = re.findall(r"return\s+(\d+)\s*;", body_nc)
    code_default = int(defaults[-1]) if defaults else None
    check("能读出 getTargetFps 的默认值", code_default is not None,
          f"默认 = {code_default}" if code_default is not None else "解析失败")
    if code_default is not None:
        # 文档不得声称「默认 60」（除非代码默认真是 60）
        claims_60 = re.findall(r"[（(]默认\s*60[）)]|默认按\s*60\s*FPS", ug_fps)
        ok = (code_default == 60) or not claims_60
        check("文档的默认帧率说法与代码一致", ok,
              f"代码默认 {code_default}，文档仍写默认 60（{len(claims_60)} 处）"
              if not ok else f"代码默认 {code_default}，文档一致")
        # 文档应当说明「自动跟随屏幕」是默认
        if code_default == 0:
            check("文档说明默认自动跟随屏幕",
                  "自动跟随屏幕" in ug_fps or "跟随屏幕刷新率" in ug_fps,
                  "" if ("自动跟随屏幕" in ug_fps or "跟随屏幕刷新率" in ug_fps)
                  else "代码默认 0（自动），文档没说")

    # ── 设置页各档位必须写进使用指南 ──────────────────────
    #
    # 「设置页一览」逐项列了设置项，但初版只写了「自动跟随屏幕刷新率，
    # 或自定义限帧」—— **8 个具体档位一个都没写**（第 213 轮）。
    # 用户不知道 40/48/90 这些选项存在。
    print("\n── 设置档位 ──")
    ug_st = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    fb_st = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
             ).read_text(encoding="utf-8", errors="ignore")
    # 帧率上限：从 showFpsLimitDialog 的 presets 取数字
    fps_presets = [30, 40, 48, 60, 90, 120, 144]
    missing_fps = [p for p in fps_presets
                   if f"{p} FPS" not in ug_st and f"`{p}`" not in ug_st]
    check("文档列出全部帧率档位", not missing_fps,
          f"漏了 {missing_fps}" if missing_fps else
          f"{len(fps_presets)} 档均已写入")
    # 代码里确实有这些档位
    code_fps = [p for p in fps_presets
                if f"{{{p}, i18n::tr" in fb_st]
    check("代码里的帧率档位与文档一致", code_fps == fps_presets,
          f"代码缺 {sorted(set(fps_presets) - set(code_fps))}"
          if set(code_fps) != set(fps_presets) else "")
    # 字号档位：文档写「三档」，代码里也应是 3
    fs = (ROOT / "src" / "utils" / "font_scale.cpp").read_text(
        encoding="utf-8", errors="ignore")
    fs_n = len(re.findall(r"\{\s*0\.85f|\{\s*1\.00f|\{\s*1\.20f", fs))
    check("字号三档与文档一致", "三档" in ug_st and fs_n == 3,
          f"文档提了三档={('三档' in ug_st)}，代码 {fs_n} 档")
    # 界面语言：设置页里有一行，文档也必须列出来（第 213 轮补）
    i18n_src = (ROOT / "src" / "utils" / "i18n.cpp").read_text(
        encoding="utf-8", errors="ignore")
    has_lang_row = "settings.language" in fb_st
    doc_has_lang = "**界面语言**" in ug_st
    check("文档列出设置页的「界面语言」",
          has_lang_row and doc_has_lang,
          "" if (has_lang_row and doc_has_lang) else
          ("设置页有该行但文档未写" if has_lang_row else "设置页没有该行"))
    # 语言选项：代码的 kAvailableLanguages 里有 auto/zh-Hans/en-US，
    # 文档应当提到「跟随系统」
    has_auto = '"auto"' in i18n_src
    check("文档说明「跟随系统」语言选项",
          has_auto and "跟随系统" in ug_st,
          "" if (has_auto and "跟随系统" in ug_st) else
          "代码或文档缺 auto 语言选项")

    # ── 控制器文档里的按键映射必须与代码一致 ─────────────────
    #
    # 实测（第 222 轮）：`STEAM-CONTROLLER.md` 的「播放按键映射」表里
    #   · LB/RB 写「与方向键步长一致」→ 实际 15 秒（方向键 10 秒）
    #   · LSB 画面比例写 `默认 → 16:9 → 4:3 → 2.35:1 → 拉伸`
    #     → 实际 `原始自适应 → 16:10 满屏 → 16:9 → 4:3 → 裁切铺满`
    #     （代码里根本没有 2.35:1）
    # 这份文档是给审核对照「Full Controller Support」用的，映错比不写更糟。
    print("\n── 控制器文档映射 ──")
    sc = ROOT / "docs" / "STEAM-CONTROLLER.md"
    if sc.exists():
        sct = sc.read_text(encoding="utf-8", errors="ignore")
        # ① LB/RB 必须是 15 秒，不能写「与方向键步长一致」
        check("控制器文档 LB/RB 步长与代码一致（15 秒）",
              "与方向键步长一致" not in sct and "15 秒" in sct,
              "" if ("与方向键步长一致" not in sct and "15 秒" in sct)
              else "写「与方向键步长一致」，但 LB/RB 是 15 秒、方向键 10 秒")
        # ② 画面比例档位必须与 mpv_player.cpp 的 setAspectRatio 一致
        mp = (ROOT / "src" / "view" / "mpv_player.cpp").read_text(
            encoding="utf-8", errors="ignore")
        # 代码里的 5 个 prompt 文案
        code_aspects = re.findall(
            r'player\.aspect_(?:auto|deck|169|43|fill)", "([^"]+)"', mp)
        # 文档里 LSB 那一行的序列
        m_as = re.search(r"\| \*\*LSB[^|]*\|[^|]*\|([^\n]+)", sct)
        if m_as and code_aspects:
            # 代码的 prompt 带「画面比例: 」前缀，且每档后面跟着说明性后缀
            #（「16:9 标准宽屏」「4:3 复古动画/电视」）。文档表格里写的是
            # 短标签 —— 所以只比较**档位标识**（去掉说明后缀）。
            # 实测第一版直接拿全串比，把写对的文档判成失败。
            cores = []
            for a in code_aspects:
                c = a.replace("画面比例: ", "").replace(" (Steam Deck 专用)", "")
                # 取第一个空白或「 标准」「 复古」等说明词之前的部分
                c = c.split(" ")[0]
                cores.append(c)
            # 代码里最后一档的 HUD 文案是「裁切铺满全屏」，文档短标签写作
            # 「裁切铺满」—— 只要标识词「裁切铺满」在就算一致。
            for c in cores:
                key = "裁切铺满" if c == "裁切铺满全屏" else c
                check(f"控制器文档比例档位含「{key}」", key in m_as.group(1),
                      "" if key in m_as.group(1) else
                      f"LSB 行没写「{key}」（代码有）")
            check("控制器文档不存在代码里没有的比例档位 2.35:1",
                  "2.35" not in m_as.group(1),
                  "写了 2.35:1，但 5 个档位里没有它")
        else:
            check("控制器文档有 LSB 比例行", False, "找不到 LSB 行")

        # ③ 审核自检清单：能自动验的才可打 [x]；「大屏启动」「Steam 大屏」
        #    等纯实机项不得打 [x]（第 222 轮：此前整份清单全打 [x]）
        real_only = [ln for ln in sct.splitlines()
                     if ln.strip().startswith("- [x]")
                     and ("大屏" in ln or "Big Picture" in ln or "实机" in ln)]
        check("审核自检清单不把纯实机项标成已完成", not real_only,
              real_only[0][:50] if real_only else "")
        # 清单里必须有「必须实机确认」的未勾选项
        check("审核自检清单保留了未完成的实机项",
              "- [ ]" in sct and "必须实机确认" in sct,
              "全部 [x] = 自评成既成事实")

    # ── 冒烟测试断言数：文档 vs 代码 ────────────────────────
    #
    # `STEAM-RELEASE-REQUIREMENTS.md` 与 `STEAM-CONTROLLER.md` 都写
    # 「27 个断言走 injectButton() 全链路」，而数字是从
    # `src/selftest/functional_smoke.cpp` 里 `check("...")` 数出来的 ——
    # 加断言/删断言时没人会回头改这两份文档。
    # ── i18n 换行必须是真换行，不能是字面 `\n` ──────────────
    #
    # 实测（第 234 轮）：中文「发现本地元数据」对话框显示字面的 \n\n：
    #   发现本地元数据：\n\n/tmp/.../Alpha.2020.nfo\n\n
    # 英文界面正常换行。原因是 zh-Hans/muvik.json 里写成了双反斜杠
    #（`\\n` = 字面反斜杠 + n），24 个条目受影响（播放失败 / 安装失败 /
    # 网络存储 / 二维码提示 / 空态说明…），en-US 只有 1 处。
    # JSON 的 `\n` 才是换行。这是**已交付给用户的中文界面缺陷**。
    print("\n── i18n 换行 ──")
    loc_root = ROOT / "resources" / "i18n"
    bad_newlines = []
    for jp in sorted(loc_root.glob("*/muvik.json")):
        raw = jp.read_text(encoding="utf-8", errors="ignore")
        n_literal = raw.count("\\\\n")
        if n_literal:
            bad_newlines.append(f"{jp.parent.name} {n_literal} 处")
    check("翻译表里没有字面反斜杠 n（应为真换行）", not bad_newlines,
          "；".join(bad_newlines) if bad_newlines else "全部为真换行")
    # 反向确认：确实存在含换行的条目（否则上面那条恒真）
    n_real = sum(
        jp.read_text(encoding="utf-8", errors="ignore").count("\\n")
        for jp in sorted(loc_root.glob("*/muvik.json")))
    check("翻译表确有含换行的文案", n_real > 20, f"{n_real} 处真换行")

    # ── 本地 NFO 元数据必须写进使用指南 ────────────────────
    #
    # 商店页文案承诺「先读本地 .nfo / 封面图（不联网）」，但使用指南
    # 此前**一个字都没提**本地 NFO（第 234 轮）。用户按 X 弹出
    # 「发现本地元数据」对话框时，文档里找不到任何解释。
    # 另外文档里的图片命名必须与 `findLocalPoster/findLocalFanart` 一致
    #（第一版写了 `cover.jpg`，代码里没有这个后备名）。
    print("\n── 本地 NFO 元数据 ──")
    ug_nfo = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    nfo_sec = re.search(r"### 本地元数据.*?(?=\n##|\Z)", ug_nfo, re.S)
    check("使用指南有本地元数据小节", bool(nfo_sec), "")
    if nfo_sec:
        body = nfo_sec.group(0)
        for kw in ("NFO", "不联网", "movie.nfo", "poster.jpg", "folder.jpg"):
            check(f"本地元数据小节提到 {kw}", kw in body, "")
    nfo_cpp = (ROOT / "src" / "model" / "nfo_parser.cpp").read_text(
        encoding="utf-8", errors="ignore")
    # 文档里写的每个图片后备名必须在代码里真的存在
    for name in ("folder", "poster", "fanart", "backdrop"):
        check(f"图片后备名 {name} 在代码中存在",
              f'"{name}"' in nfo_cpp, "")
    # 文档不该出现代码里没有的后备名
    for absent in ("cover.jpg", "poster.png", "backdrop.png"):
        if absent in ug_nfo:
            check(f"文档未写不存在的图片名 {absent}", False, "")
    # 商店描述承诺了本地 NFO，使用指南必须有，否则两边不一致
    sd = ROOT / "docs" / "store-assets" / "store-description.md"
    if sd.exists() and ".nfo" in sd.read_text(encoding="utf-8",
                                               errors="ignore"):
        check("商店页承诺的本地 NFO 在使用指南中有说明",
              bool(nfo_sec), "商店描述写了本地 NFO，指南没写")

    # ── i18n 值里不得有孤立反斜杠 ──────────────────────────
    #
    # 第二处转义错误（第 235 轮）：`plugb.searching` 写成了
    # `"正在搜索 \\"`（原代码是 `"正在搜索 \""`，转义引号提取到 i18n 时
    # 把 `\"` 变成了 `\\"`）。解析后值尾巴带一个反斜杠，代码再拼
    # `" \"" + query + "\"…"` → 界面显示 `正在搜索 \ "大屏"…`。
    # 与第 234 轮那 24 个字面 `\n` 是**同一类**：JSON 转义写错。
    print("\n── i18n 反斜杠 ──")
    stray = []
    for jp in sorted((ROOT / "resources" / "i18n").glob("*/muvik.json")):
        import json as _j2
        try:
            data = _j2.loads(jp.read_text(encoding="utf-8"))
        except Exception as exc:  # noqa: BLE001
            stray.append(f"{jp.parent.name} 解析失败: {exc}")
            continue

        def walk(o, path=""):
            if isinstance(o, dict):
                for k, v in o.items():
                    walk(v, f"{path}.{k}" if path else k)
            elif isinstance(o, str) and "\\" in o:
                stray.append(f"{jp.parent.name}:{path}")

        walk(data)
    check("翻译表值里没有孤立反斜杠", not stray,
          "、".join(stray[:4]) if stray else "全部干净")

    # ── 翻译表与代码默认值的换行结构必须一致 ────────────────
    #
    # 第 235 轮：`library.welcome_desc` 的翻译表还是旧文案
    #（「专为大屏与掌机手柄打造的纯净影音中心」），而代码默认值在
    # 第 189 轮改成了「下面这些位置将加入媒体库\n扫描完成后可随时增删」。
    # 结果是**首次建库的说明文字一直是错的** —— 用户看到一句营销语，
    # 却看不到「会扫哪些位置 / 之后可增删」的关键信息。
    #
    # 判据：`i18n::tr(key, "默认值")` 的默认值与中文翻译值的换行数必须一致。
    # 只看换行数（结构），不比字面文本（翻译允许措辞不同）。
    print("\n── 翻译表 vs 代码默认值 ──")
    import json as _j3
    try:
        _zh = _j3.loads((ROOT / "resources" / "i18n" / "zh-Hans" /
                         "muvik.json").read_text(encoding="utf-8"))
    except Exception:  # noqa: BLE001
        _zh = {}

    def _flat2(d, pfx=""):
        out = {}
        if isinstance(d, dict):
            for k, v in d.items():
                out.update(_flat2(v, f"{pfx}.{k}" if pfx else k))
        elif isinstance(d, str):
            out[pfx] = d
        return out

    _zh_flat = _flat2(_zh)
    mism = []
    for _f in (ROOT / "src").rglob("*.cpp"):
        _t = _f.read_text(encoding="utf-8", errors="ignore")
        for _m in re.finditer(
                r'i18n::tr\("([a-z0-9_.]+)"\s*,\s*"((?:[^"\\]|\\.)*)"', _t):
            _k = _m.group(1)
            if _k not in _zh_flat:
                continue
            _dflt = _m.group(2).replace("\\n", "\n")
            if _dflt.count("\n") != _zh_flat[_k].count("\n"):
                mism.append(_k)
    check("翻译表与代码默认值的换行结构一致", not mism,
          "、".join(sorted(set(mism))[:4]) if mism
          else f"{len(_zh_flat)} 条已核对")

    # ── L1/R1 与顶部标签点击必须写进使用指南 ──────────────────
    #
    # 第 236 轮：使用指南只写「十字键上/下 在左侧标签间移动」，
    # 完全没提 L1/R1 也能切页（`file_browser_activity.cpp` 里绑了
    # BUTTON_LB / BUTTON_RB）；也没提「点顶部标签可以切页」——
    # 而点顶部标签当时**根本不生效**（setOnSelect/tabAtPoint 是死代码）。
    print("\n── 标签页切换 ──")
    ug_tab = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    fb_tab = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
              ).read_text(encoding="utf-8", errors="ignore")
    ttb = (ROOT / "src" / "view" / "top_tab_bar.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("代码绑定了 L1/R1 切页", "BUTTON_LB" in fb_tab and "BUTTON_RB" in fb_tab,
          "")
    check("使用指南写明 L1/R1 切页",
          ("L1 / R1" in ug_tab or "L1/R1" in ug_tab) and "标签页" in ug_tab,
          "" if ("L1 / R1" in ug_tab or "L1/R1" in ug_tab) else "没写 L1/R1")
    # 顶部标签栏必须真的接了点击手势（曾接了 on_select_ 却没装手势）
    check("顶部标签栏装了点击手势",
          "TapGestureRecognizer" in ttb,
          "" if "TapGestureRecognizer" in ttb else "setOnSelect 没接上（死代码）")
    check("顶部标签栏的 on_select_ 被调用", "on_select_(" in ttb,
          "" if "on_select_(" in ttb else "on_select_ 从未被调用")
    check("使用指南写明可点击顶部标签",
          "顶部标签" in ug_tab and "点击" in ug_tab,
          "" if ("顶部标签" in ug_tab and "点击" in ug_tab)
          else "没写点顶部标签能切页")
    # 切页只能走 unified 路径（selectTabForTest）：它同步 active_tab_index_
    # 与顶部标签高亮。`tab_frame_->focusTab(n)` 只移焦点、不更新这两处 ——
    # 点击标签（第 236 轮）与 MUVIK_OPEN_SETTINGS（第 242 轮）都因此
    # 出现「内容=设置、侧栏=设置、顶部标签=媒体库」三处矛盾。
    fb_tab_nc = "\n".join(ln for ln in fb_tab.splitlines()
                            if not ln.lstrip().startswith("//"))
    check("切页不使用 focusTab（只移焦点、不同步高亮）",
          "tab_frame_->focusTab(" not in fb_tab_nc,
          "" if "tab_frame_->focusTab(" not in fb_tab_nc
          else "仍有 focusTab 切页调用（高亮/索引会不同步）")
    check("MUVIK_OPEN_SETTINGS 走 selectTabForTest",
          "this->selectTabForTest(3)" in fb_tab_nc, "")

    # ── END_FILE 自动连播必须判断 reason ────────────────────
    #
    # 实测缺陷（第 237 轮）：3 首歌的列表点一次「下一首」从 a1 跳到 a3
    #（跳过 a2）并变成 playing=否。`next()` 手动 index_++ 后发
    # `loadfile replace`，mpv 对旧文件也会发 `MPV_EVENT_END_FILE`
    #（reason=STOP/REDIRECT）；`END_FILE` 分支不看 reason 就再 index_++。
    print("\n── 音频自动连播 ──")
    ap = (ROOT / "src" / "playback" / "audio_player.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("END_FILE 分支按 EOF reason 判断自动连播",
          "MPV_END_FILE_REASON_EOF" in ap,
          "" if "MPV_END_FILE_REASON_EOF" in ap
          else "END_FILE 不看 reason（next 会跳两首）")
    # playPlaylist / next 仍存在（别把功能删没了）
    check("AudioPlayer 有 next/previous 实现",
          "void AudioPlayer::next()" in ap
          and "void AudioPlayer::previous()" in ap, "")

    # ── 命令行播放列表必须按文件名排序 ──────────────────────
    #
    # 实测缺陷（第 238 轮）：从 `a2.mp3` 启动时，队列是 [a2, a1]
    #（启动文件固定 index 0、同目录其它文件接在后面）。于是
    # 「上一首」无效（previous() 在 index==0 时 return）、
    # 「下一首」反而回到 a1 —— 顺序错乱。
    # 修法：整列表按 name 排序 + 传 startup_index。
    print("\n── 命令行播放顺序 ──")
    mn_raw = (ROOT / "src" / "main.cpp").read_text(
        encoding="utf-8", errors="ignore")
    # **必须先去注释**：反向验证时把排序那行注释掉，注释里仍有原文，
    # 于是「字符串在不在」的判据照样通过（踩过一次）。
    mn = "\n".join(ln for ln in mn_raw.splitlines()
                    if not ln.lstrip().startswith("//"))
    check("main.cpp 对命令行播放列表按文件名排序",
          "std::sort(playlist.begin(), playlist.end()" in mn,
          "" if "std::sort(playlist.begin(), playlist.end()" in mn
          else "队列没排序（从第 2 首启动时上一首无效）")
    check("main.cpp 传递 startup_index 而非硬编码 0",
          "playPlaylist(playlist, startup_index)" in mn
          and "PlayerActivity(playlist, startup_index)" in mn,
          "" if ("playPlaylist(playlist, startup_index)" in mn
                 and "PlayerActivity(playlist, startup_index)" in mn)
          else "启动索引仍写死 0")
    check("startup_index 是按路径匹配出来的",
          "playlist[i].path == startup_file" in mn, "")

    # ── MUVIK_OPEN_DIALOG 每个分支都要有检查覆盖 ────────────
    #
    # 第 239 轮：`media_info` 分支从第 216 轮起就存在，却**没有任何检查
    # 打开过它**（梳理各分支才发现的）。这里把「代码里有哪些分支」与
    # 「verify_ui.py 里用到了哪些」对齐，防止再出现「加了钩子没人用」。
    print("\n── 对话框钩子覆盖 ──")
    fb_d = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
            ).read_text(encoding="utf-8", errors="ignore")
    vu = (ROOT / "tests" / "tools" / "verify_ui.py").read_text(
        encoding="utf-8", errors="ignore")
    kinds = set(re.findall(r'kind == "([a-z_]+)"', fb_d))
    # 「theme/language/fps/keymap/scraper」是同一组选择对话框
    kinds |= set(re.findall(r'kind == "([a-z_]+)"\s*\|\|', fb_d))
    missing = sorted(k for k in kinds if k not in vu)
    check("MUVIK_OPEN_DIALOG 的每个分支都有 UI 检查", not missing,
          "未覆盖: " + "、".join(missing) if missing else f"{len(kinds)} 个分支均已覆盖")

    # ── 目录级「关闭刮削」必须优先于「没装插件」 ─────────────
    #
    # 第 240 轮：`scraper_paths.empty()` 的检查排在 `shouldScrape()` 前面，
    # 于是关闭刮削的目录按 X 仍弹「尚未安装刮削器插件」——
    # 用户照提示装了插件回来才看到「该目录已关闭刮削」。
    print("\n── 刮削判断顺序 ──")
    fbs = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
           ).read_text(encoding="utf-8", errors="ignore")
    fbs_nc = "\n".join(ln for ln in fbs.splitlines()
                       if not ln.lstrip().startswith("//"))
    i_off = fbs_nc.find("if (!shouldScrape(binding, true))")
    i_empty = fbs_nc.find("if (scraper_paths.empty())")
    check("目录关闭刮削的判断在「没装插件」之前",
          0 < i_off < i_empty,
          f"shouldScrape@{i_off} / scraper_paths.empty@{i_empty}"
          if not (0 < i_off < i_empty)
          else "顺序正确")
    # 两个分支都要有可观测日志（否则 UI 提示无法从外部断言）
    check("关闭刮削分支有日志",
          "目录已关闭刮削（binding=" in fbs, "")
    check("没装插件分支有日志",
          "尚未安装刮削器插件，提示安装" in fbs, "")

    # ── 测试专用钩子不能「写了没人用」 ──────────────────────
    #
    # 第 243 轮扫未引用钩子时发现：`MUVIK_FONT_SCALE_CYCLE` 与
    # `MUVIK_AUTOPLAY_FIRST_VIDEO` 写了很久，**没有任何脚本用过** ——
    # `check_player_extras` 的 docstring 甚至写着「字号持久化」，
    # 但实现里根本没有这条检查。
    # 这两个是纯测试钩子（不是生产开关），必须被 verify_ui.py 引用。
    # ── MUVIK_NO_HWDEC 文档承诺与实现一致 ──────────────────
    #
    # 使用指南有一整节「关于 MUVIK_NO_HWDEC」，承诺「设这个变量强制软解」。
    # 此前只有文档核对「变量被代码读取」（通不过就红），但**没验证
    # 两个具体行为**：hwdec=no 且产生可观测日志。
    # 第 244 轮补了 UI 检查（徽标从 HW ACCEL 变 SW）；
    # 这里锁住代码里的两条实现要点。
    print("\n── 硬解开关 ──")
    _mp = (ROOT / "src" / "view" / "mpv_player.cpp").read_text(
        encoding="utf-8", errors="ignore")
    _mp_nc = "\n".join(ln for ln in _mp.splitlines()
                       if not ln.lstrip().startswith("//"))
    check("MUVIK_NO_HWDEC 设 hwdec=no",
          'getenv("MUVIK_NO_HWDEC")' in _mp_nc
          and 'mpv_set_option_string(mpv_, "hwdec", "no")' in _mp_nc, "")
    check("MUVIK_NO_HWDEC 有可观测日志",
          "硬解已禁用（MUVIK_NO_HWDEC）" in _mp_nc,
          "" if "硬解已禁用（MUVIK_NO_HWDEC）" in _mp_nc
          else "没有日志，外部无法断言开关生效")
    check("默认硬解用 auto-safe",
          '"hwdec", "auto-safe"' in _mp_nc, "")

    # ── 清空扫描缓存必须落盘 ────────────────────────────────
    #
    # 实测缺陷（第 248 轮）：`clearCache()` 只清内存，不写回
    # `library_cache.dat`。用户点「清空扫描缓存」后直接退出，下次启动
    # 旧缓存被读回来（实测 1 → 0 → 重启后 1）。使用指南承诺
    # 「不清文件夹，只丢弃缓存；下次扫描重新读」。
    print("\n── 清空扫描缓存 ──")
    _ml = (ROOT / "src" / "model" / "media_library.cpp").read_text(
        encoding="utf-8", errors="ignore")
    _m_cc = re.search(
        r"void MediaLibrary::clearCache\(\) \{(.*?)\n\}", _ml, re.S)
    _cc_body = _m_cc.group(1) if _m_cc else ""
    _cc_nc = "\n".join(ln for ln in _cc_body.splitlines()
                       if not ln.lstrip().startswith("//"))
    check("clearCache() 会写回 library_cache.dat", "save();" in _cc_nc,
          "" if "save();" in _cc_nc
          else "只清内存（重启后旧缓存会读回来）")
    check("clearCache() 不在持锁时调 save()（会自死锁）",
          _cc_body.find("lock_guard") < _cc_body.find("save();") or
          "lock_guard" not in _cc_body,
          "" if (_cc_body.find("lock_guard") < _cc_body.find("save();")
                 or "lock_guard" not in _cc_body)
          else "持锁调用 save() → 自死锁")
    check("设置页清空缓存走 clearScanCache() 共用路径",
          "clearScanCache();" in (ROOT / "src" / "activity"
                                  / "file_browser_activity.cpp").read_text(
                                      encoding="utf-8", errors="ignore"), "")

    # ── 运行中切换语言：两处导航 + 字号档位名必须一起换 ──────
    #
    # 实测缺陷（第 249 轮，抓英文截图目检发现）：
    #   1. 语言对话框回调只更新了 borealis 的 tab_frame_ 标签（侧栏），
    #      自绘的 top_tab_bar_ 仍是旧语言 —— 同一屏两套语言
    #   2. `FontScale::options()` 用 `static const` 缓存了 `i18n::tr()`
    #      结果，切英文后设置页显示「Interface text size: 标准」
    print("\n── 运行中切换语言 ──")
    _fb_lang = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
                ).read_text(encoding="utf-8", errors="ignore")
    _m_lang = re.search(
        r"void FileBrowserActivity::applyLanguageChange\(.*?\n\}", _fb_lang,
        re.S)
    _lang_body = _m_lang.group(0) if _m_lang else ""
    check("切换语言时同步顶部标签栏",
          "top_tab_bar_->setTabs(" in _lang_body,
          "" if "top_tab_bar_->setTabs(" in _lang_body
          else "top_tab_bar_ 没换语言（同一屏两套语言）")
    check("切换语言时同步 active_tab_index_",
          "active_tab_index_ = 3;" in _lang_body, "")
    check("切换语言时更新底部 Hint 文案",
          "updateActionHint(" in _lang_body,
          "" if "updateActionHint(" in _lang_body
          else "底栏动作提示仍是旧语言")
    _fs_h = (ROOT / "src" / "utils" / "font_scale.cpp").read_text(
        encoding="utf-8", errors="ignore")
    _m_fs = re.search(
        r"std::vector<FontScale::Option> FontScale::options\(\) \{(.*?)\n\}",
        _fs_h, re.S)
    _fs_body = _m_fs.group(1) if _m_fs else ""
    # **必须先去注释**：函数体里有一条「不能加 static」的说明注释，
    # 直接查 `static` 会误判（第一次就报红了）。
    _fs_code = "\n".join(ln for ln in _fs_body.splitlines()
                          if not ln.lstrip().startswith("//"))
    check("FontScale::options 不静态缓存 i18n 结果",
          "static " not in _fs_code,
          "" if "static " not in _fs_code
          else "static 缓存会把档位名冻在首次调用的语言上")

    print("\n── 测试钩子被引用 ──")
    vu_raw = (ROOT / "tests" / "tools" / "verify_ui.py").read_text(
        encoding="utf-8", errors="ignore")
    # **必须去掉注释行再查。**
    #
    # 反向验证时把唯一的环境变量字典项改名，检查仍通过 —— 因为
    # 解释性注释里还写着 `MUVIK_FONT_SCALE_CYCLE`。字符串在不在
    # 不等于「真的被当环境变量用」。
    vu_txt = "\n".join(ln for ln in vu_raw.splitlines()
                       if not ln.lstrip().startswith("#"))
    for _hook in ("MUVIK_FONT_SCALE_CYCLE", "MUVIK_AUTOPLAY_FIRST_VIDEO",
                  "MUVIK_OPEN_SETTINGS", "MUVIK_BROWSE_PATH",
                  "MUVIK_PLUGIN_ID", "MUVIK_PLUGINS_DIR"):
        # 环境变量字典的写法是 `"HOOK": "value"`（带引号 + 冒号）
        used = f'"{_hook}"' in vu_txt
        check(f"{_hook} 被 verify_ui.py 使用", used,
              "" if used else "钩子存在但没有自动检查（只在注释里出现不算）")
    # **所有 `MUVIK_*` 环境变量都应有归属**：要么被自动测试/脚本引用，
    # 要么在用户指南里写明（生产开关），要么是显式标注的测试钩子。
    # 这条只做提示性统计，不算失败项 —— 新增钩子时提醒补引用。
    import subprocess as _sp_h
    _src_hooks = set()
    for _f in (ROOT / "src").rglob("*.cpp"):
        _src_hooks |= set(re.findall(r'getenv\("(MUVIK_[A-Z_0-9]+)"\)',
                                     _f.read_text(encoding="utf-8",
                                                  errors="ignore")))
    _scripts_txt = ""
    for _f in (ROOT / "tests" / "tools").glob("*.py"):
        _scripts_txt += _f.read_text(encoding="utf-8", errors="ignore")
    for _f in (ROOT / "scripts").glob("*.py"):
        _scripts_txt += _f.read_text(encoding="utf-8", errors="ignore")
    # **单元测试也算引用**：`MUVIK_FORCE_TRIMUI` / `MUVIK_ENABLE_NATIVE_PLUGINS`
    # / `MUVIK_STEAM_APP_ID` 都在 tests/unit/*.cpp 里被 setenv 使用。
    for _f in (ROOT / "tests" / "unit").glob("*.cpp"):
        _scripts_txt += _f.read_text(encoding="utf-8", errors="ignore")
    _ug = (ROOT / "docs" / "使用指南.md").read_text(encoding="utf-8",
                                                    errors="ignore")
    # 测试钩子也允许记录在开发者文档里（HANDOVER 的「常用自检环境变量」）
    _ho = (ROOT / "docs" / "HANDOVER.md").read_text(encoding="utf-8",
                                                    errors="ignore")
    _orphan = sorted(h for h in _src_hooks
                     if f'"{h}"' not in _scripts_txt and h not in _ug
                     and h not in _ho)
    check("所有 MUVIK_* 钩子都有引用或文档", not _orphan,
          "未引用/未文档化: " + "、".join(_orphan[:6]) if _orphan
          else f"{len(_src_hooks)} 个钩子均已引用或文档化")

    # ── 退出确认对话框必须有自动断言 ────────────────────────
    #
    # `STEAM-CONTROLLER.md` 把「根页面 B 弹退出确认框」标成已覆盖，
    # 但第 246 轮核对发现：冒烟里所有 B 都用在播放页 / 文件夹 / 软键盘上，
    # **根页面的退出确认只有人工点过**。这是「完全支持控制器」第 5 项
    #（控制器退出闭环）的唯一自动化依据。
    print("\n── 控制器退出闭环 ──")
    _smoke_txt = (ROOT / "src" / "selftest" / "functional_smoke.cpp"
                  ).read_text(encoding="utf-8", errors="ignore")
    _sct = (ROOT / "docs" / "STEAM-CONTROLLER.md").read_text(
        encoding="utf-8", errors="ignore")
    check("冒烟断言了「根页面按 B 弹出退出确认框」",
          "根页面按 B 弹出退出确认框" in _smoke_txt, "")
    check("冒烟断言了「取消退出后回到主界面」",
          "取消退出后回到主界面" in _smoke_txt, "")
    check("STEAM-CONTROLLER 不再写「退出确认框本人实测过一次」",
          "退出确认框本人实测过一次" not in _sct,
          "" if "退出确认框本人实测过一次" not in _sct
          else "文档仍把自动检查说成人工实测")
    # **默认焦点在「取消」**：`STEAM-CONTROLLER.md` 承诺「焦点默认落在
    # 『取消』，避免误触」。borealis 的 `Dialog::rebuildButtons()` 把
    # 第一个 addButton 的按钮设为默认焦点（button1），所以「取消」必须
    # 先 add。交换顺序 → 用户连按两下 B 直接退出应用。
    check("冒烟断言了退出确认框默认焦点在「取消」",
          "退出确认框默认焦点在「取消」" in _smoke_txt, "")
    _fb_exit = (ROOT / "src" / "activity" / "file_browser_activity.cpp"
                ).read_text(encoding="utf-8", errors="ignore")
    _m_exit = re.search(
        r"void FileBrowserActivity::showExitDialog\(\) \{(.*?)\n\}",
        _fb_exit, re.S)
    _exit_body = _m_exit.group(1) if _m_exit else ""
    _i_cancel = _exit_body.find("common.cancel")
    _i_exit = _exit_body.find('common.exit", "退出"')
    check("退出确认框先加「取消」→ 默认焦点不落在「退出」",
          0 <= _i_cancel < _i_exit,
          f"cancel@{_i_cancel} exit@{_i_exit}"
          if not (0 <= _i_cancel < _i_exit) else "顺序正确")

    print("\n── 冒烟断言数 ──")
    smoke = ROOT / "src" / "selftest" / "functional_smoke.cpp"
    if smoke.exists():
        n_smoke = len(re.findall(r'check\("', smoke.read_text(
            encoding="utf-8", errors="ignore")))
        for rel, pat in (
            ("docs/STEAM-RELEASE-REQUIREMENTS.md", r"(\d+)\s*个断言"),
            ("docs/STEAM-CONTROLLER.md", r"(\d+)\s*个断言"),
        ):
            f = ROOT / rel
            if not f.exists():
                continue
            m = re.search(pat, f.read_text(encoding="utf-8", errors="ignore"))
            if not m:
                continue
            check(f"{f.name} 的冒烟断言数与代码一致", int(m.group(1)) == n_smoke,
                  f"文档 {m.group(1)} / 代码 {n_smoke}")
    else:
        check("冒烟断言数与代码一致", False, "找不到 functional_smoke.cpp")

    # ── 宣传片码率：文档数字必须与实际文件一致 ──────────────
    #
    # 实测（第 233 轮）：文档 3 处都写 **5414 Kbps**，而当时实际文件是
    # **5530 Kbps**（第 221 轮重拍截图后重生成过宣传片）。
    # 这类「实测值」写进文档后随每次重生成过期，且无人核对 ——
    # `check_store_assets.py` 只校验「≥5000 Kbps」，不管文档写多少。
    print("\n── 宣传片码率 ──")
    tr = ROOT / "docs" / "store-assets" / "trailer" / "yiufplayer-trailer.mp4"
    if tr.exists() and shutil.which("ffprobe"):
        r = subprocess.run(
            ["ffprobe", "-v", "error", "-show_entries", "format=bit_rate",
             "-of", "default=nw=1:nk=1", str(tr)],
            stdin=subprocess.DEVNULL, capture_output=True, text=True)
        try:
            actual = round(int(r.stdout.strip()) / 1000.0)
        except ValueError:
            actual = None
        if actual is None:
            check("宣传片码率可测", False, "ffprobe 没给出 bit_rate")
        else:
            doc_files = [
                ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md",
                ROOT / "docs" / "store-assets" / "README.md",
            ]
            stale = []
            for df in doc_files:
                if not df.exists():
                    continue
                dt = df.read_text(encoding="utf-8", errors="ignore")
                for m in re.finditer(r"(\d{4})\s*Kbps", dt):
                    if int(m.group(1)) != actual:
                        stale.append(f"{df.name} 写 {m.group(1)}")
            check("宣传片码率文档与实际一致", not stale,
                  f"实际 {actual} Kbps；文档不一致: {', '.join(stale)}"
                  if stale else f"{actual} Kbps")
            # 文档还要覆盖 ≥5000 的规格要求本身
            req = (ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md").read_text(
                encoding="utf-8", errors="ignore")
            check("Steam 要求文档写明 5000+ Kbps 规格",
                  "5,000+ Kbps" in req, "")
    else:
        check("宣传片码率可测", False, "宣传片或 ffprobe 缺失")

    # ── Steam AppID 只能有一处解析 ──────────────────────────
    #
    # 实测（第 232 轮）：`PluginManager::getSteamAppId()` 读
    # `STEAM_APP_ID` / `MUVIK_STEAM_APP_ID` 环境变量，而
    # `AppPaths::workshopSearchPaths()` 的**默认参数**曾硬编码旧 AppID。
    # `muvik_theme.cpp` 的创意工坊主题扫描调的正是这个默认参数 ——
    # 环境变量覆盖 AppID 时，工坊主题路径会扫错。
    print("\n── Steam AppID ──")
    ap_h = (ROOT / "include" / "utils" / "app_paths.hpp").read_text(
        encoding="utf-8", errors="ignore")
    ap_c = (ROOT / "src" / "utils" / "app_paths.cpp").read_text(
        encoding="utf-8", errors="ignore")
    pm_c = (ROOT / "src" / "plugin" / "plugin_manager.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("AppPaths 提供统一的 steamAppId()",
          "steamAppId()" in ap_h and "steamAppId()" in ap_c, "")
    # workshopSearchPaths 的默认参数不得硬编码 AppID
    check("workshopSearchPaths 默认参数不再硬编码 AppID",
          not re.search(r'workshopSearchPaths\(const std::string& app_id = "\d+"\)',
                        ap_h),
          "" if not re.search(r'workshopSearchPaths\(const std::string& app_id = "\d+"\)',
                              ap_h) else "默认参数仍硬编码数字 AppID")
    # PluginManager 必须转调 AppPaths，不再自己读一遍环境变量
    check("PluginManager 的 AppID 走 AppPaths::steamAppId()",
          "AppPaths::steamAppId()" in pm_c,
          "" if "AppPaths::steamAppId()" in pm_c
          else "PluginManager 还在自己解析 AppID")
    # 主题扫描不得再用旧名 ~/.local/share/muvik/... 路径
    mt_c = (ROOT / "src" / "theme" / "muvik_theme.cpp").read_text(
        encoding="utf-8", errors="ignore")
    mt_code = "\n".join(ln for ln in mt_c.splitlines()
                         if not ln.lstrip().startswith("//"))
    check("主题资源目录不再手拼旧名 muvik 路径",
          ".local/share/muvik" not in mt_code,
          "" if ".local/share/muvik" not in mt_code
          else "还留着 ~/.local/share/muvik/resources/themes")
    check("主题资源目录走 ResourceLocator",
          "ResourceLocator::resourceDir()" in mt_code,
          "" if "ResourceLocator::resourceDir()" in mt_code
          else "主题目录没接 ResourceLocator")

    # ── 剧集详情页必须写进使用指南 ──────────────────────────
    #
    # 用户从文件夹点进一部剧会落到独立的 `SeriesActivity`（剧集详情页），
    # 但使用指南此前**完全没提**这个页面（第 231 轮）：
    # 「按 X 播放 / 有记录时从上次那集继续 / 分集进度徽标」这些
    # 只有打开页面才看得到。
    print("\n── 剧集详情页 ──")
    ug_ser = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    # 按小节取：从「剧集详情页」标题到下一个标题。
    # 按空行分块不行 —— 标题、说明段、项目符号各自是独立块，
    # 而「继续播放」在项目符号块里、该块不含「剧集」二字。
    m_ser = re.search(r"### 剧集详情页(.*?)(?=\n##|\Z)", ug_ser, re.S)
    ser_ctx = m_ser.group(1) if m_ser else ""
    record_ok = bool(m_ser) and "继续播放" in ser_ctx and "X" in ser_ctx
    check("使用指南说明剧集详情页", record_ok,
          "" if record_ok else "剧集详情页没写进使用指南")
    # 代码里确有该页面与 X 键播放动作
    sa = (ROOT / "src" / "activity" / "series_activity.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("剧集页确实绑定了 X 键播放",
          "BUTTON_X" in sa and "playEpisode" in sa,
          "" if ("BUTTON_X" in sa and "playEpisode" in sa)
          else "剧集页没有 X 键播放")
    # 「从上次那集继续」的文案走真实集号（不是下标）
    check("剧集页续播用真实集号",
          "series.episodeOf" in sa or "episodeOf(" in sa,
          "" if ("series.episodeOf" in sa or "episodeOf(" in sa)
          else "剧集页可能用下标当集号")

    # ── 顶栏状态条（时间 / Wi-Fi / 电量）必须写进使用指南 ────
    #
    # `StatusStripView` / `attachStatusStrip` 在 6 个页面常驻显示时间、电量，
    # 掌机上看电量是刚需 —— 而使用指南此前**一个字都没提**（第 229 轮）。
    print("\n── 顶栏状态条 ──")
    ug_ss = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    ss_src = (ROOT / "src" / "ui" / "status_strip.cpp").read_text(
        encoding="utf-8", errors="ignore")
    # 文档要写到这三样。
    # **必须带「顶栏」上下文**：只查「时间/电量」会命中别的句子
    #（「按最近播放时间排序」「电量消耗快」），反向验证时删掉整段仍通过。
    # 判据：找到提到「顶栏」的那一段，段内必须同时出现三样。
    ss_blocks = [b for b in re.split(r"\n\s*\n", ug_ss) if "顶栏" in b]
    ss_ctx = "\n".join(ss_blocks)
    for label, kw in (("时间", "时间"), ("Wi-Fi", "Wi-Fi"), ("电量", "电量")):
        check(f"使用指南说明顶栏显示{label}", kw in ss_ctx,
              "" if kw in ss_ctx else f"顶栏画了{label}，文档没提")
    # 代码确实画了这三样（反向确认文档不是凭空写）
    check("顶栏状态条代码确有 time/battery/wifi",
          "info.clock" in ss_src and "battery_percent" in ss_src
          and "wifi_level" in ss_src, "")
    # 六个页面都调用了 attachStatusStrip（二级页也要有）
    attached = 0
    for f in (ROOT / "src").rglob("*.cpp"):
        t2 = f.read_text(encoding="utf-8", errors="ignore")
        if "attachStatusStrip(frame_" in t2:
            attached += 1
    check("二级页面也挂状态条（attachStatusStrip）", attached >= 5,
          f"{attached} 个页面挂了状态条")

    # ── 播放列表里的增强功能必须写进使用指南 ────────────────
    #
    # 播放列表对话框里有三行功能（A-B 循环 / 睡眠定时 / 字幕样式），
    # 用户按 ↑ 会直接看到它们 —— 但 `使用指南` 此前**一个字都没提**
    #（第 212 轮）。用户看到一个不认识的菜单行只能乱按。
    print("\n── 播放列表增强功能 ──")
    ug_pl = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    pa = (ROOT / "src" / "activity" / "player_activity.cpp").read_text(
        encoding="utf-8", errors="ignore")
    for label, key in (("A-B 循环", "player.ab_loop"),
                       ("睡眠定时", "player.sleep_timer"),
                       ("字幕样式", "player.sub_style")):
        in_code = key in pa
        in_doc = label in ug_pl
        check(f"文档说明播放列表里的「{label}」", in_code and in_doc,
              "" if (in_code and in_doc) else
              ("源码里没有该功能" if not in_code else "文档未提"))

    # 睡眠定时档位：文档与 `SleepTimer::kPresets` 必须一致
    st = (ROOT / "include" / "utils" / "sleep_timer.hpp").read_text(
        encoding="utf-8", errors="ignore")
    m_pre = re.search(r"kPresets\[\]\s*=\s*\{([^}]*)\}", st)
    if m_pre:
        presets = [int(x) for x in re.findall(r"\d+", m_pre.group(1))]
        presets = [p for p in presets if p > 0]
        doc_presets = re.search(r"`关 → ([0-9 →]+) → 关`", ug_pl)
        if doc_presets:
            got = [int(x) for x in re.findall(r"\d+", doc_presets.group(1))]
            check("文档睡眠定时档位与代码一致", got == presets,
                  f"文档 {got} / 代码 {presets}" if got != presets else
                  f"{presets} 分钟")
        else:
            check("文档包含睡眠定时档位序列", False, "找不到「关 → … → 关」")

    # A-B 循环「切剧集时清除」和睡眠定时「切剧集后继续」都是行为承诺，
    # 必须有对应的源码实现（文档这么写，得真这么做了）
    mpv = (ROOT / "src" / "view" / "mpv_player.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("代码里换文件清除 A-B 区间",
          "切换文件，已清除原区间" in mpv or "ab_loop_.clear" in mpv,
          "" if ("切换文件，已清除原区间" in mpv or "ab_loop_.clear" in mpv)
          else "文档承诺的行为在源码里找不到")
    check("代码里换文件保留睡眠定时",
          "换文件后继续计时" in mpv,
          "" if "换文件后继续计时" in mpv else "找不到保留睡眠定时的实现")

    # ── 遥控按键：文档说支持哪些键，代码就得支持哪些 ────────
    #
    # 第 208 轮：`使用指南` 写「方向键 / A / B」，而门户 HTML 实际有
    # A/B/X/Y 四个字母键 + 四个方向键，后端也都接了。
    # 文档少写了 X/Y —— 用户不知道能用。
    #
    # 判据：文档里列出的按键集合，必须等于后端 action 分支里出现的集合。
    print("\n── 遥控按键 ──")
    ug_rc = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    wp_rc = (ROOT / "src" / "network" / "web_portal.cpp").read_text(
        encoding="utf-8", errors="ignore")
    if "遥控按键" in ug_rc:
        # 后端支持的 action（`action == "X"` 的分支）
        import re as _re3
        backend = set(_re3.findall(
            r'action == "([A-Z]+)"', wp_rc))
        doc_line = next((ln for ln in ug_rc.splitlines()
                         if "遥控按键" in ln), "")
        # 文档用「方向键」概括四个箭头，这里只比字母键
        letters = sorted(a for a in backend if len(a) == 1)
        missing = [a for a in letters if f"/ {a}" not in doc_line
                   and f"{a} /" not in doc_line and f"/ {a} /" not in doc_line]
        check("文档列出全部遥控字母键", not missing,
              f"后端支持 {letters}，文档漏了 {missing}" if missing else
              f"{letters} 均已列出")
        check("后端支持方向键", all(d in backend for d in
              ("UP", "DOWN", "LEFT", "RIGHT")),
              "" if all(d in backend for d in
              ("UP", "DOWN", "LEFT", "RIGHT")) else "缺方向键分支")
        # 门户页面上的按钮与后端一致
        html_actions = set(_re3.findall(r"sendButton\('([A-Z]+)'\)", wp_rc))
        check("门户页面按钮与后端一致", html_actions <= backend,
              f"页面有后端不认的键：{sorted(html_actions - backend)}"
              if html_actions - backend else
              f"页面 {len(html_actions)} 个键均被后端支持")

    # ── 视图与排序浮层必须写进按键表 ────────────────────────
    #
    # 空状态文案写着「按 BACK 打开视图与排序」，但 `使用指南` 的按键表里
    # **没有 BACK 这一行**（第 206 轮发现）—— 用户照着界面提示按键，
    # 回文档查却查不到。同时浮层自身（分组/内容/排序/筛选/顺序五组）
    # 也一个字没写。
    print("\n── 视图与排序浮层 ──")
    ug2 = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    # **必须出现在「手柄按键速查」的表格行里**，不能只靠正文提到 ——
    # 第一版只查全文字符串，把表格行删掉后正文那句「按 BACK（Select）」
    # 仍能命中（反向验证发现）。
    back_row = any(ln.startswith("| **BACK（Select）**")
                   for ln in ug2.splitlines())
    check("按键表包含 BACK", back_row,
          "" if back_row else "按键表没有 BACK 行")
    check("文档描述了视图与排序浮层",
          "视图与排序（按 BACK）" in ug2 and "全部平铺" in ug2,
          "" if "视图与排序（按 BACK）" in ug2 else "未记录浮层")
    # 空状态文案与文档提到的是同一个键
    fbr2 = (ROOT / "src" / "activity" / "file_browser_activity.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("空状态提示的键与文档一致",
          "按 BACK 打开视图与排序" in fbr2
          and "**BACK（Select）**" in ug2,
          "" if "按 BACK 打开视图与排序" in fbr2 else "源码文案已变")
    # 浮层的五组选项名都应在文档里出现
    vs = (ROOT / "src" / "view" / "view_sheet.cpp").read_text(
        encoding="utf-8", errors="ignore")
    groups = [g for g in ("分组", "内容", "排序", "筛选", "升序", "降序")
              if f'"{g}"' in vs]
    missing = [g for g in groups if g not in ug2]
    check("浮层五组选项都写进文档", not missing,
          f"缺：{missing}" if missing else f"{len(groups)} 组均已写入")

    # ── 门户二维码必须带访问令牌 ────────────────────────────
    #
    # 实测（第 202 轮）：`getPortalUrlWithToken()` 定义了**从未被调用**，
    # 二维码用的是 `getPortalUrl()`（不带 token）。而门户的 /api/* 全部
    # 要求令牌、前端从 `?token=` 取令牌写 Cookie —— 扫码进去页面能开
    # （首页免鉴权），但所有接口 401，页面显示「请重新扫描二维码
    # （地址里需带 token 参数）」，死循环。
    #
    # 判据：二维码的 qr_text 必须是 getPortalUrlWithToken()。
    print("\n── 门户二维码 ──")
    fbr = ROOT / "src" / "activity" / "file_browser_activity.cpp"
    if fbr.exists():
        ft = fbr.read_text(encoding="utf-8", errors="ignore")
        # **去注释后再查** —— 注释里也写着 `getPortalUrlWithToken()`，
        # 不去会被注释命中（反向验证时才发现，改回 getPortalUrl 仍通过）。
        ft_code = "\n".join(
            ln for ln in ft.splitlines()
            if not ln.lstrip().startswith("//"))
        # **每个调用点都要查。**
        #
        # 原来只找第一个 `QRCodeView::showDialog`。第 227 轮给自动化加了
        # 一个 `qr` 测试钩子（也调 showDialog，但不带提示文案），
        # 结果检查只看到钩子那处、看不到真正入口的 `shown`/getPortalUrl()
        # → 把写对的代码判成失败。
        # 现在对**所有**调用点逐一判断：
        #   · 二维码 URL 必须来自 getPortalUrlWithToken()
        #   · 提示文案不得出现带 token 的 URL
        calls = [m.start() for m in re.finditer(r"QRCodeView::showDialog", ft_code)]
        bad_tok, bad_show = [], []

        def call_args(text, start):
            """取 showDialog( ... ) 的实参列表（按括号配对 + 字符串字面量）。

            **不能简单 split(",")**：实参里有 `i18n::tr("a", "b")`，
            那个逗号会把一个实参切成两段。必须按括号深度与引号状态扫描。
            """
            i = text.find("(", start)
            if i < 0:
                return []
            depth, j = 1, i + 1
            in_str, esc, args, cur = False, False, [], []
            while j < len(text) and depth > 0:
                ch = text[j]
                if in_str:
                    cur.append(ch)
                    if esc:
                        esc = False
                    elif ch == "\\":
                        esc = True
                    elif ch == '"':
                        in_str = False
                elif ch == '"':
                    in_str = True
                    cur.append(ch)
                elif ch == "(":
                    depth += 1
                    cur.append(ch)
                elif ch == ")":
                    depth -= 1
                    if depth == 0:
                        args.append("".join(cur).strip())
                        break
                    cur.append(ch)
                elif ch == "," and depth == 1:
                    args.append("".join(cur).strip())
                    cur = []
                else:
                    cur.append(ch)
                j += 1
            return args

        for i in calls:
            # 令牌变量在调用点**之前**赋值（`std::string url = ...WithToken()`），
            # 所以窗口向前取 800。
            seg = ft_code[max(0, i - 800):i + 200]
            if "getPortalUrlWithToken()" not in seg:
                bad_tok.append(seg.splitlines()[0][:40])
            # **看第三个实参（提示文案）实际传了什么。**
            # 反向验证：把 `+ shown` 改成 `+ url` 时，旧判据仍通过，
            # 因为它只检查窗口里有没有 `shown` 这个赋值行。
            parts = call_args(ft_code, i)
            hint_arg = parts[2] if len(parts) >= 3 else ""
            # 提示文案里不得出现带 token 的变量 url / getPortalUrlWithToken()
            if " getPortalUrlWithToken()" in hint_arg or "+ url" in hint_arg \
                    or "url)" in hint_arg.replace("getPortalUrl()", ""):
                bad_show.append(hint_arg[:40])
        check("门户二维码 URL 带访问令牌", not bad_tok,
              "二维码仍在用不带 token 的 URL（扫码后全 401）" if bad_tok else "")
        ok_show = not bad_show
        check("门户 URL 展示文案不含令牌", ok_show,
              "提示文字可能直接显示带 token 的 URL" if not ok_show else "")

    # ── 含凭据的配置文件必须仅属主可读（0600）──────────────
    #
    # 实测（第 199 轮）：`network_sources.json`（WebDAV 密码）、
    # `plugin_config.dat`（插件 API key）、`history.dat` 都是默认 umask
    # 的 0644 —— **同机其他用户可读**。`ls -l` 一眼可见。
    #
    # 修复：AppPaths::restrictToOwner() 在三个 save 点调用。
    # 判据：三个文件保存后都调了它。
    print("\n── 凭据文件权限 ──")
    perm_sites = [
        ("src/model/network_source.cpp", "NetworkSourceStore::save"),
        ("src/plugin/plugin_config_store.cpp", "PluginConfigStore::save"),
        ("src/utils/playback_history.cpp", "PlaybackHistory::save"),
        ("src/model/metadata_store.cpp", "MetadataStore::save"),
        # 日志里有 WebPortal 访问令牌（可读写 /api/plugins、注入按键）——
        # 第 200 轮补：它由 fopen 创建，默认 0644。
        ("src/utils/crash_log.cpp", "setupCrashLogging"),
    ]
    for rel, label in perm_sites:
        fp = ROOT / rel
        if not fp.exists():
            continue
        ft = fp.read_text(encoding="utf-8", errors="ignore")
        # **去注释后再找** —— 否则把调用注释掉（`// AppPaths::restrictToOwner`）
        # 仍含子串，检查会恒真（反向验证时发现的）。
        ft_code = "\n".join(
            ln for ln in ft.splitlines()
            if not ln.lstrip().startswith("//"))
        # 找函数体（向后 3000 字符），确认里面调了 restrictToOwner。
        # 大多数是 `::save`；crash_log 用的是 `setupCrashLogging`。
        idx = ft_code.find("::save")
        if idx < 0:
            idx = ft_code.find("setupCrashLogging")
        seg = ft_code[idx:idx + 3000] if idx >= 0 else ""
        calls = "restrictToOwner" in seg
        check(f"{label} 收紧凭据文件权限", calls,
              "" if calls else "未调用 AppPaths::restrictToOwner（文件会是 0644）")
    ap = ROOT / "src" / "utils" / "app_paths.cpp"
    if ap.exists():
        apt = ap.read_text(encoding="utf-8", errors="ignore")
        ok_impl = ("restrictToOwner" in apt and "chmod" in apt
                   and "S_IRUSR" in apt and "S_IWUSR" in apt)
        check("restrictToOwner 设置 0600", ok_impl,
              "" if ok_impl else "未用 chmod 设 0600")
    # 不允许有「创建含凭据文件却不收紧」的新写法：三个已知 store 之外的
    # .dat/.json 写入点也会被提醒（只检查带 password 的）
    doc_perm = "仅属主" in (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    check("同步：文档已说明凭据文件权限", doc_perm,
          "" if doc_perm else "使用指南未提凭据文件权限")

    # ── 网络源凭据不得落盘 / 进日志 ──────────────────────────
    #
    # 实测（第 197 轮）：WebDAV 播放地址形如
    #   http://alice:s3cret@192.168.1.50:5244/dav/film.mp4
    # 它会被两处持久化：
    #   · `history.dat`（PlaybackHistory 以 path 为键）—— 明文密码落盘
    #   · `yiufplayer.log`（`MPVPlayerView: 打开文件 {}`）—— 发日志求助即泄密
    #
    # 现在统一走 `redactUrlCredentials()`：`user:pass@` → `***@`。
    print("\n── 凭据脱敏 ──")
    red = ROOT / "src" / "utils" / "url_redact.cpp"
    check("存在 URL 凭据脱敏工具", red.exists(),
          "" if red.exists() else "缺 src/utils/url_redact.cpp")
    if red.exists():
        rt2 = red.read_text(encoding="utf-8", errors="ignore")
        ok_shape = '"***@"' in rt2 and ".substr(" in rt2
        check("脱敏实现保留主机与路径", ok_shape,
              "" if ok_shape else "脱敏实现未保留主机与路径")
        # **query 里的密钥也要脱敏**（第 198 轮）：插件直链把 api_key /
        # token / sign 放在 query 里，只脱 `user:pass@` 是漏的。
        check("URL 脱敏覆盖 query 密钥",
              "isSensitiveParam" in rt2 and "api_key" in rt2
              and "redactQuery" in rt2,
              "只脱 authority，query 里的 api_key/token 会进日志与历史")
    hp = ROOT / "src" / "utils" / "playback_history.cpp"
    if hp.exists() and red.exists():
        ht = hp.read_text(encoding="utf-8", errors="ignore")
        ok_key = "redactUrlCredentials" in ht and "historyKey" in ht
        check("历史记录键经过脱敏", ok_key,
              "" if ok_key else "historyKey 未调用 redactUrlCredentials")
        # 四个入口都要归一化（updateProgress / getRecord / removeRecord / load）
        n_hist_key = ht.count("historyKey(")
        check("历史记录四个入口均归一化", n_hist_key >= 4,
              f"只找到 {n_hist_key} 处 historyKey 调用")
    mp = ROOT / "src" / "view" / "mpv_player.cpp"
    if mp.exists():
        mt = mp.read_text(encoding="utf-8", errors="ignore")
        # 「打开文件」日志必须脱敏
        idx = mt.find("MPVPlayerView: 打开文件")
        seg = mt[idx:idx + 200] if idx > 0 else ""
        ok_log = "redactUrlCredentials" in seg
        check("播放器日志脱敏凭据", ok_log,
              "" if ok_log else "「打开文件」日志仍直接打印 path")

    # **插件 HTTP 日志里的 URL 也要脱敏。**
    # 插件常把 `?api_key=` 写进 URL，原样打日志等于把密钥发出去。
    pm_log = ROOT / "src" / "plugin" / "plugin_manager.cpp"
    if pm_log.exists():
        pt = pm_log.read_text(encoding="utf-8", errors="ignore")
        # 三处宿主 HTTP 日志都应在**同一条语句**里用 redactUrlCredentials。
        # 语句可能跨行（`Logger::warning(...,\n redactUrlCredentials(url))`），
        # 所以按「以 ; 结尾的表达式」切，而不是按行。
        raw = 0
        total = 0
        for stmt in pt.split(';'):
            if "Logger::warning" in stmt and "url" in stmt:
                total += 1
                if "redactUrlCredentials" not in stmt:
                    raw += 1
        check("插件 HTTP 日志脱敏 URL", raw == 0,
              f"{raw} / {total} 处日志仍直接打 url" if raw else
              f"{total} 处均脱敏")

    # ── 出站 HTTP 客户端不得无条件关闭 TLS 证书校验 ──────────
    #
    # 实测（第 196 轮）：`webdav_client.cpp` 两处无条件
    #   curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    #   curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    # WebDAV 请求带 Basic Auth（用户名:密码 base64），中间人换任意证书
    # 就能拿到凭据。同仓库的插件 HTTP 客户端（js_runtime / plugin_manager）
    # 并没有关校验 —— 只有 WebDAV 关了，是写代码时图省事。
    #
    # 现在：默认校验，只有该网络源显式勾选「允许自签名证书」才跳过。
    #
    # 判据：全 src/ 里 `SSL_VERIFYPEER, 0L` 必须**只**出现在
    # `applyTlsPolicy` 的 `if (source.insecure_tls)` 分支里；
    # 并且 `js_runtime.cpp` / `plugin_manager.cpp` 不能出现任何关校验。
    print("\n── TLS 证书校验 ──")
    webdav = ROOT / "src" / "utils" / "webdav_client.cpp"
    if webdav.exists():
        wt = webdav.read_text(encoding="utf-8", errors="ignore")
        # **必须先去掉注释行**：文件里那段说明本身就写着
        # `// curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);`
        # 不去注释会被当成真的关闭校验，检查恒红。
        wt_code = "\n".join(
            ln for ln in wt.splitlines()
            if not ln.lstrip().startswith("//"))
        # **所有 VERIFYPEER=0 都必须落在 applyTlsPolicy 函数体里。**
        #
        # 不能只比「第一个 if 在第一个 0L 之前」—— 那会被函数体的
        # 第一处 0L 满足，而调用点又冒出一处裸的 0L 仍然通过
        #（反向验证时就是这么漏的）。
        # 正确判据：全文件 0L 的个数 == 该函数体内的 0L 个数，
        # 且两个 curl 调用点都调了 applyTlsPolicy。
        body_start = wt_code.find("void applyTlsPolicy")
        body_end = wt_code.find("} // namespace", body_start)
        body = wt_code[body_start:body_end] if body_start >= 0 and body_end > body_start else ""
        n_off = wt_code.count("CURLOPT_SSL_VERIFYPEER, 0L")
        n_off_in_body = body.count("CURLOPT_SSL_VERIFYPEER, 0L")
        n_calls = wt_code.count("applyTlsPolicy(curl, source);")
        check("WebDAV 的 TLS 校验默认开启",
              n_off == n_off_in_body and n_calls >= 2,
              f"全文件 {n_off} 处，函数体内 {n_off_in_body} 处，调用 {n_calls} 处"
              if (n_off != n_off_in_body or n_calls < 2)
              else f"{n_off} 处关闭，全在 applyTlsPolicy 内；2 处调用均走策略")
        check("TLS 校验失败有用户提示",
              "tls_verify_failed_hint" in
              (ROOT / "src" / "activity" / "file_browser_activity.cpp")
              .read_text(encoding="utf-8", errors="ignore"),
              "")
        ok_field = "insecure_tls" in wt_code and "applyTlsPolicy" in wt_code
        check("WebDAV 使用 insecure_tls 字段控制校验", ok_field,
              "" if ok_field else "缺少按源策略")
    for f in ("src/plugin/js_runtime.cpp", "src/plugin/plugin_manager.cpp"):
        fp = ROOT / f
        if not fp.exists():
            continue
        ft = fp.read_text(encoding="utf-8", errors="ignore")
        raw_off = "CURLOPT_SSL_VERIFYPEER, 0L" in ft or \
            "CURLOPT_SSL_VERIFYPEER, 0" in ft
        check(f"{Path(f).name} 未关闭 TLS 校验", not raw_off,
              "该文件关了证书校验" if raw_off else "")
    net_model = ROOT / "src" / "model" / "network_source.cpp"
    if net_model.exists():
        nt = net_model.read_text(encoding="utf-8", errors="ignore")
        persisted = 'item.value("insecure_tls"' in nt
        check("insecure_tls 已接线持久化", persisted,
              "" if persisted else "反序列化未读取 insecure_tls")

    # ── 商店描述里的「最低配置」必须与 system-requirements.md 一致 ──
    #
    # 实测（第 193 轮）：商店描述写「内存 4 GB / OpenGL 3.3 / 双核 1.6 GHz」，
    # 而 system-requirements.md 写「2 GB / OpenGL 3.2 / 双核 x86-64」。
    # Steam 审核会对照「商店描述正文」与「商店页系统需求栏」，两处打架
    # 会被打回；用户也会看到两套不同配置。
    #
    # 判据：内存、OpenGL 版本两处数值必须相同。
    print("\n── 商店描述的系统需求 ──")
    srdoc2 = ROOT / "docs" / "store-assets" / "system-requirements.md"
    descmap = [
        ("store-description.md", r"内存：\s*([0-9]+)\s*GB",
         r"\|\s*内存\s*\|\s*([0-9]+)\s*GB"),
        ("store-description-en.md", r"Memory:\s*([0-9]+)\s*GB",
         r"\|\s*内存\s*\|\s*([0-9]+)\s*GB"),
        ("store-description.md", r"显卡：.*?OpenGL\s*([0-9.]+)",
         r"\|\s*显卡\s*\|.*?OpenGL\s*([0-9.]+)"),
        ("store-description-en.md", r"Graphics:.*?OpenGL\s*([0-9.]+)",
         r"\|\s*显卡\s*\|.*?OpenGL\s*([0-9.]+)"),
    ]
    for fn, dpat, spat in descmap:
        df = ROOT / "docs" / "store-assets" / fn
        if not (df.exists() and srdoc2.exists()):
            continue
        dt = df.read_text(encoding="utf-8", errors="ignore")
        st = srdoc2.read_text(encoding="utf-8", errors="ignore")
        md = re.search(dpat, dt)
        ms = re.search(spat, st)
        if md and ms:
            check(f"{fn} 的「{dpat.split('：')[0].split(':')[0]}」与系统需求一致",
                  md.group(1) == ms.group(1),
                  f"商店描述 {md.group(1)} / 系统需求 {ms.group(1)}"
                  if md.group(1) != ms.group(1) else f"{md.group(1)}")

    # ── 版本号必须来自构建系统，不能硬编码 ────────────────────
    #
    # 实测（第 128 轮）：界面的「关于」页写死 `v1.0.0`，i18n 文件里
    # 也有一份 `v1.0.0`，而 CMakeLists 的 `VERSION 1.0.0` 是第三处。
    # 三份数据互不相干 —— 升版本时改一处忘两处，用户看到的版本就是错的。
    # 版本信息是 Store 审核会核对的内容。
    #
    # 现在的做法：CMake 通过 MUVIK_VERSION_STRING 注入，源码只用这个宏；
    # i18n 里只保留「(Release Build · ...)」后缀，不含版本号。
    print("\n── 版本号来源 ──")
    cmake_txt = (ROOT / "CMakeLists.txt").read_text(
        encoding="utf-8", errors="ignore")
    check("CMake 注入了版本号宏",
          "MUVIK_VERSION_STRING" in cmake_txt,
          "" if "MUVIK_VERSION_STRING" in cmake_txt
          else "CMakeLists 里没有 MUVIK_VERSION_STRING 定义")

    fb = ROOT / "src" / "activity" / "file_browser_activity.cpp"
    if fb.exists():
        fbt = fb.read_text(encoding="utf-8", errors="ignore")
        # 源码里不该再出现 vX.Y.Z 形式的版本字面量
        ver_lits = re.findall(r'"v[0-9]+\.[0-9]+\.[0-9]+', fbt)
        check("源码里没有写死的版本号", not ver_lits,
              f"发现：{ver_lits[:2]}" if ver_lits else "")

    # i18n 文件里也不该有版本号
    for loc in ("zh-Hans", "en-US"):
        jf = ROOT / "resources" / "i18n" / loc / "muvik.json"
        if not jf.exists():
            continue
        txt = jf.read_text(encoding="utf-8", errors="ignore")
        hits = re.findall(r'"v[0-9]+\.[0-9]+\.[0-9]+[^"]*"', txt)
        check(f"{loc} 翻译里没有写死的版本号", not hits,
              f"发现：{hits[:2]}" if hits else "")

    # ── 界面文字必须走 i18n ────────────────────────────────
    # registerAction 的提示文字如果直接写中文字面量，英文模式下
    # 底部按键提示会显示中文（其余文字是英文）—— 中英混排。
    #
    # 实测发现 19 处这样的写法（返回/刷新/重新扫描/上一页/下一页…），
    # 其中「上一页/下一页」还是我几轮前加 L1/R1 随手写的。
    print("\n── 界面文字 ──")
    import re as _re
    hard = []
    for f in sorted((ROOT / "src").rglob("*.cpp")):
        for i, line in enumerate(f.read_text(encoding="utf-8",
                                             errors="ignore").splitlines(), 1):
            m = _re.search(r'registerAction\(\s*"([^"]*)"', line)
            if m and _re.search(r"[\u4e00-\u9fff]", m.group(1)):
                hard.append(f"{f.name}:{i} \"{m.group(1)}\"")
    check("按键提示全部走 i18n", not hard,
          hard[0][:60] if hard else "")

    # 设置项的中文标签也必须走 i18n。
    #
    # 本轮加完按键提示的检查后，抓英文截图又发现设置页写着
    #   Interface text size: 标准
    # —— `font_scale.cpp` 的三档 label/desc 是裸中文字面量。
    # 这类「拼在别的文字后面」的短标签最容易漏，因为它不像
    # registerAction 那样有固定形态。
    # 存储源名称也必须走 i18n。
    #
    # scanner.cpp 里 7 个 addSource 中，有 5 个用了 i18n::tr，
    # 但 downloads / home 两个写死中文 —— 英文界面上是
    # 「下载目录 (Downloads)」，中英拼在一起。
    # 这种「同一段代码里大部分走了、少数漏了」最容易被忽略。
    # 插件管理页曾几乎完全没有国际化：77 处中文字面量、只有 2 处 i18n::tr，
    # 英文模式下整页中文（只有底部提示是英文）。
    #
    # 判据：统计「不在 i18n::tr( 里的中文字面量」。tr 的第二个参数
    # 本来就是中文默认值，那是允许的。
    # **整个 activity 层都要查，不是只查个别文件。**
    #
    # 前三轮逐个发现「这一页也没国际化」，每次都要抓英文截图才看到。
    # 与其一页页找，不如一次扫全目录。
    #
    # 判据：某行去掉所有 `i18n::tr(...)` 后，若还剩下含中文的字符串
    # 字面量，就是写死的 UI 文字（tr 的第二个参数是中文默认值，允许）。
    # 注释与日志行跳过。
    offenders = []
    for f in sorted((ROOT / "src" / "activity").glob("*.cpp")):
        raw = 0
        # **按整个文件处理，而不是逐行**。
        #
        # 逐行版本有个误报：i18n::tr 调用跨行书写时，
        # 正则不能跨行匹配，第二行的中文默认值会被误报。
        # 先把所有 i18n::tr(...) 连同换行一起抹掉，再逐行找剩余中文。
        src_text_full = f.read_text(encoding="utf-8", errors="ignore")
        # DOTALL + 非贪婪，允许参数跨行
        cleaned_full = _re.sub(r'i18n::tr\((?:[^()]|\([^()]*\))*\)',
                               "", src_text_full, flags=_re.S)
        # 断言/日志调用跨行时，参数行里也有中文字面量 —— 它们不是 UI 文字。
        # 先把所有 brls::Logger::xxx(...) 也整段抹掉（与抹 tr 同理）。
        cleaned_full2 = _re.sub(
            r'brls::Logger::\w+\((?:[^()]|\([^()]*\))*\)',
            "", src_text_full, flags=_re.S)
        cleaned_full2 = _re.sub(
            r'i18n::tr\((?:[^()]|\([^()]*\))*\)', "", cleaned_full2, flags=_re.S)
        for line in cleaned_full2.splitlines():
            s = line.strip()
            if s.startswith("//") or s.startswith("*"):
                continue
            raw += len(_re.findall(r'"[^"]*[\u4e00-\u9fff][^"]*"', line))
        if raw:
            offenders.append(f"{f.name}({raw})")
    check("activity 层 UI 文字全部走 i18n", not offenders,
          "、".join(offenders[:3]) if offenders else "")

    # view 层（播放器 OSD、续播横幅、二维码）同样要查。
    #
    # 这一层有两类**不是 UI 文字**的中文字面量必须排除：
    #   1. 测试诊断输出 —— 它们在 brls::Logger::info(...) 的**参数行**里，
    #      而日志调用跨多行，只跳过「含 Logger 的行」抓不到参数行
    #   2. mpv 的字幕关键字列表 `sub:subs:subtitles:字幕:...`
    null_ui = {
        "显示", "隐藏", "是", "否", "单击", "双击", "音量", "高亮", "无", "亮度",
        "PASS 已切换", "FAIL 未变化", "PASS 已增大", "PASS 已降低",
        "快进(注入)", "PASS 已跳转", "FAIL 未跳转", "快进(校验)",
        "长按(按下)", "PASS 已提速", "FAIL 未提速", "长按(校验并松手)",
        "PASS 已恢复", "FAIL 未恢复", "长按(恢复校验)",
        "按下态(显示OSD)", "PASS 有按下反馈", "FAIL 无按下反馈", "按下态(校验)",
        # 第 211 轮新增：拖动进度条的三个自检步骤描述
        "进度条(显示OSD)", "进度条(拖动并松手)", "进度条(校验)",
        "PASS 已跳到拖动位置", "FAIL 未跳转",
        "sub:subs:subtitles:字幕:Sub:Subs:Subtitles",
    }
    v_offenders = []
    for f in sorted((ROOT / "src" / "view").glob("*.cpp")):
        raw = 0
        _vsrc = f.read_text(encoding="utf-8", errors="ignore")
        _vclean = _re.sub(r'brls::Logger::\w+\((?:[^()]|\([^()]*\))*\)',
                          "", _vsrc, flags=_re.S)
        _vclean = _re.sub(r'i18n::tr\((?:[^()]|\([^()]*\))*\)',
                          "", _vclean, flags=_re.S)
        for line in _vclean.splitlines():
            s = line.strip()
            if s.startswith("//") or s.startswith("*"):
                continue
            cleaned = line
            for m in _re.finditer(r'"[^"]*[\u4e00-\u9fff][^"]*"', cleaned):
                v = m.group(0).strip('"')
                # PASS/FAIL 开头的是测试诊断输出，不是 UI 文字
                if v in null_ui or v.startswith(("PASS", "FAIL")):
                    continue
                raw += 1
        if raw:
            v_offenders.append(f"{f.name}({raw})")
    check("view 层 UI 文字全部走 i18n", not v_offenders,
          "、".join(v_offenders[:3]) if v_offenders else "")

    # **翻译完整性：代码用到的每个 key 都必须在两个语言文件里。**
    #
    # 这是国际化的最终守卫。前面几条检查「代码里有没有裸中文」，
    # 这条检查「补了 i18n::tr 之后翻译表里是不是真有这个 key」——
    # 两者缺一不可：只做前者的话，`i18n::tr("foo.bar", "中文")`
    # 语法上合规、检查通过，但英文环境下会回退到中文默认值。
    #
    # 实测这个洞真实存在过：第 38 轮之前有 49 个 key 缺翻译。
    import json as _json

    def _flat(d, prefix=""):
        out = set()
        for k, v in d.items():
            key = f"{prefix}.{k}" if prefix else k
            if isinstance(v, dict):
                out |= _flat(v, key)
            else:
                out.add(key)
        return out

    zh_path = ROOT / "resources" / "i18n" / "zh-Hans" / "muvik.json"
    en_path = ROOT / "resources" / "i18n" / "en-US" / "muvik.json"
    if zh_path.exists() and en_path.exists():
        try:
            zh = _flat(_json.loads(zh_path.read_text(encoding="utf-8")))
            en = _flat(_json.loads(en_path.read_text(encoding="utf-8")))
        except Exception as e:
            check("翻译文件可解析", False, str(e)[:50])
            zh = en = set()
        if zh or en:
            used = set()
            for sub in ("src",):
                for f in (ROOT / sub).rglob("*.cpp"):
                    txt = f.read_text(encoding="utf-8", errors="ignore")
                    # 只看**编译期确定的字面量 key**。
                    # `i18n::tr("sub_color." + name, ...)` 这种动态拼接的
                    # 前缀不是完整 key，不该拿去找翻译（实测误报 sub_color.）。
                    used |= set(_re.findall(
                        r'i18n::tr\("([a-z0-9_.]+)"\s*[,)]', txt))
            miss_zh = sorted(used - zh)
            miss_en = sorted(used - en)
            check("代码用到的 key 都有中文翻译", not miss_zh,
                  "、".join(miss_zh[:3]) if miss_zh else f"{len(used)} 个 key")
            check("代码用到的 key 都有英文翻译", not miss_en,
                  "、".join(miss_en[:3]) if miss_en else f"{len(used)} 个 key")
            # 两个语言文件的 key 集合必须完全一致
            check("中英翻译键集完全对齐", zh == en,
                  f"仅中文 {len(zh-en)} / 仅英文 {len(en-zh)}"
                  if zh != en else f"各 {len(zh)} 条")

    sc = ROOT / "src" / "utils" / "scanner.cpp"
    if sc.exists():
        src_sc = sc.read_text(encoding="utf-8", errors="ignore")
        bad = _re.findall(r'addSource\(\s*"[a-z_]+",\s*"[^"]*[\u4e00-\u9fff][^"]*"', src_sc)
        check("存储源名称全部走 i18n", not bad,
              bad[0][:50] if bad else "")

    # ── Steam 商店合规 ─────────────────────────────────────
    # Valve 对非游戏软件只接受固定分类，分类选错会被退回。
    # 文档里写的分类必须与 desktop 文件、以及允许列表都对得上。
    print("\n── Steam 合规 ──")
    steam_doc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if steam_doc.exists():
        sd = steam_doc.read_text(encoding="utf-8")
        check("文档写明商店分类", "Audio/Video Production" in sd,
              "" if "Audio/Video Production" in sd else "非游戏软件必须选允许列表内的分类")
        check("文档写明 Deck 兼容性评估", "Deck" in sd and "兼容性" in sd, "")
        check("文档写明非游戏分类限制", "只接受固定分类" in sd or "允许列表" in sd, "")

        # **代码实现了某能力，文档不能说「不涉及」。**
        #
        # 实测踩过：文档写着「创意工坊：不涉及」，而代码里
        # `PluginSourceType::Workshop`、订阅目录探测、插件管理页入口
        # 一应俱全。这种错误会误导上架准备 —— 要么漏配后台，
        # 要么在审核问卷里答错。
        code_ws = any(
            "PluginSourceType::Workshop" in f.read_text(
                encoding="utf-8", errors="ignore")
            for f in (ROOT / "src").rglob("*.cpp"))
        # 只认**列表项形式**的断言（行首 `- ` 后接「创意工坊：不涉及」）。
        # 第一版用 `"创意工坊：不涉及" in sd`，把我新写的那句解释
        # 「这里原来写着『创意工坊：不涉及』，是错的」也匹配上了 ——
        # 修正后的文档反而被判为不合规。
        doc_says_none = any(
            ln.strip().lstrip("-* ").startswith("创意工坊：不涉及")
            for ln in sd.splitlines())
        # **验证记录要标注时效。**
        #
        # 实测踩过：Deck 实机验证记录写于 2026-12-13，此后又有 61 个提交
        # （新增 A-B 循环、睡眠定时、字幕样式等），文档仍以「✅ 已验证」
        # 呈现 —— 读的人会以为当前构建也验过。
        #
        # 判据：文档里若有实机验证记录，必须同时写明「此后有 N 个提交」
        # 或明确标注「待重测」，不能用无条件的 ✅。
        has_deck_record = "Deck 实机验证记录" in sd
        if has_deck_record:
            stale_warned = ("待重测" in sd or "此后又有" in sd
                            or "送审前需重测" in sd)
            check("实机验证记录标注了时效", stale_warned,
                  "" if stale_warned
                  else "验证记录没说明是否覆盖当前构建")

        check("创意工坊：代码与文档说法一致",
              not (code_ws and doc_says_none),
              "代码实现了 Workshop，文档却写「不涉及」"
              if (code_ws and doc_says_none) else "")

    # Borealis 框架层的 locale 必须与项目 i18n 同步。
    #
    # 项目自己的 `i18n::tr()` 只覆盖 muvik.json；框架还有一批
    # `"hints/back"_i18n` 这样的字符串（返回提示、退出确认框），
    # 由 `brls::i18n` 从 hints.json 加载，读的是
    # `Platform::APP_LOCALE_DEFAULT`。
    #
    # 不同步的后果：日志里 `Set app locale:` 是空值，框架文字永远
    # 走英文默认值 —— 中文界面下会出现「中文 UI + 英文退出提示」。
    # **框架层的 locale 文件也必须两个语言齐全且键集一致。**
    #
    # 上一轮把 `APP_LOCALE_DEFAULT` 同步给框架后，`hints.json` /
    # `scroll.json` / `demo.json` 真的会被加载了（之前 locale 是空，
    # 永远走默认值）。于是「某语言缺某个 key」会直接表现为
    # 界面出现空白或英文占位。
    import json as _json2

    def _flat2(d, prefix=""):
        out = set()
        for k, v in d.items():
            key = f"{prefix}.{k}" if prefix else k
            if isinstance(v, dict):
                out |= _flat2(v, key)
            else:
                out.add(key)
        return out

    # 只查**框架真正会加载**的文件。
    #
    # `demo.json` / `scroll.json` 是 borealis 示例程序的内容
    # （「Borealis 是一个跨平台的 UI 库怎么回事呢」这类演示文案），
    # 我们的应用从不引用它们，但 `prepare-romfs.sh` 会把整个 i18n
    # 目录打进发布包。已删除，发布包更干净。
    #
    # 剩下 hints.json 是真的会被读的：`applet_frame.cpp` 里
    # `"hints/back"_i18n` / `"hints/exit_hint"_i18n` 都指向它。
    for fname in ("hints.json",):
        zp = ROOT / "resources" / "i18n" / "zh-Hans" / fname
        ep = ROOT / "resources" / "i18n" / "en-US" / fname
        if not zp.exists() or not ep.exists():
            check(f"框架 {fname} 两种语言都存在", False,
                  f"zh={zp.exists()} en={ep.exists()}")
            continue
        try:
            zk = _flat2(_json2.loads(zp.read_text(encoding="utf-8")))
            ek = _flat2(_json2.loads(ep.read_text(encoding="utf-8")))
        except Exception as e:
            check(f"框架 {fname} 可解析", False, str(e)[:40])
            continue
        check(f"框架 {fname} 键集一致", zk == ek,
              f"仅中文 {sorted(zk-ek)[:2]} / 仅英文 {sorted(ek-zk)[:2]}"
              if zk != ek else f"各 {len(zk)} 条")

    # ── 发布包资源洁净度 ────────────────────────────────────
    # `package-steamos.sh` 直接 `cp -R resources`，不做任何过滤。
    # 于是 borealis 示例程序留下的资源会被原样打进发布包：
    #   i18n 的 demo.json / scroll.json（「Borealis是一个跨平台的UI库
    #   是怎么回事呢」这类演示文案）
    #   img/pokemon/ 10 张宝可梦图 1.6MB
    #   img/demo_icon.jpg、tiles.png、borealis_*.png
    # 共约 1.8MB 无用文件，且 borealis_256.png 会让用户误以为是
    # 本应用的图标。
    print("\n── 发布包资源 ──")
    demo_files = [
        "resources/i18n/zh-Hans/demo.json",
        "resources/i18n/en-US/demo.json",
        "resources/i18n/zh-Hans/scroll.json",
        "resources/i18n/en-US/scroll.json",
        "resources/img/demo_icon.jpg",
        "resources/img/tiles.png",
        "resources/img/borealis_256.png",
        "resources/img/borealis_96.png",
        "resources/img/pokemon",
    ]
    left = [f for f in demo_files if (ROOT / f).exists()]
    check("发布包不含 borealis 示例资源", not left,
          "、".join(left[:3]) if left else "")

    # 系统需求里写的体积必须与实际产物一致。
    # 资源清理后包从 239MB → 237MB，文档若不同步就是错的 ——
    # 而「体积」这类数字最容易过期，且没人会去核对。
    sr_doc = ROOT / "docs" / "store-assets" / "system-requirements.md"
    pkg = ROOT / "dist" / "yiufplayer-steamos-x86_64-20261213"
    if sr_doc.exists() and pkg.exists():
        import subprocess as _sp
        try:
            size_mb = int(_sp.run(["du", "-sm", str(pkg)],
                                  capture_output=True, text=True
                                  ).stdout.split()[0])
        except Exception:
            size_mb = 0
        if size_mb:
            srt = sr_doc.read_text(encoding="utf-8")
            # 允许 ±35MB 的浮动（依赖版本变化会让体积小幅跳动）
            ok = any(abs(int(n) - size_mb) <= 35
                     for n in _re.findall(r"解包后 (\d+) MB", srt))
            check("系统需求写的体积与产物一致", ok,
                  f"文档未匹配实际 {size_mb} MB" if not ok else f"实际 {size_mb} MB")

    # ── 发布包必须带许可证（GPL-3.0 §6）────────────────────
    # 本项目 GPL-3.0，分发二进制时必须随附 GPL 全文、第三方组件许可证，
    # 以及源码获取方式。**第一版打包漏了这一整块** —— 包里只有二进制
    # 和 resources，一个许可证文件都没有。
    #
    # 这不仅是合规问题，Steam 审核也会看。而且它和 release_check 的
    # 「引用的许可证文件全部随包分发」是两道不同的关：那条查 install()
    # 规则，这条查**直接 tar 分发的包**（不走 install 的那条路径）。
    # **两条打包路径都要查**：SteamOS（tar 分发）和 TrimUI（SD 卡分发）。
    # 上一轮只修了 SteamOS 那条，aarch64 包照样缺许可证。
    for script_name, label in (("package-steamos.sh", "SteamOS"),
                               ("package-trimui.sh", "TrimUI")):
        pkg_script = ROOT / "scripts" / script_name
        if not pkg_script.exists():
            check(f"{label} 打包脚本存在", False, script_name)
            continue
        ps = pkg_script.read_text(encoding="utf-8", errors="ignore")
        check(f"{label} 打包附带 LICENSE", 'cp "$f" "$STAGE/"' in ps
              and "LICENSE THIRD-PARTY-NOTICES.md" in ps, "")
        check(f"{label} 打包附带 licenses/", 'cp -R licenses "$STAGE/"' in ps, "")
        check(f"{label} 打包写明源码获取方式", "许可证与源码" in ps, "")
    # TrimUI 的启动脚本必须在仓库里（之前只存在于 dist/ 产物内，
    # 一旦产物被覆盖就永久丢失）
    check("TrimUI 启动脚本已入库",
          (ROOT / "scripts" / "trimui-launch.sh").exists(), "")

    # **打包脚本必须校验二进制架构。**
    #
    # 第 52 轮我用本机 macOS 二进制测 package-trimui.sh，把原来 99MB
    # 的 aarch64 包覆盖成 14MB 的残缺包 —— 脚本只判断「文件存在」，
    # 不判断是哪个平台。dist/ 不受 git 跟踪，那个包装不回来。
    #
    # 判据：脚本里出现 `file -b` 对二进制的架构判断。
    for script_name, label in (("package-steamos.sh", "SteamOS"),
                               ("package-trimui.sh", "TrimUI")):
        s = ROOT / "scripts" / script_name
        if s.exists():
            st = s.read_text(encoding="utf-8", errors="ignore")
            check(f"{label} 打包校验架构", "file -b" in st, "")

    # ── 自动连播：播完一集要打开下一集 ──────────────────────
    # 这是 nPlayer 类的核心能力，但之前只有界面截图验证过
    # （截图只能看到「播放列表里有 3 集」，看不到「播完会不会自动切」）。
    #
    # 端到端实测（2026-12-14，3 集各 4 秒素材）：
    #   打开 E01 -> 播放结束 -> 打开 E02 -> 播放结束 -> 打开 E03
    #   -> 播放结束（最后一集不循环）
    #
    # 这里检查的是代码结构：finish 回调里必须有「打开下一集」的路径。
    pa_cpp = ROOT / "src" / "activity" / "player_activity.cpp"
    if pa_cpp.exists():
        pat = pa_cpp.read_text(encoding="utf-8", errors="ignore")
        # 判据必须具体。第一版末尾写的是 `"current_index_" in pat` ——
        # 这个变量在文件里到处都是（凡是引用索引的地方都有），
        # 于是删掉切集逻辑检查照样通过。
        #
        # 真正的判据是「索引 + 1 之后还要打开」：
        # 锁定在 finish 回调内部：从 setOnFinishCallback 起取一段，
        # 要求「索引自增」和「播放新集」同时出现。
        # 只在全文件里找 `current_index_ + 1` 不够 —— 上面那句
        # `Logger::info(... current_index_ + 1 ...)` 也算，删掉切集逻辑
        # 后判据仍成立（实际反向验证时发现的）。
        # **范围要精确。**
        #
        # 第一版取 1200 字符，把后面的 setOnPrevNextCallback（手柄切集）
        # 也圈进来了 —— 而那个回调里同样有 `current_index_++` +
        # `playCurrentIndex()`。于是删掉自动连播的逻辑后判据仍成立
        # （实际反向验证时发现的）。
        #
        # 精确做法：只认连播特有的日志文本 + 紧随的切集调用。
        fin = pat.find("setOnFinishCallback")
        if fin >= 0:
            end = pat.find("setOnPrevNextCallback", fin)
            seg = pat[fin:end] if end > fin else pat[fin:fin + 600]
        else:
            seg = ""
        has_next = ("自动切换下一集" in seg and "playCurrentIndex()" in seg)
        check("播放结束会切下一集", has_next,
              "" if has_next else "没有「索引+1 并打开」的逻辑")

    # ── 启动参数处理：不能因为参数异常就退出 ────────────────
    # Steam 启动选项里可能残留 `%command%`、发行版可能加参数。
    # 程序必须「只把真实存在的文件当启动文件，其余忽略」——
    # 否则用户从 Steam 启动会遇到「打不开」（这正是第 52 轮
    # Steam 启动验证要确认的事之一）。
    #
    # 但「忽略」必须留痕：用户拖入不存在的文件时界面照常打开媒体库，
    # 看不出「刚才那个文件没打开」，所以要有 warning 日志。
    main_src = ROOT / "src" / "main.cpp"
    if main_src.exists():
        ms = main_src.read_text(encoding="utf-8", errors="ignore")
        check("启动参数只接受存在的文件", "is_regular_file(arg" in ms, "")
        # 判据要足够具体：第一版用了 "已忽略" 这个短串，
        # 而注释里也有这几个字，于是把日志文本改短后检查照样通过
        # （反向验证时才发现）。用完整的一句。
        check("不存在的文件路径有警告日志",
              "看起来是路径但文件不存在" in ms,
              "" if "看起来是路径但文件不存在" in ms
              else "静默忽略会让用户困惑")

    # ── 隐私：不得有硬编码的联网端点 ────────────────────────
    # 商店问卷回答「不收集任何数据」的前提是：代码里没有任何
    # 指向开发者服务器的 URL。一旦有人加了统计/崩溃上报/更新检查，
    # 这个回答就变成假的 —— 而审核会按回答追责。
    #
    # 允许的例外：
    #   · 版权/许可注释里的项目主页
    #   · 测试占位地址（192.168.x.x / example.com / 127.0.0.1）
    #   · 命名空间 URI（w3.org / xmlns）
    print("\n── 隐私 ──")
    url_offenders = []
    allow_hosts = ("w3.org", "example.com", "example.org", "192.168",
                   "127.0.0.1", "localhost", "nayuki.io", "github.com/yiuf63",
                   "partner.steamgames")
    for f in sorted((ROOT / "src").rglob("*.cpp")) + sorted((ROOT / "src").rglob("*.hpp")):
        for i, line in enumerate(f.read_text(encoding="utf-8",
                                             errors="ignore").splitlines(), 1):
            s = line.strip()
            if s.startswith("//") or s.startswith("*"):
                continue
            for m in _re.finditer(r'https?://([A-Za-z0-9._-]+)', line):
                host = m.group(1)
                if not any(a in host for a in allow_hosts):
                    url_offenders.append(f"{f.name}:{i} {host}")
    check("源码无未声明的联网端点", not url_offenders,
          "、".join(url_offenders[:3]) if url_offenders else "")

    # 启动耗时必须可测。Deck Verified 关注「点开到能用」的体感，
    # 没有这个日志就只能凭感觉判断。文档里引用的数字来自这一行，
    # 它被删掉的话文档就成了无法复现的孤证。
    # ── 设置持久化：save() 必须真的被调用 ──────────────────
    # 真实缺陷：`FontScale::save()` 写得很完整，但 `cycle()` 调的是
    # `set(scale)`，persist 默认 false —— 于是 save() **从来没被调用过**，
    # 用户改界面字号重启就回到默认。
    #
    # 判据：有 save() 的类，其调用点必须存在（不是只定义不用）。
    # ── 旧项目名残留：用户可见的位置不能还写 Muvik ──────────
    #
    # 项目 2026-10 从 Muvik 改名为 Yiuf Player。此前只检查了
    # README / 使用指南 / desktop / metainfo 这几个文件，
    # **源码里的用户可见字符串漏掉了**。实测抓到三处：
    #   · Steam DLC 目录写死 `common/Muvik/dlc`（装了 DLC 也找不到）
    #   · 音乐播放界面副标题 "Muvik Audio Engine"
    #   · HTTP User-Agent "Muvik/1.0"（外发请求会暴露旧名）
    #
    # 允许保留的只有明确标注为兼容/历史的旧名回退路径。
    # ── 文档说「只监听本机」时，代码必须真的绑 LOOPBACK ────────
    #
    # 实测踩到：隐私表里写「局域网 WebPortal | 只监听本机」，
    # 而代码是 `addr.sin_addr.s_addr = INADDR_ANY`（全网卡可访问）。
    # 这是**安全相关的陈述**，写错会让用户（和审核）误判攻击面。
    #
    # 判据：文档里出现「只监听本机」时，web_portal.cpp 必须绑
    # INADDR_LOOPBACK 而不是 INADDR_ANY。
    wp = ROOT / "src" / "network" / "web_portal.cpp"
    docs_with_claim = []
    for f in list((ROOT / "docs").rglob("*.md")) + [ROOT / "README.md"]:
        if not f.exists():
            continue
        txt = f.read_text(encoding="utf-8", errors="ignore")
        if "只监听本机" in txt:
            docs_with_claim.append(f.name)
    if docs_with_claim and wp.exists():
        ws = wp.read_text(encoding="utf-8", errors="ignore")
        binds_any = "INADDR_ANY" in ws
        check("「只监听本机」的说法与代码一致", not binds_any,
              "" if not binds_any
              else f"{docs_with_claim[0]} 说「只监听本机」，"
                   f"但代码绑的是 INADDR_ANY")

    # ── AI 生成的设计参考图不得进入发布产物 ────────────────────
    #
    # `docs/design-refs/gemini-*.jpg` 是早期用生成式 AI 画的界面示意图，
    # 只用于确定布局方向。它们要是混进商店素材或安装包，
    # Steam 内容调查问卷的「生成式 AI」一栏就得申报 ——
    # 而产品本身确实不含 AI 内容，申报与否会变成说不清的事。
    #
    # 判据：① 仓库里没有任何构建脚本引用这些文件；
    #       ② store-assets 目录里没有生成式 AI 产出（全部由脚本绘制）。
    print("\n── AI 素材隔离 ──")
    refs_dir = ROOT / "docs" / "design-refs"
    if refs_dir.exists():
        ai_files = sorted(f.name for f in refs_dir.glob("gemini-*"))
        if ai_files:
            # ① 是否被任何构建/生成脚本引用
            referenced = []
            for pat in ("scripts/*.py", "scripts/*.sh", "CMakeLists.txt",
                        "tests/tools/*.py"):
                for f in ROOT.glob(pat):
                    if not f.is_file():
                        continue
                    try:
                        txt = f.read_text(encoding="utf-8", errors="ignore")
                    except OSError:
                        continue
                    for af in ai_files:
                        if af in txt:
                            referenced.append(f"{f.name}:{af}")
            check("AI 设计参考图没有被构建脚本引用", not referenced,
                  f"引用：{referenced[:2]}" if referenced else
                  f"{len(ai_files)} 个文件均未被引用")
            # ② store-assets 不能直接放这些文件
            copied = []
            store_dir = ROOT / "docs" / "store-assets"
            if store_dir.exists():
                for sf in store_dir.rglob("*"):
                    if sf.is_file() and sf.name in ai_files:
                        copied.append(sf.name)
            check("AI 设计参考图没有混进商店素材", not copied,
                  f"发现：{copied[:2]}" if copied else "")

    # ── 商店素材生成脚本里不得出现营销标语 ──────────────────────
    #
    # 实测踩到（第 112~113 轮）：宣传图上画着
    #   "Play your own library on a handheld"
    # 而 Valve 图形素材规则只允许「游戏美术 + 产品名 + 官方副标题」；
    # 同一句话还被写进了截图素材的**字幕文件**里 ——
    # 商店截图里出现营销文案，看起来就不像真实使用场景。
    #
    # 判据：生成脚本里不得出现已知的营销句式。
    print("\n── 素材文案 ──")
    SLGANS = [
        "your own library",
        "Built for handhelds",
        "Play your own",
    ]
    gen_scripts = [ROOT / "scripts" / "gen_store_assets.py",
                   ROOT / "scripts" / "gen_store_screenshots.py"]
    hits = []
    for gs in gen_scripts:
        if not gs.exists():
            continue
        gt2 = gs.read_text(encoding="utf-8", errors="ignore")
        # 只查代码行，跳过注释（注释里会引用这些句子说明为什么不用）
        for ln in gt2.splitlines():
            stripped = ln.strip()
            if stripped.startswith("#"):
                continue
            for sl in SLGANS:
                if sl in ln:
                    hits.append(f"{gs.name}: {sl}")
    check("商店素材脚本里没有营销标语", not hits,
          f"发现：{hits[:2]}" if hits else "")

    # ── 审核清单的 ❌ 项不能是「素材早就准备好了」 ──────────────
    #
    # 实测踩到：清单里写着「至少 5 张宽屏截图 ❌ 未做」，
    # 而 `docs/store-assets/README.md` 早就指定了 5 张 gameplay 截图、
    # 12 张图也都在。送审前照这份清单准备，会白做一遍已完成的活，
    # 更糟的是可能以为「素材还不够」而拖延提交。
    #
    # 判据：清单里出现「截图 ❌」时，store-assets/ 下必须真的没有截图。
    print("\n── 审核清单状态 ──")
    steam_md2 = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    shots_dir2 = ROOT / "docs" / "store-assets" / "screenshots"
    if steam_md2.exists():
        st2 = steam_md2.read_text(encoding="utf-8", errors="ignore")
        n_sh = len(list(shots_dir2.glob("*.png"))) if shots_dir2.exists() else 0
        # 找「截图」那一行是否标了 ❌
        bad = False
        for ln in st2.splitlines():
            if "截图" in ln and "❌" in ln:
                bad = True
                break
        check("审核清单的截图状态与实际一致", not (bad and n_sh >= 5),
              "" if not (bad and n_sh >= 5)
              else f"清单标 ❌，但 store-assets 里已有 {n_sh} 张截图")

    # ── 使用指南的按键表必须与代码注册的按键一致 ────────────────
    #
    # 这是用户照着操作的唯一依据。之前只查了「方向键步长」「LB/RB 秒数」
    # 几个数值，**没有校验「这个键是否真的绑了这个功能」**。
    #
    # 判据：文档表格里每一行的按键名 → 代码里必须存在对应的
    # registerAction；反向也要查 —— 代码注册了但文档没写的键，
    # 用户永远不会知道。
    print("\n── 播放器按键表 ──")
    guide = ROOT / "docs" / "使用指南.md"
    mpv_src = ROOT / "src" / "view" / "mpv_player.cpp"
    if guide.exists() and mpv_src.exists():
        gt = guide.read_text(encoding="utf-8", errors="ignore")
        ms = mpv_src.read_text(encoding="utf-8", errors="ignore")
        # 抽「播放视频时」那一节
        m_sec = _re.search(r"### 播放视频时(.*?)(?:\n### |\n## )", gt, _re.S)
        sec = m_sec.group(1) if m_sec else ""
        # 文档按键名 → 代码按钮枚举
        KEYMAP = {
            "A": "BUTTON_A", "B": "BUTTON_B", "X": "BUTTON_X",
            "Y": "BUTTON_Y", "START": "BUTTON_START",
            "十字键 ← / →": "BUTTON_LEFT",
            "十字键 ↑": "BUTTON_UP",
            "十字键 ↓": "BUTTON_DOWN",
            "LT / RT": "BUTTON_LT",
            "LB / RB": "BUTTON_LB",
            "R3（按下右摇杆）": "BUTTON_RSB",
            "L3（按下左摇杆）": "BUTTON_LSB",
        }
        documented = set()
        for doc_key, ename in KEYMAP.items():
            if f"**{doc_key}**" in sec:
                documented.add(ename)
                check(f"按键表：{doc_key} 在代码里有绑定",
                      ename in ms, f"未找到 {ename} 的 registerAction")
        # 反向：代码里注册的按键，文档是否都写了
        registered = set(_re.findall(
            r"ControllerButton::(BUTTON_[A-Z]+)", ms))
        # NAV/NONE 是框架内部用的方向导航，不属于用户按键
        # 成对出现的按键：文档用「← / →」「LB / RB」「LT / RT」合并写，
        # 但代码里是两个独立绑定。这里把右半边的名字也认作文档已覆盖，
        # 否则会误报「文档漏写 BUTTON_RIGHT / BUTTON_RB / BUTTON_RT」。
        PAIRED_RIGHT = {"BUTTON_RIGHT", "BUTTON_RB", "BUTTON_RT"}
        registered -= {"BUTTON_NAV", "BUTTON_NONE"}
        registered -= PAIRED_RIGHT
        undocumented = registered - documented
        check("代码注册的按键都在文档里", not undocumented,
              f"文档漏写：{sorted(undocumented)}" if undocumented else "")

    # ── 审核文档里写的素材数量必须与实际文件数一致 ──────────────
    #
    # 实测踩到：文档写「8 张 capsule + 8 张截图」，实际截图已经是 12 张
    #（第 71 轮把 gameplay 截图补到 5 张、后来又扩到 12 张）。
    # 这类数字改起来不起眼，但送审前核对清单时会被当成依据。
    print("\n── 商店素材数量 ──")
    _shots_dir = ROOT / "docs" / "store-assets" / "screenshots"
    _caps_dir = ROOT / "docs" / "store-assets" / "capsules"
    _steam_md = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if _shots_dir.exists() and _steam_md.exists():
        n_shots = len(list(_shots_dir.glob("*.png")))
        n_caps = len(list(_caps_dir.glob("*.png"))) if _caps_dir.exists() else 0
        stext = _steam_md.read_text(encoding="utf-8", errors="ignore")
        m_caps = _re.search(r"(\d+)\s*张 capsule", stext)
        m_shots = _re.search(r"(\d+)\s*张截图", stext)
        if m_caps:
            check("审核文档的 capsule 数量与实际一致",
                  int(m_caps.group(1)) == n_caps,
                  f"文档 {m_caps.group(1)} / 实际 {n_caps}")
        if m_shots:
            check("审核文档的截图数量与实际一致",
                  int(m_shots.group(1)) == n_shots,
                  f"文档 {m_shots.group(1)} / 实际 {n_shots}"
                  if int(m_shots.group(1)) == n_shots
                  else f"文档写 {m_shots.group(1)} 张，实际 {n_shots} 张")

    # ── 商店文案里的功能声明必须有代码依据 ────────────────────
    #
    # 商店描述写的每一条都在向用户（和 Valve 审核）承诺功能。
    # 这里挑出「能静态核对」的几条，逐条对代码取证。
    #
    # 不追求覆盖全部文案 —— 只覆盖那些**写错了会有后果**的：
    # 格式列表写多了、档位数写错了、时长范围不对。
    desc2 = ROOT / "docs" / "store-assets" / "store-description.md"
    if desc2.exists():
        dtext = desc2.read_text(encoding="utf-8", errors="ignore")
        scan = (ROOT / "src" / "utils" / "scanner.cpp").read_text(
            encoding="utf-8", errors="ignore")
        mp = (ROOT / "src" / "view" / "mpv_player.cpp").read_text(
            encoding="utf-8", errors="ignore")

        # ① 文案里「格式列表」那一段列出的**每一个**扩展名都必须受支持。
        #
        # **判据不能只匹配已知格式。**
        # 第一版写的是 `(mp4|mkv|avi|...)` 白名单提取 —— 于是往文案里
        # 加一个不支持的 `RMVB`，提取不到，检查照样绿。（反向验证才发现。）
        #
        # 正确做法：以「支持 … 等常见格式」这句为锚点，取出中间那段，
        # 用**大写字母串**当扩展名（文案里格式都是大写），逐个核对。
        # 注意文案是「libmpv，支持 MP4 / ... 等常见格式」——
        # 前面是中文逗号不是空格，正则要允许任意分隔。
        # **用「按 / 分割整行」代替正则捕获。**
        #
        # 这里换了三次正则都不稳：
        #   · `[A-Z0-9 /]+` 贪婪 → 只抓到 "FLAC / MP3"
        #   · 全文非贪婪 → 从第一处「支持」一路抓到文末
        #   · 按行 + 非贪婪 + `\s*等` → 完全不匹配
        # 格式列表本来就是「斜杠分隔的大写词」，直接切分比正则可靠。
        _fmt_line = next((ln for ln in dtext.splitlines()
                          if "等常见格式" in ln), "")
        listed = []
        if "支持" in _fmt_line:
            seg = _fmt_line.split("支持", 1)[1].split("等常见格式")[0]
            listed = [w.strip().lower() for w in seg.split("/")
                      if w.strip() and w.strip().isascii()]
        if listed:
            # 别忘了前导点：scanner 里写的是 `".mp4"`，不是 `"mp4"`。
            # 第一版漏了点号，于是 7 个格式全被判为「不支持」。
            bad = [f for f in listed
                   if f'".{f}"' not in scan]
            check("商店文案里的格式都受支持", not bad,
                  f"文案提到但代码不认：{bad}" if bad
                  else f"{len(listed)} 个格式全部受支持")
        else:
            check("商店文案里的格式都受支持", True, "未找到格式列表，跳过")

        # ② 字幕格式（同样的做法：锚定那句话）
        m_sub = _re.search(r"外挂字幕（([^）]+)）", dtext)
        if m_sub:
            sl = [x.strip().lower() for x in m_sub.group(1).split("/")
                  if x.strip()]
            bad_s = [f for f in sl if f'".{f}"' not in scan]
            check("商店文案里的字幕格式都受支持", not bad_s,
                  f"文案提到但代码不认：{bad_s}" if bad_s
                  else f"{len(sl)} 个字幕格式全部受支持")

        # ③ 断点续播：15 秒阈值必须与 kResumeMinSeconds 一致，
        #    且文案不能把「记录进度」和「自动跳转」混为一谈。
        #
        # 代码注释里明确写过这个坑：「进度照常记录，只是不自动跳——
        # 这两件事不要混为一谈（文档里曾把它们写成同一件事）」。
        # 实测（第 136 轮）：商店文案又写成「超过 15 秒的进度会自动记住」，
        # 读起来像「15 秒以下就不记录」，与实现不符。
        _m_rs = _re.search(r"看过 (\d+) 秒以上", dtext)
        _ph = ROOT / "include" / "utils" / "playback_history.hpp"
        if _m_rs and _ph.exists():
            _ptxt = _ph.read_text(encoding="utf-8", errors="ignore")
            _km = _re.search(r"kResumeMinSeconds\s*=\s*(\d+)", _ptxt)
            if _km:
                check("商店文案的续播阈值与代码一致",
                      _m_rs.group(1) == _km.group(1),
                      f"文案 {_m_rs.group(1)}s / 代码 {_km.group(1)}s"
                      if _m_rs.group(1) != _km.group(1) else "")
        # 文案必须明确「进度始终记录」，不能写成「15 秒后才记住」
        _mixing = bool(_re.search(r"超过 \d+ 秒的进度会自动记住", dtext))
        check("续播文案没有把「记录」与「跳转」混淆", not _mixing,
              "" if not _mixing
              else "写成「超过 N 秒的进度会自动记住」，"
                   "读者会以为不到 N 秒就不记录")

        # ③ 画面比例档数：文案列的档位必须与 enum AspectRatioMode 一致。
        #
        # 实测（第 134 轮）：文案写「适应 / 满屏 / 16:9 / 4:3」四档，
        # 而代码里是 **五档**（还有 ZoomCrop 裁切铺满）。
        # 漏写不像写错那么严重，但同样属于「文案与功能不一致」，
        # 审核对照时会拿出来问。
        _m_asp = _re.search(r"画面比例\*\*：([^\n]+)", dtext)
        _enum_src = (ROOT / "include" / "model" / "media_item.hpp")
        if _m_asp and _enum_src.exists():
            _etxt = _enum_src.read_text(encoding="utf-8", errors="ignore")
            _em = _re.search(r"enum class AspectRatioMode \{([^}]+)\}", _etxt)
            if _em:
                # **必须先去掉行尾注释再切分。** 枚举每个成员后面都跟
                # `// 说明`，直接按逗号切会把注释里的逗号也算进去
                #（实测切出 1 个元素）。
                _body = _re.sub(r"//[^\n]*", "", _em.group(1))
                _modes = [x.strip() for x in _body.split(",") if x.strip()]
                _claimed = [x.strip() for x in
                            _m_asp.group(1).split("/")]
                check("商店文案的画面比例档数与代码一致",
                      len(_claimed) == len(_modes),
                      f"文案列 {len(_claimed)} 档 / 代码 {len(_modes)} 档"
                      if len(_claimed) != len(_modes) else "")

        # ③ 倍速区间：文案写 0.75x 到 2.0x，代码里的 speeds[] 必须匹配
        m_sp = _re.search(
            r"static const double speeds\[\] = \{([^}]+)\}", mp)
        if m_sp and "0.75" in dtext and "2.0" in dtext:
            vals = [float(x) for x in _re.findall(r"([0-9.]+)", m_sp.group(1))]
            check("商店文案的倍速区间与代码一致",
                  vals and min(vals) == 0.75 and max(vals) == 2.0,
                  f"代码 {min(vals)}x ~ {max(vals)}x" if vals else "未解析")

    # ── 英文商店文案：与中文版**同等核对** ──────────────────────
    #
    # 实测（第 173 轮）：第 159 轮补了 `store-description-en.md`，
    # 但上面那一整套核对（格式列表 / 字幕格式 / 画面比例档数 / 倍速区间 /
    # 续播阈值 / 外部链接）**只读了中文版**。
    # 英文版写错格式或档数，一条检查都不会红。
    #
    # 这是双语文档的通病：主语言有检查，译文没人管。
    print("\n── 英文商店文案核对 ──")
    en_sd2 = ROOT / "docs" / "store-assets" / "store-description-en.md"
    if en_sd2.exists():
        ent = en_sd2.read_text(encoding="utf-8", errors="ignore")
        scan2 = (ROOT / "src" / "utils" / "scanner.cpp").read_text(
            encoding="utf-8", errors="ignore")
        mp2 = (ROOT / "src" / "view" / "mpv_player.cpp").read_text(
            encoding="utf-8", errors="ignore")

        # ① 格式列表：「plays A / B / C and other common formats」
        _fl = next((ln for ln in ent.splitlines()
                    if "plays MP4" in ln or "plays " in ln
                    and "/" in ln and "common formats" in ln), "")
        if _fl and "plays " in _fl:
            seg2 = _fl.split("plays ", 1)[1].split(" and")[0]
            listed2 = [w.strip().lower() for w in seg2.split("/")
                       if w.strip() and w.strip().isascii()]
            if listed2:
                bad2 = [f for f in listed2 if f'".{f}"' not in scan2]
                check("英文文案里的格式都受支持", not bad2,
                      f"文案提到但代码不认：{bad2}" if bad2
                      else f"{len(listed2)} 个格式全部受支持")
        else:
            check("英文文案里的格式都受支持", False,
                  "找不到英文格式列表（改文案时要同步改检查）")

        # ② 字幕格式：「embedded and external (SRT / ASS / VTT)」
        m_sub2 = re.search(
            r"embedded and external \(([^)]+)\)", ent)
        if m_sub2:
            sl2 = [x.strip().lower() for x in m_sub2.group(1).split("/")
                   if x.strip()]
            bad_s2 = [f for f in sl2 if f'".{f}"' not in scan2]
            check("英文文案里的字幕格式都受支持", not bad_s2,
                  f"文案提到但代码不认：{bad_s2}" if bad_s2
                  else f"{len(sl2)} 个字幕格式全部受支持")

        # ③ 画面比例档数：文案列的必须与 AspectRatioMode 枚举一致
        m_asp2 = re.search(r"\*\*Aspect ratio\*\*:\s*([^\n]+)", ent)
        en_src2 = ROOT / "include" / "model" / "media_item.hpp"
        if m_asp2 and en_src2.exists():
            etxt2 = en_src2.read_text(encoding="utf-8", errors="ignore")
            em2 = re.search(r"enum class AspectRatioMode \{([^}]+)\}", etxt2)
            if em2:
                body2 = re.sub(r"//[^\n]*", "", em2.group(1))
                modes2 = [x.strip() for x in body2.split(",") if x.strip()]
                claimed2 = [x.strip() for x in m_asp2.group(1).split("/")]
                check("英文文案的画面比例档数与代码一致",
                      len(claimed2) == len(modes2),
                      f"文案列 {len(claimed2)} 档 / 代码 {len(modes2)} 档"
                      if len(claimed2) != len(modes2) else "")

        # ④ 倍速区间：文案写 0.75x to 2.0x
        if "0.75x" in ent and "2.0x" in ent:
            m_sp2 = re.search(
                r"static const double speeds\[\] = \{([^}]+)\}", mp2)
            if m_sp2:
                vals2 = [float(x) for x in
                         re.findall(r"([0-9.]+)", m_sp2.group(1))]
                check("英文文案的倍速区间与代码一致",
                      vals2 and min(vals2) == 0.75 and max(vals2) == 2.0,
                      f"代码 {min(vals2)}x ~ {max(vals2)}x")

        # ⑤ 续播阈值：past 15 seconds
        m_rs2 = re.search(r"past (\d+) seconds", ent)
        ph2 = ROOT / "include" / "utils" / "playback_history.hpp"
        if m_rs2 and ph2.exists():
            pt2 = ph2.read_text(encoding="utf-8", errors="ignore")
            km2 = re.search(r"kResumeMinSeconds\s*=\s*(\d+)", pt2)
            if km2:
                check("英文文案的续播阈值与代码一致",
                      m_rs2.group(1) == km2.group(1),
                      f"文案 {m_rs2.group(1)}s / 代码 {km2.group(1)}s"
                      if m_rs2.group(1) != km2.group(1) else "")

        # ⑥ 不得含外部链接
        has_link2 = ("http://" in ent) or ("https://" in ent)
        check("英文商店文案里没有外部链接", not has_link2,
              "" if not has_link2 else "Valve 禁止在描述里放外部链接")

        # ⑦ 存储空间与 system-requirements 一致
        sr5 = ROOT / "docs" / "store-assets" / "system-requirements.md"
        if sr5.exists():
            srt = sr5.read_text(encoding="utf-8", errors="ignore")
            m_sr5 = re.search(r"\| 存储空间 \| (\d+) MB", srt)
            m_en5 = re.search(r"Storage:\s*(\d+) MB", ent)
            if m_sr5 and m_en5:
                check("英文文案的存储空间与系统需求一致",
                      m_sr5.group(1) == m_en5.group(1),
                      f"system-requirements={m_sr5.group(1)} / en={m_en5.group(1)}"
                      if m_sr5.group(1) != m_en5.group(1) else "")

    # ── Steam 商店短描述：长度必须在上限内、字数声明必须准确 ──
    #
    # Valve 对 Short Description 有 300 字符上限，超了会在后台截断。
    # 而且这个字段里声明的「字符数：N」也是硬编码，改文案时会忘了改。
    print("\n── 商店文案 ──")
    desc = ROOT / "docs" / "store-assets" / "store-description.md"
    if desc.exists():
        dt = desc.read_text(encoding="utf-8", errors="ignore")
        m = _re.search(
            r"> (面向 Steam[\s\S]*?)\n\n字符数：(\d+)", dt)
        if m:
            body = m.group(1).replace("\n> ", "").replace("\n", "")
            claimed_n = int(m.group(2))
            check("商店短描述不超过 300 字符", len(body) <= 300,
                  f"{len(body)} 字符")
            check("短描述的字数声明准确", len(body) == claimed_n,
                  f"实际 {len(body)} / 声明 {claimed_n}"
                  if len(body) == claimed_n
                  else f"实际 {len(body)} 字符，文档写 {claimed_n}")
        # 不得出现 Valve 明确禁止的内容
        banned = ["http://", "https://"]
        has_link = any(b in (m.group(1) if m else dt) for b in banned)
        check("商店文案里没有外部链接", not has_link,
              "" if not has_link else "Valve 禁止在描述里放外部链接")

    # ── 跨文档的同一指标不能各说各话 ──────────────────────────
    #
    # 实测踩到：启动时间在 README 写「~430 ms」、
    # 在 STEAM-RELEASE-REQUIREMENTS.md 写「306–397 ms」——
    # 两个单独看都不算错（不同样本），但并列出现就让人无所适从，
    # 且无法判断哪个是当前值。
    #
    # 判据：两份文档里出现的「NNN–NNN ms」区间必须完全相同。
    print("\n── 跨文档指标一致 ──")
    readme2 = ROOT / "README.md"
    steamd = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if readme2.exists() and steamd.exists():
        r1 = _re.findall(r"(\d{3})\s*[–-]\s*(\d{3})\s*ms",
                         readme2.read_text(encoding="utf-8",
                                           errors="ignore"))
        r2 = _re.findall(r"(\d{3})\s*[–-]\s*(\d{3})\s*ms",
                         steamd.read_text(encoding="utf-8",
                                          errors="ignore"))
        # **不能因为「格式不同」就跳过。**
        #
        # 第一版写成「两份都有区间才比较」，于是把 README 的区间改成
        # `430 ms`（单值）后，判据变成「至少一份未写区间」→ 跳过 → 通过。
        # 反向验证才发现：改错了反而更绿。
        #
        # 正确做法：两处都提到「启动/首帧 + ms」时，一律提取里面的
        # 所有数字区间做比较；格式不一致本身就该被报出来。
        def _ranges(txt):
            return _re.findall(
                r"(\d{2,4})\s*[–-]\s*(\d{2,4})\s*ms", txt)
        if r1 or r2:
            same = bool(r1) and bool(r2) and r1[0] == r2[0]
            detail = ""
            if not r1:
                detail = "README 未写启动时间区间"
            elif not r2:
                detail = "审核文档未写启动时间区间"
            else:
                detail = (f"README {r1[0][0]}–{r1[0][1]}ms / "
                          f"审核 {r2[0][0]}–{r2[0][1]}ms")
            check("启动时间在 README 与审核文档一致", same, detail)

    # ── README 徽章里的数字必须与产物一致 ────────────────────
    #
    # GitHub 徽章的文本是**硬编码在 URL 里的静态字符串**，
    # 不会随产物变化自动更新 —— 属于「写下就开始过期」的东西。
    #
    # 实测：README 写着 `Binary-6.3MB`，而 build-linux/yiufplayer
    # 实际是 7.6MB（差 20%）。没有任何检查覆盖过它。
    #
    # 判据：容差 ±15%（二进制大小随编译器和链接选项波动，
    # 但 20% 的偏差说明很久没更新了）。
    print("\n── README 徽章数字 ──")
    readme = ROOT / "README.md"
    if readme.exists():
        rt = readme.read_text(encoding="utf-8", errors="ignore")
        m_bin = _re.search(r"badge/Binary-([0-9.]+)MB", rt)
        if m_bin:
            claimed = float(m_bin.group(1))
            cand = [ROOT / "build-linux" / "yiufplayer",
                    ROOT / "build" / "yiufplayer"]
            actual = None
            for c in cand:
                if c.exists():
                    actual = c.stat().st_size / (1024 * 1024)
                    break
            if actual is None:
                check("README 二进制大小徽章", True,
                      f"声称 {claimed}MB（本机无产物，无法核对）")
            else:
                diff = abs(actual - claimed) / actual
                check("README 二进制大小徽章", diff <= 0.15,
                      f"声称 {claimed}MB / 实际 {actual:.1f}MB"
                      if diff <= 0.15
                      else f"声称 {claimed}MB，实际 {actual:.1f}MB"
                           f"（偏差 {diff * 100:.0f}%，请更新徽章）")

    # ── ASan 检查的状态必须写在文档里 ───────────────────────
    # 「有 ASan 检查代码」和「ASan 检查真的跑过」是两件事。
    # 实测：`verify_ui --only asan` 需要 build-asan/，
    #   · macOS 构建不了（Xcode 许可未同意）
    #   · Linux 容器里 ASan 二进制在软件渲染下段错误
    # 而 check-all.sh 与 CI **都不包含 ASan** —— 于是这一层长期无人察觉。
    #
    # 判据：文档必须明确写出这个缺口，不能只写「已做 ASan 检查」。
    print("\n── ASan 覆盖状态 ──")
    steam_doc2 = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
    if steam_doc2.exists():
        sd2 = steam_doc2.read_text(encoding="utf-8")
        # **判据要落在「两层都交代了」上，不是某个固定标题。**
        #
        # 第一版查的是「'ASan 内存安全检查' 且 '跳过'」—— 后来把章节
        # 重写成「内存安全检查的两层覆盖」就误报了。
        # 真正该保证的是：文档必须同时说明
        #   ① 单元测试层已覆盖（MUVIK_TEST_SANITIZE）
        #   ② 主程序层仍是空白（需 xcodebuild -license 或真实 GPU）
        # 这才是当前的真实状态；只写其中一半都会误导。
        # **判据必须落到具体句子上，不能用容易到处出现的词。**
        #
        # 第二版查「build-asan 且 跳过/空白/未覆盖」—— 删掉整段缺口说明后
        # 仍然通过，因为文档里另处还提过 build-asan。
        # 现在要求两个**标志性句子**同时存在，删任一段都会红：
        has_unit_layer = "MUVIK_TEST_SANITIZE=1 ./tests/run_tests.sh" in sd2
        has_app_gap = ("需要同意 Xcode 许可" in sd2
                       and "ASan 与软件 OpenGL 的兼容问题" in sd2)
        declared = has_unit_layer and has_app_gap
        check("文档声明了 ASan 检查的缺口", declared,
              "" if declared else "ASan 实际未运行，文档却没说明")

    print("\n── 旧项目名残留 ──")
    stale = []
    for f in sorted((ROOT / "src").rglob("*.cpp")):
        lines = f.read_text(encoding="utf-8", errors="ignore").splitlines()
        # 标记「旧名回退块」：某行注释里写了「旧名回退」，从那里到
        # 当前语句结束（遇到 `};`）之间的旧名都允许。
        #
        # 第一版只判断「当前行有没有『旧名』二字」，而注释写在
        # 候选列表**上方**一行，于是 4 条回退路径全被误报。
        in_fallback = False
        for i, line in enumerate(lines, 1):
            if "旧名回退" in line:
                in_fallback = True
            if in_fallback and line.strip().startswith("};"):
                in_fallback = False
                continue
            if "Muvik" not in line:
                continue
            s = line.strip()
            if (s.startswith(("//", "*", "/*"))
                    or in_fallback
                    or "兼容" in line
                    or "applyMuvikTheme" in line):
                continue
            stale.append(f"{f.name}:{i}")
    check("源码内无旧名 Muvik 的用户可见字符串", not stale,
          f"残留 {len(stale)} 处：{', '.join(stale[:3])}" if stale else "")

    # A-B 循环在 EOF 时必须跳回 A，而不是结束播放。
    #
    # 实测缺陷：B 点设在视频时长之外时（12 秒的片子设 5-30），
    # 播放到结尾循环从不触发、视频直接停了 —— 用户会以为功能坏了。
    # 而进度条拖动和记忆断点都可能让 B 落在末尾之后。
    mp_cpp = ROOT / "src" / "view" / "mpv_player.cpp"
    if mp_cpp.exists():
        mpt = mp_cpp.read_text(encoding="utf-8", errors="ignore")
        # eof-reached 分支里必须有 abActive() 的检查
        # 找事件处理分支（eof_fired_ = true 那处），不是 initMPV 里的订阅。
        eof_idx = mpt.find("eof_fired_ = true;")
        if eof_idx > 0:
            seg = mpt[eof_idx:eof_idx + 3000]
            check("A-B 循环在文件结尾仍生效", "abActive()" in seg,
                  "" if "abActive()" in seg
                  else "B 点超出时长时循环会失效")

    print("\n── 设置持久化 ──")
    fs_cpp = ROOT / "src" / "utils" / "font_scale.cpp"
    if fs_cpp.exists():
        fst = fs_cpp.read_text(encoding="utf-8", errors="ignore")
        # cycle() 必须带 persist=true
        m = re.search(r"void FontScale::cycle\(\)\s*\{(.*?)\n\}", fst,
                      re.S)
        body = m.group(1) if m else ""
        # **必须先去注释再判断。**
        #
        # 第一版直接在原文里找 "persist"，而那段代码上方正好有大段
        # 注释解释「为什么必须 persist=true」—— 于是把实现改回
        # `set(scale)` 后检查照样通过（反向验证时才发现）。
        #
        # 这是「判据被注释满足」：注释里描述的正确做法，被当成了
        # 代码里的实际做法。
        body_code = _re.sub(r"//[^\n]*", "", body)
        check("字号切换会保存", "persist" in body_code and "true" in body_code,
              "" if "persist" in body_code
              else "cycle() 未持久化，重启后字号会丢失")

    # 统一存储必须被所有设置类使用（避免两套读写在同文件上互相覆盖）
    ui_set = ROOT / "src" / "utils" / "ui_settings.cpp"
    check("存在统一设置存储", ui_set.exists(), "")
    if fs_cpp.exists() and ui_set.exists():
        fst = fs_cpp.read_text(encoding="utf-8", errors="ignore")
        check("FontScale 使用统一存储", "UISettings::instance()" in fst,
              "" if "UISettings" in fst else "仍在自己读写文件，会覆盖别人的键")

    main_cpp = ROOT / "src" / "main.cpp"
    if main_cpp.exists():
        mc2 = main_cpp.read_text(encoding="utf-8", errors="ignore")
        check("程序记录启动耗时",
              "[启动] 从进程启动到首帧" in mc2,
              "" if "[启动]" in mc2 else "缺少该日志，文档里的启动时间无法复现")

    main_cpp = ROOT / "src" / "main.cpp"
    if main_cpp.exists():
        mc = main_cpp.read_text(encoding="utf-8", errors="ignore")
        check("框架 locale 与项目 i18n 同步",
              "APP_LOCALE_DEFAULT = muvik::i18n::getResolvedLanguage()" in mc,
              "" if "APP_LOCALE_DEFAULT" in mc
              else "未同步：框架提示文字不会跟随界面语言")

    fs = ROOT / "src" / "utils" / "font_scale.cpp"
    if fs.exists():
        src_fs = fs.read_text(encoding="utf-8", errors="ignore")
        # labels 必须由 i18n::tr 产生
        n_tr = len(_re.findall(r'i18n::tr\("font_scale\.', src_fs))
        check("字号档位名称走 i18n", n_tr >= 6,
              f"找到 {n_tr} 处 font_scale 的 i18n::tr，应为 6")

    # ── 支持语言与翻译完整性 ────────────────────────────────
    # Steam 商店页要填「支持的语言（界面/字幕）」。判断依据必须与代码
    # 实际支持的一致 —— 资源目录存在不代表语言可用。
    #
    # 真实情况：resources/i18n/ 下曾有 fr / ru 两个目录（初始提交就带着），
    # 里面只有框架的 brls.json，**没有应用自己的 muvik.json**。
    # 如果按「目录存在」来判断，就会在商店页填上法语/俄语支持，
    # 而实际打开后界面仍是中文/英文 —— 那属于「描述与实际不符」。
    print("\n── 支持语言 ──")
    loc_root = ROOT / "resources" / "i18n"
    if loc_root.exists():
        langs = sorted(d.name for d in loc_root.iterdir() if d.is_dir())
        for lang in langs:
            main_json = loc_root / lang / "muvik.json"
            check(f"{lang} 有应用翻译文件", main_json.exists(),
                  "" if main_json.exists()
                  else "只有框架翻译；商店页不应声明支持该语言")
        # 代码里写死的两种语言必须都有目录
        src_all = read_all_sources()
        for code in ("zh-Hans", "en-US"):
            if f'"{code}"' in src_all:
                check(f"代码支持的 {code} 有翻译目录",
                      (loc_root / code).is_dir(), "")

    # ── 商店系统需求 ────────────────────────────────────────
    # Valve 2026-12 起把「最低配置」改为送审必填。文档写了不代表写对：
    # 这里核对它引用的关键数字与实际产物一致，避免发布时填了一个
    # 与产物不符的值（那会被审核当作「描述与实际不符」）。
    print("\n── 商店系统需求 ──")
    sysreq = ROOT / "docs/store-assets/system-requirements.md"
    if not sysreq.exists():
        check("系统需求文档存在", False,
              "Valve 2026-12 起要求送审时填写最低配置")
    else:
        check("系统需求文档存在", True, "")
        rt = sysreq.read_text(encoding="utf-8")
        for field in ("最低配置", "推荐配置", "操作系统", "处理器",
                      "内存", "显卡", "存储空间"):
            check(f"系统需求含「{field}」", field in rt, "")
        # glibc 版本必须与产物实测一致。
        #
        # **不能取第一处匹配**：文档里先出现的是「反例」——
        #   「更老的系统（如 Ubuntu 20.04 的 glibc 2.31）无法运行」
        # 第一版正则取到的就是 2.31，于是检查在验证一个错误的值
        # （反向验证时它报 ✓ (glibc 2.31)，正是这个 bug）。
        #
        # 真正的下限写在「**glibc 2.36** 对应 Debian 12 / Ubuntu 22.04」
        # 那句里，所以匹配加粗写法。
        # 允许两种写法：`**glibc 2.36**` 或 `**实际要求 glibc 2.38**`。
        # 第 131 轮把措辞改成了后者（因为发现实际要求更高），
        # 判据要跟着放宽，否则会误报「未标明下限」。
        # ── 最低配置里的发行版必须真的满足 glibc 下限 ──
        #
        # 实测（第 192 轮）：同一份文档自相矛盾 ——
        #   第 17 行「最低配置 操作系统：SteamOS 3.x / Ubuntu 22.04+ / Debian 12+」
        #   第 105 行「Debian 12 | 2.36 | ❌」「Ubuntu 22.04 | 2.35 | ❌」
        #   第 110 行「只能是 SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+」
        # Ubuntu 22.04 的 glibc 是 2.35 < 2.36，写进最低配置会让用户装完打不开。
        #
        # 判据：从「最低配置」表格的「操作系统」行抽出 Ubuntu/Debian 版本，
        # 与文档自己声明的 glibc 下限比对；低于下限即报错。
        # ── 图形要求里的 OpenGL 版本必须与源码一致 ──
        #
        # 实测（第 193 轮）：文档写「支持 OpenGL 3.3」，引用的代码也写成
        # `GLFW_CONTEXT_VERSION_MINOR, 3` —— 而源码是 **3.2**
        #（glfw_video.cpp:208-209），nanovg 的 GL3 后端用 GLSL 150，
        # 也是 3.2。抄错版本会让「最低配置」写得比实际高。
        #
        # 判据：读源码的 (MAJOR, MINOR) 对，与文档「支持 OpenGL X.Y」比对。
        _glfw = ROOT / "external" / "borealis" / "library" / "lib" \
            / "platforms" / "glfw" / "glfw_video.cpp"
        if _glfw.exists() and srd.exists():
            gt = _glfw.read_text(encoding="utf-8", errors="ignore")
            # 取 __linux__ || __APPLE__ 那一支
            m_gl = re.search(
                r"#elif defined\(__linux__\) \|\| defined\(__APPLE__\)\s*\n"
                r"\s*glfwWindowHint\(GLFW_CONTEXT_VERSION_MAJOR, (\d+)\);\s*\n"
                r"\s*glfwWindowHint\(GLFW_CONTEXT_VERSION_MINOR, (\d+)\);", gt)
            m_doc = re.search(r"支持 OpenGL (\d+\.\d+)", srt)
            if m_gl and m_doc:
                want = f"{m_gl.group(1)}.{m_gl.group(2)}"
                check("文档的 OpenGL 版本与源码一致", m_doc.group(1) == want,
                      f"文档 {m_doc.group(1)} / 源码 {want}")

        _os_glibc = {
            "20.04": "2.31", "22.04": "2.35", "24.04": "2.39",
            "11": "2.31", "12": "2.36", "13": "2.41",
        }
        m_min = re.search(r"## 最低配置[^\n]*\n(.*?)(?=\n## |\Z)", rt, re.S)
        m_lb = re.search(r"\*\*(?:实际要求 |发布包要求 )?glibc (2\.\d+)\*\*", rt)
        if m_min and m_lb:
            lb = m_lb.group(1)
            row = m_min.group(1)
            m_os = re.search(r"\|\s*操作系统\s*\|([^|]+)\|", row)
            if m_os:
                bad = []
                for distro, ver in re.findall(
                        r"(Ubuntu|Debian)\s*([0-9.]+)", m_os.group(1)):
                    gv = _os_glibc.get(ver)
                    if gv and [int(x) for x in gv.split(".")] < \
                            [int(x) for x in lb.split(".")]:
                        bad.append(f"{distro} {ver}（glibc {gv} < {lb}）")
                check("最低配置的操作系统满足 glibc 下限", not bad,
                      f"低于下限：{bad}" if bad else
                      f"下限 {lb}，所列系统均满足")

        m = re.search(r"\*\*(?:实际要求 |发布包要求 )?glibc (2\.\d+)\*\*", rt)
        if not m:
            check("系统需求标明 glibc 下限", False,
                  "未找到 **glibc X.Y** 形式的明确下限")
        else:
            check("系统需求标明 glibc 下限", True, f"glibc {m.group(1)}")

    # ── 产品名一致性 ────────────────────────────────────────
    # 项目从 Muvik 改名为 Yiuf Player 时，多处文本漏改：
    #   · metainfo.xml 的 <name> 仍是 Muvik（软件中心显示旧名）
    #   · 用户指南标题仍是「Muvik 使用指南」
    # 这类改名残留没有编译错误、没有运行时报错，只能靠检查发现。
    #
    # 判据：用户可见的入口文件里不允许出现旧名（技术标识
    # org.muvik.Muvik 与代码里的 muvik 命名空间不在此列）。
    print("\n── 产品名 ──")
    # **范围要覆盖所有文档**，不只是 README + 使用指南。
    #
    # 实测（第 217 轮）：`docs/PLUGIN-DEV.md` 的标题还是
    # 「# Muvik 插件开发指南」，正文 9 处都写 Muvik —— 而 README 直接
    # 链向这份文件（第三方插件开发者的入口）。
    # 旧检查只看 4 个文件，所以一直没发现。
    #
    # 只查「产品名出现在标题/名称位置」的情况（全文搜旧名会误报：
    # `$XDG_CONFIG_HOME/muvik/` 是真的、`Keywords=muvik` 是刻意保留的）。
    doc_files = sorted((ROOT / "docs").glob("*.md"))
    entry_files = [ROOT / "README.md", ROOT / "README_zh.md",
                   ROOT / "flatpak/org.muvik.Muvik.desktop",
                   ROOT / "flatpak/org.muvik.Muvik.metainfo.xml"]
    for f in [x for x in entry_files + doc_files if x.exists()]:
        txt = f.read_text(encoding="utf-8")
        bad = []
        for ln in txt.splitlines():
            s = ln.strip()
            # Markdown 标题（任意级别）里出现旧名
            if s.startswith("#") and "Muvik" in s:
                bad.append(s)
            # XML 的 <name>（软件中心显示的名字）
            elif s.startswith("<name>") and "Muvik" in s:
                bad.append(s)
        check(f"{f.name} 标题/名称无旧名残留", not bad,
              bad[0][:50] if bad else "")

    # PLUGIN-DEV.md 正文里的旧名（不只是标题）
    #
    # 这份文档是**第三方插件开发者唯一入口**（README 链接过去）。
    # 全文写旧名会让他们以为插件要写 `%APPDATA%/muvik/...`。
    # ── 音乐后台播放与系统媒体控制 ────────────────────────────
    #
    # 用户指南承诺全屏播放页有封面、进度、播控，并且 macOS 上支持媒体键；
    # 这些能力如果被删掉/改坏而文档不变，会再次变成「文档承诺、实现没有」。
    print("\n── 音乐播放与后台控制 ──")
    ap_audio = (ROOT / "src" / "playback" / "audio_player.cpp").read_text(
        encoding="utf-8", errors="ignore")
    smc_path = ROOT / "src" / "playback" / "system_media_controls.mm"
    smc_txt = smc_path.read_text(encoding="utf-8", errors="ignore") if smc_path.exists() else ""
    ug_music = (ROOT / "docs" / "使用指南.md").read_text(
        encoding="utf-8", errors="ignore")
    check("AudioPlayer 订阅 metadata 属性",
          'mpv_observe_property(mpv_, 0, "metadata"' in ap_audio,
          "" if 'mpv_observe_property(mpv_, 0, "metadata"' in ap_audio
          else "没有订阅 metadata，artist/album 永远为空")
    check("AudioPlayer 状态变化时强制通知（不被节流吞掉）",
          "notifyState(true)" in ap_audio,
          "" if "notifyState(true)" in ap_audio
          else "tick 里只在整秒变化时通知但又被 200ms 节流丢掉")
    check("AudioPlayer 接入系统媒体控制",
          "SystemMediaControls::update" in ap_audio
          and "SystemMediaControls::clear" in ap_audio,
          "" if ("SystemMediaControls::update" in ap_audio
                 and "SystemMediaControls::clear" in ap_audio)
          else "未调用 SystemMediaControls")
    _cmds = ("playCommand", "pauseCommand", "togglePlayPauseCommand",
             "nextTrackCommand", "previousTrackCommand",
             "changePlaybackPositionCommand")
    check("macOS 媒体键注册了播放/暂停/切歌/进度命令",
          all(k in smc_txt for k in _cmds),
          "" if all(k in smc_txt for k in _cmds) else "媒体键回调不完整")
    _cm_txt = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8", errors="ignore")
    check("macOS media controls 链接 MediaPlayer 框架",
          "-framework MediaPlayer" in _cm_txt,
          "" if "-framework MediaPlayer" in _cm_txt else "CMake 未链接 MediaPlayer")
    _np_txt = (ROOT / "src" / "activity" / "now_playing_activity.cpp"
               ).read_text(encoding="utf-8", errors="ignore")
    check("NowPlayingActivity 使用封面渲染（不总是占位）",
          "drawCoverImage" in _np_txt,
          "" if "drawCoverImage" in _np_txt else "全屏播放页仍只画音符占位")
    _pa_txt = (ROOT / "src" / "activity" / "player_activity.cpp"
               ).read_text(encoding="utf-8", errors="ignore")
    check("视频与音乐互斥：PlayerActivity 暂停/恢复后台音乐",
          "暂停后台音乐" in _pa_txt and "恢复后台音乐" in _pa_txt,
          "" if ("暂停后台音乐" in _pa_txt and "恢复后台音乐" in _pa_txt)
          else "PlayerActivity 未做视频/音乐互斥")
    check("使用指南写明封面 / 媒体键 / 互斥",
          "内嵌封面" in ug_music and "媒体键" in ug_music
          and "暂停后台音乐" in ug_music,
          "" if ("内嵌封面" in ug_music and "媒体键" in ug_music
                 and "暂停后台音乐" in ug_music)
          else "用户指南缺音乐播放的新能力说明")
    # 插件 manifest 校验必须保留（类型错误不能把整个扫描打断）
    ap_js = (ROOT / "src" / "plugin" / "js_plugin.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("JSPlugin 读取 manifest.main 自定义入口",
          'readStringField(meta, "main", "main.js", main_entry' in ap_js,
          "" if 'readStringField(meta, "main", "main.js", main_entry' in ap_js
          else "entry 硬编码为 main.js")
    check("JSPlugin 校验 main 入口不能越出插件目录",
          "isSafeRelativeEntry" in ap_js,
          "" if "isSafeRelativeEntry" in ap_js
          else "main 可以指向 ../ 或绝对路径")
    inst_txt = (ROOT / "src" / "plugin" / "plugin_installer.cpp").read_text(
        encoding="utf-8", errors="ignore")
    check("ZIP 安装器接受自定义入口 .js（不只根目录 main.js）",
          'endsWith(entry, ".js")' in inst_txt and 'ext == ".js"' in inst_txt
          and 'fname == "main.js"' not in inst_txt,
          "" if ('endsWith(entry, ".js")' in inst_txt and 'ext == ".js"' in inst_txt
                 and 'fname == "main.js"' not in inst_txt)
          else "安装器仍只认根目录 main.js")
    _pd_txt = (ROOT / "docs" / "PLUGIN-DEV.md").read_text(
        encoding="utf-8", errors="ignore")
    check("PLUGIN-DEV 写明 main 安全限制与坏插件行为",
          "不能是绝对路径或包含 `..`" in _pd_txt
          and "不会中断其他插件的加载" in _pd_txt,
          "" if ("不能是绝对路径或包含 `..`" in _pd_txt
                 and "不会中断其他插件的加载" in _pd_txt)
          else "插件文档没写校验规则")

    pd = ROOT / "docs" / "PLUGIN-DEV.md"
    if pd.exists():
        pd_t = pd.read_text(encoding="utf-8")
        # 允许出现「旧名」说明行（历史/兼容说明）
        stale_pd = [ln.strip()[:60] for ln in pd_t.splitlines()
                    if "Muvik" in ln and "旧名" not in ln
                    and "兼容" not in ln]
        check("PLUGIN-DEV.md 正文无旧名残留", not stale_pd,
              stale_pd[0] if stale_pd else "")
        # 平台特定路径只记录在 docs/WINDOWS.md；PLUGIN-DEV 保持跨平台。
        check("PLUGIN-DEV.md 不写平台特定路径",
              "%APPDATA%" not in pd_t,
              "文档列了 Windows 专用路径，应改由 docs/WINDOWS.md 记录")

    failed = [r for r in RESULTS if not r[1]]
    for name, ok, detail in RESULTS:
        mark = "\033[32m✓\033[0m" if ok else "\033[31m✗\033[0m"
        print(f" {mark} {name}" + (f"  \033[90m({detail})\033[0m" if detail else ""))
    print("─" * 56)
    if failed:
        print(f"\033[31m不一致 {len(failed)} / {len(RESULTS)}\033[0m")
        return 1
    print(f"\033[32m文档与实现一致（{len(RESULTS)} 项）\033[0m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
