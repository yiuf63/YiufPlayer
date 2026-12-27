# Logo 评审：GPT 对现有 Yiuf Player 标识的评价与候选方案

> **最终决定（owner，2026-12-27）：保持最开始的原 logo。**
> 现有生产 logo / App Icon / Steam capsule / Shortcut Icon 原样保留，
> **不采用** GPT 生成的 A–D 候选，也**不采用** V1–V3 优化稿。
> `store-assets/logo-proposals/`（GPT A–D）与 `store-assets/logo-optimized/`
> （V1–V3）仅作为历史参考保留，**均不是生产素材、不用于发布**；旧 A–D 的
> AI 生图候选不用于发布。生产素材（`docs/store-assets/capsules/`、`icons/`、
> `resources/icon/`）与上次发布素材（commit `f8cbac8`）一致、未被覆盖；
> Steam 内容调查草稿的 Pre-Generated AI Content 与 Live-Generated AI Content
> 均保持 **No**（详见 [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md)）。
>
> 日期：2026-12-27。范围：仅做 logo 调研/评审与方案，**不改应用界面或现有生产素材**。
>
> 过程记录（已被顶部最终决定取代）：owner 先决定保留原 logo 理念、不采用 A–D，
> 于是有 [`LOGO-OPTIMIZED.md`](LOGO-OPTIMIZED.md) 与 `store-assets/logo-optimized/`
> 的 V1/V2/V3 矢量/程序化优化变体（非 AI 生成）；随后 owner 最终决定 V1–V3 也
> 不采用、保持最开始的原 logo。两份候选目录都仅作历史参考保留。
>
> 本文摘要 + 原始材料均在仓库：
> - GPT 评价原文：[`store-assets/logo-proposals/gpt-review-existing-logo.md`](store-assets/logo-proposals/gpt-review-existing-logo.md)
> - 给 GPT 的项目 brief：[`store-assets/logo-proposals/project-brief-for-gpt.md`](store-assets/logo-proposals/project-brief-for-gpt.md)
> - 候选图目录：[`store-assets/logo-proposals/`](store-assets/logo-proposals/)
> - 候选总览图：[`store-assets/logo-proposals/comparison-sheet.png`](store-assets/logo-proposals/comparison-sheet.png)

## 1. 结论

GPT 对**现有 logo 的评价是“可用但不够好”**：

- **总分：5.5 / 10**
- **结论：IMPROVE（改进/重做，不是直接保留）**
- 一句话：当前标识能让人快速读出“掌机 + 播放”，但“手柄轮廓 + 播放三角 +
  粗体无衬线字标 + 斜线/圆环背景”过于通用，缺乏只属于 Yiuf Player 的记忆点，
  并且浅色背景上的白色透明 logo 不可用、小号胶囊在 120×45 时字标/图形都偏弱。

因此按任务要求，用 GPT 生图模型基于项目 brief 生成了 **4 个方向的候选方案**
（不是只出一张），并合成了 Steam library logo 透明 PNG、1024/184 App Icon 与
920×430 Header Capsule 预览。**推荐方向 D（Yiuf Y-Play Monogram）**，方向 B
（Library Stack）作为备选。

## 2. GPT 对现有 logo 的评分（详细）

模型：`gpt-6.3-astra`（视觉输入，经 ai2api Responses API；输入包含现有
Library Logo 深/浅底合成图、App Icon、Header/Small/Vertical Capsule、Library Hero
与项目 brief；要求严格、不客套）。完整原文见
[`gpt-review-existing-logo.md`](store-assets/logo-proposals/gpt-review-existing-logo.md)。

