#include <algorithm>
#include <cctype>
#include <filesystem>
#include <string>
#include <vector>

#include "utils/i18n.hpp"
#include "activity/file_picker_activity.hpp"
#include "view/status_strip_view.hpp"
#include "view/virtual_keyboard.hpp"
#include "utils/scanner.hpp"
#include "view/media_cell.hpp"
#include "ui/icons.hpp"

#include <borealis/views/scrolling_frame.hpp>

namespace fs = std::filesystem;

namespace muvik {

namespace {

constexpr float kContentSafeMargin = 48.0f;

// **不能做成全局变量。**
//
// i18n 的翻译表在首次 tr() 调用时才加载，而全局变量的初始化
// 发生在 main() 之前 —— 那时拿到的还是空表，会固化成一个错误的值
// （而且之后再也不会更新）。改成函数，每次按需取当前语言。
std::string defaultTitle() {
    return i18n::tr("fp.title_folder", "选择文件夹");
}

std::string lowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string extOf(const std::string& name) {
    const auto dot = name.find_last_of('.');
    if (dot == std::string::npos || dot == 0) return {};
    return lowerAscii(name.substr(dot));
}

// 「与片名匹配」的判定。用户希望的是「打开这集的外挂字幕」，
// 所以同名前缀最优先；片名里含字幕文件的词干（例如简体中文.srt）也算匹配。
bool matchesPrefix(const std::string& filename, const std::string& prefix) {
    if (prefix.empty()) return false;
    const std::string stem = fs::path(filename).stem().string();
    const std::string a = lowerAscii(stem);
    const std::string b = lowerAscii(prefix);
    if (a.rfind(b, 0) == 0) return true;   // 文件名以片名开头
    if (b.rfind(a, 0) == 0) return true;   // 片名以文件名开头
    return a.find(b) != std::string::npos;
}

} // namespace

FilePickerActivity* FilePickerActivity::folders(OnPick on_pick) {
    auto* a = new FilePickerActivity();
    a->mode_ = Mode::Folder;
    a->title_ = defaultTitle();
    a->on_pick_ = std::move(on_pick);
    return a;
}

FilePickerActivity* FilePickerActivity::files(std::vector<std::string> extensions,
                                              std::string start_dir,
                                              std::string prefer_prefix,
                                              std::string title,
                                              OnPick on_pick) {
    auto* a = new FilePickerActivity();
    a->mode_ = Mode::File;
    a->extensions_ = std::move(extensions);
    for (auto& e : a->extensions_) e = lowerAscii(e);
    a->prefer_prefix_ = std::move(prefer_prefix);
    a->title_ = title.empty() ? i18n::tr("fp.title_file", "选择文件") : std::move(title);
    a->on_pick_ = std::move(on_pick);

    // 默认停在起始目录：同名字幕 90% 的情况已经在那里了，
    // 让用户从 / 开始翻是把这个便利白白扔掉。
    if (!start_dir.empty()) {
        std::error_code ec;
        if (fs::is_directory(start_dir, ec)) a->current_path_ = start_dir;
    }
    return a;
}

FilePickerActivity::~FilePickerActivity() = default;

brls::View* FilePickerActivity::createContentView() {
    list_ = new brls::Box();
    list_->setAxis(brls::Axis::COLUMN);
    list_->setPaddingBottom(kContentSafeMargin);

    scroller_ = new brls::ScrollingFrame();
    scroller_->setGrow(1.0f);
    scroller_->setMarginRight(kContentSafeMargin);
    scroller_->setMarginLeft(kContentSafeMargin);
    styleScrollingFrame(scroller_);
    scroller_->setContentView(list_);

    frame_ = new brls::AppletFrame(scroller_);
    // 顶栏补上时间 / 电量：掌机上这些信息不该因为进了二级页就消失。
    view::attachStatusStrip(frame_);
    frame_->setTitle(title_);
    return frame_;
}

void FilePickerActivity::onContentAvailable() {
    Activity::onContentAvailable();

    this->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B, [this](brls::View*) {
        // 在目录里先回上一级，到顶层才退出
        if (!current_path_.empty() || !history_.empty()) {
            navigateUp();
            return true;
        }
        brls::Application::popActivity();
        return true;
    });

    render();
}

std::string FilePickerActivity::currentTitle() const {
    if (current_path_.empty()) {
        return isFileMode() ? title_ : i18n::tr("fp.title_storage", "选择存储位置");
    }
    std::string name = fs::path(current_path_).filename().string();
    if (name.empty()) name = current_path_;
    return name;
}

