#include <functional>
#include <string>
#include <vector>
#include "view/view_sheet.hpp"

#include <borealis/core/touch/tap_gesture.hpp>

#include "model/library_view_options.hpp"
#include "ui/design.hpp"
#include "utils/i18n.hpp"
#include "view/tool_button.hpp"

namespace muvik {

namespace {

constexpr float PANEL_W = 500.0f;
constexpr float PANEL_BOTTOM = 88.0f;
constexpr float PAD = 20.0f;
constexpr float ROW_H = 44.0f;
constexpr float LABEL_W = 56.0f;

// Box 本身不画背景（borealis 里只有 Rectangle 画），而这一层需要
// 「圆角 + 半透明」的底。重写 draw：先铺底，再交给基类画子项。
class CardBox : public brls::Box {
public:
    CardBox(float radius, NVGcolor color) : radius_(radius), color_(color) {}

    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        if (width > 0.5f && height > 0.5f) {
            ui::fillRoundRect(vg, x, y, width, height, radius_, color_);
        }
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }

private:
    float radius_;
    NVGcolor color_;
};

brls::Label* makeLabel(const std::string& text, float size, NVGcolor color) {
    auto* l = new brls::Label();
    l->setText(text);
    l->setFontSize(size);
    l->setTextColor(color);
    l->setHorizontalAlign(brls::HorizontalAlign::LEFT);
    l->setVerticalAlign(brls::VerticalAlign::CENTER);
    l->setSingleLine(true);
    return l;
}

} // namespace

ViewSheet::ViewSheet(std::function<void()> on_change, std::function<void()> on_close)
    : on_change_(std::move(on_change)), on_close_(std::move(on_close)) {
    // 遮罩层：绝对定位铺满宿主（宿主是媒体库整页 library_root_）。
    // 不绝对定位的话，COLUMN 布局会给它分一个正常格子，把列表挤下去。
    const auto& pal = ui::palette();
    this->setPositionType(brls::PositionType::ABSOLUTE);
    this->setPositionTop(0.0f);
    this->setPositionLeft(0.0f);
    this->setPositionRight(0.0f);
    this->setPositionBottom(0.0f);
    this->setAxis(brls::Axis::COLUMN);
    this->setJustifyContent(brls::JustifyContent::FLEX_END);
    this->setAlignItems(brls::AlignItems::CENTER);
    // 点击遮罩空白处关闭。panel 自己吃掉点击，否则点面板也会关闭。
    //
    // **同时要挂 TapGestureRecognizer。**
    // `registerClickAction` 只注册 BUTTON_A 手柄动作；触屏点击由
    // TapGestureRecognizer 派发（见 application.cpp 的
    // gestureRecognizerRequest）。只挂 ClickAction 的话，手指点遮罩
    // 什么也不会发生（第 189 轮核对：ToolButton 与 ViewSheet 都漏了）。
    this->registerClickAction([this](brls::View*) {
        this->hide();
        return true;
    });
    this->addGestureRecognizer(new brls::TapGestureRecognizer(this));
    this->registerAction(i18n::tr("common.close", "关闭"), brls::ControllerButton::BUTTON_B,
                         [this](brls::View*) {
                             this->hide();
                             return true;
                         });
    // **BACK 的提示写「返回」，不要也叫「关闭」。**
    //
    // 实测（第 151 轮，从商店截图 05 的底部提示栏发现）：
    // B 与 BACK 都注册了「关闭」，提示栏就出现 **两个一模一样的「关闭」**
    // —— 用户看不出它们有什么区别，其中一个还是多余的视觉噪音。
    // 注释里说的「START 也不单独注册，否则出现两个一模一样的关闭」
    // 正是这个问题，但 B/BACK 这一对本身就还留着。
    //
    // 改法：BACK 用「返回」（`hints/back` 已有翻译），语义上它是
    // 「退出这个浮层」，与 B 的「关闭」在掌机上本来就是同一件事的两种叫法。
    this->registerAction(i18n::tr("hints/back", "返回"), brls::ControllerButton::BUTTON_BACK,
                         [this](brls::View*) {
                             this->hide();
                             return true;
                         });
    // START 也不单独注册：它和 BACK 语义重复，底部提示栏会出现
    // 两个一模一样的「关闭」，用户分不清。保留 BACK 与 B 足够 ——
    // 掌机上关闭浮层的习惯就是 B / Back。
    // **不要在这里注册 LB / RB。**
    //
    // 原本 LB 和 RB 也被绑成「关闭」，后果有两个：
    //   1. 浮层打开时按 L1/R1 不会切标签页，而是把浮层关掉
    //   2. 底部提示栏出现四个一模一样的「关闭」，用户完全看不出
    //      B/BACK/START/L1/R1 有什么区别 —— 截图里特别明显
    //
    // 不注册即可让事件冒泡到宿主 FileBrowserActivity 的 L1/R1 处理，
    // 行为与浮层关闭时一致。

    // 面板：raised 表面 + 18 圆角 + 1px 描边（自绘在 draw 里，见下），
    // 外圈再压一层极淡的黑色阴影把浮层从遮罩里托起来。
    panel_ = new CardBox(ui::radius::lg + 6.0f, pal.surfaceRaised);
    panel_->setAxis(brls::Axis::COLUMN);
    panel_->setWidth(PANEL_W);
    panel_->setMarginBottom(PANEL_BOTTOM);
    panel_->setPadding(PAD);
    panel_->registerClickAction([](brls::View*) { return true; });
    // Muvik 补丁：面板必须自己吞掉 Tap 手势，否则点击面板空白处时
    // 事件冒泡到外层遮罩的 TapGestureRecognizer（关闭浮层）—— 点菜单
    // 面板反而把菜单点没了。这里挂一个空手势只用于中断冒泡；
    // 不传 panel_ 是避免空手势在每个按下/抬起都把焦点抢到面板默认子项。
    panel_->addGestureRecognizer(new brls::TapGestureRecognizer(
        [](brls::TapGestureStatus, brls::Sound*) {}));
    this->addView(panel_);
}