| 维度 | 分数 | 摘要 |
| :--- | ---: | :--- |
| 可识别性 / 第一眼 | 7/10 | 能迅速读成“掌机/屏幕 + 播放”，但更像通用播放器/游戏启动器 |
| 小尺寸清晰度 | 6/10 | 184px 可用，32px 勉强；120×45 Small Capsule 图形与字标都失去细节 |
| 品牌契合（掌机优先的本地媒体播放器） | 8/10 | 掌机剪影与播放符号贴合 Steam Deck 场景，但不像“本地媒体库工具” |
| 独特性 / 原创性 | 3/10 | 手柄轮廓 + 播放三角 + 斜线/圆环装饰是非常常见的组合 |
| 字标 vs 图形 | 5/10 | 图形比字标好认；“Yiuf”本身特别但字体没有为它建立识别 |
| 对比度 / 前景背景 | 5/10 | 深色底对比够；白色透明字标在浅色底上基本消失 |
| Steam 素材兼容/可缩放 | 6/10 | 格式与名称规则基本合规；小尺寸层级、浅色方案、Hero 体量需改进 |

### 优点（GPT 认为应保留）

- 第一眼能读出“掌机 + 播放”，类别理解快。
- 图形结构简单：少量大形状，没有十字键/摇杆/小按钮等小尺寸易糊的细节。
- 剪影清晰，深色底上白色主体的对比足够。
- 冰蓝三角作为唯一强调色，和界面强调色一致。
- 素材家族（深海军蓝、白字、蓝色点缀）一致；无 RGB 电竞/铬金/火焰等杂乱风格。
- Library Hero 无文字，符合 Steam 规范。

### 缺点 / 失败点（GPT 指出的）

- **符号太通用**：容易被误读为游戏启动器、串流客户端、远程游玩工具或通用播放器；
  “本地媒体库、文件夹、离线、开源工具”没有表达。
- **轮廓缺少自有细节**：外轮廓接近市面上的通用掌机；内部只是“屏幕 + 播放三角”，
  没有一体化的独特关系；去掉文字后很难认出是谁。
- **字标偏粗、偏默认**：重字重的大号无衬线像捆绑 UI 字体；“Yiuf”没有视觉支撑，
  “Player”承担了大部分语义；字标与图形像拼在一起，而不是同一套系统。
- **装饰背景没有品牌含义**：斜线/圆环属于常见科技 UI 装饰，小尺寸下变成噪声；
  Small Capsule 的暖棕底与其他深蓝素材不一致。
- **浅色底不可用**：白色字标在 `#F4F6F8` 上几乎消失，透明 logo 没有浅色变体。
- **Steam 素材构图重复**：Header / Small / Vertical 都是“居中图标 + 下方文字”；
  Hero 中央图标太小、留白过多；120×45 的 Small Capsule 读字困难。
- **App Icon 边缘质量**：184px JPG 的白色图形有轻微压缩软化。

### 如果重做：GPT 的 MUST KEEP / MUST AVOID

**保留**：简单、无小控制器细节的符号；播放/掌机或沙发场景的关联；单一冰蓝强调色；
深色背景上的高对比；32px 仍可辨；清晰读作 **Yiuf Player** 的字标；无文字 Hero；
可读的产品名胶囊；深/浅两套前景处理；安全区意识；克制的软件气质。

**避免**：字面意义的“手柄轮廓 + 播放三角”；会在小尺寸消失的按钮/摇杆细节；
RGB/霓虹/铬金/火焰/电竞风；把斜线网格/同心圆当作主要品牌特征；浅底白字；
图标内细线；Hero 里过小 logo + 大片空白；所有 Steam 素材套同一居中模板；
过重字重；胶囊里加额外文案/徽章/奖项/功能宣称；任何像串流服务或游戏启动器的暗示。

### GPT 提出的 3 个替代方向

1. **Screening Frame**：宽画幅影院框/视口 + 一体化播放开口，保留少量掌机支撑暗示；
2. **Library Tile and Playback Cursor**：媒体库卡片 + 播放游标/缺口，强调本地库；
3. **Open Media Orbit**：圆/圆角轨道 + 播放开口 + 进度/续播暗示，偏编辑/媒体品牌。

## 3. 本次 AI 候选方案（4 个方向）

