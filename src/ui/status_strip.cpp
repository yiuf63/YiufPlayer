#include "ui/status_strip.hpp"

#include "ui/design.hpp"

#include <borealis.hpp>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <string>

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/ps/IOPowerSources.h>
#include <IOKit/ps/IOPSKeys.h>
#endif
#include <cstdio>
#include <ctime>

namespace muvik::ui {

namespace {

// 状态刷新间隔。
//
// 为什么需要限速：这一层在每帧的 draw() 里被调用。
// 电量读取在 Linux 上要走 /sys/class/power_supply（sysfs，还好），
// 但 WiFi 判断要起子进程 —— 每帧一次会直接把帧率打死。
// 秒级刷新对「看时间/看电量」完全够用。
constexpr auto kRefreshInterval = std::chrono::seconds(1);

struct CachedStatus {
    StatusInfo info;
    std::chrono::steady_clock::time_point last{};
    bool valid = false;
};

CachedStatus g_cache;

// 读取电量百分比与是否充电。
//
// 优先用 borealis 的 getBatteryLevel()：它已经按平台封装好了
//（macOS 走 IOKit、Linux 走 sysfs、Android 走 JNI）。
// 失败时返回 -1，UI 就不画电量 —— 不要显示假的 0%。
int readBattery(bool& charging) {
    charging = false;

#if defined(__APPLE__)
    // **不能**用 borealis 的 getBatteryLevel()。
    //
    // 它的 macOS 实现是 `darwin_get_powerstate() & 0x7F` ——
    // 取的是 IOKit 的电源状态位组合，不是电量百分比。
    // 实测在本机返回 0，被当成「有电池但 0%」或「无电池」，
    // 电量图标直接不显示（本项目就因此踩过一次）。
    //
    // 直接查 IOPSCopyPowerSourcesInfo 取百分比。
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    if (!info) return -1;
    CFArrayRef sources = IOPSCopyPowerSourcesList(info);
    int result = -1;
    if (sources) {
        for (CFIndex i = 0; i < CFArrayGetCount(sources); ++i) {
            CFTypeRef ps = CFArrayGetValueAtIndex(sources, i);
            CFDictionaryRef desc = IOPSGetPowerSourceDescription(info, ps);
            if (!desc) continue;
            CFNumberRef cur = (CFNumberRef)CFDictionaryGetValue(
                desc, CFSTR(kIOPSCurrentCapacityKey));
            CFNumberRef chg = (CFNumberRef)CFDictionaryGetValue(
                desc, CFSTR(kIOPSIsChargingKey));
            int cur_val = 0;
            if (cur && CFNumberGetValue(cur, kCFNumberIntType, &cur_val)) {
                result = cur_val;
            }
            if (chg) {
                CFBooleanRef b = (CFBooleanRef)chg;
                charging = CFBooleanGetValue(b);
            }
            if (result >= 0) break;
        }
        CFRelease(sources);
    }
    CFRelease(info);
    return (result >= 0 && result <= 100) ? result : -1;
#else
    // Linux：borealis 的 desktop 实现直接 `return 100`（硬编码），
    // 同样不可用。读 sysfs 拿真实值。
    for (const char* name : {"BAT0", "BAT1", "bat0"}) {
        const std::string base = std::string("/sys/class/power_supply/") + name + "/";
        std::ifstream cap(base + "capacity");
        if (cap.is_open()) {
            int v = -1;
            cap >> v;
            if (v >= 0 && v <= 100) {
                std::ifstream st(base + "status");
                std::string s;
                st >> s;
                charging = (s == "Charging");
                return v;
            }
        }
    }
    auto* platform = brls::Application::getPlatform();
    if (!platform) return -1;
    const int level = platform->getBatteryLevel();
    return (level >= 0 && level <= 100) ? level : -1;
#endif
}

} // namespace

StatusInfo sampleStatus() {
    const auto now = std::chrono::steady_clock::now();
    if (g_cache.valid && (now - g_cache.last) < kRefreshInterval) {
        return g_cache.info;
    }

    StatusInfo info;

    // 时间：本地时区 HH:MM
    const std::time_t t = std::time(nullptr);
    std::tm tm_buf{};
#if defined(_WIN32)
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min);
    info.clock = buf;

    bool charging = false;
    info.battery_percent = readBattery(charging);
    info.charging = charging;

    // Wi-Fi 信号。只有平台确实能报时才设值。
    if (auto* platform = brls::Application::getPlatform()) {
        if (platform->canShowWirelessLevel()) {
            const int lv = platform->getWirelessLevel();
            // 0 在多数桌面平台是「没实现」的返回值，不是真实信号。
            // 只在 >0 时显示。
            if (lv > 0) info.wifi_level = std::min(lv, 3);
        }
    }

    g_cache.info = info;
    g_cache.last = now;
    g_cache.valid = true;
    return info;
}

