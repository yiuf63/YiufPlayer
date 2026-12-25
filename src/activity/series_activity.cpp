#include "activity/series_activity.hpp"
#include "view/status_strip_view.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <memory>
#include <vector>
#include <string>
#include <thread>
#include <regex>
#include <borealis.hpp>
#include <borealis/views/applet_frame.hpp>
#include <borealis/views/scrolling_frame.hpp>

#include "activity/player_activity.hpp"
#include "plugin/plugin_manager.hpp"
#include "plugin/js_plugin.hpp"
#include "ui/design.hpp"
#include "ui/icons.hpp"
#include "utils/i18n.hpp"
#include "utils/playback_history.hpp"
#include "utils/scanner.hpp"
#include "utils/video_probe.hpp"
#include "utils/media_name_parser.hpp"
#include "view/media_cell.hpp"
#include "view/now_playing_bar.hpp"
#include "view/tool_button.hpp"
#include "view/media_thumb.hpp"
#include "model/metadata_store.hpp"
#include "utils/thumbnail_cache.hpp"
#include "utils/app_paths.hpp"
#include "ui/scene_tile.hpp"

namespace muvik {

SeriesActivity::SeriesActivity(SeriesGroup series)
    : series_(std::move(series)) {}

SeriesActivity::~SeriesActivity() {
    for (auto& f : alive_flags_) {
        if (f) f->store(false);
    }
    alive_flags_.clear();
}

brls::View* SeriesActivity::createContentView() {
    auto* root = new brls::Box();
    root->setAxis(brls::Axis::COLUMN);
    root->setGrow(1.0f);
    // 内容区左右与首页统一 48；顶栏隐藏后第一行（面包屑+状态条）自己留 26 顶部安全距。
    root->setPadding(26.0f, 48.0f, 8.0f, 48.0f);

    const bool has_still = !series_.episodes.empty() &&
        ui::sceneImageFileExists(sceneSpecFor(series_.representativeItem()).thumb_path);
    if (!series_.episodes.empty() && ThumbnailCache::getInstance().enabled()) {
        const auto& rep = series_.representativeItem();
        if (!has_still && !ThumbnailCache::getInstance().has(rep.path)) {
            ThumbnailCache::getInstance().requestBatch({rep.path}, []() {});
        }
    }

    // ── 顶部面包屑：返回 / 剧集 ──
    {
        auto* crumb = new brls::Box();
        crumb->setAxis(brls::Axis::ROW);
        crumb->setAlignItems(brls::AlignItems::CENTER);
        crumb->setWidthPercentage(100.0f);
        crumb->setHeight(40.0f);
        crumb->setMarginBottom(8.0f);

        auto* back = new ToolButton(
            i18n::tr("series.breadcrumb_back", "媒体库"), ui::Icon::Back, 13.0f);
        back->setCompact(true);
        back->registerClickAction([](brls::View*) {
            brls::Application::popActivity();
            return true;
        });
        crumb->addView(back);

        auto* trail = new brls::Label();
        trail->setText("  /  " + i18n::tr("series.breadcrumb_series", "剧集"));
        trail->setFontSize(ui::font::caption());
        trail->setTextColor(ui::rgba(ui::palette().textDim, 0.9f));
        trail->setGrow(1.0f);
        crumb->addView(trail);

        // 顶栏隐藏后，把状态条放到与面包屑同一行右侧，避免顶部一大块空白。
        auto* status = new view::StatusStripView();
        status->setWidth(160.0f);
        status->setHeight(40.0f);
        status->setGrow(0.0f);
        crumb->addView(status);
        root->addView(crumb);
    }

    // 元信息 / 简介：有刮削用刮削；没有时只给本地可得信息，不虚构字段。
    const bool has_meta = !series_.release_date.empty() ||
                          !series_.genres.empty() ||
                          series_.rating > 0.0;
    std::string meta;
    if (has_meta) {
        if (!series_.release_date.empty()) meta += series_.release_date.substr(0, 4);
        if (!series_.genres.empty()) {
            if (!meta.empty()) meta += "  ·  ";
            meta += series_.genres;
        }
        if (series_.rating > 0.0) {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "  ·  ★ %.1f", series_.rating);
            meta += buf;
        }
        if (!meta.empty()) meta += "  ·  ";
        meta += i18n::tr("series.total_prefix", "共 ") +
                std::to_string(series_.episodes.size()) +
                i18n::tr("series.total_suffix", " 集");
    } else {
        meta = i18n::tr("series.local_meta", "本地文件");
        if (!series_.episodes.empty()) {
            const VideoProbe probe = probeVideo(series_.representativeItem().path);
            const std::string res = probe.resolutionLabel();
            if (!res.empty()) meta += "  ·  " + res;
        }
        meta += "  ·  " + i18n::tr("series.total_prefix", "共 ") +
                std::to_string(series_.episodes.size()) +
                i18n::tr("series.total_suffix", " 集");
    }
    // 没有刮削简介时不放大段「尚未配置刮削器」说明：
    // 刮削是可选项，未配置的用户只是想按文件名看片。
    // 本地可得信息（本地文件 / 分辨率 / 集数）已在 meta 行里给出。
    const std::string overview = series_.overview;

