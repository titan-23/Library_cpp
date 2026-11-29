/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_flow_refine.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_assignment.cpp"
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
using namespace std;

namespace titan23 {
/// @brief 各点の近い中心への辺を使い、実行可能な所属を再割当・中心更新で改善する
/// flow_cost(point,center) は非負整数。exact は各反復の固定中心に対する整数費用の最適化を指定する
template<class Point, class FlowCost>
EuclideanClusteringResult clustering_flow_refine(const vector<Point>& points, const vector<int>& labels,
    const vector<ClusterSizeRange>& ranges, FlowCost flow_cost, int neighbors = 4, int max_iterations = 5,
    bool exact = false) {
    euclidean_kmeans_detail::check_points(points, ranges.size());
    check_clustering_size_ranges(points.size(), ranges);
    if (neighbors < 0 || max_iterations < 0) throw invalid_argument("clustering_flow_refine: negative limit");
    auto result = euclidean_kmeans_detail::from_labels(points, labels, ranges);
    int n = points.size(), k = ranges.size();
    int keep = min(neighbors, k);
    const bool dense = exact || keep == k;
    vector<vector<int>> candidates(dense ? 0 : n);
    vector<pair<long long, int>> order(k);
    for (int iteration = 0; iteration < max_iterations && result.total_cost > 0; ++iteration) {
        auto cost = [&](int i, int c) {
            long long value = kmeans_detail::evaluate_flow_cost(points[i], result.centers[c], flow_cost);
            if (value < 0)
                throw domain_error("clustering_flow_refine: negative flow cost");
            return value;
        };
        for (int i = 0; !dense && i < n; ++i) {
            candidates[i].clear();
            if (keep == 0) continue;
            for (int c = 0; c < k; ++c)
                order[c] = {kmeans_detail::evaluate_flow_cost(i, c, cost), c};
            nth_element(order.begin(), order.begin() + keep, order.end());
            for (int j = 0; j < keep; ++j) candidates[i].push_back(order[j].second);
        }
        vector<int> labels_next;
        if (dense)
            labels_next = clustering_auction_assignment(n, ranges, cost).labels;
        else
            labels_next = clustering_assign_candidates(result.labels, ranges, candidates, cost).labels;
        ++result.iterations;
        if (labels_next == result.labels)
            break;
        auto next = euclidean_kmeans_detail::from_labels(points, labels_next, ranges);
        if (next.total_cost >= result.total_cost) break;
        next.iterations = result.iterations;
        result = move(next);
    }
    return result;
}
}
