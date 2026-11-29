/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/singleton_pairs.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <tuple>
#include <vector>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
using namespace std;

namespace titan23::clustering_search_detail {
// n-k 本の最短辺が端点を共有しなければ、2 点組と単点だけで二乗誤差の下界に到達する
template <class Point, class Stop>
pair<vector<int>, bool> singleton_pairs(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                                        const vector<int>* initial, Stop stop) {
    int n = points.size(), k = ranges.size(), needed = n - k, d = points[0].size();
    if (needed < 1 || needed > 32 || 2 * needed > n)
        return {};
    vector<unsigned char> pair_group(k);
    int required = 0, allowed = 0;
    for (int c = 0; c < k; ++c) {
        if (ranges[c].lower > 2)
            return {};
        if (ranges[c].lower == 2) {
            pair_group[c] = 1;
            ++required;
        }
        allowed += ranges[c].upper >= 2;
    }
    if (required > needed || allowed < needed)
        return {};
    if (initial) {
        vector<int> counts(k);
        for (int c : *initial)
            ++counts[c];
        for (int c = 0; c < k && required < needed; ++c)
            if (!pair_group[c] && counts[c] == 2) {
                pair_group[c] = 1;
                ++required;
            }
    }
    for (int c = 0; c < k && required < needed; ++c)
        if (!pair_group[c] && ranges[c].upper >= 2) {
            pair_group[c] = 1;
            ++required;
        }
    int axis = 0;
    long double largest = -1;
    for (int a = 0; a < d; ++a) {
        long double lo = double(points[0][a]), hi = lo;
        for (int j = 1; j < min(n, 64); ++j) {
            long double x = double(points[(long long)j * n / min(n, 64)][a]);
            lo = min(lo, x);
            hi = max(hi, x);
        }
        if (hi - lo > largest) {
            largest = hi - lo;
            axis = a;
        }
    }
    vector<int> order(n);
    iota(order.begin(), order.end(), 0);
    sort(order.begin(), order.end(), [&](int i, int j) {
        return pair{double(points[i][axis]), i} < pair{double(points[j][axis]), j};
    });
    using Edge = tuple<long double, int, int>;
    auto edge = [&](int i, int j, long double bound = numeric_limits<long double>::infinity()) {
        long double squared = 0;
        for (int a = 0; a < d; ++a) {
            long double delta = (long double)double(points[i][a]) - double(points[j][a]);
            squared += delta * delta;
            if ((a & 3) == 3 && squared > bound)
                break;
        }
        return Edge{squared, min(i, j), max(i, j)};
    };
    vector<Edge> pairs;
    pairs.reserve(n / 2);
    for (int j = 1; j < n; j += 2)
        pairs.push_back(edge(order[j - 1], order[j]));
    partial_sort(pairs.begin(), pairs.begin() + needed, pairs.end());
    pairs.resize(needed);
    long double bound = get<0>(pairs.back());
    bool complete = true;
    vector<Edge> best;
    best.reserve(needed);
    if (bound > 0) {
        size_t examined = 0;
        for (int i = 0; i < n && complete; ++i) {
            if ((i & 63) == 0 && stop()) {
                complete = false;
                break;
            }
            long double x = double(points[order[i]][axis]);
            for (int j = i + 1; j < n; ++j) {
                long double delta = (long double)double(points[order[j]][axis]) - x;
                if (delta * delta > bound)
                    break;
                if ((examined++ & 255) == 0 && stop()) {
                    complete = false;
                    break;
                }
                auto e = edge(order[i], order[j], bound);
                if (get<0>(e) > bound)
                    continue;
                if ((int)best.size() < needed) {
                    best.push_back(e);
                    push_heap(best.begin(), best.end());
                } else if (e < best.front()) {
                    pop_heap(best.begin(), best.end());
                    best.back() = e;
                    push_heap(best.begin(), best.end());
                }
                if ((int)best.size() == needed)
                    bound = get<0>(best.front());
            }
        }
        sort(best.begin(), best.end());
    }
    vector<unsigned char> used(n);
    bool attained = bound == 0 && get<0>(pairs.back()) == 0;
    if ((int)best.size() == needed) {
        bool disjoint = true;
        for (auto [w, i, j] : best) {
            disjoint &= !used[i] && !used[j];
            used[i] = used[j] = 1;
        }
        if (disjoint) {
            long double first = 0, second = 0;
            for (auto e : best)
                first += get<0>(e);
            for (auto e : pairs)
                second += get<0>(e);
            if (first <= second) {
                pairs = move(best);
                attained = complete || first == 0;
            }
        }
    }
    vector<int> labels(n, -1), group_of_pair(needed, -1);
    vector<unsigned char> taken(k);
    if (initial)
        for (int q = 0; q < needed; ++q) {
            auto [w, i, j] = pairs[q];
            for (int point : {i, j}) {
                int c = (*initial)[point];
                if (pair_group[c] && !taken[c]) {
                    taken[c] = 1;
                    group_of_pair[q] = c;
                    break;
                }
            }
        }
    int next = 0;
    for (int q = 0; q < needed; ++q) {
        auto [w, i, j] = pairs[q];
        int c = group_of_pair[q];
        if (c < 0) {
            while (!pair_group[next] || taken[next])
                ++next;
            c = next++;
            taken[c] = 1;
        }
        labels[i] = labels[j] = c;
    }
    if (initial)
        for (int i = 0; i < n; ++i)
            if (labels[i] < 0) {
                int c = (*initial)[i];
                if (!taken[c]) {
                    labels[i] = c;
                    taken[c] = 1;
                }
            }
    next = 0;
    for (int& c : labels)
        if (c < 0) {
            while (taken[next])
                ++next;
            c = next++;
        }
    return {move(labels), attained};
}
}
