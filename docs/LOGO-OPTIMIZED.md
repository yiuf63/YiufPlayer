# Logo 优化方案：保留原理念的 V1 / V2 / V3（矢量/程序化重绘）

> **最终状态（owner，2026-12-27）：均不采用，保持最开始的原 logo。**
> owner 最终决定 V1 / V2 / V3 只作为历史参考保留，**不替换生产素材、不用于发布**。
> 现有 `docs/store-assets/capsules/`、`docs/store-assets/icons/`、`resources/icon/`
> 与上次发布素材（commit `f8cbac8`）一致、未被覆盖；Steam 内容调查草稿的
> Pre-Generated / Live-Generated AI Content 均保持 **No**。详见
> [`LOGO-REVIEW.md`](LOGO-REVIEW.md) 顶部最终决定。
>
> 过程记录：owner 曾决定保留原 logo 理念、在它基础上优化，于是产出了这些
> **矢量/程序化重绘候选**（非 AI 生成；未用 GPT 生图/评审）；随后 owner 最终
> 决定连优化稿也不采用、保持最开始的原 logo。以下方案与推荐仅作历史设计记录。
>
> 候选目录：[`store-assets/logo-optimized/`](store-assets/logo-optimized/)  
> 生成脚本：[`../scripts/gen_logo_optimized.py`](../scripts/gen_logo_optimized.py)  
> 历史评审/AI 候选（未被采用）：[`LOGO-REVIEW.md`](LOGO-REVIEW.md)

## 1. 结论与推荐

| 变体 | 独有细节（保留原理念） | 评价 |
| :--- | :--- | :--- |
| **V1 · Play-Corner Deck** | 机身右上角 45° 切角 + 屏幕开口同向切角，切角方向即播放方向 | **最接近原 logo、最克制**：没有增加外部零件，32/48px 剪影仍干净；适合想“只做精修”的保守选择 |
| **V2 · Media Card Deck** | 机身顶部左侧插入一张带切角的媒体卡，形成「掌机 + 本地媒体卡」轮廓 | **推荐**：三版里独特性最强，32px 仍能看出顶部台阶，最好地补上“本地媒体/离线库”语义；仍只有大块形状，无小按钮 |
| **V3 · Shelf Dock Deck** | 掌机下方以 16px 间隙放置同宽媒体层架/底座 | 叙事最直接（媒体层架/桌面），但 32px 下底座线较细，且可能被读成电视/显示器；更实验性 |

**推荐：V2 · Media Card Deck**（理由：保留原掌机轮廓 + 屏幕 + 冰蓝播放三角，
同时用“媒体卡”轮廓在去字、32px、184px 时建立唯一且可记的剪影，正面回应 GPT 对
“太像通用掌机/没表达本地媒体”的批评）。  
**次选：V1**（如果 owner 希望改动最小、最接近现用 logo）。  
**V3 仅作备选**（如果 owner 特别喜欢“媒体层架”隐喻，并能接受它更像桌面设备）。

总览对比图（三版全部素材类别）：

![V1/V2/V3 优化方案对比](store-assets/logo-optimized/comparison-sheet.png)

单版完整预览（含深/浅底、32/48/64/128/184px 小尺寸、各 capsule 效果）：

- V1：[`store-assets/logo-optimized/V1-play-corner/preview-sheet.png`](store-assets/logo-optimized/V1-play-corner/preview-sheet.png)
- V2：[`store-assets/logo-optimized/V2-media-card/preview-sheet.png`](store-assets/logo-optimized/V2-media-card/preview-sheet.png)
- V3：[`store-assets/logo-optimized/V3-shelf-dock/preview-sheet.png`](store-assets/logo-optimized/V3-shelf-dock/preview-sheet.png)

## 2. 对照 GPT 批评的逐项优化

