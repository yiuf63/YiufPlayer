# 字体清单与授权

| 文件 | 字体 | 授权 | 用途 |
| :--- | :--- | :--- | :--- |
| `font.ttf` | Noto Sans SC Regular | OFL 1.1 | 界面正文 |
| `font-medium.otf` | Noto Sans SC Medium | OFL 1.1 | 预留（当前未使用） |
| `font-bold.otf` | Noto Sans SC Bold | OFL 1.1 | 标题 / 强调 |
| `emoji.ttf` | Noto Emoji | OFL 1.1 | 表情符号 |
| `switch_font.ttf` | Nintendo UDSG（派生） | 随 borealis | Switch 主题字体 |

`LICENSE.txt` 是 Adobe Source 的 OFL 全文；`LICENSE-NOTO.txt` 是 Noto CJK 的 OFL 全文。
两者内容同为 SIL Open Font License 1.1。

## 为什么 font-bold.otf 是子集

完整 Noto Sans SC Bold 有 30890 个码位、8.5 MB。两个字重全量加入会让
分发包增加 17 MB，对掌机不可接受。

子集化到 **GB2312 字符集**（7445 字 + ASCII + 常用标点），每个 1.7 MB，
共增 3.4 MB。

### 代价（必须知道）

GB2312 之外的生僻字**显示为方块**。GB2312 覆盖 6763 个汉字，
是 1980 年的国标基本集；现代片名里罕见字（如「龘」「犇」）以及
部分人名用字不在其中。

如果实际使用中遇到方块，有两个选择：

1. 改用完整字体（+17 MB）
2. 按需扩充子集：把遇到的字加进字符表重新生成

重新生成的命令见 `scripts/subset-fonts.sh`。

## 为什么需要第二个字重文件

原先只有一个字重（Noto Sans SC Regular，usWeightClass=400，非可变字体），
标题做不出层次。曾用 `nvgFontDilate` 模拟加粗，但它是位图膨胀：

| 方案 | 每行笔画段数 | 墨量 |
| :--- | ---: | ---: |
| 无加粗 | 18.8 | 493 |
| dilate=1（模拟） | 14.1 | 1431 |
| 真 Bold | 18.7 | 855 |

模拟加粗虽然墨量更高，但**笔画开始合并**（段数 14.1 < 18.8），
小字号下会糊；真字重加粗的同时保持笔画分离。

`ui::text()` 优先用真字重，加载不到时退回 `nvgFontDilate` 模拟。
