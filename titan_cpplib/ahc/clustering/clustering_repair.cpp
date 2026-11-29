/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_repair.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <functional>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
using namespace std;

namespace titan23 {
namespace clustering_repair_detail {
template<class Cost, class Stop>
optional<vector<int>> repair(vector<int> labels, const vector<ClusterSizeRange>& ranges, Cost& cost, Stop stop) {
    if (labels.size() > (size_t)numeric_limits<int>::max()) throw length_error("clustering: too many points");
    int n = labels.size(), k = ranges.size();
    check_clustering_size_ranges(n, ranges);
    vector<int> sizes(k), target(k);
    for (int c : labels) {
        if (c < 0 || c >= k) throw invalid_argument("clustering: invalid label");
        ++sizes[c];
    }
    for (int c = 0; c < k; ++c) target[c] = clamp(sizes[c], ranges[c].lower, ranges[c].upper);
    if (sizes == target) return labels;
    long long extra = n - accumulate(target.begin(), target.end(), 0LL);
    for (int c = 0; c < k && extra; ++c) {
        int change = clamp(extra, (long long)ranges[c].lower - target[c], (long long)ranges[c].upper - target[c]);
        target[c] += change;
        extra -= change;
    }
    vector<int> donors;
    vector<long double> old_cost(n);
    for (int i = 0; i < n; ++i) if (sizes[labels[i]] > target[labels[i]]) {
        donors.push_back(i);
        old_cost[i] = cost(i, labels[i]);
    }
    vector<pair<long double, int>> candidates;
    candidates.reserve(donors.size());
    for (int c = 0; c < k; ++c) if (sizes[c] < target[c]) {
        if (stop()) return nullopt;
        candidates.clear();
        for (int i : donors) if (sizes[labels[i]] > target[labels[i]]) {
            long double delta = (long double)cost(i, c) - old_cost[i];
            if (!isfinite(delta)) throw domain_error("clustering: nonfinite assignment cost difference");
            candidates.emplace_back(delta, i);
        }
        make_heap(candidates.begin(), candidates.end(), greater<>{});
        while (sizes[c] < target[c]) {
            pop_heap(candidates.begin(), candidates.end(), greater<>{});
            int i = candidates.back().second;
            candidates.pop_back();
            if (sizes[labels[i]] == target[labels[i]]) continue;
            --sizes[labels[i]];
            ++sizes[c];
            labels[i] = c;
        }
    }
    return labels;
}
}

/// @brief 初期所属を点数の制約内に直す / cost(i,c) は点 i を組 c に置く費用。実行可能なら所属を維持する
template<class Cost>
vector<int> repair_clustering_labels(vector<int> labels, const vector<ClusterSizeRange>& ranges, Cost cost) {
    return *clustering_repair_detail::repair(move(labels), ranges, cost, [] { return false; });
}
}
