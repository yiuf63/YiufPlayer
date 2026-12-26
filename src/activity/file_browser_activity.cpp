#include <map>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <functional>
#include <memory>
#include <set>
#include <unordered_map>
#include <string>
#include <thread>
#include <vector>
#include "activity/file_browser_activity.hpp"
#include "utils/scanner.hpp"
#include "utils/media_name_parser.hpp"
#include "utils/playback_history.hpp"
#include "model/storage_provider.hpp"
#include "model/media_library.hpp"
#include "utils/app_paths.hpp"
#include "activity/file_picker_activity.hpp"
#include "playback/audio_player.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/plugin_config_store.hpp"
#include "plugin/js_plugin.hpp"
#include "activity/plugin_manager_activity.hpp"
#include "activity/plugin_browser_activity.hpp"
#include "model/metadata_store.hpp"
#include "model/nfo_parser.hpp"
#include "view/now_playing_bar.hpp"
#include "activity/now_playing_activity.hpp"
#include "view/media_cell.hpp"
#include "view/status_strip_view.hpp"
#include "view/top_tab_bar.hpp"
#include "view/virtual_keyboard.hpp"
#include "view/media_folder_card.hpp"
#include "view/media_grid_card.hpp"
#include "view/media_thumb.hpp"
#include "view/tool_button.hpp"
#include "view/view_sheet.hpp"
#include "network/web_portal.hpp"
#include "view/qr_code_view.hpp"
#include "model/series_detector.hpp"
#include "activity/series_activity.hpp"
#include "model/library_view_options.hpp"
#include "model/setup_selection.hpp"
#include "model/scraper_binding.hpp"
#include "model/network_source.hpp"
#include "activity/network_browser_activity.hpp"
#include "utils/webdav_client.hpp"
#include "utils/url_redact.hpp"
#include "utils/thumbnail_cache.hpp"
#include "utils/display_mode.hpp"
#include "utils/font_scale.hpp"
#include "utils/input_settings.hpp"
#include "utils/keymap.hpp"
#include "theme/muvik_theme.hpp"
#include "ui/icons.hpp"
#include "ui/design.hpp"
#include "utils/subtitle_style.hpp"
#include "utils/i18n.hpp"
#include "utils/video_probe.hpp"
#include "activity/player_activity.hpp"
#include <borealis/views/scrolling_frame.hpp>
#include <borealis/views/header.hpp>
#include <borealis/views/cells/cell_detail.hpp>
#include <borealis/views/dialog.hpp>
#include <borealis/views/label.hpp>
#include <filesystem>
#include <thread>

namespace fs = std::filesystem;

namespace muvik {

// 自检用：模拟 processInput 保存的触摸起点视图
brls::View* g_touch_held_view = nullptr;

// 内容区右侧安全边距。
//
// 列表宽 = ScrollingFrame 宽（setContentView 里强制 setWidth），而内容区
// 本身是贴到屏幕右缘的：detailText 右对齐后最后一个字符正好落在像素列
// 1279 上，看起来像被裁切，掌机上还会被机身圆角吃掉。电视端 UI 一律留
// overscan 安全区，这里统一给 28px。
// 内容区左右留白。
//
// 设计稿的 --pad 是 clamp(16px, 3.8vw, 66px)，在 1280 宽下 = 48.6。
// 原值 28 只有它的一半多，观感上「贴边」。
//
// 注意：本项目布局建立在逻辑像素上（contentWidth 恒为 1280），
// 所以这里直接用设计稿在 1280 下的值，不按物理分辨率换算。
constexpr float CONTENT_SAFE_MARGIN = 48.0f;

// 首次启动时自动探测本地常见媒体位置（Steam Deck 存储卡、系统视频/音乐目录）
static std::vector<std::pair<std::string, std::string>> detectLocalMediaSources() {
    std::vector<std::pair<std::string, std::string>> res;
    std::set<std::string> seen;

    auto checkAndAdd = [&](const std::string& path, const std::string& label) {
        if (path.empty() || seen.count(path)) return;
        std::error_code ec;
        if (fs::is_directory(path, ec)) {
            seen.insert(path);
            res.emplace_back(path, label);
        }
    };

    // 0. 开源掌机与嵌入式 Linux MicroSD 卡媒体目录（TrimUI / 掌机设备优先）
    checkAndAdd("/mnt/SDCARD/Videos", i18n::tr("files.sdcard_videos", "MicroSD 视频目录 (/mnt/SDCARD/Videos)"));
    checkAndAdd("/mnt/SDCARD/music", i18n::tr("files.sdcard_music", "MicroSD 音乐目录 (/mnt/SDCARD/music)"));
    checkAndAdd("/mnt/SDCARD/Music", i18n::tr("files.sdcard_music", "MicroSD 音乐目录 (/mnt/SDCARD/Music)"));
    if (seen.find("/mnt/SDCARD/Videos") == seen.end()) {
        checkAndAdd("/mnt/SDCARD", i18n::tr("files.sdcard_root", "MicroSD 存储卡 (/mnt/SDCARD)"));
    }

    // 1. Steam Deck MicroSD 存储卡
    checkAndAdd("/run/media/mmcblk0p1", i18n::tr("files.steam_deck_microsd", "Steam Deck 存储卡 (MicroSD)"));

    // 2. Steam Deck / Linux 挂载的外部存储
    std::error_code ec;
    if (fs::exists("/run/media/deck", ec) && !ec) {
        try {
            fs::directory_iterator it("/run/media/deck", fs::directory_options::skip_permission_denied, ec);
            fs::directory_iterator end;
            while (!ec && it != end) {
                std::error_code e2;
                if (it->is_directory(e2)) {
                    checkAndAdd(it->path().string(), i18n::tr("files.external_storage", "外部存储") + " (" + it->path().filename().string() + ")");
                }
                it.increment(ec);
            }
        } catch (...) {}
    }

    // 3. 用户主目录下的标准影音目录
    const char* home_env = std::getenv("HOME");
    std::string home = home_env ? home_env : "";
    if (!home.empty()) {
        checkAndAdd(home + "/Videos", i18n::tr("files.videos_dir", "视频目录") + " (" + home + "/Videos)");
        checkAndAdd(home + "/Movies", i18n::tr("files.movies_dir", "电影目录") + " (" + home + "/Movies)");
        checkAndAdd(home + "/Music", i18n::tr("files.music_dir", "音乐目录") + " (" + home + "/Music)");
    }

    // 4. Steam Deck 默认 deck 用户路径
    checkAndAdd("/home/deck/Videos", i18n::tr("files.deck_videos", "Steam Deck 视频目录"));
    checkAndAdd("/home/deck/Music", i18n::tr("files.deck_music", "Steam Deck 音乐目录"));

    // 5. macOS 外接卷
    ec.clear();
    if (fs::exists("/Volumes", ec) && !ec) {
        try {
            fs::directory_iterator it("/Volumes", fs::directory_options::skip_permission_denied, ec);
            fs::directory_iterator end;
            while (!ec && it != end) {
                std::error_code e2;
                if (it->is_directory(e2)) {
                    const std::string fn = it->path().filename().string();
                    if (fn != "Macintosh HD" && fn != "Recovery" && fn != "Preboot") {
                        checkAndAdd(it->path().string(), i18n::tr("files.external_volume", "外接卷") + " (" + fn + ")");
                    }
                }
                it.increment(ec);
            }
        } catch (...) {}
    }

    return res;
}


// RAII 容器：TabFrame 切换标签时会 delete 旧 Tab 视图，
// 需要把 Activity 里保存的裸指针置空，避免后续访问野指针。
//
// 陷阱：早期实现是 DynamicBox([this]{ member_ = nullptr; }) ——
// lambda 捕获了 Activity 的 this。当 Activity 先于 DynamicBox 销毁时，
// 析构里执行这个 lambda 就是 use-after-free。
// ASan 实测：手势自检退出时 `FileBrowserActivity::createSourcesView()::$_0`
// 在 `DynamicBox::~DynamicBox()` 中写已释放对象，报 heap-use-after-free。
//
// 修正：回调只捕获「指向指针槽位的 shared_ptr」，不捕获 Activity。
// 槽位生命周期独立于 Activity，Activity 销毁后即使回调再执行也只是
// 给一个仍存活的槽位赋 nullptr，安全。
class DynamicBox : public brls::Box {
public:
    using Slot = std::shared_ptr<brls::Box*>;
    DynamicBox(Slot slot) : slot_(std::move(slot)) {}
    ~DynamicBox() override {
        if (slot_) *slot_ = nullptr;
    }
    static Slot makeSlot() { return std::make_shared<brls::Box*>(nullptr); }
private:
    Slot slot_;
};

// 设置页两栏的圆角表面底板（自绘底色 + 描边，再交给 Box 画子项）。
class SettingsPanelBox : public brls::Box {
public:
    SettingsPanelBox() {
        this->setAxis(brls::Axis::COLUMN);
        this->setFocusable(false);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        const auto& pal = ui::palette();
        if (width > 2.0f && height > 2.0f) {
            ui::fillRoundRect(vg, x, y, width, height, ui::radius::lg, pal.surface);
            ui::strokeRoundRect(vg, x, y, width, height, ui::radius::lg,
                                ui::rgba(pal.outline, 0.55f), 1.0f);
        }
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }
};

// 首页只有 1 个媒体库时，右半边放一张静态空态卡，避免双列布局右侧大片空白
// 看起来像「少加载了一张卡」。
class EmptyFolderSlotBox : public brls::Box {
public:
    explicit EmptyFolderSlotBox(std::string text) : text_(std::move(text)) {
        this->setFocusable(false);
        this->setHideHighlight(true);
        this->setHeight(MediaFolderCard::HEIGHT);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        (void)style;
        (void)ctx;
        if (width < 96.0f || height < 96.0f) return;
        const auto& pal = ui::palette();
        const bool light = pal.bg.r >= 0.5f;
        const float x0 = x + 8.0f;
        const float y0 = y + 2.0f;
        const float w0 = width - 8.0f;
        const float h0 = height - 10.0f;
        const float r = ui::radius::md;
        const NVGcolor fill = light ? ui::rgba(pal.surface, 0.55f)
                                    : ui::hex(0x101923, 0.55f);
        ui::fillRoundRect(vg, x0, y0, w0, h0, r, fill);
        ui::strokeRoundRect(vg, x0, y0, w0, h0, r,
                            ui::rgba(pal.outline, 0.55f), 1.0f);
        const float cx = x0 + w0 * 0.5f;
        const float cy = y0 + h0 * 0.5f;
        ui::drawIcon(vg, ui::Icon::Folder, cx, cy - 16.0f, 26.0f,
                     ui::rgba(pal.textMute, 0.8f), 1.6f);
        ui::text(vg, cx, cy + 20.0f, ui::font::detail(),
                 ui::rgba(pal.textDim, 0.85f),
                 NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, text_);
    }
private:
    std::string text_;
};

// 设置页根容器：默认焦点落在当前选中的左侧分类，而不是永远第一项。
class SettingsRootBox : public brls::Box {
public:
    brls::View* getDefaultFocus() override {
        if (focus_provider_) {
            if (auto* v = focus_provider_()) {
                if (v->isFocusable()) return v;
            }
        }
        return brls::Box::getDefaultFocus();
    }
    std::function<brls::View*()> focus_provider_;
};

// 收集容器里的可聚焦控件（卡片装在行 Box 里，所以要下探两层）。
// 列表重建后必须有人把焦点接过来：焦点一旦落在被删掉的子项上，
// View 析构会把它置空，手柄按 A 就没有反应，ScrollingFrame 还会
// 对着空焦点取 frame（见 scrolling_frame.cpp 里的补丁）。
void collectFocusables(brls::Box* root, std::vector<brls::View*>& out, int depth = 0) {
    if (!root || depth > 6) return;
    if (root->isFocusable()) {
        out.push_back(root);
        return;
    }
    for (auto* child : root->getChildren()) {
        collectFocusables(dynamic_cast<brls::Box*>(child), out, depth + 1);
    }
}

// 媒体库整页：默认焦点给内容区，不给工具行。
// 工具行在 DOM 序里排在前面，框架的 getDefaultFocus 会把首焦点给搜索框
// —— 手柄用户切到媒体库按 A，弹出来的是输入法而不是进文件夹。
// 内容优先：搜索是低频操作，方向键向上一步就能到。
class LibraryRootBox : public brls::Box {
public:
    brls::View* getDefaultFocus() override {
        if (content_) {
            std::vector<brls::View*> items;
            collectFocusables(content_, items);
            if (!items.empty()) {
                // **跳过工具按钮，优先给内容卡。**
                //
                // 加了「全部媒体 + 筛选 chips」这一行后，冒烟测试红了 5 项：
                // 按 A 进不去文件夹、打不开视频。原因是 chips 也是可聚焦的
                // 控件，在 DOM 序里排在文件夹卡之前，首焦点被它们抢走。
                //
                // 首焦点应该给「用户最可能想操作的东西」= 内容卡。
                // 筛选是低频操作，方向键向上一步就能到，与搜索框同理。
                for (auto* v : items) {
                    if (!dynamic_cast<ToolButton*>(v)) return v;
                }
                return items[0];
            }
        }
        return brls::Box::getDefaultFocus();
    }
    brls::Box* content_ = nullptr;
};

// 扫描进度浮条（v4）：底部常驻一条低干扰进度 + 取消按钮。
// 扫描期间任何页面都能看到进度；取消只停止遍历，不丢弃已有媒体库内容。
class ScanProgressBanner : public brls::Box {
public:
    ScanProgressBanner() {
        this->setFocusable(false);
        this->setPositionType(brls::PositionType::ABSOLUTE);
        this->setPositionLeft(48.0f);
        this->setPositionRight(48.0f);
        this->setPositionBottom(14.0f);
        this->setHeight(58.0f);
        this->setAxis(brls::Axis::ROW);
        this->setAlignItems(brls::AlignItems::CENTER);
        this->setJustifyContent(brls::JustifyContent::FLEX_END);
        this->setPaddingRight(12.0f);
        this->setVisibility(brls::Visibility::GONE);

        cancel_btn_ = new ToolButton(i18n::tr("library.cancel_scan", "取消扫描"),
                                     ui::Icon::Close, 13.0f);
        cancel_btn_->setCompact(true);
        // 隐藏时不能留在焦点链里：borealis 的 Box::getNextFocus 只看
        // isFocusable()，不看父容器 visibility，隐藏的取消按钮会抢走
        // 列表里的 DOWN 导航（实测把文件夹内的首焦点卡在取消扫描上）。
        cancel_btn_->setFocusable(false);
        cancel_btn_->registerClickAction([this](brls::View*) {
            if (on_cancel_) on_cancel_();
            return true;
        });
        this->addView(cancel_btn_);
    }
    void setOnCancel(std::function<void()> cb) { on_cancel_ = std::move(cb); }
    void start() {
        active_ = true;
        done_ = 0;
        total_ = 0;
        current_.clear();
        this->setVisibility(brls::Visibility::VISIBLE);
        if (cancel_btn_) cancel_btn_->setFocusable(true);
    }
    void finish() {
        active_ = false;
        this->setVisibility(brls::Visibility::GONE);
        if (cancel_btn_) cancel_btn_->setFocusable(false);
    }
    void update(int done, int total, const std::string& current) {
        active_ = true;
        done_ = done;
        total_ = total;
        current_ = current;
        if (this->getVisibility() != brls::Visibility::VISIBLE)
            this->setVisibility(brls::Visibility::VISIBLE);
        if (cancel_btn_ && !cancel_btn_->isFocusable())
            cancel_btn_->setFocusable(true);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height,
              brls::Style style, brls::FrameContext* ctx) override {
        if (!active_) {
            brls::Box::draw(vg, x, y, width, height, style, ctx);
            return;
        }
        const auto& pal = ui::palette();
        ui::fillRoundRect(vg, x, y, width, height, ui::radius::lg,
                          ui::rgba(pal.surfaceRaised, 0.96f));
        ui::strokeRoundRect(vg, x, y, width, height, ui::radius::lg,
                            ui::rgba(pal.accent, 0.45f), 1.0f);
        const float text_w = std::max(120.0f, width - 150.0f);
        const std::string cur_name = std::filesystem::path(current_).filename().string();
        std::string line = i18n::tr("library.scanning_progress", "正在扫描媒体库…");
        if (total_ > 0) line += "  " + std::to_string(done_) + " / " + std::to_string(total_);
        if (!cur_name.empty()) line += "  ·  " + cur_name;
        const float cy = y + height * 0.5f;
        ui::textClipped(vg, x + 22.0f, cy - 8.0f, ui::font::detail(), pal.text,
                        NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, line, text_w);
        const float bar_x = x + 22.0f;
        const float bar_y = y + height - 16.0f;
        const float bar_w = std::max(60.0f, width - 160.0f);
        ui::fillRoundRect(vg, bar_x, bar_y, bar_w, 4.0f, 2.0f,
                          ui::rgba(pal.outline, 0.85f));
        const float ratio = total_ > 0
            ? std::clamp(static_cast<float>(done_) / static_cast<float>(total_), 0.0f, 1.0f)
            : 0.12f;
        ui::fillRoundRect(vg, bar_x, bar_y, std::max(6.0f, bar_w * ratio), 4.0f,
                          2.0f, pal.accent);
        brls::Box::draw(vg, x, y, width, height, style, ctx);
    }
private:
    ToolButton* cancel_btn_ = nullptr;
    std::function<void()> on_cancel_;
    bool active_ = false;
    int done_ = 0;
    int total_ = 0;
    std::string current_;
};

// 一条视频在列表和网格里要显示的三行信息。
// 抽出来是因为两种卡片形态必须显示同一份数据 —— 各自算一遍的结果是
// 同一条片子在列表里标「已看 30%」、在网格里没有进度条。
struct CellMeta {
    std::string title;
    std::string sub;
    std::string badge;
    float progress = -1.0f;
    bool badge_accent = false;
    bool badge_check = false;
};

// 一行最多放几张卡。
constexpr int kMaxPerRow = 4;

// 某一行实际有几张时，每张应当占的宽度百分比。
//
// 修复前写死 25%：只有 3 个目录时第 4 列空着，内容止于 x=972
// 而右边距允许到 1232 —— 右侧一大片空白，看起来像没对齐。
// 按实际张数分配就能让每行铺满。
//
// 上限仍是 4 张：一张卡再宽下去，16:9 缩略图会高到挤掉文字区；
// 下限不设（1 张就占满一整行），因为「一行一个目录」是合理的展示。
float rowItemPercent(int count_in_row) {
    // 1~2 个目录时改用双列宽卡（避免右半屏大片空白）；
    // 3 个以上仍恢复四列网格。
    if (count_in_row <= 2) return 50.0f;
    return 100.0f / static_cast<float>(kMaxPerRow);
}

// 给每个条目补上刮削标题。
//
// 只读 MetadataStore 的内存表，不触发任何网络或磁盘写；没有元数据的条目
// 保持 display_title 为空，displayTitle() 会退回文件名。
void fillDisplayTitles(std::vector<MediaLibrary::Group>& groups) {
    auto& store = MetadataStore::getInstance();
    int filled = 0;      // 打上刮削标题的条目数
    int total = 0;       // 遍历到的条目总数
    auto fill = [&store, &filled, &total](std::vector<MediaItem>& items) {
        for (auto& it : items) {
            ++total;
            if (!it.display_title.empty()) continue;
            auto meta = store.get(it.path);
            if (meta && !meta->title.empty()) {
                it.display_title = meta->title;
                ++filled;
            }
        }
    };
    for (auto& g : groups) {
        fill(g.videos);
        fill(g.audios);
    }
    // 这条日志是**可观测性**，不是调试残留：
    // 「元数据存在」和「元数据被界面消费」是两件事，后者此前无法从外部
    // 验证 —— verify_ui 只能靠像素猜，而空库的引导文案像素更多，
    // 判据会得出相反结论。有了这行就能直接断言「N 个条目用上了刮削标题」。
    if (filled > 0) {
        brls::Logger::info("[META] {} / {} 个条目已套用刮削标题",
                           filled, total);
    }
}

namespace {

// 标题归一化键：忽略大小写与分隔符，用于判断「同名媒体」。
std::string normTitleKey(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c == ' ' || c == '.' || c == '_' || c == '-' || c == '(' || c == ')' ||
            c == '[' || c == ']' || c == '\t') continue;
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

// 条目的基础展示标题：优先刮削标题，否则 prettified 文件名。
std::string baseTitleForItem(const MediaItem& item) {
    if (!item.display_title.empty()) return item.display_title;
    if (auto meta = MetadataStore::getInstance().get(item.path);
        meta && !meta->is_empty() && !meta->title.empty()) {
        return meta->title;
    }
    return item.prettyDisplayTitle();
}

// 同名条目的可区分后缀：能可靠识别集号时用「第 N 集」，否则用文件短名。
std::string duplicateSuffixForItem(const MediaItem& item, const std::string& base) {
    const int ep = MediaNameParser::episodeNumber(item.name);
    if (ep > 0) {
        return i18n::tr("series.ep_prefix", "第 ") + std::to_string(ep) +
               i18n::tr("series.total_suffix", " 集");
    }
    const std::string short_name = MediaNameParser::episodeShortName(item.name, base);
    if (!short_name.empty() && normTitleKey(short_name) != normTitleKey(base)) {
        return short_name;
    }
    return {};
}

} // namespace

CellMeta readVideoMeta(const MediaItem& item) {
    CellMeta m;
    auto meta = MetadataStore::getInstance().get(item.path);
    // 统一走 displayTitle()：有刮削用刮削，否则用文件名。
    // 之前这里和搜索各判一次「有没有元数据」，两边判断可以不一致 ——
    // 卡片显示刮削标题，搜索却只认文件名，用户按看到的名字搜不到。
    m.title = item.prettyDisplayTitle();

    if (meta && !meta->is_empty()) {
        // 最近添加等路径直接从 MediaLibrary 取快照，display_title 可能还是空的；
        // 此时也必须优先显示刮削标题，不能出现「标题是文件名、副标题/评分却
        // 来自另一条刮削记录」的割裂。
        if (item.display_title.empty() && !meta->title.empty()) {
            m.title = meta->title;
        }
        if (!meta->release_date.empty()) m.sub = meta->release_date.substr(0, 4);
        if (meta->runtime_minutes > 0) {
            if (!m.sub.empty()) m.sub += " · ";
            m.sub += std::to_string(meta->runtime_minutes) + i18n::tr("lib.minutes", " 分钟");
        }
        if (!meta->genres.empty()) {
            if (!m.sub.empty()) m.sub += " · ";
            m.sub += meta->genres;
        }
        if (meta->rating > 0) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "★ %.1f", meta->rating);
            m.badge = buf;
        }
    }

    if (m.sub.empty()) m.sub = MediaScanner::formatFileSize(item.size);
    if (!item.matched_subtitles.empty()) m.sub += i18n::tr("lib.has_sub", " · 含字幕");

    HistoryRecord rec;
    if (PlaybackHistory::getInstance().getRecord(item.path, rec)) {
        if (rec.completed) {
            m.badge = i18n::tr("lib.watched", "已看完");
            m.progress = 1.0f;
            m.badge_check = true;
        } else if (rec.duration > 0 && rec.position > 0) {
            m.progress = static_cast<float>(static_cast<double>(rec.position) /
                                            static_cast<double>(rec.duration));
            if (canResume(rec)) {
                // 可续播：右侧显示真实续播时间，和剧集详情/历史一致。
                m.badge = i18n::tr("lib.resume_badge", "续播 ") +
                          MediaScanner::formatDuration(rec.position);
                m.badge_accent = true;
            } else {
                // 未达续播门槛：显示实际观看百分比，不再与“最近添加”分区名冲突。
                char buf[32];
                const std::string fmt = i18n::tr("lib.progress_pct", "已看 %d%%");
                std::snprintf(buf, sizeof(buf), fmt.c_str(),
                              static_cast<int>(m.progress * 100.0f));
                m.badge = buf;
            }
        } else {
            m.badge = i18n::tr("lib.unplayed", "未播放");
        }
    } else {
        // 没有可靠播放记录时只给明确状态，不推测进度。
        m.badge = i18n::tr("lib.unplayed", "未播放");
    }
    return m;
}

