#!/usr/bin/env python3
"""检查 Android 分支的桩实现是否齐全。

背景（真实事故）：
    webdav_client.cpp 分成两个分支 —— `#if !defined(ANDROID)` 是真实实现
    （依赖 libcurl），`#else` 是给 Android 的桩（Android 不链接 curl）。

    桩里漏了 isCredentialError，于是 Android 链接报

        ld.lld: error: undefined symbol:
          muvik::WebDAVClient::isCredentialError(const std::string&)

    桌面构建完全正常 —— 这类「某平台专属分支漏项」在开发机上永远看不到。
    是推送后跑 CI 才发现的。

判据：头文件声明的每个 static 方法，在 `#else  // ANDROID` 到对应
`#endif` 之间必须有实现。
"""
import pathlib
import re
import sys

ROOT = pathlib.Path.cwd()
HDR = ROOT / "include/utils/webdav_client.hpp"
SRC = ROOT / "src/utils/webdav_client.cpp"

if not HDR.exists() or not SRC.exists():
    print("✗ 找不到 webdav_client 源文件")
    sys.exit(1)

hdr = HDR.read_text(encoding="utf-8")
src = SRC.read_text(encoding="utf-8")

# **只需要检查被外部调用的方法。**
#
# 头文件声明的 7 个方法里，isMediaExtension / urlEncode 只在
# webdav_client.cpp 内部使用（真实实现分支里），Android 桩分支不调用它们
# 就不需要桩。第一版把 7 个全查，误报 isMediaExtension「缺失」。
#
# 真正的判据是：**其他 .cpp 里出现了 WebDAVClient::xxx 调用**，
# 那些在 Android 上必须有桩，否则链接失败。
calls = set()
for f in (ROOT / "src").rglob("*.cpp"):
    if f.name == "webdav_client.cpp":
        continue
    txt = f.read_text(encoding="utf-8", errors="ignore")
    calls |= set(re.findall(r"WebDAVClient::(\w+)", txt))

declared = calls

# 定位 Android 桩分支：从 `#else` 到它配对的 `#endif`。
#
# **不能只找 `#if !defined(ANDROID)`** —— 文件里有两个：一个是包 curl 头
# 的小块，另一个才是整个实现的大块。第一版取错了位置，于是把真实实现
# 当成了桩，检查恒过（删掉桩也照样通过）。
m = re.search(r"#else\s*//\s*ANDROID", src)
if not m:
    print("✗ 找不到 `#else  // ANDROID` 分支")
    sys.exit(1)
start = m.end()
end = src.find("#endif", start)
if end < 0:
    print("✗ 找不到配对的 #endif")
    sys.exit(1)
android_part = src[start:end]

# 匹配实现时必须**排除注释行**。
#
# 实测：注释里那句话「漏了 isCredentialError —— ld.lld: error:
# muvik::WebDAVClient::isCredentialError(...)」被正则当成了实现，
# 于是删掉真正的桩之后检查依然通过。这正是守卫最危险的失效方式。
impl_lines = []
for line in android_part.split("\n"):
    s = line.lstrip()
    if s.startswith("//") or s.startswith("*") or s.startswith("/*"):
        continue
    impl_lines.append(line)
implemented = set(re.findall(r"WebDAVClient::(\w+)\s*\(", "\n".join(impl_lines)))
missing = sorted(declared - implemented)

if missing:
    print("✗ 以下方法在 Android 桩分支里缺失（链接会失败）：")
    for x in missing:
        print(f"    WebDAVClient::{x}")
    print()
    print("在 src/utils/webdav_client.cpp 的 `#else  // ANDROID` 块内补桩。")
    sys.exit(1)

print(f"检查通过（{len(declared)} 个声明方法在 Android 桩分支均有实现）")
