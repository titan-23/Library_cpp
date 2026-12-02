/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/hartigan.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/euclidean_kmeans.cpp"
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
using namespace std;

namespace titan23 {
using EuclideanClusteringResult = KMeansResult<vector<double>, double>;

namespace euclidean_kmeans_detail {
// 各組の先頭の点を原点に取り、平行移動量が大きい座標でも平均を計算する。
template <bool CheckInput = false, class Points>
EuclideanClusteringResult from_labels(const Points& points, const vector<int>& labels,
                                      const vector<ClusterSizeRange>& ranges) {
    if constexpr (CheckInput) {
        kmeans_detail::check_lloyd_input(points.size(), ranges.size(), 1);
        if (points[0].size() == 0 || points[0].size() > (size_t)numeric_limits<int>::max())
            throw invalid_argument("euclidean k-means: invalid point dimension");
    }
    int k = ranges.size(), d = points[0].size();
    if (labels.size() != points.size()) throw invalid_argument("clustering: invalid label count");
    vector<vector<double>> centers(k, vector<double>(d));
    vector<int> sizes(k), anchor(k);
    for (int i = 0; i < (int)labels.size(); ++i) {
        if constexpr (CheckInput)
            if (points[i].size() != (size_t)d)
                throw invalid_argument("euclidean k-means: dimensions must match");
        int c = labels[i];
        if (c < 0 || c >= k) throw invalid_argument("clustering: invalid label");
        if (sizes[c]++ == 0) anchor[c] = i;
        const auto& origin = points[anchor[c]];
        auto& center = centers[c];
        for (int a = 0; a < d; ++a) {
            double x = double(points[i][a]);
            if constexpr (CheckInput)
                if (!isfinite(x))
                    throw invalid_argument("euclidean k-means: coordinates must be finite doubles");
            center[a] += x - double(origin[a]);
        }
    }
    for (int c = 0; c < k; ++c) {
        if (sizes[c] < ranges[c].lower || sizes[c] > ranges[c].upper)
            throw invalid_argument("clustering: labels violate size constraints");
        for (int a = 0; a < d; ++a) centers[c][a] = double(points[anchor[c]][a]) + centers[c][a] / sizes[c];
    }
    double cost = 0;
    for (int i = 0; i < (int)labels.size(); ++i) cost += SquaredDistance{}(points[i], centers[labels[i]]);
    if (!isfinite(cost)) throw overflow_error("clustering: nonfinite total cost");
    return {labels, move(centers), move(sizes), cost, 0, false};
}

template <class Point, class Stop>
void hartigan(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, int passes,
              EuclideanClusteringResult& result, Stop stop, int first = 0) {
    if (passes == 0 || result.total_cost == 0 || stop())
        return;
    auto labels = result.labels;
    auto centers = result.centers;
    auto sizes = result.cluster_sizes;
    SquaredDistance squared;
    kmeans_detail::CenterGrid2D spatial;
    bool indexed = points[0].size() == 2 && centers.size() >= 64;
    if (indexed)
        spatial.assign(centers);
    bool changed = false;
    int iterations = 0;
    for (int pass = 0; pass < passes && !stop(); ++pass) {
        ++iterations;
        bool moved = false;
        for (int q = 0, i = first; q < (int)labels.size(); ++q, i = i + 1 == (int)labels.size() ? 0 : i + 1) {
            if ((q & 31) == 0 && stop())
                break;
            int src = labels[i], dst = src;
            if (sizes[src] <= ranges[src].lower) continue;
            double best = squared(points[i], centers[src]) * (double(sizes[src]) / (sizes[src] - 1));
            auto insertion = [&](int c) {
                if (sizes[c] == ranges[c].upper)
                    return numeric_limits<double>::infinity();
                return squared(points[i], centers[c]) * (double(sizes[c]) / (sizes[c] + 1.0));
            };
            if (indexed)
                dst = spatial.hartigan_destination(double(points[i][0]), double(points[i][1]), src, best, insertion);
            else
                for (int c = 0; c < (int)sizes.size(); ++c)
                    if (c != src) {
                        double add = insertion(c);
                        if (add < best) {
                            best = add;
                            dst = c;
                        }
                    }
            if (src == dst) continue;
            --sizes[src];
            ++sizes[dst];
            for (size_t a = 0; a < centers[src].size(); ++a) {
                centers[src][a] -= (double(points[i][a]) - centers[src][a]) / sizes[src];
                centers[dst][a] += (double(points[i][a]) - centers[dst][a]) / sizes[dst];
            }
            if (indexed) {
                spatial.update(src, centers[src][0], centers[src][1]);
                spatial.update(dst, centers[dst][0], centers[dst][1]);
            }
            labels[i] = dst;
            moved = changed = true;
        }
        if (!moved) break;
    }
    if (changed) {
        auto next = from_labels(points, labels, ranges);
        if (next.total_cost < result.total_cost) {
            next.iterations = result.iterations;
            result = move(next);
        }
    }
    result.iterations += iterations;
}
}

/// @brief 個数条件を満たす初期所属から Hartigan 法で逐次改善する / 1 周 O(nkd)
template<class Point>
EuclideanClusteringResult clustering_hartigan(const vector<Point>& points, const vector<int>& labels,
                                              const vector<ClusterSizeRange>& ranges, int passes = 5) {
    euclidean_kmeans_detail::check_points(points, ranges.size());
    check_clustering_size_ranges(points.size(), ranges);
    if (passes < 0) throw invalid_argument("clustering_hartigan: negative pass count");
    auto result = euclidean_kmeans_detail::from_labels(points, labels, ranges);
    euclidean_kmeans_detail::hartigan(points, ranges, passes, result, [] { return false; });
    return result;
}
}
