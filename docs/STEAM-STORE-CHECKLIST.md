# Steam 商店上架材料清单与缺口分析（deck-player）

> 调研日期：**2026-12-27**（所有“官方原文”均在北京时间 2026-12-27 从
> partner.steamgames.com / store.steampowered.com 官方页面核对；链接见文末）。
> 仓库基线：`a0efd25` 时本次只做调研与文档；同日后继续完成了仓库内**不需要 owner
> 本人操作**的上架准备（素材补齐/重做、真实 gameplay trailer、GPL 源码声明、
> owner 占位模板与内容调查草稿）；仍未登录 Steamworks、不购买/提交任何资料、
> 不上传素材、不跑 GPT UI 评审；Windows 未重编，旧 git 历史不清理。
> 官方页面会更新；执行时以 Steamworks 后台 checklist 与最新官方文档为准。
> 本文不是法律/税务意见，身份、税务、银行与定价决策请 owner 咨询专业人士。

---

## 0. 先看结论：仓库已备好什么、还缺什么

> **2026-12-27 后续更新**：仓库内不需要 owner 本人操作的事项已完成，详见 §0.1。
> 下面只保留真正的阻塞项；已修复项标注 ✅ 以便核对。

| # | 事项 | 影响 | 谁负责 | 状态 |
| :--- | :--- | :--- | :--- | :--- |
| 1 | **没有可用的真实 AppID / DepotID**：代码默认值已改为醒目占位符 `123456`（SteamPipe 模板 `123456`/`123457`）；旧默认 `3290940` 经公开 Steam 商店 API 查询属于另一款产品的 DLC，已替换并禁止再用 | 无法创建构建、上传 depot、配置商店页；Workshop 路径在替换前使用占位值 | owner（创建/确认真实 ID）+ 后续 agent 替换占位符 | **P0（owner）** |
| 2 | **Steam Direct 费用、身份/税务/银行与 21 天等待期尚未开始** | 未完成 onboarding 不能发布；付费后还要等 21 天才能 release | owner | **P0** |
| 3 | 商店 capsule 旧尺寸、缺 Library Header / App Icon / Library Logo 短名 | ~~后台必填项无法通过~~ | ~~制作~~ | ✅ **已解决（仓库）**：9 张 capsule/背景资产 + 2 图标 + 12 张截图已重做/补齐，`check_store_assets.py` 通过；后台上传待 owner |
| 4 | 宣传片是截图推近幻灯片，不是真实 gameplay | ~~review 可能要求重录~~ | ~~制作~~ | ✅ **已解决（仓库）**：真实运行程序录制 50.5s / 1920×1080 / 30fps / 6676 Kbps / H.264 + AAC 48kHz stereo；后台上传并标 Gameplay 待 owner |
| 5 | 商店文案曾把 Windows 写进系统需求 | 商店平台须与实际 depot 匹配 | 文档已修正；owner 确认不发布 Windows depot | ✅ **已修正**：中英文商店描述与系统需求仅 Linux/SteamOS；Windows 段标为内部参考、不入 Steam 字段；Windows 未重编 |
| 6 | 内容调查问卷 / IARC、定价、商店页审核、Coming Soon、构建审核与“Steam 启动 ≥5 分钟”未做 | 硬性流程项，未完成不能发布 | owner（Steamworks 后台操作） | **P0（owner）**；内容调查/IARC 草稿见 [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md) |
| 7 | **无 Steam Deck 真机**；官方 FAQ：Steam Deck / Steam Machine 兼容性审查目前只面向 games | 不能声称/期待 Deck Verified 徽章；需真机或等效环境验证 | owner 提供设备或接受无徽章 | 重要限制 |
| 8 | Steam depot 里缺项目源码链接（README.txt 被排除） | ~~GPL 合规风险~~ | ~~脚本/公告改动~~ | ✅ **已解决（仓库）**：`THIRD-PARTY-NOTICES.md` 第 0 节含公开 repo URL，随包/depot 分发；`prepare-steampipe.py` 强制检查；owner 只需保持仓库公开 |

---

## 0.1 后续更新：仓库侧已完成事项与剩余 owner 事项（2026-12-27）

### 已完成（不需要 owner 本人操作）

- **商店素材补齐/重做**：`scripts/gen_store_assets.py` 按 2024-08 后官方规格重写并生成
  `docs/store-assets/capsules/` 9 个 PNG（Header 920×430、Small 462×174、Main 1232×706、
  Vertical 748×896、Library Capsule 600×900、Library Header 920×430、Library Hero 3840×1240
  无文字+中心安全区、Library Logo 1280×720 RGBA 完整 “Yiuf Player”、Page Background 1438×810）
  与 `docs/store-assets/icons/` 2 个图标（App Icon 184×184 JPG、Shortcut Icon 256×256 PNG）。
- **截图**：`scripts/gen_store_screenshots.py` 继续生成 12 张 1920×1080 截图（合成演示素材，
  无真实个人路径与版权素材）；06/09/10/11/12 为 Gameplay 候选；工坊演示 AppID 改为占位 `123456`。
- **真实 gameplay 预告片**：新增 `scripts/record_store_trailer.py`（`gen_store_trailer.py` 成为兼容
  入口），启动真实 `build/yiufplayer`，通过 `MUVIK_DEMO_TOUR=1` 注入真实手柄/键盘输入，走完
  浏览库→剧集详情→真实播放/字幕→暂停/恢复 OSD→快进→播放列表→音轨/字幕设置→搜索软键盘→设置；
  GL 帧缓冲经 `MUVIK_FRAMEGRAB_PIPE` 流入 ffmpeg 编码，叠加程序化环境音，输出
  `docs/store-assets/trailer/yiufplayer-trailer.mp4`（50.5s、1920×1080、30fps、6676 Kbps、
  H.264 + AAC 48kHz stereo）。`check_store_assets.py` 更新为新尺寸/图标/透明/安全区与真实画面抽帧检查。
- **GPL 源码声明**：`THIRD-PARTY-NOTICES.md` 第 0 节写明 Yiuf Player 自身 GPL-3.0 与公开源码地址
  `https://github.com/yiuf63/YiufPlayer`，并同步到 `steampipe/content/`；`prepare-steampipe.py`
  组装时强制检查源码地址与 `LICENSE`，同时拒绝明显占位 AppID/DepotID 生成上传配置。
- **AppID/DepotID 占位化**：`src/utils/app_paths.cpp` 默认 AppID 改为 `123456`（占位）；
  SteamPipe 模板保留 `123456`/`123457` 并有醒目注释；`docs/使用指南.md` 与测试已同步。
- **owner 材料/文档**：新增 [`STEAM-STORE-OWNER-TEMPLATE.md`](STEAM-STORE-OWNER-TEMPLATE.md)
  （support/developer/publisher/系统需求/素材上传/占位提示）与
  [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md)（Content Survey 三段 + IARC 草稿）；
  更新 `docs/store-assets/README.md`、`docs/STEAM-RELEASE-REQUIREMENTS.md` 与本文。

### 仍需 owner 本人完成（agent 不能代办/未提交）

- Steamworks 账号、NDA/Distribution Agreement、身份验证、Steam Direct $100 与 21 天等待期；
- 税务问卷（W-8BEN/TIN 等）、同名 USD SWIFT 银行账户（真实个人/主体资料不入库）；
- 创建/确认 app 与 depot，取得真实 AppID/DepotID 并替换仓库占位符；
- 后台填写 developer/publisher/support/EULA/隐私 URL、标签、系统需求（Linux）、定价与发售日；
- 上传新素材并设置截图分类（≥5 Gameplay，全部 All Ages）、trailer 分类（Gameplay）；
- 亲自完成并提交 Content Survey 三部分与 IARC 问卷；
- 上传 Linux build 到默认分支，通过 Steam 客户端安装并运行 ≥5 分钟，提交商店页/构建审核；
- 真机 Steam Deck/Steam Input 验证（无实机则不宣称 Deck Verified）；发布操作与后续运营。

---

---

## 1. 官方规则速查（2026-12-27 核对）

### 1.1 开店/资质：账号、Steam Direct 费用、身份、税务、银行

