#include "activity/player_drawer_activity.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include <borealis/core/touch/tap_gesture.hpp>
#include <borealis/views/scrolling_frame.hpp>

#include "ui/design.hpp"
#include "utils/i18n.hpp"
#include "view/media_cell.hpp"
#include "view/tool_button.hpp"

namespace muvik {

namespace {

constexpr float kPanelWidthRatio = 0.30f;

class DrawerPanel : public brls::Box {
public:
    DrawerPanel() {
        this->setAxis(brls::Axis::COLUMN);
        this->setFocusable(false);
        this->setPadding(22.0f, 20.0f, 16.0f, 20.0f);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const auto& pal = ui::palette();
        if (width > 2.0f && height > 2.0f) {
            nvgBeginPath(vg);
            nvgRoundedRectVarying(vg, x, y, width, height,
                                  ui::radius::lg, 0.0f, 0.0f, ui::radius::lg);
            nvgFillColor(vg, pal.surfaceRaised);
            nvgFill(vg);
            // 左缘描边 + 顶部微弱高光
            ui::strokeRoundRect(vg, x, y + 0.5f, width, height - 1.0f,
                                ui::radius::lg, ui::rgba(pal.outline, 0.75f), 1.0f);
        }
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }
};

class DrawerRoot : public brls::Box {
public:
    DrawerRoot(DrawerPanel* panel, brls::View* focus_target)
        : panel_(panel), focus_target_(focus_target) {
        this->setAxis(brls::Axis::ROW);
        this->setJustifyContent(brls::JustifyContent::FLEX_END);
        this->setAlignItems(brls::AlignItems::FLEX_START);
        this->setFocusable(false);
        this->addView(panel_);
        this->addGestureRecognizer(new brls::TapGestureRecognizer(
            [this](brls::TapGestureStatus status, brls::Sound* sound) {
                (void)sound;
                if (status.state != brls::GestureState::END) return;
                if (!panel_) return;
                const float px = status.position.x - this->getX();
                if (px < this->getWidth() - panel_->getWidth()) {
                    brls::Application::popActivity();
                }
            }));
    }

    // 抽屉之外的遮罩整块可命中（点遮罩关闭）；面板内部交给子视图。
    brls::View* hitTest(brls::Point point) override {
        if (this->getAlpha() == 0.0f ||
            this->getVisibility() != brls::Visibility::VISIBLE)
            return nullptr;
        const float px = point.x - this->getX();
        if (panel_ && px >= this->getWidth() - panel_->getWidth()) {
            return brls::Box::hitTest(point);
        }
        return this->getFrame().pointInside(point) ? this : nullptr;
    }

    brls::View* getDefaultFocus() override {
        if (focus_target_ && !brls::Application::isViewDead(focus_target_))
            return focus_target_;
        return brls::Box::getDefaultFocus();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const auto& pal = ui::palette();
        // 半透明遮罩压暗视频，但保留画面可辨识；右侧抽屉不遮住主体画面。
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, ui::rgba(pal.scrim, 0.40f));
        nvgFill(vg);
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }

private:
    DrawerPanel* panel_ = nullptr;
    brls::View* focus_target_ = nullptr;
};

} // namespace

PlayerDrawerActivity::PlayerDrawerActivity(std::string title, std::string subtitle,
                                           std::vector<PlayerDrawerRow> rows,
                                           size_t initial_focus)
    : title_(std::move(title)), subtitle_(std::move(subtitle)),
      rows_(std::move(rows)), initial_focus_(initial_focus) {}

PlayerDrawerActivity::~PlayerDrawerActivity() = default;

