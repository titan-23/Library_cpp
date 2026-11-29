/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/ahc045_case.cpp
#pragma once
#include <array>
#include <cmath>
#include <istream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>
using namespace std;
namespace ahc045_benchmark_detail {
using Point = array<double, 2>;
using Edge = pair<int, int>;
// 完全グラフで Prim 法を行う。探索中は推定長だけを使用する。
inline double tree(const vector<int>& group, const vector<Point>& points, vector<Edge>* edges = nullptr) {
    int count = group.size();
    vector<double> nearest(count, numeric_limits<double>::infinity());
    vector<int> parent(count, -1);
    nearest[0] = 0;
    double total = 0;
    for (int step = 0; step < count; ++step) {
        int j = -1;
        for (int i = 0; i < count; ++i)
            if (nearest[i] >= 0 && (j == -1 || nearest[i] < nearest[j]))
                j = i;
        total += sqrt(nearest[j]);
        if (edges && parent[j] != -1)
            edges->emplace_back(group[j], group[parent[j]]);
        nearest[j] = -1;
        for (int i = 0; i < count; ++i)
            if (nearest[i] >= 0) {
                auto& a = points[group[i]];
                auto& b = points[group[j]];
                double dx = a[0] - b[0], dy = a[1] - b[1];
                double sq = dx * dx + dy * dy;
                if (sq < nearest[i]) {
                    nearest[i] = sq;
                    parent[i] = j;
                }
            }
    }
    return total;
}

// 解の辺を確定した後にだけ真の座標を読む
inline long long score(istream& input, int n, const vector<Edge>& edges) {
    vector<Point> truth(n);
    for (auto& p : truth)
        if (!(input >> p[0] >> p[1]))
            throw invalid_argument("missing true AHC045 coordinates");
    long long length = 0;
    for (auto [a, b] : edges)
        length += (long long)hypot(truth[a][0] - truth[b][0], truth[a][1] - truth[b][1]);
    return length;
}
}
