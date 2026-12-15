#include "utils/ui_settings.hpp"
#include "utils/i18n.hpp"
#include "utils/font_scale.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#include "ui/design.hpp"
#include "utils/app_paths.hpp"

namespace muvik {

namespace {

// 配置文件的键。「key=value」逐行，与项目其它设置文件一致。
constexpr const char* kKey = "font_scale";

} // namespace

std::vector<FontScale::Option> FontScale::options() {
    // 三档的取值不是「小中大」的直觉值，而是按实际受限条件定的：
    //   0.85 —— 下限。caption 12.5 × 0.85 ≈ 10.6，再小在 640×360 下糊成一团。
    //   1.00 —— 标准，设计基准。
    //   1.20 —— 上限。再大则列表一行放不下两个中文词，卡片标题全部截断，
    //           扫描目录的完整路径也会被省略号吃掉。
    // **label / desc 必须走 i18n。**
    //
    // 这两个字段直接显示在设置页的「界面字号」一行里
    // （`界面字号：标准` + 副标题）。写死中文时，英文界面会变成
    //     Interface text size: 标准
    // —— 中英混排。本轮就是抓英文截图才发现的。
    //
    // **不能加 static**：i18n 结果会冻结在首次调用的语言上，
    // 切语言后设置页仍是旧语言（第 249 轮又踩一次）。
    return {
        {0.85f, "small",
         i18n::tr("font_scale.small", "紧凑"),
         i18n::tr("font_scale.small_desc", "小屏 / 远距离，一屏多放几项")},
        {1.00f, "normal",
         i18n::tr("font_scale.normal", "标准"),
         i18n::tr("font_scale.normal_desc", "默认，按 40cm 握持距离设计")},
        {1.20f, "large",
         i18n::tr("font_scale.large", "大字"),
         i18n::tr("font_scale.large_desc", "近距 / 视力不便，优先看清文字")},
    };
}

std::string FontScale::filePath() {
    return AppPaths::configFile("ui_settings.dat");
}

float FontScale::resolve() {
    float scale = 1.0f;   // 默认标准

    // 走统一的 UISettings（与字幕样式共用 ui_settings.dat）。
    // 存的是**稳定 key**（"normal" 等），不是下标 ——
    // 将来增删档位时下标会指向别的档。
    const std::string val = UISettings::instance().get(kKey);
    if (!val.empty()) {
        for (const auto& o : options()) {
            if (val == o.key) { scale = o.scale; break; }
        }
    }

    // 环境变量优先（测试与调试用）。
    if (const char* env = std::getenv("MUVIK_FONT_SCALE")) {
        const float v = static_cast<float>(std::atof(env));
        if (v >= 0.5f && v <= 2.0f) scale = v;
    }

    ui::font::setScale(scale);
    return ui::font::scale();
}

float FontScale::current() {
    return ui::font::scale();
}

void FontScale::set(float scale, bool persist) {
    ui::font::setScale(scale);
    if (persist) save();
}

void FontScale::cycle() {
    const auto& opts = options();
    size_t idx = currentIndex();
    idx = (idx + 1) % opts.size();
    // **必须 persist=true。**
    //
    // 原来调的是 `set(scale)`，默认 persist=false —— 于是
    // save() 虽然写好了，却**从来没有被调用过**：
    // 用户改了界面字号，重启就回到默认。
    //
    // 这是「写了保存函数但没人调」的典型：代码读起来像是支持的，
    // 实际功能是断的（本轮实测确认）。
    set(opts[idx].scale, /*persist=*/true);
}

void FontScale::save() {
    // 只写这一个键。UISettings 内部会读-改-写整个文件，
    // 不会抹掉别的键（字幕样式等）。
    const auto& opts = options();
    UISettings::instance().set(kKey, opts[currentIndex()].key);
}

size_t FontScale::currentIndex() {
    const auto& opts = options();
    const float cur = current();
    size_t best = 0;
    float bestDiff = std::abs(opts[0].scale - cur);
    for (size_t i = 1; i < opts.size(); ++i) {
        const float d = std::abs(opts[i].scale - cur);
        if (d < bestDiff) { bestDiff = d; best = i; }
    }
    return best;
}

} // namespace muvik
