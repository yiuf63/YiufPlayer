#!/usr/bin/env python3
"""兼容入口：商店预告片已改为真实 gameplay 录制。

旧版用 12 张截图 + zoompan/xfade 合成幻灯片；从 2026-12-27 起改为
`scripts/record_store_trailer.py`：启动真实 deck-player，注入手柄/键盘
操作，逐帧捕获 GL 帧缓冲并用 ffmpeg 编码。保留本文件名是为了让旧文档/
习惯命令仍能工作。
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import record_store_trailer  # noqa: E402


if __name__ == "__main__":
    sys.exit(record_store_trailer.main())
