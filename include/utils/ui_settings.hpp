#pragma once

#include <string>

namespace muvik {

// ui_settings.dat 的统一读写。
//
// ## 为什么要统一
//
// 这个文件是「每行 key=value」的简单格式，`FontScale` 已经在用。
// 字幕样式、播放偏好等设置还会往里加 —— 如果每个类各自
// 「读整个文件 → 改自己那一行 → 覆写」，两个类先后保存时会互相抹掉：
//
//     FontScale.save()     读{a}        写{a, font_scale}
//     SubtitleStyle.save() 读{a, font}  写{a, font, sub_style}   ← 此时没问题
//     但若顺序反过来，或并发，就会丢键
//
// 抽成统一的 KV 存储后，写入只经过一个地方。
// 单例 + 互斥锁，避免多线程（UI 线程与保存线程）同时写。
class UISettings {
public:
    static UISettings& instance();

    // 读字符串；不存在时返回 default_value。
    std::string get(const std::string& key, const std::string& default_value = "");

    // 写一个键并立即落盘（保留文件里其它键）。
    void set(const std::string& key, const std::string& value);

    // 便捷封装
    int getInt(const std::string& key, int default_value);
    void setInt(const std::string& key, int value);
    float getFloat(const std::string& key, float default_value);
    void setFloat(const std::string& key, float value);
    bool getBool(const std::string& key, bool default_value);
    void setBool(const std::string& key, bool value);

    // 文件路径（测试可覆盖）。默认 ~/.config/yiufplayer/ui_settings.dat
    static std::string filePath();

private:
    UISettings() = default;
    // 把内存里的表写回文件（调用方需已持锁）
    void flushLocked();
};

} // namespace muvik
