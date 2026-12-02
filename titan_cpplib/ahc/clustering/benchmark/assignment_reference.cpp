/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/assignment_reference.cpp
#pragma once
#include <atcoder/mincostflow>
#include "titan_cpplib/ahc/clustering/kmeans_balanced.cpp"
using namespace std;
namespace titan23::clustering_benchmark_detail {
// 各クラスタの点数が ranges に収まる割り当てのうち、flow_cost の総和が最小のものを最小費用流で求める
template <class Point, class Center, class FlowCostFn>
void reference_flow(const vector<Point>& points, const vector<Center>& centers, const vector<ClusterSizeRange>& ranges,
                    vector<int>& labels, vector<int>& counts, FlowCostFn& flow_cost,
                    const vector<vector<int>>* candidates = nullptr) {
    int n = points.size(), cluster_count = centers.size();
    int source = n + cluster_count;
    int extra = source + 1;
    int sink = source + 2;
    int node_count = sink + 1;
    constexpr __int128 acl_cost_limit = (__int128)8000000000000000000LL + 1000;
    atcoder::mcf_graph<int, long long> graph(node_count);
    vector<size_t> offsets((size_t)n + 1);
    vector<int> columns;
    for (int i = 0; i < n; ++i)
        graph.add_edge(source, i, 1, 0);
    for (int i = 0; i < n; ++i) {
        int length = candidates ? (*candidates)[i].size() : cluster_count;
        for (int col = 0; col < length; ++col) {
            int j = candidates ? (*candidates)[i][col] : col;
            long long value = kmeans_detail::evaluate_flow_cost(points[i], centers[j], flow_cost);
            if (value < 0)
                throw domain_error("kmeans_balanced: flow_cost must be nonnegative");
            if ((__int128)value * node_count > acl_cost_limit)
                throw overflow_error("kmeans_balanced: flow cost is too large");
            graph.add_edge(i, n + j, 1, value);
            columns.push_back(j);
        }
        offsets[i + 1] = columns.size();
    }
    int lower_sum = 0;
    for (int j = 0; j < cluster_count; ++j) {
        lower_sum += ranges[j].lower;
        graph.add_edge(n + j, sink, ranges[j].lower, 0);
        graph.add_edge(n + j, extra, ranges[j].upper - ranges[j].lower, 0);
    }
    graph.add_edge(extra, sink, n - lower_sum, 0);
    auto result = graph.flow(source, sink, n);
    if (result.first != n)
        throw runtime_error("kmeans_balanced: no feasible assignment");
    labels.assign(n, -1);
    counts.assign(cluster_count, 0);
    for (int i = 0; i < n; ++i)
        for (size_t e = offsets[i]; e < offsets[i + 1]; ++e)
            if (graph.get_edge(n + e).flow) {
                labels[i] = columns[e];
                ++counts[labels[i]];
                break;
            }
    for (int label : labels)
        if (label == -1)
            throw logic_error("kmeans_balanced: a point was not assigned");
}

}
