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

    // 简介为空时收一点 hero 高度，避免底部留一块解释性空白。
    const float HERO_H = has_still ? (overview.empty() ? 152.0f : 196.0f)
                                   : (overview.empty() ? 128.0f : 164.0f);

    class SeriesHero : public brls::Box {
    public:
        SeriesHero(std::string title, std::string meta, std::string overview,
                   bool has_still, SeriesGroup* sg, float height)
            : title_(std::move(title)), meta_(std::move(meta)),
              overview_(std::move(overview)), has_still_(has_still),
              sg_(sg), height_(height) {
            this->setHeight(height_);
            this->setWidthPercentage(100.0f);
            this->setFocusable(false);
        }
        void draw(NVGcontext* vg, float x, float y, float width, float height,
                  brls::Style style, brls::FrameContext* ctx) override {
            (void)style; (void)ctx;
            const auto& pal = ui::palette();
            const float r = ui::radius::md;
            const float ix = x + 4.0f, iy = y + 2.0f;
            const float iw = width - 8.0f, ih = height - 4.0f;

            if (has_still_ && sg_ && !sg_->episodes.empty()) {
                ui::SceneSpec spec = sceneSpecFor(sg_->representativeItem());
                ui::drawScene(vg, ix, iy, iw, ih, r, r, r, r, spec);
                // 左侧 + 底部压暗，保证文字可读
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
                // 无图（thin 包 / 尚未抽帧）：不使用假封面，只铺一层低对比表面。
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

            const float left = ix + 26.0f;
            const float max_w = iw - 52.0f;

            // 信息阅读顺序：唯一剧名 → 元信息 → 简介（主操作由下方真实按钮承载）
            // 有剧照时文字压在黑色渐变上，固定用浅色；无剧照时文字在
            // 主题表面上，必须用主题文字色，否则浅色主题会白底白字。
            const NVGcolor title_color = has_still_ ? ui::hex(0xFFFFFF) : pal.text;
            const NVGcolor meta_color = has_still_
                ? ui::rgba(ui::hex(0xE6ECF2), 0.95f)
                : ui::rgba(pal.textDim, 0.95f);
            const NVGcolor overview_color = has_still_
                ? ui::rgba(ui::hex(0xF2F5F7), 0.86f)
                : ui::rgba(pal.text, 0.84f);
            const float title_size = ui::font::display() * 1.10f;
            ui::textClipped(vg, left, iy + 34.0f, title_size, title_color,
                            NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title_, max_w,
                            ui::Weight::Strong);
            ui::textClipped(vg, left, iy + 68.0f, ui::font::detail(),
                            meta_color,
                            NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, meta_, max_w);

            // 简介：最多两行（nanoVG 无自动折行，按宽度显式截断）
            const float desc_max = iw * 0.60f;
            const float line_h = 21.0f;
            std::string rest = overview_;
            for (int line = 0; line < 2 && !rest.empty(); ++line) {
                nvgFontFaceId(vg, brls::Application::getDefaultFont());
                nvgFontSize(vg, ui::font::detail());
                size_t cut = 0;
                std::string chunk;
                for (size_t i = 0; i < rest.size();) {
                    unsigned char c = static_cast<unsigned char>(rest[i]);
                    size_t len = (c < 0x80) ? 1 : ((c >> 5) == 0x6) ? 2 : ((c >> 4) == 0xE) ? 3 : 4;
                    std::string trial = chunk + rest.substr(i, len);
                    if (ui::textWidth(vg, ui::font::detail(), trial) > desc_max) break;
                    chunk = trial;
                    i += len;
                    cut = i;
                }
                if (line == 1 && cut < rest.size() && !chunk.empty()) {
                    std::string trimmed = chunk;
                    size_t q = trimmed.size() - 1;
                    while (q > 0 && (static_cast<unsigned char>(trimmed[q]) & 0xC0) == 0x80) --q;
                    trimmed.erase(q);
                    chunk = ui::ellipsize(vg, ui::font::detail(), trimmed + "…", desc_max);
                }
                if (chunk.empty()) break;
                ui::text(vg, left, iy + 94.0f + line * line_h, ui::font::detail(),
                         overview_color,
                         NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, chunk);
                rest = rest.substr(std::min(cut, rest.size()));
                if (cut == 0) break;
            }
            Box::draw(vg, x, y, width, height, style, ctx);
        }
    private:
        std::string title_, meta_, overview_;
        bool has_still_;
        SeriesGroup* sg_;
        float height_;
    };

    const std::string title = series_.title.empty()
        ? i18n::tr("media.series_detail", "剧集详情") : series_.title;
    root->addView(new SeriesHero(title, meta, overview, has_still, &series_, HERO_H));

    // ── 主操作行（在简介之后、选集之前）──
    auto* actions = new brls::Box();
    actions->setAxis(brls::Axis::ROW);
    actions->setAlignItems(brls::AlignItems::CENTER);
    actions->setWidthPercentage(100.0f);
    actions->setHeight(40.0f);
    // 负 margin 把主操作行叠放到主视觉左下角（与标题/简介共用 30 内边距）；
    // 底部留 32，让选集标题落在主视觉下方 16 处。
    actions->setMarginTop(-56.0f);
    actions->setMarginBottom(32.0f);
    actions->setPaddingLeft(30.0f);
    actions->setPaddingRight(30.0f);

    std::string play_label;
    if (series_.last_watched_idx >= 0 && series_.last_watched_idx < (int)series_.episodes.size()) {
        const int real_ep = series_.episodeOf(static_cast<size_t>(series_.last_watched_idx));
        if (real_ep > 0) {
            play_label = i18n::tr("series.resume_ep", "继续播放：第 ") +
                         std::to_string(real_ep) +
                         i18n::tr("series.total_suffix", " 集");
        } else {
            play_label = i18n::tr("series.resume_generic", "继续播放");
        }
        if (series_.last_watched_pos > 0) {
            play_label += " (" + MediaScanner::formatDuration(series_.last_watched_pos) + ")";
        }
    } else {
        play_label = i18n::tr("series.from_ep1", "从第 1 集开始播放");
    }

    play_btn_ = new ToolButton(play_label, ui::Icon::Play, 14.0f);
    play_btn_->setActive(true);
    play_btn_->registerClickAction([this](brls::View*) {
        int idx = (series_.last_watched_idx >= 0) ? series_.last_watched_idx : 0;
        playEpisode(static_cast<size_t>(idx));
        return true;
    });
    actions->addView(play_btn_);

    if (series_.last_watched_idx > 0) {
        auto* restart = new ToolButton(i18n::tr("series.from_start", "从头播放"),
                                       ui::Icon::SeekBack, 14.0f);
        restart->setMarginLeft(12.0f);
        restart->registerClickAction([this](brls::View*) {
            playEpisode(0);
            return true;
        });
        actions->addView(restart);
    }
    root->addView(actions);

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
                         [this](brls::View*) {
                             const int idx = (series_.last_watched_idx >= 0)
                                                 ? series_.last_watched_idx : 0;
                             this->playEpisode(static_cast<size_t>(idx));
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
        ThumbnailCache::getInstance().requestBatch(paths, []() {});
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

    for (size_t i = 0; i < series_.episodes.size(); ++i) {
        const auto& item = series_.episodes[i];
        const int real_ep = series_.episodeOf(i);
        const std::string ep_label = real_ep > 0
            ? (i18n::tr("series.ep_prefix", "第 ") + std::to_string(real_ep) +
               i18n::tr("series.total_suffix", " 集"))
            : i18n::tr("series.unnumbered", "未编号文件");
        const std::string ep_title = episode_title(item);
        const std::string row_title = ep_title.empty() ? ep_label
                                                       : ep_label + " · " + ep_title;

        const VideoProbe probe = probeVideo(item.path);
        const int64_t dur = item.duration > 0 ? item.duration : probe.duration_ms / 1000;
        std::string detail;
        auto add_part = [&detail](const std::string& p) {
            if (p.empty()) return;
            if (!detail.empty()) detail += " · ";
            detail += p;
        };
        if (dur > 0) add_part(MediaScanner::formatDuration(dur));
        const std::string res = probe.resolutionLabel();
        if (!res.empty()) add_part(res);
        if (!item.matched_subtitles.empty()) add_part(i18n::tr("series.has_sub", "含字幕"));

        HistoryRecord rec;
        const bool has_rec = hist.getRecord(item.path, rec);
        std::string status = i18n::tr("series.unwatched", "未播放");
        if (has_rec) {
            if (rec.completed) status = i18n::tr("common.played", "已看完");
            else if (rec.duration > 0 && rec.position > 10)
                status = i18n::tr("series.watched_prefix", "看到 ") +
                         MediaScanner::formatDuration(rec.position) +
                         (static_cast<int>(i) == series_.last_watched_idx
                              ? i18n::tr("series.continue_suffix", " · 续播") : "");
        }
        add_part(status);

        auto* cell = new MediaCell(ui::Icon::Video, row_title, detail);
        cell->setThumbnail(sceneSpecFor(item));
        cell->setIdentity(item.path);
        cell->setHeight(76.0f);
        if (has_rec) {
            if (rec.completed) {
                cell->setBadge(i18n::tr("common.played", "已看完"));
                cell->setProgress(1.0f);
            } else if (rec.duration > 0 && rec.position > 10) {
                const float ratio = static_cast<float>((double)rec.position / rec.duration);
                cell->setProgress(ratio);
                std::string badge = i18n::tr("series.watched_prefix", "看到 ") +
                                    MediaScanner::formatDuration(rec.position);
                if (static_cast<int>(i) == series_.last_watched_idx)
                    badge += i18n::tr("series.continue_suffix", " · 续播");
                cell->setBadge(badge);
            }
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
