// 非 macOS 平台的 SystemMediaControls 空实现。
//
// 与 background_playback_stub.cpp 的原因相同：.mm 只在 APPLE 下被 CMake
// 收集，而 audio_player.cpp 无条件调用这些静态方法。Linux / SteamOS /
// Android 也还没有接入系统媒体键，空实现保证链接通过且行为明确。
#include <string>
#include "playback/system_media_controls.hpp"

#if !defined(__APPLE__)

namespace muvik {

void SystemMediaControls::update(const std::string&, const std::string&,
                                 const std::string&, double, double, bool) {}
void SystemMediaControls::clear() {}
void SystemMediaControls::shutdown() {}
bool SystemMediaControls::available() { return false; }

} // namespace muvik

#endif
