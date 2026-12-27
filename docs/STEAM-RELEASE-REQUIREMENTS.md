# Steam 上架要求与本项目差距

> **2026-12-27 复核与后续更新**：完整材料清单、官方链接与逐项缺口见
> [`STEAM-STORE-CHECKLIST.md`](STEAM-STORE-CHECKLIST.md)，owner 待填模板见
> [`STEAM-STORE-OWNER-TEMPLATE.md`](STEAM-STORE-OWNER-TEMPLATE.md)，内容调查/IARC
> 草稿见 [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md)。
> 本轮已补齐/重做全部商店素材（9 张 capsule/背景资产 + 2 个图标 + 12 张截图 +
> 真实 gameplay 宣传片）并更新生成/校验脚本；真实 AppID / DepotID 仍为占位
> （代码默认 `123456`、SteamPipe 模板 `123456`/`123457`，待 owner 在 Steamworks
> 创建后替换；旧默认 `3290940` 属于另一款产品的 DLC，禁止再用）；GPL 源码声明
> 已补入 `THIRD-PARTY-NOTICES.md` 与 Steam depot；其余必须由 owner 完成的事项见
> 第 6 节及 owner 模板。旧口径已按 2026-12-27 官方页面更正：Steam Deck / Steam
> Machine 兼容性审查目前只面向 games、当前 Content Survey 三部分不含独立隐私
> 问卷、Steamworks SDK 仅上传内容必需、Overlay 对 Software 类型默认关闭但可在
> 后台启用。

调研时间：2026-12。依据 Valve 官方 Steamworks 文献与 2026-11 的审核流程公告。

本文只写「会影响过审」的硬性要求，以及本项目的实际状态。不写营销建议。

---

## 一、两类审核，各要留出提前量

| 审核 | 内容 | 提前量 |
| :--- | :--- | :--- |
| **商店页面审核** | 商店页文字、截图、宣传片是否合规 | 至少提前 7 个工作日提交 |
| **产品构建审核** | 上传的 build 能不能跑、是否符合内容政策 | 至少提前 7 个工作日 |

