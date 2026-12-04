# 内置刮削方案（2026-12）

本文不写"应该做一个内置刮削器"这种结论，而是把实测到的事实、
三条可走路线的代价、以及我建议的选择摆清楚，供决策。

---

## 一、现状：没有任何内置刮削

代码里 `grep -i "builtin\|内置" src/plugin/` 无结果。刮削 100% 依赖用户
自行安装插件（`.dylib` / `.so` / JS 包）。

仓库里已有三个示例，但都没打包进发行版：

| 示例 | 类型 | 状态 |
| :--- | :--- | :--- |
| `examples/tmdb_scraper_plugin` | JS | 137 行，功能完整，**需要 API Key** |
| `examples/demo_js_plugin` | JS | 三合一演示，无真实数据 |
| `examples/demo_plugin` | 原生 C | ABI 示例，无真实数据 |

**用户首次打开软件，刮削功能是不可用的**——他会看到"尚未安装刮削器插件"，
而安装需要自己找插件、自己放进目录。这是当前最大的开箱即用缺口。

---

## 二、实测：有哪些免 Key 的元数据源

我在本机直连（代理不可用，直连可达）逐个测了一遍。

### 可用的

**豆瓣 `subject_suggest`**（实测 HTTP 200）

```
GET https://movie.douban.com/j/subject_suggest?q=<urlencode>
Header: User-Agent: Mozilla/5.0 ...
```

返回示例（查询「星际穿越」）：

```json
[{"title":"星际穿越","year":"2014","type":"movie","id":"1889243",
  "sub_title":"Interstellar",
  "img":"https://img3.doubanio.com/view/photo/s_ratio_poster/public/p2614988097.jpg",
  "url":"https://movie.douban.com/subject/1889243/?..."}]
```

- 免 Key、中文、有海报、有年份、有英文名
- **没有简介、没有评分**（详情接口 `m.douban.com/rexxar/api/v2` 返回
  `invalid_request_1287`，需要额外鉴权参数，未攻破）

**TVmaze**（实测 HTTP 200，15 KB）

- 免 Key，但**只有英文剧集**；中文查询「流浪地球」返回 0 条
- 无电影

### 不可用的

| 源 | 实测结果 |
| :--- | :--- |
| TMDB | 无 Key 时 API 直接拒绝 |
| 豆瓣 `api.douban.com/v2` | HTTP 403，`invalid_apikey` |
| iTunes Search | HTTP 200 但结果为空（`resultCount: 0`） |
| 中文 Wikipedia REST | 连接超时 |

### 结论

**没有"免 Key 且数据完整"的源。** 完整元数据（简介 / 评分 / 多语言）
目前只能通过 TMDB，而它必须带 Key。

---

## 三、三条可走的路

### 方案 A：内置 TMDB 插件，用户填自己的免费 Key

**做法**

把 `examples/tmdb_scraper_plugin` 打进发行包，落到
`AppPaths::pluginsDir()`；首次刮削时若检测到 `api_key` 为空，
弹一个引导页说明"去 themoviedb.org 免费申请，约 2 分钟"。

**代价**

- 用户仍需做一次手动操作（注册 + 拿 Key）
- TMDB 在中大陆地区需要代理才可访问（本项目已有 WebDAV 走代理的先例，
  但没有通用代理配置）
- 数据最完整：简介、评分、海报、多语言、剧集结构

**工作量**：小。插件已存在，主要是打包 + 引导 UI。

### 方案 B：内置豆瓣免 Key 源

**做法**

新写一个 JS 插件，走 `subject_suggest` 出候选（片名/年份/海报），
详情字段留空。

**代价**

- **只有海报和年份，没有简介和评分**——刮削后详情页会显得空
- 这是豆瓣的站内接口，不是公开 API：可能随时改、可能限流、
  可能按 IP 封。写进发行版等于把稳定性押在别人的非公开接口上
- 授权不明确：数据来自豆瓣，分发其内容有法律风险（对比 TMDB 有明确
  API 条款）

**工作量**：小（约 120 行 JS），但**运维风险最高**。

