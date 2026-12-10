# Steam 商店素材

按 [商店图像资产规范](https://partner.steamgames.com/doc/store/assets/standard) 准备。

## 截图（已完成）

Valve 要求：
> 截图应只显示游戏画面……必须提供至少 5 张。
> 高分辨率宽屏。菜单屏幕只有在构成产品独具特色的组成部分时才应纳入。

对播放器而言 UI 即产品本体，所以界面截图合规。**已包含实际播放画面**（第 6 张）。

| 文件 | 页面 | 尺寸 |
| :--- | :--- | :--- |
| `screenshots/01-media-library.png` | 媒体库首页（续播 + 全部媒体） | 1920×1080 |
| `screenshots/02-files.png` | 文件浏览 | 1920×1080 |
| `screenshots/03-history.png` | 播放历史 | 1920×1080 |
| `screenshots/04-settings.png` | 设置 | 1920×1080 |
| `screenshots/05-view-sheet.png` | 视图与排序浮层 | 1920×1080 |
| `screenshots/06-video-playback.png` | **播放页（含 OSD）** | 1920×1080 |

### 重新生成的命令

```bash
# 首页 / 文件 / 历史 / 设置
for t in 0 1 2 3; do
  XDG_CONFIG_HOME=/tmp/demo/cfg MUVIK_START_TAB=$t MUVIK_WINDOW=1920x1080 \
    MUVIK_FRAMEGRAB=/tmp/tab$t.ppm MUVIK_FRAMEGRAB_AT_MS=12000 ./build/yiufplayer
done

# 播放页（必须带 OSD —— 加 MUVIK_OSD_OFF=1 会得到纯画面，不适合商店）
XDG_CONFIG_HOME=/tmp/demo/cfg MUVIK_WINDOW=1920x1080 \
  MUVIK_FRAMEGRAB=/tmp/player.ppm MUVIK_FRAMEGRAB_AT_MS=4000 \
  ./build/yiufplayer /path/to/video.mkv
```

### 截图的前置条件

- 演示数据放在 `/tmp/demo/cfg/yiufplayer/libraries.dat` 与 `history.dat`
- **素材必须有画面结构**：早期的 `testsrc2` 彩条和纯 `life` 噪点会被误认为
  渲染故障。现在用 `mandelbrot` 生成，有清晰结构且颜色丰富
- 抓帧前先删 `thumbnails/` 缓存，否则会用旧素材的帧

## 待做：宣传图

| 资产 | 规格 | 状态 |
| :--- | :--- | :--- |
| Header capsule | 460×215 | ❌ |
| Small capsule | 231×87 | ❌ |
| Main capsule | 616×353 | ❌ |
| Vertical capsule | 374×448 | ❌ |
| Page background | 1438×810 | ❌ |
| Library capsule | 600×900 | ❌ |
| Library hero | 3840×1240 | ❌ |
| Library logo | 1280×720 | ❌ |

Valve 要求：
> 宣传图需包含清楚易读的产品名称或标志。

**素材来源**：`resources/icon/logo.svg`（掌机剪影 + ice 播放三角）作为主视觉，
可用 nano banana 3 生成背景底图再叠加 logo 与产品名。

## 审核相关的注意事项

1. **至少标记 4 张为「适合所有年龄段」** —— 我们的截图不含暴力/色情内容，全部可标记
2. **不要在这些截图里加营销文案或奖项** —— Valve 明确禁止，文案放商店页描述区
3. 若要本地化截图，文件名加语言后缀（如 `01-media-library_zh.jpg`），上传时拖到对应缩略图上