    // 头部：背景图 + 纵向自动布局的标题 / 元信息 / 简介 / 主操作按钮。
    // 旧版把标题/元信息用固定 Y 坐标自绘，主操作行再用负 margin 叠上去，
    // 真实长元信息会被按钮焦点环盖住。现在全部交给 Yoga 纵向布局，
    // 容器最小高度 156dp，长标题最多两行并随内容增高。
    class SeriesHero : public brls::Box {
    public:
        SeriesHero(std::string title, std::string meta, std::string overview,
                   bool has_still, SeriesGroup* sg)
            : meta_(std::move(meta)), overview_(std::move(overview)),
              has_still_(has_still), sg_(sg) {
            this->setAxis(brls::Axis::COLUMN);
            this->setWidthPercentage(100.0f);
            // 统一保留 156dp 主视觉高度（顶 16 / 底 16）：剧照是异步生成的，
            // 若按创建瞬间的 has_still 决定高度，缩略图到达后头部无法长出背景图。
            this->setMinHeight(156.0f);
            this->setPadding(16.0f, 24.0f, 16.0f, 24.0f);
            this->setJustifyContent(brls::JustifyContent::CENTER);
            this->setFocusable(false);

            const float content_w = std::max(320.0f,
                (brls::Application::contentWidth > 0.0f
                     ? static_cast<float>(brls::Application::contentWidth)
                     : 1280.0f) - 96.0f - 48.0f);
            NVGcontext* vg = brls::Application::getNVGContext();
            const float title_size = 26.0f * ui::font::scale();
            const std::string wrapped_title = wrapToLines(
                vg, title, title_size, content_w * 0.97f, 2);

            auto* title_lbl = new brls::Label();
            title_lbl->setText(wrapped_title);
            title_lbl->setFontSize(title_size);
            title_lbl->setLineHeight(34.0f / title_size);
            title_lbl_ = title_lbl;
            title_lbl->setHorizontalAlign(brls::HorizontalAlign::LEFT);
            title_lbl->setVerticalAlign(brls::VerticalAlign::TOP);
            title_lbl->setSingleLine(false);
            title_lbl->setMarginBottom(5.0f);
            this->addView(title_lbl);

            auto* meta_lbl = new brls::Label();
            meta_lbl->setText(meta_);
            meta_lbl->setFontSize(ui::font::detail());
            meta_lbl->setLineHeight(20.0f / std::max(1.0f, ui::font::detail()));
            meta_lbl_ = meta_lbl;
            meta_lbl->setHorizontalAlign(brls::HorizontalAlign::LEFT);
            meta_lbl->setSingleLine(true);
            meta_lbl->setMarginBottom(overview_.empty() ? 12.0f : 10.0f);
            this->addView(meta_lbl);

            if (!overview_.empty()) {
                const std::string wrapped_overview = wrapToLines(
                    vg, overview_, ui::font::detail(), content_w * 0.62f, 2);
                auto* ov_lbl = new brls::Label();
                ov_lbl->setText(wrapped_overview);
                ov_lbl->setFontSize(ui::font::detail());
                ov_lbl->setLineHeight(21.0f / std::max(1.0f, ui::font::detail()));
                ov_lbl_ = ov_lbl;
                ov_lbl->setHorizontalAlign(brls::HorizontalAlign::LEFT);
                ov_lbl->setSingleLine(false);
                ov_lbl->setMarginBottom(12.0f);
                this->addView(ov_lbl);
            }

            actions_ = new brls::Box();
            actions_->setAxis(brls::Axis::ROW);
            actions_->setAlignItems(brls::AlignItems::CENTER);
            actions_->setWidthPercentage(100.0f);
            actions_->setFocusable(false);
            this->addView(actions_);
            applyStillColors(has_still_);
        }

