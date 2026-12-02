/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/euclidean_mst.cpp
#pragma once
#include "titan_cpplib/geometry/delaunay_triangulation.cpp"
#include "titan_cpplib/ds/union_find.cpp"
using namespace std;

namespace titan23::euclidean_mst_detail {
struct Edge {
    int point1;
    int point2;
    __int128 squared_distance;
};

inline __int128 squared_distance(const IntegerPoint& a, const IntegerPoint& b) {
    __int128 dx = (__int128)a.x - b.x;
    __int128 dy = (__int128)a.y - b.y;
    return dx * dx + dy * dy;
}

// 重複点を結ぶ辺とドロネー辺から、ユークリッド MST の辺を Kruskal 順に列挙する。
// visit には元の点番号・二乗距離・併合前の両根・併合後の根と個数を渡す。
template <class Visit> void visit_edges(const DelaunayResult& delaunay, Visit visit) {
    int n = delaunay.input_to_point.size();
    if (n <= 1)
        return;
    UnionFind components(n);
    auto offer = [&](int u, int v, __int128 square) {
        int a = components.root(u), b = components.root(v);
        if (a == b)
            return;
        components.unite(a, b);
        int root = components.root(a);
        visit(u, v, square, a, b, root, components.size(root));
    };
    for (int i = 0; i < n; ++i) {
        int rep = delaunay.point_to_input[delaunay.input_to_point[i]];
        if (i != rep)
            offer(rep, i, 0);
    }
    vector<Edge> edges;
    edges.reserve(delaunay.edges.size());
    for (auto [point1, point2] : delaunay.edges) {
        edges.push_back({point1, point2, squared_distance(delaunay.points[point1], delaunay.points[point2])});
    }
    sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
        if (a.squared_distance != b.squared_distance)
            return a.squared_distance < b.squared_distance;
        return pair(a.point1, a.point2) < pair(b.point1, b.point2);
    });
    for (const auto& edge : edges)
        offer(delaunay.point_to_input[edge.point1], delaunay.point_to_input[edge.point2], edge.squared_distance);
    if (components.group_count() != 1)
        throw logic_error("euclidean MST: disconnected Delaunay graph");
}
}
