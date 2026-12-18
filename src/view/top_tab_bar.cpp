#include "view/top_tab_bar.hpp"

#include "ui/design.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace muvik::view {

TopTabBar::TopTabBar() {
    this->setFocusable(false);
    this->setHeight(64.0f);

    // **点击标签切换页面。**
    //
    // 顶部标签栏是自绘控件，原先只接了一个 `on_select_` 回调、也写了
    // `tabAtPoint()` 命中测试，但**从没安装点击手势、也没人调
    // `on_select_`** —— 两者都是死代码。后果：点顶部标签毫无反应，
    // 只有侧栏和 L1/R1 能切页（第 236 轮核对）。
    //
    // `file_browser_activity.cpp` 里早就写了
    //     tabs->setOnSelect([this](int idx){ tab_frame_->focusTab(idx); });
    // 注释说「点击标签 → 交给 TabFrame 的原有链路」，但那条链路从没接上。
    //
    // TapGestureRecognizer 在 END 时才触发；用自定义构造拿到点击坐标
    //（屏幕坐标，与 getX()/getY() 同一坐标系），再由 tabAtPoint() 命中。
    this->addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus status, brls::Sound* sound) {
            (void)sound;
            if (status.state != brls::GestureState::END) return;
            const int idx = tabAtPoint(status.position.x - this->getX(),
                                       status.position.y - this->getY(),
                                       this->getWidth(), this->getHeight());
            if (idx < 0 || !on_select_) return;
            on_select_(idx);
        }));
}

// **非聚焦控件也必须能命中触摸。**
//
// borealis 的 `View::hitTest()` 开头就判 `if (!isFocusable()) return nullptr;`
// —— 而顶部标签栏刻意不参与手柄焦点（`setFocusable(false)`），结果真机/触控
// 点标签永远到不了本视图的 `gestureRecognizerRequest()`，只有测试钩子直接
// 调 gestureRecognizerRequest 才能切页。表现就是「电脑上脚本过、平板上点不动」。
// 这里按 frame 命中自己，真实触摸路径才与单测一致。
brls::View* TopTabBar::hitTest(brls::Point point) {
    if (this->getAlpha() == 0.0f ||
        this->getVisibility() != brls::Visibility::VISIBLE) {
        return nullptr;
    }
    return this->getFrame().pointInside(point) ? this : nullptr;
}

void TopTabBar::setTabs(std::vector<Tab> tabs) {
    tabs_ = std::move(tabs);
    if (active_ >= static_cast<int>(tabs_.size())) active_ = -1;
}

void TopTabBar::setActive(int index) {
    if (index < -1 || index >= static_cast<int>(tabs_.size())) return;
    active_ = index;
}

int TopTabBar::tabAtPoint(float lx, float ly, float width, float height) const {
    if (tabs_.empty()) return -1;
    const float cy = height * 0.5f;
    if (std::fabs(ly - cy) > TAB_H * 0.5f + 6.0f) return -1;

    // 用与 draw() 相同的布局公式计算每个标签的实际矩形
    std::vector<float> widths;
    widths.reserve(tabs_.size());
    float total = 0.0f;
    NVGcontext* vg = brls::Application::getNVGContext();
    for (const auto& t : tabs_) {
        const float tw = ui::textWidth(vg, ui::font::body(), t.label) + TAB_PAD_X * 2.0f;
        widths.push_back(tw);
        total += tw;
    }
    total += TAB_GAP * (static_cast<float>(tabs_.size()) - 1.0f);

    const float avail = width - BRAND_W - 220.0f;
    float cursor = BRAND_W + std::max(0.0f, (avail - total) * 0.5f);
    for (size_t k = 0; k < tabs_.size(); ++k) {
        if (lx >= cursor && lx <= cursor + widths[k]) return static_cast<int>(k);
        cursor += widths[k] + TAB_GAP;
    }
    return -1;
}