void ViewSheet::draw(NVGcontext* vg, float x, float y, float width, float height,
                     brls::Style style, brls::FrameContext* ctx) {
    if (width > 0.5f && height > 0.5f) {
        // 深色：55% 黑压暗；浅色：暖白「蒙纱」。原型用的是「压暗 + 虚化」，
        // nanoVG 没有 backdrop blur，压暗是能保留的那一半 —— 有它，
        // 这一屏的注意力才会落在菜单上。色值跟随主题色板。
        const auto& pal = ui::palette();
        ui::fillRoundRect(vg, x, y, width, height, 0.0f,
                          ui::rgba(pal.scrim, pal.scrimAlpha));
    }
    brls::Box::draw(vg, x, y, width, height, style, ctx);
}

void ViewSheet::show(brls::Box* parent) {
    if (open_) return;
    open_ = true;
    if (this->hasParent()) {
        this->getParent()->removeView(this, false);
    }
    parent->addView(this);
    // 打开后方向键立刻可用：焦点给第一枚胶囊，否则方向键还在
    // 操作遮罩背后的列表，用户看着菜单、移的却是卡片。
    rebuild();   // 重新构建以同步外部可能变化的选项
    if (!chips_.empty() && chips_.front().btn) {
        brls::Application::giveFocus(chips_.front().btn);
    } else if (panel_) {
        brls::Application::giveFocus(panel_->getDefaultFocus());
    }
}

brls::View* ViewSheet::getDefaultFocus() {
    if (!chips_.empty() && chips_.front().btn) {
        return chips_.front().btn;
    }
    if (panel_) return panel_->getDefaultFocus();
    return this;
}

brls::View* ViewSheet::getNextFocus(brls::FocusDirection direction, brls::View* currentView) {
    // 模态浮层焦点锁定：绝不允许焦点逃逸到 ViewSheet 遮罩外部的工具栏、侧边栏或媒体列表！
    (void)direction;
    (void)currentView;
    return nullptr;
}

brls::View* ViewSheet::getParentNavigationDecision(brls::View* from, brls::View* newFocus, brls::FocusDirection direction) {
    (void)from;
    (void)direction;
    if (!open_) return newFocus;
    if (!newFocus) return nullptr;

    // 检查 newFocus 是否属于本浮层内部视图（如各行胶囊、按钮）
    for (brls::View* v = newFocus; v != nullptr; v = v->getParent()) {
        if (v == this) return newFocus; // 属于浮层内部，允许获得焦点
    }

    // 目标在浮层外部（工具栏、侧边栏、底层媒体列表等），坚决拦截阻止逃逸
    return nullptr;
}

