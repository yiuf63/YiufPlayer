# Steam 商店素材

按 [商店图像资产规范](https://partner.steamgames.com/doc/store/assets/standard) 准备。

## 宣传片（Valve 发版必需）

Valve 原文（[Trailers](https://partner.steamgames.com/doc/store/trailer)）：
> **As part of the release process on Steam, you will be required to
> upload a trailer for your product.**

| 项 | 实测值 | Valve 要求 |
| :--- | :--- | :--- |
| 文件 | `trailer/yiufplayer-trailer.mp4` | `.mp4`/`.mov`/`.wmv` |
| 分辨率 | 1920×1080 | 最高 1920×1080 |
| 帧率 | 30 fps | 30/29.97 或 60/59.94 |
| 码率 | 5976 Kbps | 5,000+ Kbps |
| 编码 | H.264 + AAC | 首选 |
| 时长 | 31.6 秒 | — |

生成方式：`python3 scripts/gen_store_trailer.py`（用 12 张截图各 3 秒 +
缓慢推近 + 淡入淡出，补静音音轨）。**程序化产出、可复现**。

规格校验已并入 `scripts/check_store_assets.py`（9 项：规格 7 + 转场无重影 + 不旧于截图）。

> ⚠️ 这是「界面演示片」而非「操作录屏」。Valve 未强制要求录屏，
> 但评审可能更希望看到真实操作 —— 有条件时应替换。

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

其余 7 张按 `Menu` / `UI` 归类即可。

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
python3 scripts/gen_store_screenshots.py
```

一条命令重建全部 12 张。脚本内部会：
- 生成测试素材（渐变画面 + 同名 .srt，让播放页显示字幕）
- 预装 examples/ 下的示例插件（插件页不至于空列表）
- 按各页面的正确时机抓帧（OSD 4.5 秒后自动隐藏，抓晚了只剩纯视频画面）

**不要手工截**：之前 6 张是手工截的，UI 改版后就与程序不一致了，
而且混批次（有的含侧栏、有的不含；旧侧栏现已隐藏）。

> 2026-12 v4「放映室」改版：仅顶部居中标签栏；深色色板改为 `#090C11` /
> `#141B24` / `#1A2430` + 冰蓝强调色 `#62C7F5`；首页固定「继续观看 → 我的媒体库 →
> 最近添加」；目录卡改为固定 4 列单主图；设置页改为左分类右内容双栏；
> 播放列表改为右侧选集抽屉，A-B / 睡眠 / 字幕样式等低频项进入「更多」抽屉。
> 重新生成时脚本会给演示素材写入 `metadata.dat`（「星河夜航」「雨夜电车」
> 「蓝色回声」），避免截图里出现 sample1 / ShowBreaker 这类开发文件名。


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
| `capsules/library-logo.png` | 1280×720 | 库视图标志。**必须是透明背景的 RGBA**（Valve 规范原文：「PNG 图片应具有透明背景」）—— 它会被叠加在库主页图片上，不透明会产生明显色块 |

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
