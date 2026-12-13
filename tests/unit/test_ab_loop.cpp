// 单元测试：A-B 循环状态机
//
// 这段逻辑的三个易错点都覆盖了：
//   1. 先按靠后位置、再按靠前位置 —— 必须自动交换（否则条件永不成立）
//   2. 区间 <1 秒 —— 判为误触，不应开始循环
//   3. 「未设置」用 -1 而非 0 —— 0 是合法时间点，用 0 当哨兵会让
//      「从第 0 秒开始」的 A 点被当成没设置

#include "utils/ab_loop.hpp"
#include "test_framework.hpp"

using muvik::ABLoop;

int main() {
    TEST_SUITE();

    // 三步循环：设 A → 设 B → 清除
    {
        ABLoop ab;
        CHECK_FALSE(ab.active(), "初始未激活");
        CHECK_TRUE(ab.cycle(30) == ABLoop::Step::SetA, "第一次按设 A");
        CHECK_EQ(ab.a(), 30, "ab.a()");
        CHECK_FALSE(ab.active(), "只有 A 时不算激活");
        CHECK_TRUE(ab.cycle(45) == ABLoop::Step::SetB, "第二次按设 B");
        CHECK_TRUE(ab.active(), "A-B 都已设置后激活");
        CHECK_EQ(ab.b(), 45, "ab.b()");
        CHECK_TRUE(ab.cycle(50) == ABLoop::Step::Cleared, "第三次按清除");
        CHECK_FALSE(ab.active(), "清除后不再激活");
        CHECK_EQ(ab.a(), -1, "ab.a()");
    }

    // 先按靠后位置再按靠前 —— 必须自动交换。
    // 不交换的话 `pos >= b` 里 b=20 一直成立，会每次事件都 seek。
    {
        ABLoop ab;
        ab.cycle(60);
        CHECK_TRUE(ab.cycle(20) == ABLoop::Step::SetB, "反向设置也生效");
        CHECK_EQ(ab.a(), 20, "ab.a()");
        CHECK_EQ(ab.b(), 60, "ab.b()");
    }

    // 区间 <1 秒判为误触
    {
        ABLoop ab;
        ab.cycle(30);
        CHECK_TRUE(ab.cycle(30) == ABLoop::Step::TooShort, "同秒再按判为误触");
        CHECK_FALSE(ab.active(), "误触后不激活");
        CHECK_TRUE(ab.cycle(35) == ABLoop::Step::SetB, "随后仍可正常设 B");
        CHECK_EQ(ab.b(), 35, "ab.b()");
    }

    // A 点设在 0 秒是合法的
    {
        ABLoop ab;
        CHECK_TRUE(ab.cycle(0) == ABLoop::Step::SetA, "0 秒可作 A 点");
        CHECK_EQ(ab.a(), 0, "ab.a()");
        CHECK_TRUE(ab.cycle(10) == ABLoop::Step::SetB, "0→10 区间有效");
        CHECK_TRUE(ab.active(), "0 秒起点时也应激活");
    }

    // 清除后可复用
    {
        ABLoop ab;
        ab.cycle(10);
        ab.cycle(20);
        ab.clear();
        CHECK_FALSE(ab.active(), "clear 后未激活");
        CHECK_TRUE(ab.cycle(100) == ABLoop::Step::SetA, "可重新设 A");
        CHECK_TRUE(ab.cycle(120) == ABLoop::Step::SetB, "可重新设 B");
        CHECK_TRUE(ab.active(), "重新设置后再次激活");
    }

    return TEST_SUMMARY();
}
