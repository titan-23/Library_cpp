/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/euclidean_center_state.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/euclidean_kmeans.cpp"
#include <variant>
using namespace std;
namespace titan23 {
/// @brief 任意の中心座標の置換を評価する。各点は常に最近中心に属し、同距離では中心番号が小さい方を選ぶ
class EuclideanCenterState {
    static constexpr int Block = 32;
    using S = SimdVec<double>;
    static_assert(Block >= S::LANES && Block % S::LANES == 0);
    template <class T> struct Distances { vector<T> first, second, candidate, table; };
    int n_, d_, k_;
    size_t stride_, table_bytes_;
    vector<double> tiles_, proposal_;
    vector<long double> removal_, weights_;
    vector<vector<double>> centers_;
    vector<int> labels_, second_ids_;
    vector<unsigned char> wide_centers_;
    bool wide_points_ = false, wide_proposal_ = false;
    variant<Distances<double>, Distances<long double>> distances_;
    long double total_ = 0, proposed_total_ = 0;
    int pending_ = -1;
    static bool wide(double x) { return abs(x) > 0x1p450 || (x != 0 && abs(x) < 0x1p-450); }
    template <class Center> bool read_center(const Center& center, vector<double>& to) const {
        if (center.size() != (size_t)d_)
            throw invalid_argument("center state: invalid dimension");
        bool extended = false;
        to.resize(d_);
        for (int a = 0; a < d_; ++a) {
            double x = double(center[a]);
            if (!isfinite(x))
                throw invalid_argument("center state: nonfinite center");
            to[a] = x;
            extended |= wide(x);
        }
        return extended;
    }
    template <class T> T squared(int i, const vector<double>& center, bool extended) const {
        if constexpr (is_same_v<T, long double>)
            if (!extended)
                return squared<double>(i, center, false);
        const double* row = tiles_.data() + (size_t)(i / Block) * d_ * Block + i % Block;
        T sum = 0;
        for (int a = 0; a < d_; ++a) {
            T dx = T(row[(size_t)a * Block]) - center[a];
            sum += simd_vec_detail::round_product(dx * dx);
        }
        return sum;
    }
    template <class T> void column(const vector<double>& center, vector<T>& out, bool extended) const {
        if constexpr (is_same_v<T, double>) {
            for (size_t l = 0; l < stride_; l += Block) {
                const double* tile = tiles_.data() + l * d_;
                for (int j = 0; j < Block; j += S::LANES) {
                    auto value = S::set1(0.);
                    for (int a = 0; a < d_; ++a) {
                        auto dx = S::sub(S::loadu(tile + (size_t)a * Block + j), S::set1(center[a]));
                        value = S::add(value, S::mul_rounded(dx, dx));
                    }
                    S::storeu(out.data() + l + j, value);
                }
            }
        } else
            for (int i = 0; i < n_; ++i)
                out[i] = squared<T>(i, center, extended);
    }
    template <class T> static bool better(T x, int c, T y, int h) { return h < 0 || x < y || (x == y && c < h); }
    template <class T>
    static void insert(Distances<T>& s, vector<int>& labels, vector<int>& seconds, int i, int c, T x) {
        if (better(x, c, s.first[i], labels[i])) {
            s.second[i] = s.first[i];
            seconds[i] = labels[i];
            s.first[i] = x;
            labels[i] = c;
        } else if (better(x, c, s.second[i], seconds[i])) {
            s.second[i] = x;
            seconds[i] = c;
        }
    }
    template <class T> void initialize() {
        Distances<T> s;
        s.first.assign(n_, numeric_limits<T>::infinity());
        s.second = s.first;
        s.candidate.resize(stride_);
        if ((size_t)n_ <= table_bytes_ / sizeof(T) / k_)
            s.table.resize((size_t)n_ * k_);
        vector<int> labels(n_, -1), seconds(n_, -1);
        for (int c = 0; c < k_; ++c) {
            column(centers_[c], s.candidate, wide_centers_[c]);
            for (int i = 0; i < n_; ++i) {
                T x = s.candidate[i];
                if (!s.table.empty())
                    s.table[(size_t)i * k_ + c] = x;
                insert(s, labels, seconds, i, c, x);
            }
        }
        long double total = 0;
        if (weights_.empty())
            total = accumulate(s.first.begin(), s.first.end(), 0.L);
        else
            for (int i = 0; i < n_; ++i)
                if (weights_[i] != 0)
                    total += weights_[i] * s.first[i];
        if (!isfinite(total))
            throw overflow_error("center state: nonfinite cost");
        distances_ = move(s);
        labels_.swap(labels);
        second_ids_.swap(seconds);
        total_ = total;
    }
    // 広い指数範囲の中心を初めて受け取ったとき、採択済みの距離と順位をそのまま広い型に移す。
    void widen_distances() {
        const auto& old = get<Distances<double>>(distances_);
        Distances<long double> next;
        next.first.assign(old.first.begin(), old.first.end());
        next.second.assign(old.second.begin(), old.second.end());
        next.candidate.resize(stride_);
        if (!old.table.empty() && old.table.size() <= table_bytes_ / sizeof(long double))
            next.table.assign(old.table.begin(), old.table.end());
        distances_ = move(next);
    }
    template <class Center> void stage(const Center& next) {
        pending_ = -1;
        wide_proposal_ = read_center(next, proposal_) || wide_points_;
        if (wide_proposal_ && holds_alternative<Distances<double>>(distances_))
            widen_distances();
        visit([&](auto& s) { column(proposal_, s.candidate, wide_proposal_); }, distances_);
    }
    void check_center(int c) const {
        if (c < 0 || c >= k_)
            throw out_of_range("center state: invalid center");
    }
    template <class T> long double evaluate(const Distances<T>& s, int c) {
        long double delta = 0, sum = 0;
        auto accumulate_cost = [&]<bool weighted>() {
            for (int i = 0; i < n_; ++i) {
                if constexpr (weighted)
                    if (weights_[i] == 0)
                        continue;
                T closest = min(s.candidate[i], labels_[i] == c ? s.second[i] : s.first[i]);
                long double change = (long double)closest - s.first[i];
                if constexpr (weighted) {
                    sum += weights_[i] * closest;
                    delta += weights_[i] * change;
                } else {
                    sum += closest;
                    delta += change;
                }
            }
        };
        if (weights_.empty())
            accumulate_cost.template operator()<false>();
        else
            accumulate_cost.template operator()<true>();
        if (!isfinite(sum))
            throw overflow_error("center state: nonfinite cost");
        proposed_total_ = sum;
        pending_ = c;
        return delta;
    }
    // 全距離を保存している行のうち、1 位を除いた最小値とその番号を求める。
    pair<double, int> cached_runner(double* row, int owner) const {
        double first = row[owner];
        row[owner] = numeric_limits<double>::infinity();
        auto value = S::set1(numeric_limits<double>::infinity());
        auto ids = S::iset1(numeric_limits<int>::max()), index = S::iota(), step = S::iset1(S::LANES);
        int h = 0;
        for (; h <= k_ - S::LANES; h += S::LANES) {
            auto next = S::loadu(row + h);
            auto take = S::lt(next, value);
            value = S::select(take, next, value);
            ids = S::iselect(take, index, ids);
            index = S::iadd(index, step);
        }
        auto [v, id] = S::argmin(value, ids);
        for (; h < k_; ++h)
            if (row[h] < v) {
                v = row[h];
                id = h;
            }
        row[owner] = first;
        return {v, (int)id};
    }
    template <class T> void commit(Distances<T>& s, int c) {
        for (int i = 0; i < n_; ++i) {
            T x = s.candidate[i];
            if (!s.table.empty())
                s.table[(size_t)i * k_ + c] = x;
            if (k_ == 1) {
                s.first[i] = x;
                continue;
            }
            if (labels_[i] != c && second_ids_[i] != c) {
                insert(s, labels_, second_ids_, i, c, x);
                continue;
            }
            T old_second = s.second[i];
            int old_second_id = second_ids_[i];
            if (labels_[i] == c) {
                labels_[i] = second_ids_[i];
                s.first[i] = s.second[i];
            }
            second_ids_[i] = -1;
            s.second[i] = numeric_limits<T>::infinity();
            insert(s, labels_, second_ids_, i, c, x);
            if (k_ == 2 || better(x, c, old_second, old_second_id) || (x == old_second && c == old_second_id))
                continue;
            // 新候補が以前の 2 位より遠ければ、以前の 3 位が新たな 2 位になる場合がある。
            if constexpr (is_same_v<T, double>) {
                if (!s.table.empty() && k_ >= 2 * S::LANES) {
                    tie(s.second[i], second_ids_[i]) = cached_runner(s.table.data() + (size_t)i * k_, labels_[i]);
                    continue;
                }
            }
            for (int h = 0; h < k_; ++h)
                if (h != c && h != labels_[i]) {
                    T v = s.table.empty() ? squared<T>(i, centers_[h], wide_centers_[h]) : s.table[(size_t)i * k_ + h];
                    if (better(v, h, s.second[i], second_ids_[i])) {
                        s.second[i] = v;
                        second_ids_[i] = h;
                    }
                }
        }
    }

