/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>
using namespace std;

namespace titan23::clustering_benchmark_detail {
/// @brief 全呼び出し期間から最大 16,384 件の所要時間を抽出する
class LatencySample {
    vector<double> values_;
    uint64_t count_ = 0;

public:
    /// @brief 1 回分の所要時間を記録する / O(1)
    void observe(double duration) {
        ++count_;
        if (values_.size() < 16384) {
            values_.push_back(duration);
            return;
        }
        uint64_t hash = count_ * 0x9e3779b97f4a7c15ULL;
        hash = (hash ^ (hash >> 30)) * 0xbf58476d1ce4e5b9ULL;
        hash = (hash ^ (hash >> 27)) * 0x94d049bb133111ebULL;
        hash ^= hash >> 31;
        uint64_t slot = hash % count_;
        if (slot < values_.size())
            values_[slot] = duration;
    }
    /// @brief 記録した時間の 50、95、99 パーセンタイルを返す
    array<double, 3> quantiles() {
        if (values_.empty())
            return {};
        sort(values_.begin(), values_.end());
        size_t last = values_.size() - 1;
        return {values_[last / 2], values_[last * 95 / 100], values_[last * 99 / 100]};
    }
};
}
