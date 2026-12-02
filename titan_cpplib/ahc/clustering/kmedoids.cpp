/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/kmedoids.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <chrono>
#include <type_traits>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <numeric>
#include <stdexcept>
#include <vector>
#include "titan_cpplib/alg/random.cpp"
using namespace std;

namespace titan23 {
/// @brief 点の所属、代表点の入力番号、距離の総和、採択した交換数と収束状況
struct KMedoidsResult {
    vector<int> labels, medoids;
    long double total_cost = 0;
    int64_t swaps = 0;
    bool converged = false;
};

namespace kmedoids_detail {
struct Unbounded {
    bool operator()() const { return false; }
};
struct Interrupted {};
template <class Distance> struct MetricDistance {
    Distance distance;
    decltype(auto) operator()(int i, int j) { return distance(i, j); }
};

template <class> inline constexpr bool metric_distance = false;
template <class D> inline constexpr bool metric_distance<MetricDistance<D>> = true;

template <class Distance, bool Cache = false> class State {
    Distance& distance;
    int n, k;
    vector<int> slot, runner_up;
    using Raw = remove_cvref_t<invoke_result_t<Distance&, int, int>>;
    static constexpr bool integral = is_integral_v<Raw> && sizeof(Raw) <= 8;
    using Value = conditional_t<is_same_v<Raw, bool>, uint8_t,
                                conditional_t<integral || is_floating_point_v<Raw>, Raw, long double>>;
    using Sum = conditional_t<integral, conditional_t<(sizeof(Value) <= 4), int64_t, __int128>, long double>;
    static constexpr Value unreachable =
        numeric_limits<Value>::has_infinity ? numeric_limits<Value>::infinity() : numeric_limits<Value>::max();
    Sum total_ = 0;
    vector<vector<Value>> columns_;
    vector<Value> first, second, candidate;
    vector<Sum> penalty, removal;
    vector<vector<int>> members;
    vector<Value> radius, reach, owner_radius, proposal_separation_;
    bool checked_runners_ = true;
    vector<int> evaluated;
    bool removal_ready = false;
    struct PreviousRow {
        int i, owner, second_owner;
        Value closest, next;
    };
    vector<PreviousRow> undo_;
    static constexpr bool metric = metric_distance<Distance>;

    Value cost(int i, int j) const {
        if constexpr (Cache)
            if (!columns_.empty() && !columns_[j].empty())
                return columns_[j][i];
        if constexpr (integral) {
            Value v = distance(i, j);
            if constexpr (is_signed_v<Value>)
                if (v < 0)
                    throw domain_error("kmedoids: negative distance");
            if (i == j && v != 0)
                throw domain_error("kmedoids: nonzero diagonal");
            return v;
        } else {
            long double v = distance(i, j);
            if (!isfinite(v) || v < 0 || (i == j && v != 0))
                throw domain_error("kmedoids: invalid distance");
            return v;
        }
    }

    static Value reach_bound(Value a, Value b) {
        if constexpr (integral)
            return a > numeric_limits<Value>::max() - b ? numeric_limits<Value>::max() : Value(a + b);
        else
            return (a + b) * (Value(1) + 8 * numeric_limits<Value>::epsilon());
    }
    Value upper_reach(int i) const { return reach_bound(first[i], second[i]); }

    // 新代表と各従来代表との距離を使い、1 位にも 2 位にも入らない入力点を省く。
    template <class Stop> Sum add_metric_medoid(int c, vector<Value>& between, Stop stop, bool measure = true) {
        int h = result.medoids[c];
        bool prune = k >= 32 && c >= 8;
        if (prune) {
            between.resize(c);
            for (int j = 0; j < c; ++j)
                between[j] = cost(result.medoids[j], h);
        }
        if (reach.empty() && k >= 32)
            reach.resize(n);
        Sum sum = 0;
        for (int i = 0; i < n; ++i) {
            if ((i & 255) == 0 && stop())
                throw Interrupted{};
            int previous = result.labels[i];
            if (!prune || between[previous] <= reach[i]) {
                int j = slot[i];
                Value d = prune && j >= 0 && j < c ? between[j] : cost(i, h);
                add_to_nearest(i, c, d);
                if (prune || (k >= 32 && c == 7))
                    reach[i] = upper_reach(i);
            }
            if (measure)
                sum += first[i];
        }
        return sum;
    }

    // 同距離では自分自身の代表点、続いてクラスタ番号の小さい順に選ぶ。
    bool better(int i, int a, Value x, int b, Value y) const {
        if (x != y)
            return x < y;
        return b < 0 || a == slot[i] || (b != slot[i] && a < b);
    }

    void add_to_nearest(int i, int c, Value value) {
        int& owner = result.labels[i];
        if (better(i, c, value, owner, first[i])) {
            runner_up[i] = owner;
            second[i] = first[i];
            owner = c;
            first[i] = value;
        } else if (better(i, c, value, runner_up[i], second[i])) {
            runner_up[i] = c;
            second[i] = value;
        }
    }

    void update_nearest(int i, int c) {
        int& owner = result.labels[i];
        if (owner != c && runner_up[i] != c) {
            add_to_nearest(i, c, candidate[i]);
            return;
        }
        const bool was_second = runner_up[i] == c;
        const Value old_second = second[i];
        if (owner == c) {
            owner = runner_up[i];
            first[i] = old_second;
        }
        runner_up[i] = -1;
        second[i] = unreachable;
        add_to_nearest(i, c, candidate[i]);
        if (owner == c || (was_second && candidate[i] <= old_second))
            return;
        // 消えた代表点が上位 2 個にあり、新代表点を入れても 2 位が確定しない行だけを再探索する。
        for (int j = 0; j < k; ++j)
            if (j != c && j != owner) {
                Value v = cost(i, result.medoids[j]);
                if (better(i, j, v, runner_up[i], second[i])) {
                    runner_up[i] = j;
                    second[i] = v;
                }
            }
    }

public:
    using SumType = Sum;
    Sum total_cost() const { return total_; }
    KMedoidsResult result;

    template <class Stop = Unbounded>
    State(int n, vector<int> medoids, Distance& distance, Stop stop = {})
        : distance(distance), n(n), k(medoids.size()), slot(n, -1), runner_up(n, -1), first(n), second(n, unreachable),
          candidate(n), penalty(k) {
        for (int c = 0; c < k; ++c) {
            int i = medoids[c];
            if (i < 0 || i >= n || slot[i] != -1)
                throw invalid_argument("kmedoids: invalid representatives");
            slot[i] = c;
        }
        result.medoids = move(medoids);
        result.labels.resize(n);
        if (n == k) {
            result.labels = slot;
            for (int i = 0; i < n; ++i)
                cost(i, i);
            result.converged = true;
            return;
        }
        if constexpr (metric) {
            fill(first.begin(), first.end(), unreachable);
            fill(result.labels.begin(), result.labels.end(), -1);
            vector<Value> between;
            for (int c = 0; c < k; ++c)
                total_ = add_metric_medoid(c, between, stop, c + 1 == k);
        } else {
            for (int i = 0; i < n; ++i) {
                if ((i & 31) == 0 && stop())
                    throw Interrupted{};
                result.labels[i] = 0;
                first[i] = cost(i, result.medoids[0]);
                for (int c = 1; c < k; ++c)
                    add_to_nearest(i, c, cost(i, result.medoids[c]));
                total_ += first[i];
            }
        }
        result.total_cost = (long double)total_;
        if (!isfinite(result.total_cost))
            throw overflow_error("kmedoids: total cost overflow");
    }

    State(int n, int k, Distance& distance, Random& random)
        : distance(distance), n(n), k(k), slot(n, -1), runner_up(n, -1), first(n, unreachable), second(n, unreachable),
          candidate(n), penalty(k) {
        result.labels.assign(n, -1);
        result.medoids.reserve(k);
        vector<Value> between;
        int chosen = random.randrange(n);
        for (int c = 0; c < k; ++c) {
            slot[chosen] = c;
            result.medoids.push_back(chosen);
            Sum sum = 0;
            if constexpr (metric)
                sum = add_metric_medoid(c, between, Unbounded{});
            else
                for (int i = 0; i < n; ++i) {
                    add_to_nearest(i, c, cost(i, chosen));
                    sum += first[i];
                }
            total_ = sum;
            result.total_cost = (long double)sum;
            if (!isfinite((long double)sum))
                throw overflow_error("kmedoids: total cost overflow");
            if (c + 1 == k)
                break;
            if (sum == 0) {
                vector<int> unused;
                for (int i = 0; i < n; ++i)
                    if (slot[i] < 0)
                        unused.push_back(i);
                for (int j = 0; (int)result.medoids.size() < k; ++j) {
                    swap(unused[j], unused[random.randrange(j, unused.size())]);
                    int id = unused[j];
                    slot[id] = result.labels[id] = result.medoids.size();
                    result.medoids.push_back(id);
                }
                result.converged = true;
                break;
            }
            long double t = ((long double)(random.rand_u64() >> 11) / 9007199254740992.0L) * sum;
            for (int i = 0; i < n; ++i)
                if (first[i] > 0) {
                    chosen = i;
                    if (t < first[i])
                        break;
                    t -= first[i];
                }
        }
    }

    // 標本差分のうち、代表点の除去に依存する項だけを全点から求める。
    void removal_costs() {
        if (removal_ready)
            return;
        removal.assign(k, 0);
        if constexpr (metric) {
            if (members.empty())
                members.resize(k);
            for (auto& row : members)
                row.clear();
            radius.assign(k, 0);
            owner_radius.assign(k, 0);
            reach.resize(n);
            if (evaluated.empty())
                evaluated.assign(n, -1);
        }
        if (k > 1)
            for (int i = 0; i < n; ++i) {
                int c = result.labels[i];
                removal[c] += Sum(second[i]) - Sum(first[i]);
                if constexpr (metric) {
                    members[c].push_back(i);
                    reach[i] = upper_reach(i);
                    radius[c] = max(radius[c], reach[i]);
                    owner_radius[c] = max(owner_radius[c], reach_bound(first[i], first[i]));
                }
            }
        removal_ready = true;
    }

    long double estimate(int h, const vector<int>& sample) {
        Sum common = 0;
        if (k == 1) {
            for (int i : sample)
                common += Sum(cost(i, h)) - Sum(first[i]);
            return common;
        }
        penalty.assign(k, 0);
        for (int i : sample) {
            Sum d = cost(i, h), a = first[i], b = second[i];
            if (d >= b)
                continue;
            common += min(d - a, Sum(0));
            penalty[result.labels[i]] += max(d, a) - b;
        }
        long double fraction = (long double)sample.size() / n;
        long double best = numeric_limits<long double>::infinity();
        for (int c = 0; c < k; ++c)
            best = min(best, removal[c] * fraction + penalty[c]);
        return common + best;
    }

    template <class Stop> bool alternate(Random& random, Stop stop) {
        vector<vector<int>> members(k);
        vector<Sum> within(k);
        for (int i = 0; i < n; ++i) {
            int c = result.labels[i];
            members[c].push_back(i);
            within[c] += first[i];
        }
        auto next = result.medoids;
        vector<pair<Sum, int>> ranked;
        int changes = 0;
        for (int c = 0; c < k && !stop(); ++c) {
            auto& group = members[c];
            if (group.size() <= 1 || within[c] == 0)
                continue;
            Sum best = within[c];
            if (group.size() <= 40) {
                for (int h : group)
                    if (h != next[c]) {
                        Sum total = 0;
                        for (int i : group) {
                            total += cost(i, h);
                            if (total >= best)
                                break;
                        }
                        if (total < best) {
                            best = total;
                            next[c] = h;
                        }
                    }
            } else {
                int candidates = min<int>(40, group.size()), voters = min<int>(64, group.size());
                for (int j = 0; j < max(candidates, voters); ++j)
                    swap(group[j], group[random.randrange(j, group.size())]);
                ranked.clear();
                for (int j = 0; j < candidates; ++j) {
                    int h = group[j];
                    Sum score = 0;
                    for (int q = 0; q < voters; ++q)
                        score += cost(group[q], h);
                    ranked.emplace_back(score, h);
                }
                int finalists = min(4, candidates);
                partial_sort(ranked.begin(), ranked.begin() + finalists, ranked.end());
                for (int j = 0; j < finalists; ++j) {
                    int h = ranked[j].second;
                    Sum total = 0;
                    for (int i : group) {
                        total += cost(i, h);
                        if (total >= best)
                            break;
                    }
                    if (total < best) {
                        best = total;
                        next[c] = h;
                    }
                }
            }
            changes += next[c] != result.medoids[c];
        }
        if (!changes || stop())
            return false;
        try {
            State proposed(n, move(next), distance, stop);
            if (proposed.total_ >= total_)
                return false;
            proposed.result.swaps = result.swaps + changes;
            total_ = proposed.total_;
            result = move(proposed.result);
            slot = move(proposed.slot);
            runner_up = move(proposed.runner_up);
            first = move(proposed.first);
            second = move(proposed.second);
            removal_ready = false;
            return true;
        } catch (const Interrupted&) {
            return false;
        }
    }

    bool is_medoid(int h) const { return slot[h] >= 0; }

    void cache_distances(size_t bytes) {
        if constexpr (Cache) {
            if ((size_t)n <= bytes / sizeof(Value) / (size_t)n)
                columns_.resize(n);
        }
    }
    // 距離は状態の使用中は固定。列を初めて選んだ時に検査し、完全に取得できた列だけ残す
    const Value* prepare_column(int h) {
        if (columns_.empty())
            return nullptr;
        auto& col = columns_[h];
        if (col.empty()) {
            vector<Value> values;
            values.reserve(n);
            for (int i = 0; i < n; ++i)
                values.push_back(cost(i, h));
            col.swap(values);
        }
        return col.data();
    }
    bool evaluate_column(const Value* col, int requested, bool improving, int& c, Sum& total) {
        if (requested >= 0)
            c = requested;
        else {
            Sum common = 0;
            fill(penalty.begin(), penalty.end(), 0);
            for (int i = 0; i < n; ++i) {
                Sum d = col[i], a = first[i], b = second[i], take = min(d, a);
                common += take - a;
                penalty[result.labels[i]] += min(d, b) - take;
            }
            c = min_element(penalty.begin(), penalty.end()) - penalty.begin();
            if constexpr (integral) {
                total = total_ + common + penalty[c];
                return !improving || total < total_;
            }
        }
        total = 0;
        for (int i = 0; i < n; ++i)
            total += min(col[i], result.labels[i] == c ? second[i] : first[i]);
        if constexpr (!integral)
            if (!isfinite(total))
                throw overflow_error("kmedoids: proposal cost overflow");
        return !improving || total < total_;
    }

    template <class Stop> bool evaluate_replacement(int h, int c, Stop stop, Sum& total) {
        if constexpr (metric) {
            if (k >= 16) {
                removal_costs();
                checked_runners_ = false;
                proposal_separation_.resize(k);
                Sum delta = removal[c];
                unsigned seen = 0;
                for (int a = 0; a < k; ++a) {
                    if (stop())
                        return false;
                    Value separation = proposal_separation_[a] = cost(result.medoids[a], h);
                    if (separation > (a == c ? radius[a] : owner_radius[a]))
                        continue;
                    for (int i : members[a]) {
                        if ((seen++ & 255U) == 0 && stop())
                            return false;
                        Value without = a == c ? second[i] : first[i];
                        if (separation > reach_bound(first[i], without))
                            continue;
                        Value d = i == result.medoids[a] ? separation : cost(i, h);
                        candidate[i] = d;
                        evaluated[i] = h;
                        if (d < without)
                            delta += Sum(d) - Sum(without);
                    }
                }
                if constexpr (integral)
                    total = total_ + delta;
                else {
                    total = 0;
                    for (int i = 0; i < n; ++i) {
                        Value without = result.labels[i] == c ? second[i] : first[i];
                        total += evaluated[i] == h ? min(without, candidate[i]) : without;
                    }
                    if (!isfinite(total))
                        throw overflow_error("kmedoids: proposal cost overflow");
                }
                return true;
            }
            if (k > 1 && evaluated.empty())
                evaluated.assign(n, -1);
        }
        total = 0;
        for (int i = 0; i < n; ++i) {
            if ((i & 255) == 0 && stop())
                return false;
            Value d = cost(i, h);
            candidate[i] = d;
            if constexpr (metric)
                if (k > 1)
                    evaluated[i] = h;
            total += min(d, result.labels[i] == c ? second[i] : first[i]);
        }
        if constexpr (!integral)
            if (!isfinite(total))
                throw overflow_error("kmedoids: proposal cost overflow");
        return true;
    }

    template <class Stop> bool evaluate_swap(int h, int requested, bool improving, Stop stop, int& c, Sum& total) {
        if (is_medoid(h))
            return false;
        checked_runners_ = true;
        if constexpr (Cache)
            if (const Value* values = prepare_column(h))
                return evaluate_column(values, requested, improving, c, total);
        if (requested >= 0) {
            c = requested;
            return evaluate_replacement(h, c, stop, total) && (!improving || total < total_);
        }
        Sum common = 0;
        auto stored = [&](int i) {
            if constexpr (metric)
                if (k > 1 && evaluated[i] != h)
                    return unreachable;
            return candidate[i];
        };
        auto sum_all = [&](bool read_stored) {
            common = 0;
            fill(penalty.begin(), penalty.end(), 0);
            for (int i = 0; i < n; ++i) {
                if ((i & 255) == 0 && stop())
                    return false;
                Sum d = read_stored ? stored(i) : (candidate[i] = cost(i, h));
                Sum a = first[i], b = second[i];
                Sum take = min(d, a);
                common += take - a;
                penalty[result.labels[i]] += min(d, b) - take;
            }
            return true;
        };
        if constexpr (metric) {
            if (k > 1) {
                removal_costs();
                penalty = removal;
                // d(m,h)>d(i,m)+d(i,2位) なら、h は i の上位 2 代表に入らない。
                unsigned scanned = 0;
                for (int c = 0; c < k; ++c) {
                    if (stop())
                        return false;
                    Value center_distance = cost(result.medoids[c], h);
                    if (center_distance > radius[c])
                        continue;
                    for (int i : members[c]) {
                        if ((scanned++ & 255U) == 0 && stop())
                            return false;
                        Sum a = first[i], b = second[i];
                        if (center_distance > reach[i])
                            continue;
                        Value value = i == result.medoids[c] ? center_distance : cost(i, h);
                        evaluated[i] = h;
                        candidate[i] = value;
                        if (value >= b)
                            continue;
                        common += min(Sum(value) - a, Sum(0));
                        penalty[c] += max(Sum(value), a) - b;
                    }
                }
                if constexpr (!integral) {
                    int c = min_element(penalty.begin(), penalty.end()) - penalty.begin();
                    // 大きい項が相殺した場合に、非負の増分を点番号順で計算し直す
                    if (abs(common + penalty[c]) <=
                        16 * numeric_limits<long double>::epsilon() * n * (abs(common) + removal[c]))
                        if (!sum_all(true))
                            return false;
                }
            } else if (!sum_all(false))
                return false;
        } else if (!sum_all(false))
            return false;
        c = min_element(penalty.begin(), penalty.end()) - penalty.begin();
        if (improving && common + penalty[c] >= 0)
            return false;
        total = 0;
        if constexpr (integral)
            total = total_ + (common + penalty[c]);
        else {
            for (int i = 0; i < n; ++i)
                total += min(stored(i), result.labels[i] == c ? second[i] : first[i]);
            if (!isfinite(total))
                throw overflow_error("kmedoids: proposal cost overflow");
            if (improving && total >= total_)
                return false;
        }
        return true;
    }

    template <bool Transactional> void apply_swap(int h, int c, Sum total) {
        if constexpr (Transactional) {
            undo_.clear();
            undo_.reserve(n);
        }
        int previous = result.medoids[c];
        slot[previous] = -1;
        slot[h] = c;
        result.medoids[c] = h;
        const Value* values = nullptr;
        if constexpr (Cache)
            if (!columns_.empty())
                values = columns_[h].data();
        auto update = [&] {
            for (int i = 0; i < n; ++i) {
                if (values)
                    candidate[i] = values[i];
                else if constexpr (metric)
                    if (k > 1 && evaluated[i] != h) {
                        if (result.labels[i] != c && runner_up[i] != c &&
                            (checked_runners_ || proposal_separation_[result.labels[i]] > reach[i]))
                            continue;
                        candidate[i] = cost(i, h);
                        evaluated[i] = h;
                    }
                if (result.labels[i] != c && runner_up[i] != c && candidate[i] > second[i])
                    continue;
                if constexpr (Transactional)
                    undo_.push_back({i, result.labels[i], runner_up[i], first[i], second[i]});
                update_nearest(i, c);
            }
        };
        if constexpr (Transactional) {
            try {
                update();
            } catch (...) {
                result.medoids[c] = previous;
                slot[h] = -1;
                slot[previous] = c;
                for (auto row : undo_) {
                    result.labels[row.i] = row.owner;
                    runner_up[row.i] = row.second_owner;
                    first[row.i] = row.closest;
                    second[row.i] = row.next;
                }
                throw;
            }
        } else
            update();
        removal_ready = false;
        total_ = total;
        result.total_cost = (long double)total;
        ++result.swaps;
        result.converged = total == 0;
    }
    template <class Stop> bool try_swap(int h, Stop stop) {
        int c;
        Sum total;
        if (!evaluate_swap(h, -1, true, stop, c, total))
            return false;
        apply_swap<false>(h, c, total);
        return true;
    }
};
}

/// @brief 対称で三角不等式を満たす距離関数に印を付け、K-medoids の交換で不要な距離計算を省く
template <class Distance> auto kmedoids_metric_distance(Distance distance) {
    return kmedoids_detail::MetricDistance<Distance>{move(distance)};
}

/// @brief 問題固有の探索から代表点の交換を指定し、各点の最近・次近代表を使って差分を求める
template <class Distance> class KMedoidsState {
    using State = kmedoids_detail::State<Distance, true>;
    struct Data {
        Distance distance;
        State state;
        Data(int n, vector<int> medoids, Distance value) : distance(move(value)), state(n, move(medoids), distance) {}
    };
    unique_ptr<Data> data_;

public:
    using CostSum = typename State::SumType;
    struct Swap {
        int cluster, removed, added;
        CostSum delta;
    };

private:
    optional<Swap> pending_;
    CostSum next_ = 0;

public:
    /// @brief 指定した代表点から構築する。distance(i,j) は非負、対角は 0 とし、状態を使う間は固定する
    /// distance_cache_bytes に全点対の距離が収まる場合は、要求された列を遅延保存する。0 なら保存しない
    KMedoidsState(int n, vector<int> medoids, Distance distance, size_t distance_cache_bytes = 4u * 1024u * 1024u) {
        if (n < 1 || medoids.empty() || medoids.size() > (size_t)n)
            throw invalid_argument("kmedoids: invalid dimensions");
        data_ = make_unique<Data>(n, move(medoids), move(distance));
        data_->state.cache_distances(distance_cache_bytes);
    }
    /// @brief 現在の所属・代表点・距離の和を参照する / O(1)
    const KMedoidsResult& result() const { return data_->state.result; }
    /// @brief 距離の和を整数距離なら整数で返す / O(1)
    CostSum total_cost() const { return data_->state.total_cost(); }
    /// @brief 新代表 h を入れる交換を評価する。cluster を省略すると全組から最良の交換を選ぶ / O(n+k)、距離が固定の場合
    optional<Swap> prepare(int h, int cluster = -1) {
        pending_.reset();
        auto& state = data_->state;
        int k = state.result.medoids.size();
        if (h < 0 || h >= (int)state.result.labels.size() || cluster < -1 || cluster >= k)
            throw out_of_range("kmedoids: invalid proposal");
        int c;
        if (!state.evaluate_swap(h, cluster, false, kmedoids_detail::Unbounded{}, c, next_))
            return nullopt;
        pending_ = Swap{c, state.result.medoids[c], h, next_ - state.total_cost()};
        return pending_;
    }
    /// @brief 準備した交換を反映する。次近代表の再計算を要する行数を r として O(n+rk)
    void advance() {
        if (!pending_)
            throw logic_error("kmedoids: no prepared swap");
        auto move = *pending_;
        pending_.reset();
        data_->state.template apply_swap<true>(move.added, move.cluster, next_);
    }
    /// @brief 準備した交換を破棄する / O(1)
    void rollback() { pending_.reset(); }
};

/// @brief 初期代表点から FasterPAM で改善する / 候補評価 O(n+k)、交換後は上位 2 点が不明な行だけを再探索する
template <class Distance>
KMedoidsResult kmedoids_from_medoids(int n, vector<int> medoids, Distance distance, int max_passes = 10) {
    if (n < 1 || medoids.empty() || medoids.size() > (size_t)n || max_passes < 0)
        throw invalid_argument("kmedoids: invalid size or pass count");
    kmedoids_detail::State state(n, move(medoids), distance);
    auto& result = state.result;
    for (int pass = 0; pass < max_passes && result.total_cost > 0; ++pass) {
        bool changed = false;
        for (int h = 0; h < n; ++h)
            changed |= state.try_swap(h, [] { return false; });
        if (!changed) {
            result.converged = true;
            break;
        }
    }
    result.converged |= result.total_cost == 0;
    return move(result);
}

/// @brief 異なる k 個の点を初期代表点に選び、点から代表点への距離の総和を小さくする
template <class Distance>
KMedoidsResult kmedoids(int n, int k, Distance distance, int max_passes = 10, uint32_t seed = 23) {
    if (k < 1 || k > n)
        throw invalid_argument("kmedoids: invalid cluster count");
    vector<int> order(n);
    iota(order.begin(), order.end(), 0);
    Random random(seed);
    for (int i = 0; i < k; ++i)
        swap(order[i], order[random.randrange(i, n)]);
    order.resize(k);
    return kmedoids_from_medoids(n, move(order), move(distance), max_passes);
}

namespace kmedoids_detail {
template <class Distance, class Stop> void search(State<Distance>& state, int n, Random& random, Stop stop) {
    if (state.result.total_cost == 0 || stop())
        return;
    const int k = state.result.medoids.size();
    vector<int> order(n), sample;
    iota(order.begin(), order.end(), 0);
    for (int i = 0; i < 2 && !stop(); ++i)
        if (!state.alternate(random, stop))
            break;
    state.removal_costs();
    int pass = 0;
    while (!stop() && state.result.total_cost > 0) {
        bool changed = false;
        random.shuffle(order);
        if (n < 512 || pass % 3 == 2) {
            // 全候補を 1 周して改善しなければ、1 代表点の交換について局所最適である。
            for (int h : order) {
                if (stop())
                    return;
                changed |= state.try_swap(h, stop);
            }
            if (!changed && !stop()) {
                state.result.converged = true;
                break;
            }
            if (changed)
                state.removal_costs();
        } else {
            // 一部の点で候補の順位を付け、上位候補の採否は全点のコストで決める。
            int votes = min(n, max(48, 2 * min(128, k)));
            sample.resize(votes);
            for (int i = 0; i < n && !stop();) {
                int end = i + min(12, n - i);
                if ((i % 96) == 0)
                    for (int& point : sample)
                        point = random.randrange(n);
                long double best = numeric_limits<long double>::infinity();
                int chosen = -1;
                for (int p = i; p < end; ++p)
                    if (!state.is_medoid(order[p])) {
                        long double estimate = state.estimate(order[p], sample);
                        if (estimate < best) {
                            best = estimate;
                            chosen = order[p];
                        }
                    }
                if (chosen >= 0 && state.try_swap(chosen, stop)) {
                    changed = true;
                    state.removal_costs();
                }
                i = end;
            }
        }
        pass = (pass + 1) % 3;
    }
    state.result.converged |= state.result.total_cost == 0;
}
}

/// @brief 距離に比例して代表点を初期化し、時間予算内で K-medoids の総コストを改善する / 初期化 O(nk)
template <class Distance>
KMedoidsResult kmedoids_search(int n, int k, Distance distance, double time_ms, uint32_t seed = 23) {
    using Clock = chrono::steady_clock;
    auto start = Clock::now();
    if (k < 1 || k > n || !isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("kmedoids_search: invalid arguments");
    Random random(seed);
    if (k == n)
        return kmedoids(n, k, move(distance), 0, seed);
    kmedoids_detail::State state(n, k, distance, random);
    kmedoids_detail::search(state, n, random,
                            [&] { return chrono::duration<double, milli>(Clock::now() - start).count() >= time_ms; });
    state.result.converged |= state.result.total_cost == 0;
    return move(state.result);
}

/// @brief 指定した代表点から、時間予算 [ms] 内で K-medoids を改善する
template <class Distance>
KMedoidsResult kmedoids_search_from_medoids(int n, vector<int> medoids, Distance distance, double time_ms,
                                            uint32_t seed = 23) {
    using Clock = chrono::steady_clock;
    auto start = Clock::now();
    if (n < 1 || medoids.empty() || medoids.size() > (size_t)n || !isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("kmedoids_search: invalid arguments");
    Random random(seed);
    kmedoids_detail::State state(n, move(medoids), distance);
    kmedoids_detail::search(state, n, random,
                            [&] { return chrono::duration<double, milli>(Clock::now() - start).count() >= time_ms; });
    state.result.converged |= state.result.total_cost == 0;
    return move(state.result);
}
}
