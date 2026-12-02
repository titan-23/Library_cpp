/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_move.cpp
#pragma once
#include <array>
#include <optional>
#include <span>
#include "titan_cpplib/ahc/clustering/clustering_partition.cpp"
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/alg/random.cpp"
using namespace std;

namespace titan23 {
/// @brief 各点の移動前後の所属を表す。交換と 3 点循環は一括して評価する
struct ClusteringMove {
    int count;
    array<int, 3> points, from, to;

    /// @brief 点 i を target へ移す候補を作る / O(1)
    static ClusteringMove relocate(const ClusteringPartition& p, int i, int target) {
        int a = checked_label(p, i);
        return {1, {i}, {a}, {target}};
    }
    /// @brief 点 i と点 j を交換する候補を作る / O(1)
    static ClusteringMove swap(const ClusteringPartition& p, int i, int j) {
        int a = checked_label(p, i), b = checked_label(p, j);
        return {2, {i, j}, {a, b}, {b, a}};
    }
    /// @brief 点 i, j, l を順に次の点の組へ移す候補を作る / O(1)
    static ClusteringMove cycle(const ClusteringPartition& p, int i, int j, int l) {
        int a = checked_label(p, i), b = checked_label(p, j), c = checked_label(p, l);
        return {3, {i, j, l}, {a, b, c}, {b, c, a}};
    }
    /// @brief 現在の所属と個数条件で実行できるかを返す / O(1)、現在の分割は実行可能とする
    bool feasible(const ClusteringPartition& p, const vector<ClusterSizeRange>& ranges) const {
        if (count < 1 || count > 3 || ranges.size() != (size_t)p.cluster_count()) return false;
        for (int i = 0; i < count; ++i) {
            if (points[i] < 0 || points[i] >= p.point_count() || from[i] != p.label(points[i]) ||
                from[i] == to[i] || to[i] < 0 || to[i] >= p.cluster_count()) return false;
            if (count > 1 && to[i] != from[(i + 1) % count]) return false;
            for (int j = 0; j < i; ++j) if (from[i] == from[j]) return false;
        }
        return count > 1 || (p.cluster_size(from[0]) > ranges[from[0]].lower &&
                             p.cluster_size(to[0]) < ranges[to[0]].upper);
    }

    /// @brief 採択した移動を反映する / O(1)。移動元や個数条件が一致しない場合は反映前に例外を投げる
    void apply(ClusteringPartition& p, const vector<ClusterSizeRange>& ranges) const {
        if (!feasible(p, ranges)) throw invalid_argument("ClusteringMove: infeasible move");
        if (count == 1) p.move_point(points[0], to[0]);
        else if (count == 2) p.swap_points(points[0], points[1]);
        else p.cycle_points(points[0], points[1], points[2]);
    }

private:
    static int checked_label(const ClusteringPartition& p, int i) {
        if (i < 0 || i >= p.point_count())
            throw out_of_range("ClusteringMove: invalid point");
        return p.label(i);
    }
};

/// @brief 指定した点と別の組の点を候補列から選び、交換を提案する / O(候補数)
inline optional<ClusteringMove> propose_clustering_swap(const ClusteringPartition& partition, int point,
                                                        span<const int> neighbors, Random& random) {
    if (point < 0 || point >= partition.point_count()) throw out_of_range("clustering: invalid point");
    if (neighbors.empty()) return nullopt;
    if (neighbors.size() > (size_t)numeric_limits<int>::max()) throw length_error("clustering: too many neighbors");
    int index = random.randrange(neighbors.size());
    int a = partition.label(point);
    for (size_t count = 0; count < neighbors.size(); ++count) {
        int other = neighbors[index];
        if (other < 0 || other >= partition.point_count()) throw out_of_range("clustering: invalid neighbor");
        int b = partition.label(other);
        if (a != b) return ClusteringMove{2, {point, other, 0}, {a, b, 0}, {b, a, 0}};
        if (++index == (int)neighbors.size()) index = 0;
    }
    return nullopt;
}

/// @brief 異なる組から点を選んで移動・交換・循環を提案する / O(1)。提案できないときは nullopt
inline optional<ClusteringMove> propose_clustering_move(const ClusteringPartition& p,
    const vector<ClusterSizeRange>& ranges, int count, Random& random) {
    int k = p.cluster_count();
    if (count < 1 || count > 3 || k < max(2, count)) return nullopt;
    auto [a, b] = random.rand_pair(k);
    if (random.randrange(2)) swap(a, b);
    ClusteringMove proposal{count, {}, {a, b, 0}, {b, a, 0}};
    if (count == 3) {
        int c = random.randrange(k - 2);
        if (c >= min(a, b)) ++c;
        if (c >= max(a, b)) ++c;
        proposal.from[2] = proposal.to[1] = c;
        proposal.to[2] = a;
    }
    for (int i = 0; i < count; ++i) {
        const auto& group = p.members(proposal.from[i]);
        if (group.empty()) return nullopt;
        proposal.points[i] = group[random.randrange(group.size())];
    }
    if (!proposal.feasible(p, ranges)) return nullopt;
    return proposal;
}
}
