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
    root->setPadding(16.0f, 28.0f, 16.0f, 28.0f);

    // ── 顶部 Hero：全宽剧照 + 左侧渐变 scrim + 剧名/信息/操作 ──
    //
    // 旧版是一列普通 Label（剧名、标签、简介、一个按钮），页面上半部分
    // 空荡且没有任何视觉主体，像未完成的设置页。新版按「流媒体详情页」
    // 重做：代表集（上次那集/第 1 集）的真实帧作背景（没有帧时用占位），
    // 左侧压暗保证文字可读，右侧露出画面；下方保留清晰的剧集列表。
    constexpr float HERO_H = 300.0f;
    const bool has_still = !series_.episodes.empty() &&
        ui::sceneImageFileExists(sceneSpecFor(series_.representativeItem()).thumb_path);
    // 抽帧还没完成时主动排队（重建列表等回调不会刷新 hero，直接重绘整个页面
    // 代价太大；这里只请求，下一次进入该页面即带图）。
    if (!series_.episodes.empty() && ThumbnailCache::getInstance().enabled()) {
        const auto& rep = series_.representativeItem();
        if (!has_still && !ThumbnailCache::getInstance().has(rep.path)) {
            // 回调不捕获 this：Activity 可能已销毁（AGENTS 陷阱 3）。
            ThumbnailCache::getInstance().requestBatch({rep.path}, []() {});
        }
    }

    class SeriesHero : public brls::Box {
    public:
        SeriesHero(SeriesGroup& sg, float height) : sg_(sg), height_(height) {
            this->setHeight(height_);
            this->setWidthPercentage(100.0f);
            this->setFocusable(false);
        }
        void draw(NVGcontext* vg, float x, float y, float width, float height,
                  brls::Style style, brls::FrameContext* ctx) override {
            (void)style; (void)ctx;
            const auto& pal = ui::palette();
            const float h = height_;
            const float r = ui::radius::lg;
            const float ix = x + 8.0f, iy = y + 4.0f, iw = width - 16.0f, ih = h - 8.0f;

            // 背景：代表集真实帧（无图时由 drawScene 画占位）
            if (!sg_.episodes.empty()) {
                ui::SceneSpec spec = sceneSpecFor(sg_.representativeItem());
                ui::drawScene(vg, ix, iy, iw, ih, r, r, r, r, spec);
            } else {
                ui::fillRoundRect(vg, ix, iy, iw, ih, r, pal.surface);
            }
            // 左侧/底部渐变压暗（两段叠加，避免硬边）
            {
                NVGpaint side = nvgLinearGradient(vg, ix, iy, ix + iw * 0.74f, iy,
                                                  nvgRGBAf(0, 0, 0, 0.82f),
                                                  nvgRGBAf(0, 0, 0, 0.0f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, ix, iy, iw, ih, r);
                nvgFillPaint(vg, side);
                nvgFill(vg);
                NVGpaint bottom = nvgLinearGradient(vg, ix, iy + ih * 0.42f, ix, iy + ih,
                                                    nvgRGBAf(0, 0, 0, 0.0f),
                                                    nvgRGBAf(0, 0, 0, 0.72f));
                nvgBeginPath(vg);
                nvgRoundedRect(vg, ix, iy, iw, ih, r);
                nvgFillPaint(vg, bottom);
                nvgFill(vg);
            }
            ui::strokeRoundRect(vg, ix, iy, iw, ih, r, ui::rgba(pal.outline, 0.55f), 1.0f);

            const float left = ix + 26.0f;
            const float max_w = iw - 52.0f;

            // 顶部：返回按钮提示（可选择行）；标题区放左下
            const float title_size = ui::font::display() * 1.35f;
            const float title_y = iy + ih - 92.0f;
            std::string title = sg_.title.empty() ? i18n::tr("media.series_detail", "剧集详情") : sg_.title;
            ui::textClipped(vg, left, title_y, title_size, ui::hex(0xFFFFFF),
                            NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, title, max_w * 0.72f,
                            ui::Weight::Strong);

            // 元信息行：年份 · 类型 · ★ 评分 · 共 N 集
            std::string meta;
            if (!sg_.release_date.empty()) meta += sg_.release_date.substr(0, 4);
            if (!sg_.genres.empty()) {
                if (!meta.empty()) meta += "  ·  ";
                meta += sg_.genres;
            }
            if (sg_.rating > 0.0) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "  ·  ★ %.1f", sg_.rating);
                meta += buf;
            }
            if (!meta.empty()) meta += "  ·  ";
            meta += i18n::tr("series.total_prefix", "共 ") +
                    std::to_string(sg_.episodes.size()) + i18n::tr("series.total_suffix", " 集");
            // 元信息必须始终可见（旧版在无年份/类型/评分时整行消失，只剩
            // 一个孤零零的「共 3 集」；现在总集数内联到同一行）。
            ui::textClipped(vg, left, title_y - 34.0f, ui::font::detail(),
                            ui::rgba(pal.text, 0.88f),
                            NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, meta, max_w * 0.8f);

            // 集数进度 chip：已看完数 / 总集数
            if (sg_.completed_count > 0 || sg_.last_watched_idx >= 0) {
                char buf[64];
                if (sg_.last_watched_idx >= 0) {
                    const int real_ep = sg_.episodeOf(static_cast<size_t>(sg_.last_watched_idx));
                    const int ep = real_ep > 0 ? real_ep : sg_.last_watched_idx + 1;
                    std::snprintf(buf, sizeof(buf), "%s %d",
                                  i18n::tr("series.watched_prefix", "看到 ").c_str(), ep);
                } else {
                    std::snprintf(buf, sizeof(buf), "%d / %zu", sg_.completed_count,
                                  sg_.episodes.size());
                }
                const std::string chip = buf;
                const float cw = ui::textWidth(vg, ui::font::caption(), chip) + 22.0f;
                const float cx = left + max_w * 0.72f - cw;
                ui::fillRoundRect(vg, cx, title_y - 52.0f, cw, 26.0f, 13.0f,
                                  ui::rgba(ui::hex(0x000000), 0.5f));
                ui::strokeRoundRect(vg, cx, title_y - 52.0f, cw, 26.0f, 13.0f,
                                    ui::rgba(pal.text, 0.2f), 1.0f);
                ui::text(vg, cx + cw * 0.5f, title_y - 39.0f, ui::font::caption(),
                         ui::rgba(pal.text, 0.95f), NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE, chip);
            }

            // 简介：最多两行（nanoVG 无自动折行，按宽度显式截断到 2 行）
            if (!sg_.overview.empty()) {
                const float desc_max = iw * 0.56f;
                const float line_h = 20.0f;
                // 简化的按字符宽度折行（中文按字宽，ASCII 按实测）
                std::string rest = sg_.overview;
                for (int line = 0; line < 2 && !rest.empty(); ++line) {
                    nvgFontFaceId(vg, brls::Application::getDefaultFont());
                    nvgFontSize(vg, ui::font::caption());
                    // 用 ui::ellipsize 不可见；逐字符裁到宽度
                    size_t cut = 0;
                    std::string chunk;
                    for (size_t i = 0; i < rest.size();) {
                        unsigned char c = static_cast<unsigned char>(rest[i]);
                        size_t len = (c < 0x80) ? 1 : ((c >> 5) == 0x6) ? 2 : ((c >> 4) == 0xE) ? 3 : 4;
                        std::string trial = chunk + rest.substr(i, len);
                        if (ui::textWidth(vg, ui::font::caption(), trial) > desc_max) break;
                        chunk = trial;
                        i += len;
                        cut = i;
                    }
                    if (line == 1 && cut < rest.size() && !chunk.empty()) {
                        // 第二行末尾补省略号（去掉最后一个字符给省略号让位）
                        std::string trimmed = chunk;
                        if (!trimmed.empty()) {
                            // 回退一个 UTF-8 码点
                            size_t q = trimmed.size() - 1;
                            while (q > 0 && (static_cast<unsigned char>(trimmed[q]) & 0xC0) == 0x80) --q;
                            trimmed.erase(q);
                        }
                        chunk = ui::ellipsize(vg, ui::font::caption(), trimmed + "…", desc_max);
                    }
                    if (chunk.empty()) break;
                    ui::text(vg, left, iy + 78.0f + line * line_h, ui::font::caption(),
                             ui::rgba(pal.text, 0.82f),
                             NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, chunk);
                    rest = rest.substr(std::min(cut, rest.size()));
                    if (cut == 0) break;
                }
            }

            // 剧集页的操作按钮由外层 ToolButton 承载；背景层不再画。
            Box::draw(vg, x, y, width, height, style, ctx);
        }
    private:
        SeriesGroup& sg_;
        float height_;
    };

    auto* hero_panel = new SeriesHero(series_, HERO_H);
    root->addView(hero_panel);

    // 叠在 hero 上的操作区（返回 / 标题 / 继续播放）—— 文字与背景都自绘，
    // 只有按钮是真实可聚焦控件，绝对定位到 hero 左下角。
    auto* actions = new brls::Box();
    actions->setAxis(brls::Axis::ROW);
    actions->setAlignItems(brls::AlignItems::CENTER);
    actions->setWidthPercentage(100.0f);
    actions->setHeight(64.0f);
    actions->setMarginTop(-84.0f);
    actions->setMarginBottom(18.0f);
    actions->setPaddingLeft(34.0f);
    actions->setPaddingRight(34.0f);

    std::string play_label;
    if (series_.last_watched_idx >= 0 && series_.last_watched_idx < (int)series_.episodes.size()) {
        const int real_ep = series_.episodeOf(static_cast<size_t>(series_.last_watched_idx));
        const int shown_ep = (real_ep > 0) ? real_ep : (series_.last_watched_idx + 1);
        play_label = i18n::tr("series.resume_ep", "继续播放：第 ") + std::to_string(shown_ep) + i18n::tr("series.total_suffix", " 集");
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
    root->addView(actions);

    // ── 剧集列表标题 ──
    {
        auto* sec = new SectionHeader(i18n::tr("series.episodes_title", "选集") + " · " +
                                      std::to_string(series_.episodes.size()));
        root->addView(sec);
    }

    // ── 选集列表区域 ──
    auto* scroller = new brls::ScrollingFrame();
    scroller->setGrow(1.0f);
    scroller->setWidthPercentage(100.0f);
    scroller->setMarginRight(20.0f);
    styleScrollingFrame(scroller);

    episode_list_ = new brls::Box();
    episode_list_->setAxis(brls::Axis::COLUMN);
    episode_list_->setWidthPercentage(100.0f);

    refreshEpisodeList();

    scroller->setContentView(episode_list_);
    root->addView(scroller);

    // 注册返回动作至容器节点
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

    // **给播放按钮配手柄快捷键。**
    //
    // 之前这个页面只有「返回」一个动作，底部提示栏就是孤零零的
    //「返回 / OK」。播放按钮只能用触摸点 —— 而这是掌机，用户八成
    // 在用手柄，找不到「怎么开始看」。
    //
    // 用 X 键而不是 A/START：A 要留给列表项的「打开某一集」，
    // START 在很多页是菜单键。X 在各页面里习惯作「附加动作」。
    root->registerAction(i18n::tr("series.play_from_start", "播放"),
                         brls::ControllerButton::BUTTON_X,
                         [this](brls::View*) {
                             // 与点击播放按钮完全同一条路径：
                             // 有观看记录就从上次那集继续，否则第一集。
                             const int idx = (series_.last_watched_idx >= 0)
                                                 ? series_.last_watched_idx : 0;
                             this->playEpisode(static_cast<size_t>(idx));
                             return true;
                         });

    frame_ = new brls::AppletFrame(root);
    // 顶栏补上时间 / 电量：掌机上这些信息不该因为进了二级页就消失。
    view::attachStatusStrip(frame_);
    frame_->setTitle(series_.title.empty() ? i18n::tr("media.series_detail", "剧集详情") : series_.title);
    frame_->setIcon(BRLS_ASSET("icon/icon.png"));

    NowPlayingBar::install(frame_);

    // 测试钩子：MUVIK_SERIES_PLAY=1 —— 打开后模拟按 X 键（播放）。
    //
    // 剧集页的「播放 / 继续播放」按钮此前只验证过「页面能打开、进度徽标
    // 随历史变化」，**没验证过按 X 真能进播放页**（第 231 轮）。
    // 走真实动作注册（`Application::handleAction`），不是直接调 playEpisode。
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

    for (size_t i = 0; i < series_.episodes.size(); ++i) {
        const auto& item = series_.episodes[i];

        std::string detail = MediaScanner::formatFileSize(item.size);
        if (!item.matched_subtitles.empty()) {
            detail += i18n::tr("series.has_sub", " · 含字幕");
        }
        const int real_ep = series_.episodeOf(i);
        const int ep_no = (real_ep > 0) ? real_ep : static_cast<int>(i + 1);
        // 每集用真实画面作缩略图（与媒体库列表一致）；标题用 prettified 名。
        auto* cell = new MediaCell(ui::Icon::Video,
                                   i18n::tr("series.ep_prefix", "第 ") + std::to_string(ep_no) +
                                       i18n::tr("series.total_suffix", " 集"),
                                   item.prettyDisplayTitle() + " · " + detail);
        cell->setThumbnail(sceneSpecFor(item));
        cell->setIdentity(item.path);
        cell->setHeight(76.0f);

        HistoryRecord rec;
        if (hist.getRecord(item.path, rec)) {
            if (rec.completed) {
                cell->setBadge(i18n::tr("common.played", "已看完"));
                cell->setProgress(1.0f);
            } else if (rec.duration > 0 && rec.position > 10) {
                float ratio = static_cast<float>((double)rec.position / rec.duration);
                cell->setProgress(ratio);
                std::string badge_str = i18n::tr("series.watched_prefix", "看到 ") + MediaScanner::formatDuration(rec.position);
                if (static_cast<int>(i) == series_.last_watched_idx) {
                    badge_str += i18n::tr("series.continue_suffix", " · 续播");
                }
                cell->setBadge(badge_str);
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