// 某个标签在**控件本地坐标**下的中心点，供自动化点击与命中测试用。
bool TopTabBar::tabCenterLocal(int index, float& out_x, float& out_y) {
    if (index < 0 || index >= static_cast<int>(tabs_.size())) return false;
    std::vector<float> widths;
    widths.reserve(tabs_.size());
    float total = 0.0f;
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg) return false;
    for (const auto& t : tabs_) {
        const float tw = ui::textWidth(vg, ui::font::body(), t.label) + TAB_PAD_X * 2.0f;
        widths.push_back(tw);
        total += tw;
    }
    total += TAB_GAP * (static_cast<float>(tabs_.size()) - 1.0f);
    const float avail = this->getWidth() - BRAND_W - 220.0f;
    float cursor = BRAND_W + std::max(0.0f, (avail - total) * 0.5f);
    for (int k = 0; k < index; ++k) cursor += widths[static_cast<size_t>(k)] + TAB_GAP;
    out_x = cursor + widths[static_cast<size_t>(index)] * 0.5f;
    out_y = this->getHeight() * 0.5f;
    return true;
}

void TopTabBar::draw(NVGcontext* vg, float x, float y, float width, float height,
                     brls::Style style, brls::FrameContext* ctx) {
    (void)style;
    (void)ctx;
    if (width < 200.0f || !vg) return;

    const auto& pal = ui::palette();
    const float cy = y + height * 0.5f;

    // ── 品牌区：掌机剪影 + ice 播放三角 + "Yiuf" ──
    //
    // 形状取自 resources/icon/logo-mark.svg（512 画布），这里按比例缩到 34px。
    // nanoVG 不能渲染 SVG，但那个文件的构成只有 4 个图元，直接重绘比引
    // 一个 SVG 解析器划算得多。
    {
        const float mark = 44.0f;
        const float mx = x + 6.0f;
        const float my = cy - mark * 0.5f;
        const float s = mark / 512.0f;

        // 机身 + 两个握把（深色底，与背景融合成剪影）
        auto rect = [&](float rx, float ry, float rw, float rh, float rr, NVGcolor c) {
            ui::fillRoundRect(vg, mx + rx * s, my + ry * s, rw * s, rh * s, rr * s, c);
        };
        // 机身用主文字色，屏幕用**真正的背景色**挖空（不写死旧深蓝，
        // 否则浅色主题下会变成一块突兀的深色补丁）。
        const NVGcolor body = pal.text;
        rect(96.0f, 170.0f, 320.0f, 150.0f, 56.0f, body);
        rect(92.0f, 248.0f, 104.0f, 104.0f, 44.0f, body);
        rect(316.0f, 248.0f, 104.0f, 104.0f, 44.0f, body);
        // 屏幕（用背景色挖空）
        rect(150.0f, 196.0f, 212.0f, 98.0f, 14.0f, pal.bg);
        // ice 播放三角
        nvgBeginPath(vg);
        nvgMoveTo(vg, mx + 220.0f * s, my + 202.0f * s);
        nvgLineTo(vg, mx + 220.0f * s, my + 288.0f * s);
        nvgLineTo(vg, mx + 294.0f * s, my + 245.0f * s);
        nvgClosePath(vg);
        nvgFillColor(vg, pal.accent);
        nvgFill(vg);
    }

    // 品牌字 "Yiuf" —— 粗体、紧字距；比标签大一号但不过分抢眼
    {
        const std::string brand = "Yiuf";
        const float brand_size = ui::font::title() + 2.0f;
        ui::text(vg, x + 6.0f + 44.0f + 14.0f, cy, brand_size, pal.text,
                 NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, brand, ui::Weight::Strong);
    }

    // ── 标签组 ──
    std::vector<float> widths;
    widths.reserve(tabs_.size());
    float total = 0.0f;
    for (const auto& t : tabs_) {
        const float tw = ui::textWidth(vg, ui::font::body(), t.label) + TAB_PAD_X * 2.0f;
        widths.push_back(tw);
        total += tw;
    }
    if (!tabs_.empty()) total += TAB_GAP * (static_cast<float>(tabs_.size()) - 1.0f);

    // 右侧给状态区留 220px
    const float avail = width - BRAND_W - 220.0f;
    const float cursor_start = x + BRAND_W + std::max(0.0f, (avail - total) * 0.5f);
    float cursor = cursor_start;

    const float tabY = cy - TAB_H * 0.5f;

    // 整组标签的胶囊底座。
    //
    // 视觉评审指出设计稿「四个 Tab 被包裹在一个统一的深色半透明胶囊底座中」，
    // 而当前实现各标签是浮在背景上的独立按钮，组的关系不明显。
    // 底座用比背景亮一档的色、半透明，既圈出「这是一组导航」，
    // 又不会抢走选中项的注意力。
    if (!tabs_.empty()) {
        const float pad_x = 8.0f;
        ui::fillRoundRect(vg, cursor - pad_x, cy - (TAB_H + 8.0f) * 0.5f,
                          total + pad_x * 2.0f, TAB_H + 8.0f,
                          (TAB_H + 8.0f) * 0.5f,
                          ui::rgba(pal.surface, 0.72f));
    }

    const bool is_light = pal.bg.r > 0.5f;
    const NVGcolor active_bg = is_light ? pal.accent : pal.text;
    const NVGcolor active_fg = is_light ? pal.accentInk : pal.accentInk;

    for (size_t i = 0; i < tabs_.size(); ++i) {
        const bool is_active = (static_cast<int>(i) == active_);
        const float r = TAB_H * 0.5f;

        if (is_active) {
            // 当前项：实心浅色胶囊 + 深色粗体字（聚焦不落在这里，不需要焦点环）
            ui::fillRoundRect(vg, cursor, tabY, widths[i], TAB_H, r, active_bg);
        }

        const NVGcolor fg = is_active
            ? active_fg
            : ui::rgba(pal.textDim, 0.88f);
        ui::text(vg, cursor + widths[i] * 0.5f, cy, ui::font::body(), fg,
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tabs_[i].label,
                 is_active ? ui::Weight::Strong : ui::Weight::Regular);

        cursor += widths[i] + TAB_GAP;
    }

    // L1 / R1 提示：设计稿在标签组两侧各画一个键位胶囊
    if (!tabs_.empty()) {
        // 实体按键观感：浅灰底 + 深色字。
        //
        // 视觉评审：「设计稿的 L1/R1 是高对比度的浅灰底黑字实体按键样式，
        // 当前实现只是暗淡的深灰底白字圆形，缺乏手柄按键的拟物特征」。
        // 圆角从全圆改成小圆角 —— 手柄肩键是方形键帽，不是圆形。
        const float cw = 42.0f;
        const float ch = 26.0f;
        const float cr = 7.0f;

        // 肩键提示压到「次要」层级：低饱和描边键帽，不再用抢眼的白底黑字。
        const bool light = pal.bg.r > 0.5f;
        const NVGcolor key_bg = light ? ui::rgba(pal.surfaceSunken, 0.9f)
                                      : ui::rgba(pal.surfaceRaised, 0.95f);
        const NVGcolor key_fg = light ? pal.textDim : pal.textDim;
        auto shoulder = [&](float bx, const char* label) {
            ui::fillRoundRect(vg, bx, cy - ch * 0.5f, cw, ch, cr, key_bg);
            ui::strokeRoundRect(vg, bx, cy - ch * 0.5f, cw, ch, cr,
                                ui::rgba(pal.outline, 0.9f), 1.0f);
            ui::text(vg, bx + cw * 0.5f, cy, ui::font::caption(), key_fg,
                     NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, label, ui::Weight::Strong);
        };
        shoulder(cursor_start - cw - 14.0f, "L1");
        shoulder(cursor + 4.0f, "R1");
    }
}

} // namespace muvik::view