FileBrowserActivity::FileBrowserActivity() {
    // P2-3：记住历史页最后聚焦的行，返回历史页时恢复。
    if (brls::Application::getGlobalFocusChangeEvent()) {
        focus_subscribed_ = true;
        focus_sub_ = brls::Application::getGlobalFocusChangeEvent()->subscribe(
            [this](brls::View* v) {
                if (!v || !recent_list_) return;
                for (brls::View* p = v; p; p = p->getParent()) {
                    if (p == recent_list_) {
                        if (auto* cell = dynamic_cast<MediaCell*>(v))
                            recent_focus_identity_ = cell->identity();
                        break;
                    }
                }
            });
    }
}
FileBrowserActivity::~FileBrowserActivity() {
    if (focus_subscribed_ && brls::Application::getGlobalFocusChangeEvent()) {
        brls::Application::getGlobalFocusChangeEvent()->unsubscribe(focus_sub_);
        focus_subscribed_ = false;
    }
    // 把所有在跑的后台任务标记为失效
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

brls::View* FileBrowserActivity::createContentView() {
    tab_frame_ = new brls::TabFrame();

    // 采用工厂 Lambda，每个 Tab 被切换激活时按需分配新 View，被切换离开时由 Borealis 自动安全释放
    //
    // 顺序与命名对齐原型（web/ui-review）：媒体库 / 文件 / 历史 / 设置。
    // 每一页回答一个问题 ——「我要看什么」「文件在哪」「上次看哪」「怎么改」，
    // 而不是「数据从哪来」。配置项全部撤出内容页，集中到设置。
    tab_frame_->addTab(i18n::tr("tabs.library", "媒体库"), BRLS_ASSET("icon/nav/media.png"),
                       [this]() -> brls::View* { return createLibraryView(); });
    tab_frame_->addTab(i18n::tr("tabs.files", "文件"), BRLS_ASSET("icon/nav/files.png"),
                       [this]() -> brls::View* { return createSourcesView(); });
    tab_frame_->addTab(i18n::tr("tabs.history", "历史"), BRLS_ASSET("icon/nav/history.png"),
                       [this]() -> brls::View* { return createRecentView(); });
    tab_frame_->addTab(i18n::tr("tabs.settings", "设置"), BRLS_ASSET("icon/nav/settings.png"),
                       [this]() -> brls::View* { return createSettingsView(); });

    // **唯一导航：顶部横向标签栏。**
    //
    // 之前为了「设计稿有侧栏」保留 borealis 的左侧 Sidebar，同时顶栏又画了
    // 一套自绘标签 —— 同一屏出现两套导航、两套高亮，视觉上像旧机顶盒。
    // 现在隐藏 Sidebar（TabFrame::setSidebarHidden），只保留顶部标签栏：
    //   · 手柄 L1/R1、START、方向键切页仍由 TabFrame 负责内容生命周期；
    //   · 触屏点击顶部标签走 selectTabForTest → TabFrame::selectTab；
    //   · 侧栏隐藏后内容区 B 交还给本 Activity 处理（返回 / 退出确认）。
    // 内容区因此拿到完整的 1280 宽度，卡片可以更大、更沉浸。
    tab_frame_->setSidebarHidden(true);

    // 内容区外层包一层：TabFrame + 底部扫描进度浮条（绝对定位，
    // 跨标签常驻；AppletFrame 内容区不含 header/footer，所以不会盖住它们）。
    auto* content_wrap = new brls::Box();
    content_wrap->setAxis(brls::Axis::COLUMN);
    content_wrap->setPaddingBottom(8.0f);   // 内容视口底边距页脚顶部 8dp
    tab_frame_->setGrow(1.0f);
    content_wrap->addView(tab_frame_);
    scan_banner_ = new ScanProgressBanner();
    scan_banner_->setOnCancel([this]() {
        scan_cancel_requested_.store(true);
        MediaLibrary::getInstance().requestCancel();
        brls::Application::notify(i18n::tr("library.scan_cancelled", "已取消扫描"));
    });
    content_wrap->addView(scan_banner_);

    frame_ = new brls::AppletFrame(content_wrap);
    // 标题由我们自己的品牌区画，清空默认标题文字
    frame_->setTitle("");

    // 顶栏：品牌区 + 横向标签栏（设计稿布局）+ 右侧状态。
    //
    // 三样都在 AppletFrame 的 header 里横向排布：
    //   左  TopTabBar   —— 品牌 logo/字 + 四个胶囊标签 + L1/R1 提示
    //   右  StatusStrip —— 时间 / 电量
    // 中间不留弹性空白，两者各自 grow。
    if (auto* header = frame_->getHeader()) {
        auto* tabs = new view::TopTabBar();
        std::vector<view::TopTabBar::Tab> tab_list;
        tab_list.push_back({i18n::tr("tabs.library", "媒体库")});
        tab_list.push_back({i18n::tr("tabs.files", "文件")});
        tab_list.push_back({i18n::tr("tabs.history", "历史")});
        tab_list.push_back({i18n::tr("tabs.settings", "设置")});
        tabs->setTabs(tab_list);
        tabs->setActive(0);
        // 点击标签 → 走与 L1/R1、START、`MUVIK_START_TAB` **同一条**切页路径。
        //
        // 原写法是 `tab_frame_->focusTab(idx)`：它只把焦点移到侧栏项，
        // 触发了内容加载，但**不更新 active_tab_index_ 与顶部标签栏高亮**
        //（focusTab 不调 selectTab）。实测点击顶部标签后：内容变成设置页、
        // 侧栏高亮「设置」，而顶部标签仍高亮「媒体库」—— 同一个屏幕上
        // 两处导航指示互相矛盾（第 236 轮）。
        tabs->setOnSelect([this](int idx) {
            this->selectTabForTest(idx);
        });
        tabs->setGrow(1.0f);
        header->addView(tabs);
        top_tab_bar_ = tabs;

        auto* status = new view::StatusStripView();
        status->setGrow(0.0f);
        header->addView(status);
    }
    // 不再用 AppletFrame 的默认图标：品牌区已经画了 logo-mark，
    // 两者并存会出现两个相似图标。
    frame_->setIcon("");

    // 把时间从底栏搬到顶栏。
    //
    // 视觉评审：「设计稿在右上角集中展示 Wi-Fi、电量、时间；
    // 当前实现只有一个闪电图标，而把带秒数的时间错误地放到了左下角。」
    //
    // BottomBar 的时间是 BRLS_BIND 的 Label，直接隐藏即可；
    // 顶栏的 StatusStripView 已经会画时间（之前为了避重复去掉过，
    // 现在底栏不画了，正好还原）。
    if (auto* footer = frame_->getFooter()) {
        if (auto* clock = footer->getView("brls/hints/time")) {
            clock->setVisibility(brls::Visibility::GONE);
        }
        // Wi-Fi 也搬到顶栏：设计稿把 Wi-Fi / 电量 / 时间集中放在右上角，
        // 而底栏的 wireless 组件固定在左下，观感上像孤零零挂在那里。
        if (auto* wifi = footer->getView("brls/wireless")) {
            wifi->setVisibility(brls::Visibility::GONE);
        }
    }
    

    // L1 / R1 切换标签页。
    //
    // 顶部标签栏两侧一直画着 L1/R1 的键位提示，但**从来没有绑定过动作** ——
    // 按下去毫无反应，而界面上又明晃晃地提示可以用。这是最容易让用户
    // 认为「手柄坏了」的一类缺陷。
    //
    // （borealis 的 TabFrame 本身不带 L/R 换页，必须自己绑。）
    frame_->registerAction(i18n::tr("nav.prev_tab", "上一页"),
                           brls::ControllerButton::BUTTON_LB,
                           [this](brls::View*) {
        if (!tab_frame_) return true;
        constexpr int n = 4;   // 媒体库 / 文件 / 历史 / 设置
        active_tab_index_ = (active_tab_index_ - 1 + n) % n;
        tab_frame_->selectTab(active_tab_index_);
        if (top_tab_bar_) top_tab_bar_->setActive(active_tab_index_);
        return true;
    }, true);
    frame_->registerAction(i18n::tr("nav.next_tab", "下一页"),
                           brls::ControllerButton::BUTTON_RB,
                           [this](brls::View*) {
        if (!tab_frame_) return true;
        constexpr int n = 4;   // 媒体库 / 文件 / 历史 / 设置
        active_tab_index_ = (active_tab_index_ + 1) % n;
        tab_frame_->selectTab(active_tab_index_);
        if (top_tab_bar_) top_tab_bar_->setActive(active_tab_index_);
        return true;
    }, true);

    // 手柄设置/菜单键 (BUTTON_START / ☰)：直接切换到「设置」标签页，而不是闪退
    frame_->registerAction(i18n::tr("common.settings", "设置"),
                           brls::ControllerButton::BUTTON_START, [this](brls::View*) {
        if (tab_frame_) {
            active_tab_index_ = 3;
            tab_frame_->selectTab(3); // 3 为「设置」标签页
            if (top_tab_bar_) top_tab_bar_->setActive(3);
        }
        return true;
    }, true);

    // 安装「正在播放」条。状态刷新回调由 NowPlayingBar 统一挂载
    // （见 ensureCallback()），二级页面各自安装的播放条也会一起刷新。
    NowPlayingBar::install(frame_);

    // 自检：自动对第一个视频触发刮削，验证「界面 → 插件 → 元数据 → 落盘」链路
    if (const char* target = std::getenv("MUVIK_AUTO_SCRAPE")) {
        std::string path = target;
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        brls::sync([this, alive, path]() {
            if (!alive->load()) return;   // 必须最先，之后才能碰 this
            auto videos = MediaLibrary::getInstance().getVideos();
            for (const auto& v : videos) {
                if (v.path == path) {
                    brls::Logger::info("自动刮削: {}", v.name);
                    this->scrapeItem(v.path, v.name);
                    return;
                }
            }
            brls::Logger::warning("自动刮削: 库中未找到 {}", path);
        });
    }

    // 自检：模拟「在视频库里点击第一个视频」这一完整用户操作。
    // 第 40 轮用户实测报「点开视频立即闪退」，崩在
    // TapGestureRecognizer -> Application::giveFocus 的野指针访问。
    if (std::getenv("MUVIK_CLICK_FIRST_VIDEO")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(
                std::getenv("MUVIK_CLICK_DELAY")
                    ? std::atoi(std::getenv("MUVIK_CLICK_DELAY")) : 120));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                auto videos = MediaLibrary::getInstance().getVideos();
                if (videos.empty()) {
                    brls::Logger::warning("click_first_video: 库里没有视频");
                    return;
                }
                brls::Logger::info("自检：注入触摸点击视频库第一项");
                // 关键：走真实的手势路径，而不是直接 pushActivity。
                // 用户报的闪退就发生在 TapGestureRecognizer -> giveFocus。
                //
                // 必须先 hitTest 找到真正被点的那个控件：
                // 直接拿 frame_ 派发，事件只到根节点自己的手势识别器，
                // 卡片上的 TapGestureRecognizer 根本收不到 ——
                // 这样的「点击自检」永远通过，也永远测不到东西。
                brls::View* root = frame_ ? frame_->getContentView() : nullptr;
                if (!root) { brls::Logger::warning("frame_ 为空"); return; }
                // **坐标必须按当前窗口宽度算，不能写死。**
                //
                // 原来固定 (700, 200)，是按 1280 宽的布局估的。
                // 换成 1920x1080 抓商店截图时，同一比例的位置变成了
                // (1050, 300)，写死的坐标点到了别的控件 ——
                // 表现为「点了但没进播放页」，而且不报任何错。
                //
                // 取内容区右侧 55%、顶部 28% 的位置，正好落在影片卡片上，
                // 且与分辨率无关（逻辑像素会随窗口等比缩放）。
                float vw = root->getWidth()  > 0 ? root->getWidth()  : 1280.0f;
                float vh = root->getHeight() > 0 ? root->getHeight() : 720.0f;
                // **hitTest 用的坐标与派发给手势的坐标必须一致。**
                //
                // 这里原来两处各写一个写死的 (700, 200)：hitTest 改了
                // 相对坐标后，手指事件的落点还是 (700, 200)。在 1280 宽下
                // 两者恰好都在卡片上，所以「看起来能用」；换成 1920x1080
                // 抓商店截图时，命中是对的（打日志能看到命中了 ResumeHero），
                // 但点下去按的还是偏移后的位置 —— 于是什么都没发生。
                // 落点要避开顶部的 ResumeHero 大卡片。
                //
                // ResumeHero 是「继续播放」横幅，点它走的是恢复上次进度，
                // 不是打开播放页 —— 用同一比例 0.28 会正好压在它上面
                //（实测命中 ResumeHero 1090x192）。往下挪到「全部媒体」
                // 那一行的影片卡片上，才是真正的「打开这个视频」。
                brls::Point tap_pt(vw * 0.30f, vh * 0.38f);
                // v4 首页目录卡固定 4 列后，0.30 宽可能落到第一张卡右侧空白。
                // 直接从媒体库列表里找第一张 MediaFolderCard，点它的中心。
                {
                    std::function<MediaFolderCard*(brls::View*)> find_card =
                        [&](brls::View* v) -> MediaFolderCard* {
                            if (!v) return nullptr;
                            if (auto* c = dynamic_cast<MediaFolderCard*>(v)) return c;
                            if (auto* box = dynamic_cast<brls::Box*>(v)) {
                                for (auto* ch : box->getChildren()) {
                                    if (auto* found = find_card(ch)) return found;
                                }
                            }
                            return nullptr;
                        };
                    if (library_list_) {
                        if (auto* card = find_card(library_list_)) {
                            if (card->getWidth() > 0.0f && card->getHeight() > 0.0f) {
                                tap_pt = brls::Point(card->getX() + card->getWidth() * 0.5f,
                                                     card->getY() + card->getHeight() * 0.5f);
                            }
                        }
                    }
                }
                brls::View* target = root->hitTest(tap_pt);
                if (!target) { brls::Logger::warning("hitTest 没有命中任何控件"); return; }
                brls::Logger::info("自检：命中 {}（{}x{}）点击点 ({:.0f},{:.0f})",
                                   typeid(*target).name(),
                                   target->getWidth(), target->getHeight(),
                                   tap_pt.x, tap_pt.y);
                for (auto phase : {brls::TouchPhase::START, brls::TouchPhase::END}) {
                    brls::TouchState ts;
                    ts.fingerId = 0;
                    ts.phase = phase;
                    ts.position = tap_pt;
                    ts.view = target;
                    brls::MouseState ms;
                    target->gestureRecognizerRequest(ts, ms, target);
                }

                // 第二次点击：进入下级页面后，点第一项。
                //
                // 媒体库的信息架构是两层（文件夹 → 视频/剧集），
                // 只点一次永远停在中间那层。商店截图需要进到真正的
                // 剧集详情/播放页，所以这里补第二次。
                //
                // 用 MUVIK_CLICK_TIMES 控制次数（默认 1 保持原有行为）。
                const int times = std::getenv("MUVIK_CLICK_TIMES")
                    ? std::atoi(std::getenv("MUVIK_CLICK_TIMES")) : 1;
                if (times >= 2) {
                    std::thread([alive]() {
                        std::this_thread::sleep_for(std::chrono::milliseconds(1200));
                        brls::sync([alive]() {
                            if (!alive->load()) return;
                            auto* host = brls::Application::getTopActivity();
                            if (!host) return;
                            // 二级页面的根内容区
                            auto* v = brls::Application::getTopActivity();
                            (void)host; (void)v;
                            // 走按键注入最稳：二级页面默认焦点就在第一项
                            brls::Application::injectButton(brls::BUTTON_A);
                        });
                    }).detach();
                }
            });
        }).detach();
    }

    // 自检：呼出「视图与排序」。等价于手柄按 BACK（registerAction 走的
    // 就是 openViewSheet），但不依赖按键映射与焦点位置。
    if (std::getenv("MUVIK_OPEN_SHEET")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                brls::Logger::info("自检：呼出视图与排序");
                openViewSheet();
            });
        }).detach();
    }

    // 自检：触摸点击顶部标签栏切换页面（第 236 轮）。
    //
    // 顶部标签栏是自绘控件：它接了 on_select_、也写了 tabAtPoint() 命中
    // 测试，但**两者从没被调用** —— 点顶部标签毫无反应（只有侧栏与 L1/R1
    // 能切页）。这里走 TapGestureRecognizer 的真实路径点一下。
    if (const char* tab = std::getenv("MUVIK_CLICK_TOP_TAB")) {
        const int idx = std::atoi(tab);
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive, idx]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            brls::sync([this, alive, idx]() {
                if (!alive->load() || !top_tab_bar_) return;
                float lx = 0.0f, ly = 0.0f;
                if (!top_tab_bar_->tabCenterLocal(idx, lx, ly)) {
                    brls::Logger::warning("自检：顶部标签 {} 没有坐标", idx);
                    return;
                }
                const float sx = top_tab_bar_->getX() + lx;
                const float sy = top_tab_bar_->getY() + ly;
                brls::Logger::info("自检：点击顶部标签 {}（屏幕坐标 {:.0f},{:.0f}）",
                                   idx, sx, sy);
                // **必须先 START 再 END**：TapGestureRecognizer 的
                // recognitionLoop 初始 state 是 FAILED，只发 END 会被
                // 提前 return 掉（实测只发 END 时页面不切换）。
                brls::TouchState ts{};
                ts.fingerId = 0;
                ts.position = brls::Point(sx, sy);
                ts.view = top_tab_bar_;
                brls::MouseState ms{};
                ts.phase = brls::TouchPhase::START;
                top_tab_bar_->gestureRecognizerRequest(ts, ms, top_tab_bar_);
                ts.phase = brls::TouchPhase::END;
                top_tab_bar_->gestureRecognizerRequest(ts, ms, top_tab_bar_);
            });
        }).detach();
    }

    // 自检：切到「设置」页（截图回归用：主题切换项、外观行的可读性）。
    if (std::getenv("MUVIK_OPEN_SETTINGS")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            brls::sync([this, alive]() {
                if (!alive->load() || !tab_frame_) return;
                brls::Logger::info("自检：切到设置页");
                // 必须走与 MUVIK_START_TAB / 点击标签 / L1·R1 相同的路径。
                //
                // 原来调 `tab_frame_->focusTab(3)`：只把焦点移到侧栏项，
                // 不更新 active_tab_index_ 与顶部标签高亮（focusTab 不调
                // selectTab）—— 实测画面：内容已是设置页、侧栏高亮「设置」，
                // 顶部标签却仍高亮「媒体库」，且内容区没有焦点框。
                // 与第 236 轮修点击标签时是同一个问题（第 242 轮）。
                this->selectTabForTest(3);   // 媒体库 / 文件 / 历史 / 设置
            });
        }).detach();
    }

    // 自检：精确复现「按下与抬起之间列表被重建」导致的野指针崩溃。
    //
    // 真实路径：processInput 在 TouchPhase::START 时 hitTest 得到 View 并
    // 存进 TouchState::view；抬起时不再重新 hitTest，直接复用该指针。
    // 若这两帧之间列表被 clearViews()（例如扫描完成触发 refresh），
    // 该 View 会进 deletionPool 并在下一帧被 delete，
    // 抬起时就是对着已释放内存调用 gestureRecognizerRequest。
    if (std::getenv("MUVIK_TOUCH_REBUILD")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                // 目标必须是会被 clearViews 销毁的容器里的子控件。
                // 若容器为空则放弃，不要退回 frame_（它可能已失效，
                // 对其做 dynamic_cast 会直接崩在 __dynamic_cast 里）。
                brls::Box* container = sources_container_;
                if (!container) return;
                brls::View* target = container;
                brls::Logger::info("复现：按下（列表子控件）");
                brls::TouchState ts;
                ts.fingerId = 0;
                ts.phase = brls::TouchPhase::START;
                ts.position = brls::Point(700, 200);
                ts.view = target;
                brls::MouseState ms;
                target->gestureRecognizerRequest(ts, ms, target);
                // 自己保存这个指针，模拟 processInput 的 TouchState::view
                extern brls::View* g_touch_held_view;
                // 关键：抓一个真正的列表子控件（会被 clearViews 销毁），
                // 而不是 frame_ 这种长时间存活的根节点。
                brls::View* child = nullptr;
                auto kids = container->getChildren();
                if (!kids.empty()) child = kids.front();
                g_touch_held_view = child ? child : target;

            });
            // 按住期间重建列表（模拟扫描完成）
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                brls::Logger::info("复现：按住期间重建列表");
                refresh();
            });
            // 再等一帧让 deletionPool 真的 delete
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            brls::sync([]() {
                brls::Logger::info("复现：抬起（原 View 应已释放）");
                // 复用按下时保存的指针（模拟真实路径不再 hitTest）
                // 这里只能通过局部静态拿到它
                extern brls::View* g_touch_held_view;
                if (!g_touch_held_view) return;
                brls::TouchState ts;
                ts.fingerId = 0;
                ts.phase = brls::TouchPhase::END;
                ts.position = brls::Point(700, 200);
                ts.view = g_touch_held_view;
                // 真实路径由 processInput 守卫处理；这里复现时同样先检查
                if (brls::Application::isViewDead(g_touch_held_view))
                    return;
                g_touch_held_view->gestureRecognizerRequest(ts, brls::MouseState(), g_touch_held_view);
            });
        }).detach();
    }

    // 允许通过环境变量指定启动时打开的标签，便于自动化验证各页面渲染
    if (const char* env = std::getenv("MUVIK_START_TAB")) {
        int idx = atoi(env);
        brls::Logger::info("启动标签: {}", idx);
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        brls::sync([this, alive, idx]() {
            if (!alive->load()) return;
            this->selectTabForTest(idx);
        });
    }

    // 自检：启动后自动打开某个对话框，验证它真的能渲染出来。
    // 这类「点了有没有反应」的问题单元测试发现不了：
    // 第 35 轮就出现过对话框 open() 成功但被视频整屏盖掉的情况。
    if (const char* which = std::getenv("MUVIK_OPEN_DIALOG")) {
        const std::string kind = which;
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive, kind]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(80));
            brls::sync([this, alive, kind]() {
                if (!alive->load()) return;
                if (kind == "folder_options") {
                    this->showFolderOptions("/tmp/demofolder", i18n::tr("lib.demo_folder", "演示文件夹"));
                } else if (kind == "media_info") {
                    auto videos = MediaLibrary::getInstance().getVideos();
                    if (!videos.empty()) {
                        this->showMediaInfo(videos.front().path, videos.front().name);
                    } else {
                        brls::Logger::warning("media_info: 库里没有视频");
                    }
                } else if (kind == "search") {
                    // 手柄软键盘。放在这里是为了能被 verify_ui.py 抓到：
                    // 桌面平台的 ImeManager 会阻塞在 stdin，无法用截图验证，
                    // 所以必须能单独触发我们自己的键盘。
                    this->promptSearch();
                } else if (kind == "folder_picker") {
                    // 打开目录选择器。它是 4 个「没有显式设置焦点」的
                    // Activity 之一，用来验证框架能自动给出默认焦点。
                    this->promptAddFolder();
                } else if (kind == "about") {
                    // 「关于」对话框：7 个条目 + 版本号。
                    // 版本号是 Store 审核要核对的内容，此前从未被检查过
                    //（第 216 轮）。
                    this->showAboutDialog();
                } else if (kind == "qr") {
                    // 手机扫码配置对话框（二维码）。
                    //
                    // 第 202 轮修过「二维码里没有访问令牌 → 扫码全 401」，
                    // 但只验了源码与日志，**没人看过这个对话框渲染出来什么样**
                    //（第 227 轮）。QRCodeView 是纯自绘（模块矩阵），
                    // 渲染失败/尺寸错/盖不住画面都不可见。
                    WebPortal::getInstance().start(8888);
                    std::string url = WebPortal::getInstance().getPortalUrlWithToken();
                    brls::Logger::info("自检：打开门户二维码（带令牌={}）",
                                       url.find("token=") != std::string::npos ? "是" : "否");
                    QRCodeView::showDialog(
                        i18n::tr("lib.qr_short", "手机扫码配置"), url,
                        i18n::tr("lib.qr_hint", "手机连接同一 Wi-Fi 后扫码即可管理配置与插件\n") +
                            WebPortal::getInstance().getPortalUrl());
                } else if (kind == "webdav_url") {
                    // 非搜索类文本输入（WebDAV 地址）软键盘：验证同一套
                    // 底部停靠布局覆盖 openForText 的全部调用点。
                    muvik::view::openForText(
                        [](std::string) {},
                        i18n::tr("net.enter_full_url", "请输入 WebDAV 完整地址"),
                        i18n::tr("net.url_hint", "支持 http:// 或 https://，含端口与路径"),
                        256, "https://nas.example.com/dav", muvik::view::InputKind::Url);
                } else if (kind == "network") {
                    // 打开网络存储浏览页（WebDAV/NAS）。
                    // 此前**没有任何 UI 检查**打开过 `NetworkBrowserActivity`
                    //（第 226 轮）：它是网盘/自建 NAS 的入口，
                    // 连接失败、空目录、标题都没在界面上验过。
                    // 取第一个已保存的源（测试里由脚本预置 network_sources.json）。
                    auto sources = NetworkSourceStore::getInstance().getSources();
                    if (!sources.empty()) {
                        brls::Logger::info("自检：打开网络存储浏览: {}",
                                           sources.front().name);
                        brls::Application::pushActivity(
                            new NetworkBrowserActivity(sources.front()));
                    } else {
                        brls::Logger::warning("network: 没有已保存的网络存储源");
                    }
                } else if (kind == "theme" || kind == "language" ||
                           kind == "fps" || kind == "keymap" ||
                           kind == "scraper" || kind == "folder_scraper") {
                    // 设置页的四个选择对话框（主题 / 语言 / 帧率 / 按键图标）
                    // 与「默认刮削源」。它们是设置页最常点的入口，
                    // 此前从未被打开过（第 225 轮）：
                    // `showSelectionDialog` 是一条独立的对话框构建路径，
                    // 选项为空、焦点没落上、底部按钮被挤出都可能发生。
                    // 传 nullptr 作为 row：只验证对话框本身能渲染。
                    if (kind == "theme") this->showThemeDialog(nullptr);
                    else if (kind == "language") this->showLanguageDialog(nullptr);
                    else if (kind == "fps") this->showFpsLimitDialog(nullptr);
                    else if (kind == "keymap") this->showKeymapDialog(nullptr);
                    else if (kind == "folder_scraper") {
                        // 目录级刮削源（跟随默认 / 关闭刮削 / 各刮削器）。
                        // 此前从未被任何 UI 检查打开过（第 241 轮）。
                        auto folders = MediaLibrary::getInstance().getFolders();
                        if (!folders.empty()) {
                            brls::Logger::info("自检：打开目录刮削设置 {}",
                                               folders.front().path);
                            this->showFolderScraperDialog(folders.front().path);
                        } else {
                            brls::Logger::warning("folder_scraper: 库里没有目录");
                        }
                    }
                    else this->showDefaultScraperDialog();
                } else {
                    brls::Logger::warning("未知的 MUVIK_OPEN_DIALOG: {}", kind);
                }
            });
        }).detach();
    }


    return frame_;
}

void FileBrowserActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 绑定返回键 B：在子目录/子文件夹时返回上一级；在最外层时弹出退出应用确认对话框
    this->registerAction(i18n::tr("common.exit", "退出"), brls::ControllerButton::BUTTON_B, [this](brls::View* view) {
        (void)view;
        // 如果视图与排序浮层正在显示，优先关闭浮层
        if (view_sheet_ && view_sheet_->isOpen()) {
            view_sheet_->hide();
            return true;
        }
        const int activeTab = tab_frame_ ? tab_frame_->getActiveIndex() : -1;
        if (activeTab == 0) { // 媒体库标签页
            if (!open_folder_.empty()) {
                navigateLibraryUp();
                return true;
            }
        } else if (activeTab == 1) { // 文件标签页
            if (!path_history_.empty() || !current_path_.empty()) {
                navigateUp();
                return true;
            }
        }
        showExitDialog();
        return true;
    });

    // 自动扫描外部 MOD 插件（本地、Steam 创意工坊与 DLC）
    // 加载新 ABI 插件（视频源 / 刮削源）。
    // 旧版 C++ ABI 插件已不再加载：跨库传递 std::string 等类型在
    // 编译器或标准库版本不一致时会崩溃，实测可复现。
    PluginManager::getInstance().loadAll();
}

brls::View* FileBrowserActivity::createSourcesView() {
    sources_slot_ = DynamicBox::makeSlot();
    sources_container_ = new DynamicBox(sources_slot_);
    *sources_slot_ = sources_container_;
    sources_container_->setAxis(brls::Axis::COLUMN);
    sources_container_->setGrow(1.0f);

    renderSourcesContent();
    return sources_container_;
}

