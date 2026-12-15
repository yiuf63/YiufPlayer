#!/usr/bin/env python3
"""验证 dist/ 下的发布包是否真的可交付。

## 为什么需要这个

已有的三道检查都没覆盖「最终的 tar 包」：

| 检查 | 验的是什么 |
| :--- | :--- |
| `release_check.py` | CMake install 出来的目录树 |
| `check_docs.py` | 源码与文档的一致性 |
| `verify_ui.py` | 开发构建的运行时行为 |

而用户拿到的是 `dist/*.tar.gz`。这两个包是**另一条路径**产出的 ——
第 51/52 轮连续踩到这条路径的问题：

- 包里一个许可证文件都没有（GPL-3.0 §6 违规）
- aarch64 包被错误架构的二进制覆盖，14MB、0 个依赖库

两次都是「脚本打印完成，产物其实是废的」。所以必须直接验产物。

## 判据

不检查「脚本有没有做某件事」，而是**打开包看里面有什么**：

1. 架构正确（主程序 vs 包名标的目标平台）
2. 依赖库齐全（关键 soname 在 lib/ 里）
3. 许可证齐全（GPL 全文 + 第三方 + 源码链接）
4. 资源完整（字体、i18n、图标）
5. 不含示例资源 / 构建中间产物
"""

import subprocess
import re as _re
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
DIST = ROOT / "dist"

# 每个包：目标架构、关键依赖、期望的资源子目录
PKGS = {
    "yiufplayer-steamos-x86_64": {
        "arch": "x86-64",
        "libs": ["libmpv.so.2", "libavcodec.so"],
        "label": "SteamOS / Steam Deck",
    },
    "yiufplayer-tg5040-aarch64": {
        "arch": "ARM aarch64",
        "libs": ["libmpv.so.1", "libavcodec.so"],
        "label": "TrimUI Smart Pro",
    },
}

RESULTS = []


def record(name, ok, detail=""):
    RESULTS.append((name, ok, detail))
    mark = "\033[32m✓\033[0m" if ok else "\033[31m✗\033[0m"
    print(f" {mark} {name}" + (f"  \033[90m({detail})\033[0m" if detail else ""))


def section(t):
    print(f"\n\033[36m══ {t} ══\033[0m")


def file_arch(path):
    r = subprocess.run(["file", "-b", str(path)], capture_output=True, text=True)
    return r.stdout.strip()


def _newest_source_mtime():
    """源码里最新的修改时间（用于判断产物是否过期）。"""
    newest = 0.0
    for sub in ("src", "include", "resources", "external/borealis/library"):
        d = ROOT / sub
        if not d.exists():
            continue
        for ext in ("*.cpp", "*.hpp", "*.mm", "*.json", "*.ttf"):
            for f in d.rglob(ext):
                newest = max(newest, f.stat().st_mtime)
    cm = ROOT / "CMakeLists.txt"
    if cm.exists():
        newest = max(newest, cm.stat().st_mtime)
    return newest


