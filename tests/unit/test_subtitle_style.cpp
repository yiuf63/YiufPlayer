// 单元测试：字幕样式计算
//
// 重点覆盖「不能靠感觉」的几处：
//   1. 字号必须按屏高比例算（第 28 轮的教训：写死像素在高分屏会压住按钮）
//   2. 用户倍率乘在系数上，不是最终像素 —— 否则跨分辨率观感不一致
//   3. 描边/阴影关闭时必须是 0（mpv 里 0 才是关）

#include "utils/subtitle_style.hpp"
#include "test_framework.hpp"

using muvik::SubtitleStyle;

int main() {
    TEST_SUITE();

    // 字号按屏高比例
    {
        // 906 逻辑高是项目的默认基准（contentHeight 拿不到时的兜底）
        const int s1 = SubtitleStyle::computeFontSize(906.0f, 1.0f);
        CHECK_TRUE(s1 >= 49 && s1 <= 51, "906 高 -> 约 50");
        // 1080 高应按比例更大
        const int s2 = SubtitleStyle::computeFontSize(1080.0f, 1.0f);
        CHECK_TRUE(s2 > s1, "更高的屏得到更大的字号");
        // 下限 18：极小窗口不能算出 5px 的字
        const int tiny = SubtitleStyle::computeFontSize(100.0f, 1.0f);
        CHECK_EQ(tiny, 18, "极小屏字号不低于 18");
        // 上限 96
        const int huge = SubtitleStyle::computeFontSize(4000.0f, 1.8f);
        CHECK_EQ(huge, 96, "极大屏字号不超过 96");
    }

    // 用户倍率乘在系数上
    {
        const int base = SubtitleStyle::computeFontSize(906.0f, 1.0f);
        const int big = SubtitleStyle::computeFontSize(906.0f, 1.5f);
        // 1.5 倍应约为 1.5 倍（允许取整误差）
        CHECK_TRUE(big >= base * 1.4 && big <= base * 1.6, "1.5 倍倍率生效");
        const int small = SubtitleStyle::computeFontSize(906.0f, 0.75f);
        CHECK_TRUE(small < base, "0.75 倍变小");
    }

    // 描边/阴影：关闭必须是 0
    {
        CHECK_EQ(SubtitleStyle::computeBorderSize(false), 0.0f, "关闭描边为 0");
        CHECK_TRUE(SubtitleStyle::computeBorderSize(true) > 0.0f, "开启描边大于 0");
        CHECK_EQ(SubtitleStyle::computeShadowOffset(false), 0.0f, "关闭阴影为 0");
        CHECK_TRUE(SubtitleStyle::computeShadowOffset(true) > 0.0f, "开启阴影大于 0");
    }

    // 字号循环回到起点
    {
        SubtitleStyle st;
        CHECK_EQ(st.scale(), 1.0f, "初始 1.0");
        // 依次循环，最终应回到 1.0
        bool back = false;
        for (int i = 0; i < 10; ++i) {
            st.cycleScale();
            if (st.scale() == 1.0f) { back = true; break; }
        }
        CHECK_TRUE(back, "循环若干次后回到 1.0");
    }

    // 颜色循环与格式
    {
        SubtitleStyle st;
        int n = 0;
        const auto* colors = SubtitleStyle::colors(n);
        CHECK_TRUE(n >= 3, "至少 3 种预设颜色");
        // 每个颜色都必须是 #AARRGGBB 格式（9 个字符，含 #）
        for (int i = 0; i < n; ++i) {
            const std::string c = colors[i].argb;
            CHECK_EQ(static_cast<int>(c.size()), 9, "颜色为 #AARRGGBB（9 字符）");
            CHECK_TRUE(c[0] == '#', "以 # 开头");
        }
        // 循环应改变颜色并能回到原值
        const std::string first = st.color();
        st.cycleColor();
        CHECK_TRUE(st.color() != first, "循环后颜色变化");
        // 已经循环过 1 次，再循环 n-1 次正好回到起点
        for (int i = 0; i < n - 1; ++i) st.cycleColor();
        CHECK_TRUE(st.color() == first, "再循环 n-1 次回到原色");
    }

    // 持久化用的序号稳定
    {
        SubtitleStyle st;
        CHECK_EQ(st.colorIndex(), 0, "默认白色序号 0");
        CHECK_TRUE(st.colorName() == "white", "默认名字 white");
    }

    return TEST_SUMMARY();
}
