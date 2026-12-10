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

## 宣传图（已完成，8 种规格）

生成脚本：`scripts/gen_store_assets.py`

```bash
python3 scripts/gen_store_assets.py    # 输出到 docs/store-assets/capsules/
```

| 文件 | 规格 | 用途 |
| :--- | :--- | :--- |
| `capsules/main-capsule.png` | 616×353 | 商店主图 |
| `capsules/header-capsule.png` | 460×215 | 商店页头图 |
| `capsules/small-capsule.png` | 231×87 | 搜索结果 / 列表 |
| `capsules/vertical-capsule.png` | 374×448 | 竖版胶囊 |
| `capsules/page-background.png` | 1438×810 | 商店页背景 |
| `capsules/library-capsule.png` | 600×900 | 库视图竖图 |
| `capsules/library-hero.png` | 3840×1240 | 库视图横幅 |
| `capsules/library-logo.png` | 1280×720 | 库视图标志 |

Valve 要求：「宣传图需包含清楚易读的产品名称或标志」。全部包含。

### 为什么用脚本生成而不是图像模型

Valve 对每种胶囊图有**固定像素要求**，且要求产品名清楚易读。
用生成模型做会得到尺寸不准、logo 变形、文字拼错的图 —— 那是审核
退回的常见原因。

logo 的几何定义在 `resources/icon/logo.svg` 里只有 6 个图元，用 PIL
按比例重绘既准确又可复现（改一次脚本全部规格同步更新）。

### 两个实现细节

1. **「屏幕」是真正的负空间**：`logo.svg` 的原意是「用背景色挖空，
   负空间即屏幕」。第一版填了固定的深色，在渐变背景上看起来就是
   一块黑屏，像图片加载失败。现改为用遮罩抠掉屏幕区域，背景自然透出。
2. **多行文字要自己拆**：PIL 的 `draw.text` 不处理 `\n`。
   竖版胶囊的 "Yiuf\nPlayer" 第一版直接画成一行，超出画布。

### 可改进的地方

这些是程序化生成的基础版本，构图朴素（渐变底 + 居中 logo + 文字）。
商业化上架前建议请设计师在此基础上润色，比如：
- 加入实际界面截图作为背景元素
- 更丰富的背景层次（当前是单色渐变）
- 各语言版本的本地化宣传图

## 审核相关的注意事项

1. **至少标记 4 张为「适合所有年龄段」** —— 我们的截图不含暴力/色情内容，全部可标记
2. **不要在这些截图里加营销文案或奖项** —— Valve 明确禁止，文案放商店页描述区
3. 若要本地化截图，文件名加语言后缀（如 `01-media-library_zh.jpg`），上传时拖到对应缩略图上
