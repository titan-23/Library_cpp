/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/euclidean_single_linkage.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>
#include "titan_cpplib/ahc/clustering/hierarchical_clustering.cpp"
#include "titan_cpplib/ahc/clustering/detail/euclidean_mst.cpp"
using namespace std;
namespace titan23 {
namespace euclidean_single_linkage_internal {
inline HierarchicalClusteringResult build_result(int n, const DelaunayResult& delaunay) {
    HierarchicalClusteringResult result;
    result.point_count = n;
    if (n <= 1)
        return result;
    if ((int64_t)n * 2 - 2 > numeric_limits<int>::max())
        throw length_error("euclidean_single_linkage_2d: too many merge nodes");
    result.merges.reserve(n - 1);
    vector<int> node(n), first(n);
    iota(node.begin(), node.end(), 0);
    first = node;
    euclidean_mst_detail::visit_edges(delaunay, [&](int, int, __int128 square, int a, int b, int root, int count) {
        if (first[a] > first[b])
            swap(a, b);
        int left = node[a], right = node[b];
        first[root] = first[a];
        node[root] = n + (int)result.merges.size();
        result.merges.push_back({left, right, sqrt((long double)square), count});
    });
    return result;
}

}

/// @brief 2 次元の整数座標の点をユークリッド距離の単連結法で併合し、併合の列を返す / O(n log n)
/// 同じ座標の点は距離 0 で先に併合する
inline HierarchicalClusteringResult euclidean_single_linkage_2d(const vector<IntegerPoint>& points) {
    if (points.size() > (size_t)numeric_limits<int>::max()) throw invalid_argument("euclidean_single_linkage_2d: points.size() must fit in int");
    return euclidean_single_linkage_internal::build_result((int)points.size(), delaunay_triangulation(points));
}

/// @brief get_x, get_y で取り出した整数座標について単連結法の併合の列を返す / O(n log n)
/// 座標は int に収まること / 収まらない場合は invalid_argument を投げる
template <class Point, class GetX, class GetY>
HierarchicalClusteringResult euclidean_single_linkage_2d(const vector<Point>& points, GetX get_x, GetY get_y) {
    if (points.size() > (size_t)numeric_limits<int>::max()) throw invalid_argument("euclidean_single_linkage_2d: points.size() must fit in int");
    return euclidean_single_linkage_internal::build_result((int)points.size(), delaunay_triangulation(points, get_x, get_y));
}
}