brls::View* PlayerDrawerActivity::createContentView() {
    const float content_w = brls::Application::contentWidth > 0.0f
                                ? static_cast<float>(brls::Application::contentWidth)
                                : 1280.0f;
    const float panel_w = std::clamp(content_w * kPanelWidthRatio, 380.0f, 520.0f);

    auto* panel = new DrawerPanel();
    panel->setWidth(panel_w);
    // 面板高度按内容计算（不再强制铺满整屏）：标题 52 + 间距 10 +
    // 每行 80 + 上下内边距 22/16，最小 360、最大视口 88%。
    const float content_h = static_cast<float>(
        brls::Application::contentHeight > 0 ? brls::Application::contentHeight : 720);
    const float needed = 22.0f + 52.0f + 10.0f + static_cast<float>(rows_.size()) * 80.0f + 16.0f;
    panel->setHeight(std::clamp(needed, 360.0f, content_h * 0.88f));

    // 标题区：标题 + 副标题 + 右上角关闭按钮
    auto* header = new brls::Box();
    header->setAxis(brls::Axis::ROW);
    header->setAlignItems(brls::AlignItems::CENTER);
    header->setWidthPercentage(100.0f);
    header->setHeight(52.0f);
    header->setMarginBottom(10.0f);

    auto* title_col = new brls::Box();
    title_col->setAxis(brls::Axis::COLUMN);
    title_col->setGrow(1.0f);
    auto* title_lbl = new brls::Label();
    title_lbl->setText(title_);
    title_lbl->setFontSize(ui::font::title());
    title_lbl->setTextColor(ui::palette().text);
    title_lbl->setSingleLine(true);
    title_lbl->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    title_col->addView(title_lbl);
    if (!subtitle_.empty()) {
        auto* sub = new brls::Label();
        sub->setText(subtitle_);
        sub->setFontSize(ui::font::caption());
        sub->setTextColor(ui::rgba(ui::palette().textDim, 0.9f));
        sub->setSingleLine(true);
        sub->setHorizontalAlign(brls::HorizontalAlign::LEFT);
        sub->setMarginTop(4.0f);
        title_col->addView(sub);
    }
    header->addView(title_col);

    auto* close_btn = new ToolButton("", ui::Icon::Close, 16.0f);
    close_btn->setWidth(44.0f);
    close_btn->setHeight(44.0f);
    close_btn->registerClickAction([](brls::View*) {
        brls::Application::popActivity();
        return true;
    });
    header->addView(close_btn);
    panel->addView(header);

    auto* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setWidthPercentage(100.0f);
    styleScrollingFrame(scroller);

    auto* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setWidthPercentage(100.0f);

    brls::View* focus_target = nullptr;
    size_t focus_index = std::min(initial_focus_, rows_.empty() ? 0 : rows_.size() - 1);
    for (size_t i = 0; i < rows_.size(); ++i) {
        auto& row = rows_[i];
        auto* cell = new MediaCell(row.icon, row.title, row.subtitle);
        cell->setHeight(80.0f);
        cell->setHorizontalInset(0.0f);   // 与抽屉标题同一条 20dp 左边线
        cell->setProgressBottomInset(7.0f);
        if (row.has_thumb) cell->setThumbnail(row.thumb, 80.0f, 45.0f);
        if (!row.badge.empty()) cell->setBadge(row.badge);
        if (row.progress >= 0.0f) cell->setProgress(row.progress);
        if (row.playing) {
            cell->setPlaying(true);
            cell->setPlayingLabel(i18n::tr("player.playing_state", "播放中"));
        }
        if (row.selected) cell->setSelected(true);
        const bool close = row.close_on_activate;
        auto cb = row.on_activate;
        cell->registerClickAction([close, cb](brls::View*) {
            if (close) {
                // 关闭抽屉会走 Activity 出栈/延迟销毁；放到下一帧再执行，
                // 避免当前点击回调所在的 cell 先于回调返回被释放。
                brls::sync([cb]() {
                    brls::Application::popActivity();
                    if (cb) cb();
                });
            } else if (cb) {
                cb();
            }
            return true;
        });
        list->addView(cell);
        if (i == focus_index) focus_target = cell;
    }

    scroller->setContentView(list);
    panel->addView(scroller);

    auto* root = new DrawerRoot(panel, focus_target);
    focus_target_ = focus_target;
    root->registerAction(i18n::tr("common.close", "关闭"),
                         brls::ControllerButton::BUTTON_B,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         },
                         false, false, brls::SOUND_BACK);
    root->registerAction(i18n::tr("hints/back", "返回"),
                         brls::ControllerButton::BUTTON_BACK,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         }, true);
    return root;
}

} // namespace muvik
