#!/usr/bin/env python3
"""从发行包组装 SteamPipe depot 内容，并生成真实的上传配置。

为什么需要这一步：
    Steam 要求的目录布局与我们的发行包不同 —— 发行包是
    `yiufplayer-steamos-x86_64-<日期>/`，而 Steam 会把 depot 内容
    直接铺到游戏安装目录。中间的「换名字、剔掉本机状态文件、
    填 AppID/DepotID」如果手工做，每次发版都要重来一遍，且容易漏。

    Steam 的硬性要求（上架后会反复吃到）：
      · 启动脚本必须可执行，且路径在 depot 内
      · depot 里不能混入开发者本机的配置/日志
      · 各平台内容不能混在同一个 depot

用法：
    # 只组装内容、检查完整性（不连 Steam，可离线跑）
    python3 scripts/prepare-steampipe.py --package dist/yiufplayer-steamos-x86_64-20261216

    # 填真实 ID 并生成可上传的配置（123456 / 123457 只是占位示例，
    # 本脚本会拒绝把明显的占位 ID 当作真实 ID 生成上传配置）
    python3 scripts/prepare-steampipe.py --package <目录> --appid <真实AppID> --depotid <真实DepotID>

GPL-3.0 源码声明：
    depot 内容必须包含 THIRD-PARTY-NOTICES.md 中的项目源码地址
    https://github.com/yiuf63/YiufPlayer ；本脚本在组装后会检查这一项。

生成的目录结构：
    content/                      ← depot 内容（直接铺到游戏根目录）
        yiufplayer
        run.sh
        resources/
        lib/
    scripts/app_build.vdf         ← steamcmd 用的上传配置
    scripts/depot_build_linux.vdf

注意：**本脚本不上传**。上传需要 steamcmd 与有权限的账号：
    steamcmd +login <账号> +run_app_build ../scripts/app_build.vdf +quit
"""

import argparse
import os
import re
import shutil
import stat
import sys

# 发行包里不该进 depot 的东西。
#
# 除了体积，更重要的是**隐私与正确性**：开发者本机跑过之后，
# 包里会出现播放历史、配置、日志。这些上传上去等于分发给所有用户。
EXCLUDE_NAMES = {
    ".DS_Store",
    "README.txt",          # 面向手动安装的用户，Steam 版由商店页代替
    "add_to_steam.py",     # Steam 版不需要「添加到 Steam」，它本来就在 Steam 里
}
EXCLUDE_PREFIXES = ("._",)
EXCLUDE_DIRS = {"config", "thumbnails"}


def is_excluded(name: str) -> bool:
    if name in EXCLUDE_NAMES:
        return True
    if name.startswith(EXCLUDE_PREFIXES):
        return True
    if name.endswith(".log") or name.endswith(".dat"):
        return True
    return False


def copy_tree(src: str, dst: str, *, quiet: bool = False) -> tuple[int, int]:
    """复制目录树，跳过排除项。返回 (文件数, 字节数)。"""
    files = 0
    total = 0
    for root, dirs, names in os.walk(src):
        dirs[:] = [d for d in dirs if d not in EXCLUDE_DIRS]
        rel = os.path.relpath(root, src)
        target = dst if rel == "." else os.path.join(dst, rel)
        os.makedirs(target, exist_ok=True)
        for n in names:
            if is_excluded(n):
                if not quiet:
                    print(f"    排除 {os.path.join(rel, n) if rel != '.' else n}")
                continue
            s = os.path.join(root, n)
            d = os.path.join(target, n)
            # 符号链接按原样复制（resources 里可能有）
            if os.path.islink(s):
                linkto = os.readlink(s)
                if os.path.lexists(d):
                    os.remove(d)
                os.symlink(linkto, d)
                files += 1
                continue
            shutil.copy2(s, d)
            files += 1
            total += os.path.getsize(d)
    return files, total


