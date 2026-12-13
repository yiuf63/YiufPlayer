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

        # 4. 资源
        for sub, min_n in (("font", 3), ("i18n", 2), ("icon", 2)):
            got = [n for n in names if f"{root}/resources/{sub}/" in n]
            record(f"{stem} 资源 {sub}/", len(got) >= min_n, f"{len(got)} 个")

        # 5. 不该有的
        bad = [n for n in names
               if any(seg in n for seg in
                      ("/resources/romfs", "pokemon/", "demo.json",
                       "scroll.json", "demo_icon", "borealis_"))]
        record(f"{stem} 无示例/中间产物", not bad,
               f"{len(bad)} 个: {bad[0].split('/')[-1]}" if bad else "")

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