    void accept_center(int c, long double total) {
        wide_centers_[c] = wide_proposal_;
        centers_[c].swap(proposal_);
        total_ = total;
        pending_ = -1;
    }

    template <class Point, class Center> void build(const vector<Point>& points, const vector<Center>& centers) {
        kmeans_detail::check_lloyd_input(points.size(), 1, 1);
        if (points.front().size() == 0 || points.front().size() > (size_t)numeric_limits<int>::max())
            throw invalid_argument("center state: invalid point dimension");
        if (centers.empty() || centers.size() > (size_t)numeric_limits<int>::max())
            throw invalid_argument("center state: invalid center count");
        n_ = points.size();
        d_ = points[0].size();
        k_ = centers.size();
        stride_ = ((size_t)n_ + Block - 1) / Block * Block;
        if (stride_ > tiles_.max_size() / d_)
            throw length_error("center state: too many coordinates");
        tiles_.assign(stride_ * d_, 0);
        for (int i = 0; i < n_; ++i) {
            if (points[i].size() != (size_t)d_)
                throw invalid_argument("center state: invalid point dimension");
            for (int a = 0; a < d_; ++a) {
                double x = double(points[i][a]);
                if (!isfinite(x))
                    throw invalid_argument("center state: nonfinite point");
                tiles_[((size_t)(i / Block) * d_ + a) * Block + i % Block] = x;
                wide_points_ |= wide(x);
            }
        }
        centers_.resize(k_);
        wide_centers_.resize(k_);
        bool extended = wide_points_;
        for (int c = 0; c < k_; ++c) {
            wide_centers_[c] = read_center(centers[c], centers_[c]) || wide_points_;
            extended |= wide_centers_[c];
        }
        if (extended)
            initialize<long double>();
        else
            initialize<double>();
    }

public:
    /// @brief 点と中心をコピーし初期の最近・次近中心を求める / O(nkd)。距離表の保存予算はバイト単位
    template <class Point, class Center>
    EuclideanCenterState(const vector<Point>& points, const vector<Center>& centers,
                         size_t distance_cache_bytes = 4u * 1024u * 1024u)
        : table_bytes_(distance_cache_bytes) {
        build(points, centers);
    }
    /// @brief 各点に有限・非負の重みを指定する。評価値は重み付き二乗誤差の和
    template <class Point, class Center, class Weight>
    EuclideanCenterState(const vector<Point>& points, const vector<Center>& centers, const vector<Weight>& weights,
                         size_t distance_cache_bytes = 4u * 1024u * 1024u)
        : table_bytes_(distance_cache_bytes), weights_(weights.begin(), weights.end()) {
        if (weights_.size() != points.size())
            throw invalid_argument("center state: invalid weight count");
        for (long double w : weights_)
            if (!(w >= 0) || !isfinite(w))
                throw invalid_argument("center state: invalid weight");
        build(points, centers);
    }
    /// @brief 中心 c を next に置いた場合の SSE の増分を返す / 通常 O(nd)。次の prepare で候補を差し替えられる
    template <class Center> long double prepare(int c, const Center& next) {
        check_center(c);
        stage(next);
        return visit([&](const auto& s) { return evaluate(s, c); }, distances_);
    }
    /// @brief next への置換後の SSE が最小となる中心番号と増分を返し、採択候補にする / 通常 O(nd+k)
    template <class Center> pair<int, long double> prepare_best(const Center& next) {
        stage(next);
        removal_.assign(k_, 0);
        return visit(
            [&](const auto& s) -> pair<int, long double> {
                // 全点に共通する新中心の利得を除く。最近中心を外した場合の補正だけが中心番号に依存する。
                for (int i = 0; i < n_; ++i) {
                    if (!weights_.empty() && weights_[i] == 0)
                        continue;
                    long double extra = (long double)min(s.candidate[i], s.second[i]) - min(s.candidate[i], s.first[i]);
                    removal_[labels_[i]] += weights_.empty() ? extra : weights_[i] * extra;
                }
                int c = min_element(removal_.begin(), removal_.end()) - removal_.begin();
                return {c, evaluate(s, c)};
            },
            distances_);
    }
    /// @brief 直近の候補を採択し、所属と最近・次近中心を更新する
    void advance() {
        if (pending_ < 0)
            throw logic_error("center state: no candidate");
        visit([&](auto& s) { commit(s, pending_); }, distances_);
        accept_center(pending_, proposed_total_);
    }
    /// @brief 中心を直ちに置き換え、更新後の SSE を返す
    template <class Center> long double set_center(int c, const Center& next) {
        check_center(c);
        stage(next);
        if (auto* s = get_if<Distances<double>>(&distances_); s && weights_.empty()) {
            commit(*s, c);
            accept_center(c, accumulate(s->first.begin(), s->first.end(), 0.L));
        } else {
            visit([&](const auto& s) { return evaluate(s, c); }, distances_);
            advance();
        }
        return total_;
    }
    /// @brief 未採択の候補を破棄する / O(1)
    void rollback() { pending_ = -1; }
    /// @brief 全点の最近中心までの二乗距離の総和を返す / O(1)
    long double total_cost() const { return total_; }
    /// @brief 各点の最近中心番号を入力順に参照する / O(1)
    const vector<int>& labels() const { return labels_; }
    /// @brief 現在の中心座標を参照する / O(1)
    const vector<vector<double>>& centers() const { return centers_; }
};
}