来源：[Review Process](https://partner.steamgames.com/doc/store/review_process)

**一次通过后随时可更新，无需重复审核。** 但被退回重审会重新排队 ——
Valve 原文只说「建议至少提前 **7 个工作日**提交，留出按审核意见修改的时间」，
**没有给出确切的处理时长**。（此处曾写「最长 12 个工作日」，查无出处，已删。）

---

## 二、构建审核的硬性门槛（2026-11 新增）

Valve 在 2026-11-04 更新了发行核对清单，新增三项与本项目直接相关：

### 1. 必须通过 Steam 启动并运行至少 5 分钟

> 现在要求提交生成版本审核前，需要在 Steam 上有一定的游戏时间。
> 任意用户产生的游戏时间均有效；必须在过去 7 天内，或最后一次上传生成版本之后产生。

**对本项目的意义**：不能用「直接双击可执行文件能跑」当作验收。必须先用 Steam 安装、点「开始游戏」跑满 5 分钟。

**技术前提已在本机验证**（2026-12-14）：连续运行 5 分 20 秒播放两集，
日志里 0 条错误，退出正常。但这**不等于满足了 Steam 的那条要求** ——
Steam 统计的是「通过 Steam 客户端启动产生的时长」，本地跑多久都不计入。
真正要做的是：安装到 Deck → 从 Steam 库点「开始游戏」→ 保持 5 分钟。

来源：[发行前审核流程更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745?l=schinese)

### 2. 必须确认常见的可再发行文件

> 开发者需要指定 Steam 应该安装哪些内容，或是表明游戏不需要其中的哪些内容。

**对本项目**：Steam 发布包是纯 Linux 原生应用，不依赖 DirectX/VC++/.NET；另有已验证的 Windows x64 构建（见 [`WINDOWS.md`](WINDOWS.md)，依赖随包 MSYS2 运行时 DLL，暂未纳入 Steam depot）。当前 Linux depot 要在 Steamworks 后台明确勾选「不需要」。

### 3. 云存档 / 成就 若声明支持，必须真有对应配置

> 现在如果表明支持 Steam 云功能，会要求合作伙伴成员将一个存档文件写入…

**对本项目**：目前**没有接入 Steamworks SDK**，所以不要在任何地方勾选云存档/成就。

---

## 三、商店页面要求

### 截图（必需，至少 5 张）

> 截图应只显示游戏画面。也就是说，您应避免使用概念图、预渲染静态场景，
> 也不应在截图中包含奖项、营销文案、文字描述等。
> 菜单屏幕只有在构成游戏独具特色的组成部分时才应纳入。
> **必须至少提供 5 张**

设计规范：
- 高分辨率宽屏（推荐 1920×1080 或更高）
- 可上传本地化版本（文件名加语言后缀，如 `foo_japanese.jpg`）
- 至少标记 4 张为「适合所有年龄段」

来源：[商店图像资产](https://partner.steamgames.com/doc/store/assets/standard)

**对本项目的关键判断**：
我们是**媒体播放器**，不是游戏。截图的「游戏画面」应理解为「应用界面 + 实际播放画面」。
只有界面截图会被判为「菜单屏幕」，而审核要求菜单只有在其构成产品特色时才纳入——
对播放器来说，UI 恰恰是产品本体，所以界面截图是合规的，但**必须包含实际播放视频画面的截图**。

2026-11 更新后，截图还需要在后台选择分类：**至少 5 张必须归类为 Gameplay**，
其余可标 UI / Menu 等；首批 5 张 gameplay 截图会用于商店其他位置。截图不得包含
营销文案、奖项或重复画面；不含成熟内容的截图应至少标记 4 张为适合所有年龄段
（本项目可全部标记）。来源：
[Review Process](https://partner.steamgames.com/doc/store/review_process)、
[2026-11 更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745)。

### 宣传图

> 宣传图需包含清楚易读的**产品名称或标志**

**对本项目**：`resources/icon/logo.svg` 里的掌机剪影可以做成 logo 放在宣传图上。

### 宣传片（Trailer，**发版必需**）

Valve 原文（[Trailers](https://partner.steamgames.com/doc/store/trailer)）：

> **As part of the release process on Steam, you will be required to upload
> a trailer for your product.**

技术规格：

| 项 | 要求 |
| :--- | :--- |
| 分辨率 | 最高 **1920×1080**（16:9 优先） |
| 帧率 | 30/29.97 或 60/59.94 fps |
| 码率 | **5,000+ Kbps** |
| 容器 | `.mov` / `.wmv` / `.mp4` |
| 编码 | **H.264 视频 + AAC 音频**（首选；其它格式可转码） |

**本项目状态：✅ 已录制真实 gameplay** —— `docs/store-assets/trailer/yiufplayer-trailer.mp4`

    分辨率  1920×1080      帧率  30 fps
    码率    6676 Kbps      编码  H.264 + AAC（48 kHz 立体声）
    时长    50.5 秒        容器  .mp4（16:9）

由 `scripts/record_store_trailer.py` **运行真实程序录制**：在临时假 HOME 生成
程序化合成演示媒体（含虚构字幕与双音轨剧集），启动真实 `build/yiufplayer`，
用 `MUVIK_DEMO_TOUR=1` 注入真实手柄/键盘输入，展示媒体库浏览 → 剧集详情 →
真实视频播放（字幕/进度）→ 暂停/恢复 OSD → 快进 → 播放列表抽屉 → 音轨选择 →
字幕设置 → 返回 → 搜索软键盘输入/结果 → 设置页；`MUVIK_FRAMEGRAB_PIPE` 把
真实 GL 帧缓冲的 1920×1080 帧逐帧流入 ffmpeg（H.264 ~6.5 Mbps CBR / 30fps），
再叠加程序化合成的柔和环境音（AAC 48 kHz 立体声）。**不是截图推近/幻灯片**；
不含真实个人媒体/路径或第三方版权素材。（`scripts/gen_store_trailer.py` 现为
兼容入口，转调 `record_store_trailer.py`。）

`scripts/check_store_assets.py` 会逐项校验 9 项：上述 7 项规格 +
「真实操作画面（抽帧变化）」（按 2fps 抽帧比较连续变化与黑场，防止退回
截图幻灯片）+「宣传片不旧于截图」（第 195 轮新增，避免界面/截图更新后
宣传片仍是旧界面）。实测全部 ✓。

> **上传提醒**：Valve 的 Review Process 要求至少一支 trailer 标记为 **Gameplay**
> 且至少一支展示真实 gameplay；本片已满足画面形态，**仍需 owner 在 Steamworks
> Trailers 页上传并选择 Gameplay 分类**。第一支可见 trailer 会自动生成 6 秒
> microtrailer；前两支有效 trailer 排在截图前；上传时不要提前设置 release。

### 描述

> 说明应详细并条理清晰…请勿在此栏位放上连往其它网站的链接

**本项目文案已备好中英两份**：

| 文件 | 语言 | 短描述 |
| :--- | :--- | :--- |
| [`store-assets/store-description.md`](store-assets/store-description.md) | 简体中文 | 93 字符 |
| [`store-assets/store-description-en.md`](store-assets/store-description-en.md) | English | 256 字符 |

界面支持简体中文 + English（见
[`system-requirements.md`](store-assets/system-requirements.md) 支持语言一节），
商店页文案因此也准备了两份 —— 只写中文版的话英文用户看到空白。

---

## 四、内容政策：本项目需要特别注意的两点

### 1. 媒体播放器本身的合规性

Steam 允许播放器类软件上架（VLC、PotPlayer 等的同类产品存在），但要求：

- 不内置或引导获取侵权内容
- 不含 DRM 破解、解密功能

**本项目的实际状态**：不内置任何内容源，用户自行添加本地文件或自建 WebDAV。
刮削默认只读本地 `.nfo`（不联网）；在线刮削走**用户自己安装的插件**
（仓库提供 TMDB 插件示例，需自备 API key，非商业用途合规）。
**这一点是干净的。**

### 2. 内容调查问卷（Content Survey）的三部分

Valve [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey)
原文：**「three primary sections that all must be completed prior to
submitting the game to the Review Process」** —— 三部分都必须填完
才能提交审核：

| 部分 | 内容 | 本项目怎么填 |
| :--- | :--- | :--- |
| 1. **General Content** | 产品里可能出现的内容类型。**填完会生成多个地区评级机构的年龄分级**，商店页发布后显示 | 如实勾选（见下） |
| 2. **Mature Content** | 成人内容披露。「你必须披露 build 里上传的**所有**成人内容，即使它在产品里不可访问或未呈现」 | 无（见下） |
| 3. **Generative AI Content** | 生成式 AI 内容 | 不涉及（见下） |

**① General Content 的年龄评级**：Valve 原文「Finishing this section will
generate ratings for several regional rating boards that will be displayed
on your storepage once the game releases.」
对播放器而言，产品本身不含暴力、色情、恐怖等内容 ——
**但它能播放用户自己的任意媒体**，所以问卷里要如实说明「用户自备内容」
这一点（不要为了拿低分级而隐瞒这一点）。

**② Mature Content**：本产品**不含**任何内置成人内容。注意 Valve 的措辞
是「build 里上传的所有成人内容」—— 我们既没有内置内容源，也就没有可披露项。

**③ Generative AI Content**：Valve 的定义是「随游戏分发、被玩家消费的
AI 生成内容」（Pre-Generated）或「运行时生成的 AI 内容」（Live-Generated）。
**开发过程中用 AI 提效不在申报范围**（原文：「Efficiency gains through
the use of these tools is not the focus of this section」）。

---

## 五、抢先体验（Early Access）是否适用

Valve 的定义：

> 抢先体验适用于处于封闭或开放测试阶段、**当前具有相当可玩性**，
> 并有计划继续开发到发行阶段的可玩游戏。

> 如果已完成开发，则不要启用抢先体验。如果您的游戏玩法已经全部明确，
> 只希望进行最后的错误测试，那么抢先体验不适合您。

来源：[抢先体验](https://partner.steamgames.com/doc/store/earlyaccess)

**对本项目的判断**：功能已基本完整（播放、字幕、音轨、续播、刮削、插件、网络源），
**不适合抢先体验**，应走正式发行。若确有未完成的部分（如多账号刮削、SMB），
在商店页描述里标明即可。

---

## 六、本项目当前差距清单

按「阻塞过审」和「影响体验」分类。

### 阻塞过审（必须做）

| 项 | 状态 | 说明 |
| :--- | :--- | :--- |
| 通过 Steam 启动跑满 5 分钟 | ❌ 未做 | 需要先上传 depot，再实测 |
| 至少 5 张宽屏截图 | ✅ 已准备（12 张，均 1920×1080） | 其中 5 张已指定归类为 gameplay，见 [`store-assets/README.md`](store-assets/README.md)。**仍需在 Steamworks 后台逐张设置类别标签** —— 那是后台操作，图片本身已就绪 |
| **宣传片（Trailer）** | ✅ 已录制真实 gameplay，待 owner 后台上传 | `docs/store-assets/trailer/yiufplayer-trailer.mp4`，50.5 秒，实测 1920×1080 / 30fps / **6676 Kbps** / H.264 + AAC 48kHz 立体声 / 16:9；真实运行程序录制（操作/播放/OSD/抽屉/音轨/字幕/搜索/设置），非截图合成。**仍需 owner 在 Steamworks 后台「Trailers」页上传并标记 Gameplay** |
| 商店宣传图与图标（含 logo） | ✅ 仓库素材已按 2026 规格补齐/重做 | **9 张 capsule/背景资产**（Header 920×430、Small 462×174、Main 1232×706、Vertical 748×896、Library Capsule 600×900、Library Header 920×430、Library Hero 3840×1240 无文字安全区、Library Logo 1280×720 RGBA 完整 `Yiuf Player`、Page Background 1438×810）+ **App Icon 184×184 JPG / Shortcut Icon 256×256 PNG** + **12 张截图**（1920×1080，其中 5 张 gameplay）。`check_store_assets.py` 全部通过；上传与标注待 owner |
| GPL 源码获取声明 | ✅ 已补齐 | `THIRD-PARTY-NOTICES.md` 第 0 节含 `https://github.com/yiuf63/YiufPlayer`，随发布包与 Steam depot 分发；`prepare-steampipe.py` 会检查；`README.txt` 不再作为唯一来源 |
| 真实 AppID / DepotID | ❌ 占位，待 owner 创建 | 代码默认 AppID = `123456`（占位符）；SteamPipe 模板 AppID `123456` / DepotID `123457`（占位符）；**不可上传/发布**。旧默认 `3290940` 属于另一款产品 DLC，已替换并禁止再用；真实 ID 由 owner 在 Steamworks 创建/确认后替换 |
| **系统需求（最低配置）** | ✅ 已准备 | 见 [`store-assets/system-requirements.md`](store-assets/system-requirements.md)。2026-12 起 Valve 把最低配置改为送审必填 |
| **商店分类** | ✅ `Audio/Video Production` | Steam 对非游戏软件只接受固定分类，见下 |
| 明确的「不需要可再发行文件」声明 | ❌ 未做 | Steamworks 后台勾选 |
| 内容调查问卷（**三部分都要填完才能提交**） | ❌ 待 owner 提交（草稿已备） | 草稿见 [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md)：General Content（如实说明可播放用户自备媒体/UGC 插件）/ Mature Content（无内置成人内容）/ Generative AI（发布物无 Pre-Generated 或 Live-Generated AI 内容；开发效率不在申报范围）。三部分都填完才能提交审核；owner 亲自填写提交 |
| Steamworks SDK 接入 | ❌ 未做 | **非必需**：官方文档明确 SDK 仅上传内容时必须，其余功能可选；上传构建使用 SDK 里的 steamcmd/ContentBuilder 即可。Overlay 对 Software app 类型默认关闭，可在后台勾选启用（见下与清单） |

### 影响体验（建议做）

| 项 | 状态 |
| :--- | :--- |
| 手柄全流程可用 | ⚠️ 实机侧待重测，但**按键分发链路已由冒烟测试覆盖**：83 个断言走输入注入全链路（手柄 `injectButton()` + 桌面键鼠事件注入）（与真实手柄同一路径），涵盖 A/B/方向键/L1/R1/X/Y/R3/L3/START。剩下需要实机确认的只有「Steam Input 层把 Deck 按键正确映射到这些枚举」这一环 |
| **通过 Steam 启动并运行** | ⚠️ 同上：2026-12-13 通过（含 Steam 日志佐证），当前构建待重测 |
| 启动时间 | ✅ 实测 350–420 ms —— **测量环境是 macOS arm64（Apple Silicon），不是 Deck**。Deck 的 CPU（Zen 2 @ 2.4–3.5GHz）弱于测试机，实际可能更慢。这仍是「可接受」范围内（同类播放器通常 1–3 秒），但送审前建议在 Deck 上量一次 |
| 大屏可读性（10-foot UI） | ✅ 已对齐；最小字号 12.5px（Deck 1280×800 下可读） |
| 崩溃上报 | ✅ 本地日志 + 崩溃处理器（落盘到配置目录），无远端上报 |

### 不需要做

- 云存档 / 成就：未接入 SDK，不勾选即可
- 反作弊：不涉及

### Steam 创意工坊：能力存在，但**不需要在后台启用**

这里原来写着「创意工坊：不涉及」，是错的 —— 代码里有完整的创意工坊支持：
路径探测、订阅目录加载、插件管理页的入口（`PluginSourceType::Workshop`）。

但**当前实现不依赖 Steamworks 后台配置**，这是关键区别：

| 做法 | 是否需要后台启用 | 本项目 |
| :--- | :--- | :--- |
| 集成 `ISteamUGC` API（列出订阅、下载、上传） | **需要**：Steamworks 后台「工作坊」页配置每用户字节配额、文件数上限，然后发布 | ❌ 未使用 |
| 直接读 `steamapps/workshop/content/<appid>/<itemid>/` | 不需要 | ✅ 当前实现 |

也就是说：用户**订阅**了创意工坊物品，Steam 客户端会把它下载到上面那个目录，
程序扫描该目录并加载其中的 `manifest.json` 插件。

**结论（2026-12-27 细化）**：只读取已经下载到本地的目录，**不依赖后台/ISteamUGC 也能运行**；
但要想让玩家能真正在 Steam 创意工坊订阅/下载本产品的条目，仍需要在 Steamworks 后台启用
Workshop、发布内容（可用 ISteamUGC 或单独上传工具）并准备 UGC 审核方案。因此——
**取消声明 Workshop 不影响首发**；如果商店页声明支持 Workshop，则必须完成后台配置与审核检查。

**如果要加「在游戏内上传/浏览创意工坊」或在商店页声明 Workshop**，就必须：
1. 在 Steamworks 后台启用工作坊并设置配额
2. 集成 `ISteamUGC`（或改用 SteamCMD 发布流程）
3. 重新过一遍构建审核

参考：[Steam 创意工坊](https://partner.steamgames.com/doc/features/workshop)、
[实现指南](https://partner.steamgames.com/doc/features/workshop/implementation)

---

## 隐私与数据收集

> **2026-12-27 更正**：官方当前的 Content Survey 页面只有 **General Content /
> Mature Content / Generative AI** 三部分，并没有单独的「隐私/数据收集」章节；
> 此前的标题把它写成「内容调查问卷必填项」不准确。Steam Distribution Agreement
> 与 Steam Privacy Policy 仍适用；如产品收集数据/后台 checklist 出现隐私政策字段，
> 应如实披露。以下内容基于**实测的代码行为**，可作为商店隐私说明与回答审核提问的依据，
> 不是猜测。

### 结论：本产品不收集、不上报任何用户数据

全仓库检索外部 URL，只有三类，**没有一处是分析/上报端点**：

```bash
grep -rn "https\?://" src/ --include=*.cpp | grep -vE "w3\.org|xmlns"
# → 只有测试占位符（192.168.x.x）与注释里的参考链接
```

| 功能 | 联网行为 | 是否回传开发者 |
| :--- | :--- | :--- |
| 程序本体 | 不联网 | — |
| 局域网 WebPortal | 绑定 `INADDR_ANY`（局域网可访问），供手机遥控/传插件/浏览媒体库与控制播放。**每进程随机 128 位令牌，`/api/*` 全部校验**，见下 | ❌ |
| WebDAV / 网络存储 | 连**用户自己填**的地址；**HTTPS 默认校验证书**（自签名需用户显式勾选才放行） | ❌ |
| JS 插件 | 连插件声明的地址（已限制 http/https） | ❌ |
| 刮削元数据 | 用户配置的源 | ❌ |
| 崩溃处理 | 写本地 `~/.config/yiufplayer/yiufplayer.log`（URL 里的账号密码与 query 密钥均已脱敏） | ❌ |

**没有崩溃上报、没有统计、没有账号体系。**

### 逐个确认每个出站请求的 URL 来源

「没有硬编码端点」还不够 —— 要确认**每个** `CURLOPT_URL` 的取值来自
用户配置而不是代码常量。三个文件共 5 处，全部核实：

| 文件:行 | URL 来源 |
| :--- | :--- |
| `webdav_client.cpp:189` | `source.url` —— 用户在网络存储里填的地址 |
| `js_runtime.cpp:190` | `url` —— 插件代码传入（已限制 http/https 前缀） |
| `plugin_manager.cpp:120` | `url` —— 插件清单里声明的地址 |

代码里唯一的内置 URL 是 `qrcodegen.cpp:5` 的版权注释
（`https://www.nayuki.io/...`），不参与任何请求。

JS 沙箱的三项防护也已确认仍在位（`AGENTS.md` 陷阱 32 记录过它们
曾经「看着有、其实没有」）：

- `JS_SetMaxStackSize(rt_, JS_DEFAULT_STACK_SIZE)` —— 栈上限恢复为默认值
  （曾经传 0 等于关掉保护，深递归直接段错误）
- `op_start_time_ + timeout_seconds_` 的中断回调 —— 执行超时真的生效
  （曾经恒 `return 0`，`while(true){}` 永久挂死）
- `host.http` 只接受 `http://` / `https://` 前缀
  （曾经可以用 `file:///etc/passwd` 读本地文件）

### 商店页/审核问答建议（如被问到）

| 问题 | 如实填写 |
| :--- | :--- |
| 是否收集个人身份信息 | 否 |
| 是否收集使用数据/遥测 | 否 |
| 是否需要联网 | 否（基本功能离线可用；网络存储与在线源需联网） |
| 是否包含用户生成内容 | 是（第三方 JS 插件，由用户自行安装） |

如果平台/审核问卷问到「用户生成内容」或在线功能，应如实说明：插件系统允许
用户自行安装任意 JS 插件，这属于 UGC 范畴；不要隐瞒，否则会产生「回答与实际不符」的风险。

### 上线前确认结果

| 项 | 状态 |
| :--- | :--- |
| WebPortal 鉴权 | ✅ 每进程随机 128 位令牌，`/api/*` 全部校验（含新增的媒体库/播放控制/配置接口） |
| WebPortal 监听地址 | ✅ 绑 `INADDR_ANY`（局域网多网卡需要）；**鉴权已实测生效**，见下 |
| 插件网络白名单 | ✅ 只允许 `http://` / `https://`（AGENTS.md 陷阱 32） |
| CORS | ✅ 已去掉通配，只允许同源 |

监听地址保持 `INADDR_ANY` 是有意选择：用户可能通过有线/无线/扩展坞
等多种网卡访问，绑单一地址会让门户时灵时不灵。安全边界由令牌承担。

---

## 七、接入 Steamworks SDK 的取舍

**官方口径（2026-12-27 核对）**：
- SDK **仅上传内容时必须**（使用 SDK 自带的 steamcmd/ContentBuilder 上传 depot/build），
  其余 SDK 功能全部可选；不链接 `libsteam_api` 也能在 Steam 上发行和运行。
- **Steam Overlay 会自动注入**通过 Steam 启动的程序，不需要为 Overlay 集成 API；
  但 **Software app 类型默认禁用 Overlay**，需要到 App Admin → Installation →
  General Installation 勾选 `Enable Steam Overlay for Application` 并发布。
- 集成 SDK 的额外能力：ISteamUserStats 成就、Steam Cloud、Steam Input API、
  ISteamUGC（Workshop 上传/浏览/订阅管理）、程序化激活 Overlay、读取用户语言/Steam ID 等。

**好处**：
- 可扩展成就/云存档/Steam Input API/Workshop 上传
- 可以读用户语言、Steam ID
- 可程序化调用 Overlay 入口

**代价**：
- 需要引入 `libsteam_api.so`（Steam 允许再分发）
- 需要处理「Steam 未运行时优雅降级」
- 增加构建依赖与测试面

**建议**：**首发先不接运行时 SDK**（只使用 steamcmd 上传工具）。
当前目标是把产品本身做对、过审；Overlay 若需要，优先在后台勾选启用并实测，
无需为 Overlay 先集成 SDK。等上架后再作为一次更新加入成就/云存档/Steam Input API 等。

---

## 八、行动顺序

1. **先把 UI 改到能拿得出手**（正在做）
2. **在 Deck 上用 Steam 启动实测**（已有的包已能用 Steam 快捷方式启动）
3. **拍 5 张以上 1920×1080 截图**（含播放画面）
4. **做宣传图**（用 nano banana 3 生成底图 + 叠加 logo 与产品名）
5. **注册 Steamworks 合作伙伴**（$100 押金，需身份与税务信息）
6. **填商店页 + 内容调查**，提交商店页审核
7. **上传 depot**，跑满 5 分钟，提交构建审核
8. 两个审核都过 → 设定发行日期

> 完整步骤、官方链接与逐项材料状态见 [`STEAM-STORE-CHECKLIST.md`](STEAM-STORE-CHECKLIST.md)。
> 特别提醒：真实 AppID/DepotID 仍为占位（代码默认 `123456`，SteamPipe 模板
> `123456`/`123457`，待 owner 创建后替换；不要沿用旧默认 `3290940`）。新尺寸
> capsule/图标/截图与真实 gameplay trailer 已就绪，下一步是 owner 上传素材、
> 填写商店页/内容调查、创建 depot 并完成审核。

---

## 九、SteamPipe 上传配置（已准备）

代码在 `scripts/`：

| 文件 | 用途 |
| :--- | :--- |
| `app_build_template.vdf` | 应用构建模板（含 `<APPID>` / `<DEPOTID>` 占位符） |
| `depot_build_linux_template.vdf` | depot 内容定义与排除规则 |
| `prepare-steampipe.py` | 从发行包组装 depot 内容 + 填真实 ID + 检查启动条件 |

### 用法

```bash
# 1. 组装内容并检查（不连 Steam，可离线）
python3 scripts/prepare-steampipe.py \
    --package dist/yiufplayer-steamos-x86_64-20261216

# 2. 拿到真实 ID 后生成上传配置
python3 scripts/prepare-steampipe.py \
    --package dist/yiufplayer-steamos-x86_64-20261216 \
    --appid <真实AppID> --depotid <真实DepotID>

# 3. 上传
steamcmd +login <账号> +run_build steampipe/scripts/app_build.vdf +quit
```

### 上传前的自动检查

脚本会验证三件事，任一不满足就退出码 1，避免传上「装了也用不了」的包：

1. `yiufplayer` 可执行文件存在
2. `run.sh` 有可执行权限**且**设置了 `LD_LIBRARY_PATH`
   （从 Steam 启动时工作目录不可控，缺这个会找不到 libmpv）
3. `resources/` 与 `lib/` 非空，且 `resources/font/` 里有 `.ttf`
   （缺字体则界面一个文字都不显示）

**三项检查都做过反向验证**：分别去掉可执行位、删 `lib/`、删字体目录，
都能被正确捕获。

### 会被排除的文件

`README.txt`、`add_to_steam.py`、`muvik`（旧名兼容软链）、
`config/`、`thumbnails/`、`*.log`、`*.dat`、`.DS_Store`、`._*`

排除 `config/` `*.dat` `*.log` 不只是体积问题：开发者本机跑过之后包内会有
播放历史与日志，上传上去等于分发给所有用户。

### 当前 depot 构成

```
lib/             356 项（184 个文件 + 172 个符号链接）  213 MB
resources/        59 个文件                              17 MB
yiufplayer                                              7.6 MB
run.sh                                                   ~0 MB
```

> 第 233 轮从 tar 包重新实测（按成员 size 求和）：
> `lib/` 212.8 MB（356 项 = 184 文件 + 172 符号链接）、
> `resources/` **16.5 MB / 59 个文件**、`yiufplayer` 7.62 MB，
> 合计 237.1 MB。此前 `resources/` 写「60 个文件 / 0.6 MB」——
> **文件数差 1、体积差 27 倍**（0.6 MB 只是 xml/i18n/icon 那些小文件，
> 漏算了占 16 MB 的字体 `font.ttf` / `font-bold.ttf` / `switch_font.ttf`）。

总计约 238 MB。Steam 对 depot 无体积上限，这个量级正常
（Steam Linux Runtime 提供 glibc/ALSA/Vulkan，但**不含 libmpv 与 FFmpeg**，
所以这部分必须自带）。


---

## Deck 实机验证记录（2026-12-13）

Steam 商店对非 Steam 游戏有一项硬性要求：**必须能通过 Steam 启动并正常运行**。
以下记录来自 Steam 自己的日志与程序日志，不是推断。

> ⚠️ **这是「非 Steam 快捷方式」的启动证据，不等于「上传 depot 后的 Steam 启动」。**
>
> 证据里的 AppID 是 **`3314141806`**；它是 `add_to_steam.py`
> 用 `crc32(exe 路径 + 应用名) | 0x80000000` **算出来的非 Steam 快捷方式 ID**，
> 不是 Steamworks 分配的 AppID。**仓库代码/文档里此前默认的 `3290940` 也不是本产品的
> 有效 AppID**：2026-12-27 经公开 Steam 商店 API 查询，该 ID 已属于另一款产品的 DLC；
> 现已替换为醒目占位符 `123456`（SteamPipe 模板 `123456`/`123457`）。
> 真实 AppID 需 owner 在 Steamworks 创建/核实后分配并替换仓库中的默认值；
> 在该 ID 确认前不要上传 depot 或沿用 `3290940`。
>
> 也就是说：这次验证证明的是「**通过 Steam 的快捷方式能启动、手柄能输入、
> 能正常退出**」，**没有**证明「从 Steam 库点开始游戏、用真实 depot 安装的包能跑」。
> 后者仍是**阻塞项**（见上表「通过 Steam 启动跑满 5 分钟 ❌」——
> 那一条要求的是 Steam 统计到的游玩时长，快捷方式产生的时长能否计入，
> 需要实机确认）。
>
> 第 169 轮核对出这一点：此前把两者混为一谈，会让读者以为
> 「Steam 启动」这一条已经验过了。

> ⚠️ **这份记录对应的是 2026-12-13 的构建。**
> 此后又有 61 个提交（A-B 循环、睡眠定时、字幕样式、设置持久化、
> 插件加载日志、DLC 路径修正等）。这些改动没有平台专属分支，
> 理论上不影响 Deck，但**「理论上」不等于验证过**。
>
> 送审前必须在 Deck 上重跑一次本节的全部项目，并把构建哈希记在这里。
>
> 当前状态：**待重测**（实机暂时不可达）。

### Steam 侧（`~/.steam/steam/logs/console_log.txt`）

```
16:35:15  GameAction [AppID 3314141806] : LaunchApp changed task to Completed
16:35:15  Game process added : AppID 3314141806 "...steam-launch-wrapper..."
16:37:35  Game process removed: AppID 3314141806
```

- AppID 是**完整 32 位无符号值** `3314141806`（早期日志里显示的
  `9030254` 是低 24 位，只用于界面展示，不影响启动）
- `LaunchApp ... Completed` 表示 Steam 认为启动成功
- `Game process added/removed` 是 Steam 统计游戏时长的依据

### 程序侧（`~/.config/yiufplayer/yiufplayer.log`）

| 项 | 实测值 |
| :--- | :--- |
| 单次连续运行 | **71 分钟**（无崩溃、无自动退出） |
| 内存 | 152 MB，20 秒间隔采样 3 次**零增长** |
| CPU | 12.6%（空闲界面） |
| 手柄输入 | `buttons mask` 日志确认按键正确到达（L1/B/A/方向键全部对得上） |
| 正常退出 | 收到 SIGTERM → `===== 正常退出 =====` 写入成功，无 core dump |

### 修复前的状态（对照）

| 项 | 修复前 | 修复后 |
| :--- | :--- | :--- |
| 窗口焦点属性 | `focused=0`（gamescope 下恒为 0） | 已不受影响（手柄不依赖焦点） |
| 手柄输入 | 被焦点门禁整体丢弃，完全无响应 | 全部正常 |
| 退出 | 每次 `free(): corrupted ...` + core dump | 干净退出（退出码 0） |
| 正常关闭标记 | 从未写入过 | 每次退出都写入 |

### 仍需人工确认的

- 长时间播放视频（>30 分钟）的观感与音画同步 —— 需要人看
- TrimUI 真机 —— 无设备


---

## 商店分类（非游戏软件的限制）

**这是能不能上架的前置条件，不是体验优化。**

Valve 对非游戏软件**只接受固定分类**，没有「Utilities」「桌面工具」这类。
来源：[Steamworks onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)：
> Non-game software "may be accepted" only in these categories:
> Animation & Modeling; **Audio/Video Production**; Design & Illustration;
> Photo Editing; Educational & Tutorials; Finance & Accounting;
> Player Tools; SteamVR Tools (Drivers, Overlays, Utilities)

### 选 `Audio/Video Production`

理由：
- Yiuf Player 的核心是**播放音视频**，不是制作。这个分类下 Steam
  已有多款播放器与转码工具（如 VLC 同类的桌面播放器）
- `Player Tools` 指的是「给游戏玩家用的工具」（帧率监控、录屏、
  输入映射），语义上不符
- 分类只影响商店浏览归类，不影响审核通过率 —— 但**分类不合适会
  被要求改**，改分类要重新走审核

### 不要填成

| 错误做法 | 后果 |
| :--- | :--- |
| `Utilities` / `桌面工具` | 不在允许列表内，直接不符合上架条件 |
| `Video Production`（自创名字） | Steam 后台是固定下拉选项，没有这个值 |

### 与 Linux 桌面分类的区别

`flatpak/org.muvik.Muvik.desktop` 里的 `Categories=AudioVideo;Video;Player;`
是 **freedesktop 规范**的桌面菜单分类，与 Steam 商店分类完全无关。
两者都需要，但改一个不会影响另一个。



---

## Steam Deck 兼容性评级

> **2026-12-27 重要更正**：官方 [Steam Deck and Steam Machine Compatibility Review](https://partner.steamgames.com/doc/steamhardware/compat)
> 的 FAQ 明确写道：**目前此兼容性审查只适用于 games；其他 app 类型（Demos、DLC、tools、
> soundtracks 等）没有常规审查流程（例外情况除外）**。Yiuf Player 是 Audio/Video Production
> 非游戏软件，因此**不能假设会拿到 Deck Verified 徽章，也不能对外宣称已通过**。
> 下表仍是很好的自查目标（也是 Valve 审查游戏时的标准），但实际结果以 Valve 判定为准；
> 目前也没有 Steam Deck 真机，无法完成实机验证。

Valve 会用四项标准逐项检查（Deck 与 Steam Machine 共用大部分标准），全部通过才有 **Verified** 徽章。
来源：[Steam Deck 兼容性审核](https://partner.steamgames.com/doc/steamhardware/compat)

| 维度 | 要求 | 本项目情况 |
| :--- | :--- | :--- |
| 输入 | 完整手柄支持、按键图标正确、需要时自动弹屏幕键盘 | ✅ 见下 |
| 显示 | 默认分辨率可读、文字清晰 | ✅ 1280×800 原生 |
| 无缝性 | 无兼容性警告、行为与 PC 一致 | ✅ 原生 Linux 二进制，不经 Proton |
| 系统支持 | 依赖在 SteamOS 上可用 | ✅ 全部随包分发 |

### 输入（实测证据）

Deck 实机日志确认手柄被识别并可用：

```
[INPUT] window focused=0 joysticks=1
[INPUT] slot 0 = Microsoft X-Box 360 pad
[INPUT] buttons mask=0x00000001
```

- 四个标签页 L1/R1 切换，START 打开设置
- 列表方向键导航，A 确认，B 返回
- 播放页：A 播放/暂停、LB/RB 快退快进、LT/RT 音量、↑ 播放列表
- 剧集页 X 播放，文件选择器全程手柄可达
- 文本输入走自建软键盘（14 处调用），不依赖系统 IME

**注意 `focused=0`**：gamescope 下 GLFW 恒报未聚焦。早期输入层据此早退，
导致手柄完全无响应。已改成「手柄不看焦点门禁、键盘才看」，
见 `external/borealis/PATCHES.md` 修改 19。

### 显示

- 原生 1280×800，无缩放模糊
- 布局用逻辑像素（contentWidth=1280），整体等比缩放，
  640×360 ~ 1920×1080 均验证过
- **界面字号**是固定逻辑像素 × 窗口缩放：最小 `caption()` = **12.5px**（见 `include/ui/design.hpp`），随窗口等比缩放
- **字幕字号**才按屏高比例计算：屏高 5.5%，clamp 在 18~96px（见 `src/utils/subtitle_style.cpp` 的 `computeFontSize`）

### 无缝性

- **原生 ELF，不经过 Proton** —— 天然避开 Proton 相关的不兼容项
- 无兼容性警告弹窗
- 依赖全部随包（`lib/` 下 356 个文件），不依赖系统装 mpv

### 系统支持

SteamOS 是不可变系统，`/usr` 每次更新会重置。因此：

- libmpv / FFmpeg (213MB) 随包分发
- 只用系统自带的 glibc / libGL / ALSA / X11（自带会 ABI 冲突）
- 实测 glibc 下限 2.36，SteamOS 3.x 满足

### 尚未验证的

| 项 | 缺什么 |
| :--- | :--- |
| Valve 官方评级 | 需要先提交商店页，由 Valve 实测后给徽章 |
| Steam Overlay 弹出 | 需要在 Deck 上按 Steam 键实测（无实机连接） |
| **内存安全检查** | 见下，**单元测试层已覆盖并进 CI；主程序层仍是空白** |

#### 内存安全检查的两层覆盖

**第一层：单元测试（已覆盖，且进 CI）**

     MUVIK_TEST_SANITIZE=1 ./tests/run_tests.sh

全部单元测试套件在 ASan + UBSan 下编译运行（套件数以 `./tests/run_tests.sh`
输出为准；当前 35 套）。实测 macOS 与 Linux 双平台通过、零 sanitizer 报告。

这一层不依赖 GUI，因此在 `build.yml` 与 `release.yml` 里都能跑：

    env:
      MUVIK_TEST_SANITIZE: "1"
      ASAN_OPTIONS: "detect_leaks=0:abort_on_error=1"
      UBSAN_OPTIONS: "print_stacktrace=1:halt_on_error=1"

（`detect_leaks=0`：CI 上第三方库的全局缓存会频繁误报，与功能无关。）

`verify_ui --only asan` 里也加了这两项检查，放在主程序 ASan 段的
**早退之前** —— 它不该因为 `build-asan/` 过期而被一起跳过。

**第二层：主程序完整流程（本机 macOS 已覆盖）**

`verify_ui --only asan` 的主程序段需要 `build-asan/` 下的 GUI 二进制；
若二进制比源码旧，整组会明确早退并报告「跳过」，不会伪造成通过。
历史上 macOS 因 Xcode 许可/构建缺失导致该段长期跳过；2026-12-27 已重建
`build-asan/` 并实测 **13 项全通过**（单元测试 ASan + 启动/四标签页/插件页/
视频/字幕/音频/手势与退出清理均无 sanitizer 报告），与全量 `verify_ui`
（487 项，1 项可选长时跳过）的当前验证基线一致。

**历史缺口与当前限制（保留说明）**：过去 macOS 因未同意 Xcode 许可
（需要同意 Xcode 许可）无法构建 `build-asan/`；Linux 容器里则存在
**ASan 与软件 OpenGL 的兼容问题**（Xvfb 下 ASan 主程序启动异常，且没有 ASan 报告）。
2026-12-27 本机 macOS 已重建 `build-asan/` 并实测 13 项全通过；但 Linux 侧 GUI ASan
仍需在带真实 GPU 的 Linux 主机/Deck 上补测。详细记录见
[`HANDOVER.md`](HANDOVER.md) 与 [`STEAM-STORE-CHECKLIST.md`](STEAM-STORE-CHECKLIST.md)。

### Overlay 兼容性：静态检查已做的部分

Overlay 是 Steam 在进程内注入绘图层，对窗口模式敏感。三项配置逐个查过：

**① `GLFW_AUTO_ICONIFY = 0`**（`glfw_video.cpp:246`）

Overlay 弹出会让窗口失去焦点。默认行为是自动最小化 —— 那样播放器
会整个消失、视频中断。设为 0 后失焦时不最小化，符合 Overlay 要求。

**② `GLFW_SOFT_FULLSCREEN = 1`**（`glfw_video.cpp:257`，**可运行时关闭**）

> 行号此前写成 244/245，实际是 246/257（第 166 轮核对）。
> 且当时漏了一个关键事实：**这个开关有环境变量**，见下。

borealis 的定制 GLFW 分支实现了这个 hint。X11 下的效果
（`x11_window.c:368`）：

```c
const unsigned long value = _glfw.hints.window.softFullscreen ? 2 : 1;
XChangeProperty(..., _glfw.x11.NET_WM_BYPASS_COMPOSITOR, ...);
```

`NET_WM_BYPASS_COMPOSITOR = 2` —— 即「direct scanout」。
省资源，但**理论上可能影响 overlay 叠加**。这是需要实测的点。

**③ 命令行参数宽松**（`main.cpp:53`）

```cpp
if (!arg.empty() && arg[0] != '-') {
    if (std::filesystem::is_regular_file(arg, ec)) { ... }
}
```

只有**真实存在的文件**才被当作启动文件，其余参数忽略。
Steam 启动选项里加的 `-something` 或 `%command%` 残留不会让程序报错退出。

### 唯一还需要实机验证的

`NET_WM_BYPASS_COMPOSITOR = 2` 在 SteamOS 的 gamescope 下是否
阻止 Overlay 叠加。若会，把 `softFullscreen` 关掉即可（改成值 1），
代价是多一次合成开销。

**无法在本机验证**：macOS 走 cocoa 分支，X11 那条代码路径根本不执行。
只能在 Deck 上按 Steam 键看是否弹出。

**好在不用重新编译、也不用改代码** —— 已实现运行时开关
（`glfw_video.cpp:255`）：

    MUVIK_NO_SOFT_FULLSCREEN=1

在 Steam 启动选项里填 `MUVIK_NO_SOFT_FULLSCREEN=1 %command%`，
若 Overlay 仍不弹再考虑其它原因；弹了则说明是 direct scanout 所致。
（此前这里写「把 `softFullscreen` 关掉即可（改成值 1）」，暗示要改代码 ——
实际有现成开关，第 166 轮更正。）

| OLED 型号 | 无设备 |

徽章最终由 Valve 判定。上面的自查是为了**送审前先解决已知问题**，
不是承诺一定能拿 Verified。



---

## 启动耗时（实测）

程序现在会自己打这一行，可直接读到数字：

```
[启动] 从进程启动到首帧: 349 ms
```

测法：`MUVIK_FRAMEGRAB_AT_MS=1` 让程序在首帧后立刻退出，
从日志里读那一行。`main()` 开头记 `steady_clock` 起点，
`frame_index == 1` 时打印。

实测数据（macOS arm64 / Release 构建）：

| 场景 | 耗时 |
| :--- | :--- |
| 首次启动（无配置目录） | 349 ms |
| 已有配置 | 346 / 349 ms |
| 带媒体库（含扫描） | 306 ms |

三点说明：

- **不含**媒体库扫描完成的时间 —— 首帧出来后列表才逐步填充，
  这符合「先给界面、再给数据」的设计
- Deck 上的数字会不同（AMD + gamescope + 冷启动 depot），
  本次没有实机可测，**不要把这个数字当成 Deck 的启动时间**
- 加这个测量本身是为了让「启动慢不慢」有可对比的基线，
  而不是凭感觉判断



---

## WebPortal 鉴权：实测记录

Portal 会对局域网提供插件配置读写、按键注入、插件安装、媒体库浏览搜索与
播放控制这些能力，所以「能不能被随便访问」是必须确认的问题，不能只看代码里有没有校验。

实测（2026-12-14）：

```bash
MUVIK_PORTAL=1 ./build/yiufplayer     # 监听 8888

curl -s -o /dev/null -w "%{http_code}" http://127.0.0.1:8888/api/plugins
# → 401   无令牌
curl -s -o /dev/null -w "%{http_code}" \
     -H "X-Auth-Token: wrong" http://127.0.0.1:8888/api/plugins
# → 401   令牌错误
```

两种未授权访问都被拒绝。新增的 `/api/library`、`/api/play`、
`/api/playback/control`、`/api/config` 走同一套 `checkAuth`（无令牌同样 401，
`verify_ui --only portal` 实测）。令牌是每进程随机生成的 128 位值，
在 Portal 启动时打印，**并写进二维码链接（`?token=`）**，只在本次进程
生命周期内有效。

> 第 202 轮核对：此前二维码用的是**不带 token** 的 URL
> （`getPortalUrlWithToken()` 定义了但从未被调用）。扫码进去首页
> 能开（免鉴权），但所有 `/api/*` 返回 401，页面提示「请重新扫描
> 二维码（地址里需带 token 参数）」—— 是个死循环。已修。
>
> `verify_ui --only network` 现在会实测：无令牌 401、带令牌 200。

### 为什么仍然绑 INADDR_ANY

因为要支持多网卡机器（有线 + Wi-Fi 同时在线时，手机可能从任一网段来）。
绑到单一网卡会导致「同一 Wi-Fi 却连不上」。鉴权到位后，
监听所有网卡不构成可被利用的漏洞 —— 没有令牌就什么都做不了。

这一点在 Valve 的内容调查里不涉及（它不是收集数据，是本地服务），
但如果审核问起「程序是否在网络上暴露服务」，答案是：
**仅局域网、仅本进程生命周期、且必须持有随机令牌**。
