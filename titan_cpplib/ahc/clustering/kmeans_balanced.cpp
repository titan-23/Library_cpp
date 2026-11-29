/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/kmeans_balanced.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/dynamic_clustering_assignment.cpp"
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/ahc/clustering/kmeans.cpp"
using namespace std;
namespace titan23 {
/// @brief kmeans_balanced 系の関数の結果 / 反復中で total_cost が最小だった状態を保持する / total_flow_cost はその状態の flow_cost の総和である
template <class Center, class Cost>
struct KMeansBalancedResult {
    vector<int> labels;
    vector<Center> centers;
    vector<int> cluster_sizes;
    Cost total_cost;
    long long total_flow_cost;
    int iterations;
    bool converged;
};

namespace kmeans_detail {
inline void check_size_ranges(size_t point_count, size_t cluster_count, const vector<ClusterSizeRange>& ranges, int max_iterations) {
    if (point_count <= 0) throw invalid_argument("kmeans_balanced: points must not be empty");
    if (cluster_count <= 0) throw invalid_argument("kmeans_balanced: at least one cluster is required");
    if (ranges.size() != cluster_count) throw invalid_argument("kmeans_balanced: ranges.size() must equal the number of centers");
    if (point_count > (size_t)numeric_limits<int>::max() || cluster_count > (size_t)numeric_limits<int>::max())
        throw invalid_argument("kmeans_balanced: n and k must fit in int");
    if (max_iterations <= 0) throw invalid_argument("kmeans_balanced: max_iterations must be positive");
    long long lower_sum = 0, upper_sum = 0;
    for (auto [lower, upper] : ranges) {
        if (lower < 0 || lower > upper) throw invalid_argument("kmeans_balanced: each range must satisfy 0 <= lower <= upper");
        lower_sum += lower;
        upper_sum += upper;
    }
    if (lower_sum > (long long)point_count || upper_sum < (long long)point_count) throw invalid_argument("kmeans_balanced: size ranges are infeasible");
}

inline vector<ClusterSizeRange> make_exact_ranges(const vector<int>& sizes) {
    vector<ClusterSizeRange> ranges;
    ranges.reserve(sizes.size());
    for (int size : sizes) ranges.push_back({size, size});
    return ranges;
}

template <class Point, class Center, class FlowCostFn>
long long evaluate_flow_cost(const Point& point, const Center& center, FlowCostFn& flow_cost) {
    using FlowCost = remove_cvref_t<invoke_result_t<FlowCostFn&, const Point&, const Center&>>;
    static_assert(is_integral_v<FlowCost> && is_signed_v<FlowCost> && !is_same_v<FlowCost, bool> && numeric_limits<FlowCost>::digits <= numeric_limits<long long>::digits, "flow_cost must return a signed integer type no wider than long long");
    return (long long)flow_cost(point, center);
}

template <class Point, class Center, class FlowCostFn>
long long nonnegative_flow_cost(const Point& point, const Center& center, FlowCostFn& flow_cost) {
    long long value = evaluate_flow_cost(point, center, flow_cost);
    if (value < 0)
        throw domain_error("kmeans_balanced: flow_cost must be nonnegative");
    return value;
}

template <class Point, class Center, class FlowCostFn>
long long calculate_total_flow_cost(const vector<Point>& points, const vector<int>& labels,
                                    const vector<Center>& centers, FlowCostFn& flow_cost) {
    __int128 total = 0;
    for (int i = 0; i < (int)points.size(); ++i) {
        long long value = nonnegative_flow_cost(points[i], centers[labels[i]], flow_cost);
        total += value;
        if (total > numeric_limits<long long>::max()) throw overflow_error("kmeans_balanced: total flow cost does not fit in long long");
    }
    return (long long)total;
}

// 中心を固定し、整数コストについて点数条件を満たす最適な所属を求める。
template <class Point, class Center, class FlowCostFn>
void assign_balanced(const vector<Point>& points, const vector<Center>& centers, vector<int>& labels,
                     vector<int>& counts, FlowCostFn& flow_cost, ClusteringAuction& assignment,
                     vector<long long>& cached, const vector<unsigned char>& changed) {
    auto arc_cost = [&](int i, int j) {
        size_t index = (size_t)i * centers.size() + j;
        if (!cached.empty() && !changed[j])
            return cached[index];
        long long value = nonnegative_flow_cost(points[i], centers[j], flow_cost);
        if (!cached.empty())
            cached[index] = value;
        return value;
    };
    auto result = assignment.solve(arc_cost);
    labels = move(result.labels);
    counts.assign(centers.size(), 0);
    for (int c : labels)
        ++counts[c];
}

template <class Point, class Center, class CenterFn>
void calculate_balanced_centers(const vector<Point>& points, const vector<Center>& old_centers,
                                const vector<int>& counts, const vector<int>& offsets, const vector<int>& members,
                                vector<Center>& centers, CenterFn& center_of, const vector<unsigned char>& changed) {
    int cluster_count = old_centers.size();
    centers.clear();
    centers.reserve(cluster_count);
    for (int j = 0; j < cluster_count; ++j) {
        if (counts[j] == 0 || !changed[j])
            centers.emplace_back(old_centers[j]);
        else centers.emplace_back(center_of(points, span<const int>(members.data() + offsets[j], counts[j])));
    }
}

template <class Point, class Center, class CostFn, class FlowCostFn, class CenterFn>
auto run_balanced(const vector<Point>& points, vector<Center> centers, const vector<ClusterSizeRange>& ranges, CostFn& cost, FlowCostFn& flow_cost, CenterFn& center_of, int max_iterations) {
    using Cost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    check_size_ranges(points.size(), centers.size(), ranges, max_iterations);
    int n = points.size(), cluster_count = centers.size();
    vector<int> labels(n, -1), new_labels, counts, offsets, members, cursor;
    vector<int> best_labels, best_counts;
    vector<Center> best_centers;
    vector<Center> new_centers;
    new_centers.reserve(cluster_count);
    Cost best_cost = Cost(0);
    long long best_flow_cost = 0;
    bool has_best = false, best_converged = false;
    // cost と flow_cost では状態の順序が異なる場合があるため、これまでで cost が最小の状態を保持する
    auto save_best = [&](Cost current_cost, long long current_flow_cost, bool converged) {
        best_labels = labels;
        best_centers = centers;
        best_counts = counts;
        best_cost = move(current_cost);
        best_flow_cost = current_flow_cost;
        best_converged = converged;
        has_best = true;
    };
    int iterations = 0;
    ClusteringAuction assignment(n, ranges);
    vector<unsigned char> changed(cluster_count, 1);
    vector<long long> cached;
    bool store_costs = (int64_t)n * cluster_count <= 4000000;
    bool update_columns = store_costs && max_iterations >= 12 && cluster_count >= 8 && n / cluster_count >= 32;
    optional<DynamicClusteringAssignment> incremental;
    vector<int> columns;
    if (!update_columns && max_iterations >= 4 && store_costs)
        cached.resize((size_t)n * cluster_count);
    while (iterations < max_iterations) {
        if (update_columns) {
            auto arc = [&](int i, int c) { return nonnegative_flow_cost(points[i], centers[c], flow_cost); };
            if (!incremental)
                incremental.emplace(n, ranges, arc);
            else {
                columns.clear();
                for (int c = 0; c < cluster_count; ++c)
                    if (changed[c])
                        columns.push_back(c);
                incremental->set_columns(columns, arc);
            }
            new_labels = incremental->labels();
            counts.assign(cluster_count, 0);
            for (int c : new_labels)
                ++counts[c];
        } else
            assign_balanced(points, centers, new_labels, counts, flow_cost, assignment, cached, changed);
        if (new_labels == labels) {
            Cost current_cost = calculate_total_cost(points, labels, centers, cost);
            long long current_flow_cost = calculate_total_flow_cost(points, labels, centers, flow_cost);
            if (!has_best || !(best_cost < current_cost)) save_best(move(current_cost), current_flow_cost, true);
            break;
        }
        if (iterations > 0) {
            fill(changed.begin(), changed.end(), 0);
            for (int i = 0; i < n; ++i)
                if (labels[i] != new_labels[i])
                    changed[labels[i]] = changed[new_labels[i]] = 1;
        }
        labels.swap(new_labels);
        build_members(labels, counts, offsets, members, cursor);
        calculate_balanced_centers(points, centers, counts, offsets, members, new_centers, center_of, changed);
        centers.swap(new_centers);
        ++iterations;
        Cost current_cost = calculate_total_cost(points, labels, centers, cost);
        if (!has_best || current_cost < best_cost) {
            save_best(move(current_cost), calculate_total_flow_cost(points, labels, centers, flow_cost), false);
        }
    }
    if (!has_best) throw logic_error("kmeans_balanced: no result was produced");
    return KMeansBalancedResult<Center, Cost>{move(best_labels), move(best_centers), move(best_counts), move(best_cost), best_flow_cost, iterations, best_converged};
}
}

/// @brief 中心 initial_centers から、各クラスタの点数を ranges の範囲に収めて k-means を行う
/// 割り当ては flow_cost の総和が最小になるように決定する / flow_cost は非負の整数を返し、割当コストの総和は long long に収まること
template <class Point, class Center, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced_from_centers(const vector<Point>& points, const vector<Center>& initial_centers, const vector<ClusterSizeRange>& ranges, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, int max_iterations = 100) {
    return kmeans_detail::run_balanced(points, initial_centers, ranges, cost, flow_cost, center_of, max_iterations);
}

/// @brief K-means++ で初期化し、各クラスタの点数を ranges の範囲に収めて k-means を行う
template <class Point, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, KMeansOptions options = {}) {
    using Center = remove_cvref_t<invoke_result_t<CenterFn&, const vector<Point>&, span<const int>>>;
    kmeans_detail::check_size_ranges(points.size(), ranges.size(), ranges, options.max_iterations);
    int cluster_count = ranges.size();
    vector<Center> centers = kmeans_detail::initialize_kmeans_pp<Point, Center>(points, cluster_count, cost, center_of, options.seed);
    return kmeans_detail::run_balanced(points, move(centers), ranges, cost, flow_cost, center_of, options.max_iterations);
}

