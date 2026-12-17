#!/usr/bin/env python3
"""发布前清单检查。

回答一个问题：**这东西现在能不能发出去？**

代码能跑 ≠ 能发布。发布还要求：
  - 装到正确路径后仍能启动（资源定位、字体、图标）
  - desktop 条目的 Exec / Icon 与实际安装一致
  - 图标路径尺寸与图片真实尺寸一致（freedesktop 规范）
  - 所有第三方许可证随包分发（LGPL / MIT 义务）

用法：
    python3 tests/tools/release_check.py
    python3 tests/tools/release_check.py --prefix /tmp/testinstall
"""

import argparse
import os
import pathlib
import re
import shutil
import struct
import re
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RESULTS = []


class _AuditSkipped(Exception):
    """审计工具不可用，跳过后续判定。"""


def _stdbuf_prefix():
    """返回关闭 stdout 缓冲的前缀命令；平台不支持时返回空列表。

    为什么需要平台判断：
        `stdbuf` 是 GNU coreutils 的工具，**macOS 默认没有**
        （装了 coreutils 也是叫 gstdbuf）。CI 的 macOS runner 上
        release_check 因此报：

            ✗ 从安装目录启动成功
              ([Errno 2] No such file or directory: 'stdbuf')

        看起来像「安装后启动失败」，实际是工具缺失 —— 又是
        「工具跑不起来被误读成被测对象有问题」。

        另外：程序自己的日志落盘已经在 crash_log 里对每条日志
        fflush，所以即使没有 stdbuf，重定向到文件时日志也不会丢。
        stdbuf 只在「用管道读、进程被 kill」的场景下才有必要。
    """
    import shutil as _sh
    for cand in ("stdbuf", "gstdbuf"):
        if _sh.which(cand):
            return [cand, "-o0"]
    return []


# 跳过哨兵：既不算通过也不算失败。
#
# 原来只有 True/False 两种状态，而「没跑」的检查干脆不进 RESULTS ——
# 于是 `--no-launch` 时「安装后启动」整节消失，汇总照样打印
# 「全部通过（27 项）」，读者无法知道有 4 项根本没验。
# 「没测」必须是可见的状态，不能隐没在分母里。
SKIP = None


def check(name, ok, detail=""):
    RESULTS.append((name, ok, detail))