void FileBrowserActivity::renderSourcesContent() {
    // 双保险：以 slot 为准同步一次。
    // DynamicBox 析构时会把 slot 置 nullptr，但 Activity 自己的
    // sources_container_ 是指向同一对象的另一份拷贝。两者若不同步，
    // refresh() 可能在容器已销毁后继续访问它（实测 SIGSEGV）。
    if (sources_slot_) sources_container_ = *sources_slot_;
    if (!sources_container_) return;

    // 侧栏聚焦检测：记录重绘前焦点是否位于侧边栏内部
    bool focus_in_sidebar = false;
    brls::View* cur = brls::Application::getCurrentFocus();
    if (cur && !brls::Application::isViewDead(cur)) {
        for (brls::View* v = cur; v != nullptr; v = v->getParent()) {
            if (dynamic_cast<brls::SidebarItem*>(v) || dynamic_cast<brls::Sidebar*>(v)) {
                focus_in_sidebar = true;
                break;
            }
        }
    }

    sources_container_->clearViews();

    brls::ScrollingFrame* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setMarginRight(CONTENT_SAFE_MARGIN - 18.0f);
    scroller->setMarginLeft(CONTENT_SAFE_MARGIN);
    styleScrollingFrame(scroller, true);

    brls::Box* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setPaddingRight(18.0f);
    // 底部留白：最后一个卡片滚到底时完整露出，并额外留 16dp 滚动内边距。
    list->setPaddingBottom(80.0f);

    if (current_path_.empty()) {
        // 1. 本地存储挂载点
        list->addView(new SectionHeader(i18n::tr("files.storage_devices", "本地存储设备")));

        auto sources = MediaScanner::getInstance().getAvailableSources();
        for (const auto& src : sources) {
            // **路径必须缩写显示。**
            //
            // 原来直接把 `src.path` 全路径塞进去 → 文件页显示
            // `/Users/yiuf/Movies`、`/var/folders/...`。既占宽，又暴露
            // 用户名（第 194 轮从商店截图 02 发现）。
            //
            // 媒体库文件夹那一行（第 150 轮）和插件管理页早就用
            // `AppPaths::shortenForDisplay()` 了，这里漏了 ——
            // 同一类问题第三次。
            ui::Icon src_icon = ui::Icon::Drive;
            if (src.path == "/") src_icon = ui::Icon::List;
            else if (src.name.find("(Videos)") != std::string::npos) src_icon = ui::Icon::Video;
            else if (src.name.find("(Home)") != std::string::npos) src_icon = ui::Icon::Folder;
            auto* cell = new MediaCell(src_icon, src.name,
                                       AppPaths::shortenForDisplay(src.path));
            cell->setChevron(true);
            std::string path_copy = src.path;
            std::string name_copy = src.name;
            cell->registerClickAction([this, path_copy, name_copy](brls::View*) {
                navigateTo(path_copy, name_copy);
                return true;
            });
            list->addView(cell);
        }

        // 2. 网络存储（NAS / WebDAV）
        list->addView(new SectionHeader(i18n::tr("files.network_storage", "网络存储 (NAS / WebDAV)")));

        auto net_sources = NetworkSourceStore::getInstance().getSources();
        for (const auto& nsrc : net_sources) {
            // 地址里可能内嵌了 user:pass@（或 query token），列表行
            // 与后续错误提示统一脱敏，避免截图/日志泄露 NAS 凭据。
            std::string sub = redactUrlCredentials(nsrc.url);
            if (!nsrc.username.empty()) sub += " (" + nsrc.username + ")";
            auto* cell = new MediaCell(ui::Icon::Drive, nsrc.name, sub);
            cell->setChevron(true);
            NetworkSource src_copy = nsrc;
            cell->registerClickAction([src_copy](brls::View*) {
                brls::Application::pushActivity(new NetworkBrowserActivity(src_copy));
                return true;
            });
            cell->registerAction(i18n::tr("common.manage_delete", "管理/删除"), brls::ControllerButton::BUTTON_X, [this, src_copy](brls::View*) {
                showDeleteNetworkSourceDialog(src_copy);
                return true;
            });
            list->addView(cell);
        }

        // 添加网络存储入口
        auto* add_net = new MediaCell(
            ui::Icon::Plus, i18n::tr("files.add_network_source", "添加网络存储 (WebDAV / NAS)"),
            i18n::tr("files.add_network_source_desc", "连接群晖、威联通、AList 聚合盘或自建 WebDAV 服务器"));
        add_net->setChevron(true);
        add_net->registerClickAction([this](brls::View*) {
            showAddNetworkSourceDialog();
            return true;
        });
        list->addView(add_net);

        // 3. 网络存储与扩展 MOD 分区
        list->addView(new SectionHeader(i18n::tr("files.plugin_sources", "插件视频源")));

        auto plugins = PluginManager::getInstance().getPlugins();
        for (const auto& plug : plugins) {
            if (!plug.has_video_source) continue;

            std::string sub = i18n::tr("files.plugin_ver", "视频源插件 v") + plug.version +
                              (plug.has_scraper ? i18n::tr("files.plugin_with_scraper", " · 含刮削器") : "");
            bool configured = PluginConfigStore::getInstance().hasConfig(plug.id);
            if (!configured && plug.is_js_plugin) {
                auto js_p = PluginManager::getInstance().getJSPlugin(plug.id);
                if (js_p) {
                    bool all_defaults = true;
                    for (const auto& s : js_p->getSettings()) {
                        if (s.default_value.empty()) {
                            all_defaults = false;
                            break;
                        }
                    }
                    if (all_defaults || plug.id == "com.plugin.iptv_live") {
                        configured = true;
                    }
                }
            }
            if (!configured) {
                sub += i18n::tr("files.plugin_not_configured", " · 尚未配置");
            }
            auto* cell = new MediaCell(ui::Icon::Plugin, plug.name, sub);
            cell->setChevron(true);
            std::string plugin_path = plug.path;
            std::string plugin_name = plug.name;
            cell->registerClickAction([plugin_path, plugin_name](brls::View*) {
                brls::Application::pushActivity(
                    new PluginBrowserActivity(plugin_path, plugin_name));
                return true;
            });
            list->addView(cell);
        }

        // 插件管理入口：始终显示，未装插件时也作为安装引导
        auto* manage = new MediaCell(
            ui::Icon::Plus, i18n::tr("files.manage_plugins", "添加 / 管理插件"),
            i18n::tr("files.manage_plugins_desc", "从 ZIP 安装插件或启用第三方源"));
        manage->setChevron(true);
        manage->registerClickAction([](brls::View*) {
            brls::Application::pushActivity(new PluginManagerActivity());
            return true;
        });
        list->addView(manage);

        // 手机扫码配置 / 局域网控制台入口
        auto* web_portal_cell = new MediaCell(
            ui::Icon::Drive, i18n::tr("lib.qr_title", "手机扫码配置 (局域网后台)"),
            i18n::tr("lib.qr_desc", "在手机上长按粘贴 M3U/网盘配置、遥控掌机或上传插件"));
        web_portal_cell->setChevron(true);
        web_portal_cell->registerClickAction([](brls::View*) {
            // Windows 首版暂不支持 POSIX socket 的局域网门户，明确提示而不是
            // 打开一个无法访问的二维码。
            if (!WebPortal::getInstance().start(8888)) {
                brls::Application::notify(i18n::tr(
                    "lib.qr_unsupported_windows",
                    "Windows 版本暂不支持局域网配置后台"));
                return true;
            }
            // **二维码必须用带令牌的地址。**
            //
            // 门户的 `/api/*` 全部要求令牌；前端从 `location.search` 的
            // `?token=` 取出后写 Cookie。而这里原来用的是 `getPortalUrl()`
            // —— 二维码里没有 token，手机扫码打开页面后所有接口都是 401，
            // 页面直接显示「未授权：请重新扫描掌机上的二维码（地址里需带
            // token 参数）」—— 一个死循环（第 202 轮发现）。
            //
            // `getPortalUrlWithToken()` 一直存在且从未被调用过。
            std::string url = WebPortal::getInstance().getPortalUrlWithToken();
            // 显示/讲解文字里**不写 token**（屏幕会被拍、截图会外传），
            // 二维码本身带即可。
            const std::string shown = WebPortal::getInstance().getPortalUrl();
            QRCodeView::showDialog(i18n::tr("lib.qr_short", "手机扫码配置"), url,
                                   i18n::tr("lib.qr_hint", "手机连接同一 Wi-Fi 后扫码即可管理配置与插件\n") + shown);
            return true;
        });
        list->addView(web_portal_cell);
    } else {
        // 返回上级
        auto* up = new MediaCell(ui::Icon::Back, "..");
        up->setChevron(true);
        up->registerClickAction([this](brls::View*) {
            navigateUp();
            return true;
        });
        list->addView(up);

        current_items_ = MediaScanner::getInstance().listDirectory(current_path_);

        if (current_items_.empty()) {
            auto* empty = new EmptyState(ui::Icon::Folder, i18n::tr("files.empty_dir", "空目录"),
                                         i18n::tr("files.empty_dir_desc", "支持常见的视频 / 音频格式与同名字幕文件"));
            empty->setAction(i18n::tr("history.go_library", "浏览媒体库"),
                             [this]() { selectTabForTest(0); }, ui::Icon::Video);
            list->addView(empty);
        } else {
            std::vector<MediaItem> playable_playlist;
            for (const auto& item : current_items_) {
                if (item.is_video() || item.is_audio()) {
                    playable_playlist.push_back(item);
                }
            }

            for (const auto& item : current_items_) {
                if (item.is_directory()) {
                    auto* cell = new MediaCell(ui::Icon::Folder, item.name, i18n::tr("files.open_folder", "文件夹"));
                    cell->setChevron(true);
                    std::string target_dir = item.path;
                    cell->registerClickAction([this, target_dir](brls::View*) {
                        navigateTo(target_dir);
                        return true;
                    });
                    list->addView(cell);
                } else if (item.is_video()) {
                    std::string sub = MediaScanner::formatFileSize(item.size);
                    if (!item.matched_subtitles.empty()) sub += " · " + i18n::tr("common.has_subtitles", "含字幕");

                    auto* cell = new MediaCell(ui::Icon::Video, item.name, sub);

                    HistoryRecord rec;
                    if (PlaybackHistory::getInstance().getRecord(item.path, rec)) {
                        if (rec.completed) {
                            cell->setBadge(i18n::tr("common.played", i18n::tr("lib.watched", "已看完")));
                            cell->setProgress(1.0f);
                        } else if (rec.duration > 0) {
                            const float ratio =
                                (float)((double)rec.position / rec.duration);
                            cell->setProgress(ratio);
                            cell->setBadge(std::to_string((int)(ratio * 100)) + "%");
                        }
                    }

                    std::string v_path = item.path;
                    cell->registerClickAction([playable_playlist, v_path](brls::View*) {
                        size_t target_idx = 0;
                        for (size_t i = 0; i < playable_playlist.size(); ++i) {
                            if (playable_playlist[i].path == v_path) {
                                target_idx = i;
                                break;
                            }
                        }
                        brls::Application::pushActivity(
                            new PlayerActivity(playable_playlist, target_idx));
                        return true;
                    });
                    list->addView(cell);
                } else if (item.is_audio()) {
                    auto* cell = new MediaCell(
                        ui::Icon::Music, item.name,
                        i18n::tr("common.audio", "音频") + " · " + MediaScanner::formatFileSize(item.size));
                    std::string a_path = item.path;
                    cell->registerClickAction([playable_playlist, a_path](brls::View*) {
                        size_t target_idx = 0;
                        for (size_t i = 0; i < playable_playlist.size(); ++i) {
                            if (playable_playlist[i].path == a_path) {
                                target_idx = i;
                                break;
                            }
                        }
                        brls::Application::pushActivity(
                            new PlayerActivity(playable_playlist, target_idx));
                        return true;
                    });
                    list->addView(cell);
                }
            }
        }
    }

    for (auto* child : list->getChildren()) {
        if (auto* cell = dynamic_cast<MediaCell*>(child))
            cell->setHorizontalInset(0.0f);   // 与首页/剧集统一 48dp 外缘
    }
    scroller->setContentView(list);
    sources_container_->addView(scroller);

    // B 键在子目录内部是「返回上一级」，在最外层时交给外层（返回侧边栏或退出）。
    scroller->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
        [this](brls::View*) {
            if (path_history_.empty() && current_path_.empty()) return false;
            navigateUp();
            return true;
        }, false);

    // 侧栏聚焦保护：若当前焦点在侧边栏内，严禁夺取焦点，避免在侧栏上下切换标签时强行抢走焦点。
    // 仅在用户真正处于文件浏览页面内部返回或跳转时才恢复内容焦点。
    bool in_sidebar = focus_in_sidebar;
    brls::View* end_cur = brls::Application::getCurrentFocus();
    if (end_cur && !brls::Application::isViewDead(end_cur)) {
        for (brls::View* v = end_cur; v != nullptr; v = v->getParent()) {
            if (dynamic_cast<brls::SidebarItem*>(v) || dynamic_cast<brls::Sidebar*>(v)) {
                in_sidebar = true;
                break;
            }
        }
    }
    const bool is_files_tab_active = !tab_frame_ || (tab_frame_->getActiveIndex() == 1);
    if (!in_sidebar && is_files_tab_active) {
        std::vector<brls::View*> items;
        collectFocusables(list, items);
        if (!items.empty()) {
            brls::Application::giveFocus(items[0]);
        }
    }
}

// ─────────────────────────────────────────────────────────────────────────
// 媒体库：文件夹总览 ⇄ 单个文件夹
//
// 为什么要多出「文件夹」这一层：
//   把所有目录里的视频和音乐拉平成一条列表时，十个「01. 开头」的条目
//   排成一列，视频与音乐混在一起，「3:21」既可能是短片也可能是歌 ——
//   一屏扫过去读不出哪些是同一部剧。文件夹是用户自己在文件管理器里
//   分好的桶：先看桶，再决定进哪个桶。
//
// 首屏另配一段「最近添加」：只有目录卡时，刚拷进去的片子反而找不到。
// ─────────────────────────────────────────────────────────────────────────

// 视频条目卡片。媒体库、文件夹内、最近添加三处共用同一套外观与行为，
// 差别只在传入的播放列表（点开之后能连着往下放的那一组）。
MediaCell* FileBrowserActivity::makeVideoCell(const MediaItem& item,
                                              std::vector<MediaItem> playlist,
                                              size_t idx) {
    const CellMeta m = readVideoMeta(item);
    auto* cell = new MediaCell(ui::Icon::Video, m.title, m.sub);
    if (!m.badge.empty()) cell->setBadge(m.badge);
    cell->setBadgeAccent(m.badge_accent);
    cell->setBadgeCheck(m.badge_check);
    if (m.progress >= 0.0f) cell->setProgress(m.progress);
    // 列表行也用 16:9 缩略图：一屏十几行「[视频] 01. 开头」的列表，
    // 靠文件名认片比靠画面慢得多
    cell->setThumbnail(sceneSpecFor(item));
    // 身份 = 媒体路径。焦点按身份恢复依赖它 —— 这条路径（总览的
    // 「最近添加」、文件夹内列表、单片区）都走这里，漏设的话
    // 焦点永远回不到这一行（实测冒烟里 focusedIdentity 为空而发现）。
    cell->setIdentity(item.path);

    cell->registerClickAction([playlist = std::move(playlist), idx](brls::View*) {
        brls::Logger::info("[click] 视频条目被点击 idx={} 总数={}", idx, playlist.size());
        brls::Application::pushActivity(new PlayerActivity(playlist, idx));
        return true;
    });

    cell->registerAction(i18n::tr("media.get_info", "获取信息"), brls::ControllerButton::BUTTON_X, [this, item](brls::View*) {
        showMediaInfo(item.path, item.name);
        return true;
    });
    return cell;
}

brls::View* FileBrowserActivity::makeVideoCard(const MediaItem& item,
                                               std::vector<MediaItem> playlist,
                                               size_t idx) {
    const CellMeta m = readVideoMeta(item);
    auto* card = new MediaGridCard(item, m.title, m.sub, m.progress);
    card->setIdentity(item.path);   // 身份 = 媒体绝对路径
    if (!m.badge.empty()) card->setBadge(m.badge);

    card->registerClickAction([playlist = std::move(playlist), idx](brls::View*) {
        brls::Application::pushActivity(new PlayerActivity(playlist, idx));
        return true;
    });

    card->registerAction(i18n::tr("media.get_info", "获取信息"), brls::ControllerButton::BUTTON_X, [this, item](brls::View*) {
        showMediaInfo(item.path, item.name);
        return true;
    });
    return card;
}

MediaCell* FileBrowserActivity::makeAudioCell(const MediaItem& item,
                                              std::vector<MediaItem> playlist,
                                              size_t idx) {
    auto* cell = new MediaCell(ui::Icon::Music, item.name,
                               MediaScanner::formatFileSize(item.size));
    // 有内嵌封面时用封面；没有则 drawScene 画占位 + 音符角标。
    cell->setThumbnail(sceneSpecFor(item));
    cell->setIdentity(item.path);
    cell->registerClickAction([playlist = std::move(playlist), idx](brls::View*) {
        // 音乐走全局音频引擎，退出本界面后继续在后台播放
        AudioPlayer::getInstance().playPlaylist(playlist, idx);
        brls::Application::notify(i18n::tr("audio.now_playing_prefix", "正在播放：") + playlist[idx].name);
        return true;
    });
    return cell;
}

brls::View* FileBrowserActivity::makeAudioCard(const MediaItem& item,
                                               std::vector<MediaItem> playlist,
                                               size_t idx) {
    // 音频没有内嵌封面时 drawScene 会画占位 + 音符角标；
    // 有封面时则直接展示封面（并保留音符角标区分类型）。
    auto* card = new MediaGridCard(item, item.name,
                                   MediaScanner::formatFileSize(item.size));
    card->setIdentity(item.path);
    card->registerClickAction([playlist = std::move(playlist), idx](brls::View*) {
        AudioPlayer::getInstance().playPlaylist(playlist, idx);
        brls::Application::notify(i18n::tr("audio.now_playing_prefix", "正在播放：") + playlist[idx].name);
        return true;
    });
    return card;
}

// 媒体库视图 = 工具行 + 可滚动内容。
//
// 工具行只有一个入口：右边那枚显示当前摘要的按钮（「按文件夹 · 名称」），
// 点开是四组选项。为什么不做成一排胶囊：四组选项塞进 56px 高的工具行会
// 变成两行，而且「仅视频 / 最近添加 / 未看完」这种词占着位置却表达不了
// 分组关系 —— 菜单的价值是「入口唯一、里面可以分组」。
brls::Box* FileBrowserActivity::makeLibraryToolbar() {
    auto* bar = new brls::Box();
    bar->setAxis(brls::Axis::ROW);
    bar->setAlignItems(brls::AlignItems::CENTER);
    bar->setJustifyContent(brls::JustifyContent::FLEX_START);
    bar->setHeight(56.0f);
    bar->setWidthPercentage(100.0f);
    bar->setMarginRight(CONTENT_SAFE_MARGIN);
    bar->setMarginLeft(CONTENT_SAFE_MARGIN);
    bar->setMarginBottom(6.0f);

    auto* search = new ToolButton(i18n::tr("common.search", "搜索"), ui::Icon::Search, 14.0f);
    search->setWidth(260.0f);
    search->setMarginRight(12.0f);
    search->registerClickAction([this](brls::View*) {
        promptSearch();
        return true;
    });
    bar->addView(search);
    library_search_btn_ = search;

    auto* view_btn = new ToolButton(LibraryViewOptions::get().shortSummary(),
                                    ui::Icon::Sliders, 14.0f);
    view_btn->setChevron(true);
    view_btn->registerClickAction([this](brls::View*) {
        openViewSheet();
        return true;
    });
    bar->addView(view_btn);
    library_view_btn_ = view_btn;

    return bar;
}

void FileBrowserActivity::refreshToolbar() {
    if (library_view_btn_) {
        library_view_btn_->setText(LibraryViewOptions::get().shortSummary());
    }
    if (library_search_btn_) {
        library_search_btn_->setText(library_query_.empty()
                                         ? i18n::tr("common.search", "搜索")
                                         : i18n::tr("common.search", "搜索") + "：" + library_query_);
    }
}

void FileBrowserActivity::promptSearch() {
    // 用自带的手柄软键盘，不用 borealis 的 ImeManager。
    //
    // 原因（Deck Verified 的硬性条件）：桌面平台的 DesktopImeManager
    // 实现是 std::getline(std::cin, line) —— 在 Steam 游戏模式下没有
    // 终端可读，这一行会**永久阻塞**：用户点搜索框，界面直接冻住，
    // 只能强制退出。Valve 的要求是「任何文本输入都必须能纯手柄完成，
    // 不得卡在桌面输入法」。
    // 打开软键盘时暂时隐藏底层页面的底部提示栏：弹窗自身已有
    // 「A 输入 / X 删除 / Start 提交 / B 返回」提示，避免屏幕底部出现
    // 两组重复且被遮罩压暗的按键提示。
    brls::View* footer = frame_ ? frame_->getFooter() : nullptr;
    if (footer) footer->setVisibility(brls::Visibility::GONE);
    // 打开搜索时暂时把底页恢复为完整媒体库：编辑条浮层负责实时结果状态，
    // 背景只作为上下文，避免底页无结果空态与状态行重复提示；取消时还原旧筛选。
    const std::string previous_query = library_query_;
    if (!previous_query.empty()) {
        library_query_.clear();
        renderLibraryContent();
    }
    view::VirtualKeyboard::show(
        i18n::tr("library.search_title", "搜索媒体库"),
        previous_query,
        [this, footer, previous_query](std::string text, bool confirmed) {
            if (footer) footer->setVisibility(brls::Visibility::VISIBLE);
            if (!confirmed) {
                if (!previous_query.empty()) {
                    library_query_ = previous_query;
                    refreshToolbar();
                    renderLibraryContent();
                }
                return;
            }
            // 空串 = 清空搜索
            library_query_ = text;
            refreshToolbar();
            renderLibraryContent();
        },
        64,
        i18n::tr("library.search_hint_pinyin", "搜索片名或文件名"),
        [](const std::string& q) -> view::VirtualKeyboard::Status {
            view::VirtualKeyboard::Status st;
            if (q.empty()) return st;
            st.has_input = true;
            auto all = MediaLibrary::getInstance().getItems();
            // 与 renderLibraryContent() 同样先灌入刮削标题，否则状态行既可能
            // 搜不到刮削标题，也会回显文件名。
            auto& store = MetadataStore::getInstance();
            for (auto& it : all) {
                if (!it.display_title.empty()) continue;
                if (auto meta = store.get(it.path); meta && !meta->title.empty()) {
                    it.display_title = meta->title;
                }
            }
            all = LibraryViewOptions::get().apply(std::move(all), q);
            if (all.empty()) {
                st.count = i18n::tr("library.search_no_results", "未找到匹配项，试试更短的关键词");
                st.result_count = 0;
                st.no_results = true;
                return st;
            }
            st.result_count = static_cast<int>(all.size());
            st.count = i18n::tr("library.search_found", "找到 ") +
                       std::to_string(all.size()) +
                       i18n::tr("library.search_items", " 项");
            st.title = all.front().prettyDisplayTitle();
            return st;
        },
        view::InputKind::MediaSearch);
}

void FileBrowserActivity::openViewSheet() {
    // 浮层懒创建、复用：菜单是 media 库页的一部分，随 Activity 生死。
    // 选项变化后：工具行摘要与列表都要跟着变。回调发生在菜单关闭之前，
    // 所以这里只重建内容，不动菜单本身。
    if (!view_sheet_) {
        view_sheet_ = new ViewSheet(
            [this]() {
                // 切到平铺时，文件夹层级不再成立
                if (LibraryViewOptions::get().group == LibraryGroup::Flat)
                    open_folder_.clear();
                refreshToolbar();
                renderLibraryContent();
            },
            [this]() {
                // 关闭后优先把焦点交还给打开它的「视图与排序」工具按钮，若无则交还给内容区第一项
                if (library_view_btn_) {
                    brls::Application::giveFocus(library_view_btn_);
                } else if (library_list_) {
                    std::vector<brls::View*> items;
                    collectFocusables(library_list_, items);
                    if (!items.empty()) brls::Application::giveFocus(items[0]);
                }
            });
    }
    float footer_h = 64.0f;
    try {
        footer_h = brls::Application::getStyle()["brls/applet_frame/footer_height"];
    } catch (...) {
        footer_h = 64.0f;
    }
    // 遮罩覆盖顶部导航与整个内容区，底部提示栏保留在最上层。
    view_sheet_->show(frame_, footer_h);
}

brls::View* FileBrowserActivity::createLibraryView() {
    auto* root = new LibraryRootBox();
    library_root_ = root;
    library_root_->setAxis(brls::Axis::COLUMN);
    library_root_->setGrow(1.0f);
    // v4：搜索与视图/排序收进「我的媒体库」分区标题行，首屏第一视觉是内容。

    library_scroller_ = new brls::ScrollingFrame();
    library_scroller_->setGrow(1.0f);
    // 右侧多让出 18dp 给滚动条：内容右边界仍为 48dp 页边距，
    // 3dp 滚动条落在内容边界外侧 12dp（x = 1244..1247）。
    library_scroller_->setMarginRight(CONTENT_SAFE_MARGIN - 18.0f);
    library_scroller_->setMarginLeft(CONTENT_SAFE_MARGIN);
    styleScrollingFrame(library_scroller_, true);
    // 注意：library_scroller_ 由 TabFrame 持有并在切 Tab 时 delete，
    // 因此仅在同步路径中使用，不用于异步回调（异步回调用 library_list_）。

    // 用 DynamicBox 包裹：TabFrame 在切换标签时会 delete 旧 Tab 视图，
    // 若不清空成员指针，后续异步回调会访问已释放内存。
    library_slot_ = DynamicBox::makeSlot();
    library_list_ = new DynamicBox(library_slot_);
    *library_slot_ = library_list_;
    library_list_->setAxis(brls::Axis::COLUMN);
    library_list_->setPaddingRight(18.0f);   // 为右侧滚动条预留通道
    // 列表末尾增加 16dp 滚动内边距（最后一项完整露出）。
    library_list_->setPaddingBottom(80.0f);
    library_scroller_->setContentView(library_list_);
    library_root_->addView(library_scroller_);
    root->content_ = library_list_;   // 默认焦点指向内容区第一个卡片
    library_root_for_test_ = root;

    // 刮削是可选项：未安装时首页不再显示常驻提示，只在设置页保留入口。
    if (PluginManager::getInstance().getScraperPluginPaths().empty()) {
        brls::Logger::info("媒体库首页：未配置刮削器，不显示常驻提示（刮削为可选项）");
    }

    // 首次进入时若无缓存则触发一次扫描。
    //
    // 只判「整个库为空」不够：新加一个文件夹之后库里已经有东西，
    // 那个新文件夹却会以「空文件夹」的样子挂在首屏，直到用户按 Y ——
    // 用户不知道要按 Y，只会觉得加进来的目录没生效。
    // 空目录本身不能每次进媒体库都重扫，所以按文件夹记一次「查过了」。
    {
        auto& lib = MediaLibrary::getInstance();
        if (!lib.getFolders().empty() && !lib.isScanning()) {
            bool need_scan = lib.getItems().empty();
            std::vector<std::string> newly_empty;
            for (const auto& g : lib.getGroups()) {
                if (g.total() > 0) continue;
                const bool checked = std::find(empty_checked_.begin(), empty_checked_.end(),
                                               g.folder.path) != empty_checked_.end();
                if (!checked) newly_empty.push_back(g.folder.path);
            }
            if (!newly_empty.empty()) {
                need_scan = true;
                for (const auto& p : newly_empty) empty_checked_.push_back(p);
            }
            if (need_scan) startLibraryScan();
        }
    }

    // 自检：预设搜索词（IME 是交互式的，无头验证只能这样进来）
    if (const char* q = std::getenv("MUVIK_SEARCH")) {
        library_query_ = q;
    }

    // 自检：直接切换界面语言（与语言对话框共用 applyLanguageChange()）。
    //
    // 第 249 轮发现：对话框回调只更新了 borealis 的 tab_frame_ 标签，
    // 自绘的 top_tab_bar_ 仍是旧语言 —— 同一屏两套语言。
    // 这里走同一条函数，切完立刻退出，才能从日志/抓帧验证两处同步。
    if (const char* lang = std::getenv("MUVIK_SET_LANG")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const std::string code = lang;
        std::thread([this, alive, code]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            brls::sync([this, alive, code]() {
                if (!alive->load()) return;
                applyLanguageChange(code);
            });
        }).detach();
    }

    // 自检：清空扫描缓存（与设置页单元格共用 clearScanCache()）。
    //
    // 第 248 轮发现 `clearCache()` 只清内存不落盘 —— 但 UI 层此前
    // **没有任何检查点过「清空扫描缓存」**：旧缓存重启后原样回来
    // 也无人知。这里走同一条函数，清完立刻退出、不触发扫描，
    // 正是「用户点了之后直接关闭」的最坏路径。
    if (std::getenv("MUVIK_CLEAR_CACHE")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(600));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                clearScanCache();
            });
        }).detach();
    }

    // 自检：打开软键盘。
    //
    // **这是 Deck Verified 的硬性条件之一**：Valve 要求「任何文本输入
    // 都必须能纯手柄完成」，所以项目用自研软键盘（EditTextDialog）
    // 而不是会阻塞的 DesktopImeManager。但**这条路径此前没有任何自动化
    // 覆盖** —— 只有 `check_no_blocking_ime.py` 静态检查「没有调用
    // 阻塞 IME」，没人验证过软键盘到底弹不弹得出来。
    //
    // 挂上去后用抓帧验证：屏幕中央应出现九宫格键盘（亮像素显著增加）。
    if (std::getenv("MUVIK_OPEN_KEYBOARD")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        std::thread([this, alive]() {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                brls::Logger::info("自检：打开软键盘");
                promptSearch();
            });
        }).detach();
    }

    renderLibraryContent();

    library_scroller_->registerAction(i18n::tr("library.rescan_btn", "重新扫描"), brls::ControllerButton::BUTTON_Y,
        [this](brls::View*) {
            startLibraryScan();
            return true;
        }, true);

    // B 在文件夹内部是「上一级」，在总览上才交给系统（退出界面）。
    // 不接管的话，从文件夹里退出去会直接关掉整个 Activity。
    library_scroller_->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
        [this](brls::View*) {
            if (open_folder_.empty()) return false;
            navigateLibraryUp();
            return true;
        }, false);

    // BACK（Select）：呼出「视图与排序」。挂在整页上而不是列表上，
    // 因为在平铺网格里焦点落在卡片上，列表容器收不到按键。
    // 用 BACK 而不是某个字母键：手柄布局里没有 V，X/Y 已经给了刮削与重扫。
    library_root_->registerAction(i18n::tr("library.view_sort", "视图与排序"), brls::ControllerButton::BUTTON_BACK,
        [this](brls::View*) {
            openViewSheet();
            return true;
        }, false);

    return library_root_;
}

