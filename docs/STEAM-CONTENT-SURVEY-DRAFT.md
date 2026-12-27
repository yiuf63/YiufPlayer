# Steam 内容调查 / IARC 答案草稿（待 owner 在后台填写）

> 状态：**草稿，未提交**。日期：2026-12-27。
> 以当前仓库软件内容为准：不内置任何影视/音乐内容；可播放用户自备媒体、
> 可加载本地 JS 插件、可由用户配置在线刮削/网络存储。Steamworks 后台的
> Content Survey 与 IARC 问卷题目可能随地区/时间变化；提交前请 owner
> 按后台实际题目逐项核对并亲自填写。本文不是法律意见。
>
> 不要在仓库/问卷中填写个人证件、住址、私人邮箱等个人资料。

## 1. 结论摘要（按当前软件内容）

| 问题域 | 答案 | 依据/备注 |
| :--- | :--- | :--- |
| 内置成人/色情内容 | **无** | 不附带任何视频、图片或音频内容 |
| 内置暴力/血腥/恐怖内容 | **无** | 同上；演示媒体仅用于商店截图/预告片的程序化占位素材 |
| 内置赌博/抽奖/真钱玩法 | **无** | 无内购、无广告、无开箱/抽奖 |
| 内置毒品/酒精/烟草描绘 | **无** | 无内置内容 |
| 粗俗语言/歧视内容 | **无** | 无内置文本/语音内容（UI 界面文案为中性功能文字） |
| 用户生成内容（UGC）/插件 | **有（本地可选）** | 用户可安装/编写 JS 插件扩展视频源与刮削；插件运行在本地沙箱，不是内置内容 |
| 用户自备媒体 | **是（产品核心用途）** | 用户可打开本地/网络存储中的任意音视频文件；第三方内容不由本产品提供 |
| 在线功能 | **可选、用户主动配置** | 可选在线刮削/WebDAV/网络存储；WebPortal 仅局域网且有随机令牌；无账号、无遥测、无出站上报 |
| 内购/广告/订阅 | **无** | 无付费内容、无广告 SDK |
| AI 生成内容 | **无**（Pre-Generated 与 Live-Generated 均为无） | 见第 3 节 |

## 2. Valve Content Survey 三段填写草稿

### 2.1 General Content（通用内容）

按当前软件实际功能，建议回答如下（若后台题目措辞不同，以题目为准）：

- **Does the product contain content intended for adults / mature audiences?**
  **No**（产品本身不包含内置内容；播放的用户媒体/插件内容由用户自行提供，
  产品不内置、不分发、不推荐具体内容源）。
- **Does the product contain violence, gore, sexual content, nudity,
  gambling, drugs, alcohol, or tobacco?**
  **No**（内置内容为无；演示媒体/商店素材为程序化生成的无害抽象画面）。
- **Does the product contain UGC / user-generated content or allow users to
  create/share content?**
  如实说明：**允许用户本地安装/加载 JS 插件与打开自己的媒体文件**；产品没有
  内置内容分享社区、没有上传/发布到公共平台的入口、没有内置聊天/多人联机。
- **Does the product have online features / online interaction?**
  如实说明：**可选**——用户可自行配置在线刮削插件、WebDAV/网络存储、以及
  可选的局域网手机控制/配置门户（WebPortal，带随机令牌）；没有账号系统、
  没有遥测、没有官方服务器、没有多人游戏。
- **Does the product include purchases, ads, or loot boxes?**
  **No**。
- **Does the product collect or share personal information?**
  **No**（无遥测/分析/崩溃上报/账号；配置与播放记录只存本地；网络请求仅在
  用户主动配置/使用相关功能时发生；插件/网络源的凭据由用户本地保存）。
- **Is the product a game?**
  **No**——非游戏软件，商店分类为 Audio/Video Production（本地音视频播放器）。

### 2.2 Mature Content（成熟内容）

- **Does the product contain mature content?** **No**。
- 细分项（性/裸体、暴力/血腥、粗话、毒品/酒精/烟草、赌博等）均按
  **No built-in content** 回答；不要隐瞒产品可播放用户自备媒体这一事实，
  在题目有备注/说明栏时如实写明「general-purpose media player; user-supplied
  media and optional local plugins are not shipped content」。
- 没有任何内置成人/色情内容、成人商店链接、约会/交友功能或性暗示素材。
- 商店截图/预告片均为程序化演示素材，无可识别的成熟内容。

### 2.3 Generative AI（生成式 AI）披露

Valve 的 Content Survey 询问两类 AI 生成内容：

