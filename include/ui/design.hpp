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
// 设计取向（对齐 Jellyfin / Infuse / Apple TV 等电视端影音软件）：
//   · 表面分层：炭黑背景 → 石板卡片 → 悬浮面板，靠明度而不是描边分层
//   · 单一强调色（天蓝 #6FC7FF），只在主操作、焦点环、进度条上出现
//   · 克制圆角（6/8/12）与 4 倍数间距，卡片全幅铺图、文字叠在底部压暗上
//   · 字重两档：Regular 正文 / Strong 标题（resources/font/font-bold.ttf）
//
// OLED / 浅色变体由 muvik_theme 的 ThemeKind 决定，色板自动切换。

#include <string>

#include <borealis/core/theme.hpp>
#include <borealis/extern/nanovg/nanovg.h>

namespace brls { class View; }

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
    NVGcolor warm;          // 提示/提醒色（未配置刮削器、低干扰提示）
    NVGcolor scrim;         // 浮层压暗底（浅色主题是暖白，见 kLight 注释）
    float scrimAlpha;       // 压暗底的使用浓度（深色 0.68 / 浅色 0.70）
    NVGcolor textDisabled;  // 禁用态文字（角色色：深 #596674 / 浅 #91A0AC）
};

const Palette& palette();

// 当前是否处于「鼠标悬停」状态（InputType::MOUSE 且 Application 记录的
// hover 目标就是该视图）。与 isFocused() 分离：悬停不改变导航焦点。
bool isMouseHovered(const brls::View* view);

// 是否绘制键盘/手柄焦点环。鼠标模式下只显示悬停描边（1dp），
// 隐藏旧的导航焦点环，但逻辑焦点保持不变；下一次方向键/手柄输入恢复。
bool showFocusRing(brls::View* view);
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
// v4「放映室」圆角：小元件 9、卡片/列表 14、主视觉/大容器 22。
// 大圆角会让密集卡片排布里出现多余负空间；胶囊只留给标签/主按钮。
namespace radius {
constexpr float sm   = 9.0f;   // 小元件：角标、缩略图
constexpr float md   = 14.0f;  // 卡片
constexpr float lg   = 22.0f;  // 大容器 / 主视觉（v4「放映室」）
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
// 字体资源有两个 OFL 字重：font.ttf（Regular）与 font-bold.ttf（Bold）。
// Strong 优先用真 Bold；真 Bold 加载不到时退回 `nvgFontDilate` 模拟加粗，
// 两条路都保留（不同平台资源打包路径不同）。
// 只有两档：Regular 正文 / Strong 标题、当前选中项。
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