// 当前哪些视图带身份（三个卡片类都有 identity()）。
namespace {
template <typename T>
const std::string* identityOf(brls::View* v) {
    if (auto* c = dynamic_cast<T*>(v)) {
        const std::string& id = c->identity();
        if (!id.empty()) return &id;
    }
    return nullptr;
}

// 取一个视图的身份；不是卡片就返回 nullptr。
const std::string* viewIdentity(brls::View* v) {
    if (!v) return nullptr;
    if (auto* id = identityOf<MediaCell>(v)) return id;
    if (auto* id = identityOf<MediaGridCard>(v)) return id;
    if (auto* id = identityOf<MediaFolderCard>(v)) return id;
    return nullptr;
}
} // namespace

std::string FileBrowserActivity::focusedIdentityForTest() const {
    // 只认焦点视图**自身**的身份。
    //
    // 之前这里向上爬 4 层父节点，结果爬到别的卡片上去了 ——
    // 实测返回的 d3/ep_d3.mp4 根本不是当前焦点，而是祖先链里另一行。
    // 三个卡片类本身都是可聚焦的，焦点必然直接落在它们上面，
    // 不需要也不应该向上找。
    brls::View* v = brls::Application::getCurrentFocus();
    if (const std::string* id = viewIdentity(v)) return *id;
    return {};
}

void FileBrowserActivity::openFolder(const std::string& path) {
    // 离开当前层之前，先记住焦点停在哪一项。
    //
    // 时机必须在这里：renderLibraryContent() 会 clearViews()，
    // 之后原来的视图对象就没了，身份也就无从查起。
    if (library_list_) {
        brls::View* cur = brls::Application::getCurrentFocus();
        if (const std::string* id = viewIdentity(cur)) {
            focus_identity_[open_folder_] = *id;
        }
    }

    open_folder_ = path;
    // 进入/返回一层时打一行日志。
    //
    // 自检「触摸点击第一项」原本只能断言「没崩溃」—— 点开的是目录卡，
    // 进的是文件夹详情页，而不是播放页，所以「打开文件」那条日志抓不到。
    // 有这行才能断言**点击确实生效**（第 190 轮补）。
    brls::Logger::info("进入文件夹: {}", path);

    // 换层渲染时**不要**沿用旧层的焦点身份。
    //
    // renderLibraryContent() 末尾有一段焦点接回（按身份 / 按序号），
    // 它读的是「此刻的焦点」。而换层的瞬间焦点还停在旧层那一项上
    // （比如刚在 d3 里按 B，焦点是 d3/ep_d3.mp4），带到新层里必然找不到，
    // 于是退回末尾项 —— 把 openFolder 后面那段正确的身份恢复覆盖掉。
    //
    // 实测：进入 d3 再返回，giveFocus 确实给了 d3，120ms 后却变成
    // d3/ep_d3.mp4 所在的层，就是这条路径造成的。
    //
    // 做法：换层前先把焦点标记为「已丢失」，让 render 末尾走
    // focus_was_lost 分支；真正的目标焦点由下面 brls::sync 里的
    // 身份恢复决定。
    //
    // 目标 = 目标层上一次的焦点（进文件夹时通常是空，回总览时是那张目录卡）。
    // 不能用「此刻的焦点」——它的身份字符串在两层里可能相同（同一个文件
    // 既在文件夹里、也在总览的「最近添加」里），会匹配到错的那一个。
    {
        auto it = focus_identity_.find(path);
        pending_focus_identity_ = (it == focus_identity_.end()) ? std::string() : it->second;
        focus_layer_changed_ = true;   // 即使目标为空也要走「换层」分支
    }

    renderLibraryContent();
    // 进 / 出文件夹是一次导航：焦点必须落在新一层的第一项上。
    // 不接管的话，原来那张卡片已经被删除，焦点是空的 ——
    // 手柄按 A 没反应，看起来像「界面卡住了」。
    //
    // 进文件夹时跳过第 0 项（那是「全部文件夹」返回行）：
    // 进了桶之后按 A 又退出来，是最容易让人以为「点不动」的行为。
    //
    // giveFocus 推迟到下一帧：刚 addView 的子项还没走完一次布局，
    // 冷缓存时（抽帧回调随时会再重建一次列表）立即 giveFocus 偶发失效，
    // 焦点留在返回行上 —— 下一按 A 就退出了文件夹。
    // 焦点由 renderLibraryContent() 里统一处理（见 pending_focus_identity_）。
    // 换层之后要回到顶部：进文件夹还停在总览的滚动位置，
    // 首屏直接从第三张卡片开始，看着像内容丢了。
    if (library_scroller_) library_scroller_->setContentOffsetY(0.0f, false);
}

void FileBrowserActivity::navigateLibraryUp() {
    if (open_folder_.empty()) return;
    auto groups = MediaLibrary::getInstance().getGroups();
    const auto it = std::find_if(groups.begin(), groups.end(),
        [this](const MediaLibrary::Group& g) {
            if (g.folder.path == open_folder_) return true;
            std::string prefix = g.folder.path;
            if (!prefix.empty() && prefix.back() != '/') prefix += '/';
            return open_folder_.rfind(prefix, 0) == 0;
        });
    if (it == groups.end() || open_folder_ == it->folder.path) {
        // 已经在当前媒体库根目录，返回总览
        openFolder(std::string());
    } else {
        // 返回上一级子目录
        std::string parent = fs::path(open_folder_).parent_path().string();
        if (parent.size() < it->folder.path.size()) {
            parent = it->folder.path;
        }
        openFolder(parent);
    }
}

void FileBrowserActivity::renderLibraryContent() {
    // 与 renderSourcesContent() 保持一致：以 slot 为准同步一次。
    // DynamicBox 析构置空 slot 发生在 deletionPool drain，
    // 比 removeView 晚一帧；不同步就会在那一帧里对已删除的 Box 调 clearViews()。
    if (library_slot_) library_list_ = *library_slot_;
    if (!library_list_) return;

    // 重建会把列表项连同焦点一起销毁。先记下「焦点原本在第几项」，
    // 重建完按索引接回去 —— 记住指针没用，那个对象马上就没了。
    brls::View* prev = brls::Application::getCurrentFocus();
    int prev_idx = -1;
    // 同时记下「原来那一项是谁」。
    //
    // 只靠序号会在重建后指错项 —— 缩略图到达、筛选变化、重扫都会重建，
    // 同一序号可能已是另一部片子。这是本项目第二批要解决的核心问题，
    // 而这一处（renderLibraryContent 末尾）正是最容易漏掉的：
    // 它同步执行，会**覆盖** openFolder() 里延后一帧的身份恢复。
    // 实测：openFolder 的 giveFocus 把焦点给了 d3，120ms 后却变回 d2，
    // 就是被这里的按序号恢复抢走。
    std::string prev_identity;
    if (prev) {
        std::vector<brls::View*> before;
        collectFocusables(library_list_, before);
        for (size_t i = 0; i < before.size(); ++i) {
            if (before[i] == prev) {
                prev_idx = static_cast<int>(i);
                break;
            }
        }
        if (const std::string* id = viewIdentity(prev)) prev_identity = *id;
    }
    const bool focus_was_lost = (prev == nullptr) || brls::Application::isViewDead(prev);
    const bool prev_was_toolbar =
        (prev != nullptr && (prev == library_search_btn_ || prev == library_view_btn_));

    library_list_->clearViews();
    // 工具按钮现在在列表内部重建，旧指针随 clearViews 一起失效。
    library_search_btn_ = nullptr;
    library_view_btn_ = nullptr;

    auto& lib = MediaLibrary::getInstance();
    if (lib.getFolders().empty()) {
        auto detected = detectLocalMediaSources();
        // 清洗不再存在的排除项：拔卡后插回，应当重新默认选中。
        {
            std::vector<std::string> paths;
            paths.reserve(detected.size());
            for (const auto& [p, name] : detected) paths.push_back(p);
            pruneExcluded(setup_excluded_, paths);
        }
        if (!detected.empty()) {
            library_list_->addView(new EmptyState(
                ui::Icon::Video, i18n::tr("library.welcome_title", "欢迎使用 Yiuf Player"),
                i18n::tr("library.welcome_desc", "下面这些位置将加入媒体库\n扫描完成后可随时增删")));

            // 先列出**具体会扫描哪些路径**，再给「一键建立」。
            //
            // 修复前这里只写「(2 个文件夹)」—— 用户按 A 之前不知道会扫哪里，
            // 也不知道会不会把整张卡都扫进去（交接文档 01-findings.md 实测）。
            // 掌机上一个误扫的代价是几十秒的等待 + 一堆不想看的条目。
            library_list_->addView(new SectionHeader(
                i18n::tr("library.will_scan", "将扫描这些位置") + " · " +
                std::to_string(detected.size())));

            // 可勾选：默认全选，按 A 切换这一条。
            //
            // 修复前是「检测到多少就全导入」，用户无法排除下载目录或
            // 整张卡（交接文档 02-ux.md：播放器能导入的范围应当由用户决定）。
            for (const auto& [path, label] : detected) {
                const bool excluded = setup_excluded_.count(path) > 0;
                auto* row = new MediaCell(ui::Icon::Folder, label, path);
                row->setCheckState(excluded ? 0 : 1);
                row->setIdentity(path);
                const std::string p2 = path;
                row->registerClickAction([this, p2](brls::View*) {
                    // 切换后重建：勾选框状态由 setup_excluded_ 决定，
                    // 直接改视图状态会在下一次重建时丢失。
                    toggleExcluded(setup_excluded_, p2);
                    renderLibraryContent();
                    return true;
                });
                library_list_->addView(row);
            }

            size_t chosen = 0;
            for (const auto& [p, name] : detected) {
                if (isSelected(setup_excluded_, p)) ++chosen;
            }

            auto* one_click = new MediaCell(
                ui::Icon::Play, i18n::tr("library.one_click_setup", "一键建立影院"),
                chosen == detected.size()
                    ? i18n::tr("library.one_click_setup", "一键建立影院") + " (" +
                          std::to_string(chosen) + " " + i18n::tr("library.folders_count", "个文件夹") + ")"
                    : i18n::tr("library.one_click_setup", "一键建立影院") + " (" +
                          std::to_string(chosen) + " / " + std::to_string(detected.size()) + ")");
            one_click->setChevron(true);
            if (chosen == 0) {
                // 一个都没选时不给按 —— 按下去什么也不会发生，
                // 用户会以为按钮坏了。
                one_click->setFocusable(false);
            }
            one_click->registerClickAction([this, detected](brls::View*) {
                auto& ml = MediaLibrary::getInstance();
                size_t n = 0;
                for (const auto& [p, name] : detected) {
                    if (!isSelected(setup_excluded_, p)) continue;   // 用户取消勾选的不导入
                    ml.addFolder(p, name);
                    ++n;
                }
                if (n == 0) {
                    brls::Application::notify(
                        i18n::tr("library.none_selected", "没有选中任何目录"));
                    return true;
                }
                ml.save();
                brls::Application::notify(i18n::tr("library.folder_added_scanning", "已添加，正在扫描…"));
                startLibraryScan();
                refresh();
                return true;
            });
            library_list_->addView(one_click);

            auto* manual_btn = new MediaCell(
                ui::Icon::Folder, i18n::tr("library.manual_pick", "手动挑选媒体目录"),
                i18n::tr("library.hero_manual_desc", "选择含有音视频的本地存储或挂载路径"));
            manual_btn->setChevron(true);
            manual_btn->registerClickAction([this](brls::View*) {
                promptAddFolder();
                return true;
            });
            library_list_->addView(manual_btn);
        } else {
            library_list_->addView(new EmptyState(
                ui::Icon::Folder, i18n::tr("library.empty_title", "还没有添加任何媒体目录"),
                i18n::tr("library.empty_desc", "点击下方按钮或从「文件」标签页添加")));
            auto* add_folder = new MediaCell(
                ui::Icon::Plus, i18n::tr("library.add_folder", "添加媒体文件夹"),
                i18n::tr("library.hero_add_folder_desc", "选择含有音视频的本地存储或挂载目录"));
            add_folder->setChevron(true);
            add_folder->registerClickAction([this](brls::View*) {
                promptAddFolder();
                return true;
            });
            library_list_->addView(add_folder);
        }

        // 焦点接回：空库状态下同样确保首个操作按钮获得初始手柄焦点
        std::vector<brls::View*> empty_items;
        collectFocusables(library_list_, empty_items);
        if (!empty_items.empty() && focus_was_lost) {
            brls::Application::giveFocus(empty_items[0]);
        }
        return;
    }

    auto groups = lib.getGroups();
    auto& opt = LibraryViewOptions::get();

    // 把刮削标题灌进 MediaItem，供搜索与显示使用。
    //
    // 为什么放在这里而不是 MediaLibrary 内部：
    //   MediaLibrary 目前完全不依赖 MetadataStore（一个管扫描、一个管刮削）。
    //   在 getGroups() 里加依赖会让两个单例互相持锁 —— 这类跨单例加锁
    //   在本项目已经踩过死锁（见 AGENTS.md 陷阱 21）。
    //   放在渲染入口只多一次遍历，但依赖方向保持单向：Activity → 两个 store。
    fillDisplayTitles(groups);


    // 「全部平铺」与搜索都让文件夹层级不成立：
    // 搜索结果跨文件夹，再套一层「先进文件夹」就没有意义了。
    const bool flat = !library_query_.empty() || opt.group == LibraryGroup::Flat;
    if (flat) open_folder_.clear();

    // 文件夹被移除 / 换库之后，open_folder_ 可能指向已经不存在的目录
    if (!open_folder_.empty()) {
        const auto it = std::find_if(groups.begin(), groups.end(),
            [this](const MediaLibrary::Group& g) {
                if (g.folder.path == open_folder_) return true;
                std::string prefix = g.folder.path;
                if (!prefix.empty() && prefix.back() != '/') prefix += '/';
                return open_folder_.rfind(prefix, 0) == 0;
            });
        if (it == groups.end()) open_folder_.clear();
    }

    // 内容 / 筛选先落到每个文件夹上：目录卡上的计数必须与进去之后
    // 看到的条目数一致，否则「3 视频」点进去只有 1 条，像是丢了数据。
    const bool narrowing = opt.content != LibraryContent::All ||
                           opt.filter != LibraryFilter::All;
    std::vector<MediaLibrary::Group> filtered;
    filtered.reserve(groups.size());
    for (auto g : groups) {
        // 传搜索词。
        //
        // 说明一下为什么现在才传：搜索时 renderLibraryContent() 里的
        // `flat = !library_query_.empty() || ...` 会强制切到平铺视图，
        // 而平铺分支本来就传了 query —— 所以默认视图下搜索**一直是有效的**，
        // 这里不传也不会出错。
        //
        // 仍然显式传，是因为那层耦合很脆弱：哪天总览也支持搜索
        // （比如只搜当前目录），漏掉的这一处就会变成「打字没反应」，
        // 且很难联想到是这里。两处调用同一个函数，参数就应当一致。
        //
        // ⚠ 调试记录：我一度判断「总览搜索完全无效」，用抓帧对比
        // 「传/不传 query」两版，结果都是 6.64（有内容），
        // 证明上述 flat 强制切换确实兜住了。差点据此写进错误结论。
        g.videos = opt.apply(std::move(g.videos), library_query_);
        g.audios = opt.apply(std::move(g.audios), library_query_);
        // 筛选后为空的目录直接隐藏：这时的「0」不是真的空目录，
        // 而是「这一库没有符合筛选的条目」，摆一排空卡只会让人以为坏了
        if (narrowing && g.total() == 0) continue;
        filtered.push_back(std::move(g));
    }

    if (flat) {
        renderLibraryFlat(filtered);
    } else if (!open_folder_.empty()) {
        renderLibraryFolder(filtered);
    } else {
        renderLibraryOverview(filtered);
    }

    // 焦点接回：只有当当前 Tab 处于媒体库时才接回焦点，避免切到其他 Tab（如设置、文件）时将焦点错误抢回不可见的媒体库
    if (!tab_frame_ || tab_frame_->getActiveIndex() == 0) {
        // 模态安全守护：若视图与排序浮层正在显示，绝不能抢夺焦点（焦点必须留在浮层内）
        if (view_sheet_ && view_sheet_->isOpen()) {
            return;
        }
        std::vector<brls::View*> items;
        collectFocusables(library_list_, items);
        if (!items.empty()) {
            if (!pending_focus_identity_.empty() || focus_layer_changed_) {
                // 换层：用**目标层**记录的焦点身份，不用「此刻焦点」的身份。
                //
                // 换层瞬间焦点还停在旧层，而同一文件在两层的身份字符串相同
                //（文件夹里的行 vs 总览「最近添加」里的同一部片），
                // 按「此刻焦点」找回会匹配到错的那一个 —— 实测表现为
                // 「从文件夹返回，焦点落在最近添加的某一行上」。
                const std::string want = pending_focus_identity_;
                pending_focus_identity_.clear();
                focus_layer_changed_ = false;
                if (!want.empty()) {
                    for (auto* v : items) {
                        if (const std::string* id = viewIdentity(v);
                            id && *id == want) {
                            brls::Application::giveFocus(v);
                            return;
                        }
                    }
                }
                // 目标层还没记录（首次进入某个文件夹）：跳过返回行，
                // 落到第一张真实卡片上 —— 与旧行为一致，
                // 否则「按 A 又退出来」是最容易让人以为点不动的地方。
                const size_t idx = (items.size() > 1) ? 1 : 0;
                brls::Application::giveFocus(items[idx]);
                return;
            }
            if (!prev_identity.empty()) {
                // 按身份找回。找不到时退回末尾项，而不是跳回顶部 ——
                // 用户至少还在原来那一片区域。
                brls::View* hit = nullptr;
                for (auto* v : items) {
                    if (const std::string* id = viewIdentity(v);
                        id && *id == prev_identity) { hit = v; break; }
                }
                if (!hit) hit = items[std::min(prev_idx >= 0 ? prev_idx : 0,
                                              static_cast<int>(items.size()) - 1)];
                brls::Application::giveFocus(hit);
            } else if (prev_idx >= 0) {
                // 原来在哪一项就还给哪一项（越界时退到最后一项）
                const int idx = std::min(prev_idx, static_cast<int>(items.size()) - 1);
                brls::Application::giveFocus(items[idx]);
            } else if (focus_was_lost || (prev_was_toolbar && library_query_.empty())) {
                // 列表初次填充或失去焦点时，首个卡片获得焦点；若用户未主动搜索，默认焦点切回卡片
                brls::Application::giveFocus(items[0]);
            }
        }
    }
}

// 挑出「最该续播」的那一条，组装成首页主视觉的数据。
//
// 优先级：
//   1. 有断点（canResume）的记录里，最近播放的那条；
//   2. 没有可续播的，最近打开过的第一条（用于显示「最近打开 · 从头播放」）。
//
// 为什么要「最近播放」而不是「进度最多」：用户上次是被打断的，
// 想接着那部看；进度最多的可能是很久以前的另一部。
bool FileBrowserActivity::buildResumeHero(ResumeHeroSpec& out) const {
    auto recent = PlaybackHistory::getInstance().getRecentList(20);
    if (recent.empty()) return false;

    const HistoryRecord* pick = nullptr;
    for (const auto& r : recent) {
        if (canResume(r)) { pick = &r; break; }
    }
    if (!pick) {
        // 退而求其次：最近打开过的、未完成的
        for (const auto& r : recent) {
            if (!r.completed && r.position > 0) { pick = &r; break; }
        }
    }
    if (!pick) return false;

    // 从当前库里找这个文件对应的条目，拿它的名称与大小等信息。
    // 找不到说明文件已被删除 / 移出库 —— 不显示主视觉，避免点开报错。
    auto items = MediaLibrary::getInstance().getItems();
    auto it = std::find_if(items.begin(), items.end(),
        [&](const MediaItem& m) { return m.path == pick->path; });
    if (it == items.end()) return false;

    out = ResumeHeroSpec{};
    out.item = *it;
    out.title = it->prettyDisplayTitle();
    if (auto meta = MetadataStore::getInstance().get(it->path);
        meta && !meta->title.empty()) {
        out.title = meta->title;
    }

    // 探测分辨率与编码，供续播块的 chips 使用。
    //
    // 这个调用只读容器头、不解码，实测毫秒级。但它发生在渲染路径上，
    // 所以仍然只在「确实要显示主视觉」时执行（本函数提前 return false
    // 的分支不会走到这里）。
    {
        const VideoProbe probe = probeVideo(it->path);
        out.resolution_label = probe.resolutionLabel();
        // 编码名转成用户看得懂的写法：ffmpeg 给的是 "h264"/"hevc"/"av1"
        const std::string& c = probe.codec;
        if (c == "h264") out.codec_label = "H.264";
        else if (c == "hevc") out.codec_label = "HEVC";
        else if (c == "av1") out.codec_label = "AV1";
        else if (c == "vp9") out.codec_label = "VP9";
        else if (c == "mpeg4") out.codec_label = "MPEG-4";
        else out.codec_label.clear();   // 不认识的就不显示，别硬塞英文键名
    }
    out.position = pick->position;
    out.duration = pick->duration;
    out.can_resume = canResume(*pick);

    // 剧集信息：用真实季集号，不要用下标。
    //
    // 只在「这个文件确实属于某部被识别为剧集的目录」时才填。
    // SeriesDetector::detect 是按目录聚类的，这里把该文件所在目录的
    // 同批视频丢进去即可，代价一屏几十条，可以接受。
    std::vector<MediaItem> siblings;
    const std::string dir = fs::path(it->path).parent_path().string();
    for (const auto& m : items) {
        if (m.is_video() && fs::path(m.path).parent_path().string() == dir)
            siblings.push_back(m);
    }
    if (siblings.size() >= 2) {
        auto det = SeriesDetector::detect(siblings);
        for (const auto& sg : det.series) {
            for (size_t i = 0; i < sg.episodes.size(); ++i) {
                if (sg.episodes[i].path != it->path) continue;
                out.series_title = sg.title;
                out.season = sg.seasonOf(i);
                out.episode = sg.episodeOf(i);
                return true;
            }
        }
    }
    return true;
}