| GPT 对旧 logo 的批评 | 本轮处理（三版共同 + 变体差异） |
| :--- | :--- |
| 手柄轮廓 + 播放三角太通用，无自有细节（独特性 3/10） | 保留掌机/屏幕轮廓与播放三角；每版加入一个可记忆、无小按钮的几何关系：V1 机身/屏幕同向切角；V2 媒体卡轮廓；V3 媒体层架。去掉斜线/同心圆/徽章等装饰 |
| 字标粗重、默认无衬线，像 UI 字体；“Yiuf”没有辨识度 | 建立统一字标系统：Noto Sans Regular 基础上，“Yiuf”更大、略加粗（约 1.2% 描边加厚）、紧字距；“Player”缩小到 74%、正常字重、放宽字距；`i` 的点改为**冰蓝圆角方点**；两词用同一字体/基线/锁定关系。SVG 中全部是轮廓路径，无字体依赖 |
| 浅底上白色透明 logo 不可用 | 透明 Library Logo 同时提供深底白字版 `library-logo.png` 与浅底深墨版 `library-logo-dark-ink.png`（深墨 `#0F1722` + 深冰蓝 `#1886B4`）；Mark 同样有 `mark-dark-ink.svg/png` |
| Small Capsule 120×45 读不清 | 462×174 专用**简化单行锁定**（mark 左 + `Yiuf Player` 单行，Yiuf/Player 字号接近、加大词距），压缩背景装饰；附 120×45 与 184×69 预览；实测产品名横向跨度 82–87%（高于检查线 28%） |
| Small Capsule 暖棕底与其他素材不统一 | 全部改为深海军蓝渐变 + 冰蓝柔光，移除暖棕与斜线/圆环 |
| 所有 Steam 素材都用“居中图标 + 下方文字”同一模板 | 按尺寸重新构图：Header 横排；Small 简化横排；Main 左 mark + 右侧**上下堆叠**字标；Vertical 纵向居中；Library Capsule 左对齐海报式；Hero 居中大图形无文字（见下表） |
| Library Hero 图标太小、大片空白 | 前景清晰 mark 提升到约 **840×372** 以内（旧版约 208×115px，约 3 倍宽/高），保持中心 860×380 安全区内有完整核心图形；背景用低对比巨大 mark 剪影 + 柔光填充，但仍无任何文字 |
| 184 JPG 边缘软/模糊 | 全部由同一矢量几何在 2048 高分辨率合成后用 Lanczos 降采样；184×184 由 2048→184 直接高质量缩小，JPEG quality=95、subsampling=0 |
| Library Logo 安全区 | 1280×720 透明画布上内容宽约 70–75%、高 200px，四周留安全边；四角 alpha=0；内容远大于检查要求 |
| 胶囊背景装饰没有品牌含义 | 移除所有斜线网格/同心圆/无意义徽章；仅保留深海军蓝渐变 + 冰蓝柔光（Library Hero / Page Background 使用低对比 mark 剪影作为体量） |

## 3. 字标与锁定系统（三版共用）

- **字体**：仓库自带 `resources/font/font.ttf`（Noto Sans Regular）；不引入外部字体，
  SVG 中由 fontTools 将字形转为 `<path>`，不依赖查看端安装字体。
- **字标**：
  - `Yiuf`：1.0× 主字号；约 1.2% 描边加厚（介于 Regular 与 Bold 之间的视觉重量，
    避免旧版粗重）；紧字距（约 -0.010em）；`i` 的点替换为冰蓝圆角方点（约 0.145em，
    圆角约 0.042em）；`i` 竖笔自绘圆角矩形，其余字形用 Noto Sans 轮廓。
  - `Player`：0.74× 字号、正常字重、放宽字距（约 +0.022em）；与 `Yiuf` 之间留
    约 0.18em 词距；保持同一基线/同一套字偶间距逻辑。
  - 深底版：`Yiuf Player` 白 `#F2F5F7` + 冰蓝 `#62C7F5`；浅底版：深墨
    `#0F1722` + 深冰蓝 `#1886B4`。
- **一体化锁定**：mark 与字标按视觉中心/基线对齐，mark 高度约为 `Yiuf` 视觉字高的
  1.7–1.9 倍；间距固定比例，不把 mark 缩成“小图标 + 大字”的拼贴。
- 三版共用同一字标，便于公平比较 mark；如果 owner 选定某版，可只对 mark 或字标
  再做最后一轮微调。

## 4. 各 Steam 素材的重新构图

每个变体目录（`V1-play-corner/`、`V2-media-card/`、`V3-shelf-dock/`）均包含完整素材：