void drawStatusStrip(void* vg_raw, float right_x, float y, float height,
                     const StatusInfo& info) {
    auto* vg = static_cast<NVGcontext*>(vg_raw);
    if (!vg) return;

    const auto& pal = palette();
    const float cy = y + height * 0.5f;
    float x = right_x;

    // 从右往左排：电量 → 时间
    //
    // 无电池（台式机 / 插电的掌机底座）时画一个电源插头符号，
    // 而不是**什么都不画**。
    // 什么都不画会让顶栏右侧空一块，用户会以为状态栏坏了；
    // 画出来至少传达「当前是外接供电」。
    if (info.battery_percent < 0) {
        // 交流供电符号：一个圆形插孔 + 两根引线。
        //
        // 第一版画的是「矩形 + 两个插脚」，在 26px 大小下与电池图标
        // 几乎无法区分（实测隔着屏幕看不出区别），等于没传达信息。
        // 改成插头的俯视简笔：圆 + 两根短线，形状差异足够大。
        // 用一个「闪电 + 底座」的插电符号，而不是画插头轮廓。
        //
        // 上一版画圆 + 两根短引线，在 26px 大小下被读成「一个圆圈和一个小点」
        //（实测抓帧确认），完全看不出是插头。
        // 小尺寸图标必须靠轮廓差异区分，不能靠细节。
        const float half = 8.0f;
        const float bx0 = x - half * 2.0f;
        const float cx0 = bx0 + half;
        // 闪电
        nvgBeginPath(vg);
        nvgMoveTo(vg, cx0 - 1.0f, cy - 6.0f);
        nvgLineTo(vg, cx0 - 4.0f, cy + 0.5f);
        nvgLineTo(vg, cx0 - 0.5f, cy + 0.5f);
        nvgLineTo(vg, cx0 - 2.5f, cy + 6.0f);
        nvgLineTo(vg, cx0 + 4.0f, cy - 1.5f);
        nvgLineTo(vg, cx0 + 0.5f, cy - 1.5f);
        nvgClosePath(vg);
        nvgFillColor(vg, pal.accent);
        nvgFill(vg);
        x = bx0 - 12.0f;
    } else {
        const float bw = 26.0f;
        const float bh = 13.0f;
        const float bx = x - bw;
        const float by = cy - bh * 0.5f;
        const float r = 3.0f;

        strokeRoundRect(vg, bx, by, bw, bh, r, pal.textDim, 1.4f);
        // 电池正极
        fillRoundRect(vg, bx + bw + 1.0f, cy - 3.0f, 2.5f, 6.0f, 1.0f, pal.textDim);

        // 内部电量：低于 20% 用 danger 色
        const float pct = static_cast<float>(info.battery_percent) / 100.0f;
        const float inner_max = bw - 5.0f;
        const float inner_w = inner_max * pct;
        if (inner_w > 0.5f) {
            const NVGcolor fill = (info.battery_percent <= 20) ? pal.danger
                                  : (info.charging ? pal.accent : pal.textDim);
            fillRoundRect(vg, bx + 2.5f, by + 2.5f, inner_w, bh - 5.0f, 1.5f, fill);
        }

        // 百分比数字
        char pbuf[8];
        std::snprintf(pbuf, sizeof(pbuf), "%d%%", info.battery_percent);
        const float tw = textWidth(vg, font::detail(), pbuf);
        text(vg, bx - 8.0f - tw, cy, font::detail(), pal.textDim,
             NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, pbuf);
        x = bx - 8.0f - tw - 18.0f;
    }

    // Wi-Fi：三根弧线，按信号格数点亮
    if (info.wifi_level >= 0) {
        const float r = 11.0f;
        const float wx = x - r - 14.0f;
        const float wy = cy + 4.0f;
        // 从内到外三层弧，对应 1/2/3 格
        for (int i = 0; i < 3; ++i) {
            const float rr = r * (0.45f + 0.28f * static_cast<float>(i));
            const bool on = (i < info.wifi_level);
            // 用弧线（nvgArc）画，角度从 200° 到 340°（朝上）
            nvgBeginPath(vg);
            nvgArc(vg, wx, wy, rr, NVG_PI * 1.15f, NVG_PI * 1.85f, NVG_CW);
            nvgStrokeColor(vg, on ? pal.text : ui::rgba(pal.textMute, 0.35f));
            nvgStrokeWidth(vg, 2.0f);
            nvgStroke(vg);
        }
        x = wx - r - 16.0f;
    }

    // 时间（设计稿放在右上角，与 Wi-Fi/电量成组）。
    //
    // 历史：第一版顶栏画了时间，但当时底栏也在画（%H:%M:%S），
    // 同一屏出现两个时间，于是这里被去掉。现在底栏的 time Label
    // 已经在 FileBrowserActivity 里隐藏，顶栏接管显示。
    if (!info.clock.empty()) {
        const float tw = textWidth(vg, font::detail(), info.clock);
        text(vg, x - tw, cy, font::detail(), pal.text,
             NVG_ALIGN_LEFT | NVG_ALIGN_MIDDLE, info.clock);
        x -= tw + 16.0f;
    }
}

} // namespace muvik::ui