生成方式：GPT 生图模型 **`gpt-image-2.5-flare`**（ai2api `/v1/images/generations`，
2026-12-27，1024×1024，quality=high，output_format=png），每个方向独立 prompt
（保存在各目录 `prompt.txt`）。输出经脚本归一化为透明 mark（裁切、透明度清理、
统一为项目 `#F2F5F7` 白 + `#62C7F5` 冰蓝），再程序化合成字标、App Icon 背景、
Header Capsule 预览与预览图；字标使用仓库自带 Noto Sans 字体（非 AI 生成文本）。

总览（建议先看大图）：[`comparison-sheet.png`](store-assets/logo-proposals/comparison-sheet.png)

![4 个候选方案总览](store-assets/logo-proposals/comparison-sheet.png)

| 方向 | 概念 | 文件/预览 | 简短判断 |
| :--- | :--- | :--- | :--- |
| **A** | **Screening Frame / Aperture** — 切角宽银幕框 + 蓝色播放开口，底部两个短支撑暗示掌机 | [`A-screening-frame/`](store-assets/logo-proposals/A-screening-frame/) · [preview](store-assets/logo-proposals/A-screening-frame/preview-sheet.png) | 比旧 logo 更有结构，但仍偏“屏幕/电视”通用意象，掌机与本地库表达弱 |
| **B** | **Library Stack / Play Cursor** — 三张错位媒体卡片叠放，前卡蓝色播放三角 | [`B-library-stack/`](store-assets/logo-proposals/B-library-stack/) · [preview](store-assets/logo-proposals/B-library-stack/preview-sheet.png) | 最直接表达“本地媒体库 + 播放”，可读性好；32px 下叠卡略显复杂 |
| **C** | **Open Media Orbit** — 缺口圆环 + 播放三角 + 进度圆点 | [`C-open-orbit/`](store-assets/logo-proposals/C-open-orbit/) · [preview](store-assets/logo-proposals/C-open-orbit/preview-sheet.png) | 现代、有“续播/进度”意味；但圆环+三角仍有一点像通用播放/同步图标 |
| **D** | **Yiuf Y-Play Monogram** — 定制几何字母 **Y**，右上臂嵌入冰蓝播放楔形 | [`D-yiuf-y-play/`](store-assets/logo-proposals/D-yiuf-y-play/) · [preview](store-assets/logo-proposals/D-yiuf-y-play/preview-sheet.png) | **推荐**：与“Yiuf”品牌名直接绑定，32px/184px 最稳，独特且不像通用手柄/播放按钮 |

每个方向目录中都包含：

- `mark-1024.png`（1024×1024 透明 mark）
- `library-logo.png`（1280×720 RGBA，透明背景；完整 **Yiuf Player** 字标 + mark）
- `app-icon-1024.png`（1024×1024 可缩放源）+ `app-icon-184.jpg`（184×184 JPG）
- `header-capsule.png`（920×430 预览，仅图形+产品名，无营销文字）
- `shortcut-icon-256.png`（可选透明快捷方式图标）
- `preview-sheet.png`（含 32/48/64/96/128px 小尺寸与深/浅底 mark 对照）
- `prompt.txt`（实际生图 prompt）

### 推荐：方向 D — Yiuf Y-Play Monogram

![方向 D 预览](store-assets/logo-proposals/D-yiuf-y-play/preview-sheet.png)

理由：

1. **最独特、最绑定品牌名**：把不寻常的 “Yiuf” 首字母 Y 做成图形资产，别人难以复制；
   同时冰蓝楔形让人读出“播放”，不需要再靠手柄轮廓抢语义。
2. **小尺寸最稳**：单个厚实的 Y 外轮廓 + 一个蓝色楔形，在 32px 与 184px App Icon
   下仍然清晰；不会像叠卡（B）或轨道环（C）那样在极小尺寸丢细节。
3. **构图更现代、更克制**：没有通用掌机/屏幕边框，也没有斜线/圆环装饰；
   与 v4 深色影院 UI 的冰蓝强调色配合，显得像成熟的软件品牌而非游戏外设。
