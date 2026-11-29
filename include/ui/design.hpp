#pragma once

// Muvik 视觉设计系统（design tokens + 绘制基元）。
//
// 为什么要有这一层：
//   重构前每个界面各自写颜色字面量、字号字面量、圆角字面量，
//   于是同一屏里出现 22/21/20/17/15 五种字号和三种边距，
//   视觉上没有体系，观感就是「拼出来的」。
//   这里把「色板 / 间距 / 圆角 / 字号 / 阴影」集中成唯一来源，
//   所有界面（列表、播放器 OSD、播放条）都只引用这里的 token。
//
// 设计取向（对齐电视端影音软件，而不是游戏机系统菜单）：
//   · 表面分层：背景 → 卡片 → 悬停/选中，三级色阶差异足够但不刺眼
//   · 唯一强调色（暖橙），只在「主操作 / 选中 / 进度」上出现
//   · 停顿感：卡片用 14px 圆角、间距用 4 的倍数，避免所有元素贴在一起
//   · 文字只用大小和明度分级，不依赖粗体（项目字体只有一个字重）
//
// OLED 变体（A 屏黑）由 deck_theme 的 ThemeKind 决定，色板自动切换。

#include <string>

#include <borealis/core/theme.hpp>
#include <borealis/extern/nanovg/nanovg.h>

