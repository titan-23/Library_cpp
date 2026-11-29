/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/size_matching.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/graph/hungarian.cpp"
using namespace std;
namespace titan23::clustering_search_detail {
// 最近中心で分けた組に点数条件を割り当てる。条件の名前を決めるだけなので、この段階で点や中心は動かさない。
class SizeMatching {
    const vector<ClusterSizeRange>& ranges_;
    vector<int> midpoint_order_, lower_order_, by_size_, slots_;
    vector<long long> matrix_;
    static int gap(int size, ClusterSizeRange range) { return max({range.lower - size, size - range.upper, 0}); }
    // 昇順の点数に対して、その点数を受け入れる区間のうち右端が最小のものを使う。
    bool fit_inside(const vector<int>& counts) {
        priority_queue<pair<int, int>, vector<pair<int, int>>, greater<pair<int, int>>> open;
        int next = 0, k = ranges_.size();
        for (int j = 0; j < k; ++j) {
            int size = counts[by_size_[j]];
            while (next < k && ranges_[lower_order_[next]].lower <= size) {
                int c = lower_order_[next++];
                open.emplace(ranges_[c].upper, c);
            }
            if (open.empty() || open.top().first < size)
                return false;
            slots_[j] = open.top().second;
            open.pop();
        }
        return true;
    }
    void save_order() {
        for (size_t j = 0; j < slots_.size(); ++j) {
            to[by_size_[j]] = slots_[j];
            from[slots_[j]] = by_size_[j];
        }
    }

public:
    vector<int> to, from;
    /// @brief 利用する点数条件を保持し、区間の両端が同じ順序に並ぶか調べる
    explicit SizeMatching(const vector<ClusterSizeRange>& ranges)
        : ranges_(ranges), midpoint_order_(ranges.size()), by_size_(ranges.size()), to(ranges.size()),
          from(ranges.size()) {
        iota(midpoint_order_.begin(), midpoint_order_.end(), 0);
        by_size_ = midpoint_order_;
        stable_sort(midpoint_order_.begin(), midpoint_order_.end(), [&](int a, int b) {
            return (long long)ranges[a].lower + ranges[a].upper < (long long)ranges[b].lower + ranges[b].upper;
        });
        for (size_t i = 1; i < ranges.size(); ++i) {
            auto a = ranges[midpoint_order_[i - 1]], b = ranges[midpoint_order_[i]];
            if (a.lower > b.lower || a.upper > b.upper) {
                lower_order_ = midpoint_order_;
                stable_sort(lower_order_.begin(), lower_order_.end(),
                            [&](int a, int b) { return ranges[a].lower < ranges[b].lower; });
                break;
            }
        }
    }
    /// @brief 点数条件を満たす 1 対 1 の対応を作る。失敗時の to,from には区間の中点順の対応を残す
    bool fit(const vector<int>& counts) {
        int k = ranges_.size();
        stable_sort(by_size_.begin(), by_size_.end(), [&](int a, int b) { return counts[a] < counts[b]; });
        slots_ = midpoint_order_;
        bool fits = true;
        for (int j = 0; j < k; ++j)
            if (gap(counts[by_size_[j]], ranges_[slots_[j]])) {
                fits = false;
                break;
            }
        if (!fits && !lower_order_.empty()) {
            fits = fit_inside(counts);
            if (!fits)
                slots_ = midpoint_order_;
        }
        save_order();
        return fits;
    }
    /// @brief 点を移さずに済む対応を優先し、難しい小規模な場合は孤立した組の個数違反を重く評価する
    template <class CenterDistance, class Stop>
    void align(const vector<int>& counts, CenterDistance squared, Stop stop) {
        if (fit(counts) || lower_order_.empty() || counts.size() > 80 || stop())
            return;
        int k = ranges_.size(), stride = hungarian_detail::padded<long long>(k);
        vector<double> separation(k, numeric_limits<double>::infinity());
        for (int a = 0; a < k; ++a) {
            if (stop())
                return;
            for (int b = 0; b < a; ++b) {
                double distance = squared(a, b);
                separation[a] = min(separation[a], distance);
                separation[b] = min(separation[b], distance);
            }
        }
        double maximum = *max_element(separation.begin(), separation.end());
        matrix_.resize((size_t)k * stride);
        for (int j = 0; j < k; ++j) {
            int c = by_size_[j];
            int weight = 64;
            if (maximum > 0 && isfinite(maximum))
                weight += int(192 * sqrt(separation[c] / maximum));
            for (int g = 0; g < k; ++g)
                matrix_[(size_t)j * stride + g] = (long long)weight * gap(counts[c], ranges_[g]);
        }
        auto assignment = hungarian_detail::solve(matrix_.data(), k, k, stride, stop);
        if (!assignment.empty()) {
            slots_.swap(assignment);
            save_order();
        }
    }
};
}
