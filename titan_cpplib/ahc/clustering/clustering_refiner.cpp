/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_refiner.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
using namespace std;

namespace titan23 {
/// @brief 同じ分割の一部を何度も解き直す。初期化後は選んだ組だけを評価・更新する
template <class Point> class ClusteringRefiner : public ClusteringPairRefiner<Point> {
    using Base = ClusteringPairRefiner<Point>;
    vector<unsigned> visited_;
    unsigned ticket_ = 0;
    vector<ClusterSizeRange> bounds_;
    vector<int> groups_, old_labels_;
    vector<double> new_costs_;
    EuclideanClusteringResult initial_;

public:
    using Base::Base;
    /// @brief 指定した組の点を time_ms ミリ秒で再分割する。SSE が下がれば採択し、費用の増分を返す
    double improve_groups(span<const int> selected, double time_ms, uint32_t seed = 23) {
        using Clock = chrono::steady_clock;
        auto start = Clock::now();
        if (!isfinite(time_ms) || time_ms < 0 || selected.empty() || selected.size() > this->ranges_.size())
            throw invalid_argument("clustering refiner: invalid group count or time");
        groups_.assign(selected.begin(), selected.end());
        const auto& groups = groups_;
        auto& partition = this->partition_;
        visited_.resize(this->ranges_.size());
        if (++ticket_ == 0) {
            fill(visited_.begin(), visited_.end(), 0);
            ticket_ = 1;
        }
        int n = 0, w = groups.size();
        long double before = 0;
        for (int c : groups) {
            if (c < 0 || c >= partition.cluster_count() || visited_[c] == ticket_)
                throw invalid_argument("clustering refiner: repeated or invalid group");
            visited_[c] = ticket_;
            before += this->costs_[c];
            n += partition.cluster_size(c);
        }
        this->last_cache_hit_ = false;
        if (w == 1 || before == 0 || time_ms == 0)
            return 0;
        if (w == 2)
            return this->improve_pair_until(groups[0], groups[1], 80, seed, [&] {
                return chrono::duration<double, milli>(Clock::now() - start).count() >= time_ms;
            });

        // 元の点をコピーせず、現在の所属・中心・点数を実行可能な初期解として渡す。
        auto& ids = this->ids_;
        auto& views = this->views_;
        ids.clear();
        views.clear();
        old_labels_.clear();
        ids.reserve(n);
        views.reserve(n);
        old_labels_.reserve(n);
        bounds_.resize(w);
        initial_.centers.resize(w);
        initial_.cluster_sizes.resize(w);
        for (int j = 0; j < w; ++j) {
            int c = groups[j];
            bounds_[j] = {this->ranges_[c].lower, min(this->ranges_[c].upper, n)};
            initial_.centers[j] = this->centers_[c];
            initial_.cluster_sizes[j] = partition.cluster_size(c);
            for (int i : partition.members(c)) {
                ids.push_back(i);
                views.push_back({&this->points_[i]});
                old_labels_.push_back(j);
            }
        }
        initial_.total_cost = (double)before;
        initial_.labels = old_labels_;
        initial_.iterations = 0;
        initial_.converged = false;
        auto result =
            clustering_search_detail::solve_prepared(views, bounds_, time_ms, seed, &old_labels_, start, &initial_);
        if (!(result.total_cost < before))
            return 0;

        new_costs_.assign(w, 0);
        for (int i = 0; i < n; ++i) {
            int c = result.labels[i];
            new_costs_[c] += euclidean_kmeans_detail::SquaredDistance{}(this->points_[ids[i]], result.centers[c]);
        }
        long double delta = 0;
        for (int j = 0; j < w; ++j)
            delta += (long double)new_costs_[j] - this->costs_[groups[j]];
        if (!(delta < 0) || !isfinite(delta))
            return 0;
        partition.replace_members(groups_, ids, result.labels, result.cluster_sizes);
        for (int j = 0; j < w; ++j) {
            int c = groups[j];
            this->costs_[c] = new_costs_[j];
            this->centers_[c].swap(result.centers[j]);
        }
        this->record_change((double)delta, groups);
        return (double)delta;
    }
};
template <class Point>
ClusteringRefiner(const vector<Point>&, vector<int>, vector<ClusterSizeRange>) -> ClusteringRefiner<Point>;
}
