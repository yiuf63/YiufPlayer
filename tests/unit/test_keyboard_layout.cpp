// 单元测试：屏幕软键盘底部停靠布局的纯几何计算。
#include "borealis/views/keyboard_layout.hpp"
#include "test_framework.hpp"

#include <cmath>

using namespace brls::keyboard_layout;

static bool near(float a, float b, float eps = 0.05f) {
    return std::fabs(a - b) <= eps;
}

int main() {
    TEST_SUITE();

    TEST_BEGIN("软键盘布局 / 面板高度与屏高比例");
    for (float h : {720.0f, 800.0f, 854.0f}) {
        const float dock = dockHeight(h);
        const float ratio = dock / h;
        CHECK_TRUE(ratio >= 0.45f && ratio <= 0.52f, "面板约占屏高 45%–52%");
    }
    CHECK_TRUE(near(dockHeight(800.0f), 376.0f), "1280×800 下 376px（360–420 区间）");
    CHECK_TRUE(near(dockHeight(720.0f), 338.4f), "1280×720（1920×1080 逻辑）按比例缩到 338.4");
    CHECK_TRUE(near(dockHeight(854.0f), 401.38f, 0.1f), "900×600 逻辑高 854 下按比例放大");
    CHECK_TRUE(dockHeight(400.0f) >= kDockMin, "极矮窗口受最小高度保护");
    CHECK_TRUE(dockHeight(1200.0f) <= kDockMax, "超高窗口受最大高度保护");

    TEST_BEGIN("软键盘布局 / 行高与面板内部分配");
    for (float h : {720.0f, 800.0f, 854.0f}) {
        const float row = keyRowHeight(h);
        CHECK_TRUE(row >= 44.0f, "键高不低于 44dp 触控下限");
        const float used = kDividerHeight + kKeyboardTopGap
                           + keyboardHeight(h)
                           + kHintsTopGap + kHintsHeight + kHintsBottomPad;
        CHECK_TRUE(near(used, dockHeight(h), 0.1f),
                   "分隔线 + 键盘 + 提示栏恰好填满面板高度，不溢出");
    }

    TEST_BEGIN("软键盘布局 / 输入区与键盘不重叠");
    const Rect card{48.0f, 24.0f, 1184.0f, 174.0f};
    const Rect box{68.0f, 86.0f, 1144.0f, 64.0f};
    for (float h : {720.0f, 800.0f, 854.0f}) {
        const float top = dockTop(h);
        const Rect panel{0.0f, top, 1280.0f, dockHeight(h)};
        CHECK_FALSE(rectsOverlap(card, panel), "输入区与键盘面板不相交");
        CHECK_FALSE(rectsOverlap(box, panel), "输入框与键盘面板不相交");
        CHECK_TRUE(top - (card.y + card.h) >= 60.0f, "输入区与键盘之间保留明显间隔");
        CHECK_TRUE(near(panel.y + panel.h, h), "键盘面板底边贴屏幕底部");
    }
    const Rect a{0, 0, 10, 10};
    const Rect b{5, 5, 10, 10};
    CHECK_TRUE(rectsOverlap(a, b), "相交矩形判定为重叠");
    const Rect c{10, 0, 10, 10};
    CHECK_FALSE(rectsOverlap(a, c), "边缘相接不算重叠");

    TEST_BEGIN("软键盘布局 / 动效与 reduced motion");
    CHECK_TRUE(near(slideMs(false), 180.0f), "默认上滑 180ms（150–220ms）");
    CHECK_TRUE(slideMs(false) >= 150.0f && slideMs(false) <= 220.0f, "上滑时长落在 150–220ms");
    CHECK_TRUE(slideMs(true) == 0.0f, "reduced motion 时动画降级为 0ms");
    CHECK_TRUE(near(easeOut(0.0f), 0.0f), "缓出起点 0");
    CHECK_TRUE(near(easeOut(0.5f), 0.75f), "缓出中点 0.75");
    CHECK_TRUE(near(easeOut(1.0f), 1.0f), "缓出终点 1");

    TEST_END();
}