def check_required(content: str) -> list[str]:
    """检查 depot 内容是否满足启动的硬性条件。返回问题列表。"""
    problems = []

    exe = os.path.join(content, "yiufplayer")
    if not os.path.isfile(exe):
        problems.append("缺少 yiufplayer 可执行文件")

    launcher = os.path.join(content, "run.sh")
    if not os.path.isfile(launcher):
        problems.append("缺少 run.sh 启动脚本")
    else:
        mode = os.stat(launcher).st_mode
        if not (mode & stat.S_IXUSR):
            problems.append("run.sh 没有可执行权限（Steam 会启动失败）")
        else:
            # 启动脚本必须自己 cd 与设 LD_LIBRARY_PATH，
            # 否则从 Steam 启动时工作目录不可控、找不到 libmpv。
            with open(launcher, "r", encoding="utf-8", errors="ignore") as f:
                body = f.read()
            if "LD_LIBRARY_PATH" not in body:
                problems.append("run.sh 没有设置 LD_LIBRARY_PATH（Steam 启动会缺 libmpv）")

    for sub in ("resources", "lib"):
        p = os.path.join(content, sub)
        if not os.path.isdir(p):
            problems.append(f"缺少 {sub}/ 目录")
        elif not os.listdir(p):
            problems.append(f"{sub}/ 是空的")

    # 资源目录里必须有字体，否则界面一个文字都不显示。
    #
    # 第一版写成 `if os.path.isdir(fonts):` 再检查内容 —— 那样**目录不存在时
    # 整个检查被跳过**，删掉 resources/font/ 后仍然返回「全部通过」。
    # 实测发现后改成无条件检查。
    fonts = os.path.join(content, "resources", "font")
    if not os.path.isdir(fonts):
        problems.append("缺少 resources/font/ 目录，界面会没有文字")
    else:
        ttfs = [f for f in os.listdir(fonts) if f.endswith(".ttf")]
        if not ttfs:
            problems.append("resources/font/ 里没有 .ttf 字体，界面会没有文字")

    # GPL-3.0 §6：Steam depot 没有 README.txt，源码获取方式必须随包可见。
    notices = os.path.join(content, "THIRD-PARTY-NOTICES.md")
    if not os.path.isfile(notices):
        problems.append("缺少 THIRD-PARTY-NOTICES.md（GPL-3.0 源码声明）")
    else:
        with open(notices, "r", encoding="utf-8", errors="ignore") as f:
            nbody = f.read()
        if "https://github.com/yiuf63/YiufPlayer" not in nbody:
            problems.append("THIRD-PARTY-NOTICES.md 缺少 Yiuf Player 源码地址 "
                            "https://github.com/yiuf63/YiufPlayer")
    if not os.path.isfile(os.path.join(content, "LICENSE")):
        problems.append("缺少 LICENSE（GPL-3.0 全文）")

    return problems


