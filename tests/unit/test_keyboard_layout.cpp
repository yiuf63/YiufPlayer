// 单元测试：屏幕软键盘三层浮层（遮罩 / 悬浮编辑条 / 悬浮键盘外壳）
// 的纯几何计算与 12 列主网格比例（GPT 终审 P0-1 物理像素规格）。
//
// 规格要点：
//   · 编辑条宽度 min(1080, 100vw-48)，键盘与编辑条左边缘对齐、间距固定 16；
//   · 桌面端（≥1600）键高 54 / 字号 20 / 键距 8；
//     掌机与小窗端键高 42 / 字号 16 / 键距 6；
//   · 900 宽左右边距 24（≥16）；
//   · 动效 120ms ease-out。
#include "borealis/views/keyboard_layout.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace brls::keyboard_layout;

static bool near(float a, float b, float eps = 0.05f) {
    return std::fabs(a - b) <= eps;
}

int main() {
    TEST_SUITE();

    TEST_BEGIN("软键盘布局 / 断点与 1280×800 掌机基准");
    CHECK_TRUE(densityFor(900.0f) == Density::Compact, "900 宽走 Compact");
    CHECK_TRUE(densityFor(1280.0f) == Density::Base, "1280 宽走 Base");
    CHECK_TRUE(densityFor(1599.0f) == Density::Base, "1599 宽仍走 Base（掌机）");
    CHECK_TRUE(densityFor(1920.0f) == Density::Large, "1920 宽走 Large（桌面）");
    {
        const Metrics m = metricsFor(1280.0f, 800.0f, true, false);
        CHECK_TRUE(near(m.editor_w, 1080.0f), "编辑条宽 min(1080, 1280-48) = 1080");
        CHECK_TRUE(near(m.editor_x, 100.0f), "编辑条居中 x=100");
        CHECK_TRUE(m.editor_h >= 144.0f && m.editor_h <= 152.0f, "有状态行编辑条高 148");
        CHECK_TRUE(near(m.shell_y - (m.editor_y + m.editor_h), 16.0f), "编辑条锚定在键盘上方 16");
        CHECK_TRUE(near(m.shell_x, m.editor_x), "键盘左边缘与编辑条对齐");
        CHECK_TRUE(near(m.shell_w, m.editor_w), "键盘宽度与编辑条一致");
        CHECK_TRUE(near(m.phys_w - (m.shell_x + m.shell_w), 100.0f), "键盘右侧与左侧对称");
        CHECK_TRUE(near(m.shell_bottom, 16.0f), "键盘底部边距 16");
        CHECK_TRUE(m.shell_h >= 295.0f && m.shell_h <= 310.0f, "掌机键盘外壳高约 302");
        CHECK_TRUE(near(m.key_h, 42.0f), "掌机键高 42");
        CHECK_TRUE(near(m.key_gap, 6.0f), "掌机键间距 6");
        CHECK_TRUE(near(m.row_gap, 6.0f), "掌机行距 6");
        CHECK_TRUE(near(m.key_font, 16.0f), "掌机字号 16");
        CHECK_TRUE(kColumns == 12, "12 列主网格");
        CHECK_TRUE(near(keyColumnWidth(m), 80.5f, 0.02f), "12 列单列宽 80.5");
        CHECK_TRUE(near(primaryWidth(m), spanWidth(m, 3.0f), 0.05f),
                   "主动作按 12 列网格占 3 列");
        CHECK_TRUE(near(spanWidth(m, 1.5f), 1.5f * keyColumnWidth(m) + 0.5f * m.key_gap, 0.02f),
                   "1.5u 键宽 = 1.5 列 + 0.5 间距");
        CHECK_TRUE(near(spanWidth(m, 6.0f), 6.0f * keyColumnWidth(m) + 5.0f * m.key_gap, 0.02f),
                   "空格 6u");
        CHECK_TRUE(near(spanWidth(m, 1.5f) * 2 + spanWidth(m, 6.0f) + primaryWidth(m) + 3.0f * m.key_gap,
                        keyboardInnerWidth(m), 0.2f),
                   "末行 1.5+6+1.5+3 铺满 12 列（无断口）");
        const Rect editor{0.0f, m.editor_y, m.phys_w, m.editor_h};
        const Rect shell{m.shell_x, m.shell_y, m.shell_w, m.shell_h};
        CHECK_TRUE(near(shell.y - (editor.y + editor.h), 16.0f), "编辑条与键盘间距 16");
        CHECK_FALSE(rectsOverlap(editor, shell), "编辑条与键盘不相交");
        CHECK_TRUE(near(m.shell_y + m.shell_h + m.shell_bottom, m.phys_h),
                   "键盘外壳底边 + 底部边距 = 屏高（不贴边）");
        const float hintsTop = m.shell_y + m.pad_top + m.keyboard_h + m.hints_gap;
        const Rect hints{m.shell_x + m.pad_x, hintsTop,
                         m.shell_w - 2.0f * m.pad_x, m.hints_h};
        CHECK_TRUE(rectInside(hints, shell), "提示栏在键盘外壳内部");
        CHECK_TRUE(near(hintsTop + m.hints_h + m.pad_bottom, m.shell_y + m.shell_h),
                   "提示栏底 + 底内边距 = 外壳底");
        CHECK_TRUE(near(m.status_font, 13.0f) && near(m.count_font, 12.0f),
                   "辅助文字 13 / 计数 12");
        CHECK_TRUE(near(m.hint_font, 12.0f) && near(m.hint_icon, 18.0f) && near(m.hint_gap, 20.0f),
                   "提示栏图标 18 / 文字 12 / 间距 20");
    }
    {
        const Metrics m = metricsFor(1280.0f, 800.0f, false, false);
        CHECK_TRUE(near(m.editor_h, 120.0f), "无状态行（通用输入）编辑条高 120");
        CHECK_TRUE(m.editor_h < metricsFor(1280.0f, 800.0f, true, false).editor_h,
                   "通用输入不复用搜索的固定反馈行");
    }

    TEST_BEGIN("软键盘布局 / 1920×1080 桌面端适配");
    {
        const Metrics m = metricsFor(1920.0f, 1080.0f, true, false);
        CHECK_TRUE(near(m.editor_w, 1080.0f), "1920 编辑条最大宽 1080");
        CHECK_TRUE(near(m.editor_x, 420.0f), "1920 编辑条居中 x=420");
        CHECK_TRUE(near(m.shell_w, 1080.0f), "1920 键盘与编辑条同宽、左缘对齐");
        CHECK_TRUE(near(m.shell_x, 420.0f), "1920 键盘左右留白 420");
        CHECK_TRUE(m.shell_h >= 360.0f && m.shell_h <= 380.0f, "1920 键盘外壳高约 370");
        CHECK_TRUE(near(m.key_h, 54.0f), "桌面端键高 54");
        CHECK_TRUE(near(m.key_gap, 8.0f), "桌面端键间距 8");
        CHECK_TRUE(near(m.key_font, 20.0f), "桌面端字号 20");
        CHECK_TRUE(near(m.func_font, 16.0f), "桌面端功能键字号 16");
        CHECK_TRUE(near(m.editor_h, 148.0f), "1920 编辑条高 148");
        CHECK_TRUE(near(primaryWidth(m), spanWidth(m, 3.0f), 0.05f),
                   "1920 主按钮占 3 列并与网格右缘对齐");
        CHECK_TRUE(rectsOverlap(Rect{0,0,1,1}, Rect{0,0,1,1}), "重叠辅助函数可用");
        CHECK_TRUE(near(m.shell_y - (m.editor_y + m.editor_h), 16.0f), "1920 编辑条与键盘间距 16");
    }

    TEST_BEGIN("软键盘布局 / 900×600 小窗适配");
    {
        const Metrics m = metricsFor(900.0f, 600.0f, true, false);
        CHECK_TRUE(near(m.editor_w, 852.0f), "900 编辑条宽 min(1080, 900-48) = 852");
        CHECK_TRUE(near(m.editor_x, 24.0f), "900 编辑条左右边距 24（≥16）");
        CHECK_TRUE(near(m.shell_x, 24.0f), "900 键盘左缘与编辑条对齐");
        CHECK_TRUE(near(m.phys_w - (m.shell_x + m.shell_w), 24.0f), "900 键盘右侧 24");
        CHECK_TRUE(near(m.shell_w, 852.0f), "900 键盘宽 852");
        CHECK_TRUE(near(m.key_h, 42.0f), "900 键高 42");
        CHECK_TRUE(near(m.key_font, 16.0f), "900 字号 16");
        CHECK_TRUE(near(m.key_gap, 6.0f), "900 键距 6");
        CHECK_TRUE(near(m.row_gap, 6.0f), "900 行距 6");
        CHECK_TRUE(m.editor_h <= 112.0f, "900 编辑条 ≤112 高");
        CHECK_TRUE(m.shell_y - (m.editor_y + m.editor_h) >= 15.9f
                   && m.shell_y - (m.editor_y + m.editor_h) <= 16.1f,
                   "900 编辑条与键盘间距固定 16");
        CHECK_TRUE(near(primaryWidth(m), spanWidth(m, 3.0f), 0.05f),
                   "900 主按钮按 3 列网格比例");
        CHECK_TRUE(rectsOverlap(Rect{0,0,2,2}, Rect{1,1,2,2}), "相交矩形判定可用");
        CHECK_FALSE(rectsOverlap(Rect{0,0,2,2}, Rect{2,0,2,2}), "边缘相接不算重叠");
    }

    TEST_BEGIN("软键盘布局 / 动效与 reduced motion");
    {
        const Metrics normal = metricsFor(1280.0f, 800.0f, true, false);
        CHECK_TRUE(near(normal.slide_ms, 120.0f), "键盘外壳上移动效 120ms");
        CHECK_TRUE(near(normal.editor_slide_ms, 120.0f), "编辑条动效 120ms（与外壳一致）");
        CHECK_TRUE(near(normal.hints_gap, 12.0f), "提示栏距最后一排按键 12px");
        const Metrics large = metricsFor(1920.0f, 1080.0f, true, false);
        CHECK_TRUE(near(large.hints_gap, 12.0f) && near(large.shell_bottom, 20.0f),
                   "1920：提示距按键 12 / 键盘距底 20");
        const Metrics compact = metricsFor(900.0f, 600.0f, true, false);
        CHECK_TRUE(near(compact.hints_gap, 12.0f) && near(compact.shell_bottom, 12.0f)
                   && near(compact.shell_y - (compact.editor_y + compact.editor_h), 16.0f),
                   "900×600：提示距按键 12 / 键盘距底 12 / 编辑条间距 16");
        const Metrics reduced = metricsFor(1280.0f, 800.0f, true, true);
        CHECK_TRUE(reduced.slide_ms == 0.0f && reduced.editor_slide_ms == 0.0f,
                   "reduced motion 时全部降级为 0ms");
    }
    CHECK_TRUE(near(easeOut(0.0f), 0.0f), "缓出起点 0");
    CHECK_TRUE(near(easeOut(0.5f), 0.75f), "缓出中点 0.75");
    CHECK_TRUE(near(easeOut(1.0f), 1.0f), "缓出终点 1");

    TEST_END();
}
