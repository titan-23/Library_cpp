/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/single_linkage.cpp
#pragma once
#include <concepts>
#include <span>
#include <tuple>
#include "titan_cpplib/ahc/clustering/hierarchical_clustering.cpp"
#include "titan_cpplib/ds/union_find.cpp"
using namespace std;

namespace titan23 {
namespace single_linkage_detail {
inline void check_count(int n) {
    if (n < 0)
        throw invalid_argument("single linkage: negative point count");
    if (n && 2LL * n - 2 > numeric_limits<int>::max())
        throw length_error("single linkage: too many merge nodes");
}

// 距離の昇順に辺を追加するたび、別の成分がつながった高さを併合木に記録する
template <class Weight> HierarchicalClusteringResult kruskal(int n, vector<tuple<int, int, Weight>>& edges) {
    check_count(n);
    for (auto [a, b, w] : edges) {
        if (a < 0 || a >= n || b < 0 || b >= n || !isfinite((long double)w) || w < 0)
            throw invalid_argument("single linkage: invalid edge");
    }
    sort(edges.begin(), edges.end(), [](const auto& x, const auto& y) {
        return tie(get<2>(x), get<0>(x), get<1>(x)) < tie(get<2>(y), get<0>(y), get<1>(y));
    });
    HierarchicalClusteringResult result;
    result.point_count = n;
    if (n <= 1)
        return result;
    result.merges.reserve(n - 1);
    UnionFind sets(n);
    vector<int> node(n), first(n);
    iota(node.begin(), node.end(), 0);
    first = node;
    for (auto [i, j, w] : edges) {
        int a = sets.root(i), b = sets.root(j);
        if (a == b)
            continue;
        if (first[a] > first[b])
            swap(a, b);
        int left = node[a], right = node[b];
        sets.unite(a, b);
        int root = sets.root(a);
        first[root] = first[a];
        node[root] = n + (int)result.merges.size();
        result.merges.push_back({left, right, (long double)w, sets.size(root)});
        if ((int)result.merges.size() == n - 1)
            break;
    }
    if ((int)result.merges.size() != n - 1)
        throw invalid_argument("single linkage: disconnected edge set");
    return result;
}
}

/// @brief 連結な無向グラフの辺 (u,v,重み) から単連結法の併合木を作る / O(E log E) 時間、O(n+E) メモリ
template <class Weight>
HierarchicalClusteringResult single_linkage_from_edges(int n, vector<tuple<int, int, Weight>> edges) {
    return single_linkage_detail::kruskal(n, edges);
}

/// @brief 点を追加しながら単連結法の併合の高さを保持する / SLINK、追加メモリ O(n)
template <class Weight = double> class SingleLinkageBuilder {
    static_assert(is_arithmetic_v<Weight> && !is_same_v<Weight, bool>);
    vector<int> parent_;
    vector<Weight> height_, work_;

public:
    /// @brief 空の状態を作る。予定している点数を渡すと、追加時の配列の再確保を省ける
    explicit SingleLinkageBuilder(int expected_points = 0) {
        single_linkage_detail::check_count(expected_points);
        parent_.reserve(expected_points);
        height_.reserve(expected_points);
        work_.reserve(expected_points);
    }

    /// @brief 追加済みの点数を返す / O(1)
    int point_count() const { return parent_.size(); }

    /// @brief 新しい点を末尾に追加する。distance(j) は以前の点 j までの距離 / O(n) 時間、距離評価 n 回
    template <class Distance>
    requires invocable<Distance&, int>
    void append(Distance distance) {
        using Raw = remove_cvref_t<invoke_result_t<Distance&, int>>;
        int n = point_count();
        single_linkage_detail::check_count(n + 1);
        work_.resize(n);
        for (int j = 0; j < n; ++j) {
            auto input = distance(j);
            if constexpr (is_integral_v<Weight>) {
                static_assert(is_integral_v<Raw> && sizeof(Raw) <= 8);
                __int128 value = input;
                if (value < 0 || value > numeric_limits<Weight>::max())
                    throw invalid_argument("SLINK: invalid integer distance");
                work_[j] = Weight(value);
            } else {
                long double value = input;
                if (!(value >= 0) || !isfinite(value) || value > numeric_limits<Weight>::max())
                    throw invalid_argument("SLINK: invalid distance");
                work_[j] = Weight(value);
            }
        }
        if (parent_.size() == parent_.capacity() || height_.size() == height_.capacity()) {
            size_t capacity = min<size_t>((size_t)numeric_limits<int>::max() / 2 + 1, 2 * parent_.size() + 1);
            parent_.reserve(capacity);
            height_.reserve(capacity);
        }
        parent_.push_back(n);
        height_.push_back(numeric_limits<Weight>::has_infinity ? numeric_limits<Weight>::infinity()
                                                               : numeric_limits<Weight>::max());
        // 既存の各リンクの高さと、新しい点を経由する結合の高さを比較する
        for (int j = 0; j < n; ++j) {
            int p = parent_[j];
            if (height_[j] >= work_[j]) {
                work_[p] = min(work_[p], height_[j]);
                height_[j] = work_[j];
                parent_[j] = n;
            } else
                work_[p] = min(work_[p], work_[j]);
        }
        for (int j = 0; j < n; ++j)
            if (height_[j] >= height_[parent_[j]])
                parent_[j] = n;
    }

    /// @brief 以前の全点までの距離を点番号順に渡して 1 点追加する / O(n)
    void append(span<const Weight> distances) {
        if (distances.size() != parent_.size())
            throw invalid_argument("SLINK: incorrect number of distances");
        append([&](int j) { return distances[j]; });
    }

    /// @brief 現時点の併合を距離の昇順に返す。その後も点を追加できる / O(n log n)
    HierarchicalClusteringResult result() const {
        int n = point_count();
        vector<tuple<int, int, Weight>> edges;
        if (n)
            edges.reserve(n - 1);
        for (int j = 0; j + 1 < n; ++j)
            edges.emplace_back(j, parent_[j], height_[j]);
        return single_linkage_detail::kruskal(n, edges);
    }
};

/// @brief 任意の対称な非負距離から単連結法の併合木を作る / 距離関数 n(n-1)/2 回、O(n²) 時間、O(n) メモリ
template <class Distance> HierarchicalClusteringResult single_linkage_by_index(int n, Distance distance) {
    using Raw = remove_cvref_t<invoke_result_t<Distance&, int, int>>;
    using Weight = conditional_t<is_arithmetic_v<Raw> && !is_same_v<Raw, bool>, Raw, long double>;
    SingleLinkageBuilder<Weight> builder(n);
    for (int i = 0; i < n; ++i)
        builder.append([&](int j) { return distance(j, i); });
    return builder.result();
}

/// @brief 距離関数を点の組に適用して単連結法の併合木を返す / O(n²) 時間、O(n) メモリ
template <class Point, class Distance>
HierarchicalClusteringResult single_linkage(const vector<Point>& points, Distance distance) {
    if (points.size() > (size_t)numeric_limits<int>::max())
        throw length_error("single linkage: too many points");
    return single_linkage_by_index((int)points.size(), [&](int a, int b) { return distance(points[a], points[b]); });
}
}