void ViewSheet::hide() {
    if (!open_) return;
    open_ = false;
    // free=false：hide() 往往是从本视图自己的点击回调里调进来的，
    // removeView 默认会 delete this —— 回调还没返回对象就没了。
    // 宿主持有本指针，detach 后下次 show() 复用。
    if (brls::Box* parent = this->getParent()) parent->removeView(this, false);
    if (on_close_) on_close_();
}

void ViewSheet::notifyChanged() {
    LibraryViewOptions::get().save();
    if (on_change_) on_change_();
}

void ViewSheet::syncChips() {
    for (auto& c : chips_) {
        if (c.btn) c.btn->setActive(c.is_active());
    }
    if (summary_) summary_->setText(LibraryViewOptions::get().summary());
}

brls::Box* ViewSheet::makeRow(
    const std::string& label,
    const std::vector<std::pair<std::string, std::function<bool()>>>& opts,
    std::function<void(size_t)> on_pick) {
    const auto& pal = ui::palette();

    auto* row = new brls::Box();
    row->setAxis(brls::Axis::ROW);
    row->setAlignItems(brls::AlignItems::CENTER);
    row->setHeight(ROW_H);
    row->setWidthPercentage(100.0f);

    auto* name = makeLabel(label, ui::font::caption(), pal.textMute);
    name->setWidth(LABEL_W);
    row->addView(name);

    for (size_t i = 0; i < opts.size(); ++i) {
        const bool on = opts[i].second();
        auto* chip = new ToolButton(opts[i].first, ui::Icon::None, 13.0f);
        chip->setCompact(true);
        chip->setActive(on);
        if (i + 1 < opts.size()) chip->setMarginRight(6.0f);

        const size_t idx = i;
        chip->registerClickAction([on_pick, idx](brls::View*) {
            on_pick(idx);
            return true;
        });
        row->addView(chip);

        // 记下判定函数而不是快照：选项变化后原地刷新亮灭，
        // 不重建视图 —— 重建会把正在处理这次点击的按钮本身删掉。
        chips_.push_back({chip, opts[i].second});
    }
    return row;
}