        brls::Box* actions() const { return actions_; }

        void applyStillColors(bool on_image) {
            const auto& pal = ui::palette();
            if (title_lbl_)
                title_lbl_->setTextColor(on_image ? ui::hex(0xFFFFFF) : pal.text);
            if (meta_lbl_)
                meta_lbl_->setTextColor(on_image ? ui::hex(0xB4C2D0)
                                                : ui::rgba(pal.textDim, 0.95f));
            if (ov_lbl_)
                ov_lbl_->setTextColor(on_image ? ui::rgba(ui::hex(0xFFD2D2), 0.88f)
                                               : ui::rgba(pal.text, 0.84f));
        }

        void draw(NVGcontext* vg, float x, float y, float width, float height,
                  brls::Style style, brls::FrameContext* ctx) override {
            const auto& pal = ui::palette();
            const float r = ui::radius::md;
            const float ix = x + 4.0f, iy = y + 2.0f;
            const float iw = width - 8.0f, ih = height - 4.0f;

            // 缩略图是后台异步生成的：每帧按磁盘实际文件决定是否画背景，
            // 到达后自动切换并同步标题/元信息颜色。
            bool has_img = false;
            if (sg_ && !sg_->episodes.empty()) {
                const ui::SceneSpec spec = sceneSpecFor(sg_->representativeItem());
                has_img = ui::sceneImageFileExists(spec.thumb_path);
            }
            if (has_img != has_still_) {
                has_still_ = has_img;
                applyStillColors(has_img);
            }
            if (has_img && sg_ && !sg_->episodes.empty()) {
                ui::SceneSpec spec = sceneSpecFor(sg_->representativeItem());
                ui::drawScene(vg, ix, iy, iw, ih, r, r, r, r, spec);
                NVGpaint side = nvgLinearGradient(vg, ix, iy, ix + iw * 0.78f, iy,
                                                  nvgRGBAf(0, 0, 0, 0.86f),
                                                  nvgRGBAf(0, 0, 0, 0.0f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, ix, iy, iw, ih, r);
                nvgFillPaint(vg, side);
                nvgFill(vg);
                NVGpaint bottom = nvgLinearGradient(vg, ix, iy + ih * 0.35f, ix, iy + ih,
                                                    nvgRGBAf(0, 0, 0, 0.0f),
                                                    nvgRGBAf(0, 0, 0, 0.62f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, ix, iy, iw, ih, r);
                nvgFillPaint(vg, bottom);
                nvgFill(vg);
            } else {
                ui::fillRoundRect(vg, ix, iy, iw, ih, r, pal.surface);
                NVGpaint side = nvgLinearGradient(vg, ix, iy, ix + iw * 0.62f, iy,
                                                  ui::rgba(pal.accent, 0.10f),
                                                  ui::rgba(pal.accent, 0.0f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, ix, iy, iw, ih, r);
                nvgFillPaint(vg, side);
                nvgFill(vg);
            }
            ui::strokeRoundRect(vg, ix, iy, iw, ih, r, ui::rgba(pal.outline, 0.55f), 1.0f);
            Box::draw(vg, x, y, width, height, style, ctx);
        }

    private:
        static std::string wrapToLines(NVGcontext* vg, const std::string& text,
                                       float size, float max_w, int max_lines) {
            if (text.empty()) return text;
            if (!vg) return text;
            std::vector<std::string> lines;
            std::string cur;
            float cur_w = 0.0f;
            for (size_t i = 0; i < text.size();) {
                unsigned char c = static_cast<unsigned char>(text[i]);
                size_t len = (c < 0x80) ? 1 : ((c >> 5) == 0x6) ? 2
                           : ((c >> 4) == 0xE) ? 3 : 4;
                if (i + len > text.size()) len = 1;
                const std::string ch = text.substr(i, len);
                if (ch == "\n") {
                    lines.push_back(cur);
                    cur.clear();
                    cur_w = 0.0f;
                    i += len;
                    continue;
                }
                const float w = ui::textWidth(vg, size, ch);
                if (cur_w + w > max_w && !cur.empty()) {
                    lines.push_back(cur);
                    cur.clear();
                    cur_w = 0.0f;
                }
                cur += ch;
                cur_w += w;
                i += len;
            }
            if (!cur.empty()) lines.push_back(cur);
            if (lines.empty()) return text;
            if (static_cast<int>(lines.size()) > max_lines) {
                lines.resize(static_cast<size_t>(max_lines));
                if (!lines.back().empty()) lines.back() = ui::ellipsize(
                    vg, size, lines.back() + "\xE2\x80\xA6", max_w);
            }
            std::string out;
            for (size_t i = 0; i < lines.size(); ++i) {
                if (i) out += "\n";
                out += lines[i];
            }
            return out;
        }

        std::string meta_, overview_;
        bool has_still_;
        SeriesGroup* sg_;
        brls::Box* actions_ = nullptr;
        brls::Label* title_lbl_ = nullptr;
        brls::Label* meta_lbl_ = nullptr;
        brls::Label* ov_lbl_ = nullptr;
    };

    const std::string title = series_.title.empty()
        ? i18n::tr("media.series_detail", "剧集详情") : series_.title;
    auto* hero = new SeriesHero(title, meta, overview, has_still, &series_);
    hero->setMarginBottom(8.0f);    // Hero 与列表标题之间约 40px 视觉间距
    root->addView(hero);

    // ── 主操作行（在头部容器内，随内容纵向排列）──
    // P1-2 单一决策点：Hero 只有一个主行动；「从头播放」不再作为第二颗按钮竞争。
    auto* actions = hero->actions();

    const int watched_idx = (series_.last_watched_idx >= 0 &&
                             series_.last_watched_idx < (int)series_.episodes.size())
                                ? series_.last_watched_idx : -1;
    HistoryRecord watched_rec;
    const bool watched_has_rec = watched_idx >= 0 &&
        PlaybackHistory::getInstance().getRecord(series_.episodes[watched_idx].path, watched_rec);
    const bool watched_completed = watched_has_rec && watched_rec.completed;
    const int resume_idx = watched_idx >= 0 ? watched_idx : 0;
    const int primary_idx = watched_completed ? 0 : resume_idx;

    std::string play_label;
    if (watched_completed) {
        const int real_ep = series_.episodeOf(0);
        play_label = i18n::tr("series.replay_ep_dot", "从头播放 · 第 ") +
                     std::to_string(real_ep > 0 ? real_ep : 1) +
                     i18n::tr("series.total_suffix", " 集");
    } else if (watched_idx >= 0) {
        const int real_ep = series_.episodeOf(static_cast<size_t>(watched_idx));
        if (real_ep > 0) {
            play_label = i18n::tr("series.resume_ep_dot", "继续播放 · 第 ") +
                         std::to_string(real_ep) +
                         i18n::tr("series.total_suffix", " 集");
        } else {
            play_label = i18n::tr("series.resume_generic", "继续播放");
        }
    } else {
        const int real_ep = series_.episodeOf(0);
        play_label = real_ep > 0
            ? (i18n::tr("series.play_ep_prefix", "播放 · 第 ") +
               std::to_string(real_ep) + i18n::tr("series.total_suffix", " 集"))
            : i18n::tr("series.play_ep1", "播放第 1 集");
    }

    play_btn_ = new ToolButton(play_label, ui::Icon::Play, 18.0f);
    play_btn_->setActive(true);
    play_btn_->setHeight(56.0f);   // P1-2：主按钮 56px 高、18px/600
    play_btn_->registerClickAction([this, primary_idx](brls::View*) {
        playEpisode(static_cast<size_t>(primary_idx));
        return true;
    });
    actions->addView(play_btn_);

    brls::Logger::info("[series] primary_action={} completed={} resume_idx={}",
                       watched_completed ? "from_start" : (watched_idx >= 0 ? "resume" : "play_first"),
                       watched_completed ? 1 : 0, primary_idx);
    if (watched_completed) {
        auto* played_lbl = new brls::Label();
        played_lbl->setText(i18n::tr("common.played", "已看完"));
        played_lbl->setFontSize(ui::font::detail());
        played_lbl->setTextColor(ui::hex(0xB4C2D0));
        played_lbl->setSingleLine(true);
        played_lbl->setMarginLeft(14.0f);
        actions->addView(played_lbl);
    } else if (watched_has_rec && watched_rec.position > 0) {
        auto* played_lbl = new brls::Label();
        played_lbl->setText(i18n::tr("series.played_prefix", "已播放 ") +
                            MediaScanner::formatDuration(watched_rec.position));
        played_lbl->setFontSize(ui::font::detail());
        played_lbl->setTextColor(ui::hex(0xB4C2D0));
        played_lbl->setSingleLine(true);
        played_lbl->setMarginLeft(14.0f);
        actions->addView(played_lbl);
    }

    // ── 选集列表标题 ──
    root->addView(new SectionHeader(i18n::tr("series.episodes_title", "选集") + " · " +
                                    std::to_string(series_.episodes.size())));

    // ── 选集列表区域 ──
    auto* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setWidthPercentage(100.0f);
    styleScrollingFrame(scroller);

    episode_list_ = new brls::Box();
    episode_list_->setAxis(brls::Axis::COLUMN);
    episode_list_->setWidthPercentage(100.0f);
    episode_list_->setPaddingBottom(16.0f);

    refreshEpisodeList();
    scroller->setContentView(episode_list_);
    root->addView(scroller);

    root->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         });
    scroller->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                            [](brls::View*) {
                                brls::Application::popActivity();
                                return true;
                            });
    root->registerAction(i18n::tr("series.play_from_start", "播放"),
                         brls::ControllerButton::BUTTON_X,
                         [this, primary_idx](brls::View*) {
                             this->playEpisode(static_cast<size_t>(primary_idx));
                             return true;
                         });

