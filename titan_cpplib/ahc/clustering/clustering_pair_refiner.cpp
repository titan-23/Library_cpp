/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_pair_refiner.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_two_means.cpp"
#include "titan_cpplib/ahc/clustering/clustering_partition.cpp"
using namespace std;

namespace titan23 {
/// @brief 問題固有の探索で 2 組ずつ選び、点数条件付きの二乗誤差を繰り返し改善する
template <class Point> class ClusteringPairRefiner {
    struct View {
        const Point* point;
        size_t size() const { return point->size(); }
        double operator[](size_t a) const { return double((*point)[a]); }
    };
    struct Memo {
        int a = -1, b = -1;
        uint64_t revision = 0;
        uint32_t seed = 0;
        int trials = 0;
        bool complete = false;
    };
    template <class> friend class ClusteringRefiner;
    const vector<Point>& points_;
    vector<ClusterSizeRange> ranges_, local_bounds_;
    ClusteringPartition partition_;
    vector<vector<double>> centers_;
    vector<double> costs_;
    long double total_ = 0;
    bool last_cache_hit_ = false;
    vector<uint64_t> revision_;
    uint64_t generation_ = 0;
    vector<Memo> memo_;
    ClusteringTwoMeans solver_;
    vector<View> views_;
    vector<int> ids_, out_[2];
    EuclideanClusteringResult local_;
    static int checked_n(const vector<Point>& points, const vector<ClusterSizeRange>& ranges) {
        euclidean_kmeans_detail::check_points(points, ranges.size());
        check_clustering_size_ranges(points.size(), ranges);
        return points.size();
    }
    void initialize_costs() {
        euclidean_kmeans_detail::SquaredDistance distance;
        for (int i = 0; i < partition_.point_count(); ++i) {
            int c = partition_.label(i);
            costs_[c] += distance(points_[i], centers_[c]);
        }
        for (double c : costs_)
            total_ += c;
        size_t size = 1;
        while (size < min<size_t>(65536, 4 * ranges_.size()))
            size *= 2;
        memo_.resize(size);
    }
    template <class Range> uint64_t record_change(double delta, const Range& changed) {
        long double previous = total_;
        total_ += delta;
        if (total_ < previous * 1e-10L)
            total_ = accumulate(costs_.begin(), costs_.end(), 0.L);
        if (generation_ == numeric_limits<uint64_t>::max()) {
            fill(memo_.begin(), memo_.end(), Memo{});
            fill(revision_.begin(), revision_.end(), 0);
            generation_ = 0;
        }
        ++generation_;
        for (int c : changed)
            revision_[c] = generation_;
        return generation_;
    }
    // 組 c の射影から、点数条件を満たす実行可能な 2 分割を作る。
    template <class Stop> bool seed_split(int c, int low, int high, uint32_t seed, Stop stop) {
        const auto& members = partition_.members(c);
        int n = members.size(), d = points_[0].size();
        Random random(seed);
        euclidean_kmeans_detail::SquaredDistance squared;
        int left = members[random.randrange(n)], right = left;
        for (int sweep = 0; sweep < 2; ++sweep) {
            right = left;
            double farthest = -1;
            for (int sample = 0; sample < min(n, 32); ++sample) {
                int candidate = members[random.randrange(n)];
                double value = squared(points_[candidate], points_[right]);
                if (value > farthest) {
                    farthest = value;
                    left = candidate;
                }
            }
        }
        vector<double> axis(d);
        double norm = 0;
        for (int j = 0; j < d; ++j) {
            axis[j] = double(points_[right][j]) - double(points_[left][j]);
            norm += axis[j] * axis[j];
        }
        if (!(norm > 0) || !isfinite(norm))
            return false;
        ids_.assign(members.begin(), members.end());
        views_.clear();
        vector<pair<double, int>> projections;
        projections.reserve(n);
        int take = 0;
        for (int j = 0; j < n; ++j) {
            if ((j & 127) == 0 && stop())
                return false;
            int id = ids_[j];
            views_.push_back({&points_[id]});
            double projected = 0;
            for (int t = 0; t < d; ++t)
                projected += (double(points_[id][t]) - double(points_[left][t])) * axis[t];
            if (!isfinite(projected))
                return false;
            take += projected <= .5 * norm;
            projections.emplace_back(projected, j);
        }
        take = clamp(take, low, high);
        nth_element(projections.begin(), projections.begin() + take, projections.end());
        local_.labels.assign(n, 1);
        for (int i = 0; i < take; ++i)
            local_.labels[projections[i].second] = 0;
        local_bounds_[0] = {low, high};
        local_bounds_[1] = {n - high, n - low};
        local_ = euclidean_kmeans_detail::from_labels(views_, local_.labels, local_bounds_);
        return true;
    }
    template <class P>
    friend EuclideanClusteringResult
    clustering_search_detail::solve_raw(const vector<P>&, const vector<ClusterSizeRange>&, double, uint32_t,
                                        const vector<int>*, chrono::steady_clock::time_point,
                                        EuclideanClusteringResult*);
    ClusteringPairRefiner(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                          const EuclideanClusteringResult& initial)
        : points_(points), ranges_(ranges), local_bounds_(2), partition_(points.size(), ranges.size(), initial.labels),
          centers_(initial.centers), costs_(ranges.size()), revision_(ranges.size()) {
        initialize_costs();
    }

public:
    /// @brief points と初期所属から構築する / O(nd+k)。points は状態より後に破棄し、座標は固定する
    ClusteringPairRefiner(const vector<Point>& points, vector<int> labels, vector<ClusterSizeRange> ranges)
        : points_(points), ranges_(move(ranges)), local_bounds_(2),
          partition_(checked_n(points, ranges_), ranges_.size(), move(labels)), costs_(ranges_.size()),
          revision_(ranges_.size()) {
        auto initial = euclidean_kmeans_detail::from_labels(points_, partition_.labels(), ranges_);
        centers_ = move(initial.centers);
        initialize_costs();
    }
    ClusteringPairRefiner(vector<Point>&&, vector<int>, vector<ClusterSizeRange>) = delete;
    /// @brief 現在の所属をコピーせずに参照する / O(1)
    const ClusteringPartition& partition() const { return partition_; }
    /// @brief 直前の再分割でキャッシュを使用したかを返す / O(1)
    bool last_cache_hit() const { return last_cache_hit_; }
    /// @brief 各組の中心を参照する / O(1)
    const vector<vector<double>>& centers() const { return centers_; }
    /// @brief 各組の二乗誤差を参照する / O(1)
    const vector<double>& cluster_costs() const { return costs_; }
    /// @brief 全組の二乗誤差の和を返す / O(1)
    double total_cost() const { return (double)total_; }
    /// @brief 現在の所属、各組の中心と点数、総コストをコピーして返す / O(n+kd)
    EuclideanClusteringResult result() const {
        vector<int> sizes(ranges_.size());
        for (int c = 0; c < (int)sizes.size(); ++c)
            sizes[c] = partition_.cluster_size(c);
        return {partition_.labels(), centers_, move(sizes), total_cost(), 0, false};
    }
    /// @brief 2 組の合併を最大 max_queries 回の射影で再分割し、改善したら採択する。戻り値は費用の増分
    /// stop() が真になれば、それまでの最良の候補で評価を終える
    template <class Stop> double improve_pair_until(int a, int b, int max_queries, uint32_t seed, Stop stop) {
        if (a > b)
            swap(a, b);
        if (a < 0 || b >= (int)ranges_.size() || a == b || max_queries < 0)
            throw invalid_argument("pair refiner: invalid request");
        last_cache_hit_ = false;
        double before = costs_[a] + costs_[b];
        if (!max_queries || before == 0 || stop())
            return 0;
        uint64_t key = (uint64_t(a) << 32) | uint32_t(b);
        key ^= key >> 30;
        key *= 0xbf58476d1ce4e5b9ULL;
        key ^= key >> 27;
        key *= 0x94d049bb133111ebULL;
        key ^= key >> 31;
        Memo& memo = memo_[key & (memo_.size() - 1)];
        uint64_t stamp = max(revision_[a], revision_[b]);
        if (memo.a == a && memo.b == b && memo.revision == stamp &&
            (memo.complete || (seed == memo.seed && max_queries <= memo.trials))) {
            last_cache_hit_ = true;
            return 0;
        }
        ids_.clear();
        views_.clear();
        local_.labels.clear();
        local_.cluster_sizes.resize(2);
        for (int j = 0; j < 2; ++j) {
            int c = j == 0 ? a : b;
            const auto& group = partition_.members(c);
            local_.cluster_sizes[j] = group.size();
            local_bounds_[j] = ranges_[c];
            for (int i : group) {
                ids_.push_back(i);
                views_.push_back({&points_[i]});
                local_.labels.push_back(j);
            }
        }
        local_.total_cost = before;
        bool complete = solver_.improve_until(views_, local_bounds_, local_, max_queries, seed, stop);
        double delta = 0;
        if (local_.total_cost < before) {
            double next[2]{};
            out_[0].clear();
            out_[1].clear();
            for (int i = 0; i < (int)ids_.size(); ++i) {
                int c = local_.labels[i];
                next[c] += euclidean_kmeans_detail::SquaredDistance{}(points_[ids_[i]], local_.centers[c]);
                int old = partition_.label(ids_[i]) == a ? 0 : 1;
                if (old != c)
                    out_[old].push_back(ids_[i]);
            }
            delta = (double)(((long double)next[0] - costs_[a]) + ((long double)next[1] - costs_[b]));
            if (delta < 0) {
                size_t common = min(out_[0].size(), out_[1].size());
                if (out_[0].size() > common)
                    partition_.reserve_members(b, local_.cluster_sizes[1]);
                if (out_[1].size() > common)
                    partition_.reserve_members(a, local_.cluster_sizes[0]);
                for (size_t i = 0; i < common; ++i)
                    partition_.swap_points(out_[0][i], out_[1][i]);
                for (size_t i = common; i < out_[0].size(); ++i)
                    partition_.move_point(out_[0][i], b);
                for (size_t i = common; i < out_[1].size(); ++i)
                    partition_.move_point(out_[1][i], a);
                costs_[a] = next[0];
                costs_[b] = next[1];
                centers_[a].swap(local_.centers[0]);
                centers_[b].swap(local_.centers[1]);
                stamp = record_change(delta, array{a, b});
            } else
                delta = 0;
        }
        if (complete || (delta == 0 && !stop()))
            memo = {a, b, stamp, seed, max_queries, complete};
        return delta;
    }
    /// @brief 時間を計らず 2 組を再分割する。変化していない組の同じ計算はキャッシュにあれば O(1)
    double improve_pair(int a, int b, int max_queries = 32, uint32_t seed = 23) {
        return improve_pair_until(a, b, max_queries, seed, [] { return false; });
    }
    /// @brief a,b を併合し c を 2 分割する。点数条件を満たし SSE が下がれば採択し、費用の増分を返す
    template <class Stop> double merge_split_until(int a, int b, int c, int max_queries, uint32_t seed, Stop stop) {
        int k = partition_.cluster_count();
        if (a < 0 || a >= k || b < 0 || b >= k || c < 0 || c >= k || a == b || a == c || b == c || max_queries < 0)
            throw invalid_argument("pair refiner: invalid merge and split");
        last_cache_hit_ = false;
        if (!max_queries || stop() || costs_[c] == 0)
            return 0;
        int joined = partition_.cluster_size(a) + partition_.cluster_size(b), n = partition_.cluster_size(c);
        auto bounds = [&](int freed) {
            return pair{max(ranges_[freed].lower, n - ranges_[c].upper),
                        min(ranges_[freed].upper, n - ranges_[c].lower)};
        };
        auto [low, high] = bounds(b);
        if (joined > ranges_[a].upper || low > high) {
            swap(a, b);
            tie(low, high) = bounds(b);
            if (joined > ranges_[a].upper || low > high)
                return 0;
        }
        euclidean_kmeans_detail::SquaredDistance squared;
        double penalty = (double(partition_.cluster_size(a)) * partition_.cluster_size(b) / joined) *
                         squared(centers_[a], centers_[b]);
        if (penalty > costs_[c] * (1 + 64 * numeric_limits<double>::epsilon()) || !seed_split(c, low, high, seed, stop))
            return 0;
        solver_.improve_until(views_, local_bounds_, local_, max_queries, seed, stop);
        if (local_.total_cost + penalty >= costs_[c])
            return 0;
        // Ward の増分は候補の絞り込み用。採択の判定には元の点と新しい中心から計算した SSE を使う。
        int d = points_[0].size();
        const auto& origin = points_[partition_.members(a).front()];
        vector<double> merged(d);
        for (int g : {a, b})
            for (int id : partition_.members(g))
                for (int j = 0; j < d; ++j)
                    merged[j] += double(points_[id][j]) - double(origin[j]);
        for (int j = 0; j < d; ++j)
            merged[j] = double(origin[j]) + merged[j] / joined;
        double merge_cost = 0, split_cost[2]{};
        for (int g : {a, b})
            for (int id : partition_.members(g))
                merge_cost += squared(points_[id], merged);
        for (int j = 0; j < n; ++j) {
            int g = local_.labels[j];
            split_cost[g] += squared(points_[ids_[j]], local_.centers[g]);
        }
        double delta = (double)(((long double)merge_cost - costs_[a]) + ((long double)split_cost[0] - costs_[b]) +
                                ((long double)split_cost[1] - costs_[c]));
        if (!(delta < 0) || !isfinite(delta))
            return 0;
        partition_.reserve_members(a, joined);
        partition_.reserve_members(b, local_.cluster_sizes[0]);
        while (partition_.cluster_size(b))
            partition_.move_point(partition_.members(b).back(), a);
        for (int j = 0; j < n; ++j)
            if (local_.labels[j] == 0)
                partition_.move_point(ids_[j], b);
        centers_[a].swap(merged);
        centers_[b].swap(local_.centers[0]);
        centers_[c].swap(local_.centers[1]);
        costs_[a] = merge_cost;
        costs_[b] = split_cost[0];
        costs_[c] = split_cost[1];
        record_change(delta, array{a, b, c});
        return delta;
    }
    /// @brief 指定した 3 組で併合と分割を行う。max_queries は分割を改善する射影回数の上限
    double merge_split(int a, int b, int c, int max_queries = 32, uint32_t seed = 23) {
        return merge_split_until(a, b, c, max_queries, seed, [] { return false; });
    }
};
}
