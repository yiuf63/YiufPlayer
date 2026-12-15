#pragma once

// 像素格式名称 → 每分量位深（纯函数，便于单测）。
//
// ## 为什么需要它
//
// `updateFormatBadges()` 用它决定显示不显示 `10-BIT` 徽标。
// 第 204 轮修「硬解下 10-BIT 徽标永远不出现」时，修法是
// **把两个属性字符串拼起来找 "10"/"12" 子串**：
//
//     pf = pixelformat + hw-pixelformat;
//     if (pf.find("10") != npos || pf.find("12") != npos) 显示 10-BIT
//
// 这把 8-bit 也判成了 10-bit：硬解时 `hw-pixelformat` 是 **`nv12`**，
// 里面的 "12" 被当成了位深 —— 而 nv12 是 8-bit 格式。
// 实测（第 221 轮）：8-bit H.264 硬解显示 `720P|10-BIT|AVC|24 FPS|HW ACCEL`，
// 软解却正确显示 `720P|AVC|24 FPS|SW`。等于把「绝大多数片源」都标错了。
//
// 根因是**子串匹配当解析用**：`nv12`、`p012`、`rgb24`、`gbrp10` …
// 名称里的数字含义各不相同（尺寸/位深/规划编号），只能按格式命名规则解析。
//
// ## 命名规则（FFmpeg pixfmt）
//
// - 后缀 `le` / `be` 是字节序，先去掉
// - `p010` / `p210` / `p410` → 末两位是位深（10）；`p012`→12，`p016`→16
// - `nv12` / `nv21` / `nv16` / `nv24` / `nv42` → **8-bit**（半平面 4:2:0/4:2:2）
// - `nv20` → 10-bit
// - `y210` / `y212` / `y216` → 末两位是位深
// - `yuv420p10` / `gbrp12` / `gray16` … → 末尾数字是位深
// - `rgb48` / `bgr48` / `rgba64` / `bgra64` / `ayuv64` → 16-bit
// - `xv30`→10, `xv36`→12, `xv48`→16, `v30x`→10, `x2rgb10`/`x2bgr10`→10
// - 硬件解码器名（`videotoolbox` / `vaapi` / `cuda` …）不是像素格式 → 0（未知）

#include <string>

namespace muvik {

// 返回每分量位深（8 / 9 / 10 / 12 / 14 / 16）。
// 无法识别（空串、硬件解码器名等）返回 0。
int pixelFormatDepth(const std::string& name);

} // namespace muvik
