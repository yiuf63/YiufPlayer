# Steam 商店素材

按 [商店图像资产规范](https://partner.steamgames.com/doc/store/assets/standard)（2026-12-27 核对，2024-08 后的新尺寸）准备。

> **当前状态（2026-12-27 后续更新）**：商店素材已全部按 2026 官方规格补齐/重做，
> 生成脚本与校验脚本已同步更新，`python3 scripts/check_store_assets.py` 全部通过。
> 剩余 owner 动作：在 Steamworks 上传素材、设置截图分类/适龄标记、上传 trailer 并标
> Gameplay、填写后台的 developer/publisher/support 信息；见
> [`../STEAM-STORE-OWNER-TEMPLATE.md`](../STEAM-STORE-OWNER-TEMPLATE.md) 与
> [`../STEAM-CONTENT-SURVEY-DRAFT.md`](../STEAM-CONTENT-SURVEY-DRAFT.md)。

## 宣传片（Valve 发版必需）

Valve 原文（[Trailers](https://partner.steamgames.com/doc/store/trailer)）：
> **As part of the release process on Steam, you will be required to
> upload a trailer for your product.**

| 项 | 实测值 | Valve 要求 |
| :--- | :--- | :--- |
| 文件 | `trailer/yiufplayer-trailer.mp4` | `.mp4`/`.mov`/`.wmv` |
| 分辨率 | 1920×1080（16:9） | 最高 1920×1080 |
| 帧率 | 30 fps | 30/29.97 或 60/59.94 |
| 码率 | 6676 Kbps | 5,000+ Kbps |
| 编码 | H.264 + AAC（48 kHz / 立体声） | 首选 |
| 时长 | 50.5 秒 | —（项目目标 30–60 秒） |

**这是真实 gameplay 录屏**，不是截图幻灯片：`python3 scripts/record_store_trailer.py`
启动真实 `build/yiufplayer`，在临时假 HOME 中生成程序化合成媒体（含虚构字幕与
双音轨剧集），通过 `MUVIK_DEMO_TOUR=1` 注入真实手柄/键盘输入，完整走一遍：

- 媒体库浏览（继续观看 → 目录卡焦点移动 → 进入文件夹）
- 剧集详情页 → 播放第 1 集（真实解码视频 + 外挂字幕 + 实时进度）
- 暂停/恢复（OSD 显示暂停状态与进度）→ B 收起 OSD → 快进 +10 秒
- 播放列表抽屉（3 集队列）→ 音轨选择（中文/English 双音轨）→ 字幕设置（延时条）
- 返回媒体库 → 搜索软键盘输入 `xhyh` 提交 → 搜索结果
- 设置页（分类导航、媒体库设置）→ 返回媒体库

录制方式：`MUVIK_FRAMEGRAB_PIPE` 把真实 GL 帧缓冲的 1920×1080 PPM 帧逐帧写入
FIFO，由 ffmpeg `image2pipe` 直接编码为 H.264（约 6.5 Mbps CBR，30fps）；
另叠加程序化合成的柔和环境音（AAC 48 kHz 立体声，无第三方素材），最终 MP4
约 42 MB。全部画面来自实际运行中的程序，**无截图推近/淡入/ppt 式拼接**；
演示媒体/字幕均为虚构合成内容，无真实个人媒体或路径。

兼容入口：`scripts/gen_store_trailer.py` 现在只是转调 `record_store_trailer.py`。
规格校验已并入 `scripts/check_store_assets.py`（9 项：规格 7 + 真实操作画面抽帧检查 + 宣传片不旧于截图）。

> 上传时请把 Trailer 分类标为 **Gameplay**（第一支可见 trailer 会自动生成 6 秒
> microtrailer；前两支 trailer 会排在截图前）；自定义 poster 若需要应从本片
> 1920×1080 画面中选一帧上传。**上传时请勿提前设置 release。**

---

## 截图（已完成）

Valve 要求：
> 截图应只显示游戏画面……必须提供至少 5 张。
> 高分辨率宽屏。菜单屏幕只有在构成产品独具特色的组成部分时才应纳入。

对播放器而言 UI 即产品本体，所以界面截图合规。**已包含实际播放画面**（第 6 张）。

| 文件 | 页面 | 尺寸 |
| :--- | :--- | :--- |
| `screenshots/01-media-library.png` | 媒体库首页（继续观看 + 我的媒体库 + 最近添加） | 1920×1080 |
| `screenshots/02-files.png` | 文件浏览 | 1920×1080 |
| `screenshots/03-history.png` | 播放历史 | 1920×1080 |
| `screenshots/04-settings.png` | 设置 | 1920×1080 |
| `screenshots/05-view-sheet.png` | 视图与排序浮层 | 1920×1080 |
| `screenshots/06-video-playback.png` | **播放页（含 OSD + 字幕）** | 1920×1080 |
| `screenshots/07-plugins.png` | 插件管理（JS 沙箱 / 视频源 / 刮削） | 1920×1080 |
| `screenshots/08-series.png` | 剧集详情（真实集号 / 时长 / 观看状态） | 1920×1080 |
| `screenshots/09-playback-progress.png` | **播放中的进度与时间轴** | 1920×1080 |
| `screenshots/10-audio-tracks.png` | **音轨选择（双音轨）** | 1920×1080 |
| `screenshots/11-subtitle-settings.png` | **字幕延时与外挂字幕入口** | 1920×1080 |
| `screenshots/12-playlist.png` | **右侧选集抽屉（3 集队列）** | 1920×1080 |

### 「玩法展示」类截图（Valve 2026-11 新规要求 ≥5 张）

[发行前审核流程更新](https://steamcommunity.com/groups/steamworks/announcements/detail/696528162820984746)：
> 现在截图有几种类别可供选择……但**至少 5 张必须归类为 gameplay**。
> 这些类别会在商店中展示为标识词。

对播放器而言 gameplay = 实际播放与播放中的操作界面。以下 5 张按
`Gameplay` 归类：

| 文件 | 展示的内容 |
| :--- | :--- |
| `06-video-playback.png` | 播放画面 + OSD + 字幕 |
| `09-playback-progress.png` | 播放中的进度与时间轴 |
| `10-audio-tracks.png` | 音轨选择（双音轨，「使用中」标记） |
| `11-subtitle-settings.png` | 字幕延时与外挂字幕入口 |
| `12-playlist.png` | 右侧选集抽屉（当前集自动定位，B 关闭） |

其余 7 张按 `Menu` / `UI` 归类即可；全部 12 张不含成熟内容，建议后台都标 All Ages。

### 生成多轨素材时踩的两个坑

**① 主素材没有音轨**

第一版 `-map 0:a` 想让新文件复用原音轨再加一条，但 `sample1.mp4`
只有 video 流，ffmpeg 报 `Stream map '' matches no streams`，
多轨文件没生成，`10-audio-tracks` 静默退化成「没有可切换的音轨」空态。
改成两条音轨全部新生成。

**② 自己生成了一份更暗的画面**

第一版多轨素材用另一套渐变参数，均值亮度 15，而主素材是 53。
五张 gameplay 截图里四张偏黑、一张正常，看起来像渲染有问题。
改成复用主素材的视频流，只追加音轨。

### 重新生成

```bash
python3 scripts/gen_store_screenshots.py   # 重建全部 12 张截图
python3 scripts/record_store_trailer.py    # 重录真实 gameplay 预告片
```

一条命令重建全部 12 张。脚本内部会：
- 生成测试素材（渐变画面 + 同名 .srt，让播放页显示字幕）
- 预装 examples/ 下的示例插件（插件页不至于空列表）
- 按各页面的正确时机抓帧（OSD 4.5 秒后自动隐藏，抓晚了只剩纯视频画面）
- 演示环境里的工坊 AppID 使用占位 `123456`（不出现旧错误 ID）

**不要手工截**：之前 6 张是手工截的，UI 改版后就与程序不一致了，
而且混批次（有的含侧栏、有的不含；旧侧栏现已隐藏）。

> 2026-12 v4「放映室」改版：仅顶部居中标签栏；深色色板改为 `#090C11` /
> `#141B24` / `#1A2430` + 冰蓝强调色 `#62C7F5`；首页固定「继续观看 → 我的媒体库 →
> 最近添加」；目录卡改为固定 4 列单主图；设置页改为左分类右内容双栏；
> 播放列表改为右侧选集抽屉，A-B / 睡眠 / 字幕样式等低频项进入「更多」抽屉。
> 重新生成时脚本会给演示素材写入 `metadata.dat`（「星河夜航」「雨夜电车」
> 「蓝色回声」），避免截图里出现 sample1 / ShowBreaker 这类开发文件名。

---

## 宣传图（已完成，9 种规格）与图标（2 个文件）

> **Logo 最终决定（owner，2026-12-27）**：**保持最开始的原 logo**。当前生产
> logo / App Icon / Steam capsule / Shortcut Icon 原样保留，与上次发布素材
> （commit `f8cbac8`）一致、未被覆盖；**不采用** GPT A–D 候选，也**不采用**
> V1–V3 优化稿。`logo-proposals/` 与 `logo-optimized/` 仅作为历史参考保留，
> **不是生产素材、不用于发布**（A–D 的 AI 生图候选不用于发布）；内容调查草稿的
> AI 披露保持 **No**。详见 [`../LOGO-REVIEW.md`](../LOGO-REVIEW.md)。

生成脚本：`scripts/gen_store_assets.py`（PIL 程序化绘制，字体用仓库自带
`resources/font/font-bold.ttf`，跨平台一致；无版权/个人素材）。

```bash
python3 scripts/gen_store_assets.py
# 输出 docs/store-assets/capsules/（9 个 PNG）与 docs/store-assets/icons/（2 个图标）
```

| 文件 | 尺寸/格式（2026-12-27 实测） | 2026 官方要求/用途 | 状态 |
| :--- | :--- | :--- | :--- |
| `capsules/header-capsule.png` | 920×430 RGB PNG | Header Capsule 920×430 | ✅ 已重做（商店页头图） |
| `capsules/small-capsule.png` | 462×174 RGB PNG | Small Capsule 462×174（自动生成 120×45 / 184×69） | ✅ 已重做（搜索/列表，含产品名） |
| `capsules/main-capsule.png` | 1232×706 RGB PNG | Main Capsule 1232×706 | ✅ 已重做（商店主页轮播） |
| `capsules/vertical-capsule.png` | 748×896 RGB PNG | Vertical Capsule 748×896 | ✅ 已重做（竖版胶囊） |
| `capsules/library-capsule.png` | 600×900 RGB PNG | Library Capsule 600×900 | ✅ 已重做 |
| `capsules/library-header.png` | 920×430 RGB PNG | Library Header 920×430 | ✅ 新增（原缺失） |
| `capsules/library-hero.png` | 3840×1240 RGB PNG | Library Hero 3840×1240，**不得有文字**，中心 860×380 安全区 | ✅ 已重做（纯程序化氛围+图标，无文字，安全区内容已校验） |
| `capsules/library-logo.png` | 1280×720 RGBA PNG，透明 | 宽 1280 和/或高 720 PNG，透明背景，仅 logotype（可选 logomark） | ✅ 已重做（完整 **Yiuf Player** 字标 + logomark，四角透明） |
| `capsules/page-background.png` | 1438×810 RGB PNG | Page Background 1438×810（可选） | ✅ 低对比无文字氛围图 |
| `icons/app-icon.jpg` | 184×184 RGB JPEG | App Icon 184×184 JPG（不透明） | ✅ 新增（深色底 + 居中 logomark） |
| `icons/shortcut-icon.png` | 256×256 RGBA PNG | Shortcut Icon 256×256 或 512×512 PNG/ICO | ✅ 新增（品牌图标源 `resources/icon/icon.png`） |
| （可选）Bundle Header | — | 707×232 | ➖ 仅创建 bundle 时需要 |

Valve 要求：「宣传图需包含清楚易读的产品名称或标志」。胶囊图全部含产品名
“Yiuf Player”，未加营销副标题；Library Hero 不含文字；Library Logo 与商店名一致。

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

这些是程序化生成的基础版本（深色渐变 + 气氛光晕/细线 + logo + 产品名）。
商业化上架前 owner 可请设计师在此基础上润色，例如加入更丰富的背景层次、
各语言版本或实际界面元素；但需保持产品名一致、无额外营销文字、
Library Hero 无文字、Library Logo 透明且完整品牌名。

## 审核相关的注意事项

1. **至少标记 4 张为「适合所有年龄段」** —— 我们的截图不含暴力/色情内容，全部可标记
2. **不要在这些截图里加营销文案或奖项** —— Valve 明确禁止，文案放商店页描述区
3. 若要本地化截图，文件名加语言后缀（如 `01-media-library_zh.jpg`），上传时拖到对应缩略图上
4. owner 上传/提交前核对系统需求与支持信息：见
   [`../STEAM-STORE-OWNER-TEMPLATE.md`](../STEAM-STORE-OWNER-TEMPLATE.md)

---

## 商店页文案（中 / 英）

| 文件 | 语言 | 短描述字符数 |
| :--- | :--- | :--- |
| [`store-description.md`](store-description.md) | 简体中文 | 93 |
| [`store-description-en.md`](store-description-en.md) | English | 256 |

产品界面支持**简体中文与 English** 两种语言（见
[`system-requirements.md`](system-requirements.md) 的「支持的语言」一节），
所以商店页文案也准备了两份 —— 只写中文版的话，英文用户看到的是空白。

两份都包含：短描述、关于此软件、系统需求、需要避免的写法。
**改一份时另一份要同步改**（`check_docs.py` 会核对英文字符数与
「支持 English 就必须有英文文案」）。

> **2026-12-27 调整**：两份系统需求已去掉 Windows 源码构建一行（当前 Steam depot 只有
> Linux/SteamOS，商店页平台必须与 depot 匹配）；Workshop 文案改为“社区插件放入插件目录”，
> 因为当前未接入 ISteamUGC/未启用 Workshop 后台。若后续决定增加 Windows depot 或开通
> Workshop，需同步改回并完成对应验证/后台配置。完整清单见
> [`../STEAM-STORE-CHECKLIST.md`](../STEAM-STORE-CHECKLIST.md)。