bool FilePickerActivity::isStorageRoot(const std::string& path) const {
    for (const auto& src : MediaScanner::getInstance().getAvailableSources()) {
        if (src.path == path) return true;
    }
    return false;
}

void FilePickerActivity::navigateTo(const std::string& path) {
    if (!current_path_.empty()) history_.push_back(current_path_);
    current_path_ = path;
    render();
}

void FilePickerActivity::navigateUp() {
    if (!history_.empty()) {
        current_path_ = history_.back();
        history_.pop_back();
        render();
        return;
    }
    if (current_path_.empty()) return;

    // 没有历史（例如从 start_dir 直接进来）：
    // 能往上就往上，到了存储设备根或 / 就回顶层列表。
    const fs::path p(current_path_);
    const fs::path parent = p.parent_path();
    if (!parent.empty() && parent != p && parent != fs::path("/") &&
        !isStorageRoot(current_path_)) {
        current_path_ = parent.string();
    } else {
        current_path_.clear();
    }
    render();
}

void FilePickerActivity::render() {
    if (!list_ || !frame_) return;
    frame_->setTitle(currentTitle());
    list_->clearViews();

    if (current_path_.empty()) {
        renderRoot();
    } else {
        renderDirectory();
    }
}

void FilePickerActivity::renderRoot() {
    list_->addView(new SectionHeader(isFileMode() ? i18n::tr("fp.which_storage", "从哪个存储位置找") : i18n::tr("fp.which_storage_desc", "选择要浏览的存储位置")));

    auto sources = MediaScanner::getInstance().getAvailableSources();
    for (const auto& src : sources) {
        auto* cell = new MediaCell(ui::Icon::Drive, src.name, src.path);
        cell->setChevron(true);
        std::string target = src.path;
        cell->registerClickAction([this, target](brls::View*) {
            navigateTo(target);
            return true;
        });
        list_->addView(cell);
    }

    if (sources.empty()) {
        list_->addView(new EmptyState(ui::Icon::Drive, i18n::tr("fp.no_device", "没有找到可用的存储设备"),
                                      i18n::tr("fp.no_device_desc", "可以用下面的手动输入作为兜底")));
    }

    // 兜底：手动输入。放在最后，不再是唯一入口。
    auto* manual = new MediaCell(
        ui::Icon::Plus, isFileMode() ? i18n::tr("fp.manual_file", "手动输入文件路径") : i18n::tr("fp.manual_path", "手动输入路径"),
        i18n::tr("fp.manual_desc", "适用于网络挂载点或未自动探测的目录"));
    manual->setChevron(true);
    manual->registerClickAction([this](brls::View*) {
        const bool file_mode = isFileMode();
        muvik::view::openForText(
            [this, file_mode](std::string text) {
                std::error_code ec;
                if (text.empty()) return;
                if (fs::is_directory(text, ec)) {
                    navigateTo(text);
                    return;
                }
                if (file_mode && fs::is_regular_file(text, ec)) {
                    auto cb = on_pick_;
                    brls::Application::popActivity(brls::TransitionAnimation::FADE, [cb, text]() {
                        if (cb) cb(text);
                    });
                    return;
                }
                brls::Application::notify(i18n::tr("fp.path_missing", "路径不存在"));
            },
            isFileMode() ? i18n::tr("fp.input_file_abs", "输入文件绝对路径") : i18n::tr("fp.input_dir_abs", "输入文件夹绝对路径"), i18n::tr("fp.path", "路径"), 512);
        return true;
    });
    list_->addView(manual);
}