void FileBrowserActivity::renderLibraryOverview(const std::vector<MediaLibrary::Group>& groups) {
    auto& lib = MediaLibrary::getInstance();

    size_t total = 0;
    for (const auto& g : groups) total += g.total();

    if (total == 0) {
        // 区分「库是空的」和「筛掉了」：前者要让用户去设置里加目录，
        // 后者只要提示换个筛选条件
        const auto& opt = LibraryViewOptions::get();
        const bool narrowing = opt.content != LibraryContent::All ||
                               opt.filter != LibraryFilter::All;
        EmptyState* empty = narrowing
            ? new EmptyState(ui::Icon::Filter, i18n::tr("lib.filter_empty", "当前筛选下没有条目"),
                             i18n::tr("lib.filter_empty_desc", "换一个内容类型或筛选条件试试\n按 BACK 打开视图与排序"))
            : new EmptyState(ui::Icon::Video, i18n::tr("lib.no_media", "这些文件夹里还没有媒体文件"),
                             i18n::tr("lib.no_media_desc", "支持的视频与音频会自动进库\n按 Y 可以重新扫描"));
        if (narrowing) {
            empty->setAction(i18n::tr("library.reset_filter", "重置筛选"), [this]() {
                LibraryViewOptions::get().reset();
                LibraryViewOptions::get().save();
                refreshToolbar();
                renderLibraryContent();
            }, ui::Icon::Filter);
        } else {
            empty->setAction(i18n::tr("library.rescan_btn", "重新扫描"), [this]() {
                startLibraryScan();
            }, ui::Icon::Search);
        }
        library_list_->addView(empty);
        return;
    }

    // ── 继续观看：首页第一块 ──
    //
    // 放在文件夹之前，是因为用户打开播放器的第一件事通常是「接着看」，
    // 而不是「找文件夹」。修复前这条记录藏在「最近添加」第四行、靠近底栏，
    // 首焦点还给了第一个文件夹（交接文档 01-findings.md 实测）。
    //
    // 只在「按文件夹 + 不筛内容 + 不筛进度」时出现 —— 条件与「最近添加」
    // 一致：平铺视图里再插一块就是同一批内容出现两次；筛「仅视频」时
    // 还在这一块里放音乐，用户会以为筛选没生效。
    // 抽帧队列：续播主视觉 + 每张目录卡的前四个条目，统一排队。
    // 声明放在这里是因为续播块比文件夹区更早出现。
    std::vector<MediaItem> want_thumbs;

    ResumeHeroSpec hero_spec;
    if (LibraryViewOptions::get().showsRecent() && buildResumeHero(hero_spec)) {
        want_thumbs.push_back(hero_spec.item);
        library_list_->addView(new SectionHeader(
            i18n::tr("library.continue_watching", "继续观看")));

        auto* hero = new ResumeHero(hero_spec);
        hero->setHeight(hero->isCompact() ? ResumeHero::COMPACT_H : ResumeHero::HEIGHT);
        hero->setIdentity(hero_spec.item.path);
        const MediaItem hero_item = hero_spec.item;
        const bool hero_resume = hero_spec.can_resume;
        const int64_t hero_pos = hero_spec.position;
        if (ThumbnailCache::getInstance().enabled() &&
            !ThumbnailCache::getInstance().hasBackdrop(hero_item.path)) {
            auto alive_bd = std::make_shared<std::atomic<bool>>(true);
            alive_flags_.push_back(alive_bd);
            const CancellationToken cancel_bd = tasks_.token();
            ThumbnailCache::getInstance().requestBackdrop(
                hero_item.path, static_cast<double>(hero_pos),
                [alive_bd, cancel_bd, hero]() {
                    if (cancel_bd.cancelled() || !alive_bd->load()) return;
                    if (hero && !brls::Application::isViewDead(hero))
                        hero->refreshArt();
                }, cancel_bd);
        }

        auto play_fn = [hero_item, hero_resume, hero_pos]() {
            auto items = MediaLibrary::getInstance().getVideos();
            size_t idx = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i].path == hero_item.path) { idx = i; break; }
            }
            if (items.empty()) return;
            (void)hero_resume;
            (void)hero_pos;
            brls::Application::pushActivity(new PlayerActivity(items, idx));
        };
        auto info_fn = [this, hero_item]() {
            // 剧集条目 → 剧集详情页；单片 → 本地媒体信息。
            auto items = MediaLibrary::getInstance().getVideos();
            const std::string dir = fs::path(hero_item.path).parent_path().string();
            std::vector<MediaItem> siblings;
            for (const auto& m : items) {
                if (fs::path(m.path).parent_path().string() == dir) siblings.push_back(m);
            }
            if (siblings.size() >= 2) {
                auto det = SeriesDetector::detect(siblings);
                for (const auto& sg : det.series) {
                    for (const auto& ep : sg.episodes) {
                        if (ep.path == hero_item.path) {
                            brls::Application::pushActivity(new SeriesActivity(sg));
                            return;
                        }
                    }
                }
            }
            showMediaInfo(hero_item.path, hero_item.name);
        };

        hero->setOnPlay(play_fn);
        hero->setOnInfo(info_fn);
        hero->registerClickAction([play_fn](brls::View*) {
            play_fn();
            return true;
        });
        // 手柄上的独立「查看详情」动作（A 播放 / X 详情）。
        hero->registerAction(i18n::tr("resume.info", "查看详情"),
                             brls::ControllerButton::BUTTON_X,
                             [info_fn](brls::View*) {
                                 info_fn();
                                 return true;
                             });
        // 与下方媒体卡同宽（内容区 100%），使用圆角卡片而不是贴边全宽。
        hero->setWidthPercentage(100.0f);
        library_list_->addView(hero);
        if (hero->isCompact()) {
            library_list_->addView(new SectionHeader(
                i18n::tr("library.no_art_note", "无缩略图：直接按 A 继续播放")));
        }
    }

    // ── 分区标题行：我的媒体库 + 分段筛选 + 搜索 / 视图 ──
    {
        auto* head = new brls::Box();
        head->setAxis(brls::Axis::ROW);
        head->setWidthPercentage(100.0f);
        head->setHeight(48.0f);
        head->setAlignItems(brls::AlignItems::CENTER);
        head->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        head->setMarginTop(14.0f);
        head->setMarginBottom(6.0f);

        auto* title = new brls::Label();
        title->setText(i18n::tr("library.my_library", "我的媒体库"));
        title->setFontSize(ui::font::title());
        title->setTextColor(ui::palette().text);
        head->addView(title);

        auto* right = new brls::Box();
        right->setAxis(brls::Axis::ROW);
        right->setAlignItems(brls::AlignItems::CENTER);

        // 筛选：分段选择器（全部 / 视频 / 音乐）
        const auto cur = LibraryViewOptions::get().content;
        struct ChipDef { const char* id; LibraryContent value; std::string label; };
        const ChipDef defs[] = {
            {"all",   LibraryContent::All,       i18n::tr("library.filter_all", "全部")},
            {"video", LibraryContent::VideoOnly, i18n::tr("library.filter_video", "视频")},
            {"audio", LibraryContent::AudioOnly, i18n::tr("library.filter_audio", "音乐")},
        };
        for (const auto& d : defs) {
            auto* b = new ToolButton(d.label, ui::Icon::None, 14.0f);
            b->setCompact(true);
            b->setChipMode(true);
            b->setFontSize(14.0f);
            b->setHeight(36.0f);
            b->setActive(cur == d.value);
            const LibraryContent val = d.value;
            b->registerClickAction([this, val](brls::View*) {
                LibraryViewOptions::get().content = val;
                LibraryViewOptions::get().save();
                this->refreshToolbar();
                this->renderLibraryContent();
                return true;
            });
            b->setMarginLeft(6.0f);
            right->addView(b);
        }

        // 搜索（紧凑图标 + 文案，仍保留原 ToolButton 路径/提示）
        auto* search = new ToolButton(i18n::tr("common.search", "搜索"),
                                      ui::Icon::Search, 14.0f);
        search->setCompact(true);
        search->setFontSize(14.0f);
        search->setHeight(36.0f);
        search->setMarginLeft(10.0f);
        search->registerClickAction([this](brls::View*) {
            promptSearch();
            return true;
        });
        right->addView(search);
        library_search_btn_ = search;

        auto* view_btn = new ToolButton(LibraryViewOptions::get().shortSummary(),
                                        ui::Icon::Sliders, 14.0f);
        view_btn->setCompact(true);
        view_btn->setFontSize(14.0f);
        view_btn->setHeight(36.0f);
        view_btn->setChevron(true);
        view_btn->setMarginLeft(6.0f);
        view_btn->registerClickAction([this](brls::View*) {
            openViewSheet();
            return true;
        });
        right->addView(view_btn);
        library_view_btn_ = view_btn;

        head->addView(right);
        library_list_->addView(head);
    }

    // 一行 4 张。卡片自己左右各让 8，"缝"就有了，容器不需要管间距。
    brls::Box* row = nullptr;
    int col = 0;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const auto& g = groups[gi];
        if (col == 0) {
            row = new brls::Box();
            row->setAxis(brls::Axis::ROW);
            row->setWidthPercentage(100.0f);
            row->setHeight(MediaFolderCard::HEIGHT);
            library_list_->addView(row);
        }

        // 四宫格取前四个：视频优先，不足再用音乐补。
        // 不复制已有条目来凑满四格 —— 同一张画面出现两次，用户会以为
        // 文件夹里有两部片。
        std::vector<MediaItem> covers;
        covers.reserve(4);
        for (const auto& v : g.videos) {
            if (covers.size() >= 4) break;
            covers.push_back(v);
        }
        for (const auto& a : g.audios) {
            if (covers.size() >= 4) break;
            covers.push_back(a);
        }
        want_thumbs.insert(want_thumbs.end(), covers.begin(), covers.end());

        auto* card = new MediaFolderCard(g.folder.display_name, g.folder.path,
                                         std::move(covers),
                                         static_cast<int>(g.videos.size()),
                                         static_cast<int>(g.audios.size()));
        card->setIdentity(g.folder.path);   // 身份 = 文件夹路径
        card->setWidthPercentage(
            rowItemPercent(static_cast<int>(groups.size())));
        {
            const int row_count = static_cast<int>(
                std::min<size_t>(4, groups.size() - (gi - static_cast<size_t>(col))));
            card->setHorizontalInsets(col == 0 ? 0.0f : 8.0f,
                                      col == row_count - 1 ? 0.0f : 8.0f);
        }
        const std::string fpath = g.folder.path;
        const std::string fname = g.folder.display_name;
        card->registerClickAction([this, fpath](brls::View*) {
            openFolder(fpath);
            return true;
        });
        auto options_action = [this, fpath, fname](brls::View*) {
            showFolderOptions(fpath, fname);
            return true;
        };
        card->registerAction(i18n::tr("library.folder_options", "文件夹选项"),
                             brls::ControllerButton::BUTTON_X, options_action);
        card->setOnOptions([this, fpath, fname]() {
            showFolderOptions(fpath, fname);
        });
        // 键盘菜单键 / Shift+F10 打开同一菜单（与右侧 ··· 一致）。
        card->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_F10, brls::BRLS_KBD_MODIFIER_SHIFT},
                             options_action);
        card->registerAction(brls::BrlsKeyCombination{brls::BRLS_KBD_KEY_MENU}, options_action);
        row->addView(card);
        col = (col + 1) % 4;
    }
    // P1-3：单媒体库时双列布局右半边放空态占位卡（不抢焦点、不假装有内容）。
    if (groups.size() == 1 && row != nullptr) {
        auto* empty_slot = new EmptyFolderSlotBox(
            i18n::tr("library.no_other_libraries", "暂无其他媒体库"));
        empty_slot->setWidthPercentage(50.0f);
        row->addView(empty_slot);
        brls::Logger::info("首页单媒体库：已显示「暂无其他媒体库」空态占位");
    }

    // 最近添加：按文件修改时间倒序，跨文件夹取 8 条。
    // 只有目录卡时，刚拷进去的片子反而找不到。
    //
    // 它只在「按文件夹 + 不筛内容 + 不筛进度」时出现：平铺视图里再插一段
    // 最近添加就是同一批条目出现两次；筛「仅视频」时还在这一段里混音乐，
    // 用户会以为筛选没生效。
    requestThumbnails(want_thumbs);
    if (!LibraryViewOptions::get().showsRecent()) return;

    // 注意：这里**不能**再套 apply()。
    //
    // 「最近添加」的定义就是「按首次入库时间倒序」，它有自己的顺序。
    // 而 apply() 会按用户当前的排序选项（默认是名称）重排一遍 ——
    // 实测三条记录 z_new/m_middle/a_old 经过 apply 后变成
    // a_old/m_middle/z_new，这一栏彻底失去意义（fixture:
    // recent-additions-independent-of-name-sort）。
    //
    // 仍然需要 apply 的两个副作用：内容类型筛选、筛选条件。
    // 所以只做过滤，不动顺序。
    auto& opt = LibraryViewOptions::get();
    auto recent_all = lib.getRecent(8);
    std::vector<MediaItem> recent;
    recent.reserve(recent_all.size());
    for (auto& it : recent_all) {
        // content 是「只看视频/只看音乐」；filter 是「未看完/已看完」。
        if (opt.content == LibraryContent::VideoOnly && !it.is_video()) continue;
        if (opt.content == LibraryContent::AudioOnly && !it.is_audio()) continue;
        recent.push_back(std::move(it));
    }
    if (recent.empty()) return;

    requestThumbnails(recent);

    std::vector<MediaItem> recent_videos;
    std::vector<MediaItem> recent_audios;
    for (const auto& it : recent) {
        if (it.is_video()) recent_videos.push_back(it);
        else if (it.is_audio()) recent_audios.push_back(it);
    }

    library_list_->addView(
        new SectionHeader(i18n::tr("library.recent_count", "最近添加") + " · " + std::to_string(recent.size())));
    // 同一分组出现重复解析标题时（例如同一部剧的多集文件都解析成
    // "Evangelion"），主标题追加可区分的集号/文件短名，不看缩略图也能
    // 分辨是哪一集。
    std::unordered_map<std::string, int> recent_title_counts;
    for (const auto& it : recent) {
        ++recent_title_counts[normTitleKey(baseTitleForItem(it))];
    }
    for (const auto& item : recent) {
        MediaItem shown = item;
        const std::string base = baseTitleForItem(item);
        if (recent_title_counts[normTitleKey(base)] > 1) {
            const std::string suffix = duplicateSuffixForItem(item, base);
            if (!suffix.empty()) shown.display_title = base + " · " + suffix;
        }
        if (item.is_video()) {
            size_t idx = 0;
            for (size_t i = 0; i < recent_videos.size(); ++i) {
                if (recent_videos[i].path == item.path) { idx = i; break; }
            }
            auto* cell = makeVideoCell(shown, recent_videos, idx);
            cell->setHorizontalInset(0.0f);   // 与首页大卡/目录卡同一条 48dp 边线
            library_list_->addView(cell);
        } else if (item.is_audio()) {
            size_t idx = 0;
            for (size_t i = 0; i < recent_audios.size(); ++i) {
                if (recent_audios[i].path == item.path) { idx = i; break; }
            }
            auto* cell = makeAudioCell(shown, recent_audios, idx);
            cell->setHorizontalInset(0.0f);
            library_list_->addView(cell);
        }
    }
}

void FileBrowserActivity::renderLibraryFolder(const std::vector<MediaLibrary::Group>& groups) {
    const auto it = std::find_if(groups.begin(), groups.end(),
        [this](const MediaLibrary::Group& g) {
            if (g.folder.path == open_folder_) return true;
            std::string prefix = g.folder.path;
            if (!prefix.empty() && prefix.back() != '/') prefix += '/';
            return open_folder_.rfind(prefix, 0) == 0;
        });
    if (it == groups.end()) return;
    const MediaLibrary::Group& g = *it;

    // 规范化当前路径前缀（确保以 / 结尾且不含重复斜杠）
    std::string cur_prefix = open_folder_;
    while (cur_prefix.size() > 1 && cur_prefix.back() == '/') {
        cur_prefix.pop_back();
    }
    cur_prefix += '/';

    const bool is_root = (open_folder_ == g.folder.path);

    // 统计与收集：子文件夹 vs 当前目录直属文件
    struct SubfolderEntry {
        std::string name;
        std::string path;
        int video_count = 0;
        int audio_count = 0;
    };
    std::map<std::string, SubfolderEntry> subfolder_map;
    std::vector<MediaItem> direct_videos;
    std::vector<MediaItem> direct_audios;

    auto partition_item = [&](const MediaItem& item) {
        if (item.path.size() <= cur_prefix.size()) return;
        if (item.path.compare(0, cur_prefix.size(), cur_prefix) != 0) return;
        std::string rel = item.path.substr(cur_prefix.size());
        size_t slash = rel.find_first_of("/\\");
        if (slash == std::string::npos) {
            // 直接位于当前目录下
            if (item.is_video()) direct_videos.push_back(item);
            else if (item.is_audio()) direct_audios.push_back(item);
        } else {
            // 位于子目录下（聚合到下一级目录名）
            std::string sub_name = rel.substr(0, slash);
            std::string sub_path = cur_prefix + sub_name;
            auto& entry = subfolder_map[sub_name];
            entry.name = sub_name;
            entry.path = sub_path;
            if (item.is_video()) entry.video_count++;
            else if (item.is_audio()) entry.audio_count++;
        }
    };

    for (const auto& v : g.videos) partition_item(v);
    for (const auto& a : g.audios) partition_item(a);

    // 1. 返回行：和条目一样的卡片规格
    if (is_root) {
        // 在媒体库添加的顶层目录：返回总览
        std::string back_sub = g.folder.display_name;
        if (!g.videos.empty()) back_sub += " · " + std::to_string(g.videos.size()) + " " + i18n::tr("common.videos", "视频");
        if (!g.audios.empty()) back_sub += " · " + std::to_string(g.audios.size()) + " " + i18n::tr("common.audios", "音乐");
        auto* back = new MediaCell(ui::Icon::Back, i18n::tr("library.all_folders", "全部文件夹"), back_sub);
        back->registerClickAction([this](brls::View*) {
            openFolder(std::string());
            return true;
        });
        const std::string cur_fpath = g.folder.path;
        const std::string cur_fname = g.folder.display_name;
        back->registerAction(i18n::tr("library.folder_options", "文件夹选项"), brls::ControllerButton::BUTTON_X,
            [this, cur_fpath, cur_fname](brls::View*) {
                showFolderOptions(cur_fpath, cur_fname);
                return true;
            });
        library_list_->addView(back);
    } else {
        // 在子目录中：返回上级目录
        std::string cur_folder_name = fs::path(open_folder_).filename().string();
        std::string parent_folder_path = fs::path(open_folder_).parent_path().string();
        std::string parent_folder_name;
        if (parent_folder_path == g.folder.path) {
            parent_folder_name = g.folder.display_name;
        } else {
            parent_folder_name = fs::path(parent_folder_path).filename().string();
        }
        std::string back_title = ".. " + i18n::tr("common.parent_dir", "返回上级");
        std::string back_sub = cur_folder_name;
        size_t total_in_folder = direct_videos.size() + direct_audios.size();
        for (const auto& [_, sub] : subfolder_map) {
            total_in_folder += sub.video_count + sub.audio_count;
        }
        back_sub += " · " + std::to_string(total_in_folder) + " " + i18n::tr("common.items", "项");

        auto* back = new MediaCell(ui::Icon::Back, back_title, back_sub);
        back->registerClickAction([this, parent_folder_path](brls::View*) {
            openFolder(parent_folder_path);
            return true;
        });
        library_list_->addView(back);
    }

    // 2. 子文件夹（Subfolders）
    if (!subfolder_map.empty()) {
        library_list_->addView(new SectionHeader(
            i18n::tr("common.folders", "子文件夹") + " · " + std::to_string(subfolder_map.size())));
        for (const auto& [name, entry] : subfolder_map) {
            std::string sub_desc;
            if (entry.video_count > 0) {
                sub_desc += std::to_string(entry.video_count) + " " + i18n::tr("common.videos", "视频");
            }
            if (entry.audio_count > 0) {
                if (!sub_desc.empty()) sub_desc += " · ";
                sub_desc += std::to_string(entry.audio_count) + " " + i18n::tr("common.audios", "音乐");
            }
            auto* cell = new MediaCell(ui::Icon::Folder, entry.name, sub_desc);
            cell->setChevron(true);
            const std::string target_path = entry.path;
            cell->registerClickAction([this, target_path](brls::View*) {
                openFolder(target_path);
                return true;
            });
            library_list_->addView(cell);
        }
    }

    // 3. 直属视频（Direct Videos，按 Kodi 规则自动聚合剧集并保留独立单片）
    if (!direct_videos.empty()) {
        auto det = SeriesDetector::detect(direct_videos);

        // 剧集聚合条目：将多集动画/电视剧收敛为单个条目，点击进入沉浸式选集详情页
        if (!det.series.empty()) {
            library_list_->addView(new SectionHeader(
                i18n::tr("common.series", "剧集") + " · " + std::to_string(det.series.size())));
            for (const auto& s : det.series) {
                std::string sub = i18n::tr("lib.ep_count_prefix", "共 ") + std::to_string(s.episodes.size()) + i18n::tr("lib.ep_count_suffix", " 集");
                if (s.last_watched_idx >= 0) {
                    sub += i18n::tr("lib.ep_watched_prefix", " · 看到第 ") + std::to_string(s.last_watched_idx + 1) + i18n::tr("lib.ep_count_suffix", " 集");
                    if (s.last_watched_pos > 0) {
                        sub += " (" + MediaScanner::formatDuration(s.last_watched_pos) + ")";
                    }
                } else if (!s.release_date.empty()) {
                    sub = s.release_date.substr(0, 4) + " · " + sub;
                }

                auto* cell = new MediaCell(ui::Icon::Video, s.title, sub);
                cell->setChevron(true);
                if (s.rating > 0.0) {
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "★ %.1f", s.rating);
                    cell->setBadge(buf);
                } else {
                    cell->setBadge(std::to_string(s.episodes.size()) + i18n::tr("lib.ep_count_suffix", " 集"));
                }
                if (s.last_watched_dur > 0 && s.last_watched_pos > 0) {
                    cell->setProgress(static_cast<float>((double)s.last_watched_pos / s.last_watched_dur));
                }

                cell->registerClickAction([s](brls::View*) {
                    brls::Application::pushActivity(new SeriesActivity(s));
                    return true;
                });
                cell->registerAction(i18n::tr("media.get_info", "获取信息"), brls::ControllerButton::BUTTON_X, [this, s](brls::View*) {
                    showMediaInfo(s.representativeItem().path, s.title);
                    return true;
                });
                library_list_->addView(cell);
            }
        }

        // 独立单片/电影
        if (!det.standalone_videos.empty()) {
            library_list_->addView(new SectionHeader(
                i18n::tr("common.videos", "单片视频") + " · " + std::to_string(det.standalone_videos.size())));
            requestThumbnails(det.standalone_videos);
            for (size_t i = 0; i < det.standalone_videos.size(); ++i) {
                library_list_->addView(makeVideoCell(det.standalone_videos[i], det.standalone_videos, i));
            }
        }
    }

    // 4. 直属音频（Direct Audios）
    if (!direct_audios.empty()) {
        library_list_->addView(
            new SectionHeader(i18n::tr("common.audios", "音乐") + " · " + std::to_string(direct_audios.size())));
        requestThumbnails(direct_audios);
        for (size_t i = 0; i < direct_audios.size(); ++i) {
            library_list_->addView(makeAudioCell(direct_audios[i], direct_audios, i));
        }
    }

    // 5. 空状态
    if (subfolder_map.empty() && direct_videos.empty() && direct_audios.empty()) {
        auto* empty = new EmptyState(
            ui::Icon::Folder, i18n::tr("lib.folder_empty", "这个文件夹里没有媒体文件"),
            i18n::tr("lib.no_media_desc", "支持的视频与音频会自动进库\n按 Y 可以重新扫描"));
        empty->setAction(i18n::tr("library.rescan_btn", "重新扫描"), [this]() {
            startLibraryScan();
        }, ui::Icon::Search);
        library_list_->addView(empty);
    }
}

// 全部平铺：一屏四列的缩略图墙。
//
// 为什么不平铺成列表：列表一屏 8 条、每条只有一段文字，扫一屏读不到
// 「这批片长什么样」；墙一屏 12 张，靠画面就能认。代价是每条占的面板
// 更大，所以「按文件夹」仍然是默认结构。
void FileBrowserActivity::renderLibraryFlat(
    const std::vector<MediaLibrary::Group>& groups) {
    auto& opt = LibraryViewOptions::get();

    std::vector<MediaItem> all;
    for (const auto& g : groups) {
        all.insert(all.end(), g.videos.begin(), g.videos.end());
        all.insert(all.end(), g.audios.begin(), g.audios.end());
    }
    all = opt.apply(std::move(all), library_query_);

    if (all.empty()) {
        if (!library_query_.empty()) {
            auto* empty = new EmptyState(
                ui::Icon::Search, i18n::tr("lib.search_no_match", "没有找到「") + library_query_ + "」",
                i18n::tr("lib.search_try_other", "换个关键词，或再点一次搜索框清空"));
            empty->setAction(i18n::tr("common.clear", "清空"), [this]() {
                library_query_.clear();
                refreshToolbar();
                renderLibraryContent();
            }, ui::Icon::Close);
            library_list_->addView(empty);
        } else {
            auto* empty = new EmptyState(
                ui::Icon::Filter, i18n::tr("lib.filter_empty", "当前筛选下没有条目"),
                i18n::tr("lib.filter_empty_desc", "换一个内容类型或筛选条件试试\n按 BACK 打开视图与排序"));
            empty->setAction(i18n::tr("library.reset_filter", "重置筛选"), [this]() {
                LibraryViewOptions::get().reset();
                LibraryViewOptions::get().save();
                refreshToolbar();
                renderLibraryContent();
            }, ui::Icon::Filter);
            library_list_->addView(empty);
        }
        return;
    }

    std::vector<MediaItem> videos;
    std::vector<MediaItem> audios;
    for (auto& it : all) {
        if (it.is_video()) videos.push_back(it);
        else if (it.is_audio()) audios.push_back(it);
    }

    requestThumbnails(videos);
    requestThumbnails(audios);

    auto renderGrid = [this](std::vector<MediaItem>& seg, bool is_video) {
        brls::Box* row = nullptr;
        int col = 0;
        for (size_t i = 0; i < seg.size(); ++i) {
            if (col == 0) {
                row = new brls::Box();
                row->setAxis(brls::Axis::ROW);
                row->setWidthPercentage(100.0f);
                row->setHeight(MediaGridCard::HEIGHT);
                library_list_->addView(row);
            }
            brls::View* card = is_video ? makeVideoCard(seg[i], seg, i)
                                        : makeAudioCard(seg[i], seg, i);
            // 卡片自己让左右边形成缝，容器不管间距。
            // 宽度按该行实际张数分配：最后一行不足 4 张时也铺满，
            // 否则右下角会留一块空白（实测 3 张目录卡时右侧空 260px）。
            const int remaining = static_cast<int>(seg.size()) - static_cast<int>(i);
            card->setWidthPercentage(rowItemPercent(std::min(remaining, kMaxPerRow)));
            {
                const int row_start = static_cast<int>(i) - col;
                const int row_count = std::min(kMaxPerRow,
                    static_cast<int>(seg.size()) - row_start);
                if (auto* fc = dynamic_cast<MediaFolderCard*>(card)) {
                    fc->setHorizontalInsets(col == 0 ? 0.0f : 8.0f,
                                            col == row_count - 1 ? 0.0f : 8.0f);
                } else if (auto* gc = dynamic_cast<MediaGridCard*>(card)) {
                    gc->setHorizontalInsets(col == 0 ? 0.0f : 8.0f,
                                            col == row_count - 1 ? 0.0f : 8.0f);
                }
            }
            row->addView(card);
            col = (col + 1) % 4;
        }
    };

    if (!videos.empty()) {
        auto det = SeriesDetector::detect(videos);

        // 1. 剧集海报墙（Series Poster Wall）
        if (!det.series.empty()) {
            library_list_->addView(
                new SectionHeader(i18n::tr("common.series", "剧集与番剧") + " · " + std::to_string(det.series.size())));
            brls::Box* row = nullptr;
            int col = 0;
            for (size_t i = 0; i < det.series.size(); ++i) {
                const auto& s = det.series[i];
                if (col == 0) {
                    row = new brls::Box();
                    row->setAxis(brls::Axis::ROW);
                    row->setWidthPercentage(100.0f);
                    row->setHeight(MediaGridCard::HEIGHT);
                    library_list_->addView(row);
                }
                std::string sub = i18n::tr("lib.ep_count_prefix", "共 ") + std::to_string(s.episodes.size()) + i18n::tr("lib.ep_count_suffix", " 集");
                if (s.last_watched_idx >= 0) {
                    sub += i18n::tr("lib.ep_watched_prefix", " · 看到第 ") + std::to_string(s.last_watched_idx + 1) + i18n::tr("lib.ep_count_suffix", " 集");
                } else if (!s.release_date.empty()) {
                    sub = s.release_date.substr(0, 4) + " · " + sub;
                }
                float prog = (s.last_watched_dur > 0 && s.last_watched_pos > 0)
                                 ? static_cast<float>((double)s.last_watched_pos / s.last_watched_dur)
                                 : -1.0f;
                auto* card = new MediaGridCard(s.representativeItem(), s.title, sub, prog);
                if (s.rating > 0.0) {
                    char buf[16];
                    std::snprintf(buf, sizeof(buf), "★ %.1f", s.rating);
                    card->setBadge(buf);
                } else {
                    card->setBadge(std::to_string(s.episodes.size()) + i18n::tr("lib.ep_count_suffix", " 集"));
                }
                card->setWidthPercentage(25.0f);   // 剧集列表固定 4 列（数量通常 >= 4）
                {
                    const int row_start = static_cast<int>(i) - col;
                    const int row_count = std::min(kMaxPerRow,
                        static_cast<int>(det.series.size()) - row_start);
                    card->setHorizontalInsets(col == 0 ? 0.0f : 8.0f,
                                              col == row_count - 1 ? 0.0f : 8.0f);
                }
                card->registerClickAction([s](brls::View*) {
                    brls::Application::pushActivity(new SeriesActivity(s));
                    return true;
                });
                card->registerAction(i18n::tr("media.get_info", "获取信息"), brls::ControllerButton::BUTTON_X, [this, s](brls::View*) {
                    showMediaInfo(s.representativeItem().path, s.title);
                    return true;
                });
                row->addView(card);
                col = (col + 1) % 4;
            }
        }

        // 2. 电影与独立单片
        if (!det.standalone_videos.empty()) {
            library_list_->addView(
                new SectionHeader(i18n::tr("common.movies", "电影与单片") + " · " + std::to_string(det.standalone_videos.size())));
            renderGrid(det.standalone_videos, true);
        }
    }
    if (!audios.empty()) {
        library_list_->addView(
            new SectionHeader(i18n::tr("common.audios", "音乐") + " · " + std::to_string(audios.size())));
        renderGrid(audios, false);
    }
}

void FileBrowserActivity::requestThumbnails(const std::vector<MediaItem>& items) {
    if (!ThumbnailCache::getInstance().enabled()) return;

    std::vector<std::string> paths;
    paths.reserve(items.size());
    for (const auto& it : items) {
        if (it.is_video() || it.is_audio()) paths.push_back(it.path);
    }
    if (paths.empty()) return;

    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    const CancellationToken cancel = tasks_.token();
    ThumbnailCache::getInstance().requestBatch(paths, [this, alive, cancel]() {
        if (cancel.cancelled() || !alive->load()) return;   // Activity 已销毁
        // 重建一次列表让新生成的帧显示出来。用重建而不是只标脏：
        // 缩略图路径是在构造卡片时算好的，不重建就还是旧值。
        renderLibraryContent();
    }, cancel);
}

// 设置页：原来散落在「存储位置」「视频库」里的配置项全部收在这里。
// 设置页：左分类 + 右内容两栏（v4「放映室」）。
//
// 分类固定为：播放 / 字幕 / 媒体库 / 外观 / 网络与插件 / 关于。
// 左栏常驻，不随右栏滚动 —— 从「播放」跳到「外观」只需按一次方向键。
brls::View* FileBrowserActivity::createSettingsView() {
    // 测试/截图钩子：直接打开指定设置分类（0..5）。
    if (const char* cat_env = std::getenv("MUVIK_SETTINGS_CATEGORY")) {
        int cat = std::atoi(cat_env);
        if (cat >= 0 && cat <= 5) {
            settings_category_ = cat;
            brls::Logger::info("自检：设置页打开分类 {}", cat);
        }
    }
    auto* settings_root = new SettingsRootBox();
    auto* root = settings_root;
    root->setAxis(brls::Axis::ROW);
    root->setGrow(1.0f);
    root->setAlignItems(brls::AlignItems::STRETCH);
    root->setMarginLeft(CONTENT_SAFE_MARGIN);
    root->setMarginRight(CONTENT_SAFE_MARGIN);
    root->setPaddingTop(8.0f);
    root->setPaddingBottom(8.0f);

    auto* left = new SettingsPanelBox();
    left->setWidth(236.0f);
    left->setMarginRight(16.0f);
    left->setPadding(10.0f);
    settings_menu_slot_ = DynamicBox::makeSlot();
    settings_menu_ = new DynamicBox(settings_menu_slot_);
    *settings_menu_slot_ = settings_menu_;
    settings_menu_->setAxis(brls::Axis::COLUMN);
    // 左分类栏在矮屏（如 1280×600）上可能超出可用高度，包一层滚动容器，
    // 不再把底部分类直接裁掉。
    {
        brls::ScrollingFrame* left_scroll = new brls::ScrollingFrame();
        left_scroll->setGrow(1.0f);
        left_scroll->setWidthPercentage(100.0f);
        styleScrollingFrame(left_scroll);
        left_scroll->setContentView(settings_menu_);
        left->addView(left_scroll);
    }
    root->addView(left);

    auto* right = new SettingsPanelBox();
    right->setGrow(1.0f);
    right->setPadding(8.0f);
    brls::ScrollingFrame* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    styleScrollingFrame(scroller);

    settings_slot_ = DynamicBox::makeSlot();
    settings_list_ = new DynamicBox(settings_slot_);
    *settings_slot_ = settings_list_;
    settings_list_->setAxis(brls::Axis::COLUMN);
    settings_list_->setPaddingLeft(8.0f);
    settings_list_->setPaddingRight(8.0f);
    // P1-2：底部固定操作栏上方留 112dp 安全区，最后一项获得焦点时
    // 仍能滚到操作栏之上，不会被裁切/遮挡。
    settings_list_->setPaddingBottom(112.0f);
    scroller->setContentView(settings_list_);
    right->addView(scroller);
    root->addView(right);

    renderSettingsContent();
    brls::Logger::info("设置页：右侧列表底部安全区=112px，左侧分类栏支持滚动");
    settings_root->focus_provider_ = [this]() -> brls::View* {
        if (!settings_menu_) return nullptr;
        int i = 0;
        for (auto* child : settings_menu_->getChildren()) {
            auto* cell = dynamic_cast<MediaCell*>(child);
            if (!cell) continue;
            if (i == settings_category_) return cell;
            ++i;
        }
        return nullptr;
    };
    return root;
}

