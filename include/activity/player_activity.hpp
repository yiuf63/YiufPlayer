#pragma once

#include "utils/task_cancel.hpp"

#include <atomic>
#include <memory>
#include <vector>
#include <borealis.hpp>
#include "view/mpv_player.hpp"
#include "model/media_item.hpp"
#include <vector>
#include <memory>
#include <atomic>
#include <string>
#include <map>

namespace muvik {

class PlayerActivity : public brls::Activity {
public:
    PlayerActivity(const std::vector<MediaItem>& playlist, size_t initial_index);
    ~PlayerActivity() override;

    void setStreamHeaders(const std::map<std::string, std::string>& headers) {
        stream_headers_ = headers;
    }

    brls::View* createContentView() override;
    void onContentAvailable() override;

    // WebPortal / 自动化读取当前视频播放器状态（仅在主线程调用）。
    MPVPlayerView* getPlayerView() const { return player_view_; }

private:
    void playCurrentIndex();
    void showPlaylistDialog();
    void showPlayerMoreDialog();

    std::vector<MediaItem> playlist_;
    size_t current_index_ = 0;
    MPVPlayerView* player_view_ = nullptr;
    std::map<std::string, std::string> stream_headers_;
    // 进入视频播放页时若后台正在放音乐，先暂停并在离场时恢复。
    // 记录的是当时曲目路径：期间用户若切了歌就不该恢复旧曲。
    std::string paused_audio_path_;
    bool paused_audio_by_video_ = false;
    std::vector<std::shared_ptr<std::atomic<bool>>> alive_flags_;
    // 页面持有的后台任务取消组：析构时自动取消所有长任务
    TaskGroup tasks_;
};

} // namespace muvik
