/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/axis_seed_2d.cpp
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <optional>
#include <queue>
#include <vector>
#include "titan_cpplib/alg/random.cpp"
using namespace std;
namespace titan23::clustering_search_detail {
// 粗い格子で同じ区画に入る点対の割合から、点の集中を見積もる
template <class Point> bool concentrated_2d(const vector<Point>& points, uint32_t seed) {
    int n = points.size(), m = min(n, 512);
    array<array<double, 2>, 512> x;
    array<double, 2> lo{numeric_limits<double>::infinity(), numeric_limits<double>::infinity()}, hi{-lo[0], -lo[1]};
    Random random(seed ^ 311057u);
    for (int j = 0; j < m; ++j) {
        int i = m == n ? j : random.randrange(n);
        for (int a = 0; a < 2; ++a) {
            x[j][a] = points[i][a];
            lo[a] = min(lo[a], x[j][a]);
            hi[a] = max(hi[a], x[j][a]);
        }
    }
    array<int, 64> counts{};
    int pairs = 0;
    for (int i = 0; i < m; ++i) {
        int cell = 0;
        for (int a = 0; a < 2; ++a) {
            if (!isfinite(hi[a] - lo[a]))
                return false;
            double z = hi[a] == lo[a] ? 0 : (x[i][a] - lo[a]) / (hi[a] - lo[a]);
            cell = cell * 8 + min(7, int(8 * z));
        }
        pairs += counts[cell]++;
    }
    return 2LL * 64 * pairs > 1.65 * m * (m - 1);
}

// 標本の二乗誤差が大きく減る区間を順に分割し、全点は分割木を一度たどって割り当てる
template <class Point> optional<vector<int>> axis_seed_2d(const vector<Point>& points, int k, uint32_t seed) {
    const int n = points.size(), d = 2, s = min<int64_t>(n, max(192LL, 12LL * k));
    if (2LL * k - 1 > numeric_limits<int>::max())
        return nullopt;
    vector<int> ids(n), labels(n, -1);
    iota(ids.begin(), ids.end(), 0);
    Random random(seed);
    for (int j = 0; j < s; ++j)
        swap(ids[j], ids[random.randrange(j, n)]);
    struct Node {
        int l, r, mid = 0, axis = 0, child = -1, label = -1;
        double threshold = 0;
    };
    vector<Node> tree;
    tree.reserve(2 * (size_t)k);
    priority_queue<pair<double, int>> priority;
    array<double, 2> mean{}, squares{};
    array<double, 64> sample;
    auto create = [&](int l, int r) {
        int m = r - l, id = tree.size();
        tree.push_back({l, r});
        if (m <= 1)
            return true;
        auto& node = tree.back();
        fill(mean.begin(), mean.end(), 0);
        fill(squares.begin(), squares.end(), 0);
        const auto& origin = points[ids[l]];
        for (int j = l; j < r; ++j)
            for (int a = 0; a < d; ++a) {
                double v = double(points[ids[j]][a]) - double(origin[a]);
                mean[a] += v;
                squares[a] += v * v;
            }
        int axis = 0;
        for (int a = 0; a < d; ++a) {
            squares[a] -= mean[a] * (mean[a] / m);
            if (!isfinite(squares[a]))
                return false;
            if (squares[a] > squares[axis])
                axis = a;
        }
        int h = min(64, m);
        for (int t = 0; t < h; ++t)
            sample[t] = double(points[ids[l + (int64_t)t * m / h]][axis]) - double(origin[axis]);
        sort(sample.begin(), sample.begin() + h);
        double average = accumulate(sample.begin(), sample.begin() + h, 0.0) / h, prefix = 0, best = -1;
        int cut = h / 2;
        for (int t = 1; t < h; ++t) {
            prefix += sample[t - 1] - average;
            if (t < max(1, h / 32) || h - t < max(1, h / 32))
                continue;
            double value = (prefix / t) * (prefix / (h - t));
            if (value > best || (value == best && abs(2 * t - h) < abs(2 * cut - h))) {
                best = value;
                cut = t;
            }
        }
        node.axis = axis;
        node.threshold = double(origin[axis]) + midpoint(sample[cut - 1], sample[cut]);
        auto less = [&](int i) { return double(points[i][axis]) <= node.threshold; };
        int mid = partition(ids.begin() + l, ids.begin() + r, less) - ids.begin();
        if (mid == l || mid == r) {
            mid = l + m / 2;
            nth_element(ids.begin() + l, ids.begin() + mid, ids.begin() + r,
                        [&](int a, int b) { return double(points[a][axis]) < double(points[b][axis]); });
            node.threshold = double(points[ids[mid]][axis]);
        }
        node.mid = mid;
        double left = 0;
        for (int j = l; j < mid; ++j)
            left += double(points[ids[j]][axis]) - double(origin[axis]);
        left -= (mid - l) * (mean[axis] / m);
        double gain = (left / (mid - l)) * (left / (r - mid)) * m;
        if (!isfinite(gain))
            return false;
        priority.emplace(gain, id);
        return true;
    };
    if (!create(0, s))
        return nullopt;
    while (tree.size() < 2 * (size_t)k - 1) {
        int id = priority.top().second;
        priority.pop();
        auto v = tree[id];
        tree[id].child = tree.size();
        if (!create(v.l, v.mid) || !create(v.mid, v.r))
            return nullopt;
    }
    int label = 0;
    for (auto& v : tree)
        if (v.child < 0) {
            v.label = label++;
            for (int j = v.l; j < v.r; ++j)
                labels[ids[j]] = v.label;
        }
    for (int i = 0; i < n; ++i)
        if (labels[i] < 0) {
            int v = 0;
            while (tree[v].child >= 0)
                v = tree[v].child + (double(points[i][tree[v].axis]) > tree[v].threshold);
            labels[i] = tree[v].label;
        }
    return labels;
}
}