void FileBrowserActivity::selectSettingsCategory(int category) {
    if (category < 0 || category > 5) return;
    if (settings_category_ == category) return;
    settings_category_ = category;
    if (settings_menu_) {
        int i = 0;
        for (auto* child : settings_menu_->getChildren()) {
            auto* cell = dynamic_cast<MediaCell*>(child);
            if (!cell) continue;
            cell->setSelected(i == category);
            ++i;
        }
    }
    // 点击回调来自左侧菜单 cell，这里只重建右侧面板，不销毁点击源。
    renderSettingsPanel(false);
}

void FileBrowserActivity::renderSettingsMenu() {
    if (settings_menu_slot_) settings_menu_ = *settings_menu_slot_;
    if (!settings_menu_) return;
    settings_menu_->clearViews();

    // 菜单标题
    auto* kicker = new brls::Label();
    kicker->setText(i18n::tr("common.settings", "设置"));
    kicker->setFontSize(ui::font::caption());
    kicker->setTextColor(ui::palette().textMute);
    kicker->setMarginLeft(14.0f);
    kicker->setMarginTop(6.0f);
    kicker->setMarginBottom(8.0f);
    settings_menu_->addView(kicker);

    struct CatDef { ui::Icon icon; std::string label; };
    const CatDef cats[] = {
        {ui::Icon::Play,       i18n::tr("settings.cat_playback",   "播放")},
        {ui::Icon::Subtitles,  i18n::tr("settings.cat_subtitle",   "字幕")},
        {ui::Icon::Folder,     i18n::tr("settings.cat_library",    "媒体库")},
        {ui::Icon::Brightness, i18n::tr("settings.cat_appearance", "外观")},
        {ui::Icon::Plugin,     i18n::tr("settings.cat_network",    "网络与插件")},
        {ui::Icon::Info,       i18n::tr("settings.cat_about",      "关于")},
    };
    int idx = 0;
    for (const auto& c : cats) {
        auto* cell = new MediaCell(c.icon, c.label, "");
        cell->setHeight(64.0f);
        cell->setMarginBottom(16.0f);
        cell->setQuietFocus(true);
        cell->setSelected(idx == settings_category_);
        const int target = idx;
        cell->registerClickAction([this, target](brls::View*) {
            selectSettingsCategory(target);
            return true;
        });
        settings_menu_->addView(cell);
        ++idx;
    }
}

void FileBrowserActivity::renderSettingsPanel(bool restore_focus) {
    if (settings_slot_) settings_list_ = *settings_slot_;
    if (!settings_list_) return;

    int prev_idx = -1;
    brls::View* prev = brls::Application::getCurrentFocus();
    const bool prev_in_settings_list = [&]() {
        if (!prev) return false;
        std::vector<brls::View*> old_items;
        collectFocusables(settings_list_, old_items);
        for (size_t i = 0; i < old_items.size(); ++i) {
            if (old_items[i] == prev) { prev_idx = static_cast<int>(i); return true; }
        }
        return false;
    }();
    (void)prev_in_settings_list;

    // 销毁旧内容前清掉指向旧行的指针，避免回调里悬垂。
    default_scraper_row_ = nullptr;
    settings_list_->clearViews();

    auto* list = settings_list_;
    auto& lib = MediaLibrary::getInstance();

    auto addPanelHeader = [list](const std::string& label) {
        auto* title = new brls::Label();
        title->setText(label);
        title->setFontSize(ui::font::title());
        title->setTextColor(ui::palette().text);
        title->setMarginLeft(8.0f);
        title->setMarginTop(8.0f);
        title->setMarginBottom(8.0f);
        list->addView(title);
    };

    auto fpsValueLabel = [](int fps) {
        if (fps <= 0) return i18n::tr("settings.fps_auto", "自动（跟随屏幕）");
        return std::to_string(fps) + " FPS";
    };

    if (settings_category_ == 0) {
        // ── 播放：显示 / 帧率 / 控制 ──
        addPanelHeader(i18n::tr("settings.cat_playback", "播放"));
        list->addView(new SectionHeader(i18n::tr("settings.group_playback_display", "播放与显示")));

        {
            const bool fs = DisplayMode::isFullscreen();
            auto* fs_row = new MediaCell(
                ui::Icon::Aspect,
                i18n::tr("settings.display", "显示与视口"),
                i18n::tr("settings.display_desc", "内置 16:10 / 16:9 / 宽屏与沉浸黑边适配"));
            fs_row->setValue(fs ? i18n::tr("settings.fullscreen", "全屏") : i18n::tr("settings.windowed", "窗口"));
            fs_row->setChevron(true);
            fs_row->registerClickAction([fs_row](brls::View*) {
                DisplayMode::toggleFullscreen(true);
                const bool now_fs = DisplayMode::isFullscreen();
                fs_row->setValue(now_fs ? i18n::tr("settings.fullscreen", "全屏")
                                        : i18n::tr("settings.windowed", "窗口"));
                return true;
            });
            list->addView(fs_row);
        }
        {
            const int cur_fps = DisplayMode::getTargetFps();
            auto* fps_row = new MediaCell(
                ui::Icon::Speed,
                i18n::tr("settings.fps_limit", "帧率上限"),
                i18n::tr("settings.fps_limit_desc_short", "跟随显示器刷新率或自定义限帧"));
            fps_row->setValue(fpsValueLabel(cur_fps));
            fps_row->setChevron(true);
            fps_row->registerClickAction([this, fps_row](brls::View*) {
                showFpsLimitDialog(fps_row);
                return true;
            });
            list->addView(fps_row);
        }

        list->addView(new SectionHeader(i18n::tr("settings.group_playback_control", "控制")));
        {
            const bool swap = InputSettings::isSwapAB();
            auto* swap_row = new MediaCell(
                ui::Icon::Gamepad,
                i18n::tr("settings.swap_ab", "手柄确认键"),
                i18n::tr("settings.swap_ab_desc_short", "Switch / Xbox 按键布局，即时生效"));
            swap_row->setValue(swap ? i18n::tr("settings.layout_switch_short", "Switch 布局")
                                    : i18n::tr("settings.layout_xbox_short", "Xbox 布局"));
            swap_row->setChevron(true);
            swap_row->registerClickAction([swap_row](brls::View*) {
                InputSettings::toggleSwapAB();
                const bool now_swap = InputSettings::isSwapAB();
                swap_row->setValue(now_swap ? i18n::tr("settings.layout_switch_short", "Switch 布局")
                                            : i18n::tr("settings.layout_xbox_short", "Xbox 布局"));
                brls::Application::notify(i18n::tr("settings.swap_ab", "手柄确认键") + "：" +
                                          (now_swap ? i18n::tr("set.layout_switch", "Switch (右键确认)") : i18n::tr("set.layout_xbox", "Xbox (下键确认)")));
                return true;
            });
            list->addView(swap_row);
        }
        {
            auto* keymap_row = new MediaCell(
                ui::Icon::Buttons,
                i18n::tr("settings.keymap_icon", "按键图标样式"),
                i18n::tr("settings.keymap_icon_desc_short", "Xbox / PS / Switch 图标风格"));
            keymap_row->setValue(Keymap::styleToString(Keymap::getStyle()));
            keymap_row->setChevron(true);
            keymap_row->registerClickAction([this, keymap_row](brls::View*) {
                showKeymapDialog(keymap_row);
                return true;
            });
            list->addView(keymap_row);
        }
    } else if (settings_category_ == 1) {
        // ── 字幕：默认样式（播放器启动时读取同一份 UISettings） ──
        addPanelHeader(i18n::tr("settings.cat_subtitle", "字幕"));
        list->addView(new SectionHeader(i18n::tr("settings.group_subtitle", "字幕样式")));

        {
            SubtitleStyle st;
            st.load();
            char buf[16];
            std::snprintf(buf, sizeof(buf), "%.2f", st.scale());
            auto* row = new MediaCell(
                ui::Icon::Subtitles,
                i18n::tr("settings.subtitle_scale", "字幕字号") + "：" + buf + "×",
                i18n::tr("settings.subtitle_style_desc", "播放器内也会使用这里的默认字幕样式"));
            row->registerClickAction([row](brls::View*) {
                SubtitleStyle s;
                s.load();
                s.cycleScale();
                s.save();
                char b[16];
                std::snprintf(b, sizeof(b), "%.2f", s.scale());
                row->setTitle(i18n::tr("settings.subtitle_scale", "字幕字号") + "：" + b + "×");
                return true;
            });
            list->addView(row);
        }
        {
            SubtitleStyle st;
            st.load();
            auto* row = new MediaCell(
                ui::Icon::Info,
                i18n::tr("settings.subtitle_color", "字幕颜色") + "：" +
                    i18n::tr("sub_color." + st.colorName(), "白色"),
                i18n::tr("settings.subtitle_style_desc", "播放器内也会使用这里的默认字幕样式"));
            row->registerClickAction([row](brls::View*) {
                SubtitleStyle s;
                s.load();
                s.cycleColor();
                s.save();
                row->setTitle(i18n::tr("settings.subtitle_color", "字幕颜色") + "：" +
                              i18n::tr("sub_color." + s.colorName(), "白色"));
                return true;
            });
            list->addView(row);
        }
        {
            SubtitleStyle st;
            st.load();
            auto* row = new MediaCell(
                ui::Icon::Subtitles,
                i18n::tr("settings.subtitle_border", "描边") + "：" +
                    (st.border() ? i18n::tr("common.on", "开") : i18n::tr("common.off", "关")),
                i18n::tr("settings.subtitle_style_desc", "播放器内也会使用这里的默认字幕样式"));
            row->registerClickAction([row](brls::View*) {
                SubtitleStyle s;
                s.load();
                s.toggleBorder();
                s.save();
                row->setTitle(i18n::tr("settings.subtitle_border", "描边") + "：" +
                              (s.border() ? i18n::tr("common.on", "开") : i18n::tr("common.off", "关")));
                return true;
            });
            list->addView(row);
        }
        {
            SubtitleStyle st;
            st.load();
            auto* row = new MediaCell(
                ui::Icon::Info,
                i18n::tr("settings.subtitle_shadow", "阴影") + "：" +
                    (st.shadow() ? i18n::tr("common.on", "开") : i18n::tr("common.off", "关")),
                i18n::tr("settings.subtitle_style_desc", "播放器内也会使用这里的默认字幕样式"));
            row->registerClickAction([row](brls::View*) {
                SubtitleStyle s;
                s.load();
                s.toggleShadow();
                s.save();
                row->setTitle(i18n::tr("settings.subtitle_shadow", "阴影") + "：" +
                              (s.shadow() ? i18n::tr("common.on", "开") : i18n::tr("common.off", "关")));
                return true;
            });
            list->addView(row);
        }
    } else if (settings_category_ == 2) {
        // ── 媒体库 ──
        addPanelHeader(i18n::tr("settings.cat_library", "媒体库"));
        list->addView(new SectionHeader(i18n::tr("settings.group_library", "媒体库")));

        auto* add_folder = new MediaCell(
            ui::Icon::Plus, i18n::tr("library.add_folder", "添加媒体文件夹"),
            i18n::tr("settings.add_folder_desc", "选择包含视频 / 音乐的目录，自动扫描并记住"));
        add_folder->registerClickAction([this](brls::View*) {
            promptAddFolder();
            return true;
        });
        list->addView(add_folder);

        for (const auto& f : lib.getFolders()) {
            // **路径做 ~ 缩写。**
            auto* cell = new MediaCell(ui::Icon::Folder, f.display_name,
                                       AppPaths::shortenForDisplay(f.path));
            cell->setChevron(true);
            std::string path = f.path;
            std::string name = f.display_name;
            cell->registerClickAction([this, path, name](brls::View*) {
                showFolderOptions(path, name);
                return true;
            });
            list->addView(cell);
        }

        auto* rescan = new MediaCell(
            ui::Icon::Search, i18n::tr("settings.rescan", "重新扫描媒体库"),
            lib.isScanning() ? i18n::tr("settings.scanning", "扫描进行中…")
                             : i18n::tr("settings.rescan_desc", "更新新增或修改的文件"));
        rescan->registerClickAction([this](brls::View*) {
            startLibraryScan();
            return true;
        });
        list->addView(rescan);

        auto* cache = new MediaCell(
            ui::Icon::Info, i18n::tr("settings.clear_cache", "清空扫描缓存"),
            i18n::tr("settings.clear_cache_desc", "不清除文件夹，只丢弃已缓存的条目与文件签名"));
        cache->registerClickAction([this](brls::View*) {
            // 与 `MUVIK_CLEAR_CACHE` 钩子共用一个处理函数（见 `clearScanCache()`），
            // 否则测试钩子测的与用户点的是两条代码路径。
            clearScanCache();
            return true;
        });
        list->addView(cache);
    } else if (settings_category_ == 3) {
        // ── 外观 ──
        addPanelHeader(i18n::tr("settings.cat_appearance", "外观"));
        list->addView(new SectionHeader(i18n::tr("settings.group_appearance", "外观")));

        {
            ThemeItem cur_theme = getCurrentTheme();
            auto* row = new MediaCell(
                ui::Icon::Info,
                i18n::tr("settings.theme", "主题风格"),
                i18n::tr("settings.theme_desc", "深色 / OLED 真黑 / 浅色 / 创意工坊自定义主题"));
            row->setValue(cur_theme.name);
            row->setChevron(true);
            row->registerClickAction([this, row](brls::View*) {
                showThemeDialog(row);
                return true;
            });
            list->addView(row);
        }
        {
            const auto& opts = FontScale::options();
            const size_t idx = FontScale::currentIndex();
            auto* row = new MediaCell(
                ui::Icon::Search,
                i18n::tr("settings.font_scale", "界面字号"),
                i18n::tr("settings.font_scale_desc",
                         i18n::tr("set.font_scale_desc", "按观看距离选择：掌机握持、桌面、外接电视各不相同")));
            row->setValue(i18n::tr(opts[idx].label, opts[idx].label));
            row->setChevron(true);
            row->registerClickAction([this, row](brls::View*) {
                FontScale::cycle();
                const auto& o = FontScale::options();
                const size_t i = FontScale::currentIndex();
                row->setValue(i18n::tr(o[i].label, o[i].label));
                applyMuvikTheme();
                refresh();
                brls::Application::notify(i18n::tr("settings.font_scale_applied",
                                                   i18n::tr("set.font_scale_applied", "字号已切换，界面正在重排")));
                return true;
            });
            list->addView(row);
        }
        {
            std::string cur_lang = i18n::getLanguage();
            std::string display_lang = (cur_lang == "zh-Hans") ? i18n::tr("set.lang_zh", "简体中文") : (cur_lang == "en-US" ? "English" : i18n::tr("set.lang_auto", "跟随系统 / Auto"));
            auto* lang_row = new MediaCell(
                ui::Icon::Subtitles,
                i18n::tr("settings.language", "界面语言 / Language"),
                i18n::tr("settings.language_desc", "选择应用程序显示语言"));
            lang_row->setValue(display_lang);
            lang_row->setChevron(true);
            lang_row->registerClickAction([this, lang_row](brls::View*) {
                showLanguageDialog(lang_row);
                return true;
            });
            list->addView(lang_row);
        }
    } else if (settings_category_ == 4) {
        // ── 网络与插件 ──
        addPanelHeader(i18n::tr("settings.cat_network", "网络与插件"));
        list->addView(new SectionHeader(i18n::tr("settings.plugins", "插件")));

        auto* plugins = new MediaCell(
            ui::Icon::Plugin, i18n::tr("settings.plugins_manage", "插件管理"),
            i18n::tr("settings.plugins_desc", "安装 / 移除视频源与刮削源，来自 ZIP 或目录"));
        plugins->setChevron(true);
        plugins->registerClickAction([](brls::View*) {
            brls::Application::pushActivity(new PluginManagerActivity());
            return true;
        });
        list->addView(plugins);

        // 刮削器是**可选能力**：未安装时不打扰浏览与播放，
        // 只在设置页的「网络与插件」分组里展示一行状态+入口。
        // 状态按实际能力区分：未安装 / 待配置 / 自动 · 源名称 / 指定源名称。
        // 模板与示例插件可以展示能力，但不作为「已就绪的默认源」。
        list->addView(new SectionHeader(i18n::tr("settings.group_scraper", "刮削（可选）")));
        const auto all_plugins = PluginManager::getInstance().getPlugins();
        std::vector<LoadedPlugin> scraper_plugins;
        for (const auto& p : all_plugins) {
            if (p.has_scraper) scraper_plugins.push_back(p);
        }
        bool any_ready = false;
        bool any_needs_config = false;
        std::string first_ready_name;
        std::string first_ready_path;
        for (const auto& p : scraper_plugins) {
            bool configured = true;
            if (p.is_js_plugin) {
                auto js = PluginManager::getInstance().getJSPlugin(p.id);
                if (js) {
                    for (const auto& f : js->getSettings()) {
                        std::string v = PluginConfigStore::getInstance().get(p.id, f.key);
                        if (v.empty()) v = f.default_value;
                        if (v.empty()) { configured = false; break; }
                    }
                }
            }
            if (!configured) any_needs_config = true;
            if (!p.is_example && configured && !any_ready) {
                any_ready = true;
                first_ready_name = p.name;
                first_ready_path = p.path;
            }
        }
        if (scraper_plugins.empty()) {
            auto* row = new MediaCell(
                ui::Icon::Search,
                i18n::tr("settings.scraper_title", "刮削器"),
                i18n::tr("settings.scraper_not_installed_desc", "可在插件管理中安装刮削源"));
            row->setValue(i18n::tr("settings.scraper_not_installed", "未安装"));
            row->setValueAccent(false);
            row->setChevron(true);
            row->registerClickAction([](brls::View*) {
                brls::Application::pushActivity(new PluginManagerActivity());
                return true;
            });
            list->addView(row);
            brls::Logger::info("设置页：刮削器（可选）未配置，显示可选入口");
        } else if (!any_ready) {
            auto* row = new MediaCell(
                ui::Icon::Search,
                i18n::tr("settings.scraper_title", "刮削器"),
                i18n::tr("settings.scraper_needs_config_desc",
                         "完成服务配置后可获取影片信息"));
            row->setValue(i18n::tr("settings.scraper_needs_config", "待配置"));
            row->setValueAccent(false);
            row->setChevron(true);
            row->registerClickAction([](brls::View*) {
                brls::Application::pushActivity(new PluginManagerActivity());
                return true;
            });
            list->addView(row);
            brls::Logger::info("设置页：刮削器已安装但待配置（{} 个）",
                               scraper_plugins.size());
        } else {
            const std::string cur = ScraperDefaults::getDefaultSource();
            std::string value;
            if (cur.empty()) {
                value = i18n::tr("settings.scraper_default_auto_value", "自动") +
                        " · " + first_ready_name;
            } else {
                value = std::filesystem::path(cur).stem().string();
                for (const auto& p : scraper_plugins) {
                    if (p.path == cur) { value = p.name; break; }
                }
            }
            auto* row = new MediaCell(
                ui::Icon::Search, i18n::tr("settings.scraper_default", "默认刮削源"),
                i18n::tr("settings.scraper_default_desc_short", "文件夹未单独指定时使用"));
            row->setValue(value);
            row->setChevron(true);
            row->registerClickAction([this](brls::View*) {
                showDefaultScraperDialog();
                return true;
            });
            default_scraper_row_ = row;
            list->addView(row);
            brls::Logger::info("设置页：已就绪刮削源 {}", first_ready_name);
        }
        (void)any_needs_config;
        (void)first_ready_path;
    } else {
        // ── 关于与系统 ──
        addPanelHeader(i18n::tr("settings.cat_about", "关于"));
        list->addView(new SectionHeader(i18n::tr("settings.group_about", "关于与系统")));

        auto* about = new MediaCell(
            ui::Icon::Info, i18n::tr("settings.about_app", "关于 Yiuf Player"),
            i18n::tr("settings.about_desc", "点击查看版本信息与核心引擎详情"));
        about->setChevron(true);
        about->registerClickAction([this](brls::View*) {
            showAboutDialog();
            return true;
        });
        list->addView(about);

        auto* license_cell = new MediaCell(
            ui::Icon::Info, i18n::tr("settings.license", "开源许可证：GNU GPL v3.0"),
            i18n::tr("settings.license_desc", "自由开源软件，保障用户使用、修改与分发的全部权利"));
        license_cell->registerClickAction([](brls::View*) {
            brls::Application::notify("GPL-3.0 · LICENSE");
            return true;
        });
        list->addView(license_cell);

        auto* engines_cell = new MediaCell(
            ui::Icon::Play, i18n::tr("settings.engines", "解码核心与界面引擎"),
            i18n::tr("settings.engines_desc", "libmpv 硬件加速 + FFmpeg 全能编解码 + Borealis 原生手柄 UI"));
        engines_cell->registerClickAction([this](brls::View*) {
            showAboutDialog();
            return true;
        });
        list->addView(engines_cell);

        list->addView(new SectionHeader(i18n::tr("settings.system", "系统")));
        auto* exit_cell = new MediaCell(
            ui::Icon::Close, i18n::tr("settings.exit", "退出 Yiuf Player"),
            i18n::tr("settings.exit_desc", "保存所有状态并正常退出程序（手柄按 A 确认）"));
        exit_cell->registerClickAction([this](brls::View*) {
            showExitDialog();
            return true;
        });
        list->addView(exit_cell);
    }

    if (!tab_frame_ || tab_frame_->getActiveIndex() == 3) {
        std::vector<brls::View*> items;
        collectFocusables(settings_list_, items);
        if (restore_focus && !items.empty()) {
            if (prev_idx >= 0) {
                const int idx = std::min(prev_idx, static_cast<int>(items.size()) - 1);
                brls::Application::giveFocus(items[idx]);
            }
        }
    }
}

void FileBrowserActivity::renderSettingsContent() {
    if (settings_menu_slot_) settings_menu_ = *settings_menu_slot_;
    if (settings_slot_) settings_list_ = *settings_slot_;
    if (!settings_menu_ && !settings_list_) return;

    // 记下焦点：刷新（切语言/字号/主题）会重建两栏，必须把焦点接回原处。
    brls::View* prev = brls::Application::getCurrentFocus();
    int prev_menu_idx = -1;
    int prev_list_idx = -1;
    if (prev) {
        if (settings_menu_) {
            std::vector<brls::View*> old_menu;
            collectFocusables(settings_menu_, old_menu);
            for (size_t i = 0; i < old_menu.size(); ++i)
                if (old_menu[i] == prev) prev_menu_idx = static_cast<int>(i);
        }
        if (settings_list_) {
            std::vector<brls::View*> old_list;
            collectFocusables(settings_list_, old_list);
            for (size_t i = 0; i < old_list.size(); ++i)
                if (old_list[i] == prev) prev_list_idx = static_cast<int>(i);
        }
    }

    renderSettingsMenu();
    renderSettingsPanel(false);

    if (tab_frame_ && tab_frame_->getActiveIndex() != 3) return;

    if (prev_menu_idx >= 0 && settings_menu_) {
        std::vector<brls::View*> menu_items;
        collectFocusables(settings_menu_, menu_items);
        if (!menu_items.empty()) {
            const int idx = std::min(prev_menu_idx, static_cast<int>(menu_items.size()) - 1);
            brls::Application::giveFocus(menu_items[idx]);
        }
        return;
    }
    if (prev_list_idx >= 0 && settings_list_) {
        std::vector<brls::View*> list_items;
        collectFocusables(settings_list_, list_items);
        if (!list_items.empty()) {
            const int idx = std::min(prev_list_idx, static_cast<int>(list_items.size()) - 1);
            brls::Application::giveFocus(list_items[idx]);
        }
        return;
    }
    if (!prev || brls::Application::isViewDead(prev)) {
        // 初次进入：焦点落在左栏当前分类，方向键右键进入内容区。
        if (settings_menu_) {
            std::vector<brls::View*> menu_items;
            collectFocusables(settings_menu_, menu_items);
            if (!menu_items.empty()) {
                const int idx = std::min(settings_category_,
                                         static_cast<int>(menu_items.size()) - 1);
                brls::Application::giveFocus(menu_items[idx]);
            }
        }
    }
}

void FileBrowserActivity::showExitDialog() {
    auto* dialog = new brls::Dialog(i18n::tr("dialog.exit_confirm", "确定要退出 Yiuf Player 吗？"));
    dialog->addButton(i18n::tr("common.cancel", i18n::tr("common.cancel", "取消")), []() {});
    dialog->addButton(i18n::tr("common.exit", "退出"), []() {
        brls::Application::quit();
    });
    dialog->open();
}

void FileBrowserActivity::showAboutDialog() {
    brls::Box* box = new brls::Box();
    box->setAxis(brls::Axis::COLUMN);
    box->setWidth(680);
    box->setPaddingTop(16.0f);
    box->setPaddingBottom(16.0f);
    box->setPaddingLeft(24.0f);
    box->setPaddingRight(24.0f);

    auto* dialog = new brls::Dialog(box);

    auto* title_lbl = new brls::Label();
    title_lbl->setText(i18n::tr("about.title", "Yiuf Player"));
    title_lbl->setFontSize(ui::font::display());
    title_lbl->setTextColor(brls::Application::getTheme()["brls/sidebar/active_item"]);
    box->addView(title_lbl);

    auto* subtitle_lbl = new brls::Label();
    subtitle_lbl->setText(i18n::tr("about.subtitle", "专为大屏与掌机手柄打造的跨平台纯净影音中心"));
    subtitle_lbl->setFontSize(ui::font::detail());
    subtitle_lbl->setMarginTop(4.0f);
    subtitle_lbl->setTextColor(brls::Application::getTheme()["brls/header/subtitle"]);
    box->addView(subtitle_lbl);

    auto* sep1 = new brls::Rectangle();
    sep1->setHeight(1.0f);
    sep1->setMarginTop(12.0f);
    sep1->setMarginBottom(12.0f);
    sep1->setColor(brls::Application::getTheme()["brls/sidebar/separator"]);
    box->addView(sep1);

    auto add_item = [box](const std::string& label, const std::string& desc) {
        auto* item_box = new brls::Box(brls::Axis::COLUMN);
        item_box->setMarginBottom(10.0f);
        auto* l1 = new brls::Label();
        l1->setText(label);
        l1->setFontSize(ui::font::body());
        l1->setTextColor(brls::Application::getTheme()["brls/text"]);
        auto* l2 = new brls::Label();
        l2->setText(desc);
        l2->setFontSize(ui::font::caption());
        l2->setMarginTop(2.0f);
        l2->setTextColor(brls::Application::getTheme()["brls/header/subtitle"]);
        item_box->addView(l1);
        item_box->addView(l2);
        box->addView(item_box);
    };

    // **版本号来自构建系统，不写死。**
    //
    // 原来是字面量 `v1.0.0`，与 CMakeLists 的 `VERSION 1.0.0` 是两份
    // 互不相干的数据：升版本时改一处忘另一处，界面显示的就是过期版本 ——
    // 而版本信息是 Store 审核会核对的内容。现在由 CMake 注入。
#ifndef MUVIK_VERSION_STRING
#define MUVIK_VERSION_STRING "dev"
#endif
    add_item(i18n::tr("about.version_title", "版本信息"),
             std::string("v") + MUVIK_VERSION_STRING +
                 i18n::tr("about.version_suffix",
                          " (Release Build · C++17 · 60FPS Controller UI)"));
    add_item(i18n::tr("about.license_title", "开源协议"), i18n::tr("about.license_detail", "GNU General Public License v3.0 (GPL-3.0)"));
    add_item(i18n::tr("about.decoder_title", "解码核心"), i18n::tr("about.decoder_detail", "libmpv (硬件加速、ASS/SSA 特效字幕) + FFmpeg"));
    add_item(i18n::tr("about.ui_engine_title", "界面引擎"), i18n::tr("about.ui_engine_detail", "Borealis UI + Yoga Flexbox (原生手柄 60FPS 渲染)"));
    add_item(i18n::tr("about.handheld_title", "交互调优"), i18n::tr("about.handheld_detail", "大屏手柄原生支持、掌机与电视深度适配、视听双引擎独立驱动"));
    add_item(i18n::tr("about.plugin_ext_title", "扩展支持"), i18n::tr("about.plugin_ext_detail", "QuickJS 极轻量沙盒插件引擎，支持自建媒体源、网盘与刮削器"));
    add_item(i18n::tr("about.acknowledgments_title", "致谢与参考"), i18n::tr("about.acknowledgments_detail", "特别致谢 wiliwili、Kodi、mpv 等开源项目在手柄交互与音视频架构设计上的启发与贡献"));

    dialog->addButton(i18n::tr("common.close", "关闭"), []() {});
    dialog->open();
}

