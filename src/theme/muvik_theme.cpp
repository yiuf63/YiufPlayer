// Muvik 自有主题与主题扩展引擎。
//
// 设计说明：
//   1. 内置提供「深色」「OLED 真黑」「浅色」三种官方基准主题；
//   2. 支持加载本地自定义主题 (~/.config/muvik/themes) 与 Steam 创意工坊已订阅主题 (workshop/content/3290940)；
//   3. 主题包采用声明式的 theme.json 格式定义 Palette 色板，全面赋能创作者社区；
//   4. 切换主题时，同时更新 ui::palette() 与 borealis 内部 Theme，界面即时平滑重绘无需重启。

#include "theme/muvik_theme.hpp"

#ifndef TESTING_WITHOUT_BOREALIS
#include <borealis/core/application.hpp>
#include <borealis/core/style.hpp>
#include <borealis/core/theme.hpp>
#endif

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

#include "utils/app_paths.hpp"
#include "utils/resource_locator.hpp"
#include "utils/i18n.hpp"

namespace muvik {

DisabledColors deriveDisabledColors(const ui::Palette& p) {
    const bool is_dark = (p.bg.r < 0.5f);
    DisabledColors out;
    // 禁用文字：固定角色色（深 #596674 / 浅 #91A0AC），保证三套主题语义一致。
    out.text   = p.textDisabled;
    // 禁用底色：从二级表面向背景靠。浅色主题靠得更多（0.55），
    // 否则浅底上的「稍深一点的面」看起来像一块脏斑。
    out.fill   = ui::mix(p.surfaceRaised, p.bg, is_dark ? 0.30f : 0.55f);
    // 禁用描边：介于两者之间，给按钮留一圈轮廓
    out.border = ui::mix(p.outline, p.bg, 0.25f);
    return out;
}

namespace {

bool applied = false;
std::vector<std::function<void(const ThemeItem&)>> g_theme_listeners;

#ifndef TESTING_WITHOUT_BOREALIS
void set(brls::Theme& t, const char* key, NVGcolor c) {
    t.addColor(key, c);
}

void applyPaletteTo(brls::Theme& t, const ui::Palette& p) {
    // ── 禁用态（disabled）必须按主题推导，不能写死深色 ──
    //
    // 这里原先有 8 个硬编码的深灰（0x3A3D43 / 0x24262B / 0x606368 ...）。
    // 它们是照着深色主题选的：深灰字压在深灰底上，对比度刚好够看。
    // 但浅色主题的底是 0xF2F1ED 这种亮米色 —— 深灰**文字**仍然读得清，
    // 而深灰**底色**（0x24262B）在浅色界面上会变成一块突兀的黑斑，
    // 压在上面的深灰字（0x606368）对比度只剩约 1.9:1，基本看不出轮廓。
    //
    // 修法：禁用态一律从调色板推导。
    //   · 深色：在 text 与 bg 之间取偏 bg 的一段 → 灰暗但不消失
    //   · 浅色：同一公式方向相反 → 得到浅灰而不是黑块
    // 三套主题（深 / OLED / 浅）各自得到合理的灰阶，无需分别调参。
    const bool is_dark = (p.bg.r < 0.5f);
    const DisabledColors dc = deriveDisabledColors(p);
    const NVGcolor text_disabled   = dc.text;
    const NVGcolor fill_disabled   = dc.fill;
    const NVGcolor border_disabled = dc.border;

    set(t, "brls/background", p.bg);
    set(t, "brls/clear",      p.bg);

    // 隐藏顶栏/底栏的分割线。
    //
    // 这两条线由 BottomBar 的 lineColor 属性控制，取的是
    // brls/applet_frame/separator 主题色。本项目此前没定义它，
    // 于是用了 borealis 默认的白色 —— 视觉评审的反馈是
    //「底部有一条贯穿全屏的亮白色粗分割线，把界面死死框住，
    //  像传统机顶盒」。
    //
    // 设计稿里没有这两条线：顶栏与内容靠留白分隔，底栏悬浮在画面上。
    // 把它们设成与背景同色即可隐形，不需要改外部库。
    set(t, "brls/applet_frame/separator", p.bg);
    set(t, "brls/text",       p.text);
    set(t, "brls/text_disabled", text_disabled);
    set(t, "brls/backdrop",   nvgRGBA(0, 0, 0, 173));  // rgba(0,0,0,0.68)
    set(t, "brls/accent",     p.accent);

    set(t, "brls/click_pulse", ui::rgba(p.accent, 0.15f));
    // 焦点背景色必须是**不透明**的：borealis 的 View::drawHighlight() 用的是
    // highlightAlpha（0→1 动画值）覆盖颜色自身的 alpha（view.cpp:590）。
    // 旧值 ui::rgba(accent, 0.19) 实际以 alpha=1 画出 → 对话框按钮/菜单项
    // 聚焦时整块变成刺眼的纯强调色（截图里那条满宽亮蓝「返回」就是这么来的）。
    // 改为主文字色（深色主题＝近白胶囊 + 深色字，浅色主题＝强调色胶囊），
    // 与顶部当前标签的视觉语言一致。
    const bool dark_theme = (p.bg.r < 0.5f);
    set(t, "brls/highlight/background", dark_theme ? p.text : p.accent);
    set(t, "brls/highlight/text", dark_theme ? p.accentInk : p.accentInk);
    set(t, "brls/highlight/color1", p.accent);
    set(t, "brls/highlight/color2", p.outlineStrong);
    // 对话框面板：抬升表面 + 主文字色；旧版用页面底色，面板与遮罩糊在一起。
    set(t, "brls/dialog/background", p.surfaceRaised);
    set(t, "brls/dialog/border", p.outline);

    set(t, "brls/sidebar/background",  p.surface);
    set(t, "brls/sidebar/active_item", is_dark ? nvgRGB(255, 255, 255) : p.accent);
    set(t, "brls/sidebar/inactive_item", p.textDim);
    set(t, "brls/sidebar/separator",   p.outline);

    set(t, "brls/header/border",     p.outline);
    set(t, "brls/header/rectangle",  p.accent);
    set(t, "brls/header/subtitle",   p.textDim);

    // 主按钮：实心强调色 + 深色字；默认按钮：比面板亮一档（raised）。
    set(t, "brls/button/primary_enabled_background", p.accent);
    set(t, "brls/button/primary_disabled_background", fill_disabled);
    set(t, "brls/button/primary_enabled_text",  p.accentInk);
    set(t, "brls/button/primary_disabled_text", text_disabled);
    set(t, "brls/button/default_enabled_background",  p.surfaceRaised);
    set(t, "brls/button/default_disabled_background", fill_disabled);
    set(t, "brls/button/default_enabled_text",  p.text);
    set(t, "brls/button/default_disabled_text", text_disabled);
    set(t, "brls/button/highlight_enabled_text",  p.accent);
    set(t, "brls/button/highlight_disabled_text", text_disabled);
    set(t, "brls/button/enabled_border_color",  p.accent);
    set(t, "brls/button/disabled_border_color", border_disabled);

    set(t, "brls/list/listItem_value_color", p.textDim);
    set(t, "brls/spinner/bar_color", ui::rgba(p.accent, 0.43f));

    // ── 底部停靠软键盘（三层：遮罩 / 悬浮编辑条 / 悬浮键盘外壳）──
    // 设计取色来自实际评审规格：dark 面板 #182330、键 #29394A/功能 #223140、
    // 主动作 #67BCEB、焦点 #2998C7 + #62C7F2；OLED 压到 #151A1F/#202830；
    // light 面板 #F2F5F7、键 #D9E2EA、主动作 #117FB4（不整屏灰洗）。
    const bool oled_theme = dark_theme && p.bg.r < 0.01f;
    // 遮罩统一 #000000 70%（评审 P0-1）：底层页面只负责变暗，不参与文字对比。
    const NVGcolor kb_scrim = nvgRGBA(0, 0, 0, 179);
    // 编辑条与键盘外壳使用不透明表面色（仅背景遮罩保留透明度），
    // 避免底层导航胶囊/文字从编辑条内部透出。
    const NVGcolor kb_panel = oled_theme ? nvgRGB(0x14, 0x19, 0x1E)
                            : (dark_theme ? nvgRGB(0x19, 0x25, 0x33)
                                          : nvgRGB(0xF4, 0xF7, 0xFA));
    const NVGcolor kb_panel_border = oled_theme ? nvgRGB(0x2A, 0x34, 0x3D)
                                    : (dark_theme ? nvgRGB(0x30, 0x43, 0x54)
                                                  : nvgRGB(0xC3, 0xD0, 0xDC));
    const NVGcolor kb_editor_bg = kb_panel;
    const NVGcolor kb_input_bg = oled_theme ? nvgRGB(0x0B, 0x0F, 0x13)
                                : (dark_theme ? nvgRGB(0x0F, 0x18, 0x22)
                                              : nvgRGB(0xFF, 0xFF, 0xFF));
    const NVGcolor kb_text = dark_theme ? nvgRGB(0xF2, 0xF5, 0xF7)
                                        : nvgRGB(0x1B, 0x26, 0x32);
    const NVGcolor kb_text_muted = oled_theme ? nvgRGB(0x9E, 0xAD, 0xBC)
                                 : (dark_theme ? nvgRGB(0x9E, 0xAD, 0xBC)
                                               : nvgRGB(0x56, 0x66, 0x73));
    const NVGcolor kb_cursor = dark_theme ? nvgRGB(0x74, 0xC7, 0xF4)
                                          : nvgRGB(0x11, 0x7F, 0xB4);
    const NVGcolor kb_shadow = oled_theme ? nvgRGBA(0, 0, 0, 92)
                              : (dark_theme ? nvgRGBA(0, 0, 0, 71)
                                            : nvgRGBA(20, 30, 40, 46));
    const NVGcolor kb_key_fill = oled_theme ? nvgRGB(0x20, 0x28, 0x30)
                                : (dark_theme ? nvgRGB(0x24, 0x34, 0x47)
                                              : nvgRGB(0xD9, 0xE2, 0xEA));
    const NVGcolor kb_key_text = dark_theme ? nvgRGB(0xE8, 0xED, 0xF2)
                                            : nvgRGB(0x1B, 0x26, 0x32);
    const NVGcolor kb_func_fill = oled_theme ? nvgRGB(0x1B, 0x23, 0x2B)
                                 : (dark_theme ? nvgRGB(0x22, 0x31, 0x40)
                                               : nvgRGB(0xC9, 0xD5, 0xDF));
    const NVGcolor kb_func_border = oled_theme ? nvgRGB(0x30, 0x3C, 0x47)
                                    : (dark_theme ? nvgRGB(0x35, 0x49, 0x5B)
                                                  : nvgRGB(0x9F, 0xB1, 0xC1));
    const NVGcolor kb_primary_fill = dark_theme ? nvgRGB(0x62, 0xBC, 0xEB)
                                                : nvgRGB(0x11, 0x7F, 0xB4);
    const NVGcolor kb_primary_pressed = dark_theme ? nvgRGB(0x3E, 0x93, 0xC4)
                                                   : nvgRGB(0x0C, 0x66, 0x94);
    const NVGcolor kb_primary_text = dark_theme ? nvgRGB(0x07, 0x13, 0x1D)
                                                : nvgRGB(0xFF, 0xFF, 0xFF);
    const NVGcolor kb_primary_disabled_fill = dark_theme ? nvgRGB(0x18, 0x21, 0x2B)
                                                         : nvgRGB(0xC6, 0xD1, 0xDB);
    // 搜索无结果时主按钮置灰但保留明确文字 #A9B7C7（dark/OLED）。
    const NVGcolor kb_primary_disabled_text = dark_theme ? nvgRGB(0xA9, 0xB7, 0xC7)
                                                         : nvgRGB(0x7E, 0x8D, 0x9B);
    const NVGcolor kb_clear_border = oled_theme ? nvgRGB(0x30, 0x3C, 0x47)
                                   : (dark_theme ? nvgRGB(0x35, 0x49, 0x5B)
                                                 : nvgRGB(0xA9, 0xB9, 0xC7));
    const NVGcolor kb_focus_fill = nvgRGB(0x29, 0x98, 0xC7);
    const NVGcolor kb_focus_ring = nvgRGB(0x62, 0xC7, 0xF2);
    const NVGcolor kb_status_success = dark_theme ? nvgRGB(0x70, 0xCA, 0xFA)
                                                  : nvgRGB(0x11, 0x7F, 0xB4);
    const NVGcolor kb_status_warn = dark_theme ? nvgRGB(0xF2, 0xB6, 0x6D)
                                               : nvgRGB(0x98, 0x50, 0x00);
    const NVGcolor kb_hint_key = oled_theme ? nvgRGB(0x20, 0x28, 0x30)
                                : (dark_theme ? nvgRGB(0x22, 0x31, 0x40)
                                              : nvgRGB(0xD9, 0xE2, 0xEA));
    const NVGcolor kb_hint_border = oled_theme ? nvgRGB(0x30, 0x3C, 0x47)
                                   : (dark_theme ? nvgRGB(0x30, 0x44, 0x55)
                                                 : nvgRGB(0x9F, 0xB1, 0xC1));
    set(t, "muvik/keyboard/scrim", kb_scrim);
    set(t, "muvik/keyboard/panel", kb_panel);
    set(t, "muvik/keyboard/panel_border", kb_panel_border);
    set(t, "muvik/keyboard/editor_bg", kb_editor_bg);
    set(t, "muvik/keyboard/editor_border", kb_panel_border);
    set(t, "muvik/keyboard/input_bg", kb_input_bg);
    set(t, "muvik/keyboard/input_border", dark_theme ? nvgRGB(0x62, 0xC7, 0xF2) : nvgRGB(0x11, 0x7F, 0xB4));
    set(t, "muvik/keyboard/input_border_dim", oled_theme ? nvgRGB(0x2A, 0x35, 0x40)
                                             : (dark_theme ? nvgRGB(0x34, 0x48, 0x5A)
                                                           : nvgRGB(0xC3, 0xD0, 0xDC)));
    set(t, "muvik/keyboard/panel_inactive", oled_theme ? nvgRGB(0x10, 0x14, 0x18)
                                              : (dark_theme ? nvgRGB(0x24, 0x34, 0x47)
                                                            : nvgRGB(0xE7, 0xED, 0xF3)));
    set(t, "muvik/keyboard/dim_key", dark_theme ? nvgRGB(0x24, 0x34, 0x47)
                                                : nvgRGB(0xC9, 0xD5, 0xDF));
    set(t, "muvik/keyboard/dim_key_focus", dark_theme ? nvgRGB(0x2D, 0x9B, 0xCB)
                                                      : nvgRGB(0x11, 0x7F, 0xB4));
    set(t, "muvik/keyboard/dim_key_text", nvgRGB(0xFF, 0xFF, 0xFF));
    set(t, "muvik/keyboard/text", kb_text);
    set(t, "muvik/keyboard/text_muted", kb_text_muted);
    set(t, "muvik/keyboard/cursor", kb_cursor);
    set(t, "muvik/keyboard/shadow", kb_shadow);
    set(t, "muvik/keyboard/key_fill", kb_key_fill);
    set(t, "muvik/keyboard/key_text", kb_key_text);
    set(t, "muvik/keyboard/func_fill", kb_func_fill);
    set(t, "muvik/keyboard/func_border", kb_func_border);
    set(t, "muvik/keyboard/primary_fill", kb_primary_fill);
    set(t, "muvik/keyboard/primary_pressed", kb_primary_pressed);
    set(t, "muvik/keyboard/primary_text", kb_primary_text);
    set(t, "muvik/keyboard/primary_disabled_fill", kb_primary_disabled_fill);
    set(t, "muvik/keyboard/primary_disabled_border", kb_primary_disabled_text);
    set(t, "muvik/keyboard/primary_disabled_text", kb_primary_disabled_text);
    set(t, "muvik/keyboard/clear_fill", kb_panel);
    set(t, "muvik/keyboard/clear_border", kb_clear_border);
    set(t, "muvik/keyboard/clear_text", kb_text_muted);
    set(t, "muvik/keyboard/focus_fill", kb_focus_fill);
    set(t, "muvik/keyboard/focus_ring", kb_focus_ring);
    set(t, "muvik/keyboard/focus_text", nvgRGB(0xFF, 0xFF, 0xFF));
    set(t, "muvik/keyboard/hover_border", nvgRGB(0x7F, 0xA9, 0xC2));
    set(t, "muvik/keyboard/status_success", kb_status_success);
    set(t, "muvik/keyboard/status_warn", kb_status_warn);
    set(t, "muvik/keyboard/hint_key", kb_hint_key);
    set(t, "muvik/keyboard/hint_border", kb_hint_border);
}
#endif

std::string trimCopy(std::string s) {
    auto notSpace = [](unsigned char ch) { return !std::isspace(ch); };
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
    s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
    return s;
}

} // namespace

bool parseThemeJson(const std::string& json_str, ThemeItem& out_item, std::string* out_err) {
    try {
        auto root = nlohmann::json::parse(json_str);
        if (!root.is_object()) {
            if (out_err) *out_err = "JSON 根节点必须是对象";
            return false;
        }

        if (root.contains("id") && root["id"].is_string()) {
            out_item.id = root["id"].get<std::string>();
        } else {
            if (out_err) *out_err = "缺少必需字段 'id'";
            return false;
        }

        out_item.name = root.value("name", out_item.id);
        out_item.author = root.value("author", "");
        out_item.version = root.value("version", "1.0.0");
        out_item.desc = root.value("description", root.value("desc", ""));

        // 基础默认基于深色色板继承
        out_item.palette = ui::getBuiltinDarkPalette();

        if (root.contains("palette") && root["palette"].is_object()) {
            const auto& pal = root["palette"];
            if (pal.contains("bg") && pal["bg"].is_string())
                out_item.palette.bg = ui::hex(pal["bg"].get<std::string>());
            if (pal.contains("surface") && pal["surface"].is_string())
                out_item.palette.surface = ui::hex(pal["surface"].get<std::string>());
            if (pal.contains("surfaceRaised") && pal["surfaceRaised"].is_string())
                out_item.palette.surfaceRaised = ui::hex(pal["surfaceRaised"].get<std::string>());
            if (pal.contains("surfaceSunken") && pal["surfaceSunken"].is_string())
                out_item.palette.surfaceSunken = ui::hex(pal["surfaceSunken"].get<std::string>());
            if (pal.contains("outline") && pal["outline"].is_string())
                out_item.palette.outline = ui::hex(pal["outline"].get<std::string>());
            if (pal.contains("outlineStrong") && pal["outlineStrong"].is_string())
                out_item.palette.outlineStrong = ui::hex(pal["outlineStrong"].get<std::string>());
            if (pal.contains("text") && pal["text"].is_string())
                out_item.palette.text = ui::hex(pal["text"].get<std::string>());
            if (pal.contains("textDim") && pal["textDim"].is_string())
                out_item.palette.textDim = ui::hex(pal["textDim"].get<std::string>());
            if (pal.contains("textMute") && pal["textMute"].is_string())
                out_item.palette.textMute = ui::hex(pal["textMute"].get<std::string>());
            if (pal.contains("accent") && pal["accent"].is_string()) {
                out_item.palette.accent = ui::hex(pal["accent"].get<std::string>());
                out_item.palette.accentSoft = ui::rgba(out_item.palette.accent, 0.16f);
            }
            if (pal.contains("accentInk") && pal["accentInk"].is_string())
                out_item.palette.accentInk = ui::hex(pal["accentInk"].get<std::string>());
            if (pal.contains("accentSoft") && pal["accentSoft"].is_string())
                out_item.palette.accentSoft = ui::hex(pal["accentSoft"].get<std::string>());
            if (pal.contains("danger") && pal["danger"].is_string())
                out_item.palette.danger = ui::hex(pal["danger"].get<std::string>());
            if (pal.contains("warm") && pal["warm"].is_string())
                out_item.palette.warm = ui::hex(pal["warm"].get<std::string>());
            if (pal.contains("scrim") && pal["scrim"].is_string())
                out_item.palette.scrim = ui::hex(pal["scrim"].get<std::string>());
            if (pal.contains("scrimAlpha") && pal["scrimAlpha"].is_number())
                out_item.palette.scrimAlpha = pal["scrimAlpha"].get<float>();
        }
        return true;
    } catch (const std::exception& e) {
        if (out_err) *out_err = e.what();
        return false;
    }
}

std::vector<ThemeItem> getAvailableThemes() {
    std::vector<ThemeItem> themes;

    // 1. 三大官方内置主题
    {
        ThemeItem dark;
        dark.id = "dark";
        dark.name = i18n::tr("theme.dark", "深色");
        dark.desc = i18n::tr("theme.dark_desc", "炭黑底 + 低饱和石板卡片 + 天蓝强调色");
        dark.author = "Yiuf";
        dark.version = "1.0.0";
        dark.is_builtin = true;
        dark.palette = ui::getBuiltinDarkPalette();
        themes.push_back(dark);
    }
    {
        ThemeItem oled;
        oled.id = "oled";
        oled.name = i18n::tr("theme.oled", "OLED 真黑");
        oled.desc = i18n::tr("theme.oled_desc", "纯黑像素级关屏省电背景");
        oled.author = "Yiuf";
        oled.version = "1.0.0";
        oled.is_builtin = true;
        oled.palette = ui::getBuiltinOledPalette();
        themes.push_back(oled);
    }
    {
        ThemeItem light;
        light.id = "light";
        light.name = i18n::tr("theme.light", "浅色");
        light.desc = i18n::tr("theme.light_desc", "暖白纸感明亮主题");
        light.author = "Yiuf";
        light.version = "1.0.0";
        light.is_builtin = true;
        light.palette = ui::getBuiltinLightPalette();
        themes.push_back(light);
    }

    auto loadThemeFile = [&](const std::string& filepath, bool is_ws, const std::string& ws_id) {
        std::ifstream ifs(filepath);
        if (!ifs) return;
        std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        ThemeItem item;
        std::string err;
        if (parseThemeJson(content, item, &err)) {
            std::error_code ec;
            item.path = std::filesystem::path(filepath).parent_path().string();
            item.is_builtin = false;
            item.is_workshop = is_ws;
            item.workshop_id = ws_id;
            bool exists = false;
            for (const auto& existing : themes) {
                if (existing.id == item.id) {
                    exists = true;
                    break;
                }
            }
            if (!exists) themes.push_back(item);
        }
    };

    auto scanDir = [&](const std::string& dir, bool is_ws) {
        std::error_code ec;
        if (!std::filesystem::exists(dir, ec) || ec || !std::filesystem::is_directory(dir, ec) || ec) return;
        try {
            std::filesystem::directory_iterator it(dir, std::filesystem::directory_options::skip_permission_denied, ec);
            std::filesystem::directory_iterator end;
            while (!ec && it != end) {
                try {
                    std::error_code e2;
                    if (it->is_directory(e2)) {
                        std::string item_id = it->path().filename().string();
                        std::string tjson = (it->path() / "theme.json").string();
                        if (std::filesystem::exists(tjson, e2)) {
                            loadThemeFile(tjson, is_ws, is_ws ? item_id : "");
                        }
                    } else if (it->path().extension() == ".json") {
                        loadThemeFile(it->path().string(), is_ws, "");
                    }
                } catch (...) {}
                it.increment(ec);
            }
        } catch (...) {}
    };

    // 2. 本地预装主题资源目录
    //
    // **用 ResourceLocator 定位资源根目录**，不再手拼相对路径与旧名布局。
    //
    // 原来最后一条是 `~/.local/share/muvik/resources/themes` ——
    // 那是改名前的安装布局，`ResourceLocator` 已经覆盖了所有真实安装位置
    //（共享目录、Flatpak /app、bin/resources 等），这条永远不存在；
    // 而它带着旧名 `muvik`（第 232 轮核对）。
    std::vector<std::string> res_candidates = {
        "resources/themes",
        "./resources/themes",
        "../resources/themes",
    };
    if (!ResourceLocator::resourceDir().empty()) {
        res_candidates.push_back(ResourceLocator::resourceDir() + "/themes");
    }
    for (const auto& rd : res_candidates) {
        scanDir(rd, false);
    }

    // 3. 用户本地主题目录 ~/.config/muvik/themes
    scanDir(AppPaths::themesDir(), false);

    // 4. Steam 创意工坊已订阅目录
    for (const auto& ws_path : AppPaths::workshopSearchPaths()) {
        scanDir(ws_path, true);
    }

    return themes;
}

static std::string g_active_theme_id;

std::string resolveThemeId() {
    // 1. 环境变量优先（临时覆盖 / CI）
    if (const char* env = std::getenv("MUVIK_THEME"); env && *env) {
        std::string v = trimCopy(env);
        std::transform(v.begin(), v.end(), v.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return v;
    }
    // 2. 内存缓存
    if (!g_active_theme_id.empty()) {
        return g_active_theme_id;
    }
    // 3. 配置文件持久化
    std::ifstream f(AppPaths::configFile("theme"));
    if (f) {
        std::string v = trimCopy({std::istreambuf_iterator<char>(f),
                                  std::istreambuf_iterator<char>()});
        if (!v.empty()) {
            g_active_theme_id = v;
            return v;
        }
    }
    return "dark";
}

ThemeKind resolveThemeKind() {
    std::string id = resolveThemeId();
    std::string lower = id;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "oled" || lower == "amoled" || lower == "trueblack") return ThemeKind::Oled;
    if (lower == "light" || lower == "lightmode") return ThemeKind::Light;
    if (lower == "dark" || lower == "default") return ThemeKind::Dark;
    return ThemeKind::Custom;
}

ThemeItem getCurrentTheme() {
    std::string id = resolveThemeId();
    auto all = getAvailableThemes();
    for (const auto& t : all) {
        if (t.id == id) return t;
    }
    if (!all.empty()) return all[0];
    ThemeItem fallback;
    fallback.id = "dark";
    fallback.name = "深色";
    fallback.is_builtin = true;
    fallback.palette = ui::getBuiltinDarkPalette();
    return fallback;
}

void registerThemeChangeListener(std::function<void(const ThemeItem&)> listener) {
    if (listener) g_theme_listeners.push_back(listener);
}

bool applyThemeById(const std::string& theme_id) {
    std::string target_id = theme_id;
    if (target_id.empty()) target_id = "dark";

    g_active_theme_id = target_id;

    {
        std::ofstream f(AppPaths::configFile("theme"), std::ios::trunc);
        if (f) {
            f << target_id << "\n";
            f.flush();
        }
    }

    applyMuvikTheme(true);

    ThemeItem cur = getCurrentTheme();
    for (const auto& l : g_theme_listeners) {
        if (l) l(cur);
    }
    return true;
}

std::string themeDisplayName(ThemeKind kind) {
    switch (kind) {
        case ThemeKind::Oled:   return i18n::tr("theme.oled", "OLED 真黑");
        case ThemeKind::Light:  return i18n::tr("theme.light", "浅色");
        case ThemeKind::Custom: return getCurrentTheme().name;
        default:                return i18n::tr("theme.dark", "深色");
    }
}

std::string themeDisplayName(const std::string& theme_id) {
    auto all = getAvailableThemes();
    for (const auto& t : all) {
        if (t.id == theme_id) return t.name;
    }
    return theme_id;
}

void applyMuvikTheme(bool force_reapply) {
    if (applied && !force_reapply) return;
    applied = true;

    ThemeItem cur = getCurrentTheme();
    ui::setPalette(cur.palette);

#ifndef TESTING_WITHOUT_BOREALIS
    applyPaletteTo(brls::Theme::getDarkTheme(), cur.palette);
    applyPaletteTo(brls::Theme::getLightTheme(), cur.palette);

    // 记住上次应用时的字号缩放值。
    //
    // 原来是一个纯 bool，只生效一次 —— 用户改字号后重新走这里，
    // 度量不会被刷新，侧栏和标题栏保持旧字号，看起来像「只有列表变了」。
    // 改为比较缩放值：同一档位重复进入什么也不做，档位变了才重设。
    static float style_applied_scale = -1.0f;
    if (style_applied_scale != ui::font::scale()) {
        style_applied_scale = ui::font::scale();
        brls::Style style = brls::Application::getStyle();
        style.addMetric("brls/tab_frame/sidebar_width", 176.0f);
        style.addMetric("brls/sidebar/padding_left", 20.0f);
        style.addMetric("brls/sidebar/padding_right", 16.0f);
        style.addMetric("brls/sidebar/padding_top", 24.0f);
        style.addMetric("brls/sidebar/padding_bottom", 24.0f);
        style.addMetric("brls/sidebar/item_height", 56.0f);
        // 这些字号跟随「界面字号」档位。之前是写死的 ——
        // 用户把字号调大后，侧栏、标题栏仍是原尺寸，
        // 看起来像「只有列表变大了」。乘 18/29 的基准值而不是直接
        // 用 font::body()，是因为这两处有自己的设计基准（比 body 大）。
        style.addMetric("brls/sidebar/item_font_size", 18.0f * ui::font::scale());
        style.addMetric("brls/sidebar/item_accent_rect_width", 3.0f);
        style.addMetric("brls/sidebar/item_accent_margin_sides", 0.0f);
        style.addMetric("brls/sidebar/item_accent_margin_top_bottom", 0.0f);

        // 顶栏统一 92：品牌/标签/状态条（StatusStripView 与
        // view::attachStatusStrip 都按这个高度对齐）。
        style.addMetric("brls/applet_frame/header_height", 92.0f);
        style.addMetric("brls/applet_frame/header_padding_sides", 40.0f);
        style.addMetric("brls/applet_frame/header_title_font_size", 24.0f * ui::font::scale());

        // 底栏高度保持 64（NowPlayingBar 与状态条检查都按它定位），
        // 但内部提示从旧版的「25.5px 键帽 + 21.5px 文案 + 每组 16px 内边距」
        // 瘦身成紧凑胶囊：键帽 22×20、文案 13.5、组间距 8。视觉重量降下来，
        // 底栏不再像机顶盒说明书压过内容。Hint 自绘见
        // external/borealis/PATCHES.md 修改 22。
        style.addMetric("brls/applet_frame/footer_height", 64.0f);
        style.addMetric("brls/hints/footer_margin_sides", 48.0f);
        style.addMetric("brls/hints/footer_padding_sides", 0.0f);
        style.addMetric("brls/hints/footer_padding_top_bottom", 0.0f);

        // 焦点环：旧 14 圆角 / 3px 发光圈在卡片上像「发光的机顶盒选中框」。
        // 改成与卡片 token 一致的小圆角 + 2px 描边，焦点靠自绘 glow/描边表达。
        style.addMetric("brls/highlight/corner_radius", 10.0f);
        style.addMetric("brls/highlight/stroke_width", 2.0f);
    }
#endif
}

} // namespace muvik
