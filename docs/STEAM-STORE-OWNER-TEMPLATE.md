# Steam 商店页：owner 待填信息与上传模板

> 状态：**仓库侧材料已尽量备齐，本文件只列 owner 在 Steamworks 后台
> 需要填写/确认的内容**。所有 `example` / `<OWNER_...>` 都是占位值，
> 不要把真实个人资料、邮箱、银行/税务信息写进仓库；直接在 Steamworks
> 后台填写即可。
>
> 核对日期：2026-12-27。Steamworks 后台字段与官方文档可能更新，提交前
> 以后台当前 checklist 为准；本文件不是法律、税务或定价意见。

## 1. AppID / DepotID：仍为占位，待 owner 创建后替换

| 项 | 仓库当前值 | 说明 |
| :--- | :--- | :--- |
| 真实 AppID | **`<OWNER_APPID>`（待 owner 在 Steamworks 创建/确认）** | 代码默认值是占位符 `123456`（`src/utils/app_paths.cpp`），**不是真实 ID** |
| 真实 DepotID | **`<OWNER_DEPOTID>`（待 owner 创建 Linux depot 后取得）** | `steampipe/scripts/depot_build_linux.vdf` 仍是占位 `123457` |
| SteamPipe 模板 AppID | `123456`（占位） | `scripts/app_build_template.vdf` / `steampipe/scripts/app_build.vdf`，**不可直接上传** |
| SteamPipe 模板 DepotID | `123457`（占位） | `scripts/depot_build_linux_template.vdf` / `steampipe/scripts/depot_build_linux.vdf` |

> ⚠️ **旧默认值 `3290940` 经公开 Steam API 查询属于另一款产品的 DLC，不是
> Yiuf Player，禁止用于上传或发布。** `scripts/prepare-steampipe.py` 也会拒绝
> 明显占位 ID 生成上传配置；owner 提供真实 ID 后，需把
> `src/utils/app_paths.cpp`、`scripts/gen_store_screenshots.py`、测试/文档/
> SteamPipe 配置中的占位值一并替换，并重新生成 `steampipe/scripts/*.vdf`。

拿到真实 ID 后，建议由 owner 交给后续 agent 执行（不要上传占位配置）：

```bash
python3 scripts/prepare-steampipe.py \
    --package dist/yiufplayer-steamos-x86_64-<日期> \
    --appid <OWNER_APPID> --depotid <OWNER_DEPOTID>
```

## 2. 商店页 Basic Info / 支持信息（owner 填写）

| Steamworks 字段 | 仓库可直接用的内容 | owner 要填/确认 |
| :--- | :--- | :--- |
| Product Name | `Yiuf Player` | 确认与胶囊/库徽标一致 |
| Developer | 占位：`Example Developer` | 填公开显示名（个人或实体名，按后台规则） |
| Publisher | 占位：`Example Publisher` | 填公开显示名（可与 developer 相同） |
| Support Email | 占位：`support@example.com` | **owner 填自己的公开客服邮箱** |
| Support URL | 占位：`https://example.com/yiufplayer/support` | owner 有公开支持页时填；没有可留空/按后台要求 |
| Privacy Policy URL（如后台要求） | 可参考 `https://github.com/yiuf63/YiufPlayer` 的隐私说明 | owner 确认公开可访问的隐私政策 URL |
| EULA | 不单独提供（使用 Steam 标准 EULA） | owner 如要自定义 EULA，需单独准备并上传；不要写个人住址 |
| 分类 | `Audio/Video Production`（非游戏固定分类） | 后台选择；不要自创分类 |
| 标签（Tags） | 建议：Video Production、Utilities、Media Player、Open Source 等 | 后台至少选 5 个，按实际功能选择 |
| 支持语言 | 界面：简体中文、English；完全音频/字幕：不适用 | 后台只勾选界面语言两项 |

> 商店页描述可直接用：
> - [`store-assets/store-description.md`](store-assets/store-description.md)（简体中文）
> - [`store-assets/store-description-en.md`](store-assets/store-description-en.md)（English）
>
> 注意：商店描述里**不能放外部网站链接**；两份文案修改时需保持同步。

## 3. 系统需求（Linux / SteamOS 可直接填；Windows 不进 Steam 字段）

最低配置（来自 [`store-assets/system-requirements.md`](store-assets/system-requirements.md)）：

| 字段 | 填写值 |
| :--- | :--- |
| OS | Linux（SteamOS 3.6+ / Ubuntu 24.04+ / Debian 13+） |
| Processor | 双核 x86-64 |
| Memory | 2 GB |
| Graphics | 支持 OpenGL 3.2 的集成显卡 |
| Storage | 400 MB |
| Additional Notes | 不需要安装 mpv 或 FFmpeg（依赖已随包） |

推荐配置（可选）：

| 字段 | 填写值 |
| :--- | :--- |
| OS | SteamOS 3.x / Ubuntu 24.04+ |
| Processor | 四核 x86-64 |
| Memory | 4 GB |
| Graphics | 支持 OpenGL 4.6 + 硬件视频解码（VA-API） |
| Storage | 400 MB |

