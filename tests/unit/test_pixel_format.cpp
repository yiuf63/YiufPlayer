// 单元测试：像素格式位深解析（10-BIT 徽标的判定依据）
//
// 第 221 轮回归：8-bit H.264 硬解显示 10-BIT —— 因为用「拼字符串找 12」。
// nv12 是 8-bit 4:2:0，名字里的 12 是采样编号。这里按 FFmpeg 命名规则
// 逐一固定正确位深，防止再退回子串匹配。

#include "utils/pixel_format.hpp"
#include "test_framework.hpp"

using namespace muvik;

int main() {
    TEST_SUITE();

    TEST_BEGIN("8-bit 格式：含 12/16 名字的绝不能判成 10-bit");
    CHECK_EQ(pixelFormatDepth("nv12"), 8, "nv12 是 8-bit（第 221 轮元凶）");
    CHECK_EQ(pixelFormatDepth("nv12le"), 8, "nv12le 是 8-bit");
    CHECK_EQ(pixelFormatDepth("nv21"), 8, "nv21 是 8-bit");
    CHECK_EQ(pixelFormatDepth("nv16"), 8, "nv16 是 8-bit 4:2:2");
    CHECK_EQ(pixelFormatDepth("nv24"), 8, "nv24 是 8-bit 4:4:4");
    CHECK_EQ(pixelFormatDepth("nv42"), 8, "nv42 是 8-bit 4:4:4");
    CHECK_EQ(pixelFormatDepth("yv12"), 8, "yv12 是 8-bit 平面 4:2:0");
    CHECK_EQ(pixelFormatDepth("yuv420p"), 8, "yuv420p 是 8-bit");
    CHECK_EQ(pixelFormatDepth("yuv420p10le"), 10, "yuv420p10le 是 10-bit");
    CHECK_EQ(pixelFormatDepth("yuv422p10le"), 10, "yuv422p10le 是 10-bit");
    CHECK_EQ(pixelFormatDepth("yuv444p12le"), 12, "yuv444p12le 是 12-bit");
    CHECK_EQ(pixelFormatDepth("yuv420p16le"), 16, "yuv420p16le 是 16-bit");

    TEST_BEGIN("半平面 / packed 高位深格式");
    CHECK_EQ(pixelFormatDepth("p010"), 10, "p010 是 10-bit");
    CHECK_EQ(pixelFormatDepth("p010le"), 10, "p010le 是 10-bit");
    CHECK_EQ(pixelFormatDepth("p012"), 12, "p012 是 12-bit");
    CHECK_EQ(pixelFormatDepth("p016"), 16, "p016 是 16-bit");
    CHECK_EQ(pixelFormatDepth("p210"), 10, "p210 是 10-bit");
    CHECK_EQ(pixelFormatDepth("p410"), 10, "p410 是 10-bit");
    CHECK_EQ(pixelFormatDepth("nv20"), 10, "nv20 是 10-bit 半平面");
    CHECK_EQ(pixelFormatDepth("y210"), 10, "y210 是 10-bit");
    CHECK_EQ(pixelFormatDepth("y212"), 12, "y212 是 12-bit");
    CHECK_EQ(pixelFormatDepth("rgb48le"), 16, "rgb48 是 16-bit");
    CHECK_EQ(pixelFormatDepth("x2rgb10le"), 10, "x2rgb10 是 10-bit");
    CHECK_EQ(pixelFormatDepth("gbrp12le"), 12, "gbrp12 是 12-bit");
    CHECK_EQ(pixelFormatDepth("gray16le"), 16, "gray16 是 16-bit");
    CHECK_EQ(pixelFormatDepth("yuv444p10msble"), 10, "yuv444p10msb 是 10-bit");

    TEST_BEGIN("硬件解码器名不是像素格式 → 返回 0（未知）");
    CHECK_EQ(pixelFormatDepth("videotoolbox"), 0, "videotoolbox 不是像素格式");
    CHECK_EQ(pixelFormatDepth("videotoolbox_vld"), 0, "videotoolbox_vld 不是像素格式");
    CHECK_EQ(pixelFormatDepth("vaapi"), 0, "vaapi 不是像素格式");
    CHECK_EQ(pixelFormatDepth("cuda"), 0, "cuda 不是像素格式");
    CHECK_EQ(pixelFormatDepth("d3d11va"), 0, "d3d11va 不是像素格式");

    TEST_BEGIN("空串与低级 packed 格式");
    CHECK_EQ(pixelFormatDepth(""), 0, "空串返回 0");
    CHECK_EQ(pixelFormatDepth("rgb565le"), 8, "rgb565 不是高位深（按 8 处理）");
    CHECK_EQ(pixelFormatDepth("pal8"), 8, "pal8 是 8-bit");
    CHECK_EQ(pixelFormatDepth("rgb24"), 8, "rgb24 是 8-bit");

    TEST_BEGIN("大小写不敏感");
    CHECK_EQ(pixelFormatDepth("NV12"), 8, "NV12 大写仍是 8-bit");
    CHECK_EQ(pixelFormatDepth("P010LE"), 10, "P010LE 大写仍是 10-bit");

    TEST_SUMMARY();
}
