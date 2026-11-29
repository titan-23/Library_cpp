/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/hierarchical_clustering.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
using namespace std;
namespace titan23 {
/// @brief クラスタ間の距離の定義
enum class HierarchicalLinkage {
    single,
    complete,
    average,
    ward
};

/// @brief 1 回の併合 / 点のノード番号は 0 から point_count - 1 で、i 番目の併合で生成されるノードの番号は point_count + i である
struct HierarchicalMerge {
    int left;
    int right;
    long double distance;
    int size;
};

/// @brief 階層クラスタリングの結果 / merges は distance の昇順にソートされている
class HierarchicalClusteringResult {
public:
    int point_count = 0;
    vector<HierarchicalMerge> merges;

    /// @brief cluster_count 個のクラスタに分割したときの各点のラベルを返す / 1 <= cluster_count <= point_count
    vector<int> labels(int cluster_count) const {
        check_result();
        if (point_count == 0) {
            if (cluster_count != 0) throw invalid_argument("HierarchicalClusteringResult::labels: cluster_count must be zero for an empty result");
            return {};
        }
        if (cluster_count <= 0 || cluster_count > point_count) throw invalid_argument("HierarchicalClusteringResult::labels: cluster_count must be in [1, point_count]");
        return labels_after_merges(point_count - cluster_count);
    }

    /// @brief 距離が maximum_distance 以下の併合だけを行ったときの各点のラベルを返す
    vector<int> labels_at_distance(long double maximum_distance) const {
        check_result();
        if (isnan(maximum_distance)) throw invalid_argument("HierarchicalClusteringResult::labels_at_distance: maximum_distance must not be NaN");
        int merge_count = (int)(upper_bound(merges.begin(), merges.end(), maximum_distance, [](long double value, const HierarchicalMerge& merge) {
            return value < merge.distance;
        }) - merges.begin());
        return labels_after_merges(merge_count);
    }

    /// @brief cluster_count 個のクラスタに分割したときの各クラスタの点の番号を返す
    vector<vector<int>> clusters(int cluster_count) const {
        vector<int> point_labels = labels(cluster_count);
        vector<vector<int>> result((size_t)cluster_count);
        for (int point = 0; point < point_count; ++point) result[point_labels[point]].push_back(point);
        return result;
    }

private:
    void check_result() const {
        if (point_count < 0) throw logic_error("HierarchicalClusteringResult: point_count is negative");
        if (point_count && 2LL * point_count - 2 > numeric_limits<int>::max())
            throw length_error("hierarchical clustering: too many merge nodes");
        int expected = point_count == 0 ? 0 : point_count - 1;
        if ((int)merges.size() != expected) throw logic_error("HierarchicalClusteringResult: merge count is inconsistent");
    }

