/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_bisection.cpp
#pragma once
#include <numeric>
#include <optional>
#include <queue>
#include <tuple>
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
using namespace std;

namespace titan23 {
namespace clustering_bisection_detail {
struct Group {
    vector<int> members;
    vector<double> mean;
    double cost = 0;
};

template<class Point>
void measure(const vector<Point>& points, Group& group) {
    const auto& origin = points[group.members.front()];
    group.mean.assign(origin.size(), 0);
    for (int i : group.members) for (size_t a = 0; a < origin.size(); ++a)
        group.mean[a] += double(points[i][a]) - double(origin[a]);
    for (size_t a = 0; a < origin.size(); ++a)
        group.mean[a] = double(origin[a]) + group.mean[a] / group.members.size();
    group.cost = 0;
    for (int i : group.members) group.cost += euclidean_kmeans_detail::SquaredDistance{}(points[i], group.mean);
    if (!isfinite(group.cost)) throw overflow_error("clustering: nonfinite group cost");
}

// 離れた 2 点から始め、現在の中心を結ぶ方向への射影で 2-means の所属を更新する。
template<class Point, class Stop>
bool bisect(const vector<Point>& points, const Group& parent, Random& random, Group& left, Group& right, Stop stop) {
    const auto& ids = parent.members;
    int d = parent.mean.size();
    auto farthest = [&](int i) {
        int best = i, visited = 0;
        double maximum = 0;
        for (int j : ids) {
            if ((visited++ & 255) == 0 && stop()) return -1;
            double distance = euclidean_kmeans_detail::SquaredDistance{}(points[j], points[i]);
            if (distance > maximum) { maximum = distance; best = j; }
        }
        return best;
    };
    int a = farthest(ids[random.randrange(ids.size())]);
    if (a < 0) return false;
    int b = farthest(a);
    if (b < 0) return false;
    left.mean.resize(d);
    right.mean.resize(d);
    for (int j = 0; j < d; ++j) {
        left.mean[j] = double(points[a][j]);
        right.mean[j] = double(points[b][j]);
    }
    vector<double> direction(d), sum_left(d), sum_right(d);
    vector<unsigned char> previous(ids.size(), 2);
    for (int iter = 0; iter < 4; ++iter) {
        double separation = 0;
        for (int j = 0; j < d; ++j) {
            direction[j] = right.mean[j] - left.mean[j];
            separation += direction[j] * direction[j];
        }
        left.members.clear();
        right.members.clear();
        fill(sum_left.begin(), sum_left.end(), 0);
        fill(sum_right.begin(), sum_right.end(), 0);
        bool changed = false;
        for (int pos = 0; pos < (int)ids.size(); ++pos) {
            if ((pos & 255) == 0 && stop()) return false;
            int i = ids[pos];
            double projection = 0;
            for (int j = 0; j < d; ++j) projection += (double(points[i][j]) - left.mean[j]) * direction[j];
            bool use_right = projection > 0.5 * separation;
            changed |= previous[pos] != use_right;
            previous[pos] = use_right;
            Group& group = use_right ? right : left;
            auto& sum = use_right ? sum_right : sum_left;
            group.members.push_back(i);
            for (int j = 0; j < d; ++j) sum[j] += double(points[i][j]) - group.mean[j];
        }
        if (left.members.empty() || right.members.empty()) {
            auto middle = ids.begin() + ids.size() / 2;
            left.members.assign(ids.begin(), middle);
            right.members.assign(middle, ids.end());
            break;
        }
        if (!changed) break;
        for (int j = 0; j < d; ++j) {
            left.mean[j] += sum_left[j] / left.members.size();
            right.mean[j] += sum_right[j] / right.members.size();
        }
    }
    measure(points, left);
    measure(points, right);
    return true;
}

template<class Point, class Stop>
optional<EuclideanClusteringResult> build(const vector<Point>& points, int k, int sample_size, Random& random, Stop stop) {
    struct Node {
        vector<double> origin, direction;
        double half_squared = 0;
        size_t children[2]{};
        int label = -1;
    };
    const bool sampled = sample_size < (int)points.size();
    vector<Node> nodes(sampled ? 1 : 0);
    vector<size_t> leaves(sampled ? k : 0);
    vector<Group> groups(1);
    groups.reserve(k);
    groups[0].members.resize(points.size());
    iota(groups[0].members.begin(), groups[0].members.end(), 0);
    if (sampled) {
        auto& ids = groups[0].members;
        for (int i = 0; i < sample_size; ++i) swap(ids[i], ids[random.randrange(i, ids.size())]);
        ids.resize(sample_size);
    }
    measure(points, groups[0]);
    priority_queue<pair<double, int>> order;
    order.emplace(groups[0].cost, 0);
    while ((int)groups.size() < k) {
        if (stop()) return nullopt;
        int c = order.top().second;
        order.pop();
        Group first, second;
        if (!bisect(points, groups[c], random, first, second, stop)) return nullopt;
        int other = groups.size();
        if (sampled) {
            size_t parent = leaves[c];
            size_t child = nodes.size();
            nodes.resize(child + 2);
            Node& node = nodes[parent];
            node.origin = first.mean;
            node.direction = second.mean;
            for (size_t j = 0; j < node.direction.size(); ++j) {
                node.direction[j] -= node.origin[j];
                node.half_squared += 0.5 * node.direction[j] * node.direction[j];
            }
            node.children[0] = leaves[c] = child;
            node.children[1] = leaves[other] = child + 1;
        }
        groups[c] = move(first);
        groups.push_back(move(second));
        for (int j : {c, other})
            if (groups[j].members.size() > 1) order.emplace(groups[j].cost, j);
    }
    EuclideanClusteringResult result{};
    result.labels.assign(points.size(), -1);
    result.iterations = k - 1;
    for (int c = 0; c < k; ++c) {
        for (int i : groups[c].members) result.labels[i] = c;
        result.cluster_sizes.push_back(groups[c].members.size());
        result.centers.push_back(move(groups[c].mean));
        result.total_cost += groups[c].cost;
    }
    if (sampled) {
        for (int c = 0; c < k; ++c) nodes[leaves[c]].label = c;
        for (int i = 0; i < (int)points.size(); ++i) {
            if ((i & 127) == 0 && stop()) return nullopt;
            if (result.labels[i] != -1) continue;
            size_t v = 0;
            while (nodes[v].label < 0) {
                const auto& node = nodes[v];
                double projection = 0;
                for (size_t j = 0; j < node.direction.size(); ++j)
                    projection += (double(points[i][j]) - node.origin[j]) * node.direction[j];
                v = node.children[projection > node.half_squared];
            }
            result.labels[i] = nodes[v].label;
        }
        result = euclidean_kmeans_detail::from_labels(points, result.labels, make_clustering_size_ranges(k, points.size()));
        result.iterations = k - 1;
    }
    if (!isfinite(result.total_cost)) throw overflow_error("clustering: nonfinite total cost");
    return result;
}

// 1 回の割当で各中心の点数も数える。4 点をまとめると、次元ごとの中心座標を共有できる。
template <class Point, class Stop>
bool assign_nearest(const vector<Point>& points, const vector<vector<double>>& centers, vector<int>& labels,
                    vector<int>& sizes, vector<double>* distances, Stop stop) {
    constexpr int batch = 4;
    const int n = points.size(), k = centers.size(), d = points[0].size();
    kmeans_detail::Columns columns;
    kmeans_detail::CenterGrid2D grid;
    bool indexed = d == 2 && k >= 96;
    if (indexed)
        grid.assign(centers);
    else
        columns.assign(centers);
    fill(sizes.begin(), sizes.end(), 0);
    vector<double> buffers[batch];
    auto record = [&](int i, int c, double cost) {
        labels[i] = c;
        ++sizes[c];
        if (distances)
            (*distances)[i] = cost;
    };
    for (int i = 0; i < n;) {
        if ((i & 63) == 0 && stop())
            return false;
        if (d >= 3 && n - i >= batch) {
            const double* coords[batch];
            int chosen[batch];
            double cost[batch];
            for (int t = 0; t < batch; ++t)
                coords[t] = kmeans_detail::point_coordinates(points[i + t], d, buffers[t]);
            kmeans_detail::nearest_squared_batch(coords, columns, chosen, cost);
            for (int t = 0; t < batch; ++t)
                record(i + t, chosen[t], cost[t]);
            i += batch;
        } else {
            const double* coords = kmeans_detail::point_coordinates(points[i], d, buffers[0]);
            auto [c, cost] = indexed ? grid.nearest_squared(coords) : kmeans_detail::nearest_squared(coords, columns);
            record(i, c, cost);
            ++i;
        }
    }
    return true;
}

// 全点の割当を完了した反復だけを返す。空クラスタを補正した後に平均と目的値を計算する。
template<class Point, class Stop>
void polish(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& state,
            int max_passes, Stop stop) {
    int k = ranges.size(), n = points.size();
    vector<int> labels(n), sizes(k);
    vector<double> distances(n);
    for (int pass = 0; pass < max_passes && !stop(); ++pass) {
        if (!assign_nearest(points, state.centers, labels, sizes, &distances, stop))
            return;
        kmeans_detail::repair_empty_clusters(labels, sizes, distances);
        if (labels == state.labels) break;
        auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        if (next.total_cost >= state.total_cost) break;
        state = move(next);
    }
}

// Ward 法の併合コストが小さい 2 組をまとめ、別の組を分割して同数の中心を再配置する。
template<class Point, class Stop>
void split_merge(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                 EuclideanClusteringResult& best, Random& random, Stop stop) {
    const int k = ranges.size();
    if (k < 3 || stop() || best.total_cost == 0) return;
    vector<Group> groups(k);
    for (int c = 0; c < k; ++c) groups[c].mean = best.centers[c];
    for (int i = 0; i < (int)points.size(); ++i) {
        if ((i & 127) == 0 && stop())
            return;
        auto& g = groups[best.labels[i]];
        g.members.push_back(i);
        g.cost += euclidean_kmeans_detail::SquaredDistance{}(points[i], g.mean);
    }
    vector<int> targets;
    for (int c = 0; c < k; ++c) if (groups[c].cost > 0 && groups[c].members.size() >= 2) targets.push_back(c);
    sort(targets.begin(), targets.end(), [&](int a, int b) { return groups[a].cost > groups[b].cost; });
    // 最安の併合が分割対象と重なる場合だけ、その点を除外して再探索する。走査は最大 3 回。
    auto cheapest_merge = [&](int excluded) {
        tuple<double, int, int> best_pair{numeric_limits<double>::infinity(), -1, -1};
        for (int a = 0; a < k; ++a) if (a != excluded) {
            for (int b = a + 1; b < k; ++b) if (b != excluded) {
                double na = best.cluster_sizes[a], nb = best.cluster_sizes[b];
                double increase = (na * nb / (na + nb)) *
                                  euclidean_kmeans_detail::SquaredDistance{}(groups[a].mean, groups[b].mean);
                if (increase < get<0>(best_pair)) best_pair = {increase, a, b};
            }
        }
        return best_pair;
    };
    auto global = cheapest_merge(-1);
    for (int target : targets) {
        if (stop() || groups[target].cost <= get<0>(global)) break;
        auto [cheapest, first, second] = global;
        if (first == target || second == target)
            tie(cheapest, first, second) = cheapest_merge(target);
        if (cheapest >= groups[target].cost) continue;
        Group left, right;
        if (!bisect(points, groups[target], random, left, right, stop)) return;
        if (groups[target].cost - left.cost - right.cost <= cheapest) continue;
        vector<int> labels = best.labels;
        for (int i : groups[second].members) labels[i] = first;
        for (int i : right.members) labels[i] = second;
        auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        if (next.total_cost >= best.total_cost) continue;
        best = move(next);
        polish(points, ranges, best, 8, stop);
        return;
    }
}
}

/// @brief 二乗誤差の大きい組を 2-means で順に分割し、k 個の空でない組を返す
template<class Point>
EuclideanClusteringResult clustering_bisection(const vector<Point>& points, int k, uint32_t seed = 23, int sample_size = 0) {
    euclidean_kmeans_detail::check_points(points, k);
    if (sample_size == 0) sample_size = points.size();
    if (sample_size < k || (size_t)sample_size > points.size()) throw invalid_argument("clustering_bisection: invalid sample size");
    Random random(seed);
    return *clustering_bisection_detail::build(points, k, sample_size, random, kmeans_detail::NeverStop{});
}
}
