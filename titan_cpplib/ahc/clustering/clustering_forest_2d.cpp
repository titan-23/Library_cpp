/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_forest_2d.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_forest.cpp"
#include "titan_cpplib/ahc/clustering/detail/euclidean_mst.cpp"
#include "titan_cpplib/ahc/clustering/detail/coordinates_2d.cpp"
using namespace std;

namespace titan23 {
namespace planar_forest_detail {
struct Geometry {
    const vector<IntegerPoint>& coordinates;

    double operator()(int i, int j) const {
        return sqrt((long double)euclidean_mst_detail::squared_distance(coordinates[i], coordinates[j]));
    }

    vector<pair<int, int>> minimum_spanning_tree(const vector<int>& members) const {
        vector<IntegerPoint> subset;
        subset.reserve(members.size());
        for (int i : members)
            subset.push_back(coordinates[i]);
        auto mesh = delaunay_triangulation(subset);
        vector<pair<int, int>> edges;
        edges.reserve(members.size() - 1);
        euclidean_mst_detail::visit_edges(mesh, [&](int a, int b, auto...) { edges.emplace_back(a, b); });
        return edges;
    }
};

inline ClusteringForestResult solve(const DelaunayResult& mesh, const vector<int>& sizes, double ms, uint32_t seed,
                                    clustering_forest_detail::Clock::time_point start) {
    const int n = mesh.input_to_point.size();
    vector<IntegerPoint> points(n);
    for (int i = 0; i < n; ++i)
        points[i] = mesh.points[mesh.input_to_point[i]];
    Geometry geometry{points};
    vector<pair<int, int>> mst;
    if (n)
        mst.reserve(n - 1);
    euclidean_mst_detail::visit_edges(mesh, [&](int a, int b, auto...) { mst.emplace_back(a, b); });
    vector<vector<int>> neighbors(n);
    if (chrono::duration<double, milli>(clustering_forest_detail::Clock::now() - start).count() < ms) {
        for (auto [a, b] : mesh.edges) {
            int i = mesh.point_to_input[a], j = mesh.point_to_input[b];
            neighbors[i].push_back(j);
            neighbors[j].push_back(i);
        }
        for (int i = 0; i < n; ++i) {
            int id = mesh.input_to_point[i], rep = mesh.point_to_input[id];
            if (i == rep)
                continue;
            // 同座標の点にも周囲への交換先を持たせる。複写する辺は 1 点あたり 8 本までとする。
            for (size_t j = 0; j < min<size_t>(8, mesh.neighbors[id].size()); ++j)
                neighbors[i].push_back(mesh.point_to_input[mesh.neighbors[id][j]]);
            neighbors[i].push_back(rep);
            neighbors[rep].push_back(i);
        }
    }
    return clustering_forest_detail::initialize(sizes, &neighbors, 0, geometry, ms, seed, &mst, start);
}
}

/// @brief 2 次元整数座標を指定サイズの組に分け、各組のユークリッド最小全域木を返す / 全点の MST は O(n log n)
inline ClusteringForestResult clustering_forest_2d(const vector<IntegerPoint>& points, const vector<int>& sizes,
                                                   double time_ms, uint32_t seed = 23) {
    auto start = clustering_forest_detail::Clock::now();
    if (!isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("clustering_forest_2d: invalid time limit");
    if (points.size() != (size_t)clustering_forest_detail::point_count(sizes))
        throw invalid_argument("clustering_forest_2d: sizes must sum to the point count");
    if (points.size() == sizes.size()) {
        ClusteringForestResult result;
        result.labels.resize(points.size());
        iota(result.labels.begin(), result.labels.end(), 0);
        return result;
    }
    return planar_forest_detail::solve(delaunay_triangulation(points), sizes, time_ms, seed, start);
}

/// @brief 点から get_x, get_y で int に収まる整数座標を取り出して指定サイズの森を返す
template <class Point, class X, class Y>
ClusteringForestResult clustering_forest_2d(const vector<Point>& points, const vector<int>& sizes, X get_x, Y get_y,
                                            double time_ms, uint32_t seed = 23) {
    auto start = clustering_forest_detail::Clock::now();
    if (!isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("clustering_forest_2d: invalid time limit");
    if (points.size() != (size_t)clustering_forest_detail::point_count(sizes))
        throw invalid_argument("clustering_forest_2d: sizes must sum to the point count");
    return planar_forest_detail::solve(delaunay_triangulation(points, get_x, get_y), sizes, time_ms, seed, start);
}

/// @brief 添字 0, 1 で参照できる整数座標からサイズ固定の森を作る
template <class Point>
ClusteringForestResult clustering_forest_2d(const vector<Point>& points, const vector<int>& sizes, double time_ms,
                                            uint32_t seed = 23) {
    return clustering_forest_2d(points, sizes, clustering_detail::Coordinate2D<0>{},
                                clustering_detail::Coordinate2D<1>{}, time_ms, seed);
}
}