| 事项 | 官方规则（摘要） | 对本项目的含义 | 官方来源 |
| :--- | :--- | :--- | :--- |
| Steamworks 账号与协议 | 首次注册需完成电子文书：**NDA + Steam Distribution Agreement**；填写合法公司/个人身份、银行、税务信息，完成身份验证 | 需要 owner 本人登录 Steamworks 完成，无法代签/代付 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding) |
| Steam Direct 费用 | **$100 USD（或等值）每个新 app**；**不退款**，但在产品 Steam 商店/内购的 **Adjusted Gross Revenue 达到 $1,000.00 后的付款中可抵扣返还**（月度报告单列）；可在支持的国家用 Steam 支持的支付方式支付，**不能使用 Steam 钱包余额**；费用挂在付款人的 Steam 账号上，只有付款人可激活；已有 partner 内只有 Admin 权限者可购买 | 不是“$100 买游戏位”的一次性消费，是按新 app 收；app credit 只能付款人激活；需 owner 操作 | [Steam Direct Fee](https://partner.steamgames.com/doc/gettingstarted/appfee) |
| 费用税费/发票 | Valve 会按国家要求对 Direct Fee 收取 VAT/GST 等；发票开给付款时登录的**个人 Steam 账号**；不能给同一笔交易开双发票 | 若用公司报销，需咨询财务；发票主体是付款账号 | [Steam Direct Fee](https://partner.steamgames.com/doc/gettingstarted/appfee) |
| 身份/主体信息 | 必须填**法定姓名/法定实体名**，不能填别名、DBA/friendly name；个人/独资（Sole Proprietorship）填本人法定全名，且公司主体类型、银行、税务文件上的名称必须一致；不要使用非英语特殊字符（FAQ） | 中国大陆个人可以个人/独资身份 onboard；名称、银行账户、税务文件必须同名 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)、[FAQ](https://partner.steamgames.com/doc/gettingstarted/faq) |
| 身份验证 | 需要上传身份证明并做“手持证件自拍”：全脸、手与同一证件清晰可见；如证件无帽子/眼镜则自拍也不要遮挡；证件四角/边缘完整、清晰，JPEG/图片文件 | 需 owner 本人准备证件与自拍；不要上传/入库任何证件信息 | [Identification Documents](https://partner.steamgames.com/doc/gettingstarted/documents) |
| 银行账户 | 需要 routing number、账号、银行地址等；**账户持有人姓名必须与 onboarding 的法定名称一致**（个人账号也需同名）；没有可用银行账户需先开户 | 需可接收 **USD SWIFT 电汇**的账户（不一定本地币种）；账户名与法定名一致 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding) |
| 税务表（中国大陆个人通常为 W-8 系列/ W-8BEN 信息） | 税务问卷由第三方 **TaxIdentity（Lilaham）** 提供，约 **5–10 分钟**、不可中途保存；美国主体类似 W-9；非美国主体按税收协定需要 W-8（FAQ 明确提到 W-8BEN）；非美国主体申报税收协定优惠需要 **U.S. TIN 或 foreign TIN**；提交后第三方核验，FAQ 说通常 **2–7 个工作日**，Onboarding 页面说可能**最长 30 天**并可能补材料；核验完成前不能修改税务信息 | 中国大陆个人需准备 W-8BEN 信息、foreign TIN（或按税务顾问意见申请 TIN）；**提前 2–4 周启动**并预留补件时间；具体税率/身份资料请咨询税务顾问 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)、[Onboarding FAQ](https://partner.steamgames.com/doc/gettingstarted/faq)、[Tax FAQ](https://partner.steamgames.com/doc/finance/taxfaq) |
| 预扣税 | 对**美国来源收入**按税务问卷确定的税率预扣，**0%–30%**；未提供有效 TIN 且无税收协定优惠时可能按 **30%**；提供 TIN 后之前已预扣的税款不追溯退还 | 需税务顾问确认中美税收协定与预扣率；不要在仓库写个人 TIN/证件号 | [Tax FAQ](https://partner.steamgames.com/doc/finance/taxfaq) |
| 年度税务报表 | 非美国 W-8 主体一般收到 **1042-S**（美国来源收入与预扣），IRS 截止日前（通常 **3 月 15 日**前）提供；美国主体 1099-MISC（1 月 31 日前） | 保留年度报表；与本地报税衔接 | [Payments FAQ](https://partner.steamgames.com/doc/finance/payments_salesreporting/faq)、[Tax FAQ](https://partner.steamgames.com/doc/finance/taxfaq) |
| 收款门槛与周期 | 默认**最低 $100 才付款**（可设置 holding payment 阈值）；每月支付上月销售，**月底后 30 天/次月 30 日前**支付；美国 ACH，美国境外 **USD SWIFT**；**只付美元**；不支持分账到多账户；不处理 FFB/FFC；每月 15 日前改银行/阈值，否则可能延到下期；收款失败并入下月批次，不补发非周期付款 | 中国大陆个人需有接收 USD SWIFT 的银行账户；首笔 $100 以上才会打款；银行信息变更注意 15 日截止 | [Payments FAQ](https://partner.steamgames.com/doc/finance/payments_salesreporting/faq)、[Reporting & Payments](https://partner.steamgames.com/doc/finance/payments_salesreporting) |
| 平台代扣销售税/VAT | Steam 在适用国家代收代缴 VAT/GST/销售税（当前税率表包含 **中国 6% Inclusive**）；开发者按 Net Revenue（扣除退款/拒付/税后）× revenue share 结算，预扣税另计；开发者仍需对自身税务负责 | 定价时 Steam 会按本地规范含税/加税展示；具体中国税务义务咨询会计 | [Tax FAQ](https://partner.steamgames.com/doc/finance/taxfaq) |
| 21 天等待期 | 从**支付 app fee 起 21 天**后才能 release 该产品（让 Valve 核实身份/主体） | 付费越早越好；此 21 天与后续审核/Coming Soon 并行计算 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding) |
| 主体类型建议 | 官方 FAQ：是否设公司由自己决定，可咨询律师；合伙/公司需额外税务信息；个人可按 Sole Proprietorship | 中国大陆个人可先按个人/独资，若后续多产品/收入规模/责任隔离再评估公司；不要用真实个人资料做仓库示例 | [Onboarding FAQ](https://partner.steamgames.com/doc/gettingstarted/faq) |

> **中国大陆个人准备清单（按官方要求推导，非法律意见）**：Steam 账号与手机令牌、
> 法定姓名/身份证明与手持自拍、可接收 USD SWIFT 且同名银行账户、税务问卷所需的
> W-8BEN 信息与 foreign TIN、支持跨境收款的银行资料、$100 Direct Fee 支付方式（不能 Steam 钱包）、
> 税务/财务顾问；不要把这些真实资料写入仓库。
>
> 官方两处时间口径不完全一致：税务核验 FAQ 写 **2–7 个工作日**，Onboarding 写**可能最长 30 天**；
> 规划时按最长的 30 天预留。

### 1.2 商店页面素材（2026 官方尺寸，注意 2024-08 后已放大）

官方 2024-08 起启用更大 capsule 尺寸，**旧尺寸不再被接受**（[Graphical Assets - Overview](https://partner.steamgames.com/doc/store/assets)）：

| 资产 | 官方名称 | 必需 | 官方尺寸/格式 | 用途与要点 |
| :--- | :--- | :---: | :--- | :--- |
| 快捷方式图标 | Shortcut Icon | 是 | 256×256 或 512×512，ICO 或 PNG | 桌面快捷方式；提供 PNG 时 Valve 自动生成 .ico；若用于生成 App Icon，alpha 会被替换为纯黑 |
| 应用图标 | App Icon | 是 | 184×184 **JPG** | 库列表/聊天收藏/通知等紧凑位置；商店页在 Coming Soon/已发布后才正常显示 |
| 商店头图 | Header Capsule | 是 | 920×430 | 商店页顶部、推荐、Big Picture、每日特惠等 |
| 小图 | Small Capsule | 是 | 462×174 | 搜索/畅销榜/新品等列表；自动生成 120×45 与 184×69；小图也要能读清 logo |
| 主宣传图 | Main Capsule | 是 | 1232×706 | 商店首页 Main Capsule 轮播 |
| 竖版宣传图 | Vertical Capsule | 是 | 748×896 | 季节特卖首页、部分活动页 |
| 商店页背景 | Page Background | 否 | 1438×810 | 商店页背景，氛围图，不要抢内容；不传则 Valve 从最后一张截图生成 |
| 库竖图 | Library Capsule | 是 | 600×900 | Steam 库概览/收藏；可由 Valve 自动生成 300×450 |
| 库横图 | Library Header | 是 | 920×430 | Steam 客户端库内多处；不传则回退商店 Header Capsule |
| 库主视觉 | Library Hero | 是 | 3840×1240 **PNG** | 库详情页顶部；**不得含任何文字**；中心 **860×380** 为安全区，重要内容要在安全区内 |
| 库 Logo | Library Logo | 是 | 宽 1280px 和/或高 720px **PNG** | 叠在 Library Hero 上；**透明背景**，只放产品字标（可带 logomark），不得有其它文字 |
| 捆绑包头图 | Bundle Header | 仅建 bundle 时 | 707×232 | 套装详情页顶部；不建 bundle 可忽略 |
| 活动封面/头图 | Event Cover / Event Header | 发活动时 | 800×450 / 可选 1920×622 | 仅用于活动/公告；首发可不准备 |
| 截图 | Screenshots | 是 | **至少 5 张**；**最低 1920×1080，16:9** | 见下截图规则；可上传本地化版本（文件名语言后缀如 `foo_japanese.jpg`） |
| 预告片 | Trailers | 是 | 见下 | 至少一支；技术规格见下 |

**Graphical Asset Rules（2022-09-01 起，仍有效）**：

- 商店 capsule 基础图只允许：**产品 artwork + 产品名 + 官方副标题**；不得有评分、奖项、
  折扣/促销文案、行动号召（“立即预购/加入愿望单”）、宣传其它产品、其它杂项文字。
- 要放新内容文字必须走 **Artwork Overrides**（最长 14 天），且必须本地化到产品支持的语言。
- Library Capsule 必须含产品 logo（可含副标题，不得有其它文字）；Library Hero **不能有任何文字**；
  Library Logo 只放 logotype（可选 logomark），透明背景。
- 所有 capsule 必须包含可读的产品 logo/名称、尺寸准确、PG-13 适当内容。
- 名称必须与商店页一致；不要把占位名/代号留在图里。

**截图规则**（[Store Graphical Assets](https://partner.steamgames.com/doc/store/assets/standard)、
[Review Process](https://partner.steamgames.com/doc/store/review_process)、
[2026-11-03 更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745)）：

- **至少 5 张**；只展示产品实际界面/使用场景，不得用概念图、预渲染静帧、奖项、营销文案、
  文字说明；菜单/UI 只有在构成产品特色时才纳入 —— 播放器 UI 就是产品主体，可纳入，
  但**必须包含真实播放画面**，不能只有菜单。
- 2026-11 起截图可在后台选分类，**至少 5 张必须归类为 Gameplay**（会在商店以标签显示）；
  首批 5 张 gameplay 截图会用于商店其他位置；不能拿截图放营销文案。
- 默认不标记“适合所有年龄段”；发布前应把不含暴力/血腥/暗示性内容的截图标记为
  **至少 4 张适合所有年龄段**；有成熟内容时 review 文档要求至少 5 张 all-ages 才利于曝光。
- 不得有损坏、空白、重复截图；可上传本地化截图。
- 审查会检查截图与商店描述/实际构建一致。

**预告片规则**（[Trailers](https://partner.steamgames.com/doc/store/trailer)、
[Review Process](https://partner.steamgames.com/doc/store/review_process)）：

- **至少上传一支 trailer 是发版要求**；review_process 要求**至少一支标记为 Gameplay**，
  且“至少一支应展示真实 gameplay”；预告片按热度/可见性显示，前两支有效 trailer 会排在截图前。
- 技术规格：最高 **1920×1080**；**30/29.97 或 60/59.94 fps**；码率 **5,000+ Kbps**；
  容器 `.mov` / `.wmv` / `.mp4`；**H.264 视频 + AAC 音频**首选（其它可转码）；16:9 优先（4:3 也接受）；
  音频转码会降为普通 stereo；建议音频采样率 44 或 48 kHz；分辨率/采样率异常是转换失败常见原因。
- 官方没有写死最短/最长时长；强调前 **10 秒**抓住人、要考虑**客户可能无法听声音**也能理解；
  Steam 会从商店页第一支可见 trailer 自动截 **6 秒 microtrailer**（不可自定义），
  所以第一支/前几秒应展示核心使用画面，避免前几秒只有黑屏/logo/静态图。
- 转换期间**不能 release**；队列拥挤可能几小时；可上传自定义 poster，但必须是视频内一帧、
  1920×1080 JPG/PNG；可按语言/国家设置不同 trailer，Base 设为英文（若做多语言）。
- 官方有 Adobe Media Encoder 预设（H.264 20Mbps + AAC 192Kbps stereo）。

**文字描述规则**（[Written Description](https://partner.steamgames.com/doc/store/page/description)、
[Store Page](https://partner.steamgames.com/doc/store/page)、[Review Process](https://partner.steamgames.com/doc/store/review_process)）：

- **短描述（Short Description）**：纯文本、不要换行/列表等格式；不要写时间相关文案
  （“Now Available”“3 月 4 日上线”）；官方只说 **“a few hundred characters”**，没有公开精确上限；
  当前项目中文 93 字符、英文 256 字符，合规且留余量。
- **关于此软件（About This Software）**：可格式化、可嵌入图片/GIF（单图 <5MB，总截图/GIF **<15MB**）；
  不要放外部网站链接、二维码、隐含 URL；不要做仿 Steam UI 的图/按钮/价格；
  不要宣传其它 Steam 产品；不要放价格；不要用日期/时效文案；描述要与实际功能一致。
- Steam 以英语为默认且唯一 fallback：**必须有英文名称和英文文案**；支持的语言应提供对应本地化文案。
- **Support Info**：review checklist 需要客服联系邮箱/电话/网站；developer/publisher 名称需填写；
  EULA 如有应放在 Steamworks 的 EULA 专区，不要塞进 Legal Lines 或商店描述。
- **Tags**：发版前至少 **5 个标签**，建议最多 20 个；前 20 个用于商店曝光/推荐；用 Steamworks
  Tag Wizard，发布标签是单独操作；非游戏应用也可通过标签界面设置（[Steam Tags](https://partner.steamgames.com/doc/store/tags)）。
- **分类**：非游戏软件只接受固定分类（见 §1.3）；本项目应选 **Audio/Video Production**。

### 1.3 内容合规：内容调查、AI 披露、年龄分级、隐私/数据

| 项目 | 当前官方要求（2026-12-27） | deck-player 怎么填/做 | 官方来源 |
| :--- | :--- | :--- | :--- |
| 内容调查问卷（Content Survey） | 三个部分**全部填完**才能提交审核：**1) General Content 2) Mature Content 3) Generative AI**；Valve 审核会对照问卷与实际 build/商店页；问卷不是违规内容的通行证 | 三部分都要 owner 在后台完成；见下 | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey) |
| General Content | 勾选产品可能出现的内容类型；完成后会**生成多个地区评级机构的分级**并在发布后显示在商店页；后续也可生成更多地区评级；已有官方评级可在 Ratings 区填 | 如实说明这是可播放用户自备媒体的播放器；无内置暴力/色情/恐怖内容；可播放用户文件这一点如实回答，不要为拿低分级隐瞒；生成德国等地区等级 | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey) |
| Mature Content | 必须披露 build 中上传的**所有**成人内容，即使玩家在游戏中无法访问/未展示；如实填写 | 仓库/发布包无内置成人内容 → 按实际无成人内容填写；如未来加内容源/插件生态导致风险，重新评估 | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey) |
| Generative AI | 分 **Pre-Generated**（开发期用 AI 生成并随产品分发、被玩家消费的内容，如美术/声音/叙事/本地化）与 **Live-Generated**（运行时由 AI 生成）；开发效率提升（用 AI 写代码等）**不在申报重点**；Live 需说明防止生成违法内容的 guardrails | 当前发布物不含 AI 生成内容：截图/视频由脚本抓帧与 ffmpeg 合成，capsule 由 PIL 绘制；`docs/design-refs/gemini-*` 仅是未分发的设计参考（有检查守护不入包/不入商店素材）。按实填“无 Pre-Generated / 无 Live-Generated”并确认 build 未混入 AI 素材；如果未来内置 AI 功能必须更新问卷 | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey) |
| IARC / 年龄分级 | 截至 2026-12-27 的官方 Content Survey 文档**没有把 IARC 列为独立的 Steam 必填流程**：Steam 通过内容调查生成地区评级（含德国）。德国自 **2024-11-15** 起缺少有效年龄评级会被隐藏；可直接从 USK 取得的官方评级可填入，但**不得把第三方商店通过 IARC 生成的 USK 评级填成 Steam 的 USK 评级**；Steam 可用自己的自评流程（基于内容调查）生成德国评级 | owner 填完 General Content 即可生成 Valve 评级；不要去买“IARC 证书”当作 Steam 必填；若 Valve 后台/审核明确要求其它评级，再按后台要求办 | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey)、[Germany Ratings](https://partner.steamgames.com/doc/gettingstarted/contentsurvey/germany) |
| 隐私 / 数据收集 | 当前官方 Content Survey 页面只有上述三部分，**没有单独的“隐私政策/数据收集”第四节**；Steam Distribution Agreement 与 Steam Privacy Policy 仍适用；如果产品收集数据，应按法律/审核要求如实披露；若后台 checklist 出现 Privacy Policy 字段，需要填写公开可访问的隐私说明 URL | 代码行为：无遥测、无崩溃上报、无账号体系、无硬编码外联；出站只来自用户配置的 WebDAV/网络源/插件；WebPortal 仅局域网、带随机令牌。商店描述已有隐私说明；**不要把旧文档里“内容调查问卷必填隐私问题”的说法当官方原文**；建议准备一份简短公开隐私说明备用；不要在仓库写个人联系方式（用占位/公开支持邮箱） | [Content Survey](https://partner.steamgames.com/doc/gettingstarted/contentsurvey)、[Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding) |
| 内容政策/允许的非游戏类别 | 不允许仇恨、违法、侵权、恶意软件、盗取信息、广告模式等；非游戏软件只有固定类别“may be accepted”：**Animation & Modeling；Audio/Video Production；Design & Illustration；Photo Editing；Educational & Tutorials；Finance & Accounting；Player Tools；SteamVR Tools (Drivers, Overlays, Utilities)** | 选 **Audio/Video Production**；不内置内容源、无 DRM 破解/解密；插件为可选 UGC（用户自行安装 JS 插件），要如实填写在线/UGC 相关问题；如果启用 Steam Workshop 需说明 UGC 审核方案 | [Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |
| 用户生成内容（UGC） | 插件系统属于 UGC：用户可安装任意 JS 插件；若在商店页声明 Steam Workshop，review checklist 会要求 Workshop title/header image 与**UGC 审核方案**；未声明 Workshop 不应在文案里承诺 Workshop 分发 | 当前代码支持扫描本地 Workshop 目录加载插件/主题，但**未接入 ISteamUGC，也未在 Steamworks 启用 Workshop**。首发可先不声明 Workshop（文案已改为“社区插件放入插件目录”），内容调查如实说明插件/UGC；若要真正用 Steam Workshop 分发，需 owner/后续启用后台并补上传/审核方案 | [Steam Workshop](https://partner.steamgames.com/doc/features/workshop)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |

### 1.4 发售流程、Playtest/Demo/Next Fest、构建与 SteamPipe

| 环节 | 官方规则（摘要） | 对本项目的动作 | 官方来源 |
| :--- | :--- | :--- | :--- |
| 商店页审核 | 完成 Store Presence checklist → “Mark as ready for review”；**建议至少提前 7 个工作日提交**；`release_process` 说通常 3–5 个工作日；Onboarding 页面说 1–5 天；2026-11 更新文章说 build review 通常 3–5 个工作日，当前积压时**最长约 12 个工作日**（不同页面口径不同，按 7 个工作日以上预留） | 预留至少 1–2 周缓冲，避免被退回后赶不上发售日 | [Review Process](https://partner.steamgames.com/doc/store/review_process)、[Release Process](https://partner.steamgames.com/doc/store/releasing)、[Onboarding](https://partner.steamgames.com/doc/gettingstarted/onboarding)、[2026-11 更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745) |
| 商店页 checklist | Basic Info（英文名、平台、支持语言、developer/publisher、support info、tags）；系统需求（每个支持平台的最低配置；推荐可选）；Controller Support Wizard；截图；capsules/library assets；Content Survey；planned release date；定价；至少一支 trailer；无 anti-cheat 时无需填；EULA 单独位置 | 逐项按本文 §2 准备；Support Info、developer/publisher 要 owner 提供 | [Review Process](https://partner.steamgames.com/doc/store/review_process) |
| Coming Soon | 新产品必须**公开发布 Coming Soon 页至少 2 周**才能 release；建议尽早公开收集愿望单；公开商店页同时启用 Community Hub 和 Wishlist；提交商店页审核也建议至少提前 7 个工作日；批准后还要点“Post as Coming Soon”才公开 | 商店页批准后立即设为 Coming Soon，并确保至少 14 天后才 release；愿望单不是硬门槛 | [Coming Soon](https://partner.steamgames.com/doc/store/coming_soon)、[Release Options](https://partner.steamgames.com/doc/store/types) |
| 发售日期 | 后台必须填一个**具体计划日期**；对玩家显示可选具体日期/月年/季度/年/Coming Soon；日期进入 upcoming 列表后按时间范围最后一天排序；在计划日期前 **2 周（14 天）内**不能再改日期（需联系 Valve）；官方不建议周末发售，但已审核可周末手动 release | owner 定目标日期并倒排 21 天、Coming Soon 14 天、审核 7+ 工作日；不要随意拖动 14 天内日期 | [Release Dates](https://partner.steamgames.com/doc/store/release_dates) |
| 构建审核清单 | 平台支持匹配（商店页每个平台都要有可运行 build + launch option）；定价审核；至少一支 trailer 可见且至少一支 gameplay；app 类型匹配；至少一个 depot、一个默认分支 build（review 审默认分支）；安装目录；公共可再发行组件（指定需要的或表明不需要）；depot languages；devcomp 与 store 包一致；所有 depot 挂到包；Workshop/Achievements/Steam Input API 仅声明时检查；**通过 Steam 启动并运行至少 5 分钟**（任何人的时长有效，必须在过去 7 天内，或最后一次上传 build 之后；退出后需几分钟同步）；从干净 Steam 安装启动、可退出、不崩 | 当前只需 Linux；上传 Linux build 到默认分支，配置 `run.sh` launch option；安装目录；不要声明云/成就/Workshop/Steam Input API；确认公共可再发行组件选“不需要”；在真实 Steam 客户端安装并玩 ≥5 分钟（需要在有 Steam 的 Linux/Steam Deck 环境） | [Review Process](https://partner.steamgames.com/doc/store/review_process)、[2026-11 更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745) |
| SteamPipe / depot / 默认分支 | 官方要求先定义 **launch options**（可执行路径/参数）；在 Depots 创建 depot（按 OS 分 depot，避免混平台）；需要用有 `Edit App Metadata` + `Publish App Changes To Steam` 权限的 build 账号；depot 加入 Dev Comp 与 store package；上传 build 后**不能在脚本里自动 setlive default**，必须在后台手动设置默认分支；已发布 app 设置 build live 需要手机令牌/手机 App，账号安全信息变更后需等 3 天；构建账号建议专用 | 仓库已准备 `scripts/app_build_template.vdf`、`scripts/depot_build_linux_template.vdf`、`scripts/prepare-steampipe.py`；`steampipe/content` 已暂存 238MB 但脚本 ID 仍是占位符 123456/123457；拿到真实 AppID/DepotID 后重跑并上传；用 `run.sh` 作为启动选项 | [Uploading to Steam](https://partner.steamgames.com/doc/sdk/uploading)、[Depots](https://partner.steamgames.com/doc/store/application/depots)、[Branches](https://partner.steamgames.com/doc/store/application/branches) |
| 发布操作 | 商店页先审、构建后审；两者都通过、Coming Soon 满 2 周、build 已审后，由有 `Publish app changes to Steam` 与 `Manage pricing and discounts` 权限的人点 **Release App** 并手动确认；不会自动按时发布 | owner 或授权管理员在计划日期手动 release；周末操作 Valve 团队可能无人协助 | [Release Process](https://partner.steamgames.com/doc/store/releasing)、[Release Options](https://partner.steamgames.com/doc/store/types) |
| 定价 | Steam 支持 **37 种货币/4 个区域组**；初始/调整定价由 Valve 审核，通常 **1–2 个工作日**；最低基础价约为多变量换算的 **$0.99 USD** 档，最低交易价约为其 50%（约 **$0.49 USD**）；缺某货币价格会导致该地区无法购买；发布后 30 天内不能调价；涨价后 30 天内不能打折；不能自动定时改价（审核后可手动发布或让 Valve 立即发布）；不支持付费广告/付费墙模式 | owner 定美元基础价、检查 37 种货币/区域定价、确认最低价阈值；提交定价审核；考虑首发折扣（可选） | [Pricing](https://partner.steamgames.com/doc/store/pricing) |
| 折扣规则 | 首发折扣（Launch Discount）可选，**7–14 天、10%–40%**（官方一般建议 10%–15%），必须在 release 前设置；普通折扣 10%–95%、1–14 天；**release 后 30 天内不能打折**（仅首发折扣例外）；任何折扣结束后 **30 天冷却**；Steam 四季特卖豁免折扣冷却，但**不豁免** release 后 30 天与涨价后 30 天冷却；折扣 ≥20% 且持续 >8 小时、最低价包参与时会发愿望单邮件；所有折扣不得低于最低价阈值 | 首发可选 10%–15%、7–14 天；不要安排 release 后 30 天内其它折扣；季节特卖前确认 release/涨价冷却已过 | [Discounting](https://partner.steamgames.com/doc/marketing/discounts) |
| 愿望单 | 无需 SDK；公开商店页即可加愿望单；发布/打折 ≥20%/Demo 发布可触发邮件（有冷却，演示Demo通知仅一次且需 14 天内手动触发）；**没有最低愿望单数量要求**；愿望单对算法可见性不是主要因素但有提醒价值 | 公开 Coming Soon 尽早积累；不要买愿望单；发布/折扣邮件会自动发 | [Wishlists](https://partner.steamgames.com/doc/marketing/wishlist)、[Visibility](https://partner.steamgames.com/doc/marketing/visibility) |
| Steam Playtest | **免费**、独立 child appID、无独立商店页（签到处挂在主产品页）、简化商店/构建审核（只需 capsule 图标等）；可先收 signup 或发 Playtest keys；不能向玩家收费/卖 key；玩家时长/评价/愿望单与正式产品分离；可随时 deactivate；非保密，玩家无 NDA | 可选：若想在 Coming Soon 前收集外部测试反馈，等商店页公开后启用 Playtest；**非发布必需**；没有 Deck 实机时价值有限 | [Steam Playtest](https://partner.steamgames.com/doc/features/playtest)、[Testing On Steam](https://partner.steamgames.com/doc/store/testing) |
| Demo | 独立 Demo appID，需要自己 depot/build 与检查单；可选独立商店页（若建独立页需 trailer + ≥5 截图 + 文案/内容调查）；免费，可在主产品 Coming Soon 时提供；Demo 发布后可手动发一次愿望单通知（14 天内）；Demo 不计入主产品评价/退款；可选共享 depot | 可选，非发布必需；若做 Demo 需额外制作与审核；可复用主包但需配置 Demo appID/depot；不要与 Next Fest 混为必需 | [Demos](https://partner.steamgames.com/doc/store/application/demos) |
| Steam Next Fest | 每年约 2/6/10 月；参加条件：**尚未发布**、**此前未参加过 Next Fest**、Steamworks 账号状态良好、商店页公开、活动开始时有**公开可玩 Demo**、活动结束前不发布、不是已发布产品的序章/预览；Demo 审核截止约活动前 **3 周**（Press Preview 前发布要 **5 周**）；首次活动可报名；**2027-02-22~03-01 已取消**，下一场当前公布为 **2027-06-14~21** | 可选/暂不做：官方描述面向 upcoming games，媒体播放器 / non-game software 是否可参加需向 Valve 确认；不为 Next Fest 赶工，除非有营销计划与可玩 Demo | [Next Fest](https://partner.steamgames.com/doc/marketing/upcoming_events/nextfest)、[Upcoming Events](https://partner.steamgames.com/doc/marketing/upcoming_events) |

### 1.5 平台功能：Steam Deck / Steam Machine、手柄、SDK、云/成就/创意工坊/卡牌

| 项目 | 官方规则/现状（摘要） | 对本项目的结论 | 官方来源 |
| :--- | :--- | :--- | :--- |
| Steam Deck / Steam Machine 兼容性审查 | 审查覆盖 Steam Deck、Steam Machine 及第三方 SteamOS 设备；结果分 Verified / Playable / Unsupported / Unknown；Verified 需满足输入（默认配置可访问全部内容、手柄 glyph 正确、文本输入可纯手柄/Steamworks OSK）、性能（Deck 800p 30fps、Machine 1080p 30fps）、无缝（无设备不兼容警告、launcher 可手柄操作）；Deck 显示要求支持 1280×800（首选）或 1280×720，文字最小 **9px** 绝对下限、建议 **12px**；本次结果不影响产品在 Deck 销售；结果完成后约 1 周自动公开（除非提交新 build 修正）；申请前需先通过普通 build review | **官方 FAQ 明确：目前此流程只适用于 games；其他 app 类型（Demos、DLC、tools、soundtracks 等）无常规流程，只有例外情况**。因此非游戏软件 Yiuf Player **不能假设会拿到 Deck Verified 徽章**；仍建议按 1280×800、30fps、≥12px 字、手柄全流程、无警告、无 launcher 自查，并在真机/SteamOS 上验证 | [Compatibility Review](https://partner.steamgames.com/doc/steamhardware/compat)、[Recommendations](https://partner.steamgames.com/doc/steamhardware/recommendations) |
| 原生 Linux vs Proton | 有原生 Linux build 时 Valve 默认先测 Linux；不达标才可能测 Windows+Proton；本项目是原生 ELF + 自带 libmpv/FFmpeg，不经过 Proton | 保持 Linux 原生；Steam depot 只放 Linux；不用 Windows 包上架，也不依赖 Proton；若商店页写 Windows 必须有 Windows depot/build（当前没有） | [Compatibility Review](https://partner.steamgames.com/doc/steamhardware/compat)、[Platforms](https://partner.steamgames.com/doc/store/application/platforms)、[Linux](https://partner.steamgames.com/doc/store/application/platforms/linux) |
| 手柄支持/Steam Input | 商店页要完成 **Controller Support Wizard**；官方建议默认手柄配置可访问全部内容；官方强烈建议用 Steam Input API 以自动显示正确 glyph（并非唯一实现方式，但默认配置/字形/输入必须满足审查）；Full Controller Support 评级由 Valve 判定；项目现有 `steam/gamepad_template.vdf` 缺 `controller_type/export_type/revision`，未在 Steam 导入验证，也未在实体 Deck 测 | 暂不宣称 Full Controller Support 已获认证；后台按实际能力选择（若确有未验证环节，保守选 Partial 或先完成真机验证再选 Full）；补全/导出官方 Steam Input 配置、测试 Deck 默认配置、确认 glyph/文本输入；不要让 Steam Input 与 GLFW 手柄读法冲突 | [Steam Input](https://partner.steamgames.com/doc/features/steam_controller)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |
| Steamworks SDK | 官方原话：**SDK 仅上传内容时必须；其余 SDK 功能全部可选**；SDK 提供上传工具（ContentBuilder/steamcmd）、SteamAPI 等 | **不接 SDK 不影响上架/运行**；上传构建需要 SDK 里的 steamcmd 工具（不等于要在游戏里链接 SteamAPI）；如后续接 SDK 需处理 Steam 未运行时优雅降级 | [Steamworks SDK](https://partner.steamgames.com/doc/sdk)、[Uploading](https://partner.steamgames.com/doc/sdk/uploading) |
| Steam Overlay | 官方：游戏/应用无需特殊处理，Steam 启动后自动注入（DirectX/OpenGL/Metal/Vulkan；软件光栅不支持）；**Software app 类型默认关闭 overlay**，可在 App Admin → Installation → General Installation 勾选 `Enable Steam Overlay for Application` 后发布；`SteamAPI_Init` 仅调试/API 触发所需 | 本项目是 Software 类型：如希望玩家在游戏内呼出 Overlay，需在后台勾选启用；即使不接 SDK 也可测试；现有文档“必须接 SDK 才能显示 Overlay”的说法需修正；上线前需在 Steam 启动环境实测 Overlay 与 `NET_WM_BYPASS_COMPOSITOR`/直接扫描输出的兼容性 | [Steam Overlay](https://partner.steamgames.com/doc/features/overlay) |
| 成就 | 通过 ISteamUserStats + Steamworks 配置；每个成就需唯一名称/描述/图标并能在 build 解锁；只有商店页声明支持成就时 build checklist 才检查；非必需 | 暂不做（先不声明）；未来若做需接 SDK、配置图标/本地化、测试解锁并重新过构建审核 | [Achievements](https://partner.steamgames.com/doc/features/achievements)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |
| Steam Cloud | 可选；可用 Auto-Cloud 指定路径或 Remote Storage API；文件大小有限制（单次写入 100MB 限制，256MB 以上可能影响性能）；若商店页声明支持 Cloud，2026-11 起审核要求在 partner 账号下真的写入过云存档，并关闭 developer-only 模式 | 暂不做/不声明；未来可考虑 Auto-Cloud 同步设置/播放历史/插件配置（但不要同步机器相关显示设置与用户媒体绝对路径，注意隐私和跨平台路径） | [Steam Cloud](https://partner.steamgames.com/doc/features/cloud)、[2026-11 更新](https://store.steampowered.com/news/group/4145017/view/696528162820984745) |
| Steam Workshop | 需要后台启用 Workshop、配置标题/头图/配额等，并提供上传路径（ISteamUGC 或单独工具）与 UGC 审核；未声明 Workshop 时不会检查；代码扫描本地 `steamapps/workshop/content/<appid>/` 是“加载已下载内容”的方式，不等于已开通 Workshop 分发 | 当前仅“本地目录扫描加载”，**未接入 ISteamUGC/未配置后台**；首发不要声明“支持 Steam 创意工坊分发”（商店文案已保守改为社区插件目录）；若要做，需 owner 启用后台、准备上传/审核方案、发布至少一个示例内容、可能重新过构建审核 | [Steam Workshop](https://partner.steamgames.com/doc/features/workshop)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |
| 集换式卡牌/徽章/表情/个人资料背景 | 属于 Community/Profile Features；官方说明只面向**已获得广泛玩家参与和一定商业成绩的游戏**，达到销售/参与度指标后自动开通；卡牌素材有固定尺寸要求；免费应用需有内购才可有卡牌；审核约 2–3 天 | 暂不做（非游戏软件通常不在该计划范围；也没有首发必要）；不阻塞上架 | [Community Items / Trading Cards](https://partner.steamgames.com/doc/marketing/tradingcards)、[Profile Features](https://partner.steamgames.com/doc/marketing/profile) |
| 平台支持与系统需求 | 商店页显示的 OS 必须与 Steamworks 设置的 Supported Operating Systems、以及 package 中的 depot 一致；审核会测试每个声明的平台；Linux & SteamOS 是官方支持的平台；系统需求最低配置必填、推荐配置可选 | 当前只声明 **Linux / SteamOS**；系统需求填 Linux 最低配置（SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+；x86-64 双核；2GB；OpenGL 3.2；400MB；无需另装 mpv/FFmpeg），推荐配置四核/4GB/OpenGL 4.6+VA-API/400MB；**不要填 Windows**（除非以后加 Windows depot 并实际构建验证） | [Platforms](https://partner.steamgames.com/doc/store/application/platforms)、[Review Process](https://partner.steamgames.com/doc/store/review_process) |

---

## 2. deck-player 材料清单与状态（逐项对照 `main` @ `4f5e1ed`）

> 状态图例：✅ 已有且达标；⚠️ 有但需调整/风险；❌ 缺需制作；👤 需 owner 在 Steamworks/线下本人操作；➖ 可选/暂不做。
> 所有路径相对仓库根目录；不要往仓库写入真实证件、税号、银行、个人邮箱/住址、token。

### 2.1 已有且达标（可直接用于 Steam 上架或已满足基础条件）

| 项 | 仓库现状/实测 | 证据/路径 | 备注 |
| :--- | :--- | :--- | :--- |
| Linux/SteamOS 发布包 | x86-64 原生 ELF；`dist/yiufplayer-steamos-x86_64-20261227.tar.gz` 103 MB，解包约 238 MB；内置 libmpv/FFmpeg（`lib/` 约 213 MB）；glibc 最高需求 2.36（主程序 2.35/库 2.36） | `scripts/package-steamos.sh`、`docs/store-assets/system-requirements.md`、`package_check.py` 48 项、`check_package_runs.sh` 已在 Xvfb 容器启动抓帧 | 当前仅这个平台可上 Steam depot；Debian 12 glibc 2.36 实测可启动；SteamOS 3.6+ 满足 |
| 构建/启动脚本与 SteamPipe 骨架 | `run.sh` 设 `LD_LIBRARY_PATH` 与资源路径并 `exec ./yiufplayer`；模板和 `prepare-steampipe.py` 能离线组装/检查 depot 内容（排除 config/log/dat/thumbnails 等） | `scripts/app_build_template.vdf`、`scripts/depot_build_linux_template.vdf`、`scripts/prepare-steampipe.py`、`steampipe/`（内容 238 MB，脚本 ID 仍是占位） | 上传前需真实 ID 并重新生成脚本；见 ⚠️ 项 |
| GPL-3.0 源码公开与许可证 | 仓库公开（`github.com/yiuf63/YiufPlayer`）；`LICENSE`、`THIRD-PARTY-NOTICES.md`（第 0 节含项目源码 URL）、`licenses/` 随 Linux 发布包与 Steam depot 分发；依赖链 GPL 合规 | `RELEASE-BLOCKERS.md`、`THIRD-PARTY-NOTICES.md`、`release_check.py`、`license_audit.py` 可复核 | ✅ 2026-12-27 已补源码 URL 到 notices/depot，`prepare-steampipe.py` 会检查 |
| 12 张商店截图（技术规格） | 全部 **1920×1080 / 16:9 PNG**；UI 渲染 + 实际播放画面；演示素材为合成内容（“星河夜航”等），无真实个人路径/版权媒体；5 张已规划为 Gameplay（06/09/10/11/12） | `docs/store-assets/screenshots/`、`scripts/gen_store_screenshots.py`、`scripts/check_store_assets.py`、`docs/store-assets/README.md` | 已重生成（07 的工坊 AppID 使用占位 123456）；后台还需逐张设分类、标记 all-ages |
| 商店页中英文案（初稿） | 短描述中文 93 / 英文 256 字符；About 详述功能；无外部链接、无奖项/营销堆砌；`check_docs.py` 对格式列表、字幕、倍速、续播阈值、存储空间、英文字符数等做了核对 | `docs/store-assets/store-description.md`、`docs/store-assets/store-description-en.md` | 已修正 Windows 系统需求与 Workshop 措辞（见下）；文案可直接作为 Steamworks 输入底稿 |
| 系统需求文档（Linux 部分） | Linux 最低/推荐配置、glibc 2.36 推导、支持语言（简体中文/English）、无需 DirectX/第三方账号/联网激活/云/成就/单人 | `docs/store-assets/system-requirements.md`、`docs/store-assets/README.md` | **Steam 系统需求栏只填 Linux 部分**；Windows 段是内部构建说明（已标注不入 Steam 字段）；发布包实测解包 238 MB 与 400 MB 声明一致 |
| 商店分类 | 选择非游戏允许分类中的 **Audio/Video Production**；理由与错误分类已记录 | `docs/STEAM-RELEASE-REQUIREMENTS.md` §商店分类 | 后台按固定下拉选项选择；不要写自创分类；developer/publisher 名称待 owner 填 |
| 内容合规基础（无内置侵权/DRM/广告） | 不内置内容源；无 DRM 破解；本地 NFO 刮削不联网；在线源/插件由用户自行安装配置；无付费广告模式 | 代码/文档与 `check_docs.py`；`docs/STEAM-RELEASE-REQUIREMENTS.md` | 内容调查仍要如实回答“播放器可播放用户自备媒体/UGC 插件” |
| 隐私行为（无遥测/无出站） | 无分析/崩溃上报/账号体系；程序本体无硬编码出站；出站仅用户配置的 WebDAV/网络源/插件；WebPortal 仅监听局域网且 `/api/*` 有随机 128 位令牌校验；日志脱敏 | `verify_ui --only network/portal`、`docs/使用指南.md`、`docs/STEAM-RELEASE-REQUIREMENTS.md` | 当前 Content Survey 无独立隐私章节（见 §1.3）；商店描述隐私段可作为基础；支持邮箱/隐私 URL 用 owner 公开联系方式 |
| 商店素材技术检查与生成脚本 | `scripts/gen_store_assets.py` 生成 9 个 capsule/背景 PNG + 2 图标（2026 官方尺寸）；`gen_store_screenshots.py` 生成 12 张截图；`record_store_trailer.py` 真实运行录制 trailer（`gen_store_trailer.py` 兼容转调）；`check_store_assets.py` 检查新尺寸/图标/透明/安全区/截图不重复/gameplay 5 张/真实操作抽帧/trailer 9 项与新鲜度 | `scripts/`、`docs/store-assets/README.md` | ✅ 2026-12-27 已更新并通过本地校验；上传/分类待 owner |
| 自动化验证基线 | **提交 `4f5e1ed` 时**：全量 `verify_ui` 487 项通过（1 项可选长时跳过）、ASan 13 项、单测 35 套、`check_docs` 443、`release_check` 31、`package_check` 48、`check_package_runs`、WS/TrimUI 打包通过。**2026-12-27 后续更新后**：单测 35 套、`verify_ui` 子集（basic 9 / video 3 / steam 6 / functional 31）、`check_docs` 448、`check_store_assets`、`check_includes`（155 文件）、`check_python_syntax`（23 文件）、重建 SteamOS/TrimUI 包后 `package_check` 48 与 `check_package_runs` 均通过 | `docs/HANDOVER.md`、`RELEASE-BLOCKERS.md`、本次提交 | 证明本地质量基线；**Steamworks 后台审核、真实 Steam 启动、Deck 实机仍未做** |
| 控制器/键盘/触控功能（代码与自动检查） | 手柄全流程功能、内置手柄软键盘、按键 glyph 自适应、触控手势、PC 键鼠；模拟 5 种分辨率布局；83 个冒烟断言（见 `STEAM-CONTROLLER.md`） | `docs/STEAM-CONTROLLER.md`、`verify_ui.py`、functional smoke | **不能替代 Deck 实机/Steam Input 默认配置实机测试**；不要声称已获 Full Controller Support 或 Deck Verified |
| WebPortal（局域网控制面板） | 新增媒体库搜索/播放控制/状态/主题语言配置；每进程随机 128 位令牌，所有 `/api/*` 鉴权；无 CORS 通配；无出站 | `src/network/web_portal.cpp`、`docs/使用指南.md`、`verify_ui --only portal`、`docs/STEAM-RELEASE-REQUIREMENTS.md` | 与 Steam 商店上架不冲突；可写入商店页功能/隐私说明（如“局域网手机控制面板”）；但不要在描述里放外部 URL |

> **历史差距对照说明（2026-12-27 后续更新）**：以下 §2.2 / §2.3 是调研时点
> （`a0efd25`）记录的缺口与制作建议，保留用于对照官方规则；其中旧尺寸 capsule、
> Library Header/App Icon/Shortcut Icon、Library Logo 短名、真实 gameplay trailer、
> GPL 源码声明、AppID 占位化等**已在后续更新中完成**（见 §0.1 / §2.1 / §4）。
> 不要按旧差距重复制作；剩余以后台 owner 操作为主。

### 2.2 有但需调整（按当前官方规则的具体差距）

| 项 | 现有物/现状 | 具体差距（对照 2026 官方） | 建议修正 | 负责 |
| :--- | :--- | :--- | :--- | :--- |
| Header Capsule | `docs/store-assets/capsules/header-capsule.png` **460×215 RGB** | 官方要求 **920×430**；2024-08 后旧尺寸不再接受 | 改 `scripts/gen_store_assets.py` 输出 920×430（矢量/脚本等比放大或重绘），更新检查器；保留 logo 清晰、无额外文字 | 后续 agent/设计；owner 终审 |
| Small Capsule | `small-capsule.png` **231×87 RGB** | 官方要求 **462×174**（自动生成 120×45 与 184×69）；小尺寸下 logo 要清晰 | 同脚本重生成 462×174；检查小尺寸可读性 | 同上 |
| Main Capsule | `main-capsule.png` **616×353 RGB** | 官方要求 **1232×706** | 同脚本重生成；不要加副标题/营销文案 | 同上 |
| Vertical Capsule | `vertical-capsule.png` **374×448 RGB** | 官方要求 **748×896** | 同脚本重生成；竖版文字排版检查 | 同上 |
| Library Header | 目前没有单独文件（官方说明不传则回退 Store Header Capsule，但 Overview 列为 Required 920×430） | 需要 920×430；最好与商店 Header 配套 | 生成 `library-header.png` 920×430 并上传 | 同上 |
| App Icon | 没有 184×184 JPG；只有 `resources/icon/icon.png` 256×256 RGBA PNG | 官方要求 **184×184 JPG**；用透明 PNG 自动生成会把 alpha 变黑 | 从 icon.png 合成 184×184 JPG（深色/主题底，居中 logo），保存到 `docs/store-assets/capsules/` 或 `icons/` 并更新检查器 | 同上 |
| Shortcut Icon | `resources/icon/icon.png` **256×256 RGBA PNG** 已存在 | 官方要求 256×256 或 512×512 ICO/PNG；PNG 可用 | 上传 `resources/icon/icon.png` 作为 Shortcut Icon（或另存 `shortcut-icon.png` 并在 README 标明） | owner/后续 agent |
| Library Capsule | 600×900 RGB | ✅ 尺寸正确；规则要求含产品 logo/可读名称、无其它文字 | 保留；后续若改 UI/品牌可同步；不必改尺寸 | — |
| Library Hero | 3840×1240 RGB PNG | ✅ 尺寸正确、无文字；注意官方要求 **中心 860×380 安全区**、只能 artwork；当前图中央为产品图标（logomark，无文字）+ 深色渐变，安全区内 | 可保留；如果做新品牌图，确保无文字且关键内容在安全区 | 设计/owner |
| Library Logo | 1280×720 RGBA 透明 PNG，alpha bbox 有效 | 尺寸/透明达标；**但画面只有 “Yiuf” 字标 + 右侧图标，而商店产品名是 “Yiuf Player”**（review 要求名字一致）；且只有 1280×720 画布中间一行，实际字标占比较小 | 建议改为完整 **Yiuf Player** 字标（或确认品牌短名与商店名一致），用 Steamworks 预览工具调位置；确保无其它文字 | 设计/后续 agent |
| Page Background | 1438×810 RGB | ✅ 可选资产，尺寸正确；内容不要过亮抢内容 | 可保留或从最新截图自动生成 | — |
| 商店文案系统需求 | 中英文均写 `Windows 10/11 x64（源码构建见 docs/WINDOWS.md）` | 与当前 Linux-only depot 不一致；Steam 审核要求商店页平台与 depot/build 匹配；`docs/WINDOWS.md` 也不是 Steam 用户该看的路径 | **本次已修正**：商店描述只保留 Linux/SteamOS；`system-requirements.md` 的 Windows 段标明仅内部参考不入 Steam 字段；若未来加 Windows depot，再恢复/重写 | 本次已做文档修改；owner 确认不发布 Windows depot |
| 商店文案 Workshop 表述 | 原文“也支持从 Steam 创意工坊订阅的插件（放入对应目录后自动加载）” | 代码只扫本地目录加载，未接 ISteamUGC、未启用 Workshop 后台；首发若未启用 Workshop，这句会让用户预期可订阅 Workshop 内容却无法提供入口/分发 | **本次已保守改为“社区插件放入插件目录后加载”**；若 owner 决定启用 Workshop，再恢复并补后台配置/示例/审核方案 | 本次已做文档修改；owner 决定 Workshop |
| 宣传片形态 | 31.6s、1920×1080、30fps、5941 Kbps、H.264 + AAC 48kHz stereo、无声；由 12 张截图各 3s + zoompan/xfade 合成，无真实操作 | 官方技术规格达标（且已通过项目 9 项检查），但 **review_process 要求至少一支 trailer 标记 Gameplay 且应展示真实 gameplay**；静态截图推近不像实际使用录屏；前 6 秒会自动生成 microtrailer，当前开头只是首页静态画面 | **建议重录/重做**：在 Linux/SteamOS（或 Xvfb 录屏）实际展示：打开库→点播放→字幕/音轨/选集/更多抽屉→从播放页返回；1920×1080、30 或 60fps、5,000+ Kbps、H.264/AAC（建议带环境声或也可静音理解，配少量字幕但别做营销文案）；第一支标 Gameplay；临时保留旧片仅作占位 | owner/后续 agent（录屏需真实运行环境） |
| 宣传片码率/文档联动 | `docs/STEAM-RELEASE-REQUIREMENTS.md`、`docs/store-assets/README.md` 写 5941 Kbps；`check_docs.py` 会核对实际 ffprobe 码率 | 任何重录/重拍后必须同步更新这些文档与 `scripts/check_store_assets.py` 预期；否则 check_docs 失败 | 重录后重新跑 `check_docs.py` / `check_store_assets.py` 并同步数字 | 后续 agent |
| 截图分类/适龄标记 | 图片文件已就绪；README 规划 5 张 gameplay（06/09/10/11/12） | 文件本身没有“Gameplay/UI/Menu/All ages”元数据，需在 Steamworks 后台逐张设置；官方要求至少 5 张 gameplay，至少 4 张 all-ages（本项目无成熟内容可全标） | 上传时给 06/09/10/11/12 标 Gameplay（若 06 同时是播放画面可优先放第一张）；全部 12 张标适合所有年龄；确认无重复/空白/营销文字 | owner（后台） |
| 系统需求/商店字段一致性 | `system-requirements.md` 有最低/推荐；商店描述与 system-requirements 的 2GB/OpenGL 3.2/400MB 已由 check_docs 核对 | Steam 后台要求**每个声明平台**填最低配置；当前文档把 Windows 段写成额外支持，容易误填；支持语言只有界面 zh/en（完全音频/字幕不适用）；recommended 可选 | Steam 后台系统需求只填 Linux 最低配置（可加推荐）；支持语言只勾界面简体中文/English；不要把 Windows 最低配置填进 Steam | owner（后台）+ 文档已注明 |
| 控制器支持描述 | `docs/STEAM-CONTROLLER.md` 有完整自评与 83 个断言；`steam/gamepad_template.vdf` 有模板 | 模板缺 `controller_type/export_type/revision`，未在 Steam 导入验证；无实体手柄/Deck 全流程证据；Full Controller Support 由 Valve 判定 | 保守填写 Controller Support Wizard（未实机验证前可填 Partial 或先完成验证）；补全模板并从 Steam 导出官方配置；在真机测试默认配置、glyph、软键盘 | owner + 后续验证 |
| Windows 文档/能力 | `docs/WINDOWS.md`、`scripts/build-windows.sh`、`src/network/web_portal.cpp` WinSock2 代码；旧 Windows 构建 commit `a1ec122`；`4f5e1ed` 未重编 Windows | 当前不能宣称 Windows 已支持/已验证；Steam depot 不包含 Windows；`docs/WINDOWS.md` 顶部说“已验证…”是历史状态，WebPortal WinSock2 代码未在 Windows 编译 | 商店页/文案不写 Windows；README/Windows 文档保持“本轮未重编”；如果未来上 Windows，需要重新构建、验证 ZIP/原生插件/Portal、加 Windows depot + 系统需求 + 构建审核 | 本次未改代码；owner 决策 |
| SteamPipe 暂存目录 | `steampipe/content` 已组装（约 238 MB，包含 LICENSE/THIRD-PARTY/licenses/run.sh/lib/resources 等）；`steampipe/scripts/*.vdf` 里是占位 123456/123457 | 不能用占位 ID 上传；`prepare-steampipe.py` 用当前 package 重新生成时需带真实 `--appid/--depotid`；注意它会排除 `README.txt`（见 §2.3 GPL 风险） | 拿到真实 ID 后：`python3 scripts/prepare-steampipe.py --package dist/yiufplayer-steamos-x86_64-20261227 --appid <APPID> --depotid <DEPOTID>`，复查生成内容与脚本，再按 Steamworks 流程上传 | owner/后续 agent |
| 本地验证/文档数字时效 | 最新验证全绿；但旧文档有多处历史快照（如 `STEAM-RELEASE-REQUIREMENTS.md` 写“29 套测试/ASan 主程序空白/12-13 构建待重测”） | 与 2026-12-27 当前状态不一致；上架前最后一次会重新跑并更新，避免审核/交接误导 | 后续上架前统一更新验证数；本次已在本文记录当前基线并修正关键过时表述 | 本次文档/后续 agent |

### 2.3 缺需制作（具体交付物与规格）

| 缺项 | 规格/内容 | 建议产出路径 | 谁做 | 依赖/备注 |
| :--- | :--- | :--- | :--- | :--- |
| 新尺寸 4 张商店 capsule + Library Header | Header 920×430；Small 462×174；Main 1232×706；Vertical 748×896；Library Header 920×430；PNG（官方未强制 PNG，但项目现用 PNG）；仅 artwork + “Yiuf Player” 名称；无其它文字 | `docs/store-assets/capsules/header-capsule.png` 等 + `library-header.png` | 设计/后续 agent（改生成脚本） | 同步更新 `scripts/gen_store_assets.py` 与 `scripts/check_store_assets.py` 的旧尺寸常量；本次任务只改文档，未改脚本/图片 |
| App Icon 184×184 JPG + Shortcut Icon 上传件 | App Icon 184×184，JPG，logo 居中可读；Shortcut Icon 256×256（或 512×512）PNG/ICO（可用 `resources/icon/icon.png`） | `docs/store-assets/capsules/app-icon.jpg`（或 `icons/`）；README 记录 | 设计/后续 agent | App Icon 不要透明底；Shortcut 用 PNG 时 Valve 会自动生成 ico |
| Library Logo 完整品牌名 | 透明 PNG，1280px 宽和/或 720px 高；只放 “Yiuf Player” logotype（可选 logomark），无其它文字 | 替换 `docs/store-assets/capsules/library-logo.png` 并检查 alpha/尺寸；可在 README 记录布局 | 设计/后续 agent | 与商店页产品名一致；用 Steamworks 预览工具选位置 |
| 真实 gameplay 预告片 | 至少一支标记 Gameplay；建议 30–90 秒、1920×1080、30/60fps、5,000+ Kbps、H.264 + AAC stereo 48kHz；展示实际操作与播放（非仅截图）；首 10 秒有信息量、可静音理解；不要营销/奖项/外部链接；重录后同步码率文档 | `docs/store-assets/trailer/yiufplayer-trailer.mp4`（替换/新增；保留旧版本备份策略由 owner 定） | owner/后续 agent（需在能运行程序的 Linux/SteamOS/桌面环境录屏） | 隐藏 cursor 可后续做；录屏可用 OBS/ffmpeg x11grab/gamescope；不要录到个人媒体/桌面通知/用户名 |
| 内容调查问卷填写稿 | General Content（播放器可播放用户媒体、无内置成人/暴力内容、UGC 插件如实说明）；Mature Content（无内置成人内容）；Generative AI（无 Pre-Generated/无 Live-Generated，说明设计参考未随包分发；开发效率不纳入）；如后台问到 UGC/在线功能，如实回答 | 不写入仓库个人内容；可放 owner 本地 checklist（本文 §3 有要点） | owner（后台填写/提交） | 三部分都填完才能提交审核；德国评级依赖此问卷 |
| Support Info / developer / publisher / EULA / 隐私页面（如后台要求） | 客服邮箱或网站；developer/publisher 显示名；如需 EULA 写独立 EULA；隐私 URL（如出现字段）用公开页面/仓库 README 隐私段；**不要填个人住址/私人邮箱**（用公开支持邮箱/占位） | owner 本地准备；仓库内不写真实邮箱（可用 `support@example.com` 占位说明） | owner | 商店审核 checklist 必填 support info；EULA 可选 |
| 真实 AppID / DepotID 与配置替换 | 由 Steamworks 创建 app/depot 后取得；替换仓库占位值（`src/utils/app_paths.cpp` 默认 `123456`、SteamPipe 模板 `123456`/`123457`）及测试/文档/截图脚本/checker 引用；生成真实 SteamPipe vdf | 代码/测试/文档已先占位化（2026-12-27 后续更新） | owner 提供真实 ID + 后续 agent 替换 | **不要在未拿到真实 ID 时上传或发布**；旧默认 `3290940` 已弃用（属于其他产品 DLC） |
| Steam depot 源码获取声明 | 在 depot 内（如 `THIRD-PARTY-NOTICES.md` 或单独 `SOURCE-CODE.txt`）明确写 Yiuf Player 源码地址 `https://github.com/yiuf63/YiufPlayer`（公开），并确保随包带 GPL-3.0 全文与第三方许可证 | 改 `scripts/prepare-steampipe.py`/打包脚本或 notices；当前 depot 已含 LICENSE/THIRD-PARTY/licenses，但缺项目源码 URL | 后续 agent（代码/脚本改动；本次仅记录） | GPL-3.0 §6；`README.txt` 被 SteamPipe 排除是根因之一 |
| Steam 构建验收证据 | 真实 Steam 客户端安装 → 启动成功 → 播放/操作 ≥5 分钟 → 干净退出 → Steam 日志/截图记录；新账号/干净机器测试；如可能，SteamOS/Deck 实机测试 | 记录到 `docs/HANDOVER.md` 或发布检查记录（不含个人账号信息） | owner（需要有 Steam 与 Linux/Steam Deck 的环境） | **当前没有 Steam depot，无法完成**；替代 Xvfb/本地包启动不能替代“通过 Steam 启动 5 分钟” |

### 2.4 需要 owner 本人操作/决策（不能在仓库或由 agent 代办）

| 事项 | 具体要求/建议顺序 | 备注 |
| :--- | :--- | :--- |
| Steamworks 账号与主体 | 注册/登录 Steamworks；签署 NDA 与 Steam Distribution Agreement；确定个人/独资或公司主体与法定名称；准备身份证明与手持自拍 | 需要手机令牌/邮箱验证；不要在仓库保留证件/个人资料 |
| 创建/确认 App 与 AppID/DepotID | 在 Steamworks 创建 Yiuf Player app（或确认已创建）；核实真实 AppID/DepotID；创建至少一个 Linux depot；配置 launch option（`run.sh`） | **代码默认 `123456` / 模板 `123456`/`123457` 只是占位；旧 `3290940` 属于其它产品 DLC；真实 ID 只有登录后台才能确认** |
| 支付 Steam Direct Fee | 每个新 app **$100 USD**；不能用 Steam 钱包；付款人账号 Admin 权限；保留发票/付款记录；启动 21 天等待期 | 可按当地要求加 VAT/税；发票开给付款个人账号 |
| 身份/税务/银行 | 提交身份验证；完成税务问卷（W-8BEN/W-8 信息、foreign TIN 等）；开设/确认同名 USD SWIFT 收款账户；设置 holding payment threshold（如需）；核对收款信息 | 建议提前 2–4 周；税务/公司法问题咨询专业人士；不要在此文档/仓库填写真实值 |
| 商店页文字/信息 | 提供公开支持邮箱/网站、developer/publisher 名称；确认产品名（Yiuf Player）与中英文短/长描述、系统需求（仅 Linux）、标签（≥5）、分类 Audio/Video Production、EULA（如需） | 商店描述文本已可参考 `docs/store-assets/store-description*.md`；修改后仍要保持 en/zh 同步 |
| 素材最终定稿 | 确认新 capsule 视觉、Library Logo 完整品牌名、是否重录真实 gameplay trailer；确认截图选图（至少 5 张 gameplay，建议全 12 张 all-ages） | 视觉/设计可外包或 agent 辅助；owner 终审避免与产品名不一致 |
| 定价与区域定价 | 定 USD 基础价；检查 37 种货币/4 区域组价格与最低价阈值；决定是否首发折扣（7–14 天、10–40%，官方建议 10–15%）；提交定价审核（约 1–2 工作日） | 可在 Steamworks 定价工具看最低价换算；缺币种会导致该地区不可购；没有本地货币收款，只有 USD |
| 内容调查与年龄分级 | 完成 Content Survey 三部分并提交；确认德国等地区评级生成；如实申报 UGC/插件与 AI 情况（当前无内置 AI 生成内容） | 三部分都完成才可提交审核；德国自 2024-11-15 起无有效评级不可见 |
| 审核与发布 | 后台完成 checklist → Mark ready for review（建议商店页提前 7+ 工作日）→ 通过后 Post as Coming Soon → 至少 2 周公开 → 上传 build/设默认分支 → 请求构建审核 → 通过后计划日期手动 Release | 发布前 2 周内不能改 release date；发布操作需相应权限；周末 Valve 支持可能不在 |
| 真实 Steam/Deck 测试 | 在有 Steam 的 Linux 环境或 Steam Deck 上安装 depot，通过 Steam 启动玩 ≥5 分钟；测试手柄默认配置、软键盘、Overlay、退出；如要 Full Controller Support/Deck 徽章需按其规则验证（注意非游戏软件无常规 Deck 兼容审查） | 当前无 Deck 真机；若无法取得，如实接受没有 Deck Verified 徽章、不宣称已获认证 |
| Workshop / Demo / Playtest / Next Fest 决策 | 首发建议：Workshop 暂不声明、Demo/Playtest/Next Fest 暂不做；若决定做，需额外后台配置、素材、审核与测试（见 §1.4/§1.5） | 不做不影响首发；但商店文案/内容调查必须与决策一致 |

### 2.5 可选 / 暂不做（不阻塞首发）

| 项 | 建议 | 原因 |
| :--- | :--- | :--- |
| Steamworks SDK 运行时集成 | 暂不做（只需 SDK 的 steamcmd 上传工具） | 官方明确 SDK 仅上传内容必需，其余可选；可减少 Steam 未运行时的崩溃/依赖风险；Overlay 可在后台勾选启用，不一定需要集成 SDK |
| Steam Cloud | 暂不做 | 非必需；如未来做，需要真写云存档验证、关闭 developer-only、避免同步设备配置与隐私路径 |
| 成就 | 暂不做 | 播放器没有必须的成就场景；声明后需要图标/本地化/解锁测试与构建审核 |
| 交易卡牌/徽章/表情/背景 | 暂不做 | 官方是游戏向 engagement 计划，且非首发必需 |
| Steam Input API 集成 | 暂不做（先补全并验证现有 Steam Input 默认配置/模板） | 当前 GLFW 手柄流程与 glyph 切换可用；如果评审/Deck 测试需要可再集成 |
| Steam Workshop 分发 | 暂不做（除非决定投入后台+审核方案） | 当前只支持本地目录加载；未配置后台/未接 ISteamUGC；商店文案已保守处理 |
| Demo / Playtest / Next Fest | 暂不做 | 非首发必需；需额外素材/审核/时间；Next Fest 对非游戏软件资格需向 Valve 确认，2027-02 已取消 |
| Windows 版上 Steam | 暂不做 | owner 决定不重编 Windows；没有 Windows depot/验证；只在 Linux/SteamOS 上架 |
| macOS / Android / TrimUI 上 Steam | 暂不做 | 当前 Steam depot 仅 Linux；TrimUI 包另行走开源掌机分发；Android 未验证 |
| Steam Deck / Steam Machine Verified 徽章 | 暂不期待 | 官方兼容性审查目前只面向 games；无 Steam Deck 真机；不宣称已认证 |

---

## 3. 建议执行顺序与预估（owner 版）

> 时间按官方下限和当前仓库状态推算，**不含 Valve 实际排队/补件/个人决策时间**；
> 官方审核口径不同（Onboarding 1–5 天、Release Process 3–5 工作日、2026-11 更新称积压时可达 12 工作日），
> 建议按更长口径留缓冲。

### 第 0 阶段（立刻，owner，0–1 天启动）：解决身份与 AppID

1. 确认/创建 Steamworks 账号与 app；查清真实 **AppID / DepotID**（不要用 `3290940`）；
   确认是否已有 app credit / 是否已付 $100；如未付，按后台流程支付（不能 Steam 钱包）。
2. 同期启动身份验证（证件+自拍）、税务问卷（W-8BEN/TIN，预留补件时间）、
   同名 USD SWIFT 银行账户/收款阈值；注意 21 天等待期从付费起算。
3. 把真实 AppID/DepotID 交给后续 agent，替换仓库所有占位引用（代码默认 `123456` /
   SteamPipe 模板 `123456`/`123457`）、更新测试/文档/截图脚本；GPL 源码声明已在仓库与
   Steam depot 补齐（`THIRD-PARTY-NOTICES.md` 第 0 节 + `prepare-steampipe.py` 检查）。

### 第 1 阶段（与第 0 阶段并行，制作/文档，约 2–5 天）：补齐素材与商店页

1. ✅ **已完成（仓库）**：新尺寸 capsule（Header 920×430 / Small 462×174 / Main 1232×706 /
   Vertical 748×896）、Library Header 920×430、Library Capsule 600×900、Library Hero
   3840×1240（无文字安全区）、Library Logo 完整 “Yiuf Player”、Page Background、App Icon
   184×184 JPG、Shortcut Icon 256×256 PNG 已生成；生成器/检查器已更新并通过。
2. ✅ **已完成（仓库）**：真实 gameplay trailer 已录制（50.5s、1920×1080、30fps、
   6676 Kbps、H.264 + AAC 48kHz stereo，含浏览/播放/OSD/选集/音轨/字幕/搜索/设置）；
   owner 只需后台上传并标 **Gameplay**，码率文档已同步。
3. ✅ 中英文商店文案已去掉 Windows、Workshop 改为社区插件目录；support/developer/
   publisher/标签/EULA/隐私占位模板见 [`STEAM-STORE-OWNER-TEMPLATE.md`](STEAM-STORE-OWNER-TEMPLATE.md)，
   owner 填真实公开信息并复核。
4. 用真实 AppID/DepotID 重新运行 `scripts/prepare-steampipe.py` 生成 depot 内容与 vdf；
   确认 LICENSE/THIRD-PARTY/licenses/源码 URL 都在 depot，且无个人配置/日志/媒体
   （源码 URL 已补齐，脚本会检查；占位 ID 会被拒绝）。

### 第 2 阶段（素材/文案就绪后，owner + 后台，约 1–2 周+审核）：商店页与内容调查

1. 在 Steamworks 填：Basic Info（英文名、平台只勾 Linux/SteamOS、支持语言 zh/en、分类
   Audio/Video Production、developer/publisher、support info、≥5 tags）、描述、系统需求（仅 Linux）、
   截图与分类/适龄标记、trailer 分类、capsule/资产、Controller Support Wizard、EULA/隐私字段。
2. 完成 Content Survey 三部分（如实说明播放器可播放用户媒体/UGC 插件；Mature 无；AI 无）；
   检查德国等地区评级生成；提交定价（USD + 37 币种；如需首发折扣 7–14 天 10–40%，建议 10–15%）。
3. 提交商店页审核（建议至少提前 7 个工作日；最好预留 2 周）；如果打算 Coming Soon，
   批准后立即 `Post as Coming Soon`，并确保公开至少 **14 天** 后才 release（建议更早公开收集愿望单）。
4. 注意：计划发布日期一旦进入 14 天内不能修改；建议等素材/审核更稳时再定日期。

### 第 3 阶段（商店页审核期间/之后，owner + 真实验证环境，约 1 周+）：上传构建与审核

1. 上传 Linux depot/build，配置 launch option（`run.sh`）、安装目录、depot language（All languages），
   确认 devcomp 包与 store 包一致、所有 depot 已挂包；**默认分支手动设置**；
   公共可再发行组件选“不需要”（Linux 原生）；不要勾选 Cloud/成就/Workshop/Steam Input API（除非已实现）。
2. 在真实 Steam 客户端安装并从 Play 启动，播放/操作至少 **5 分钟**并干净退出
   （任意用户时长有效，需在近 7 天内或最后一次上传 build 后；退出后几分钟才同步到 checklist）；
   有条件在 Steam Deck/Linux 实机验证手柄、软键盘、Overlay、退出、休眠等；记录证据（不写个人账号信息）。
3. 提交构建审核；2026-11 官方文章说通常 3–5 个工作日、积压时可能 12 个工作日，按 2 周预留。
   构建审核通过、商店页通过、Coming Soon 满 2 周后，在目标日期手动 `Release App` 并确认。
4. 上线后：观察愿望单/销售/评价；首发折扣如期结束；30 天内不要做其它折扣；后续大更新可用
   Update Visibility Round（需首发可见性结束后；Early Access 需等 2 周，本项目非 Early Access）。
5. 若要做 Demo/Playtest/Next Fest/Workshop/Cloud/成就，作为后续独立迭代：先补功能/后台/审核，
   不要临时加入首发范围（会拖慢上架）。

**粗略最早可行时间**：如果第 0 天立即付款并完成身份/税务，且素材与商店页 2–3 天内就绪，
商店页审核 + Coming Soon 14 天 + 构建审核（7–14 天）叠加 21 天等待期，**最早也要约 4–6 周**；
若税务补件/商品页退回/无 Steam Deck 测试/需要重录 trailer，按 6–10 周或更久估计。此估算不代表 Valve 承诺。

---

## 4. 当前仓库材料 vs Steamworks 后台字段对照表（上手填写用）

| Steamworks 字段/区域 | 填什么（基于当前项目） | 来源/文件 | 状态 |
| :--- | :--- | :--- | :--- |
| 产品名（英文 fallback） | `Yiuf Player` | 代码/文档/素材 | ✅ 一致（Library Logo 已补全为 Yiuf Player） |
| 产品类型/分类 | 非游戏软件 → **Audio/Video Production** | 官方允许列表 | ✅ 选定（后台确认） |
| 支持平台 | **Linux + SteamOS**（不填 Windows/macOS） | 当前 depot | ✅/需后台只勾 Linux |
| 支持语言（界面） | 简体中文、English；完全音频/字幕：不适用 | `resources/i18n/`、system-requirements | ✅ |
| 短描述（zh / en） | 现有文本（93 / 256 字符） | `docs/store-assets/store-description*.md` | ✅（owner 复核） |
| 关于此软件（zh / en） | 现有文本；已删 Windows 系统需求与 Workshop 过度承诺 | 同上 | ✅（owner 复核） |
| 系统需求最低/推荐（Linux） | OS: SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+；CPU: x86-64 双核；RAM: 2 GB；GPU: OpenGL 3.2；Storage: 400 MB；推荐：四核/4GB/OpenGL 4.6+VA-API/400MB | `docs/store-assets/system-requirements.md` | ✅ Linux 部分；不要填 Windows |
| 标签 | 至少 5 个，建议 10–20 个，用 Tag Wizard（如适合的软件/媒体/播放器相关标签由后台列表选择） | Steam Tag Wizard | ❌ 待 owner 选 |
| 分类/类型/控制器 | 类别 Audio/Video Production；Controller Support Wizard 待填（未实机前保守，不宣称 Full/Verified） | 官方文档/STEAM-CONTROLLER | ❌ 待 owner |
| Support Info | 公开客服邮箱/网站 | `STEAM-STORE-OWNER-TEMPLATE.md`（占位 `support@example.com`） | ❌ 待 owner 填真实公开信息 |
| Developer / Publisher | 法定主体/品牌显示名 | `STEAM-STORE-OWNER-TEMPLATE.md`（占位 example） | ❌ 待 owner 填 |
| EULA / 隐私 | EULA 可选；隐私如字段要求需公开 URL | owner 提供 | ➖/视后台要求 |
| 截图 | 12 张 1920×1080；5 张 gameplay；全标 all ages（后台分类） | `docs/store-assets/screenshots/` | ✅ 文件就绪；后台分类待 owner |
| Trailer | 真实 gameplay 录制，50.5s / 1920×1080 / 30fps / 6676 Kbps / H.264 + AAC 48kHz stereo；上传时标 Gameplay | `docs/store-assets/trailer/yiufplayer-trailer.mp4` | ✅ 文件就绪；上传/分类待 owner |
| Capsules / 图标 | 9 张 capsule/背景（2026 新尺寸，Library Header 新增，Library Logo 完整品牌名）+ App Icon 184×184 JPG + Shortcut Icon 256×256 PNG | `docs/store-assets/capsules/`、`docs/store-assets/icons/` | ✅ 仓库已就绪；上传待 owner |
| Page Background | 1438×810 低对比无文字可选资产已重生成 | `capsules/page-background.png` | ✅ 可选 |
| 内容调查 / IARC | 草稿已备：无内置成人内容；无 Pre-Generated/Live-Generated AI 成品；如实说明可播放用户自备媒体/本地插件 | `STEAM-CONTENT-SURVEY-DRAFT.md` | ❌ 待 owner 亲自填写提交 |
| 定价/区域定价/折扣 | 未定；后台需填 USD 与 37 币种；首发折扣可选 | owner 决策 | ❌ 待 owner |
| AppID/DepotID/build | 代码默认 AppID = `123456`（占位）；SteamPipe 模板 `123456`/`123457`（占位）；旧 `3290940` 已弃用；无真实 ID/上传/depot | `STEAM-STORE-OWNER-TEMPLATE.md`、`prepare-steampipe.py` | ❌ 需 owner 创建/确认后替换 |
| 构建/Steam 启动证据 | Linux 包已通过本地/Xvfb；未从 Steam depot 安装启动 | `dist/`、验证记录 | ❌ 待上传后实机 |
| Deck/Steam Machine 徽章 | 非游戏软件无常规审查流程；无实机 | 官方 FAQ + 仓库现状 | ➖ 不宣称/待设备 |
| GPL 源码声明 | `THIRD-PARTY-NOTICES.md` 第 0 节含公开 repo URL，随包/depot 分发并通过脚本检查 | `THIRD-PARTY-NOTICES.md`、`scripts/prepare-steampipe.py` | ✅ 已补齐；owner 保持 repo 公开 |

---

## 5. 官方链接与查询日期（全部核对时间：2026-12-27）

| 主题 | 官方链接 |
| :--- | :--- |
| Steamworks 文档首页/入门 | https://partner.steamgames.com/doc/gettingstarted |
| Onboarding（资质/身份/银行/税务/21 天/Coming Soon 2 周） | https://partner.steamgames.com/doc/gettingstarted/onboarding |
| Onboarding FAQ（W-8BEN/TIN/税务核验/主体名） | https://partner.steamgames.com/doc/gettingstarted/faq |
| 身份证明自拍最佳实践 | https://partner.steamgames.com/doc/gettingstarted/documents |
| Steam Direct Fee（$100、不退款、$1000 AGR 抵扣） | https://partner.steamgames.com/doc/gettingstarted/appfee |
| 报告与付款（$100 门槛/月结/USD SWIFT/银行变更） | https://partner.steamgames.com/doc/finance/payments_salesreporting |
| Reporting & Payments FAQ | https://partner.steamgames.com/doc/finance/payments_salesreporting/faq |
| Tax FAQ（W-8/W-9、预扣 0–30%、1042-S、VAT 表） | https://partner.steamgames.com/doc/finance/taxfaq |
| 图形资产总览（2024-08 新尺寸、各资产列表） | https://partner.steamgames.com/doc/store/assets |
| 商店图形资产详情（Header/Small/Main/Vertical/截图/背景） | https://partner.steamgames.com/doc/store/assets/standard |
| 库资产（Library Capsule/Header/Hero/Logo） | https://partner.steamgames.com/doc/store/assets/libraryassets |
| 社区与客户端图标（Shortcut/App Icon） | https://partner.steamgames.com/doc/store/assets/community |
| 图形资产规则（文字限制、透明/无字要求） | https://partner.steamgames.com/doc/store/assets/rules |
| Trailers（规格/分类/转换/微预告） | https://partner.steamgames.com/doc/store/trailer |
| 商店页构建与编辑 | https://partner.steamgames.com/doc/store/page |
| 商店页文字描述（短/长描述/禁止链接等） | https://partner.steamgames.com/doc/store/page/description |
| 审核流程（checklist、7 个工作日、截图/预告片要求） | https://partner.steamgames.com/doc/store/review_process |
| 2026-11-03 预发布审核更新（5 分钟 Steam 运行等） | https://store.steampowered.com/news/group/4145017/view/696528162820984745 |
| 发布流程（先商店后构建、3–5 工作日、手动 release） | https://partner.steamgames.com/doc/store/releasing |
| Coming Soon（至少 2 周、提前 7 工作日提交） | https://partner.steamgames.com/doc/store/coming_soon |
| 发售日期（具体日期、14 天内不可改） | https://partner.steamgames.com/doc/store/release_dates |
| 发布选项（Coming Soon/Early Access/Full/Pre-Purchase） | https://partner.steamgames.com/doc/store/types |
| 内容调查（三部分/地区评级/Gen AI） | https://partner.steamgames.com/doc/gettingstarted/contentsurvey |
| 德国年龄评级强制（2024-11-15 起/USK） | https://partner.steamgames.com/doc/gettingstarted/contentsurvey/germany |
| 定价（37 币种/4 区域/最低价/调价冷却） | https://partner.steamgames.com/doc/store/pricing |
| 折扣（首发 7–14 天/10–40%、30 天冷却、季节性例外） | https://partner.steamgames.com/doc/marketing/discounts |
| 愿望单与通知 | https://partner.steamgames.com/doc/marketing/wishlist |
| 可见性/愿望单/标签/评价 | https://partner.steamgames.com/doc/marketing/visibility |
| 标签（至少 5、建议 20） | https://partner.steamgames.com/doc/store/tags |
| 本地化与支持语言 | https://partner.steamgames.com/doc/store/localization |
| Steam Playtest | https://partner.steamgames.com/doc/features/playtest |
| 测试（Dev Comp/分支/keys） | https://partner.steamgames.com/doc/store/testing |
| Demos | https://partner.steamgames.com/doc/store/application/demos |
| Steam Next Fest | https://partner.steamgames.com/doc/marketing/upcoming_events/nextfest |
| 近期活动（2027-02 Next Fest 取消/2027-06 日期） | https://partner.steamgames.com/doc/marketing/upcoming_events |
| Steam Deck / Steam Machine 兼容审查（仅 games FAQ） | https://partner.steamgames.com/doc/steamhardware/compat |
| Steam Deck/Machine 准备建议（输入/分辨率/云等） | https://partner.steamgames.com/doc/steamhardware/recommendations |
| Steam Input 文档 | https://partner.steamgames.com/doc/features/steam_controller |
| Steam Overlay（自动注入、Software 默认关闭） | https://partner.steamgames.com/doc/features/overlay |
| Steamworks SDK（仅上传必需、其余可选） | https://partner.steamgames.com/doc/sdk |
| Uploading to Steam / SteamPipe（launch options/depot/构建账号） | https://partner.steamgames.com/doc/sdk/uploading |
| Depots（按 OS 分 depot） | https://partner.steamgames.com/doc/store/application/depots |
| Branches（default 分支手动设 live） | https://partner.steamgames.com/doc/store/application/branches |
| 平台支持（Windows/macOS/Linux & SteamOS） | https://partner.steamgames.com/doc/store/application/platforms |
| Developing for SteamOS and Linux | https://partner.steamgames.com/doc/store/application/platforms/linux |
| Steam Hardware 与 Proton | https://partner.steamgames.com/doc/steamhardware/proton |
| 成就 | https://partner.steamgames.com/doc/features/achievements |
| Steam Cloud | https://partner.steamgames.com/doc/features/cloud |
| Steam Workshop | https://partner.steamgames.com/doc/features/workshop |
| Trading Cards / Community Items | https://partner.steamgames.com/doc/marketing/tradingcards |
| Profile Features（卡牌/徽章资格） | https://partner.steamgames.com/doc/marketing/profile |

---

## 6. 本次调研与后续仓库改动

### 2026-12-27 调研阶段（a0efd25，只读/文档）
- 新增本文 `docs/STEAM-STORE-CHECKLIST.md`。
- `docs/STEAM-RELEASE-REQUIREMENTS.md`：加 2026-12-27 复核链接与关键更正
  （AppID、capsule 旧尺寸、gameplay trailer、Deck 兼容审查仅 games、隐私问卷、
  SDK/Overlay 口径、当前 ASan/验证状态）；保留原有审核/Deck 实机记录并标注待重测。
- `docs/store-assets/store-description.md` / `store-description-en.md`：Steam 系统需求去掉
  Windows 源码构建；Workshop 文案改为社区插件目录（避免未启用后台时的过度承诺）。
- `docs/store-assets/system-requirements.md`：明确 Windows 段仅内部参考、当前 Steam 字段只填 Linux。
- `docs/STEAM-CONTROLLER.md`：加“非游戏软件兼容性审查限制/无真机不宣称 Deck Verified”的顶部说明。

### 2026-12-27 后续实现阶段（仓库可代办事项）
- `scripts/gen_store_assets.py`：按 2026 官方尺寸重写，输出 9 个 capsule/背景 PNG +
  `icons/app-icon.jpg` 184×184 + `icons/shortcut-icon.png` 256×256；Library Logo 完整 `Yiuf Player`。
- `docs/store-assets/capsules/`、`docs/store-assets/icons/`：重做/补齐素材；`docs/store-assets/README.md` 更新。
- `scripts/record_store_trailer.py`（新增）+ `scripts/gen_store_trailer.py`（兼容入口）：
  真实运行程序录制 gameplay trailer；`src/selftest/store_demo.cpp` + `include/selftest/store_demo.hpp`
  提供 `MUVIK_DEMO_TOUR` 真实输入导览；`src/utils/frame_grabber.cpp` 增加 `MUVIK_FRAMEGRAB_PIPE`
  连续帧到 FIFO；`src/main.cpp` 接入。
- `scripts/gen_store_screenshots.py`：工坊演示 AppID 改为占位 `123456` 并重新生成 12 张截图。
- `scripts/check_store_assets.py`：新尺寸/图标/透明/安全区/真实画面抽帧检查；`tests/tools/check_docs.py`
  对应更新宣传片校验项计数与 source/AppID 检查。
- `THIRD-PARTY-NOTICES.md`（及 `steampipe/content/` 同步）：第 0 节补 Yiuf Player GPL-3.0 源码地址；
  `scripts/prepare-steampipe.py` 增加源码链接/LICENSE 检查与占位 ID 拒绝。
- `src/utils/app_paths.cpp` 等：默认 AppID 改为占位 `123456`；测试/`docs/使用指南.md` 同步。
- 新增 `docs/STEAM-STORE-OWNER-TEMPLATE.md`、`docs/STEAM-CONTENT-SURVEY-DRAFT.md`。
- **未做**：未登录/购买/提交 Steamworks、未上传素材、未跑 GPT UI 评审、Windows 未重编、
  旧 git 历史未清理。