void ViewSheet::rebuild() {
    if (!panel_) return;
    chips_.clear();
    summary_ = nullptr;
    panel_->clearViews();

    auto& o = LibraryViewOptions::get();
    auto* p = &o;   // lambda 捕获指针：捕获局部引用在函数返回后是悬垂的
    const auto& pal = ui::palette();

    // ── 标题 + 当前摘要 ──
    {
        auto* head = new brls::Box();
        head->setAxis(brls::Axis::ROW);
        head->setAlignItems(brls::AlignItems::CENTER);
        head->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        head->setWidthPercentage(100.0f);
        head->setMarginBottom(2.0f);

        head->addView(makeLabel(i18n::tr("view_sheet.title", "视图与排序"), ui::font::title(), pal.text));

        auto* closeBtn = new ToolButton(i18n::tr("common.close", "关闭"), ui::Icon::Close, 13.0f);
        closeBtn->setCompact(true);
        closeBtn->registerClickAction([this](brls::View*) {
            hide();
            return true;
        });
        head->addView(closeBtn);
        panel_->addView(head);

        summary_ = makeLabel(p->summary(), ui::font::caption(), pal.textMute);
        summary_->setWidthPercentage(100.0f);
        summary_->setMarginBottom(8.0f);
        panel_->addView(summary_);
    }

    // ── 分组：结构是两层还是一层 ──
    panel_->addView(makeRow(i18n::tr("view_sheet.group", "分组"),
        {{i18n::tr("view_sheet.group_folder", "按文件夹"), [p]() { return p->group == LibraryGroup::Folder; }},
         {i18n::tr("view_sheet.group_flat", "全部平铺"), [p]() { return p->group == LibraryGroup::Flat; }}},
        [this, p](size_t i) {
            p->group = (i == 0) ? LibraryGroup::Folder : LibraryGroup::Flat;
            syncChips();
            notifyChanged();
        }));

    // ── 内容 ──
    panel_->addView(makeRow(i18n::tr("view_sheet.content", "内容"),
        {{i18n::tr("view_sheet.content_all", "视频与音乐"), [p]() { return p->content == LibraryContent::All; }},
         {i18n::tr("view_sheet.content_video", "仅视频"), [p]() { return p->content == LibraryContent::VideoOnly; }},
         {i18n::tr("view_sheet.content_audio", "仅音乐"), [p]() { return p->content == LibraryContent::AudioOnly; }}},
        [this, p](size_t i) {
            p->content = (i == 0) ? LibraryContent::All
                      : (i == 1) ? LibraryContent::VideoOnly
                                 : LibraryContent::AudioOnly;
            syncChips();
            notifyChanged();
        }));

    // ── 排序 ──
    panel_->addView(makeRow(i18n::tr("view_sheet.sort", "排序"),
        {{i18n::tr("view_sheet.sort_name", "名称"), [p]() { return p->sort == LibrarySort::Name; }},
         {i18n::tr("view_sheet.sort_recent", "最近添加"), [p]() { return p->sort == LibrarySort::Recent; }},
         {i18n::tr("view_sheet.sort_size", "大小"), [p]() { return p->sort == LibrarySort::Size; }},
         {i18n::tr("view_sheet.sort_progress", "进度"), [p]() { return p->sort == LibrarySort::Progress; }}},
        [this, p](size_t i) {
            p->sort = (i == 0) ? LibrarySort::Name
                   : (i == 1) ? LibrarySort::Recent
                   : (i == 2) ? LibrarySort::Size
                              : LibrarySort::Progress;
            syncChips();
            notifyChanged();
        }));

    // ── 筛选 ──
    panel_->addView(makeRow(i18n::tr("view_sheet.filter", "筛选"),
        {{i18n::tr("view_sheet.filter_all", "不限"), [p]() { return p->filter == LibraryFilter::All; }},
         {i18n::tr("view_sheet.filter_unfinished", "未看完"), [p]() { return p->filter == LibraryFilter::Unfinished; }},
         {i18n::tr("view_sheet.filter_finished", "已看完"), [p]() { return p->filter == LibraryFilter::Finished; }}},
        [this, p](size_t i) {
            p->filter = (i == 0) ? LibraryFilter::All
                      : (i == 1) ? LibraryFilter::Unfinished
                                 : LibraryFilter::Finished;
            syncChips();
            notifyChanged();
        }));

    // ── 分隔线 ──
    {
        auto* line = new CardBox(0.0f, ui::rgba(pal.outline, 0.7f));
        line->setWidthPercentage(100.0f);
        line->setHeight(1.0f);
        line->setMarginTop(6.0f);
        line->setMarginBottom(10.0f);
        panel_->addView(line);
    }

    // ── 底部：升降序 + 恢复默认 ──
    {
        auto* foot = new brls::Box();
        foot->setAxis(brls::Axis::ROW);
        foot->setAlignItems(brls::AlignItems::CENTER);
        foot->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        foot->setWidthPercentage(100.0f);

        auto* dirGroup = new brls::Box();
        dirGroup->setAxis(brls::Axis::ROW);
        dirGroup->setAlignItems(brls::AlignItems::CENTER);

        auto* asc = new ToolButton(i18n::tr("view_sheet.order_asc", "升序"), ui::Icon::None, 13.0f);
        asc->setCompact(true);
        asc->setMarginRight(6.0f);
        asc->setActive(!p->descending);
        asc->registerClickAction([this](brls::View*) {
            LibraryViewOptions::get().descending = false;
            syncChips();
            notifyChanged();
            return true;
        });
        dirGroup->addView(asc);
        chips_.push_back({asc, []() { return !LibraryViewOptions::get().descending; }});

        auto* desc = new ToolButton(i18n::tr("view_sheet.order_desc", "降序"), ui::Icon::None, 13.0f);
        desc->setCompact(true);
        desc->setActive(p->descending);
        desc->registerClickAction([this](brls::View*) {
            LibraryViewOptions::get().descending = true;
            syncChips();
            notifyChanged();
            return true;
        });
        dirGroup->addView(desc);
        chips_.push_back({desc, []() { return LibraryViewOptions::get().descending; }});

        foot->addView(dirGroup);

        auto* reset = new ToolButton(i18n::tr("view_sheet.reset", "恢复默认"), ui::Icon::None, 13.0f);
        reset->setCompact(true);
        reset->registerClickAction([this](brls::View*) {
            LibraryViewOptions::get().reset();
            syncChips();
            notifyChanged();
            return true;
        });
        foot->addView(reset);

        panel_->addView(foot);
    }
}

} // namespace muvik