| 类别 | 草稿答案 | 说明 |
| :--- | :--- | :--- |
| **Pre-Generated AI Content**（发布前由生成式 AI 创建并随产品分发的内容） | **No** | 当前发布物不含 AI 生成的图像/文本/音频/视频/代码成品。商店胶囊/图标/截图由仓库内确定性 Python/PIL 脚本程序化渲染，或由真实运行程序通过 GL 帧缓冲截图/录屏得到；预告片是真实程序运行画面 + 程序化合成音频。不是生成式模型产物 |
| **Live-Generated AI Content**（运行时由 AI 实时生成） | **No** | 软件不包含任何生成式 AI/LLM 模型推理、在线 AI 服务调用或实时 AI 内容生成功能 |

补充说明（如后台有备注栏）：

- 商店宣传图与预告片中的演示素材（“星河夜航”“雨夜电车”“蓝色回声”等）是
  **程序化合成/虚构的占位内容**，不涉及任何真实影视作品、演员或受版权保护的
  第三方素材；字幕文本为虚构演示对白。
- 开发过程中使用代码辅助工具属于开发效率工具，不是随产品分发的成品内容；
  若后台题目只问发布物内容，按上述 No 回答；若问题明确询问开发流程中的
  AI 使用，则按实际情况如实补充说明。
- **Logo 最终决定（owner，2026-12-27）**：
  - owner 决定**保持最开始的原 logo**：现有生产 `docs/store-assets/capsules/`、
    `docs/store-assets/icons/` 与 `resources/icon/` 原样保留，与上次发布素材
    （commit `f8cbac8`）一致、未被覆盖。
  - **不采用** GPT 图像模型（`gpt-image-2.5-flare`）生成的 A–D 候选
    （`docs/store-assets/logo-proposals/`），也**不采用** V1–V3 优化稿
    （`docs/store-assets/logo-optimized/`）。两者均仅作为历史参考保留，
    **不是生产素材、不用于发布**；A–D 的 AI 生成产物不进入应用或正式商店素材。
  - 当前生产 logo/icon/capsule 仍由仓库内确定性 Python/PIL 脚本程序化渲染
    （非 AI 生成），因此 **Pre-Generated AI Content 保持 No**，
    **Live-Generated AI Content 保持 No**。
  - 若未来改用任何生成式 AI 素材，必须把 Pre-Generated AI Content 改为 Yes，
    并在本文件与 Steamworks 调查中如实披露（详见 `docs/LOGO-REVIEW.md`）。
- 若未来版本加入 AI 生成素材或 AI 功能，**必须更新本披露与内容调查**。

## 3. IARC 问卷草稿（地区年龄分级）

IARC 问卷在 Steamworks 内容调查后按地区动态生成；以下是按当前软件内容的
预填草稿（**不要直接当作已提交答案**）：

| IARC 常见主题 | 草稿答案 | 备注 |
| :--- | :--- | :--- |
| Violence（暴力） | No | 无内置游戏/视频内容 |
| Sexuality / Nudity（性/裸体） | No | 无内置 |
| Language（粗话） | No | 无内置语音/文本内容 |
| Drugs / Alcohol / Tobacco | No | 无内置 |
| Gambling（赌博） | No | 无内置/无真钱/无模拟赌博 |
| Horror / Fear | No | 无内置 |
| Discrimination / Hate | No | 无内置 |
| User-generated content / Online | 如实说明可选本地插件与用户自备媒体、无官方多人/聊天/分享平台 | 以题目是否询问为准 |
| Purchases / Ads / Data collection | No | 无内购/广告/遥测/账号 |

预期结果：**All Ages / 3+ / E 类**（具体等级由 IARC/地区机构生成；德国等地区
需有效评级才能在商店显示，owner 提交后确认结果）。如后台题目把「用户可播放
自备媒体」视为可展示成熟内容的通用工具，请按题目说明栏目如实解释，不隐瞒也
不夸大。

## 4. 提交前 owner 核对清单

- [ ] 阅读 Steamworks 后台当前 Content Survey 每一条题目，按实际产品回答；
- [ ] 确认没有把真实个人资料/证件/银行/税务信息填进仓库或任何公开文件；
- [ ] 确认当前版本确实没有内置内容或 AI 生成成品；若后续加入则更新披露；
- [ ] 确认商店截图/预告片/胶囊无成熟内容、无营销文案、无第三方版权素材；
- [ ] 由 owner 本人完成并提交 Content Survey 与 IARC（agent 不登录、不提交）。