    vector<int> labels_after_merges(int merge_count) const {
        if (point_count == 0) return {};
        vector<int> first(merge_count), result(point_count, -1);
        for (int i = 0; i < merge_count; ++i) {
            const auto& merge = merges[i];
            auto representative = [&](int node) {
                if (node < 0 || node >= point_count + i)
                    throw logic_error("hierarchical clustering: invalid merge node");
                return node < point_count ? node : first[node - point_count];
            };
            int a = representative(merge.left), b = representative(merge.right);
            if (a > b)
                swap(a, b);
            if (a == b)
                throw logic_error("hierarchical clustering: overlapping merge children");
            first[i] = a;
            result[b] = a;
        }
        // 各組の最小の点番号を親にする。親は常に子より小さいので 1 回の走査で番号を付けられる
        int next = 0;
        for (int i = 0; i < point_count; ++i)
            result[i] = result[i] < 0 ? next++ : result[result[i]];
        return result;
    }
};

namespace hierarchical_clustering_internal {
template <class Weight> class PackedDistances {
public:
    explicit PackedDistances(int n) : values_(checked_size(n)) {}

    Weight get(int a, int b) const {
        if (a == b) return 0;
        if (a > b) swap(a, b);
        return values_[index(a, b)];
    }

    void set(int a, int b, Weight value) {
        if (a == b) return;
        if (a > b) swap(a, b);
        values_[index(a, b)] = value;
    }

private:
    vector<Weight> values_;

    static size_t checked_size(int n) {
        if (n < 0) throw invalid_argument("hierarchical_clustering: point_count must not be negative");
        size_t size = (size_t)n;
        if (size > 0 && size - 1 > numeric_limits<size_t>::max() / size) throw length_error("hierarchical_clustering: distance table is too large");
        return size * (size - 1) / 2;
    }

    static size_t index(int a, int b) {
        return (size_t)b * (b - 1) / 2 + a;
    }
};

struct RawMerge {
    int left;
    int right;
    int size;
    long double distance;
};

// Lance-Williams の式で、a と b を併合したクラスタと c の距離を求める
// ward の場合は二乗距離を扱う
inline long double updated_distance(HierarchicalLinkage linkage, long double distance_ac, long double distance_bc,
                                    long double distance_ab, int size_a, int size_b, int size_c) {
    if (linkage == HierarchicalLinkage::single) return min(distance_ac, distance_bc);
    if (linkage == HierarchicalLinkage::complete) return max(distance_ac, distance_bc);
    if (linkage == HierarchicalLinkage::average) {
        long double sum = size_a * distance_ac + size_b * distance_bc;
        if (isfinite(sum))
            return sum / (size_a + size_b);
        return lerp(distance_ac, distance_bc, (long double)size_b / (size_a + size_b));
    }
    long double numerator = (size_a + size_c) * distance_ac + (size_b + size_c) * distance_bc - size_c * distance_ab;
    long double result = numerator / (size_a + size_b + size_c);
    if (!isfinite(result)) {
        long double scale = max({distance_ac, distance_bc, distance_ab});
        result = ((size_a + size_c) * (distance_ac / scale) + (size_b + size_c) * (distance_bc / scale) -
                  size_c * (distance_ab / scale)) /
                 (size_a + size_b + size_c) * scale;
        if (!isfinite(result))
            throw overflow_error("hierarchical clustering: Ward distance overflowed");
    }
    return max((long double)0, result);
}

// 併合を距離の昇順に並べ替え、ノードの番号を振り直す
inline HierarchicalClusteringResult reorder_merges(int point_count, const vector<RawMerge>& raw_merges) {
    HierarchicalClusteringResult result;
    result.point_count = point_count;
    if (point_count <= 1) return result;
    vector<int> order(raw_merges.size());
    iota(order.begin(), order.end(), 0);
    stable_sort(order.begin(), order.end(), [&](int a, int b) {
        if (raw_merges[a].distance != raw_merges[b].distance) return raw_merges[a].distance < raw_merges[b].distance;
        return a < b;
    });
    vector<int> new_id(((size_t)2 * point_count - 1), -1);
    vector<int> minimum_point(((size_t)2 * point_count - 1));
    iota(new_id.begin(), new_id.begin() + point_count, 0);
    iota(minimum_point.begin(), minimum_point.begin() + point_count, 0);
    result.merges.reserve(raw_merges.size());
    for (int raw_index : order) {
        const auto& raw = raw_merges[raw_index];
        int left = new_id[raw.left];
        int right = new_id[raw.right];
        if (left == -1 || right == -1) throw invalid_argument("hierarchical_clustering: linkage produced an inversion; Ward linkage requires Euclidean distances");
        if (minimum_point[left] > minimum_point[right]) swap(left, right);
        int id = point_count + (int)result.merges.size();
        result.merges.push_back({left, right, raw.distance, raw.size});
        new_id[point_count + raw_index] = id;
        minimum_point[id] = min(minimum_point[left], minimum_point[right]);
    }
    return result;
}
}

/// @brief 番号 i, j の点の間の距離 point_distance(i, j) から階層クラスタリングを行う / 時間 O(n^2)、空間 O(n^2)
/// 距離は有限かつ非負とする / ward は距離がユークリッド距離であることを前提とする
template <class PointDistance>
HierarchicalClusteringResult hierarchical_clustering_by_index(
    int point_count, PointDistance point_distance, HierarchicalLinkage linkage = HierarchicalLinkage::average) {
    using DistanceResult = remove_cv_t<remove_reference_t<invoke_result_t<PointDistance&, int, int>>>;
    static_assert(is_convertible_v<DistanceResult, long double>, "point_distance must return a value convertible to long double");
    if (point_count < 0) throw invalid_argument("hierarchical_clustering: point_count must not be negative");
    if (point_count && 2LL * point_count - 2 > numeric_limits<int>::max())
        throw length_error("hierarchical clustering: too many merge nodes");
    HierarchicalClusteringResult result;
    result.point_count = point_count;
    if (point_count <= 1) return result;
    auto build = [&]<HierarchicalLinkage method, class Weight>() {
        hierarchical_clustering_internal::PackedDistances<Weight> distances(point_count);
        vector<int> active_clusters((size_t)point_count);
        vector<int> node((size_t)point_count);
        vector<int> cluster_size((size_t)point_count, 1);
        iota(active_clusters.begin(), active_clusters.end(), 0);
        iota(node.begin(), node.end(), 0);
        for (int b = 1; b < point_count; ++b) {
            for (int a = 0; a < b; ++a) {
                Weight distance = (Weight)point_distance(a, b);
                if (!isfinite(distance) || distance < 0)
                    throw invalid_argument("hierarchical_clustering: every distance must be finite and nonnegative");
                if constexpr (method == HierarchicalLinkage::ward)
                    distance *= distance;
                if (!isfinite(distance))
                    throw overflow_error("hierarchical_clustering: squared Ward distance overflowed");
                distances.set(a, b, distance);
            }
        }
        vector<hierarchical_clustering_internal::RawMerge> raw_merges;
        raw_merges.reserve((size_t)point_count - 1);
        vector<int> chain;
        chain.reserve((size_t)point_count);
        // 最近傍の連鎖法で、互いに最も近い 2 クラスタを順に併合する
        while ((int)active_clusters.size() > 1) {
            // 併合では番号の小さいほうのスロットを残すため、クラスタ 0 は常に残る
            if (chain.empty())
                chain.push_back(0);
            int a = chain.back();
            int nearest = -1;
            Weight nearest_distance = numeric_limits<Weight>::max();
            for (int b : active_clusters) {
                if (b == a)
                    continue;
                Weight distance = distances.get(a, b);
                if (nearest == -1 || distance < nearest_distance ||
                    (distance == nearest_distance && node[b] < node[nearest])) {
                    nearest = b;
                    nearest_distance = distance;
                }
            }
            if (chain.size() < 2 || nearest != chain[chain.size() - 2]) {
                chain.push_back(nearest);
                continue;
            }
            int b = nearest;
            chain.pop_back();
            chain.pop_back();
            if (!chain.empty())
                chain.pop_back();
            int keep = min(a, b);
            int remove = max(a, b);
            int size_a = cluster_size[a];
            int size_b = cluster_size[b];
            int new_node = point_count + (int)raw_merges.size();
            int left = node[a];
            int right = node[b];
            long double merge_distance = nearest_distance;
            if constexpr (method == HierarchicalLinkage::ward)
                merge_distance = sqrt(max((long double)0, nearest_distance));
            raw_merges.push_back({left, right, size_a + size_b, merge_distance});
            for (int c : active_clusters) {
                if (c == a || c == b)
                    continue;
                Weight ac = distances.get(a, c), bc = distances.get(b, c), updated;
                if constexpr (method == HierarchicalLinkage::single)
                    updated = min(ac, bc);
                else if constexpr (method == HierarchicalLinkage::complete)
                    updated = max(ac, bc);
                else
                    updated = hierarchical_clustering_internal::updated_distance(method, ac, bc, nearest_distance,
                                                                                 size_a, size_b, cluster_size[c]);
                distances.set(keep, c, updated);
            }
            auto remove_position = lower_bound(active_clusters.begin(), active_clusters.end(), remove);
            if (remove_position == active_clusters.end() || *remove_position != remove) {
                throw logic_error("hierarchical_clustering: active cluster was not found");
            }
            active_clusters.erase(remove_position);
            node[keep] = new_node;
            cluster_size[keep] = size_a + size_b;
        }
        return hierarchical_clustering_internal::reorder_merges(point_count, raw_merges);
    };
    // 単連結と完全連結の各距離は入力値のいずれかになるため、入力の型で距離表を保存できる
    using Native =
        conditional_t<is_arithmetic_v<DistanceResult> && !is_same_v<DistanceResult, bool>, DistanceResult, long double>;
    switch (linkage) {
    case HierarchicalLinkage::single:
        return build.template operator()<HierarchicalLinkage::single, Native>();
    case HierarchicalLinkage::complete:
        return build.template operator()<HierarchicalLinkage::complete, Native>();
    case HierarchicalLinkage::average:
        return build.template operator()<HierarchicalLinkage::average, long double>();
    case HierarchicalLinkage::ward:
        return build.template operator()<HierarchicalLinkage::ward, long double>();
    }
    throw invalid_argument("hierarchical_clustering: invalid linkage");
}

/// @brief 点の列 points と距離関数 point_distance(p, q) から階層クラスタリングを行う / 時間 O(n^2)、空間 O(n^2)
template <class Point, class PointDistance>
HierarchicalClusteringResult hierarchical_clustering(const vector<Point>& points, PointDistance point_distance, HierarchicalLinkage linkage = HierarchicalLinkage::average) {
    if (points.size() > (size_t)numeric_limits<int>::max()) throw invalid_argument("hierarchical_clustering: points.size() must fit in int");
    return hierarchical_clustering_by_index((int)points.size(), [&](int a, int b) {
        return point_distance(points[a], points[b]);
    }, linkage);
}
}