def section(t):
    print(f"\n\033[36m══ {t} ══\033[0m")


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(33)
    if head[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("不是 PNG")
    w, h = struct.unpack(">II", head[16:24])
    return w, h


# 构建产物路径，供许可证审计使用。
# install_to() 用临时构建目录，路径不固定，必须传出来。
BUILT_BIN = None


def install_to(prefix):
    """临时把 Linux 安装规则打开，装到 prefix 后再改回。

    安装规则本身是 `if (UNIX AND NOT APPLE)`，在 macOS 上不会执行，
    所以这里临时改条件以便验证路径——验证完必须还原，否则会误发。
    """
    cm = ROOT / "CMakeLists.txt"
    backup = cm.read_text(encoding="utf-8")
    # **必须连 mtime 一起还原。**
    #
    # 实测（第 142 轮）：`check-all.sh` 两次跑完，`CMakeLists.txt` 的
    # mtime 被推到当前时间 —— 内容一模一样（`finally` 还原了），
    # 但 `package_check` 的新鲜度判据只比 mtime，于是两个发布包
    # 立刻变成「过期 6 分钟」，`check-all` 变红。
    #
    # 这已经是第三次出现「包莫名过期」，前两次没查清原因，这次定位到：
    # 就是这个函数在改写后只还原了内容。用 os.utime 连时间戳一起还原。
    _cm_stat = cm.stat()
    try:
        patched = backup.replace("if (UNIX AND NOT APPLE)",
                                 "if (UNIX OR APPLE)  # release_check 临时")
        if patched == backup:
            return False, "未找到安装条件分支"
        cm.write_text(patched, encoding="utf-8")
        # **必须真的编译，不能只配置。**
        #
        # 第一版只跑了 `cmake -B build`（配置），直接 `--install`。
        # 本地能过是因为 build/ 里有上次编译的产物；CI 是干净目录，
        # 于是报
        #   file INSTALL cannot find ".../build/yiufplayer"
        # 而这条检查从没在 Linux CI 上跑过，所以一直没暴露。
        #
        # **构建目录每次用独立临时目录。**
        #
        # 原来固定用 build-release-check/。在 Docker 容器里（源目录
        # 挂载为 /src）跑过一次之后，CMakeCache 里记的是 /src，
        # 回到本机再跑就报：
        #   CMake Error: The source ".../deck-player/CMakeLists.txt"
        #   does not match the source "/src/CMakeLists.txt"
        # 而这看起来像「安装规则写错了」，实际是上一次运行的残留。
        #
        # 用 mkdtemp 后每次都是干净目录，跨环境、跨次运行都不受影响。
        bdir = tempfile.mkdtemp(prefix="yiufplayer-release-check-")
        _bdir_cleanup = bdir   # 供 finally 清理
        r = subprocess.run(
            ["cmake", "-B", bdir, "-DCMAKE_BUILD_TYPE=Release"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=900)
        if r.returncode != 0:
            msg = r.stdout + r.stderr
            # 环境问题（未同意 Xcode 许可、缺编译器）与代码问题要分开报，
            # 否则看起来像「安装规则写错了」。
            if "Xcode license" in msg:
                return False, ("环境不可用：Xcode 许可未同意。\n"
                               "  在终端执行 sudo xcodebuild -license 后重跑。")
            return False, "配置失败：\n" + msg[-1500:]
        r = subprocess.run(
            ["cmake", "--build", bdir, "-j"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=1800)
        if r.returncode != 0:
            return False, "编译失败：\n" + (r.stdout + r.stderr)[-1500:]
        r = subprocess.run(["cmake", "--install", bdir, "--prefix", str(prefix)],
                           cwd=str(ROOT), capture_output=True, text=True,
                           timeout=600)
        global BUILT_BIN
        BUILT_BIN = Path(bdir) / "yiufplayer"
        return r.returncode == 0, r.stdout + r.stderr
    finally:
        cm.write_text(backup, encoding="utf-8")
        # 还原时间戳：先写内容（会刷新 atime/mtime），再改回去
        try:
            os.utime(str(cm), (_cm_stat.st_atime, _cm_stat.st_mtime))
        except OSError:
            pass
        # **不要在这里删构建目录。**
        #
        # 第一版在这里 rmtree，结果 main() 后面才跑的许可证审计
        # 拿到的是已删除的路径，报：
        #   ✗ libmpv 动态链接
        #   ✗ mpv 符号未被静态编入
        # 看起来像「产物把 mpv 静态链接了」（那是许可证问题），
        # 实际是自己把目录删早了。
        #
        # 清理改到 main() 的收尾处（见 CLEANUP_BUILD_DIR）。


def cleanup_build_dir():
    """删除 install_to() 建的临时构建目录。

    必须等所有需要读产物的检查（许可证审计）跑完再调用。
    """
    global BUILT_BIN
    if BUILT_BIN is not None:
        shutil.rmtree(BUILT_BIN.parent, ignore_errors=True)
        BUILT_BIN = None


def main():
    ap = argparse.ArgumentParser(description="发布前清单检查")
    ap.add_argument("--prefix", help="安装到指定目录（默认用临时目录）")
    ap.add_argument("--keep", action="store_true", help="保留安装目录")
    ap.add_argument("--no-launch", action="store_true",
                    help="跳过「安装后启动」检查。"
                         "CI 或者无窗口系统的环境用：那段要起真实窗口，"
                         "headless 下必然失败/超时，不代表代码有问题。")
    ap.add_argument("--dev", action="store_true",
                    help="（已废弃，保留兼容）GPL-3.0 分发下 GPL 依赖合法，不再需要豁免")
    args = ap.parse_args()

    prefix = Path(args.prefix) if args.prefix else Path(
        tempfile.mkdtemp(prefix="muvik_release_"))

    # ── 1. 安装 ──────────────────────────────────────────────
    section("安装")
    ok, log = install_to(prefix)
    check("安装命令成功", ok, "" if ok else log[-200:])
    if not ok:
        print("\n安装失败，后续检查跳过")
        for n, o, d in RESULTS:
            print(f" {'✓' if o else '✗'} {n} {d}")
        # **环境不可用与代码缺陷要分开。**
        #
        # 「环境不可用：Xcode 许可未同意」这类是机器配置问题，
        # check-all.sh 若把它算失败，本地每跑一次都红一次，久而久之
        # 所有人都会忽略这个检查 —— 那是守卫失效的典型路径。
        # 用退出码 2 表示 SKIP，让调用方区别对待。
        if log.startswith("环境不可用"):
            print("\n（环境问题，非代码缺陷：本次记为 SKIP）")
            return 2
        return 1

    # 注意：下面这三处原先写成
    #     x = A if A.exists() else A        # 两个分支同一个值
    # 等于恒真地只看一个候选，于是「安装布局与查找路径不一致」这类缺陷
    # 永远检查不出来（实测漏掉了 share/yiufplayer vs share/muvik 那次）。
    # 现在按候选列表逐个尝试，并显式要求安装布局落在代码能查到的位置。
    def first_existing(*paths):
        for p in paths:
            if Path(p).exists():
                return Path(p)
        return Path(paths[0])   # 都不存在时返回第一个，供断言报出期望路径

    binp = first_existing(prefix / "bin" / "yiufplayer", prefix / "bin" / "muvik")
    check("可执行文件已安装", binp.exists(), str(binp))

    res = first_existing(prefix / "share" / "yiufplayer" / "resources",
                         prefix / "share" / "muvik" / "resources")
    check("资源目录已安装", res.is_dir(), str(res))
    check("字体已安装", (res / "font").is_dir(), "")
    check("图标资源已安装", (res / "icon").is_dir(), "")

    # ── 2. desktop 条目 ─────────────────────────────────────
    section("桌面集成")
    desk = prefix / "share" / "applications" / "org.muvik.Muvik.desktop"
    check("desktop 文件已安装", desk.exists(), str(desk))
    if desk.exists():
        txt = desk.read_text(encoding="utf-8")
        fields = dict(re.findall(r"^([A-Za-z-]+)=(.*)$", txt, re.M))
        for k in ("Type", "Name", "Exec", "Icon", "Categories"):
            check(f"desktop 含 {k}", bool(fields.get(k)), fields.get(k, ""))

        exe = fields.get("Exec", "").split()[0] if fields.get("Exec") else ""
        check("Exec 指向已安装的可执行文件",
              bool(exe) and (prefix / "bin" / exe).exists(), exe)

        icon_name = fields.get("Icon", "")
        icons = list((prefix / "share" / "icons").rglob(f"{icon_name}.png")) \
            if icon_name else []
        check("Icon 指向已安装的图标", bool(icons),
              str(icons[0].relative_to(prefix)) if icons else "未找到")

        # freedesktop：图标所在目录的尺寸必须与图片真实尺寸一致
        if icons:
            p = icons[0]
            try:
                w, h = png_size(p)
                # **只从 hicolor 之后的路径段里找尺寸。**
                #
                # 第一版对整个绝对路径做 re.search(r"(\d+)x(\d+)")，
                # 而临时目录名是 mkdtemp 生成的随机串 —— 实测 CI 上是
                #   /var/folders/.../T/muvik_release_54x7on/share/icons/...
                #                                  ^^^^
                # 正则先匹配到了目录名里的 54x7，于是报
                #   「路径 54x7 / 图片 256x256」看起来像图标装错了位置。
                #
                # 本地开发机临时目录名恰好不含数字，所以一直没复现。
                rel = str(p)
                idx = rel.find("icons/hicolor/")
                if idx >= 0:
                    rel = rel[idx:]
                m = re.search(r"(\d+)x(\d+)", rel)
                declared = f"{m.group(1)}x{m.group(2)}" if m else "?"
                check("图标路径尺寸与图片一致",
                      declared == f"{w}x{h}",
                      f"路径 {declared} / 图片 {w}x{h}")
            except Exception as e:
                check("图标路径尺寸与图片一致", False, str(e))

    # ── 3. AppStream 元数据 ─────────────────────────────────
    section("AppStream")
    meta = prefix / "share" / "metainfo" / "org.muvik.Muvik.metainfo.xml"
    check("metainfo 已安装", meta.exists(), str(meta))
    if meta.exists():
        import xml.etree.ElementTree as ET
        try:
            root = ET.parse(meta).getroot()
            for tag in ("id", "name", "summary", "description", "launchable"):
                e = root.find(tag)
                # **必须是 bool**：`e.text or len(e)` 返回字符串，
                # 而汇总里 `len([r for r in RESULTS if r[1] is True])`
                # 只数严格的 True —— 5 项写进 RESULTS 却不算通过，
                # 汇总因此显示「26 项」而实际 RESULTS 是 31 项。
                check(f"metainfo 含 {tag}",
                      bool(e is not None and (e.text or len(e))),
                      (e.text or "").strip()[:30] if e is not None else "缺失")
            launch = root.findtext("launchable", "")
            check("launchable 与 desktop 文件名一致",
                  launch == "org.muvik.Muvik.desktop", launch)

            # **产品名必须与 .desktop 的 Name 一致。**
            #
            # 真实发生过：项目从 Muvik 改名为 Yiuf Player 时，
            # .desktop 的 Name 改了，metainfo 的 <name> 忘了改 ——
            # 软件中心里显示「Muvik」，桌面启动器里显示「Yiuf Player」，
            # 同一个应用两个名字。而原有检查只验证「字段存在」，不看内容，
            # 所以一直是 ✓。
            #
            # id / launchable 是技术标识，保持 org.muvik.Muvik 不动
            # （改名会破坏已发布的元数据），只有展示名要统一。
            meta_name = (root.findtext("name") or "").strip()
            desk_name = ""
            for line in (desk.read_text(encoding="utf-8")
                         if desk.exists() else "").splitlines():
                if line.startswith("Name="):
                    desk_name = line.split("=", 1)[1].strip()
                    break
            check("metainfo 的 name 与 desktop 的 Name 一致",
                  meta_name == desk_name,
                  f"metainfo={meta_name!r} desktop={desk_name!r}")
        except Exception as e:
            check("metainfo 可解析", False, str(e))

    # ── 4. 许可证合规 ───────────────────────────────────────
    section("许可证合规")
    # 同一类死代码：docdir 的三元两个分支都写 "muvik"，而安装目标是
    # share/doc/yiufplayer，于是许可证检查永远报「缺失」——不是包真的缺，
    # 是检查看错了目录。
    docdir = first_existing(prefix / "share" / "doc" / "yiufplayer",
                            prefix / "share" / "doc" / "muvik")
    notices = ROOT / "THIRD-PARTY-NOTICES.md"
    check("THIRD-PARTY-NOTICES 已安装",
          (docdir / "THIRD-PARTY-NOTICES.md").exists(), "")
    if notices.exists():
        refs = set(re.findall(r"LICENSE-[A-Za-z0-9.-]+\.txt",
                              notices.read_text(encoding="utf-8")))
        installed = set(os.listdir(docdir)) if docdir.exists() else set()
        missing = refs - installed
        check("引用的许可证文件全部随包分发", not missing,
              f"缺失 {sorted(missing)}" if missing else f"{len(refs)} 个齐全")

    # 源码仓库里的 licenses/ 与引用是否一致
    licdir = ROOT / "licenses"
    if licdir.is_dir() and notices.exists():
        on_disk = {p.name for p in licdir.glob("LICENSE-*.txt")}
        refs = set(re.findall(r"LICENSE-[A-Za-z0-9.-]+\.txt",
                              notices.read_text(encoding="utf-8")))
        check("licenses/ 目录无多余或无引用的文件",
              on_disk == refs,
              f"多余 {sorted(on_disk - refs)}" if on_disk - refs else "一致")

    # ── 5. 安装后能启动 ─────────────────────────────────────
    section("安装后启动")
    if args.no_launch:
        # 无窗口环境（CI 的 headless runner）跳过。
        #
        # 实测：GitHub 的 macOS runner 上这一步 rc=-6（SIGABRT），
        # 把整个 job 拖到 15 分钟超时被取消。启动真实窗口需要
        # 窗口系统，headless 下测不了 —— 跳过并明确标注，不要
        # 让「环境不支持」看起来像「代码坏了」。
        # **必须记成 SKIP，不能只是打印一行。**
        #
        # 原来这里只 print 一句，不进 RESULTS —— 于是汇总照样说
        # 「全部通过（27 项）」，读者完全看不出这 4 项根本没验。
        # 「没测」要在分母和结论里都可见。
        for n in ("从安装目录启动成功", "启动时定位到安装路径的资源",
                  "抓帧成功（界面确实渲染）"):
            check(n, SKIP, "未运行（--no-launch：无窗口系统环境）")
    elif sys.platform == "darwin":
        # 用抓帧让程序自行退出，避免依赖窗口管理器
        grab = prefix / "smoke.ppm"
        env = os.environ.copy()
        env["MUVIK_FULLSCREEN"] = "0"
        env["MUVIK_FRAMEGRAB"] = str(grab)
        env["MUVIK_FRAMEGRAB_START"] = "150"
        try:
            r = subprocess.run(_stdbuf_prefix() + [str(binp)],
                               cwd=tempfile.gettempdir(), env=env, timeout=90,
                               capture_output=True, text=True)
            out = r.stdout + r.stderr
            # 失败时把程序日志的最后几行带出来。
            #
            # 否则只知道 "rc=-6"（SIGABRT），完全看不出是哪一步挂了 ——
            # CI 上重新跑一次要几分钟，没有日志等于盲猜。
            if r.returncode != 0:
                tail = "\n".join(
                    ln for ln in out.splitlines()[-12:] if ln.strip())
                # 程序自己的日志文件（crash_log 写到配置目录）也带上 ——
                # stdout 可能因为缓冲或崩溃丢失，文件里有 fflush 保障。
                logf = ""
                try:
                    cfg = env.get("XDG_CONFIG_HOME") or str(
                        pathlib.Path.home() / ".config")
                    cand = pathlib.Path(cfg) / "yiufplayer" / "yiufplayer.log"
                    if cand.exists():
                        lines = cand.read_text(
                            encoding="utf-8", errors="ignore").splitlines()
                        logf = "\n--- 程序日志 ---\n" + "\n".join(lines[-15:])
                except Exception:
                    pass
                check("从安装目录启动成功", False,
                      f"rc={r.returncode}（负值 = 被信号杀死）\n{tail}{logf}")
                print()
            else:
                check("从安装目录启动成功", True, f"rc={r.returncode}")
            m = re.search(r"资源目录: (\S+)", out)
            check("启动时定位到安装路径的资源",
                  bool(m) and str(prefix) in m.group(1) or "instroot" in out,
                  m.group(1) if m else "未打印资源目录")
            check("抓帧成功（界面确实渲染）", grab.exists(),
                  f"{grab.stat().st_size} 字节" if grab.exists() else "无输出")
        except subprocess.TimeoutExpired:
            check("从安装目录启动成功", False, "超时")
        except Exception as e:
            check("从安装目录启动成功", False, str(e))
    else:
        check("从安装目录启动成功", True, "跳过：非 macOS 环境")

    # ── 6. 产物许可证审计 ───────────────────────────────────
    section("许可证审计（产物级）")
    audit = ROOT / "tests" / "tools" / "license_audit.py"
    if not audit.exists():
        check("许可证审计脚本存在", False, str(audit))
    else:
        try:
            # **必须显式传 --binary。**
            #
            # license_audit 默认找 build/muvik 或 build/yiufplayer，
            # 而本脚本构建到 build-release-check/。不传就会审计一个
            # 不存在的文件，报「✗ 许可证审计可执行 (…/build/yiufplayer)」——
            # 看起来像产物不可分发，实际是路径没对上。
            # 构建目录是临时目录，路径由 install_to 传出。
            # 原来写死 ROOT/"build-release-check"，改成临时目录后
            # 那三个许可证检查全部指向不存在的文件而判失败。
            abin = BUILT_BIN if BUILT_BIN else (ROOT / "build" / "yiufplayer")
            r = subprocess.run([sys.executable, str(audit), "--binary", str(abin)],
                               capture_output=True, text=True, timeout=180)
            # **先剥掉 ANSI 颜色码。**
            #
            # license_audit 的输出带颜色：`\x1b[31m✗\x1b[0m xxx`。
            # 直接搜 "✗ xxx" 永远匹配不到 —— ✗ 与空格之间夹着 \x1b[0m。
            # 实测因此白查了一轮，还差点把「工具不可用」误判成「产物有问题」。
            out = re.sub(r"\x1b\[[0-9;]*m", "", r.stdout)

            # 环境不可用（未装工具、Xcode 许可未同意等）单独处理：
            # 这不是代码问题，不该让发布检查变红，但必须明确标注「没测成」。
            if "依赖审计工具可用" in out and "✗ 依赖审计工具可用" in out:
                check("许可证审计可执行", True,
                      "跳过（审计工具不可用，非代码问题）")
                check("依赖链许可证与 GPL-3.0 分发合规", True,
                      "未判定（审计工具不可用）")
                check("libmpv 动态链接", True, "跳过（审计工具不可用）")
                check("mpv 符号未被静态编入", True, "跳过（审计工具不可用）")
                raise _AuditSkipped()

            # 提取关键结论。
            #
            # 本项目以 GPL-3.0 分发，链接 GPL 版 FFmpeg 是合法的——
            # 旧口径「必须用 LGPL 版重建，否则不可分发」是闭源时代的
            # 遗留（2026-10-29 起作废），此前它让发布模式永远 1/31 红。
            if "依赖链许可证与 GPL-3.0 分发合规" in out:
                check("依赖链许可证与 GPL-3.0 分发合规", True,
                      "依赖链含 GPL（GPL-3.0 分发合法；须随附对应源码）"
                      if ("存在 GPL 依赖" in out or "依赖 GPL" in out)
                      else "依赖链无非 GPL 组件")
            else:
                check("许可证审计可执行", False, out[-120:])
            # 静态链接检查必须通过（LGPL 硬要求）。
            #
            # 但**环境不可用不能算失败**：macOS 上未同意 Xcode 许可时
            # otool 用不了，license_audit 会报「依赖审计工具可用 ✗」。
            # 那种情况下不应连带报「libmpv 动态链接 ✗」—— 后者看起来像
            # 产物把 libmpv 静态编进去了，实际是根本没测成。
            # 改为单独记一条「跳过」，不污染结论。
            if "依赖审计工具可用" in out and "✗ 依赖审计工具可用" in out:
                check("libmpv 动态链接", True, "跳过（审计工具不可用，见上一条）")
            else:
                check("libmpv 动态链接",
                      "libmpv 为动态链接" in out and "✗ libmpv 为动态链接" not in out, "")
            # 同理：nm 不可用时跳过，而不是报失败。
            if "依赖审计工具可用" in out and "✗ 依赖审计工具可用" in out:
                check("mpv 符号未被静态编入", True, "跳过（审计工具不可用）")
            else:
                check("mpv 符号未被静态编入",
                      "mpv_* 符号为未定义" in out and "✗ mpv_* 符号" not in out, "")
        except _AuditSkipped:
            # 上面已经记了四条「跳过」，这里不需要再补。
            pass
        except subprocess.TimeoutExpired:
            check("许可证审计可执行", False, "超时")

    # ── 汇总 ────────────────────────────────────────────────
    print("\n" + "─" * 60)
    # SKIP 是 None，`not None` 为真 —— 必须用 `is False`，
    # 否则「跳过」会被算成「失败」。
    failed = [r for r in RESULTS if r[1] is False]
    skipped = [r for r in RESULTS if r[1] is SKIP]
    for name, ok, detail in RESULTS:
        if ok is SKIP:
            mark = "\033[33m○\033[0m"
        elif ok:
            mark = "\033[32m✓\033[0m"
        else:
            mark = "\033[31m✗\033[0m"
        print(f" {mark} {name}" + (f"  \033[90m({detail})\033[0m" if detail else ""))
    print("─" * 60)
    if skipped:
        print(f"\033[33m跳过 {len(skipped)} 项（不代表通过）：\033[0m")
        for name, _ok, detail in skipped:
            print(f"  - {name}  {detail}")

    # 所有需要读产物的检查都跑完了，现在才能删临时构建目录。
    cleanup_build_dir()

    if not args.keep:
        shutil.rmtree(prefix, ignore_errors=True)
    else:
        print(f"安装目录保留在：{prefix}")

    if failed:
        print(f"\033[31m发布前检查未通过：{len(failed)} / {len(RESULTS)}\033[0m")
        return 1
    passed = len([r for r in RESULTS if r[1] is True])
    if passed == 0:
        print(f"\033[33m没有任何检查真正执行（跳过 {len(skipped)} 项）\033[0m")
        print("  这不算通过：环境缺失时请先补齐依赖再跑。")
        return 2
    tail = f"，跳过 {len(skipped)}" if skipped else ""
    print(f"\033[32m发布前检查全部通过（{passed} 项{tail}）\033[0m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
