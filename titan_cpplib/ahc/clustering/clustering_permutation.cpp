/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_permutation.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_partition.cpp"
#include "titan_cpplib/graph/hungarian.cpp"
using namespace std;

namespace titan23 {
template <class Value> struct ClusteringPermutation {
    vector<int> points, sources, incoming;
    Value previous_cost{}, proposed_cost{};

    /// @brief 採択した置換を適用する。対象点が既に別の組へ移った場合は反映前に例外を投げる
    void apply(ClusteringPartition& part) const {
        int m = points.size();
        if (sources.size() != points.size() || incoming.size() != points.size())
            throw invalid_argument("clustering permutation: invalid dimensions");
        vector<unsigned char> seen(m);
        for (int i = 0; i < m; ++i) {
            int j = incoming[i], v = points[i];
            if (v < 0 || v >= part.point_count() || sources[i] != part.label(v) || j < 0 || j >= m || seen[j])
                throw invalid_argument("clustering permutation: invalid proposal");
            seen[j] = 1;
        }
        auto groups = sources;
        sort(groups.begin(), groups.end());
        if (adjacent_find(groups.begin(), groups.end()) != groups.end())
            throw invalid_argument("clustering permutation: groups must be distinct");
        fill(seen.begin(), seen.end(), 0);
        for (int i = 0; i < m; ++i)
            if (!seen[i]) {
                seen[i] = 1;
                for (int j = incoming[i]; j != i; j = incoming[j]) {
                    part.swap_points(points[i], points[j]);
                    seen[j] = 1;
                }
            }
    }
};

/// @brief 異なる組から 1 点ずつ選び、その置換のうち各組の cost(group,removed,added) の和が最小のものを返す
/// 選択点数 m について評価関数 m² 回、割当 O(m³)。整数の中間コストは 128 bit を使用する
template <class Cost>
auto best_clustering_permutation(const ClusteringPartition& part, const vector<int>& points, Cost cost) {
    using Raw = remove_cvref_t<invoke_result_t<Cost&, int, int, int>>;
    using Value = conditional_t<is_integral_v<Raw>, __int128, Raw>;
    if (points.size() > (size_t)part.cluster_count())
        throw invalid_argument("clustering permutation: too many groups");
    int m = points.size();
    ClusteringPermutation<Value> result;
    result.points = points;
    result.sources.reserve(m);
    for (int i : points) {
        if (i < 0 || i >= part.point_count())
            throw out_of_range("clustering permutation: invalid point");
        result.sources.push_back(part.label(i));
    }
    auto groups = result.sources;
    sort(groups.begin(), groups.end());
    if (adjacent_find(groups.begin(), groups.end()) != groups.end())
        throw invalid_argument("clustering permutation: groups must be distinct");
    if (!m)
        return result;
    if (m > numeric_limits<int>::max() - SimdVec<Value>::LANES + 1)
        throw length_error("clustering permutation: matrix too large");
    int stride = hungarian_detail::padded<Value>(m);
    if ((size_t)m > vector<Value>().max_size() / (size_t)stride)
        throw length_error("clustering permutation: matrix too large");
    vector<Value> matrix((size_t)m * stride);
    for (int i = 0; i < m; ++i) {
        for (int j = 0; j < m; ++j) {
            Value value = cost(result.sources[i], points[i], points[j]);
            if constexpr (is_floating_point_v<Value>)
                if (!isfinite(value))
                    throw domain_error("clustering permutation: nonfinite cost");
            matrix[(size_t)i * stride + j] = value;
        }
        result.previous_cost += matrix[(size_t)i * stride + i];
    }
    result.incoming = hungarian_detail::solve(matrix.data(), m, m, stride);
    for (int i = 0; i < m; ++i)
        result.proposed_cost += matrix[(size_t)i * stride + result.incoming[i]];
    return result;
}
}