namespace {

struct SelectionOption {
    std::string id;
    std::string title;
    std::string subtitle;
    ui::Icon icon = ui::Icon::Sliders;
    bool is_selected = false;
    std::string badge;
};

void showSelectionDialog(
    const std::string& dialog_title,
    const std::vector<SelectionOption>& options,
    std::function<void(const std::string& id)> on_select
) {
    auto* container = new brls::Box();
    container->setAxis(brls::Axis::COLUMN);
    container->setWidth(600);

    auto* list = new brls::Box();
    list->setAxis(brls::Axis::COLUMN);
    list->setPaddingBottom(16.0f);

    list->addView(new SectionHeader(dialog_title));

    auto* scroller = new brls::ScrollingFrame();
    styleScrollingFrame(scroller);

    auto* dialog = new brls::Dialog(container);
    dialog->setCancelable(true);

    brls::View* focused_view = nullptr;

    for (const auto& opt : options) {
        auto* cell = new MediaCell(opt.icon, opt.title, opt.subtitle);
        cell->setHeight(64.0f);
        if (!opt.badge.empty()) {
            cell->setBadge(opt.badge);
        } else if (opt.is_selected) {
            cell->setBadge(i18n::tr("common.current", "当前"));
        }

        std::string opt_id = opt.id;
        cell->registerClickAction([dialog, on_select, opt_id](brls::View*) {
            if (on_select) on_select(opt_id);
            dialog->close();
            return true;
        });

        if (opt.is_selected && !focused_view) {
            focused_view = cell;
        }

        list->addView(cell);
    }

    scroller->setContentView(list);

    // 计算弹窗高度（自适应选项数量，避免空虚多余留白）
    const float content_h = std::min(440.0f, options.size() * 64.0f + 64.0f);
    scroller->setHeight(content_h);
    container->addView(scroller);

    // 底部添加单项返回按钮，按 B 键或点击均可正常退出
    dialog->addButton(i18n::tr("common.cancel", i18n::tr("common.cancel", "取消")), []() {});

    // 默认高亮选中当前正在生效的项目
    if (focused_view) {
        dialog->setLastFocusedView(focused_view);
    }

    dialog->open();
}

} // namespace