**Windows 当前状态**：历史旧包（`a1ec122` 构建）不在 depot 中，之后未重编；
本轮不重编 Windows，商店页**只声明 Linux/SteamOS**，不要把 Windows 系统需求
填入当前 Steam 字段。若未来增加 Windows depot，再补构建验证与字段。

## 4. 商店素材：仓库内已备好，owner 上传并在后台标注

| 素材 | 仓库文件 | 上传/后台动作 |
| :--- | :--- | :--- |
| Header Capsule 920×430 | `docs/store-assets/capsules/header-capsule.png` | Categories：Base Capsule |
| Small Capsule 462×174 | `docs/store-assets/capsules/small-capsule.png` | 自动生成小图也需清晰可读 |
| Main Capsule 1232×706 | `docs/store-assets/capsules/main-capsule.png` | 商店主页轮播 |
| Vertical Capsule 748×896 | `docs/store-assets/capsules/vertical-capsule.png` | 竖版位置 |
| Library Capsule 600×900 | `docs/store-assets/capsules/library-capsule.png` | Library assets |
| Library Header 920×430 | `docs/store-assets/capsules/library-header.png` | Library assets（Required） |
| Library Hero 3840×1240 | `docs/store-assets/capsules/library-hero.png` | 无文字，中心 860×380 安全区 |
| Library Logo 1280×720 RGBA | `docs/store-assets/capsules/library-logo.png` | 透明背景，完整 `Yiuf Player` |
| Page Background 1438×810（可选） | `docs/store-assets/capsules/page-background.png` | 低对比氛围图 |
| App Icon 184×184 JPG | `docs/store-assets/icons/app-icon.jpg` | Community/Client Icons |
| Shortcut Icon 256×256 PNG | `docs/store-assets/icons/shortcut-icon.png` | Community/Client Icons |
| 截图 12 张 1920×1080 | `docs/store-assets/screenshots/` | 至少 5 张标 **Gameplay**（06/09/10/11/12），建议全部标 All Ages；不要加营销文字 |
| 真实 gameplay 预告片 | `docs/store-assets/trailer/yiufplayer-trailer.mp4` | 上传后 Trailer 分类标 **Gameplay**；可设置首支可见 trailer 自动生成 6 秒 microtrailer；建议先上传此支（前两支会排在截图前） |

逐项规格与校验见 [`store-assets/README.md`](store-assets/README.md)；素材说明和
官方链接见 [`STEAM-STORE-CHECKLIST.md`](STEAM-STORE-CHECKLIST.md)。上传前用
`python3 scripts/check_store_assets.py` 复核。

## 5. 内容调查 / IARC / 合规信息（草稿另见专门文档）

- 内容调查问卷三部分与 IARC 草稿见
  [`STEAM-CONTENT-SURVEY-DRAFT.md`](STEAM-CONTENT-SURVEY-DRAFT.md)。
- **需要 owner 在 Steamworks 后台亲自填写并提交**；agent 不提交、不登录。
- 简述：无内置成人/暴力/赌博等成熟内容；无 Pre-Generated / Live-Generated AI
  内容（商店素材为程序化脚本生成/程序真实界面录制，不是生成式 AI 成品）；
  可加载用户自己的媒体/JS 插件与用户配置的网络源，内容调查中如实说明。

## 6. GPL-3.0 源码声明

仓库根目录 [`THIRD-PARTY-NOTICES.md`](../THIRD-PARTY-NOTICES.md) 第 0 节已写明：

    https://github.com/yiuf63/YiufPlayer

发布包与 Steam depot 均随附 `THIRD-PARTY-NOTICES.md`、`LICENSE`、`licenses/`；
`scripts/prepare-steampipe.py` 会检查源码链接在 depot 公告中。**owner 需确保公开
仓库在发布期间可访问**（GPL-3.0 §6 的源码获取义务）；无需把任何个人信息写进仓库。

## 7. 仍需 owner 本人完成的硬性事项（agent 不能代办）

- [ ] Steamworks 账号、NDA / Steam Distribution Agreement、身份验证；
- [ ] Steam Direct $100 费用与 21 天等待期；
- [ ] 税务问卷 / 银行收款账户（需要真实个人/主体信息，不入库）；
- [ ] 创建/确认 app、真实 AppID / DepotID、Linux depot 与 launch option（`run.sh`）；
- [ ] 上传商店素材并设置截图分类（Gameplay/All Ages）、trailer 分类（Gameplay）；
- [ ] 定价、区域定价、发售日、Coming Soon、审核提交；
- [ ] 内容调查问卷 / IARC / 年龄分级提交；
- [ ] 通过 Steam 客户端安装构建并运行 ≥5 分钟（需要真实 Steam/SteamOS 环境）；
- [ ] Steam Deck 真机/Steam Input 验证（当前无实机；不要宣称已获 Deck Verified）。
