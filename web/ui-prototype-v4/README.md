# Yiuf Player v4 UI 原型

这是给产品评审和实现 agent 使用的**交互式视觉原型**，不是游戏资源、不是最终商店素材，
也不是实际播放器的第二套业务实现。

## 打开

```bash
python3 -m http.server 8899  # 在仓库根目录运行
```

打开 <http://localhost:8899/web/ui-prototype-v4/>。也可以直接双击 `index.html`；后者会从相对路径
读取仓库现有 Logo。工具栏可以切换：

- `Deck 1280×800`、`Desktop 1440×900`、`Compact 1024×640`
- `Dark`、`Light`、`OLED`
- `中文 / EN`

## 占位素材声明

原型中的渐变、几何图、片名、评分、时长、路径和存储容量都是演示数据。它们用于表达布局、
信息层级和状态，不代表最终内容，也没有被复制到 `resources/` 或发布包中。实现时优先使用
用户本地海报、刮削图片、视频抽帧和音频封面；没有图片时使用设计交接文档规定的无图状态。

## 双语与主题

原型刻意同时覆盖简体中文和 English，并提供 Dark / Light / OLED 三套检查入口。Steam 商店
上线版本必须在两种语言和三种主题下分别检查长文案、焦点、选中、禁用、对话框和底部手柄提示。
原型中的英文只是布局占位，不替代 `resources/i18n/en-US/muvik.json` 的正式翻译。

原型左上角直接引用仓库现有的 `resources/icon/logo.svg`；这版不另造一套临时 Logo。
如果要优化 Logo，应先在 `resources/icon/` 更新正式 SVG，再由原型和 Borealis 顶栏共同复用，
避免商店图、原型和应用内出现三个不同的品牌标记。

实现契约、页面顺序、默认焦点、触屏命中和验收清单见 [`DESIGN.md`](DESIGN.md)。