    frame_ = new brls::AppletFrame(root);
    view::attachStatusStrip(frame_);
    // 唯一剧名在页面主视觉里：隐藏空顶栏，状态条已并入面包屑行；
    // 这样顶部不再为空白标题栏浪费 92px。
    frame_->setTitle("");
    frame_->setIcon("");
    frame_->setHeaderVisibility(brls::Visibility::GONE);

    NowPlayingBar::install(frame_);

    if (std::getenv("MUVIK_SERIES_PLAY")) {
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([alive, cancel]() {
            if (cancel.waitFor(600)) return;
            brls::sync([alive, cancel]() {
                if (cancel.cancelled() || !alive->load()) return;
                brls::Logger::info("自检：剧集页按 X 播放");
                brls::Application::injectButton(brls::BUTTON_X);
            });
        }).detach();
    }

    return frame_;
}

void SeriesActivity::onContentAvailable() {
    Activity::onContentAvailable();

    // 确保无论焦点在何处，手柄或快捷键按 B 均能安全退出当前剧集详情页面
    this->registerAction(i18n::tr("common.back", "返回"), brls::ControllerButton::BUTTON_B,
                         [](brls::View*) {
                             brls::Application::popActivity();
                             return true;
                         });

    if (play_btn_) {
        brls::Application::giveFocus(play_btn_);
    }
}