// 切换界面语言后的统一收尾。
//
// 对话框回调与 `MUVIK_SET_LANG` 测试钩子共用 —— 否则钩子测的与用户点的
// 又是两条路径（第 248 轮 `clearScanCache()` 的教训）。
void FileBrowserActivity::applyLanguageChange(const std::string& code) {
    i18n::setLanguage(code);
    if (tab_frame_) {
        tab_frame_->setTabLabel(0, i18n::tr("tabs.library", "媒体库"));
        tab_frame_->setTabLabel(1, i18n::tr("tabs.files", "文件"));
        tab_frame_->setTabLabel(2, i18n::tr("tabs.history", "历史"));
        tab_frame_->setTabLabel(3, i18n::tr("tabs.settings", "设置"));
        tab_frame_->selectTab(3);
    }
    // **顶栏的自绘标签也得一起换语言。**
    //
    // 实测缺陷（第 249 轮）：这里原来只更新 borealis 的 `tab_frame_`
    // 标签（侧栏），自绘的 `top_tab_bar_` 仍是旧语言的四个胶囊 ——
    // 切到英文后侧栏写「Library / Files」、顶部仍写「媒体库 / 文件」，
    // 同一屏两套语言。
    //
    // 顺带把 `active_tab_index_` 同步到 3：`selectTab(3)` 直接改
    // TabFrame，不经过 `selectTabForTest`，L1/R1 会从旧索引算起。
    if (top_tab_bar_) {
        top_tab_bar_->setTabs({
            {i18n::tr("tabs.library", "媒体库")},
            {i18n::tr("tabs.files", "文件")},
            {i18n::tr("tabs.history", "历史")},
            {i18n::tr("tabs.settings", "设置")},
        });
        top_tab_bar_->setActive(3);
    }
    active_tab_index_ = 3;
    refresh();

    // **底部 Hint 栏的动作提示也要换语言。**
    //
    // `registerAction(hintText, ...)` 把翻译结果在注册时就冻住了
    // （`frame_->registerAction(i18n::tr("nav.prev_tab"), BUTTON_LB, ...)`），
    // 切语言后不重算 —— 实测英文界面下底栏仍写「设置 / 上一页 / 下一页 /
    // 返回」。borealis 的 locale 也不支持运行时热切换
    //（platform.hpp：「locale is assumed to stay the same during the whole
    // time (no locale hot swap)」），所以只能就地更新动作提示并让
    // `Hints` 重建。
    //
    // 当前焦点控件（A 键）的提示由控件自己注册，`refresh()` 已重建
    // 内容视图；这里 fire 一次全局事件，让 `Hints::refillHints` 重新
    // 读取当前焦点的 actions。
    if (frame_) {
        frame_->updateActionHint(brls::ControllerButton::BUTTON_LB,
                                 i18n::tr("nav.prev_tab", "上一页"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_RB,
                                 i18n::tr("nav.next_tab", "下一页"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_START,
                                 i18n::tr("common.settings", "设置"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_B,
                                 i18n::tr("common.exit", "退出"));
    }
    brls::Application::getGlobalHintsUpdateEvent()->fire();

    brls::Application::notify(i18n::tr("dialog.language_changed", "已切换语言：") + code);
    brls::Logger::info("自检：切换界面语言为 {}（顶部标签栏已同步）", code);
}

void FileBrowserActivity::applyLanguageForPortal(const std::string& code) {
    i18n::setLanguage(code);
    if (tab_frame_) {
        tab_frame_->setTabLabel(0, i18n::tr("tabs.library", "媒体库"));
        tab_frame_->setTabLabel(1, i18n::tr("tabs.files", "文件"));
        tab_frame_->setTabLabel(2, i18n::tr("tabs.history", "历史"));
        tab_frame_->setTabLabel(3, i18n::tr("tabs.settings", "设置"));
    }
    if (top_tab_bar_) {
        top_tab_bar_->setTabs({
            {i18n::tr("tabs.library", "媒体库")},
            {i18n::tr("tabs.files", "文件")},
            {i18n::tr("tabs.history", "历史")},
            {i18n::tr("tabs.settings", "设置")},
        });
        top_tab_bar_->setActive(active_tab_index_);
    }
    refresh();
    if (frame_) {
        frame_->updateActionHint(brls::ControllerButton::BUTTON_LB,
                                 i18n::tr("nav.prev_tab", "上一页"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_RB,
                                 i18n::tr("nav.next_tab", "下一页"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_START,
                                 i18n::tr("common.settings", "设置"));
        frame_->updateActionHint(brls::ControllerButton::BUTTON_B,
                                 i18n::tr("common.exit", "退出"));
    }
    brls::Application::getGlobalHintsUpdateEvent()->fire();
    brls::Application::notify(i18n::tr("dialog.language_changed", "已切换语言：") + code);
    brls::Logger::info("WebPortal: 切换界面语言为 {}", code);
}

void FileBrowserActivity::showLanguageDialog([[maybe_unused]] MediaCell* lang_row) {
    std::string cur_lang = i18n::getLanguage();
    std::vector<SelectionOption> options;

    for (const auto& opt : i18n::getAvailableLanguages()) {
        SelectionOption item;
        item.id = opt.code;
        item.title = opt.name;
        item.subtitle = (opt.code == "zh-Hans" ? i18n::tr("set.lang_zh_full", "简体中文 (Simplified Chinese)") : "English (United States)");
        item.icon = ui::Icon::Subtitles;
        item.is_selected = (opt.code == cur_lang);
        options.push_back(item);
    }

    showSelectionDialog(
        i18n::tr("dialog.select_language", "选择界面语言"),
        options,
        [this](const std::string& code) { applyLanguageChange(code); }
    );
}

void FileBrowserActivity::showThemeDialog(MediaCell* theme_row) {
    ThemeItem cur = getCurrentTheme();
    auto themes = getAvailableThemes();

    std::vector<SelectionOption> options;
    for (const auto& t : themes) {
        SelectionOption opt;
        opt.id = t.id;
        opt.title = t.name;
        if (!t.author.empty() && !t.is_builtin) {
            opt.subtitle = i18n::tr("lib.author_prefix", "作者: ") + t.author;
        } else if (t.id == "dark") {
            opt.subtitle = i18n::tr("theme.dark_desc", "标准深灰蓝影音底色");
        } else if (t.id == "oled") {
            opt.subtitle = i18n::tr("theme.oled_desc", "纯黑像素级关屏省电背景");
        } else if (t.id == "light") {
            opt.subtitle = i18n::tr("theme.light_desc", "暖白纸感明亮主题");
        }
        opt.icon = ui::Icon::Info;
        if (t.is_workshop) opt.badge = i18n::tr("lib.tag_workshop", "[创意工坊]");
        else if (!t.is_builtin) opt.badge = i18n::tr("lib.tag_custom", "[自定义]");
        opt.is_selected = (t.id == cur.id);
        options.push_back(opt);
    }

    showSelectionDialog(
        i18n::tr("dialog.select_theme", "选择主题风格"),
        options,
        [this, theme_row, themes](const std::string& tid) {
            applyThemeById(tid);
            std::string tname = tid;
            for (const auto& t : themes) {
                if (t.id == tid) { tname = t.name; break; }
            }
            if (theme_row) {
                theme_row->setValue(tname);
            }
            refresh();
            brls::Application::notify(i18n::tr("settings.theme_changed", "已切换为：") + tname);
        }
    );
}

void FileBrowserActivity::showFpsLimitDialog(MediaCell* fps_row) {
    const int cur_fps = DisplayMode::getTargetFps();
    const std::vector<std::pair<int, std::string>> presets = {
        {0, i18n::tr("fps.auto", "自动（跟随屏幕 / 垂直同步）")},
        {30, i18n::tr("fps.30", "30 FPS（极致省电）")},
        {40, i18n::tr("fps.40", "40 FPS（掌机平衡）")},
        {48, i18n::tr("fps.48", "48 FPS（24fps 影视匹配）")},
        {60, i18n::tr("fps.60", "60 FPS（标准 LCD）")},
        {90, i18n::tr("fps.90", "90 FPS（Steam Deck OLED）")},
        {120, i18n::tr("fps.120", "120 FPS（外接高刷）")},
        {144, i18n::tr("fps.144", "144 FPS（电竞高刷）")},
    };

    std::vector<SelectionOption> options;
    for (const auto& [fps, desc] : presets) {
        SelectionOption opt;
        opt.id = std::to_string(fps);
        opt.title = (fps == 0 ? i18n::tr("set.vsync_auto", "自动 (VSync)") : std::to_string(fps) + " FPS");
        opt.subtitle = desc;
        opt.icon = ui::Icon::Sliders;
        opt.is_selected = (fps == cur_fps);
        options.push_back(opt);
    }

    showSelectionDialog(
        i18n::tr("settings.fps_limit", "帧率上限"),
        options,
        [fps_row](const std::string& id) {
            int fps = std::stoi(id);
            DisplayMode::setTargetFps(fps, true);
            std::string label = (fps <= 0)
                ? i18n::tr("settings.fps_auto", "自动（跟随屏幕）")
                : std::to_string(fps) + " FPS";
            if (fps_row) {
                fps_row->setValue(label);
            }
            brls::Application::notify(i18n::tr("settings.fps_limit", "帧率上限") + "：" + label);
        }
    );
}

void FileBrowserActivity::showKeymapDialog(MediaCell* keymap_row) {
    const KeymapStyle cur_style = Keymap::getStyle();
    const std::vector<std::pair<KeymapStyle, std::string>> styles = {
        {KeymapStyle::Auto, i18n::tr("keymap.auto", "自动识别（跟随手柄）")},
        {KeymapStyle::Xbox, i18n::tr("keymap.xbox", "Xbox / Steam Deck（A/B/X/Y）")},
        {KeymapStyle::PlayStation, i18n::tr("keymap.ps", "PlayStation（×/○/□/△）")},
        {KeymapStyle::Switch, i18n::tr("keymap.switch", "Nintendo Switch（Switch 风格）")},
    };

    std::vector<SelectionOption> options;
    for (const auto& [s, desc] : styles) {
        SelectionOption opt;
        opt.id = std::to_string(static_cast<int>(s));
        opt.title = Keymap::styleToString(s);
        opt.subtitle = desc;
        opt.icon = ui::Icon::Sliders;
        opt.is_selected = (s == cur_style);
        options.push_back(opt);
    }

    showSelectionDialog(
        i18n::tr("dialog.select_keymap", "选择手柄按键提示风格"),
        options,
        [keymap_row](const std::string& id) {
            KeymapStyle s = static_cast<KeymapStyle>(std::stoi(id));
            Keymap::setStyle(s);
            Keymap::reloadKeymapFont();
            if (keymap_row) {
                keymap_row->setValue(Keymap::styleToString(s));
            }
            brls::Application::notify(Keymap::styleToShortString(s));
        }
    );
}

void FileBrowserActivity::showAddNetworkSourceDialog() {
    std::vector<SelectionOption> presets = {
        {"alist", i18n::tr("net.preset_alist", "AList 聚合网盘"), i18n::tr("net.preset_alist_url", "http://192.168.1.xxx:5244/dav (聚合挂载 115/夸克/本地存储)"), ui::Icon::Drive, false, i18n::tr("common.recommended", "推荐")},
        {"synology", i18n::tr("net.preset_synology", "群晖 Synology WebDAV"), i18n::tr("net.preset_synology_url", "http://192.168.1.xxx:5005 (DSM WebDAV Server 套件)"), ui::Icon::Drive, false, ""},
        {"qnap", i18n::tr("net.preset_qnap", "威联通 QNAP WebDAV"), i18n::tr("net.preset_qnap_url", "http://192.168.1.xxx:5000/WebDAV (QTS WebDAV 共享)"), ui::Icon::Drive, false, ""},
        {"custom", i18n::tr("net.preset_custom", "自定义 WebDAV 服务器"), i18n::tr("net.preset_custom_desc", "输入任意标准的 HTTP / HTTPS WebDAV 地址"), ui::Icon::Sliders, false, ""}
    };

    showSelectionDialog(
        i18n::tr("net.choose_preset", "选择网络存储类型 / 预设"),
        presets,
        [this](const std::string& preset_id) {
            auto source = std::make_shared<NetworkSource>();
            auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            source->id = "net_" + std::to_string(now_ms);
            source->type = NetworkSourceType::WebDAV;

            if (preset_id == "alist") {
                source->name = i18n::tr("net.preset_alist", "AList 聚合网盘");
                source->url = "http://192.168.1.100:5244/dav";
            } else if (preset_id == "synology") {
                source->name = i18n::tr("net.name_synology", "群晖 NAS");
                source->url = "http://192.168.1.100:5005";
            } else if (preset_id == "qnap") {
                source->name = i18n::tr("net.name_qnap", "威联通 NAS");
                source->url = "http://192.168.1.100:5000/WebDAV";
            } else {
                source->name = i18n::tr("net.name_custom", "我的 WebDAV");
                source->url = "http://192.168.1.100:8080";
            }

            auto* box = new brls::Box();
            box->setAxis(brls::Axis::COLUMN);
            box->setWidth(640);
            box->setPaddingTop(16.0f);
            box->setPaddingBottom(16.0f);
            box->setPaddingLeft(24.0f);
            box->setPaddingRight(24.0f);

            box->addView(new SectionHeader(i18n::tr("net.config_prefix", "配置网络存储 (") + source->name + ")"));

            auto* name_row = new MediaCell(ui::Icon::Sliders, i18n::tr("net.display_name", "显示名称"), source->name);
            name_row->setChevron(true);
            name_row->registerClickAction([source, name_row](brls::View*) {
                muvik::view::openForText([source, name_row](std::string text) {
                    if (!text.empty()) {
                        source->name = text;
                        name_row->setSubtitle(text);
                    }
                }, i18n::tr("net.enter_display_name", "请输入网络存储显示名称"), i18n::tr("net.display_name_hint", "例如：客厅 NAS / 追番网盘"), 64, source->name);
                return true;
            });
            box->addView(name_row);

            auto* url_row = new MediaCell(ui::Icon::Sliders,
                i18n::tr("net.server_url", "服务器地址 (URL)"),
                redactUrlCredentials(source->url));
            url_row->setChevron(true);
            url_row->registerClickAction([source, url_row](brls::View*) {
                muvik::view::openForText([source, url_row](std::string text) {
                    if (!text.empty()) {
                        source->url = text;
                        url_row->setSubtitle(redactUrlCredentials(source->url));
                    }
                }, i18n::tr("net.enter_full_url", "请输入 WebDAV 完整地址"), i18n::tr("net.url_hint", "支持 http:// 或 https://，含端口与路径"), 256, source->url, muvik::view::InputKind::Url);
                return true;
            });
            box->addView(url_row);

            auto* user_row = new MediaCell(ui::Icon::Sliders, i18n::tr("net.account_optional", "账号 (可留空)"), source->username.empty() ? i18n::tr("common.not_filled", "(未填写)") : source->username);
            user_row->setChevron(true);
            user_row->registerClickAction([source, user_row](brls::View*) {
                muvik::view::openForText([source, user_row](std::string text) {
                    source->username = text;
                    user_row->setSubtitle(text.empty() ? i18n::tr("common.not_filled", "(未填写)") : text);
                }, i18n::tr("net.enter_username", "请输入用户名"), i18n::tr("net.no_auth_hint", "若无需账号认证可留空"), 64, source->username);
                return true;
            });
            box->addView(user_row);

            auto* pass_row = new MediaCell(ui::Icon::Lock, i18n::tr("net.password_optional", "密码 (可留空)"), source->password.empty() ? i18n::tr("common.not_filled", "(未填写)") : "••••••••");
            pass_row->setChevron(true);
            pass_row->registerClickAction([source, pass_row](brls::View*) {
                muvik::view::openForText([source, pass_row](std::string text) {
                    source->password = text;
                    pass_row->setSubtitle(text.empty() ? i18n::tr("common.not_filled", "(未填写)") : "••••••••");
                }, i18n::tr("net.enter_password", "请输入密码"), i18n::tr("net.no_password_hint", "若无需密码可留空"), 64, source->password);
                return true;
            });
            box->addView(pass_row);

            // 「允许自签名证书」——**默认关闭**。
            //
            // WebDAV 请求带 Basic Auth 凭据，跳过 TLS 校验等于把账号密码
            // 交给任何中间人。第 196 轮发现原实现无条件关了校验。
            // 家用 NAS 常自签证书，所以留这个显式出口。
            auto* tls_row = new MediaCell(ui::Icon::Lock,
                i18n::tr("net.allow_self_signed", "允许自签名证书"),
                i18n::tr("net.allow_self_signed_hint",
                         "仅当你的 NAS 使用自签名 HTTPS 证书时勾选（会跳过证书校验）"));
            tls_row->setCheckState(0);
            tls_row->registerClickAction([source, tls_row](brls::View*) {
                source->insecure_tls = !source->insecure_tls;
                tls_row->setCheckState(source->insecure_tls ? 1 : 0);
                return true;
            });
            box->addView(tls_row);

            auto* dialog = new brls::Dialog(box);
            dialog->setCancelable(true);

            dialog->addButton(i18n::tr("common.cancel", "取消"), []() {});
            dialog->addButton(i18n::tr("net.test_and_save", "测试并保存"), [this, source, dialog]() {
                brls::Application::notify(i18n::tr("net.testing", "正在测试连接…"));
                const CancellationToken cancel_net = tasks_.token();
                std::thread([this, source, dialog, cancel_net]() {
                    if (cancel_net.cancelled()) return;
                    std::string err;
                    bool ok = WebDAVClient::testConnection(*source, err);
                    if (cancel_net.cancelled()) return;
                    brls::sync([this, source, dialog, cancel_net, ok, err]() {
                        if (cancel_net.cancelled()) return;
                        if (ok) {
                            NetworkSourceStore::getInstance().addSource(*source);
                            brls::Application::notify(i18n::tr("net.added", "网络存储添加成功：") + source->name);
                            dialog->close();
                            refresh();
                        } else {
                            // 证书校验失败时补一句指引 —— 否则用户只看到
                            // 一串 curl 错误码，不知道有「允许自签名」这个开关。
                            std::string tls_hint;
                            const bool looks_tls =
                                err.find("SSL") != std::string::npos ||
                                err.find("certificate") != std::string::npos ||
                                err.find("CERT") != std::string::npos;
                            if (looks_tls && !source->insecure_tls) {
                                tls_hint = "\n\n" + i18n::tr(
                                    "net.tls_verify_failed_hint",
                                    "提示：若服务器使用自签名证书，可在本对话框勾选「允许自签名证书」后重试。");
                            }
                            auto* err_dlg = new brls::Dialog(i18n::tr("net.test_failed", "连接测试失败\n\n") + err + tls_hint + i18n::tr("net.save_anyway_q", "\n\n是否仍然强制保存？"));
                            err_dlg->addButton(i18n::tr("common.cancel", "取消"), []() {});
                            err_dlg->addButton(i18n::tr("net.save_anyway", "仍然保存"), [this, source, dialog]() {
                                NetworkSourceStore::getInstance().addSource(*source);
                                brls::Application::notify(i18n::tr("net.saved", "已保存网络存储：") + source->name);
                                dialog->close();
                                refresh();
                            });
                            err_dlg->open();
                        }
                    });
                }).detach();
            });

            dialog->open();
        }
    );
}

void FileBrowserActivity::showDeleteNetworkSourceDialog(const NetworkSource& source) {
    auto* dlg = new brls::Dialog(i18n::tr("net.manage_title", "网络存储操作\n\n名称：") + source.name + i18n::tr("net.address_prefix", "\n地址：") + redactUrlCredentials(source.url));
    dlg->addButton(i18n::tr("common.cancel", "取消"), []() {});
    dlg->addButton(i18n::tr("net.remove", "删除该源"), [this, source]() {
        NetworkSourceStore::getInstance().removeSource(source.id);
        brls::Application::notify(i18n::tr("net.removed", "已移除网络存储：") + source.name);
        refresh();
    });
    dlg->open();
}

void FileBrowserActivity::promptAddFolder() {
    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    auto picker = FilePickerActivity::folders([this, alive](const std::string& path) {
        if (!alive->load()) return;
        auto& lib = MediaLibrary::getInstance();
        if (lib.hasFolder(path)) {
            brls::Application::notify(i18n::tr("library.folder_exists", "该文件夹已在媒体库中"));
            return;
        }
        if (lib.addFolder(path)) {
            lib.save();
            brls::Application::notify(i18n::tr("library.folder_added_scanning", "已添加，正在扫描…"));
            startLibraryScan();
            brls::sync([this, alive]() {
                if (!alive->load()) return;
                refresh();
            });
        } else {
            brls::Application::notify(i18n::tr("library.folder_add_failed", "添加失败：路径不可用或已存在"));
        }
    });
    brls::Application::pushActivity(picker);
}

void FileBrowserActivity::clearScanCache() {
    MediaLibrary::getInstance().clearCache();
    brls::Application::notify(i18n::tr("settings.cache_cleared", "已清空扫描缓存，下次扫描将重新读取"));
    brls::Logger::info("自检：清空扫描缓存完成");
}

void FileBrowserActivity::startLibraryScan() {
    auto& lib = MediaLibrary::getInstance();
    if (lib.isScanning()) {
        brls::Application::notify(i18n::tr("library.scan_running", "扫描已在进行中"));
        return;
    }

    // 后台线程持有活标志，避免活动销毁后回调访问悬垂 this。
    // 取消令牌让扫描在页面销毁时**真的停下来**（每层目录检查一次），
    // 而不是把整个大目录扫完再丢弃结果。
    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    const CancellationToken cancel = tasks_.token();

    scan_cancel_requested_.store(false);
    if (scan_banner_) scan_banner_->start();

    std::thread([this, alive, cancel]() {
        try {
            if (cancel.cancelled()) return;
            auto last_ui = std::chrono::steady_clock::now() - std::chrono::milliseconds(500);
            MediaLibrary::getInstance().rebuild(
                [this, alive, cancel, &last_ui](int done, int total, const std::string& cur) {
                    if (!alive->load() || cancel.cancelled() || scan_cancel_requested_.load()) {
                        // 取消：通知 MediaLibrary 停止遍历
                        MediaLibrary::getInstance().requestCancel();
                        return;
                    }
                    brls::Logger::info("扫描中 {}/{}: {}", done, total, cur);
                    // 进度最多每 200ms 投递一次 UI 更新，避免大量目录把主线程淹没。
                    const auto now = std::chrono::steady_clock::now();
                    if (now - last_ui < std::chrono::milliseconds(200)) return;
                    last_ui = now;
                    brls::sync([this, alive, cancel, done, total, cur]() {
                        if (cancel.cancelled() || !alive->load()) return;
                        if (scan_banner_) scan_banner_->update(done, total, cur);
                    });
                });
            if (cancel.cancelled()) {
                // 页面已销毁：不要再排队回调，也不要把部分结果当成完成
                return;
            }
            const bool was_cancelled = scan_cancel_requested_.load();
            brls::sync([this, alive, cancel, was_cancelled]() {
                // 必须最先检查：活动销毁后 this 已悬垂，任何成员访问都是未定义行为
                if (cancel.cancelled() || !alive->load()) return;
                if (scan_banner_) scan_banner_->finish();
                if (!was_cancelled)
                    brls::Application::notify(i18n::tr("library.scan_complete", "媒体库扫描完成"));
                refresh();
            });
        } catch (const std::exception& e) {
            brls::Logger::error("startLibraryScan thread error: {}", e.what());
        } catch (...) {
            brls::Logger::error("startLibraryScan thread unknown error");
        }
    }).detach();
}

void FileBrowserActivity::showFolderScraperDialog(const std::string& path) {
    // 找到当前绑定，用于标出「当前选中」
    std::string current_raw;
    for (const auto& f : MediaLibrary::getInstance().getFolders()) {
        if (f.path == path) { current_raw = f.scraper_binding_raw; break; }
    }
    const auto cur = decodeBinding(current_raw);

    std::vector<SelectionOption> opts;

    SelectionOption inherit;
    inherit.id = "__inherit__";
    inherit.title = i18n::tr("scraper.inherit", "跟随默认");
    inherit.subtitle = i18n::tr("scraper.inherit_desc", "使用设置页里的默认刮削源");
    inherit.icon = ui::Icon::Sliders;
    inherit.is_selected = (cur.mode == ScraperBinding::Mode::Inherit);
    opts.push_back(std::move(inherit));

    SelectionOption off;
    off.id = "__off__";
    off.title = i18n::tr("scraper.off", "关闭刮削");
    off.subtitle = i18n::tr("scraper.off_desc", "适合游戏录屏、素材等不需要资料片的目录");
    off.icon = ui::Icon::Close;
    off.is_selected = (cur.mode == ScraperBinding::Mode::Off);
    opts.push_back(std::move(off));

    // 列出所有已装的刮削器
    for (const auto& p : PluginManager::getInstance().getScraperPluginPaths()) {
        SelectionOption o;
        o.id = "src:" + p;
        // 用路径最后一段做显示名（插件 id 通常是文件名）
        o.title = std::filesystem::path(p).stem().string();
        o.subtitle = p;
        o.icon = ui::Icon::Plugin;
        o.is_selected = (cur.mode == ScraperBinding::Mode::UseSource && cur.source_id == p);
        opts.push_back(std::move(o));
    }

    // 可观测：目录刮削设置里有多少选项（跟随默认 / 关闭 / 各插件）。
    // 没有插件时是 2 项；装了带 scraper 能力的插件后应多出插件行。
    brls::Logger::info("自检：目录刮削设置选项数={}（bind={}）",
                       opts.size(), current_raw);
    showSelectionDialog(
        i18n::tr("scraper.folder_title", "该目录的刮削源"),
        opts,
        [path](const std::string& choice) {
            ScraperBinding b;
            if (choice == "__inherit__") {
                b.mode = ScraperBinding::Mode::Inherit;
            } else if (choice == "__off__") {
                b.mode = ScraperBinding::Mode::Off;
            } else if (choice.rfind("src:", 0) == 0) {
                b.mode = ScraperBinding::Mode::UseSource;
                b.source_id = choice.substr(4);
            }
            const std::string raw = encodeBinding(b);
            if (MediaLibrary::getInstance().setFolderScraperBinding(path, raw)) {
                MediaLibrary::getInstance().save();
                brls::Application::notify(i18n::tr("scraper.folder_saved", "该目录的刮削设置已保存"));
            }
            return;
        });
}

void FileBrowserActivity::showFolderOptions(const std::string& path, const std::string& name) {
    brls::Dialog* dialog = new brls::Dialog(i18n::tr("library.folder_options_title", "媒体文件夹：") + name + "\n" + path);
    dialog->addButton(i18n::tr("common.cancel", i18n::tr("common.cancel", "取消")), []() {});
    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    dialog->addButton(i18n::tr("library.scraper_setting", "刮削设置"), [this, path]() {
        showFolderScraperDialog(path);
    });
    dialog->addButton(i18n::tr("library.remove_folder", "移除该文件夹"), [this, alive, path]() {
        if (MediaLibrary::getInstance().removeFolder(path)) {
            MediaLibrary::getInstance().save();
            brls::Application::notify(i18n::tr("library.folder_removed", "已移除该文件夹"));
            if (alive->load()) {
                std::string prefix = path;
                if (!prefix.empty() && prefix.back() != '/') prefix += '/';
                if (open_folder_ == path || open_folder_.rfind(prefix, 0) == 0) {
                    open_folder_.clear();
                }
                this->refresh();
            }
        }
    });
    dialog->open();
}


brls::View* FileBrowserActivity::createRecentView() {
    auto* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setMarginRight(CONTENT_SAFE_MARGIN - 18.0f);
    scroller->setMarginLeft(CONTENT_SAFE_MARGIN);
    styleScrollingFrame(scroller, true);

    recent_slot_ = DynamicBox::makeSlot();
    recent_list_ = new DynamicBox(recent_slot_);
    *recent_slot_ = recent_list_;
    recent_list_->setAxis(brls::Axis::COLUMN);
    recent_list_->setPaddingRight(18.0f);
    recent_list_->setPaddingBottom(80.0f);

    renderRecentContent();

    scroller->setContentView(recent_list_);
    return scroller;
}

void FileBrowserActivity::renderRecentContent() {
    if (recent_slot_) recent_list_ = *recent_slot_;
    if (!recent_list_) return;
    recent_list_->clearViews();

    recent_list_->addView(new SectionHeader(i18n::tr("history.title", "历史")));

    auto recents = PlaybackHistory::getInstance().getRecentList(30);
    if (recents.empty()) {
        auto* empty = new EmptyState(
            ui::Icon::Clock, i18n::tr("history.empty_title", "暂无播放记录"),
            i18n::tr("history.empty_desc", "播放过的视频和音频会显示在这里"));
        empty->setAction(i18n::tr("history.go_library", "浏览媒体库"),
                         [this]() { selectTabForTest(0); }, ui::Icon::Video);
        recent_list_->addView(empty);
        return;
    }

    struct HistEntry {
        HistoryRecord rec;
        MediaItem item;
        std::string base_title;
        std::string subtitle;
        std::string title;
    };
    std::vector<HistEntry> entries;
    entries.reserve(recents.size());
    std::vector<std::string> thumb_paths_to_request;
    for (const auto& rec : recents) {
        fs::path p(rec.path);
        MediaItem item;
        item.path = rec.path;
        item.name = p.filename().string();
        std::string ext = p.extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        item.extension = ext;
        if (MediaScanner::isSupportedAudioFormat(ext)) {
            item.type = MediaType::Audio;
        } else {
            item.type = MediaType::Video;
        }
        std::string title = item.prettyDisplayTitle();
        std::string subtitle = p.parent_path().filename().string();
        if (auto meta = MetadataStore::getInstance().get(item.path); meta && !meta->is_empty()) {
            if (!meta->title.empty()) title = meta->title;
            if (!meta->release_date.empty()) {
                subtitle = meta->release_date.substr(0, 4) +
                           (subtitle.empty() ? "" : " · " + subtitle);
            }
        }
        entries.push_back({rec, item, title, subtitle, title});
    }

    // 同名条目（同一部剧的多集）追加可区分后缀，避免历史页两条完全同名。
    std::unordered_map<std::string, int> hist_title_counts;
    for (const auto& e : entries) ++hist_title_counts[normTitleKey(e.base_title)];
    for (auto& e : entries) {
        // 历史页：能识别集号的条目总是带上「· 第 N 集」，副标题保留系列目录名。
        const int ep_num = MediaNameParser::episodeNumber(e.item.name);
        if (ep_num > 0) {
            const std::string suffix = i18n::tr("series.ep_prefix", "第 ") +
                                       std::to_string(ep_num) +
                                       i18n::tr("series.total_suffix", " 集");
            e.title = e.base_title + " · " + suffix;
        } else if (hist_title_counts[normTitleKey(e.base_title)] > 1) {
            const std::string suffix = duplicateSuffixForItem(e.item, e.base_title);
            if (!suffix.empty()) e.title = e.base_title + " · " + suffix;
        }
        // 副标题与主标题相同时改显示分辨率 / 文件大小等有效信息；
        // 没有有效信息则收起副标题（MediaCell 会把主标题垂直居中）。
        if (normTitleKey(e.subtitle) == normTitleKey(e.title)) {
            std::string info;
            auto add = [&info](const std::string& p) {
                if (p.empty()) return;
                if (!info.empty()) info += " · ";
                info += p;
            };
            if (!e.item.is_audio()) {
                const VideoProbe probe = probeVideo(e.item.path);
                add(probe.resolutionLabel());
            }
            std::error_code ec;
            const auto size = fs::file_size(e.item.path, ec);
            if (!ec && size > 0) add(MediaScanner::formatFileSize(static_cast<int64_t>(size)));
            e.subtitle = info;
        }
    }

    for (const auto& e : entries) {
        const auto& rec = e.rec;
        const auto& item = e.item;
        auto* cell = new MediaCell(
            item.is_audio() ? ui::Icon::Music : ui::Icon::Video,
            e.title,
            e.subtitle);
        cell->setIdentity(item.path);
        cell->setHorizontalInset(0.0f);   // 与首页/文件统一 48dp 外缘
        cell->setHeight(84.0f);           // 历史独立行高：卡片 72dp、行距 12dp
        cell->setFontSizes(16.0f, 13.0f);
        cell->setProgressBottomInset(8.0f);
        if (item.is_video() || item.is_audio()) {
            cell->setThumbnail(sceneSpecFor(item), 96.0f, 54.0f);
            if (!ThumbnailCache::getInstance().has(item.path)) {
                thumb_paths_to_request.push_back(item.path);
            }
        }

        std::string badge;
        if (rec.completed) {
            badge = i18n::tr("common.played", i18n::tr("lib.watched", "已看完"));
            cell->setProgress(1.0f);
        } else if (rec.duration > 0) {
            const float ratio = (float)((double)rec.position / rec.duration);
            cell->setProgress(ratio);
            badge = MediaScanner::formatDuration(rec.position) + " / " +
                    MediaScanner::formatDuration(rec.duration);
        }
        if (!badge.empty()) cell->setBadge(badge);

        cell->registerClickAction([item](brls::View*) {
            if (item.is_audio()) {
                AudioPlayer::getInstance().playFile(item.path, item.name);
                brls::Application::pushActivity(new NowPlayingActivity());
            } else {
                std::vector<MediaItem> playlist = { item };
                brls::Application::pushActivity(new PlayerActivity(playlist, 0));
            }
            return true;
        });

        recent_list_->addView(cell);
    }

    // P2-3：返回历史页时恢复上一次选中的行。
    if (!recent_focus_identity_.empty()) {
        for (auto* child : recent_list_->getChildren()) {
            auto* cell = dynamic_cast<MediaCell*>(child);
            if (cell && cell->identity() == recent_focus_identity_) {
                brls::sync([cell]() {
                    if (cell && !brls::Application::isViewDead(cell))
                        brls::Application::giveFocus(cell);
                });
                break;
            }
        }
    }

    if (!thumb_paths_to_request.empty() && ThumbnailCache::getInstance().enabled()) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        ThumbnailCache::getInstance().requestBatch(thumb_paths_to_request, [this, alive, cancel]() {
            if (cancel.cancelled() || !alive->load()) return;
            renderRecentContent();
        }, cancel);
    }
}

void FileBrowserActivity::resetFocusForTest() {
    // 必须问 LibraryRootBox（它才是内容区的根，getDefaultFocus 里
    // 有「跳过工具按钮、优先给内容卡」的规则）。
    // 问 library_list_（DynamicBox 包装）拿到的不是同一套规则 ——
    // 实测那样改完冒烟仍然失败。
    if (!library_root_for_test_) return;
    if (auto* v = library_root_for_test_->getDefaultFocus()) {
        brls::Application::giveFocus(v);
    }
}

int FileBrowserActivity::tabBarActiveForTest() const {
    return top_tab_bar_ ? top_tab_bar_->getActive() : -1;
}

void FileBrowserActivity::selectTabForTest(int index) {
    if (!tab_frame_) return;
    // TabFrame::selectTab 内部走 Sidebar::getItem(position)，
    // 那里对 contentBox->getChildren()[position] 不做边界检查，
    // 越界会拿到野指针并在 dynamic_cast 里 SEGV（实测 START_TAB=1000 必崩）。
    // 本界面固定 4 个 Tab，越界一律忽略。
    if (index < 0 || index >= 4) {
        brls::Logger::warning("selectTabForTest: 索引 {} 越界（0..3）", index);
        return;
    }
    // 同步 L1/R1 用的索引，否则测试切页后按 R1 会跳回旧位置
    active_tab_index_ = index;
    tab_frame_->selectTab(index);
    if (top_tab_bar_) top_tab_bar_->setActive(index);
}

void FileBrowserActivity::navigateTo(const std::string& path, const std::string& title) {
    if (!current_path_.empty()) {
        path_history_.push_back(current_path_);
    }
    current_path_ = path;
    if (!title.empty()) {
        frame_->setTitle(title);
    } else {
        frame_->setTitle(fs::path(path).filename().string());
    }
    renderSourcesContent();
}

void FileBrowserActivity::navigateUp() {
    if (path_history_.empty()) {
        current_path_ = "";
        frame_->setTitle("Yiuf Player");
        renderSourcesContent();
        return;
    }

    std::string prev_path = path_history_.back();
    path_history_.pop_back();
    current_path_ = prev_path;
    frame_->setTitle(fs::path(prev_path).filename().string());
    renderSourcesContent();
}

// ---------------------------------------------------------------------------
// 刮削
// ---------------------------------------------------------------------------

// 尝试用本地文件（NFO + 同目录海报）填充元数据。
//
// 返回 true 表示**已经处理完毕**（成功写入或用户取消），调用方不应再走在线流程。
// 返回 false 表示本地什么都没有，交给在线刮削。
//
// 为什么本地优先：
//   · 零网络、零第三方 API 约束
//   · 片源通常自带 NFO（PT / 资源站下载的多数带）
//   · 中文环境下 NFO 里的中文片名比 TMDB 搜索更准
bool FileBrowserActivity::tryScrapeFromLocal(const std::string& path,
                                             const std::string& filename) {
    const std::string nfo_path = findNfoFor(path);
    const std::string poster = findLocalPoster(path);
    const std::string fanart = findLocalFanart(path);

    // 三样都没有 → 交给在线
    if (nfo_path.empty() && poster.empty() && fanart.empty()) return false;

    MediaMetadata meta;
    meta.path = path;
    meta.updated_at = static_cast<int64_t>(std::time(nullptr));

    bool from_nfo = false;
    if (!nfo_path.empty()) {
        std::ifstream in(nfo_path, std::ios::binary);
        if (in.is_open()) {
            std::stringstream ss;
            ss << in.rdbuf();
            NfoMetadata nfo;
            std::string err;
            if (parseNfo(ss.str(), nfo, &err)) {
                from_nfo = true;
                meta.title = nfo.title;
                meta.overview = nfo.plot;
                meta.release_date = nfo.release_date;
                meta.genres = nfo.genreString();
                meta.rating = nfo.rating;
                meta.runtime_minutes = nfo.runtime_minutes;
                // NFO 里可能给的是绝对路径或远程 URL；本地文件优先用同目录图片
                if (!nfo.poster.empty()) meta.poster_url = nfo.poster;
                if (!nfo.fanart.empty()) meta.backdrop_url = nfo.fanart;
            }
        }
    }

    // 同目录图片覆盖 NFO 里的引用 —— 本地文件更可靠，
    // 而且 NFO 里写的常常是远程 URL（离线时就失效了）。
    if (!poster.empty()) meta.poster_url = poster;
    if (!fanart.empty()) meta.backdrop_url = fanart;

    // 片名兜底：NFO 没写 title 时用文件名（与列表展示保持一致）
    if (meta.title.empty()) {
        std::string q;
        int64_t y = 0;
        MediaNameParser::parse(filename, q, y);
        meta.title = q.empty() ? filename : q;
    }

    meta.scraper_id = "local-nfo";

    const std::string source = from_nfo ? nfo_path : poster;

    brls::Dialog* d = new brls::Dialog(
        i18n::tr("scraper.local_found", "发现本地元数据：\n\n") + source +
        i18n::tr("scraper.local_confirm", "\n\n将从该文件读取片名、简介与海报。"));
    d->addButton(i18n::tr("common.cancel", i18n::tr("common.cancel", "取消")), []() {});
    d->addButton(i18n::tr("common.confirm", "使用本地元数据"),
                 [this, meta]() {
                     MetadataStore::getInstance().put(meta);
                     MetadataStore::getInstance().save();
                     brls::Application::notify(
                         i18n::tr("scraper.saved", "已保存影片信息"));
                     this->refresh();
                 });
    d->open();
    return true;
}

void FileBrowserActivity::scrapeItem(const std::string& path, const std::string& filename) {
    // ── 第一步：本地元数据优先 ──
    //
    // 这是 Kodi / Jellyfin 的通行做法，也是本项目此前完全缺失的一块：
    // 片源旁边通常已经躺着 .nfo 和 poster.jpg，直接读就不用联网，
    // 也不受第三方 API（TMDB 需 Key、大陆不可达）的任何约束。
    //
    // 只有本地找不到时才走下面的在线插件流程。
    if (tryScrapeFromLocal(path, filename)) return;

    // **目录级「关闭刮削」必须先于「没装插件」判断。**
    //
    // 实测缺陷（第 240 轮）：`scraper_paths.empty()` 的检查排在这里前面，
    // 于是「关闭刮削」的目录按 X 仍弹「尚未安装刮削器插件」——
    // 用户照提示装了插件，回来再按 X 才看到「该目录已关闭刮削」。
    // 这条路径从没被自动检查覆盖过（`scraper_binding` 第 5 列在
    // `verify_ui.py` 里只出现在注釋里）。
    const std::string folder = std::filesystem::path(path).parent_path().string();
    std::string binding_raw;
    for (const auto& f : MediaLibrary::getInstance().getFolders()) {
        if (f.path == folder) { binding_raw = f.scraper_binding_raw; break; }
    }
    const auto binding = decodeBinding(binding_raw);

    if (!shouldScrape(binding, true)) {
        brls::Logger::info("刮削: 目录已关闭刮削（binding={}），跳过在线流程", binding_raw);
        brls::Dialog* d = new brls::Dialog(
            i18n::tr("scraper.folder_disabled",
                i18n::tr("scraper.folder_off", "该目录已关闭刮削。\n\n可在「文件夹选项 → 刮削设置」里重新开启。")));
        d->addButton(i18n::tr("common.understood", "知道了"), []() {});
        d->open();
        return;
    }

    auto scraper_paths = PluginManager::getInstance().getScraperPluginPaths();
    if (scraper_paths.empty()) {
        brls::Logger::info("刮削: 尚未安装刮削器插件，提示安装");
        brls::Dialog* d = new brls::Dialog(
            i18n::tr("scraper.not_installed",
                i18n::tr("scraper.no_plugin", "尚未安装刮削器插件。\n\n") +
                i18n::tr("scraper.no_plugin_desc", "刮削器可为本地影片自动补齐封面、简介与评分。\n") +
                i18n::tr("scraper.install_hint", "请到【设置 → 插件管理】安装 .so / .dylib / .js 刮削插件。")));
        d->addButton(i18n::tr("common.understood", "知道了"), []() {});
        d->open();
        return;
    }

    std::string chosen;
    if (!resolveScraperSource(binding, ScraperDefaults::getDefaultSource(), chosen) ||
        chosen.empty()) {
        // Inherit 且没有全局默认时，退回「第一个已装插件」保持旧行为，
        // 而不是报错 —— 用户没设置过默认源是常态。
        chosen = scraper_paths.front();
    }

    std::string query;
    int64_t year = 0;
    MediaNameParser::parse(filename, query, year);

    brls::Application::notify(i18n::tr("scraper.searching", "正在搜索：") + query);

    // 网络请求可能较慢，放到后台线程，完成后回到 UI 线程。
    // 每次都新建独立标志：若复用 alive_flag_，多个并发刮削会互相覆盖，
    // 且首次刮削前 alive_flag_ 可能为空（从未触发过扫描）。
    auto alive = std::make_shared<std::atomic<bool>>(true);
    alive_flags_.push_back(alive);
    std::string first_scraper = chosen;
    std::string file_path = path;
    std::string display_name = filename;

    std::thread([this, alive, first_scraper, query, year, file_path, display_name]() {
        // 先只搜候选，**不**拉详情、**不**落盘。
        //
        // 修复前的流程是 scrapeForFile()：取搜索结果的第一个 id 直接拉详情
        // 并写入元数据。同名影片（翻拍 / 不同年份）会被刮成错的那一部，
        // 而写进去之后就纠正不了了 —— 交接文档 05-providers.md 点名要改这条。
        std::vector<ScrapeCandidate> cands;
        std::string err;
        const bool ok = PluginManager::getInstance().scrapeCandidates(
            first_scraper, query, year, cands, &err);

        brls::sync([this, alive, ok, cands, err, file_path, display_name, query, first_scraper]() {
            // 首要检查：活动销毁后 this 悬垂，不得访问任何成员
            if (!alive->load()) return;

            if (!ok || cands.empty()) {
                brls::Dialog* d = new brls::Dialog(
                    i18n::tr("scraper.not_found", "未找到匹配的影片信息。\n\n搜索词：") + query +
                    i18n::tr("scraper.not_found_hint", "\n\n可尝试重命名文件使其更接近正式片名。"));
                d->addButton(i18n::tr("common.understood", "知道了"), []() {});
                d->open();
                return;
            }

            // 把候选摆给用户核对：片名 + 年份。这是「确认后再写入」的第一步。
            std::vector<SelectionOption> opts;
            opts.reserve(cands.size());
            for (const auto& c : cands) {
                SelectionOption o;
                o.id = c.id;
                o.title = c.title;
                o.subtitle = (c.year > 0) ? std::to_string(c.year) : std::string();
                if (!c.release_date.empty()) {
                    if (!o.subtitle.empty()) o.subtitle += " · ";
                    o.subtitle += c.release_date;
                }
                // 与原文件名并列，方便识别「刮到的是不是这部」
                o.icon = ui::Icon::Video;
                opts.push_back(std::move(o));
            }

            showSelectionDialog(
                i18n::tr("scraper.choose", "选择正确的影片（原文件名：") + display_name + "）",
                opts,
                [this, file_path, display_name, query, first_scraper, alive](const std::string& cid) {
                    if (!alive->load()) return;
                    // 用户确认某个候选后，才拉详情、才预览、才写入
                    auto alive2 = std::make_shared<std::atomic<bool>>(true);
                    alive_flags_.push_back(alive2);
                    const CancellationToken cancel2 = tasks_.token();
                    std::thread([this, alive2, cancel2, first_scraper, cid, file_path, display_name]() {
                        if (cancel2.cancelled()) return;
                        ScrapeDetail detail;
                        const bool ok2 = PluginManager::getInstance().scrapeFetchDetail(
                            first_scraper, cid, detail);
                        if (cancel2.cancelled()) return;
                        brls::sync([this, alive2, cancel2, ok2, detail, file_path, display_name]() {
                            if (cancel2.cancelled() || !alive2->load()) return;
                            if (!ok2) {
                                brls::Dialog* d = new brls::Dialog(
                                    i18n::tr("scraper.detail_failed", "拉取详情失败，请稍后重试。"));
                                d->addButton(i18n::tr("common.understood", "知道了"), []() {});
                                d->open();
                                return;
                            }
                            FileBrowserActivity::showScrapePreview(
                                file_path, display_name, detail);
                        });
                    }).detach();
                });
        });
    }).detach();
}

// 详情拉回来之后的最后一道确认。
//
// 与候选列表分开：候选只回答「哪一部」，这里回答「这些字段对不对」。
// 两者之间用户可以看清年份和片名，避免只看标题就确认。
//
// 取消路径**不写任何数据** —— 这是交接文档明确要求的
//（expectedAfterCancel: preserve-original-metadata）。
void FileBrowserActivity::showScrapePreview(const std::string& file_path,
                                            const std::string& display_name,
                                            const ScrapeDetail& detail) {
    (void)display_name;
    auto meta = std::make_shared<MediaMetadata>();
    meta->path = file_path;
    meta->title = detail.title;
    meta->overview = detail.overview;
    meta->poster_url = detail.poster_url;
    meta->backdrop_url = detail.backdrop_url;
    meta->release_date = detail.release_date;
    meta->genres = detail.genres;
    meta->rating = detail.rating;
    meta->runtime_minutes = detail.runtime_minutes;

    std::string body = i18n::tr("scraper.confirm_title", "将写入以下信息：\n\n");
    body += i18n::tr("media.meta_title", "标题：") + meta->title + "\n";
    if (!meta->release_date.empty())
        body += i18n::tr("media.meta_release", "上映：") + meta->release_date + "\n";
    if (meta->runtime_minutes > 0)
        body += i18n::tr("media.meta_runtime", "片长：") + std::to_string(meta->runtime_minutes) +
                " " + i18n::tr("common.minutes", "分钟") + "\n";
    if (!meta->genres.empty())
        body += i18n::tr("media.meta_genres", "类型：") + meta->genres + "\n";
    if (meta->rating > 0) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f / 10\n", meta->rating);
        body += i18n::tr("media.meta_rating", "评分：") + buf;
    }
    if (!meta->overview.empty()) body += "\n" + meta->overview;

    brls::Dialog* d = new brls::Dialog(body);
    d->addButton(i18n::tr("common.cancel", i18n::tr("common.cancel", "取消")), []() {
        // 取消：什么都不写。已有元数据保持原样。
    });
    d->addButton(i18n::tr("common.confirm", "确认写入"), [this, meta]() {
        MetadataStore::getInstance().put(*meta);
        MetadataStore::getInstance().save();
        brls::Application::notify(i18n::tr("scraper.saved", "已保存影片信息"));
        this->refresh();
    });
    d->open();
}

void FileBrowserActivity::showMediaInfo(const std::string& path, const std::string& filename) {
    auto meta = MetadataStore::getInstance().get(path);
    std::string body;
    if (meta && !meta->is_empty()) {
        body = i18n::tr("media.meta_title", "标题：") + meta->title + "\n";
        if (!meta->release_date.empty()) body += i18n::tr("media.meta_release", "上映：") + meta->release_date + "\n";
        if (meta->runtime_minutes > 0)
            body += i18n::tr("media.meta_runtime", "片长：") + std::to_string(meta->runtime_minutes) + " " + i18n::tr("common.minutes", "分钟") + "\n";
        if (!meta->genres.empty()) body += i18n::tr("media.meta_genres", "类型：") + meta->genres + "\n";
        if (meta->rating > 0) {
            char buf[32];
            snprintf(buf, sizeof(buf), "%.1f / 10\n", meta->rating);
            body += i18n::tr("media.meta_rating", "评分：") + buf;
        }
        if (!meta->overview.empty()) body += "\n" + meta->overview;
    } else {
        body = filename + "\n\n" + i18n::tr("media.no_info", "尚未获取影片信息。\n可点击下方按钮发起刮削。");
    }
    brls::Dialog* d = new brls::Dialog(body);
    if (!meta || meta->is_empty()) {
        d->addButton(i18n::tr("scraper.scrape_now", "立即刮削"), [this, path, filename]() {
            this->scrapeItem(path, filename);
        });
    } else {
        d->addButton(i18n::tr("scraper.rescrape", "重新刮削"), [this, path, filename]() {
            this->scrapeItem(path, filename);
        });
    }
    d->addButton(i18n::tr("common.close", "关闭"), []() {});
    d->open();
}

void FileBrowserActivity::refresh() {
    renderSourcesContent();
    renderLibraryContent();
    renderSettingsContent();
    renderRecentContent();
}

void FileBrowserActivity::showDefaultScraperDialog() {
    std::vector<SelectionOption> opts;

    const std::string cur = ScraperDefaults::getDefaultSource();

    SelectionOption auto_opt;
    auto_opt.id = "";            // 空 id = 清除默认，退回「第一个已装」
    auto_opt.title = i18n::tr("settings.scraper_default_auto", "自动（第一个已装）");
    auto_opt.subtitle = i18n::tr("settings.scraper_default_auto_desc",
                                 i18n::tr("set.scraper_auto_desc", "不指定，用加载顺序里的第一个刮削器"));
    auto_opt.icon = ui::Icon::Sliders;
    auto_opt.is_selected = cur.empty();
    opts.push_back(std::move(auto_opt));

    for (const auto& p : PluginManager::getInstance().getScraperPluginPaths()) {
        SelectionOption o;
        o.id = p;
        o.title = std::filesystem::path(p).stem().string();
        o.subtitle = p;
        o.icon = ui::Icon::Plugin;
        o.is_selected = (cur == p);
        opts.push_back(std::move(o));
    }

    showSelectionDialog(
        i18n::tr("settings.scraper_default", "默认刮削源"),
        opts,
        [this](const std::string& id) {
            ScraperDefaults::setDefaultSource(id);
            refreshDefaultScraperRow();
            brls::Application::notify(
                i18n::tr("settings.scraper_default_saved", "默认刮削源已更新"));
        });
}

void FileBrowserActivity::refreshDefaultScraperRow() {
    if (!default_scraper_row_) return;
    const std::string cur = ScraperDefaults::getDefaultSource();
    default_scraper_row_->setValue(cur.empty()
        ? i18n::tr("settings.scraper_default_auto", "自动（第一个已装）")
        : std::filesystem::path(cur).stem().string());
}

} // namespace muvik