/// @brief シードを変更して kmeans_balanced を trials 回行い、total_cost が最小の結果を返す
template <class Point, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced_best_of(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, int trials, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, KMeansOptions options = {}) {
    return kmeans_detail::run_best_of("kmeans_balanced_best_of", trials, options, [&](const KMeansOptions& current) {
        return kmeans_balanced(points, ranges, cost, flow_cost, center_of, current);
    });
}

/// @brief クラスタ j の点数をちょうど sizes[j] にして kmeans_balanced_from_centers を行う
template <class Point, class Center, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced_exact_from_centers(const vector<Point>& points, const vector<Center>& initial_centers, const vector<int>& sizes, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, int max_iterations = 100) {
    return kmeans_balanced_from_centers(points, initial_centers, kmeans_detail::make_exact_ranges(sizes), move(cost), move(flow_cost), move(center_of), max_iterations);
}

/// @brief クラスタ j の点数をちょうど sizes[j] にして kmeans_balanced を行う
template <class Point, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced_exact(const vector<Point>& points, const vector<int>& sizes, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, KMeansOptions options = {}) {
    return kmeans_balanced(points, kmeans_detail::make_exact_ranges(sizes), move(cost), move(flow_cost), move(center_of), options);
}

/// @brief クラスタ j の点数をちょうど sizes[j] にして kmeans_balanced_best_of を行う
template <class Point, class CostFn, class FlowCostFn, class CenterFn>
auto kmeans_balanced_exact_best_of(const vector<Point>& points, const vector<int>& sizes, int trials, CostFn cost, FlowCostFn flow_cost, CenterFn center_of, KMeansOptions options = {}) {
    return kmeans_balanced_best_of(points, kmeans_detail::make_exact_ranges(sizes), trials, move(cost), move(flow_cost), move(center_of), options);
}
}