void SeriesActivity::refreshEpisodeList() {
    if (!episode_list_) return;
    episode_list_->clearViews();

    if (series_.episodes.empty()) {
        episode_list_->addView(new EmptyState(
            ui::Icon::Video, i18n::tr("series.no_eps", "暂无剧集分集"),
            i18n::tr("series.no_eps_desc", "未能检索到可播放的媒体分集文件")));
        return;
    }

    auto& hist = PlaybackHistory::getInstance();
    if (ThumbnailCache::getInstance().enabled()) {
        std::vector<std::string> paths;
        for (const auto& ep : series_.episodes) paths.push_back(ep.path);
        auto alive_t = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive_t);
        const CancellationToken cancel_t = tasks_.token();
        ThumbnailCache::getInstance().requestBatch(paths, [this, alive_t, cancel_t]() {
            if (cancel_t.cancelled() || !alive_t->load()) return;
            std::string focus_id;
            if (auto* cur = brls::Application::getCurrentFocus()) {
                if (auto* cell = dynamic_cast<MediaCell*>(cur))
                    focus_id = cell->identity();
            }
            refreshEpisodeList();
            if (!focus_id.empty() && episode_list_) {
                for (auto* child : episode_list_->getChildren()) {
                    auto* cell = dynamic_cast<MediaCell*>(child);
                    if (cell && cell->identity() == focus_id) {
                        brls::Application::giveFocus(cell);
                        break;
                    }
                }
            }
        }, cancel_t);
    }

    // 从文件名里提取「分集标题」：去掉剧名、季集编号、技术标签后剩下的部分。
    auto episode_title = [this](const MediaItem& item) -> std::string {
        std::string base = item.prettyDisplayTitle();
        auto norm = [](std::string s) {
            std::string out;
            for (char c : s) {
                if (c == '.' || c == '_' || c == '-' || c == '[' || c == ']' ||
                    c == '(' || c == ')' || c == ' ' || c == '\t')
                    continue;
                out += (char)std::tolower((unsigned char)c);
            }
            return out;
        };
        static const std::regex re_only_ep(
            R"(^[eE][pP]?\s*\d{1,4}$|^[sS]\d{1,2}[\s._\-]*[eE]\d{1,4}$)",
            std::regex::icase);
        if (!base.empty() && !std::regex_match(base, re_only_ep) &&
            norm(base) != norm(series_.title)) {
            return base;
        }

        std::string stem = item.name;
        auto dot = stem.find_last_of('.');
        if (dot != std::string::npos && dot > 0) stem = stem.substr(0, dot);
        // 去掉常见季集格式
        std::regex re_ep(R"((?:[sS]\d{1,2}[\s._\-]*[eE]\d{1,4})|(?:[eE][pP]?\s*\d{1,4})|(?:^|\s)\d{1,4}(?=\s|$))");
        stem = std::regex_replace(stem, re_ep, " ");
        // 去掉技术标签
        std::regex re_tag(R"(\b(?:480p|720p|1080p|2160p|4k|hdr|hevc|avc|x264|x265|aac|web-dl|bluray|remux|10bit|8bit)\b)", std::regex::icase);
        stem = std::regex_replace(stem, re_tag, " ");
        // 去掉剧名前缀
        if (!series_.title.empty()) {
            const size_t pos = stem.find(series_.title);
            if (pos != std::string::npos) stem.erase(pos, series_.title.size());
        }
        for (char& c : stem) {
            if (c == '.' || c == '_' || c == '-') c = ' ';
        }
        // 压缩空白并修剪
        std::string out;
        bool prev_space = true;
        for (char c : stem) {
            if (c == ' ' || c == '\t') {
                if (!prev_space) out += ' ';
                prev_space = true;
            } else {
                out += c;
                prev_space = false;
            }
        }
        while (!out.empty() && out.back() == ' ') out.pop_back();
        while (!out.empty() && out.front() == ' ') out.erase(out.begin());
        if (norm(out).empty() || norm(out) == norm(series_.title)) return "";
        return out;
    };

    // 先算一遍各集标题，判断是否全部相同（例如多个文件解析出的片名
    // 都是 "Evangelion"）。全相同时不再重复无意义的公共名称，改用
    // 可区分的文件短名（S01E01 / S01E02）。
    std::vector<std::string> base_titles(series_.episodes.size());
    bool any_nonempty = false, all_equal = true;
    std::string common_norm;
    auto norm_title = [](std::string s) {
        std::string out;
        for (char c : s) {
            if (c == '.' || c == '_' || c == '-' || c == ' ' || c == '\t') continue;
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    };
    for (size_t i = 0; i < series_.episodes.size(); ++i) {
        base_titles[i] = episode_title(series_.episodes[i]);
        const std::string nt = norm_title(base_titles[i]);
        if (nt.empty()) continue;
        if (!any_nonempty) {
            any_nonempty = true;
            common_norm = nt;
        } else if (nt != common_norm) {
            all_equal = false;
        }
    }
    const bool titles_duplicated = !any_nonempty || all_equal;

    for (size_t i = 0; i < series_.episodes.size(); ++i) {
        const auto& item = series_.episodes[i];
        const int real_ep = series_.episodeOf(i);
        const std::string ep_label = real_ep > 0
            ? (i18n::tr("series.ep_prefix", "第 ") + std::to_string(real_ep) +
               i18n::tr("series.total_suffix", " 集"))
            : i18n::tr("series.unnumbered", "未编号");
        std::string row_title;
        if (titles_duplicated || base_titles[i].empty()) {
            row_title = MediaNameParser::episodeShortName(item.name, series_.title);
            if (row_title.empty()) row_title = item.displayTitle();
        } else {
            row_title = base_titles[i];
        }
        // 纯编号短名（S01E01 / E01 / 01）不当作主标题重复展示：
        // 季号 > 1 时写「第 N 季」，否则隐藏主标题（集号已在左侧 64dp 字段）。
        {
            static const std::regex re_code_only(
                R"(^(?:[sS](\d{1,2})[\s._\-]*[eE]\d{1,4}|[eE][pP]?\s*\d{1,4}|\d{1,4})$)");
            std::smatch m;
            if (std::regex_match(row_title, m, re_code_only)) {
                int season = 0;
                if (m[1].matched) {
                    try { season = std::stoi(m[1].str()); } catch (...) {}
                }
                if (season > 1) {
                    row_title = i18n::tr("series.season_prefix", "第 ") +
                                std::to_string(season) +
                                i18n::tr("series.season_suffix", " 季");
                } else {
                    row_title.clear();
                }
            }
        }

        const VideoProbe probe = probeVideo(item.path);
        const int64_t dur = item.duration > 0 ? item.duration : probe.duration_ms / 1000;
        // 副标题只拼接有效字段：02:00 · 720p · 含字幕（任一项为空则跳过）。
        std::string detail;
        auto add_part = [&detail](const std::string& p) {
            if (p.empty()) return;
            if (!detail.empty()) detail += " · ";
            detail += p;
        };
        if (dur > 0) add_part(MediaScanner::formatDuration(dur));
        const std::string res = probe.resolutionLabel();
        if (!res.empty()) add_part(res);
        if (!item.matched_subtitles.empty()) add_part(i18n::tr("series.has_sub_plain", "含字幕"));

        HistoryRecord rec;
        const bool has_rec = hist.getRecord(item.path, rec);
        const bool completed = has_rec && rec.completed;
        const bool resumable = has_rec && !rec.completed && rec.duration > 0 && rec.position > 10;
        // P1-2：当前集右侧只显示状态标签，不再重复显示与 Hero/进度同值的时间。
        std::string status = i18n::tr("series.unwatched", "未播放");
        if (completed) status = i18n::tr("common.played", "已看完");
        else if (resumable) {
            status = i18n::tr("series.interrupted", "播放中断");
        }

        auto* cell = new MediaCell(ui::Icon::Video, row_title, detail);
        cell->setLeadingField(ep_label);       // 固定集号列
        cell->setThumbnail(sceneSpecFor(item));
        cell->setIdentity(item.path);
        cell->setHeight(76.0f);
        cell->setProgressBottomInset(9.0f);
        cell->setProgressThickness(5.0f);      // P1-2：当前集进度条 5px
        cell->setHorizontalInset(0.0f);        // 与头部/分组标题同一条 48dp 边线
        cell->setBadge(status);                // 右侧唯一播放状态
        if (resumable) {
            brls::Logger::info("[series] row_status=播放中断");
            cell->setBadgeAccent(true);
            cell->setProgress(static_cast<float>(
                std::clamp(static_cast<double>(rec.position) / rec.duration, 0.0, 1.0)));
        } else if (completed) {
            cell->setProgress(1.0f);
        }
        cell->registerClickAction([this, i](brls::View*) {
            playEpisode(i);
            return true;
        });
        episode_list_->addView(cell);
    }
}