namespace muvik::ui {

// ── 色板 ────────────────────────────────────────────────────────────────
// 字段按用途命名，而不是按颜色命名 —— 换配色时只改 cpp 里的常量。
struct Palette {
    NVGcolor bg;            // 页面背景
    NVGcolor surface;       // 一级卡片（列表行、面板）
    NVGcolor surfaceRaised; // 二级表面（悬停、弹层）
    NVGcolor surfaceSunken; // 凹陷（轨道底、占位块）
    NVGcolor outline;       // 细描边
    NVGcolor outlineStrong; // 强调描边（选中态）
    NVGcolor text;          // 主文字
    NVGcolor textDim;       // 副文字
    NVGcolor textMute;      // 辅助信息（时间、路径）
    NVGcolor accent;        // 强调色
    NVGcolor accentInk;     // 强调色上的文字（深色）
    NVGcolor accentSoft;    // 强调色低透明度（图标底、胶囊）
    NVGcolor danger;
    NVGcolor scrim;         // 浮层压暗底（浅色主题是暖白，见 kLight 注释）
    float scrimAlpha;       // 压暗底的使用浓度（深 0.55 / 浅 0.68）
};

const Palette& palette();
void setPalette(const Palette& p);
void resetPalette();

// 获取内置三种标准色板
const Palette& getBuiltinDarkPalette();
const Palette& getBuiltinOledPalette();
const Palette& getBuiltinLightPalette();

// ── 尺度 ────────────────────────────────────────────────────────────────
namespace space {
constexpr float xs  = 4.0f;
constexpr float sm  = 8.0f;
constexpr float md  = 12.0f;
constexpr float lg  = 16.0f;
constexpr float xl  = 24.0f;
constexpr float xxl = 32.0f;
} // namespace space

// 圆角分级。
//
// 数值取自设计稿 cinema-blue.html 的实际取值分布
//（border-radius 出现最多的是 8px / 4px / 7px / 9px / 5px / 6px）。
// 原值是 8 / 14 / 20 —— 明显更圆，观感上「像气泡」而不是「像卡片」。
// 小圆角是这类深色界面的通行选择：卡片多、密度高时，
// 大圆角会让相邻卡片之间出现难看的负空间。
namespace radius {
constexpr float sm   = 6.0f;   // 小元件：角标、缩略图
constexpr float md   = 8.0f;   // 卡片
constexpr float lg   = 12.0f;  // 大容器 / 主视觉
constexpr float pill = 999.0f;
} // namespace radius

// 字号（逻辑像素）——只有这五级，禁止再出现第六种。
//
// 为什么从 constexpr 常量改成函数：
//   掌机的握持距离差别很大。Deck 双手握持时屏幕离眼睛约 40cm，
//   TrimUI Smart Pro 更近；同一套字号在前者清晰、在后者偏小。
//   常量没法在运行时调，所以改成 `font::body()` 这样的取值函数，
//   内部乘以字号档位的系数。
//
// 兼容性：原来的写法是 `ui::font::body()`（无括号）。加括号是必须的，
// 编译器会把漏改的地方报成「函数指针不能隐式转 float」，
// 不会静默变成默认值 —— 这一点是选函数而不是全局变量的原因。
namespace font {

// 全局字号缩放。1.0 = 标准。
//
// 只影响**自绘文本**（ui::text / textClipped / 卡片文字）。
// borealis 的 Label 用 setFontSize() 设置，调用方传的是这里算出来的值，
// 所以同样会缩放。
//
// 用 inline 函数的静态局部变量缓存：scale 在运行期只在设置变更时改一次，
// 而字号读取散布在每帧的绘制里（一屏几十次 / 帧），
// 每次都走一次非 inline 的函数调用没必要。
float& scaleRef();          // 由 design.cpp 提供的存储
inline float scale() { return scaleRef(); }
void setScale(float s);

// 五级字号。
inline float display() { return 26.0f * scale(); } // 页面主标题
inline float title()   { return 20.0f * scale(); } // 大标题 / 播放器片名
inline float body()    { return 17.0f * scale(); } // 列表行主文字
inline float detail()  { return 14.0f * scale(); } // 副文字 / 元信息
inline float caption() { return 12.5f * scale(); } // 最小说明文字

} // namespace font

// ── 颜色工具 ────────────────────────────────────────────────────────────
NVGcolor rgba(NVGcolor c, float alpha);
NVGcolor mix(NVGcolor a, NVGcolor b, float t);
NVGcolor hex(unsigned int rgb, float alpha = 1.0f);
NVGcolor hex(const std::string& hexStr, float defaultAlpha = 1.0f);

// ── 动效工具 ────────────────────────────────────────────────────────────
//
// 全局只对外暴露一个缓动函数 easeOut(t)。
// 为什么只有这一种：本项目所有过渡都是「对用户操作做出响应」的短动画
// （焦点移动 120ms、OSD 显隐 240ms）。这类动画用缓出最自然——起步快、
// 立刻感到响应；收尾慢、不会显得顿住。bounce / elastic 会让每次按方向键
// 都像在晃，操作久了很累。
//
// 抽成纯函数的目的：可单测。此前这种缓动在视图里各写一遍
// `1 - (1-t)*(1-t)`，多处拷贝，改一处忘两处。
float easeOut(float t);   // 入参自动 clamp 到 0..1，返回 0..1

// ── 绘制基元 ────────────────────────────────────────────────────────────
void fillRoundRect(NVGcontext* vg, float x, float y, float w, float h,
                   float r, NVGcolor color);
void strokeRoundRect(NVGcontext* vg, float x, float y, float w, float h,
                     float r, NVGcolor color, float width = 1.0f);
void fillCircle(NVGcontext* vg, float cx, float cy, float r, NVGcolor color);
void strokeCircle(NVGcontext* vg, float cx, float cy, float r, NVGcolor color,
                  float width = 1.0f);

// 顶部 / 底部遮罩：三段落色，比两段线性渐变更接近电视端的「柔光压边」。
void scrimTop(NVGcontext* vg, float x, float y, float w, float h, float alpha);
void scrimBottom(NVGcontext* vg, float x, float y, float w, float h, float alpha);

// 胶囊标签（可选前置图标，返回实际宽度，便于排列）。
float drawPill(NVGcontext* vg, float x, float y, const std::string& label,
               float fontSize, NVGcolor bg, NVGcolor fg, float padX = 12.0f,
               float height = 28.0f);

// ── 呼吸式氛围光晕（Focus Engine）───────────────────────────────────────
// 针对 Steam Deck 与 OLED 屏幕调校的多层柔光漫射，
// 赋予获焦卡片如 Apple TV 般的硬件级悬浮与发光质感。
void drawFocusGlow(NVGcontext* vg, float x, float y, float w, float h, float r,
                   NVGcolor accent, float strength = 1.0f);

// ── 文本 ────────────────────────────────────────────────────────────────
// 所有文字绘制都走这里：统一字体、统一对齐语义，避免漏设字体导致整块空白
// （历史 bug：nvgFontFace("sans") 未注册，文字全部不绘制）。
float textWidth(NVGcontext* vg, float size, const std::string& s);
// 字重档位。
//
// 项目自带的中文字体（Adobe/Noto Source，OFL 1.1）**只有一个字重**
// （usWeightClass=400，非可变字体）。没有第二个字重文件，标题就做不出
// 「比正文重」的层次 —— 设计稿靠字重区分，这里只能靠字号。
//
// 解法是 nanoVG 的 `nvgFontDilate`：它在字体图集层面把字形位图膨胀，
// 得到视觉加粗（fontstash 的 fons__dilate()，真实生效，不是描边叠画）。
// 好处是不用重新打包字体、不增加分发体积，也不涉及字体授权。
//
// 只有两档：常规 / 强调。再多会让人怀疑「为什么这行比那行粗一点」，
// 而字重层次的意义是**明确区分层级**，不是调参数。
enum class Weight {
    Regular,   // 正文字重
    Strong,    // 标题、当前选中项、需要强调的数字
};

void text(NVGcontext* vg, float x, float y, float size, NVGcolor color,
          int align, const std::string& s, Weight weight = Weight::Regular);
// 超宽时截断并补省略号（按 UTF-8 码点裁剪，不会切出半个汉字）。
std::string ellipsize(NVGcontext* vg, float size, const std::string& s, float maxW);
// 绘制并返回实际占用宽度。
float textClipped(NVGcontext* vg, float x, float y, float size, NVGcolor color,
                  int align, const std::string& s, float maxW,
                  Weight weight = Weight::Regular);

// ── 等宽数字（Tabular Figures）──────────────────────────────────────────
// 时间与倒计时专用：所有数字按固定字间距槽位排版，
// 彻底消除秒数变化时因字符宽度不等带来的横向抖动。
float tabularTextWidth(NVGcontext* vg, float size, const std::string& s);
void tabularText(NVGcontext* vg, float x, float y, float size, NVGcolor color,
                 int align, const std::string& s);

} // namespace muvik::ui