### 方案 C：豆瓣兜底 + TMDB 增强

**做法**

默认启用豆瓣插件（免 Key，立刻可用）；用户若配置了 TMDB Key，
刮削时优先用 TMDB，失败或未配置则退回豆瓣。

**代价**

- 同时承担方案 A 和 B 的风险
- 需要在插件层做"优先级 + 字段合并"（豆瓣给海报、TMDB 给简介？）
  —— 合并策略本身容易出 bug

**工作量**：最大。

---

## 四、我的建议

**先做方案 A，不做 B 和 C。**

理由：

1. **数据完整性优先**。刮削的价值在简介、评分、剧集结构。只给海报和
   年份，用户会觉得"刮了跟没刮差不多"——而方案 B 恰好只能给这些。

2. **稳定性押注不同**。方案 A 押 TMDB 的公开 API（有条款、有版本承诺）；
   方案 B 押豆瓣的站内接口（无承诺）。把发行版的默认刮削功能建在
   非公开接口上，等于给自己埋一个"某天突然全都刮不出来"的定时炸弹。

3. **"开箱即用"的定义可以分层**。完全的零配置做不到（没有免 Key
   且完整的源）。但"内置插件 + 一次引导 + 之后一直可用"已经很接近，
   比现在的"什么都没有"好得多。

4. 方案 B 的授权风险不适合一个 **GPL-3.0 公开发行**的项目。

### 如果一定要中文开箱即用

那需要自建一个刮削服务（代理 TMDB/Wikipedia 并做中文映射）。
这不是插件层能解决的，是一项独立的基础设施工作，需要长期运维成本。
**不建议**在没有稳定用户量的情况下做。

---

## 五、方案 A 的落地步骤（若采纳）

1. **打包**：把 `examples/tmdb_scraper_plugin` 复制到安装包的
   `plugins/` 目录。需确认三平台（macOS / Linux / Android）的资源
   打包脚本都覆盖到 —— Android 走 romfs，需要额外的解包到缓存逻辑。

2. **首次引导**：`scrapeItem()` 里检测 `api_key` 为空时，弹一个说明
   对话框，含：
   - 为什么需要 Key（TMDB 的要求）
   - 申请步骤（3 步截图或文字）
   - "稍后再说"按钮

3. **可测试性**：插件的行为目前只有集成验证（需要真实网络 + Key）。
   建议给 `JSPlugin::scrapeSearch` 加一个可注入 HTTP mock 的入口，
   否则这个功能会成为"没有自动化测试覆盖"的黑洞。

4. **失败兜底**：TMDB 不可达（大陆网络）时，给出明确提示而不是
   "未找到匹配的影片信息"（后者会让用户以为是片名问题）。

---

## 六、待你决定的问题

1. 接受"用户需自己申请 Key"这个门槛吗？
2. 如果接受，是否同时接受"大陆网络可能连不上 TMDB"这个现实？
3. 方案 B 的授权风险，你是否愿意承担？（我的建议是不）

---

## 附：实测命令与原始输出

```bash
# 豆瓣建议接口（可用）
Q=$(python3 -c "import urllib.parse;print(urllib.parse.quote('星际穿越'))")
curl -sS -H "User-Agent: Mozilla/5.0 (Macintosh)" \
  "https://movie.douban.com/j/subject_suggest?q=$Q"
# → [{"title":"星际穿越","year":"2014","type":"movie","id":"1889243",...}]

# 豆瓣详情接口（不可用）
curl -sS "https://m.douban.com/rexxar/api/v2/movie/1889243"
# → {"msg":"invalid_request_1284","code":1287}

# TVmaze（可用但只有英文剧集）
curl -sS "https://api.tvmaze.com/search/shows?q=matrix"   # 10 条
curl -sS "https://api.tvmaze.com/search/shows?q=%E6%B5%81%E6%B5%AA%E5%9C%B0%E7%90%83"  # 0 条

# iTunes（返回空）
curl -sS "https://itunes.apple.com/search?term=matrix&media=movie&limit=2"
# → {"resultCount":0,"results":[]}
```