void SeriesActivity::playEpisode(size_t index) {
    if (index >= series_.episodes.size()) return;

    // 检查是否为流媒体插件剧集（Kazumi 模型），调用 loadLinks 解析真实播放直链与 Headers
    auto js_plug = PluginManager::getInstance().getJSPlugin(series_.folder_path);
    if (js_plug && js_plug->hasMediaStream()) {
        const auto& ep = series_.episodes[index];
        brls::Application::notify(i18n::tr("series.resolving", "正在解析剧集播放直链…"));
        std::string folder_path = series_.folder_path;
        auto episodes = series_.episodes;
        std::string ep_path = ep.path;
        auto alive = std::make_shared<std::atomic<bool>>(true);
        alive_flags_.push_back(alive);
        const CancellationToken cancel = tasks_.token();
        std::thread([alive, cancel, folder_path, episodes, index, ep_path]() {
            if (cancel.cancelled()) return;
            PlayLinksResult links;
            bool ok = PluginManager::getInstance().loadStreamLinks(folder_path, ep_path, links);
            if (cancel.cancelled()) return;
            brls::sync([alive, cancel, episodes, index, ok, links]() {
                if (cancel.cancelled() || !alive->load()) return;
                if (ok && !links.streams.empty()) {
                    std::vector<MediaItem> resolved_episodes = episodes;
                    resolved_episodes[index].path = links.streams[0].url;
                    auto* player = new PlayerActivity(resolved_episodes, index);
                    if (!links.streams[0].headers.empty()) {
                        player->setStreamHeaders(links.streams[0].headers);
                    }
                    brls::Application::pushActivity(player);
                } else {
                    brls::Application::pushActivity(new PlayerActivity(episodes, index));
                }
            });
        }).detach();
        return;
    }

    brls::Application::pushActivity(new PlayerActivity(series_.episodes, index));
}

} // namespace muvik