def fill_template(template: str, values: dict[str, str]) -> str:
    out = template
    for k, v in values.items():
        out = out.replace(f"<{k}>", v)
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--package", required=True, help="发行包目录")
    ap.add_argument("--appid", default="", help="Steam 应用 ID（可留空，只组装内容）")
    ap.add_argument("--depotid", default="", help="Steam depot ID（可留空）")
    ap.add_argument("--out", default="steampipe", help="输出目录")
    args = ap.parse_args()

    pkg = args.package
    if not os.path.isdir(pkg):
        print(f"错误：找不到发行包目录 {pkg}", file=sys.stderr)
        return 1

    # **占位 ID 醒目提示**：仓库里的模板用 123456/123457 作为占位；
    # 真实 AppID/DepotID 只有 owner 在 Steamworks 创建后才会存在。
    placeholder_ids = {"", "0", "123456", "123457"}
    if args.appid or args.depotid:
        if (args.appid in placeholder_ids or args.depotid in placeholder_ids):
            print("错误：AppID/DepotID 仍是占位符（123456/123457/空），"
                  "不能生成上传配置。", file=sys.stderr)
            print("      请 owner 在 Steamworks 创建应用/depot 后提供真实 ID。",
                  file=sys.stderr)
            return 1
        if not (args.appid.isdigit() and args.depotid.isdigit()):
            print("错误：AppID/DepotID 必须是数字。", file=sys.stderr)
            return 1

    content = os.path.join(args.out, "content")
    scripts = os.path.join(args.out, "scripts")

    print(f"=== 组装 depot 内容 ===")
    print(f"  来源: {pkg}")
    print(f"  目标: {content}")
    if os.path.isdir(content):
        shutil.rmtree(content)
    os.makedirs(content, exist_ok=True)

    files, total = copy_tree(pkg, content)
    print(f"  复制 {files} 个文件，{total / 1024 / 1024:.1f} MB")

    # 老的兼容别名不进 depot。
    #
    # `muvik` 是项目改名（Muvik → Yiuf Player）前留下的软链，
    # 给「照着旧文档操作的老用户」用的。Steam 用户是全新的，
    # 多一个名字只会让人困惑「这两个是不是不同程序」。
    legacy = os.path.join(content, "muvik")
    if os.path.islink(legacy) or os.path.isfile(legacy):
        os.remove(legacy)
        print("  移除旧名兼容软链 muvik")

    print("=== 检查启动条件 ===")
    problems = check_required(content)
    if problems:
        for p in problems:
            print(f"  ✗ {p}")
        print("\n检查未通过，不能上传。")
        return 1
    print("  ✓ 可执行文件、启动脚本、资源、库都在位")
    print("  ✓ run.sh 有可执行权限且设置了 LD_LIBRARY_PATH")

    # 生成配置
    os.makedirs(scripts, exist_ok=True)
    have_ids = bool(args.appid and args.depotid)

    if have_ids:
        with open("scripts/app_build_template.vdf", encoding="utf-8") as f:
            app_t = f.read()
        with open("scripts/depot_build_linux_template.vdf", encoding="utf-8") as f:
            depot_t = f.read()

        app_vdf = fill_template(app_t, {"APPID": args.appid, "DEPOTID": args.depotid})
        depot_vdf = fill_template(depot_t, {"DEPOTID": args.depotid})

        app_path = os.path.join(scripts, "app_build.vdf")
        depot_path = os.path.join(scripts, "depot_build_linux.vdf")
        with open(app_path, "w", encoding="utf-8") as f:
            f.write(app_vdf)
        with open(depot_path, "w", encoding="utf-8") as f:
            f.write(depot_vdf)
        print(f"=== 已生成上传配置 ===")
        print(f"  {app_path}   (AppID={args.appid})")
        print(f"  {depot_path} (DepotID={args.depotid})")
        print()
        print("上传命令：")
        print(f"  steamcmd +login <账号> +run_app_build {os.path.abspath(app_path)} +quit")
    else:
        print("=== 未提供 --appid/--depotid ===")
        print("  内容已组装完毕，但没有生成上传配置。")
        print("  ⚠️ AppID / DepotID 仍待 owner 在 Steamworks 创建应用与 depot 后替换。")
        print("     默认代码 AppID = 123456（占位）；SteamPipe 模板中的 "
              "123456/123457 均不可用于上传。")
        print("  拿到真实 ID 后重跑本脚本并带上这两个参数。")

    # 汇报体积
    print()
    print("=== depot 内容构成 ===")
    for sub in sorted(os.listdir(content)):
        p = os.path.join(content, sub)
        if os.path.isdir(p):
            n = 0
            sz = 0
            for r, _, fs in os.walk(p):
                for f in fs:
                    full = os.path.join(r, f)
                    n += 1
                    # 软链不能算体积：lib/ 里 177 个 soname 软链都指向
                    # 同一个 .so，按 getsize 统计会把占用翻一倍
                    #（实测 lib/ 显示 376MB，du 是 213MB）。
                    if not os.path.islink(full):
                        sz += os.path.getsize(full)
            print(f"  {sub + '/':16s} {n:5d} 个文件  {sz / 1024 / 1024:7.1f} MB")
        else:
            print(f"  {sub:16s}         {os.path.getsize(p) / 1024 / 1024:7.1f} MB")

    return 0


if __name__ == "__main__":
    sys.exit(main())
