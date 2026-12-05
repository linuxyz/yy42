// 0/1 背包：重量 weight[i]、价值 value[i]，容量 cap，返回最大价值。
import sys/io;

fn max2(i32 a, i32 b) i32 {
    if (a > b) {
        return a;
    }
    return b;
}

fn knapsack(const i32[] weight, const i32[] value, i32 cap) i32 {
    i32[] dp;
    i32 j = 0;
    for (; j <= cap; j = j + 1) {
        dp.append(0);
    }
    for (i32 i = 0; i < weight.len; i = i + 1) {
        i32 w = weight[i];
        i32 v = value[i];
        j = cap;
        while (j >= w) {
            dp[j] = max2(dp[j], dp[j - w] + v);
            j = j - 1;
        }
    }
    return dp[cap];
}

i32[] weight = [2, 3, 4, 5];
i32[] value = [3, 4, 5, 6];
io.out(knapsack(weight, value, 5));
io.out("\n");