4. **延展性**：Y 可作为 App Icon、favicon、仓库头像、Steam 库透明 logo、胶囊与
   加载/空态水印；字标只需固定搭配 “Yiuf Player”，Screening Room 的素材也能
   围绕 Y 的负空间重做。
5. **需要补的部分**：定稿前建议由设计师把 raster mark 矢量化、微调 Y 的笔画比例
   与蓝色楔形开口，给透明 Library Logo 另做深色墨版（浅色 UI 用），并检查
   与现有产品名在不同语言里的摆放安全区。

方向 B 是稳妥备选：它最直白地说“本地媒体库 + 播放”；如果 owner 更希望品牌图形
一眼说明功能而非绑定名字，可选 B。

## 4. AI 生成披露（重要）

- **哪些是 AI 生成**：`docs/store-assets/logo-proposals/**/mark-1024.png` 的图形
  来自 GPT 图像模型 `gpt-image-2.5-flare`（2026-12-27，通过 ai2api）；对应目录的
  `prompt.txt` 保存了原始 prompt。`library-logo.png` / `app-icon-*.png` /
  `header-capsule.png` / `shortcut-icon-256.png` / `preview-sheet.png` 是由这些
  AI mark 与**程序化脚本**（Pillow 排版、项目自带 Noto Sans 字体、程序化背景）
  合成的候选预览；字标文本本身不是 AI 生成。
- **当前是否进入发布物**：**否**。这些图只在仓库 `docs/store-assets/logo-proposals/`
  作为评审候选，未替换生产 logo/icon/capsule，也未进入应用或 Steam 正式素材。
  当前正式商店素材仍由确定性脚本生成/真实程序录制。
- **若 owner 选中并采用任一 AI 方案**：必须
  1. 在 Steamworks Content Survey 的 **Generative AI Content** 中把
     **Pre-Generated AI Content** 改为 **Yes**，如实说明 logo 视觉由 GPT 图像模型
     生成、再经人工/程序合成（Live-Generated 仍为 No）；
  2. 更新 [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md) 与
     [`STEAM-STORE-OWNER-TEMPLATE.md`](STEAM-STORE-OWNER-TEMPLATE.md) 的对应说明；
  3. 做最终矢量重绘/边缘清理与第三方商标近似检索（AI 输出不保证独占性），
     再跑 `check_store_assets.py` 并替换生产素材。
- 若 owner 不采用 AI 方案，而让设计师基于这些方向重绘为非 AI 版本，则是否构成
  AI 生成需按最终实际制作流程如实判断；不要隐瞒 AI 参与。
- 原始 GPT 评审与候选提示词已保存；未记录/未使用任何个人身份信息或第三方版权素材。

## 5. 后续：owner 决定保留原理念（2026-12-27）

owner 认为原 logo 的掌机/屏幕 + 播放三角理念更好，因此：

- **不采用**本页第 3 节的 A–D 新方向；`store-assets/logo-proposals/` 仅保留为
  历史 GPT 评审/AI 探索记录，未进入应用或生产素材；
- 不再使用 GPT 生图/评审，改为基于原理念做**矢量/程序化重绘**的 3 个优化变体
  **V1 Play-Corner / V2 Media Card / V3 Shelf Dock**，含完整 Steam 素材与对比预览；
- 详细差异、字标系统、各尺寸构图、推荐（**V2**，V1 次选）与 AI 披露结论见
  [`LOGO-OPTIMIZED.md`](LOGO-OPTIMIZED.md)；
- 生产 `docs/store-assets/{capsules,icons}/` 与 `resources/icon/` 仍未被覆盖，
  等 owner 选定后再替换；
- 新的 V1–V3 全部为矢量/程序化绘制，**非 AI 生成**，因此 Steam 内容调查草稿的
  Pre-Generated AI Content 保持 **No**；旧 A–D 若未来被采用才需要改为 Yes。
