/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_crossover.cpp
#pragma once
#include <span>
#include <numeric>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/alg/random.cpp"
#include "titan_cpplib/graph/hungarian.cpp"
using namespace std;

namespace titan23 {
/// @brief 親の所属が異なる点を、任意の部分集合を採用できる移動列に分ける / O(n+k)
/// visit は同時に変更する点番号の列を受け取る。移動元は from、移動先は to で与えられる
template <class Visit>
void for_each_clustering_exchange(const vector<int>& from, const vector<int>& to, int k, Random& random, Visit visit) {
    if (from.size() != to.size() || k <= 0 || from.size() > (size_t)numeric_limits<int>::max())
        throw invalid_argument("clustering crossover: invalid dimensions");
    struct Edge {
        int to, point;
    };
    int extra = k;
    vector<vector<Edge>> out((size_t)k + 1);
    vector<int> balance(k);
    for (int i = 0; i < (int)from.size(); ++i) {
        int a = from[i], b = to[i];
        if (a < 0 || b < 0 || a >= k || b >= k)
            throw invalid_argument("clustering crossover: invalid label");
        if (a != b) {
            out[a].push_back({b, i});
            ++balance[a];
            --balance[b];
        }
    }
    // 点数が減る組には補助頂点から入り、点数が増える組から補助頂点に戻る。
    for (int c = 0; c < k; ++c) {
        for (int j = 0; j < balance[c]; ++j)
            out[extra].push_back({c, -1});
        for (int j = 0; j < -balance[c]; ++j)
            out[c].push_back({extra, -1});
    }
    for (auto& edges : out)
        random.shuffle(edges);
    vector<int> position((size_t)k + 1, -1), vertices, path, exchange;
    for (size_t first = 0; first < out.size(); ++first)
        if (!out[first].empty()) {
            vertices.assign(1, first);
            path.clear();
            position[first] = 0;
            while (!out[vertices.back()].empty()) {
                auto& edges = out[vertices.back()];
                Edge edge = edges.back();
                edges.pop_back();
                int start = position[edge.to];
                if (start < 0) {
                    position[edge.to] = vertices.size();
                    vertices.push_back(edge.to);
                    path.push_back(edge.point);
                    continue;
                }
                exchange.clear();
                for (int j = start; j < (int)path.size(); ++j)
                    if (path[j] >= 0)
                        exchange.push_back(path[j]);
                if (edge.point >= 0)
                    exchange.push_back(edge.point);
                visit(span<const int>(exchange));
                while ((int)vertices.size() > start + 1) {
                    position[vertices.back()] = -1;
                    vertices.pop_back();
                    path.pop_back();
                }
            }
            position[first] = -1;
        }
}

/// @brief 2 個の実行可能な所属を交叉する。子の各組の点数は両親の点数の間に収まる / O(n+k)
inline vector<int> clustering_crossover(const vector<int>& a, const vector<int>& b, int k, uint32_t seed = 23) {
    auto labels = a;
    Random random(seed);
    for_each_clustering_exchange(a, b, k, random, [&](span<const int> exchange) {
        if (random.randrange(2))
            for (int i : exchange)
                labels[i] = b[i];
    });
    return labels;
}

namespace clustering_crossover_detail {
// 各組が範囲を満たす入れ替えの中で、親どうしで所属が一致する点を最大化する。
template <class Stop>
vector<int> align(const vector<int>& a, const vector<int>& b, const vector<ClusterSizeRange>& ranges, Stop stop) {
    int n = a.size(), k = ranges.size(), stride = hungarian_detail::padded<long long>(k);
    vector<long long> overlap((size_t)k * stride);
    vector<int> count(k);
    for (int i = 0; i < n; ++i) {
        --overlap[(size_t)b[i] * stride + a[i]];
        ++count[b[i]];
    }
    for (int j = 0; j < k; ++j)
        for (int c = 0; c < k; ++c)
            if (count[j] < ranges[c].lower || count[j] > ranges[c].upper)
                overlap[(size_t)j * stride + c] = (long long)n + 1;
    auto mapping = hungarian_detail::solve(overlap.data(), k, k, stride, stop);
    if (mapping.empty())
        return {};
    vector<int> labels(n);
    for (int i = 0; i < n; ++i)
        labels[i] = mapping[b[i]];
    return labels;
}
}
}
