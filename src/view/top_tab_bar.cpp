#include "view/top_tab_bar.hpp"

#include "ui/design.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace muvik::view {

TopTabBar::TopTabBar() {
    this->setFocusable(false);
    // 与 AppletFrame 的 header 高度（92）一致，品牌 / 标签 / 状态条
    // 统一落在同一条垂直中心线上（y + 46）。
    this->setHeight(92.0f);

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

TopTabBar::Layout TopTabBar::computeLayout(NVGcontext* vg, float width, float origin_x) const {
    Layout out;
    const bool narrow = width < 760.0f;
    const bool compact = width < 980.0f;
    out.pad_x = narrow ? 12.0f : (compact ? 17.0f : TAB_PAD_X);
    out.gap = narrow ? 4.0f : (compact ? 6.0f : TAB_GAP);
    out.show_shoulders = width >= 760.0f;
    out.show_brand_text = !narrow;
    if (vg) {
        for (const auto& t : tabs_) {
            const float font = narrow ? ui::font::detail() : ui::font::body();
            out.widths.push_back(ui::textWidth(vg, font, t.label) + out.pad_x * 2.0f);
            out.total += out.widths.back();
        }
    }
    if (!out.widths.empty())
        out.total += out.gap * (static_cast<float>(out.widths.size()) - 1.0f);

    // 标签组相对**整个屏幕**居中，而不是在「品牌区之后、状态区之前」
    // 的剩余空间里居中 —— 后者会让导航明显偏左（第 104 轮评审）。
    // 逻辑宽度恒定 1280；若窗口逻辑宽度更小则退回本地宽度的一半。
    const float screen_w = brls::Application::contentWidth > 0.0f
                               ? brls::Application::contentWidth
                               : (origin_x + width);
    float center_local = screen_w * 0.5f - origin_x;
    // 不能压到品牌区，也不能越过右侧状态区（状态区在 TopTabBar 之外，
    // 200 宽，占据屏幕右侧）。
    const float brand_right = out.show_brand_text ? 128.0f : 62.0f;
    const float max_right = width - (narrow ? 4.0f : 6.0f);
    float start = center_local - out.total * 0.5f;
    if (start < brand_right + 8.0f) start = brand_right + 8.0f;
    if (start + out.total > max_right) start = std::max(brand_right + 8.0f, max_right - out.total);
    out.start = start;
    return out;
}

int TopTabBar::tabAtPoint(float lx, float ly, float width, float height) {
    if (tabs_.empty()) return -1;
    const float cy = height * 0.5f;
    if (std::fabs(ly - cy) > TAB_H * 0.5f + 6.0f) return -1;

    // 用与 draw() 相同的布局公式计算每个标签的实际矩形
    NVGcontext* vg = brls::Application::getNVGContext();
    const Layout lay = computeLayout(vg, width, this->getX());
    float cursor = lay.start;
    for (size_t k = 0; k < lay.widths.size(); ++k) {
        if (lx >= cursor && lx <= cursor + lay.widths[k]) return static_cast<int>(k);
        cursor += lay.widths[k] + lay.gap;
    }
    return -1;
}

// 某个标签在**控件本地坐标**下的中心点，供自动化点击与命中测试用。
bool TopTabBar::tabCenterLocal(int index, float& out_x, float& out_y) {
    if (index < 0 || index >= static_cast<int>(tabs_.size())) return false;
    NVGcontext* vg = brls::Application::getNVGContext();
    if (!vg) return false;
    const Layout lay = computeLayout(vg, this->getWidth(), this->getX());
    float cursor = lay.start;
    for (int k = 0; k < index; ++k) cursor += lay.widths[static_cast<size_t>(k)] + lay.gap;
    out_x = cursor + lay.widths[static_cast<size_t>(index)] * 0.5f;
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
    NVGcontext* nvg = vg;
    const float local_x = x;    // draw 坐标与 getX() 同一逻辑坐标系
    (void)local_x;

    const Layout lay = computeLayout(nvg, width, x);

    // ── 品牌区：掌机剪影 + ice 播放三角 + "Yiuf" ──
    {
        const float mark = lay.show_brand_text ? 44.0f : 34.0f;
        const float mx = x + 6.0f;
        const float my = cy - mark * 0.5f;
        const float s = mark / 512.0f;

        auto rect = [&](float rx, float ry, float rw, float rh, float rr, NVGcolor c) {
            ui::fillRoundRect(vg, mx + rx * s, my + ry * s, rw * s, rh * s, rr * s, c);
        };
        const NVGcolor body = pal.text;
        rect(96.0f, 170.0f, 320.0f, 150.0f, 56.0f, body);
        rect(92.0f, 248.0f, 104.0f, 104.0f, 44.0f, body);
        rect(316.0f, 248.0f, 104.0f, 104.0f, 44.0f, body);
        rect(150.0f, 196.0f, 212.0f, 98.0f, 14.0f, pal.bg);
        nvgBeginPath(vg);
        nvgMoveTo(vg, mx + 220.0f * s, my + 202.0f * s);
        nvgLineTo(vg, mx + 220.0f * s, my + 288.0f * s);
        nvgLineTo(vg, mx + 294.0f * s, my + 245.0f * s);
        nvgClosePath(vg);
        nvgFillColor(vg, pal.accent);
        nvgFill(vg);
    }

    if (lay.show_brand_text) {
        const std::string brand = "Yiuf";
        const float brand_size = ui::font::title() + 2.0f;
        ui::text(vg, x + 6.0f + 44.0f + 14.0f, cy, brand_size, pal.text,
                 NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, brand, ui::Weight::Strong);
    }

    // ── 标签组 ──
    const std::vector<float>& widths = lay.widths;
    const float total = lay.total;
    const float cursor_start = x + lay.start;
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

    // 鼠标悬停高亮：标签栏不参与手柄焦点，但桌面鼠标移到标签上
    // 应该能看到可点击反馈（浅一档胶囊底 + 文字提亮）。
    int hover_tab = -1;
    if (brls::Application::getInputType() == brls::InputType::MOUSE) {
        const brls::Point mp = brls::Application::getMousePosition();
        if (mp.x >= x && mp.x <= x + width && mp.y >= y && mp.y <= y + height) {
            hover_tab = tabAtPoint(mp.x - x, mp.y - y, width, height);
        }
    }

    const float label_font = width < 760.0f ? ui::font::detail() : ui::font::body();
    for (size_t i = 0; i < tabs_.size(); ++i) {
        const bool is_active = (static_cast<int>(i) == active_);
        const bool is_hover = (static_cast<int>(i) == hover_tab) && !is_active;
        const float r = TAB_H * 0.5f;

        if (is_active) {
            // 当前项：实心浅色胶囊 + 深色粗体字（聚焦不落在这里，不需要焦点环）
            ui::fillRoundRect(vg, cursor, tabY, widths[i], TAB_H, r, active_bg);
        } else if (is_hover) {
            ui::fillRoundRect(vg, cursor, tabY, widths[i], TAB_H, r,
                              ui::rgba(pal.surfaceRaised, 0.92f));
            ui::strokeRoundRect(vg, cursor, tabY, widths[i], TAB_H, r,
                                ui::rgba(pal.accent, 0.45f), 1.0f);
        }

        const NVGcolor fg = is_active
            ? active_fg
            : (is_hover ? pal.text : ui::rgba(pal.textDim, 0.88f));
        ui::text(vg, cursor + widths[i] * 0.5f, cy, label_font, fg,
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, tabs_[i].label,
                 is_active ? ui::Weight::Strong : ui::Weight::Regular);

        cursor += widths[i] + lay.gap;
    }

    // L1 / R1 提示：窄屏收起，避免和标签/品牌重叠。
    if (!tabs_.empty() && lay.show_shoulders) {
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
        // 键鼠模式：肩键提示同步换成对应的键盘 Q / E，避免 PC 用户
        // 看到无法按的 L1/R1（它们只在手柄上存在）。
        // 与底部 Hint 共用同一份防抖后的「最后输入设备」，避免同一帧里
        // 顶部显示 Q/E 而底部仍是 A/B 的混用。
        const auto inputType = brls::Application::getHintInputType();
        const bool keyMouse = inputType == brls::InputType::KEYBOARD ||
                              inputType == brls::InputType::MOUSE;
        const int dev = inputType == brls::InputType::KEYBOARD ? 1
                      : (inputType == brls::InputType::MOUSE ? 2 : 0);
        if (dev != last_hint_device_) {
            last_hint_device_ = dev;
            brls::Logger::info("[hints] 顶部导航提示设备={}",
                               dev == 1 ? "KEYBOARD" : (dev == 2 ? "MOUSE" : "GAMEPAD"));
        }
        shoulder(cursor_start - cw - 10.0f, keyMouse ? "Q" : "L1");
        shoulder(cursor_start + total + 10.0f, keyMouse ? "E" : "R1");
    }
}

} // namespace muvik::view