def main():
    if not DIST.exists():
        print("dist/ 不存在，先打包")
        return 2

    for stem, spec in PKGS.items():
        # 包名带日期后缀（yiufplayer-steamos-x86_64-20261213.tar.gz），
        # 所以按前缀 glob，取最新的那个。
        cands = sorted(DIST.glob(f"{stem}*.tar.gz"))
        section(spec["label"])

        if not cands:
            record(f"{stem} 存在", False, "未打包")
            continue
        tgz = cands[-1]
        stem = tgz.name[:-7]   # 去掉 .tar.gz，用于后续的消息前缀

        # **包必须比源码新，否则检查的是过期产物。**
        #
        # 实测踩到：dist/ 里的包是 2026-12-13 23:59 打的，
        # 之后又有 40 个提交（含 DLC 路径修正、插件日志、退出清理），
        # 而 package_check 照样报「全部合格（26 项）」——
        # 它验证的是没有这些修复的旧二进制。
        #
        # 送审时拿这个包上传，用户装到的就是 DLC 找不到的版本。
        stale_days = (_newest_source_mtime() - tgz.stat().st_mtime) / 86400.0
        # **容差只能覆盖「打包本身要花的时间」，不能用来放过源码改动。**
        #
        # 原来写 2 小时。实测（第 129 轮）：包在 12:36 打好，源码 12:52
        # 又改了（版本号修复），检查报「✓ 旧 0.3 小时」—— 包内是**不含该修复**
        # 的旧代码，却被判为合格。要等 2 小时后才会变红，那时人早就提交了。
        #
        # **不给容差：包比源码旧就是过期。**
        #
        # 中间试过 20 分钟容差，但 12:36 打的包对上 12:55 的源码只差
        # 18 分钟 —— 明明源码更新了，检查还是绿的。容差在这里没有正当性：
        # 「打包时源码是哪个版本」是确定的，容差只会放过真实的过期。
        #
        # 唯一允许的例外是 1 秒级的时间戳抖动（文件系统精度）。
        if stale_days > 1.0 / 86400.0:   # 1 秒
            hours = stale_days * 24
            # 低于 1 小时用分钟显示 —— `.0f` 会把 0.3 小时抹成「0 小时」，
            # 看起来像「刚打完包」，实际已经过期 18 分钟。
            if hours < 1:
                span = f"{hours * 60:.0f} 分钟"
            elif hours < 48:
                span = f"{hours:.1f} 小时"
            else:
                span = f"{stale_days:.1f} 天"
            record(f"{stem} 不旧于源码", False,
                   f"包比源码旧 {span} —— 检查的是过期产物，请重新打包")
            continue
        record(f"{stem} 不旧于源码", True, f"旧 {stale_days * 24 * 60:.0f} 分钟")

        # **run.sh 必须把包内 lib/ 放到 LD_LIBRARY_PATH 最前。**
        #
        # SteamOS 是不可变系统，每次系统更新都重置 /usr。包内自带
        # libmpv + FFmpeg 整套依赖，靠 run.sh 导出 LD_LIBRARY_PATH 生效。
        #
        # 原有检查只验「lib/ 里有没有 libmpv.so.2」——**「文件存在」不等于
        # 「运行时真的用到它」**。如果 run.sh 忘了导出、或把包内路径放在
        # 系统路径之后，用户系统上恰好装过的旧 mpv 会抢先命中，
        # 症状是符号版本不匹配、启动即崩。
        #
        # 这里解包后静态核对 run.sh 的两件事：
        #   ① 导出了 LD_LIBRARY_PATH，且 "$PWD/lib" 在 ${LD_LIBRARY_PATH}
        #      之前（即包内优先）
        #   ② 脚本里确实 exec 了二进制
        import tarfile as _tf3
        import tempfile as _temp3
        try:
            with _temp3.TemporaryDirectory() as td3:
                with _tf3.open(tgz) as _t3:
                    _t3.extractall(td3)
                roots3 = [d for d in Path(td3).iterdir() if d.is_dir()]
                if roots3:
                    runsh = roots3[0] / "run.sh"
                    if runsh.exists():
                        rs = runsh.read_text(encoding="utf-8",
                                             errors="ignore")
                        # 包内路径必须在系统路径之前
                        pref_ok = bool(_re.search(
                            r'LD_LIBRARY_PATH="\$PWD/lib\$\{LD_LIBRARY_PATH',
                            rs))
                        record(f"{stem} run.sh 让包内库优先", pref_ok,
                               "" if pref_ok
                               else "run.sh 没有把 $PWD/lib 放在 "
                                    "LD_LIBRARY_PATH 最前")
                        exec_ok = "exec ./yiufplayer" in rs
                        record(f"{stem} run.sh 会启动二进制", exec_ok,
                               "" if exec_ok else "run.sh 里没有 exec 调用")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} run.sh 让包内库优先", False, f"检查失败：{exc}")

        # **包内 README 的验证状态不能与审核文档矛盾。**
        #
        # 实测（第 125 轮）：README 里写「**未在 Steam Deck 实机验证过**」，
        # 而审核文档第 354 行有 2026-12-13 的完整实机验证记录
        #（Steam 侧日志 + AppID 佐证）。同一件事在两个文件里说法相反 ——
        # 用户看到 README 会以为这包根本没法用。
        #
        # 判据：审核文档说有验证记录时，README 不能声称「未验证」。
        import tarfile as _tf7
        import tempfile as _temp7
        try:
            steamdoc = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
            doc_has_record = False
            if steamdoc.exists():
                dtxt = steamdoc.read_text(encoding="utf-8", errors="ignore")
                doc_has_record = "Deck 实机验证记录" in dtxt
            with _temp7.TemporaryDirectory() as td7:
                with _tf7.open(tgz) as _t7:
                    _t7.extractall(td7)
                roots7 = [d for d in Path(td7).iterdir() if d.is_dir()]
                if roots7 and doc_has_record:
                    rd7 = roots7[0] / "README.txt"
                    if rd7.exists():
                        r7 = rd7.read_text(encoding="utf-8", errors="ignore")
                        contradictory = "未在 Steam Deck 实机验证" in r7
                        record(f"{stem} README 未与实机记录矛盾",
                               not contradictory,
                               "" if not contradictory
                               else "README 说「未验证」，但审核文档有"
                                    " 2026-12-13 的实机验证记录")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} README 未与实机记录矛盾", False,
                   f"检查失败：{exc}")

        # **SteamOS 包必须含 steam/ 目录（库封面 + 手柄模板）。**
        #
        # 实测（第 133 轮）：`steam/grid/` 里是按 AppID 命名的库封面图
        #（用户放进 Steam 的 userdata/<id>/config/grid/ 才能在库里看到封面），
        # `steam/gamepad_template.vdf` 是手柄配置模板。
        #
        # 但**两条打包路径都没带上它们**：旧的 release.yml 有 `cp -r steam`
        # 却用了「裸二进制」布局；package-steamos.sh 布局对但漏了这一步。
        # 结果用户装好后在 Steam 库里只看到灰底占位图。
        import tarfile as _tf8
        import tempfile as _temp8
        try:
            with _temp8.TemporaryDirectory() as td8:
                with _tf8.open(tgz) as _t8:
                    _t8.extractall(td8)
                roots8 = [d for d in Path(td8).iterdir() if d.is_dir()]
                if roots8 and "steamos" in stem:
                    pkg8 = roots8[0]
                    grid = pkg8 / "steam" / "grid"
                    has_grid = grid.is_dir() and any(grid.iterdir())
                    record(f"{stem} 含 Steam 库素材", has_grid,
                           "" if has_grid
                           else "缺 steam/grid/（库里会显示灰底占位图）")
                    tmpl = pkg8 / "steam" / "gamepad_template.vdf"
                    record(f"{stem} 含手柄配置模板", tmpl.exists(),
                           "" if tmpl.exists()
                           else "缺 steam/gamepad_template.vdf")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} 含 Steam 库素材", False, f"检查失败：{exc}")

        # **README 里的段落不能重复。**
        #
        # 实测缺陷（第 124 轮）：TrimUI 打包脚本用 `cat >> $STAGE/README.txt`
        # 追加许可证段落，但组装目录 `mkdir -p` 不清空。本机连续打包时
        # README 一遍遍追加 —— 实测连打 12 次后该段落重复 12 遍。
        #
        # 它只在「同一台机器反复打包」时出现，CI 干净环境永远复现不了。
        # 判据：同一个二级标题在 README 里只能出现一次。
        import tarfile as _tf6
        import tempfile as _temp6
        try:
            with _temp6.TemporaryDirectory() as td6:
                with _tf6.open(tgz) as _t6:
                    _t6.extractall(td6)
                roots6 = [d for d in Path(td6).iterdir() if d.is_dir()]
                if roots6:
                    rd = roots6[0] / "README.txt"
                    if rd.exists():
                        rtxt = rd.read_text(encoding="utf-8",
                                            errors="ignore")
                        heads = _re.findall(r"^## (.+)$", rtxt, _re.M)
                        dup = [h for h in set(heads)
                               if heads.count(h) > 1]
                        record(f"{stem} README 段落没有重复", not dup,
                               f"重复：{dup[:2]}" if dup else
                               f"{len(heads)} 个段落均唯一")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} README 段落没有重复", False, f"检查失败：{exc}")

        # **config.json 里引用的文件必须真的在包里。**
        #
        # 打包脚本复制图标时写的是 `cp ... || true` —— 源文件缺失时
        # **静默跳过**，而 config.json 仍然引用 `icon.png`。
        # 用户装到掌机上会看到空白图标，且没有任何报错。
        #
        # 判据：解析 config.json 的 `icon` / `launch` 字段，逐个检查文件存在。
        import json as _json
        import tarfile as _tf5
        import tempfile as _temp5
        try:
            with _temp5.TemporaryDirectory() as td5:
                with _tf5.open(tgz) as _t5:
                    _t5.extractall(td5)
                roots5 = [d for d in Path(td5).iterdir() if d.is_dir()]
                if roots5:
                    pkg5 = roots5[0]
                    cfg5 = pkg5 / "config.json"
                    if cfg5.exists():
                        try:
                            meta = _json.loads(
                                cfg5.read_text(encoding="utf-8"))
                        except Exception:         # noqa: BLE001
                            meta = {}
                        refs = [v for k, v in meta.items()
                                if k in ("icon", "launch") and isinstance(v, str)]
                        missing5 = [r for r in refs
                                    if not (pkg5 / r).exists()]
                        record(f"{stem} config.json 引用的文件都存在",
                               not missing5,
                               f"缺失 {missing5}" if missing5
                               else f"{len(refs)} 个引用全部存在")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} config.json 引用的文件都存在", False,
                   f"检查失败：{exc}")

        # **TrimUI 的 launch.sh 必须用绝对路径。**
        #
        # 原来写 `BIN_PATH=$(dirname "$0")` —— 用 `./launch.sh` 调用时
        # 得到 "."，LD_LIBRARY_PATH / XDG_CONFIG_HOME / MUVIK_RESOURCES
        # 全变成相对路径。当前靠后续的 `cd "$BIN_PATH"` 恰好兜住，
        # 但那是巧合：中间插一行命令就会指向错误位置。
        # SD 卡上尤其危险 —— 配置可能写到别的目录。
        #
        # 判据：脚本里必须 `cd "$(dirname "$0")"` 后用 `$PWD` 取路径。
        import tarfile as _tf4
        import tempfile as _temp4
        try:
            with _temp4.TemporaryDirectory() as td4:
                with _tf4.open(tgz) as _t4:
                    _t4.extractall(td4)
                roots4 = [d for d in Path(td4).iterdir() if d.is_dir()]
                if roots4:
                    launch = roots4[0] / "launch.sh"
                    if launch.exists():
                        ls_txt = launch.read_text(encoding="utf-8",
                                                  errors="ignore")
                        abs_ok = ('BIN_PATH="$PWD"' in ls_txt
                                  and 'cd "$(dirname "$0")"' in ls_txt)
                        record(f"{stem} launch.sh 用绝对路径", abs_ok,
                               "" if abs_ok
                               else "launch.sh 仍在用 dirname 的原始输出"
                                    "（相对路径时 . 会传下去）")
                        # BIN_PATH 现在等于 $PWD，两种写法等价；
                        # 关键是「包内 lib 必须在系统路径之前」。
                        rec_ok = bool(_re.search(
                            r'LD_LIBRARY_PATH="\$(BIN_PATH|PWD)/lib:', ls_txt))
                        record(f"{stem} launch.sh 让包内库优先", rec_ok,
                               "" if rec_ok
                               else "LD_LIBRARY_PATH 没有把包内 lib 放最前")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} launch.sh 用绝对路径", False, f"检查失败：{exc}")

        # **包内的 add_to_steam.py 必须能找到同目录的可执行文件。**
        #
        # 实测缺陷（第 120 轮）：脚本的候选目录列表里漏了「脚本自身所在
        # 目录」，只查上一级。而发布包的布局是脚本与 yiufplayer 同在根目录，
        # 于是用户直接跑 ./add_to_steam.py 会报
        # 「可执行文件不在预期位置」，明明就在旁边。
        #
        # 判据：解包后在包目录里直接运行该脚本，输出的安装目录必须是包目录本身。
        import subprocess as _sp
        import tarfile as _tf2
        import tempfile as _temp
        try:
            with _temp.TemporaryDirectory() as td:
                with _tf2.open(tgz) as _t2:
                    _t2.extractall(td)
                roots = [d for d in Path(td).iterdir() if d.is_dir()]
                if roots:
                    pkg = roots[0]
                    script = pkg / "add_to_steam.py"
                    if script.exists():
                        r = _sp.run([sys.executable, str(script), "--help"],
                                    cwd=str(pkg), timeout=60,
                                    stdout=_sp.PIPE, stderr=_sp.STDOUT,
                                    text=True, stdin=_sp.DEVNULL)
                        out = r.stdout or ""
                        # 输出里的「安装目录」必须是包目录
                        m_dir = _re.search(r"安装目录: (.+)", out)
                        same = bool(m_dir) and \
                            Path(m_dir.group(1).strip()).resolve() == \
                            pkg.resolve()
                        record(f"{stem} add_to_steam 能找到自身目录", same,
                               "" if same
                               else f"推断成 {m_dir.group(1).strip() if m_dir else '?'}")
                        exe_ok = "(存在)" in out
                        record(f"{stem} add_to_steam 启动目标存在", exe_ok,
                               "" if exe_ok else "启动目标被标为不存在")
        except Exception as exc:              # noqa: BLE001
            record(f"{stem} add_to_steam 能找到自身目录", False,
                   f"检查失败：{exc}")

        # 解包后的大小必须与系统需求文档里写的一致。
        # 文档说「压缩包 102 MB + 解包后 237 MB」，用户据此判断存储需求；
        # 数字对不上会让「最低配置」看起来不可信（审核也会看）。
        if "steamos" in stem:
            import tarfile as _tf
            try:
                with _tf.open(tgz) as _t:
                    unpacked = sum(m.size for m in _t.getmembers())
                mb = unpacked / (1024 * 1024)
                spec_doc = ROOT / "docs" / "store-assets" / \
                           "system-requirements.md"
                claimed = None
                if spec_doc.exists():
                    mt = _re.search(r"解包后 (\d+) MB",
                                    spec_doc.read_text(encoding="utf-8",
                                                       errors="ignore"))
                    if mt:
                        claimed = int(mt.group(1))
                if claimed is not None:
                    ok_size = abs(mb - claimed) <= max(15, claimed * 0.1)
                    record(f"{stem} 解包大小与文档一致", ok_size,
                           f"实际 {mb:.0f} MB / 文档 {claimed} MB")
                else:
                    record(f"{stem} 解包大小与文档一致", True,
                           f"实际 {mb:.0f} MB（文档未声明）")
            except Exception as exc:      # noqa: BLE001
                record(f"{stem} 解包大小与文档一致", False,
                       f"读取失败：{exc}")
        size_mb = tgz.stat().st_size / 1048576
        record(f"{stem} 存在", True, f"{size_mb:.0f} MB")

        try:
            tf = tarfile.open(tgz)
            names = tf.getnames()
        except Exception as e:
            record(f"{stem} 可解压", False, str(e)[:60])
            continue

        # 包的根目录名（YiufPlayer/ 或 yiufplayer-.../）
        prefixes = {n.split("/")[0] for n in names if "/" in n}
        root = sorted(prefixes)[0] if prefixes else ""

        # 1. 架构
        bins = [n for n in names
                if n.endswith("/yiufplayer") and "/lib/" not in n]
        if not bins:
            record(f"{stem} 含主程序", False, "找不到 yiufplayer")
        else:
            tmp = DIST / f".archcheck-{stem}"
            try:
                m = tf.extractfile(bins[0])
                tmp.write_bytes(m.read()) if m else None
                a = file_arch(tmp)
                record(f"{stem} 架构正确", spec["arch"] in a,
                       a[:60] if spec["arch"] not in a else spec["arch"])
            finally:
                tmp.unlink(missing_ok=True)

        # 2. 依赖库
        lib_entries = [n for n in names if f"{root}/lib/" in n]
        record(f"{stem} 自带依赖库", len(lib_entries) > 100,
               f"{len(lib_entries)} 个")
        libnames = " ".join(n.split("/")[-1] for n in lib_entries)
        for want in spec["libs"]:
            record(f"{stem} 含 {want}", want in libnames, "")

        # 3. 许可证（GPL-3.0 §6）
        record(f"{stem} 含 LICENSE", f"{root}/LICENSE" in names, "")
        record(f"{stem} 含 THIRD-PARTY-NOTICES",
               f"{root}/THIRD-PARTY-NOTICES.md" in names, "")
        lic = [n for n in names if f"{root}/licenses/" in n and n.endswith(".txt")]
        record(f"{stem} 含第三方许可证", len(lic) >= 3, f"{len(lic)} 个")
        readme = f"{root}/README.txt"
        if readme in names:
            m = tf.extractfile(readme)
            txt = m.read().decode("utf-8", "ignore") if m else ""
            record(f"{stem} README 含源码链接",
                   "github.com/yiuf63/YiufPlayer" in txt, "")

            # **README 里的库体积数字必须与实测一致。**
            #
            # 实测（第 168 轮）：包内 README 写「约 225MB」，而 `lib/`
            # 实际是 212.8 MB（`du -sm` 214），`STEAM-RELEASE-REQUIREMENTS.md`
            # 又写 213MB —— 同一个数量在三处是 225 / 213 / 212.8。
            # 用户拿到包会拿 README 里的数字去对 `du -sh lib/`。
            m_lib = _re.search(r"约\s*(\d+)\s*MB", txt)
            actual = sum(
                int(tf.getmember(n).size) for n in names
                if n.startswith(f"{root}/lib/")
                and tf.getmember(n).isfile()) / (1024 * 1024)
            if m_lib:
                claimed = int(m_lib.group(1))
                ok_sz = abs(claimed - actual) <= 8
                record(f"{stem} README 的库体积与实测一致", ok_sz,
                       f"README 写 {claimed} MB / 实测 {actual:.1f} MB")
            else:
                # **不写体积也要记一条**，不能静默跳过。
                #
                # 第 163 轮踩过「跳过即消失」：README 不再写数字后，
                # 核对检查的 `if not m2: continue` 让总项数少了 1，
                # 谁都没察觉。这里显式记录「未声明」。
                record(f"{stem} README 的库体积与实测一致", True,
                       f"README 未写体积（实测 {actual:.1f} MB），无数字可核对")

        # 4. 资源
        for sub, min_n in (("font", 3), ("i18n", 2), ("icon", 2)):
            got = [n for n in names if f"{root}/resources/{sub}/" in n]
            record(f"{stem} 资源 {sub}/", len(got) >= min_n, f"{len(got)} 个")

        # 4.5 **depot 构成数字（文档 vs 实测）**
        #
        # 实测（第 233 轮）：`STEAM-RELEASE-REQUIREMENTS.md` 写
        # `resources/ 60 个文件 0.6 MB`，而 tar 里实际是 **59 个文件
        # 16.5 MB**（0.6 MB 漏算了字体，差 27 倍）。
        # 这类「实测值」随每次打包过期，且没人核对。
        if "steamos" in stem:
            _docs = ROOT / "docs" / "STEAM-RELEASE-REQUIREMENTS.md"
            if _docs.exists():
                _dt = _docs.read_text(encoding="utf-8", errors="ignore")
                _m = _re.search(
                    r"resources/\s+(\d+) 个文件\s+([\d.]+) MB", _dt)
                if _m:
                    _claimed_n = int(_m.group(1))
                    _claimed_mb = float(_m.group(2))
                    _res_files = [
                        n for n in names
                        if f"{root}/resources/" in n
                        and tf.getmember(n).isfile()]
                    _actual_n = len(_res_files)
                    _actual_mb = sum(
                        tf.getmember(n).size for n in _res_files) / (
                        1024 * 1024)
                    record(f"{stem} depot resources 文件数与文档一致",
                           _claimed_n == _actual_n,
                           f"文档 {_claimed_n} / 实测 {_actual_n}")
                    record(f"{stem} depot resources 体积与文档一致",
                           abs(_claimed_mb - _actual_mb) <= max(2.0, _actual_mb * 0.1),
                           f"文档 {_claimed_mb} MB / 实测 {_actual_mb:.1f} MB")
                else:
                    record(f"{stem} depot resources 文件数与文档一致", False,
                           "文档里找不到 resources/ N 个文件 X MB 的构成表")

        # 5. 不该有的
        bad = [n for n in names
               if any(seg in n for seg in
                      ("/resources/romfs", "pokemon/", "demo.json",
                       "scroll.json", "demo_icon", "borealis_"))]
        record(f"{stem} 无示例/中间产物", not bad,
               f"{len(bad)} 个: {bad[0].split('/')[-1]}" if bad else "")

        # **开发辅助的 dotfile 也不该进产物。**
        #
        # 实测（第 167 轮）：`resources/.gitignore`（39 字节，内容是
        # 两个用户自定义字体名的忽略规则）被打进了发布包 ——
        # 因为打包脚本 `cp -R resources` 整目录照搬。
        # 用户看到包里有 .gitignore 会困惑；这也不是运行时需要的东西。
        # （`resources/font/LICENSE*.txt` 是许可要求，必须保留，不算 dotfile。）
        dots = [n for n in names
                if "/." in n and not n.endswith("/.DS_Store")]
        dots = [n for n in dots if not any(x in n for x in
                                           (".DS_Store", "/._"))]
        record(f"{stem} 无开发用 dotfile", not dots,
               f"发现 {len(dots)} 个: {dots[0].split('/')[-1]}" if dots else "")

        tf.close()

    print("\n" + "─" * 56)
    failed = [r for r in RESULTS if not r[1]]
    if failed:
        print("\033[31m失败项：\033[0m")
        for name, _ok, detail in failed:
            print(f"  - {name}  {detail}")
        print(f"\033[31m失败 {len(failed)} / {len(RESULTS)}\033[0m")
        return 1
    print(f"\033[32m发布包全部合格（{len(RESULTS)} 项）\033[0m")
    return 0


if __name__ == "__main__":
    sys.exit(main())
