#include "view/virtual_keyboard.hpp"

#include "ui/design.hpp"
#include "utils/i18n.hpp"

#include <algorithm>
#include <functional>
#include <string>

namespace muvik::view {
namespace {

// 三页布局。第 0 页小写、第 1 页大写、第 2 页符号。
//
// 「全键盘」而不是 T9：掌机 1280×720 放得下，且输 URL 时高频用到
// / : . - 这些符号，放同一页能少翻两次。
const char* PAGE_LOWER[4][10] = {
    {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"},
    {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"},
    {"a", "s", "d", "f", "g", "h", "j", "k", "l", "-"},
    {"z", "x", "c", "v", "b", "n", "m", ".", "/", ":"},
};

const char* PAGE_UPPER[4][10] = {
    {"!", "@", "#", "$", "%", "^", "&", "*", "(", ")"},
    {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"},
    {"A", "S", "D", "F", "G", "H", "J", "K", "L", "_"},
    {"Z", "X", "C", "V", "B", "N", "M", ",", "?", ";"},
};

const char* PAGE_SYMBOL[4][10] = {
    {"+", "=", "[", "]", "{", "}", "<", ">", "|", "\\"},
    {"~", "`", "\"", "'", "(", ")", ";", ":", ",", "."},
    {"!", "@", "#", "$", "%", "^", "&", "*", "-", "_"},
    {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j"},
};

constexpr float KEY_W = 96.0f;
constexpr float KEY_H = 52.0f;
// 键宽 96 + 间隙 8 = 每列 104，10 列正好 1040。
// 行宽要与之对齐，否则按键和背景条会错开（实测第一版右边多出 40px 空隙）。
constexpr float KEY_GAP = 8.0f;
constexpr float ROW_W = (96.0f + 8.0f) * 10.0f;

} // namespace

VirtualKeyboard::VirtualKeyboard(std::string header, std::string initial, int maxLength)
    : header_(std::move(header)), initial_(std::move(initial)), max_length_(maxLength) {
    text_ = initial_;

    this->setAxis(brls::Axis::COLUMN);
    this->setAlignItems(brls::AlignItems::CENTER);
    this->setJustifyContent(brls::JustifyContent::CENTER);
    this->setBackgroundColor(ui::rgba(ui::palette().bg, 0.98f));
    this->setWidthPercentage(100.0f);
    this->setHeightPercentage(100.0f);

    // 标题
    auto* h = new brls::Label();
    h->setText(header_);
    h->setFontSize(ui::font::title());
    h->setTextColor(ui::palette().text);
    h->setMarginBottom(12.0f);
    this->addView(h);

    // 输入框：显示当前文本 + 光标
    auto* box = new brls::Box();
    box->setWidth((KEY_W + KEY_GAP) * 10.0f + 24.0f);
    box->setHeight(56.0f);
    box->setBackgroundColor(ui::palette().surface);
    box->setCornerRadius(ui::radius::md);
    box->setMarginBottom(18.0f);
    box->setJustifyContent(brls::JustifyContent::CENTER);
    box->setAlignItems(brls::AlignItems::CENTER);

    input_label_ = new brls::Label();
    input_label_->setFontSize(ui::font::body());
    input_label_->setTextColor(ui::palette().text);
    box->addView(input_label_);
    this->addView(box);

    buildLayout(0);
    refreshLabel();

    // B 键不注册在这里。
    //
    // 焦点落在具体按键（子 Box）上时，按键动作不会向上冒泡到父级，
    // 所以注册在本视图上的 B 永远收不到 —— 实测按 B 后栈深不变。
    // 改成在每个可聚焦按键上注册（见 bindKeyActions）。
}

void VirtualKeyboard::buildLayout(int page) {
    for (auto* r : rows_) this->removeView(r);
    rows_.clear();
    keys_.clear();

    const auto& pal = ui::palette();
    const auto (*layout)[10] = (page == 1) ? PAGE_UPPER
                              : (page == 2) ? PAGE_SYMBOL
                                            : PAGE_LOWER;

    for (int r = 0; r < 4; ++r) {
        auto* row = new brls::Box();
        row->setAxis(brls::Axis::ROW);
        row->setMarginBottom(KEY_GAP);
        row->setJustifyContent(brls::JustifyContent::FLEX_START);
        row->setWidth(ROW_W);

        for (int c = 0; c < 10; ++c) {
            const std::string ch = layout[r][c];
            keys_.push_back({ch, ch, 0});

            auto* btn = new brls::Box();
            btn->setWidth(KEY_W);
            btn->setHeight(KEY_H);
            btn->setCornerRadius(ui::radius::sm);
            btn->setBackgroundColor(pal.surfaceRaised);
            btn->setFocusable(true);
            btn->setJustifyContent(brls::JustifyContent::CENTER);
            btn->setAlignItems(brls::AlignItems::CENTER);

            auto* lbl = new brls::Label();
            lbl->setText(ch);
            lbl->setFontSize(ui::font::body());
            lbl->setTextColor(pal.text);
            btn->addView(lbl);

            const int idx = static_cast<int>(keys_.size()) - 1;
            btn->registerClickAction([this, idx](brls::View*) {
                const auto& k = keys_[static_cast<size_t>(idx)];
                if (k.action == 0) {
                    if (static_cast<int>(text_.size()) < max_length_) text_ += k.insert;
                    refreshLabel();
                }
                return true;
            });
            bindKeyActions(btn);
            row->addView(btn);
        }
        this->addView(row);
        rows_.push_back(row);
    }

    // 功能行：退格 / 切换页 / 空格 / 取消 / 确认
    auto* fn = new brls::Box();
    fn->setAxis(brls::Axis::ROW);
    fn->setMarginTop(KEY_GAP * 2.0f);

    auto add_fn = [&](const std::string& label, int action, float w) {
        keys_.push_back({label, "", action});
        auto* btn = new brls::Box();
        btn->setWidth(w);
        btn->setHeight(KEY_H);
        btn->setCornerRadius(ui::radius::sm);
        btn->setBackgroundColor(action == 3 ? pal.accent : pal.surfaceRaised);
        btn->setFocusable(true);
        btn->setJustifyContent(brls::JustifyContent::CENTER);
        btn->setAlignItems(brls::AlignItems::CENTER);
        btn->setMarginLeft(KEY_GAP * 0.5f);
        btn->setMarginRight(KEY_GAP * 0.5f);

        auto* lbl = new brls::Label();
        lbl->setText(label);
        lbl->setFontSize(ui::font::detail());
        lbl->setTextColor(action == 3 ? pal.accentInk : pal.text);
        btn->addView(lbl);

        const int idx = static_cast<int>(keys_.size()) - 1;
        btn->registerClickAction([this, idx](brls::View*) {
            onKey(nullptr);
            const auto& k = keys_[static_cast<size_t>(idx)];
            switch (k.action) {
                case 1:
                    if (!text_.empty()) text_.pop_back();
                    refreshLabel();
                    break;
                case 2:
                    page_ = (page_ + 1) % 3;
                    buildLayout(page_);
                    brls::Application::giveFocus(rows_[0]->getChildren()[0]);
                    break;
                case 3:
                    if (on_done_) on_done_(text_, true);
                    break;
                case 4:
                    if (on_done_) on_done_(initial_, false);
                    break;
                default: break;
            }
            return true;
        });
        bindKeyActions(btn);
        fn->addView(btn);
    };

    add_fn(i18n::tr("kbd.backspace", "退格"), 1, 140.0f);
    add_fn(i18n::tr("kbd.symbols", "符号"), 2, 140.0f);
    add_fn(i18n::tr("kbd.cancel", "取消"), 4, 140.0f);
    add_fn(i18n::tr("kbd.confirm", "确认"), 3, 140.0f);

    this->addView(fn);
}

void VirtualKeyboard::refreshLabel() {
    if (!input_label_) return;
    // 用竖线表示光标。空文本时也要显示，否则用户不知道有没有输入。
    input_label_->setText(text_ + "|");
}

void VirtualKeyboard::onKey(brls::View* /*view*/) {
    // 目前功能行的点击处理直接读 action，这里留作扩展点。
}

void VirtualKeyboard::bindKeyActions(brls::Box* btn) {
    // 每个按键都要能响应 B（取消）。
    //
    // 不这么做的后果：焦点停在某个键上时按 B 毫无反应 —— 用户按着
    // 提示栏写的「B 返回」却没动静，会以为程序卡死。
    btn->registerAction("hint/back", brls::BUTTON_B, [this](brls::View*) {
        if (on_done_) on_done_(initial_, false);
        return true;
    });
}

void VirtualKeyboard::show(const std::string& header, const std::string& initial,
                           std::function<void(std::string, bool)> onDone, int maxLength) {
    auto* kbd = new VirtualKeyboard(header, initial, maxLength);
    // 完成时必须**关闭键盘本身**。
    //
    // 实测缺陷：起初 on_done_ 只调业务回调、不 popActivity，
    // 结果按「确认」和「取消」都只是回调了、键盘仍留在屏幕上，
    // 用户以为没生效，再按一次就重复触发。
    //
    // 顺序：先关界面再回调业务。反过来的话，业务回调里若触发重建
    // （例如搜索后刷新列表），键盘还会盖在新内容上。
    kbd->on_done_ = [onDone](std::string s, bool ok) {
        brls::Application::popActivity();
        if (onDone) onDone(std::move(s), ok);
    };

    // 用 pushActivity 而不是 Dialog。
    //
    // 原因：brls::Dialog 的按钮区只接受等宽的水平排布，塞不下 40 个按键。
    // 而 pushActivity 拿到的是一整块 Activity 内容区，能自由布局。
    // 代价是它盖住整个页面 —— 对软键盘来说正合适（输入时不需要看别处）。
    struct KbdActivity : public brls::Activity {
        brls::View* v;
        explicit KbdActivity(brls::View* view) : v(view) {}
        brls::View* createContentView() override { return v; }
    };

    auto* act = new KbdActivity(kbd);
    brls::Application::pushActivity(act);

    // 初始焦点给第一个键
    brls::sync([kbd]() {
        if (kbd->rows_.empty()) return;
        auto children = kbd->rows_[0]->getChildren();
        if (!children.empty()) brls::Application::giveFocus(children[0]);
    });
}

// 说明：不替换 ImeManager。
//
// 一度想实现一个 ImeManager 子类塞给 Application，但 `getImeManager()`
// 是 Platform 的纯虚函数、由 DesktopPlatform 直接构造，没有 setter。
// 要替换就得改 external/borealis，违反项目「不改 external/」的约定。
//
// 改为**在调用点直接用软键盘**（见 file_browser_activity 的 promptSearch 等）。
// 这样只有明确需要手柄输入的地方走新键盘，其余不受影响。

} // namespace muvik::view