void FilePickerActivity::renderDirectory() {
    // 返回上一级
    auto* up = new MediaCell(ui::Icon::Back, "..");
    up->setChevron(true);
    up->registerClickAction([this](brls::View*) {
        navigateUp();
        return true;
    });
    list_->addView(up);

    // Folder 模式才有「选择当前文件夹」
    if (!isFileMode()) {
        auto* pick_here = new MediaCell(ui::Icon::Check, i18n::tr("fp.add_current", "添加当前文件夹"),
                                        i18n::tr("fp.add_current_prefix", "将整个 ") + currentTitle() + i18n::tr("fp.add_current_suffix", " 加入媒体库"));
        std::string here = current_path_;
        pick_here->registerClickAction([this, here](brls::View*) {
            auto cb = on_pick_;
            brls::Application::popActivity(brls::TransitionAnimation::FADE, [cb, here]() {
                if (cb) cb(here);
            });
            return true;
        });
        list_->addView(pick_here);
    }

    // 扫目录：文件与子目录各收一份
    std::vector<std::string> dirs;
    std::vector<std::string> files;
    std::error_code ec;
    try {
        fs::directory_iterator it(fs::path(current_path_),
                                  fs::directory_options::skip_permission_denied, ec);
        fs::directory_iterator end;
        while (!ec && it != end) {
            try {
                std::error_code e2;
                std::string name = it->path().filename().string();
                if (!name.empty() && name[0] != '.') {
                    if (it->is_directory(e2)) {
                        dirs.push_back(it->path().string());
                    } else if (isFileMode() && it->is_regular_file(e2)) {
                        if (extensions_.empty()) {
                            files.push_back(it->path().string());
                        } else {
                            const std::string ext = extOf(name);
                            if (std::find(extensions_.begin(), extensions_.end(), ext) != extensions_.end()) {
                                files.push_back(it->path().string());
                            }
                        }
                    }
                }
            } catch (...) {}
            it.increment(ec);
        }
    } catch (...) {}
    std::sort(dirs.begin(), dirs.end());

    // 匹配片名的排最前，其余按文件名
    std::stable_sort(files.begin(), files.end(),
                     [this](const std::string& a, const std::string& b) {
                         const bool ma = matchesPrefix(fs::path(a).filename().string(), prefer_prefix_);
                         const bool mb = matchesPrefix(fs::path(b).filename().string(), prefer_prefix_);
                         if (ma != mb) return ma;
                         return a < b;
                     });

    // 子目录
    if (!dirs.empty()) {
        list_->addView(new SectionHeader(i18n::tr("fp.subfolder", "子文件夹")));
        for (const auto& d : dirs) {
            auto* cell = new MediaCell(ui::Icon::Folder, fs::path(d).filename().string(), i18n::tr("common.folder", "文件夹"));
            cell->setChevron(true);
            cell->registerClickAction([this, d](brls::View*) {
                navigateTo(d);
                return true;
            });
            list_->addView(cell);
        }
    }

    if (isFileMode()) {
        const std::string header = files.empty()
            ? i18n::tr("fp.subtitle_file", "字幕文件")
            : i18n::tr("fp.subtitle_dot", "字幕文件 · ") + std::to_string(files.size());
        list_->addView(new SectionHeader(header));

        // 可观测：列出哪些文件、哪些判为「与当前片名匹配」。
        //
        // 文件模式选择器此前**没有任何日志也没有检查**（第 228 轮）：
        // 扩展名过滤（.txt 不该出现）、片名匹配排序（同名排最前）都
        // 无法从外部验证。这行日志让两项都变成可断言的事实。
        {
            std::string names;
            for (const auto& f : files) {
                const std::string n = fs::path(f).filename().string();
                if (!names.empty()) names += ", ";
                names += n;
                // 日志用 ASCII 标记（i18n 静态检查不允许 activity 层
                // 出现中文字面量；这是诊断输出不是 UI 文字）。
                if (matchesPrefix(n, prefer_prefix_)) names += "(match)";
            }
            brls::Logger::info("[FILE_PICKER] mode=file dir={} prefix={} files={} [{}]",
                               current_path_, prefer_prefix_,
                               files.size(), names);
        }

        if (files.empty()) {
            std::string hint = i18n::tr("fp.no_sub_here", "这个文件夹里没有可用的字幕文件");
            if (!extensions_.empty()) {
                hint += i18n::tr("fp.supported", "\n支持 ");
                for (size_t i = 0; i < extensions_.size(); ++i) {
                    if (i) hint += " / ";
                    hint += extensions_[i];
                }
            }
            list_->addView(new EmptyState(ui::Icon::Subtitles, i18n::tr("fp.no_sub", "没有找到字幕文件"), hint));
        } else {
            for (const auto& f : files) {
                const std::string name = fs::path(f).filename().string();
                const bool matched = matchesPrefix(name, prefer_prefix_);
                auto* cell = new MediaCell(ui::Icon::Subtitles, name,
                                           matched ? i18n::tr("fp.match_current", "与当前片名匹配") : i18n::tr("fp.subtitle_file", "字幕文件"));
                if (matched) cell->setBadge(i18n::tr("fp.same_name", "同名"));
                cell->registerClickAction([this, f](brls::View*) {
                    auto cb = on_pick_;
                    brls::Application::popActivity(brls::TransitionAnimation::FADE, [cb, f]() {
                        if (cb) cb(f);
                    });
                    return true;
                });
                list_->addView(cell);
            }
        }
        return;
    }

    // Folder 模式：只有子目录
    if (dirs.empty()) {
        list_->addView(new EmptyState(ui::Icon::Folder, i18n::tr("fp.no_subfolder", "这里没有子文件夹"),
                                      i18n::tr("fp.no_subfolder_desc", "可以直接用上面的「添加当前文件夹」")));
    }
}

} // namespace muvik
