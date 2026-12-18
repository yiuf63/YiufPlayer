// Objective-C++：macOS MediaPlayer 系统「正在播放」信息与媒体键。
//
// 非 ARC 环境：block / target token / 容器都需要显式 retain/release。
// 媒体键回调只调用 AudioPlayer 的公开控制方法；AudioPlayer 是进程级单例，
// 生命周期覆盖整个退出流程，因此回调捕获静态函数即可，不需要捕获 this。
#include <string>
#include "playback/system_media_controls.hpp"

#if defined(__APPLE__)

#import <AppKit/AppKit.h>
#import <MediaPlayer/MediaPlayer.h>
#import <Foundation/Foundation.h>

#include <cmath>
#include <borealis/core/logger.hpp>
#include "playback/audio_player.hpp"

namespace muvik {

namespace {

bool g_registered = false;
NSMutableArray* g_targets = nil;
NSMutableArray* g_commands = nil;

std::string g_last_title;
std::string g_last_artist;
std::string g_last_album;
bool g_last_playing = false;
bool g_has_last = false;
double g_last_logged_pos = -1.0;

void registerCommand(MPRemoteCommand* command, MPRemoteCommandHandlerStatus (^handler)(MPRemoteCommandEvent*)) {
    if (!command) return;
    id token = [command addTargetWithHandler:handler];
    if (token) {
        [g_targets addObject:token];
        [g_commands addObject:command];
    }
    command.enabled = YES;
}

void registerCommands() {
    if (g_registered) return;
    g_registered = true;
    g_targets = [[NSMutableArray alloc] init];
    g_commands = [[NSMutableArray alloc] init];

    MPRemoteCommandCenter* center = [MPRemoteCommandCenter sharedCommandCenter];

    registerCommand(center.playCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        (void)event;
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        AudioPlayer::getInstance().resume();
        return MPRemoteCommandHandlerStatusSuccess;
    });
    registerCommand(center.pauseCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        (void)event;
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        AudioPlayer::getInstance().pause();
        return MPRemoteCommandHandlerStatusSuccess;
    });
    registerCommand(center.togglePlayPauseCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        (void)event;
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        AudioPlayer::getInstance().togglePlayPause();
        return MPRemoteCommandHandlerStatusSuccess;
    });
    registerCommand(center.nextTrackCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        (void)event;
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        AudioPlayer::getInstance().next();
        return MPRemoteCommandHandlerStatusSuccess;
    });
    registerCommand(center.previousTrackCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        (void)event;
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        AudioPlayer::getInstance().previous();
        return MPRemoteCommandHandlerStatusSuccess;
    });
    registerCommand(center.changePlaybackPositionCommand, ^MPRemoteCommandHandlerStatus(MPRemoteCommandEvent* event) {
        if (!AudioPlayer::getInstance().isActive()) return MPRemoteCommandHandlerStatusNoActionableNowPlayingItem;
        if (![event isKindOfClass:[MPChangePlaybackPositionCommandEvent class]]) {
            return MPRemoteCommandHandlerStatusCommandFailed;
        }
        MPChangePlaybackPositionCommandEvent* posEvent = (MPChangePlaybackPositionCommandEvent*)event;
        double target = posEvent.positionTime;
        if (target < 0 || !std::isfinite(target)) return MPRemoteCommandHandlerStatusCommandFailed;
        AudioPlayer::getInstance().seekTo((int64_t)std::llround(target));
        return MPRemoteCommandHandlerStatusSuccess;
    });

    brls::Logger::info("macOS: 媒体键与正在播放信息已注册");
}

} // namespace

void SystemMediaControls::update(const std::string& title,
                                 const std::string& artist,
                                 const std::string& album,
                                 double position,
                                 double duration,
                                 bool playing) {
    @autoreleasepool {
        registerCommands();

        NSString* nsTitle = [NSString stringWithUTF8String:title.c_str()];
        if (!nsTitle || nsTitle.length == 0) nsTitle = @"Unknown track";
        NSString* nsArtist = artist.empty() ? nil : [NSString stringWithUTF8String:artist.c_str()];
        NSString* nsAlbum = album.empty() ? nil : [NSString stringWithUTF8String:album.c_str()];

        NSMutableDictionary* info = [[NSMutableDictionary alloc] init];
        [info setObject:nsTitle forKey:MPMediaItemPropertyTitle];
        if (nsArtist) [info setObject:nsArtist forKey:MPMediaItemPropertyArtist];
        if (nsAlbum) [info setObject:nsAlbum forKey:MPMediaItemPropertyAlbumTitle];
        [info setObject:@(duration > 0 ? duration : 0.0)
                 forKey:MPMediaItemPropertyPlaybackDuration];
        [info setObject:@(position > 0 ? position : 0.0)
                 forKey:MPNowPlayingInfoPropertyElapsedPlaybackTime];
        [info setObject:@(playing ? 1.0 : 0.0)
                 forKey:MPNowPlayingInfoPropertyPlaybackRate];
        [info setObject:@(1.0)
                 forKey:MPNowPlayingInfoPropertyDefaultPlaybackRate];

        MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
        center.nowPlayingInfo = info;
        center.playbackState = playing ? MPNowPlayingPlaybackStatePlaying
                                       : MPNowPlayingPlaybackStatePaused;

        if (!g_has_last || g_last_title != title || g_last_artist != artist ||
            g_last_album != album || g_last_playing != playing) {
            g_has_last = true;
            g_last_title = title;
            g_last_artist = artist;
            g_last_album = album;
            g_last_playing = playing;
            g_last_logged_pos = position;
            brls::Logger::info(
                "macOS: NowPlaying 已发布: title={} artist={} album={} playing={}",
                title, artist, album, playing ? "是" : "否");
        } else if (std::fabs(position - g_last_logged_pos) >= 5.0) {
            g_last_logged_pos = position;
            brls::Logger::debug("macOS: NowPlaying 进度更新: {:.0f}s / {:.0f}s",
                                position, duration);
        }

        [info release];
    }
}

void SystemMediaControls::clear() {
    @autoreleasepool {
        MPNowPlayingInfoCenter* center = [MPNowPlayingInfoCenter defaultCenter];
        center.nowPlayingInfo = nil;
        center.playbackState = MPNowPlayingPlaybackStateStopped;
        if (g_has_last) {
            g_has_last = false;
            g_last_title.clear();
            g_last_artist.clear();
            g_last_album.clear();
            g_last_playing = false;
            brls::Logger::info("macOS: NowPlaying 已清空");
        }
    }
}

void SystemMediaControls::shutdown() {
    @autoreleasepool {
        clear();
        if (g_commands && g_targets) {
            for (NSUInteger i = 0; i < [g_commands count] && i < [g_targets count]; ++i) {
                MPRemoteCommand* cmd = [g_commands objectAtIndex:i];
                id token = [g_targets objectAtIndex:i];
                [cmd removeTarget:token];
            }
        }
        if (g_targets) {
            [g_targets release];
            g_targets = nil;
        }
        if (g_commands) {
            [g_commands release];
            g_commands = nil;
        }
        g_registered = false;
    }
}

bool SystemMediaControls::available() { return true; }

} // namespace muvik

#else

namespace muvik {
void SystemMediaControls::update(const std::string&, const std::string&,
                                 const std::string&, double, double, bool) {}
void SystemMediaControls::clear() {}
void SystemMediaControls::shutdown() {}
bool SystemMediaControls::available() { return false; }
} // namespace muvik

#endif