| 素材 | 尺寸/格式 | 构图与处理 |
| :--- | :--- | :--- |
| `library-logo.png` | 1280×720 RGBA | 透明；mark 左 + 单行字标右，整体居中；安全区留白约 25% 宽/400px 高 |
| `library-logo-dark-ink.png` | 1280×720 RGBA | 同上，深墨/深冰蓝版本，用于浅色 UI/浅底；附 `library-logo-on-light-preview.png` 仅作预览 |
| `library-logo.svg` / `library-logo-dark-ink.svg` | SVG | 同一几何/字标的纯矢量轮廓（mask + path），可任意缩放 |
| `mark.svg` / `mark-dark-ink.svg` | 512×512 SVG | 透明 mark 矢量；附 `mark-1024.png` / `mark-dark-ink-1024.png` |
| `app-icon.svg` / `app-icon-1024.png` / `app-icon-184.jpg` | 1024 SVG/PNG + 184 JPG | 深海军蓝渐变 + 冰蓝柔光 + 居中大 mark；无斜线/圆环；184 JPG q95 无子采样；高分辨率降采样保证边缘清晰 |
| `shortcut-icon-256.png` | 256×256 RGBA | 圆角深海军蓝 tile（tile 外透明）+ mark |
| `header-capsule.png` / `library-header.png` | 920×430 RGB | 横排锁定：mark 左 + 单行字标右（不是居中上下堆叠）；深蓝渐变 + 柔光 |
| `small-capsule.png` | 462×174 RGB | 简化单行锁定；纯深蓝渐变；无背景水印/装饰 |
| `small-capsule-120x45-preview.png` / `small-capsule-184x69-preview.png` | 120×45 / 184×69 | **仅评审预览**（Steam 由 462×174 自动缩小）；验证 120×45 下 mark 与产品名仍可读 |
| `main-capsule.png` | 1232×706 RGB | 左 mark + 右侧**上下堆叠**字标；与 Header 构图不同 |
| `vertical-capsule.png` | 748×896 RGB | 上方大 mark + 下方居中堆叠字标 |
| `library-capsule.png` | 600×900 RGB | **左对齐海报式**：mark 左上、字标左下堆叠；与 Vertical 居中构图区分 |
| `library-hero.png` | 3840×1240 RGB | **无文字**；前景 mark 约 840×372 以内（中心 860×380 安全区有核心图形）；背景为低对比巨型 mark 剪影 + 柔光；中心安全区亮像素远高于检查线 |
| `page-background.png` | 1438×810 RGB | 可选低对比背景：深蓝渐变 + 淡 mark 剪影（无文字） |
| `preview-sheet.png` | 1800×2070 | 单版完整评审图（深/浅底 + 32/48/64/128/184px + 各 capsule） |

> 说明：`small-capsule-*-preview.png` 和 `library-logo-on-light-preview.png` 是**评审预览**，
> 不要当作 Steam 上传文件；真正上传使用 `small-capsule.png`、`library-logo-dark-ink.png`。
> `app-icon.svg` 的背景是渐变/柔光的矢量近似，精确背景光晕以 PNG/JPG 为准。

## 5. 文件与生成方式

```bash
# 生成全部 V1/V2/V3 资产与预览（需要 Pillow、numpy、fontTools）
python3 -m pip install fonttools
python3 scripts/gen_logo_optimized.py
```

- 脚本只写 `docs/store-assets/logo-optimized/`；**不会触碰生产素材**。
- Mark 与字标均由确定性几何/字体轮廓生成；PNG 在 2048 高分辨率合成后降采样，
  `i` 的点与竖笔自绘，不依赖任何 AI 模型。
- SVG 验证：`rsvg-convert` 将 `library-logo.svg` 渲染后与 PNG 像素内容一致
  （亮部 bbox 相同，平均绝对差约 0.6/255），`app-icon.svg`/`mark*.svg` 也可独立渲染；
  SVG 内无 `<text>`/外部字体/外链资源。

## 6. AI 生成披露结论（已同步更新）

- **本轮 V1/V2/V3 最终图形全部是矢量/程序化重绘，非 AI 生成**；本轮没有调用 GPT
  生图或 GPT 评审（此前的 GPT 评审仅是开发文档/分析，不是发布物内容）。
- 历史 `docs/store-assets/logo-proposals/` 的 A–D 是 GPT 图像模型生成的探索候选，
  **owner 已决定不采用**；它们只作为历史材料留在仓库，未进入应用/正式商店素材。
- 当前生产素材与 V1/V2/V3 候选都不含生成式 AI 成品，因此
  [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md) 中
  **Pre-Generated AI Content 保持 No、Live-Generated AI Content 保持 No**；
  若 owner 选中 V1–V3 任一方案，也不需要因为 logo 改为 Yes。
- 仅当未来实际采用旧 A–D 的 AI mark 或其他生成式 AI 成品时，才需要把
  Pre-Generated AI Content 改为 Yes 并更新调查（见 `LOGO-REVIEW.md` 第 4 节）。

## 7. 状态（已由 owner 最终决定）

- **2026-12-27 owner 最终决定：保持最开始的原 logo，V1 / V2 / V3 均不采用。**
  生产素材（`docs/store-assets/capsules/`、`docs/store-assets/icons/`、
  `resources/icon/`）原样保留，与上次发布素材（commit `f8cbac8`）一致；
  `logo-optimized/` 只作为历史参考，不是生产素材、不用于发布。
- 本轮未替换、也不会基于这些候选更改生产素材；如未来 owner 重新考虑，
  仍需单独做生产替换、重新跑 `check_store_assets.py` 与第三方商标近似检索。
