/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/dynamic_clustering_assignment.cpp
#pragma once
#include <optional>
#include <span>
#include <tuple>
#include "titan_cpplib/ahc/clustering/clustering_auction.cpp"
#include "titan_cpplib/ahc/clustering/clustering_partition.cpp"
using namespace std;

namespace titan23 {
/// @brief 点・組ごとの費用変更に合わせて、点数制約付き整数割当の最適解を更新する
class DynamicClusteringAssignment {
    using Wide = __int128;
    using Layout = clustering_auction_detail::Layout;
    Layout layout_;
    vector<int> local_;
    vector<long long> matrix_, row_buffer_, column_buffer_;
    optional<ClusteringPartition> partition_;
    vector<Wide> price_, distance_;
    Wide shared_price_ = 0;
    vector<int> prev_group_, prev_point_;
    vector<unsigned char> settled_;
    vector<pair<int, int>> moves_;
    long long total_ = 0;
    bool independent_ = false;
    vector<int> free_targets_, incoming_;
    vector<int> column_slot_, columns_;
    vector<long long> column_values_;
    vector<Wide> limits_, correction_, fees_;
    template <class Cost> int minimum_row(int first, Cost cost) const {
        int best = first;
        auto minimum = cost(first);
        for (int c = 0; c < groups(); ++c)
            if (c != first) {
                auto candidate = cost(c);
                if (candidate < minimum) {
                    minimum = candidate;
                    best = c;
                }
            }
        return best;
    }
    void put_independent(int i, int c, long long new_cost) {
        long long sum = checked_total(Wide(total_) + new_cost - row(i)[owner(i)]);
        partition_->move_point(i, layout_.active[c]);
        total_ = sum;
    }
    template <class Cost> void independent_columns(span<const int> cols, Cost value) {
        int n = layout_.n, k = groups();
        Wide sum = 0;
        free_targets_.resize(n);
        incoming_.assign(k, 0);
        for (int i = 0; i < n; ++i) {
            int old = owner(i), best = old;
            long long least = value(i, old);
            if (least > row(i)[old]) {
                best = minimum_row(old, [&](int c) { return value(i, c); });
                least = value(i, best);
            } else
                for (int c : cols) {
                    long long next = value(i, c);
                    if (next < least) {
                        least = next;
                        best = c;
                    }
                }
            free_targets_[i] = best;
            sum += least;
            if (best != old)
                ++incoming_[best];
        }
        long long optimum = checked_total(sum);
        for (int c = 0; c < k; ++c)
            if (incoming_[c])
                partition_->reserve_members(layout_.active[c], count(c) + incoming_[c]);
        for (int i = 0; i < n; ++i)
            if (free_targets_[i] != owner(i))
                partition_->move_point(i, layout_.active[free_targets_[i]]);
        total_ = optimum;
    }
    // 2 組では、組 0 で最大のコスト差と組 1 で最小のコスト差だけが交換相手になる
    vector<array<int, 2>> extremes_;
    vector<Wide> binary_difference_;
    int binary_low_ = 0, binary_high_ = 0;
    array<int, 2> combine_extremes(array<int, 2> a, array<int, 2> b) const {
        for (int c = 0; c < 2; ++c)
            if (b[c] >= 0 && (a[c] < 0 || (c == 0 ? binary_difference_[b[c]] > binary_difference_[a[c]]
                                                  : binary_difference_[b[c]] < binary_difference_[a[c]])))
                a[c] = b[c];
        return a;
    }
    void update_extreme(int i) {
        size_t p = (size_t)layout_.n + i;
        extremes_[p] = {-1, -1};
        extremes_[p][owner(i)] = i;
        while ((p /= 2) > 0) {
            auto next = combine_extremes(extremes_[p * 2], extremes_[p * 2 + 1]);
            if (next == extremes_[p] && next[0] != i && next[1] != i)
                break;
            extremes_[p] = next;
        }
    }
    long long update_two(int i, long long c0, long long c1) {
        int a = owner(i), other = extremes_[1][1 - a];
        Wide diff = Wide(c0) - c1;
        Wide gain = 0;
        int mode = 0;
        if (a == 0 ? count(0) > binary_low_ : count(0) < binary_high_) {
            gain = max(Wide(0), a == 0 ? diff : -diff);
            if (gain > 0)
                mode = 1;
        }
        if (other >= 0) {
            Wide swap_gain = a == 0 ? diff - binary_difference_[other] : binary_difference_[other] - diff;
            if (swap_gain > gain) {
                gain = swap_gain;
                mode = 2;
            }
        }
        long long optimum = checked_total(Wide(total_) + (a == 0 ? c0 : c1) - row(i)[a] - gain);
        if (mode == 1)
            partition_->move_point(i, layout_.active[1 - a]);
        else if (mode == 2)
            partition_->swap_points(i, other);
        matrix_[(size_t)i * 2] = c0;
        matrix_[(size_t)i * 2 + 1] = c1;
        binary_difference_[i] = diff;
        update_extreme(i);
        if (mode == 2)
            update_extreme(other);
        return total_ = optimum;
    }
    struct Witness {
        Wide lower = -(Wide(1) << 100);
        int point = -1;
    };
    vector<Witness> edges_;
    vector<int> missing_, unstable_;
    Wide difference(int point, int from, int to) const { return Wide(row(point)[to]) - row(point)[from]; }
    // 古い最小差は、点が抜けた場合や差が増えた場合にも下界として残せる
    void offer(int i, int a, int c) {
        auto& e = edges_[(size_t)a * groups() + c];
        Wide v = difference(i, a, c);
        if (v <= e.lower)
            e = {v, i};
    }
    void offer_row(int i) {
        int a = owner(i);
        for (int c = 0; c < groups(); ++c)
            offer(i, a, c);
    }
    template <class Relax> void relax_members(int u, Relax relax) {
        const int k = groups();
        const auto& members = partition_->members(layout_.active[u]);
        if (members.empty())
            return;
        if (edges_.empty()) {
            for (int j : members) {
                const auto* costs = row(j);
                Wide offset = distance_[u] - Wide(costs[u]) - price_[u];
                for (int c = 0; c < k; ++c)
                    relax(c, offset + Wide(costs[c]) + price_[c], u, j);
            }
            return;
        }
        auto* edges = edges_.data() + (size_t)u * k;
        Wide offset = distance_[u] - price_[u];
        missing_.clear();
        for (int c = 0; c < k; ++c)
            if (!settled_[c]) {
                auto& e = edges[c];
                Wide tentative = offset + price_[c] + e.lower;
                if (tentative >= distance_[c])
                    continue;
                if (e.point >= 0 && owner(e.point) == u && difference(e.point, u, c) == e.lower)
                    relax(c, tentative, u, e.point);
                else {
                    e = {difference(members[0], u, c), members[0]};
                    missing_.push_back(c);
                }
            }
        if (missing_.empty())
            return;
        for (size_t i = 1; i < members.size(); ++i) {
            int j = members[i];
            const auto* costs = row(j);
            Wide base = costs[u];
            for (int c : missing_) {
                Wide v = Wide(costs[c]) - base;
                if (v < edges[c].lower)
                    edges[c] = {v, j};
            }
        }
        for (int c : missing_)
            relax(c, offset + price_[c] + edges[c].lower, u, edges[c].point);
    }
    int groups() const { return layout_.active.size(); }
    const long long* row(int i) const { return matrix_.data() + (size_t)i * groups(); }
    int owner(int i) const { return local_[partition_->label(i)]; }
    int count(int c) const { return partition_->cluster_size(layout_.active[c]); }
    static long long checked_total(Wide sum) {
        if (sum < numeric_limits<long long>::min() || sum > numeric_limits<long long>::max())
            throw overflow_error("dynamic assignment: total cost does not fit in long long");
        return (long long)sum;
    }
    void check_point(int i) const {
        if (i < 0 || i >= layout_.n)
            throw out_of_range("dynamic assignment: invalid point");
    }

    Wide shared_price(const vector<Wide>& prices, const ClusteringPartition& part) const {
        Wide shared = 0;
        if (!layout_.fixed)
            for (int c = 0; c < groups(); ++c)
                if (part.cluster_size(layout_.active[c]) < layout_.ranges[c].upper)
                    shared = max(shared, prices[c]);
        return shared;
    }

    template <class Cost> void rebuild_two(int group_count, Cost value) {
        int n = layout_.n;
        vector<Wide> diff(n);
        for (int i = 0; i < n; ++i)
            diff[i] = Wide(value(i, 0)) - value(i, 1);
        auto labels = clustering_auction_detail::two_columns(n, layout_.ranges, [&](int i) { return diff[i]; });
        Wide sum = 0;
        for (int i = 0; i < n; ++i) {
            int a = labels[i];
            sum += value(i, a);
            labels[i] = layout_.active[a];
        }
        auto optimum = checked_total(sum);
        ClusteringPartition next(n, group_count, move(labels));
        extremes_.assign((size_t)n * 2, {-1, -1});
        partition_ = move(next);
        binary_difference_.swap(diff);
        for (int i = 0; i < n; ++i)
            extremes_[(size_t)n + i][owner(i)] = i;
        for (size_t j = n; j-- > 1;)
            extremes_[j] = combine_extremes(extremes_[j * 2], extremes_[j * 2 + 1]);
        binary_low_ = max(layout_.ranges[0].lower, n - layout_.ranges[1].upper);
        binary_high_ = min(layout_.ranges[0].upper, n - layout_.ranges[1].lower);
        total_ = optimum;
    }

    template <class Cost> void initialize(int group_count, Cost& cost) {
        using Number = remove_cvref_t<invoke_result_t<Cost&, int, int>>;
        static_assert(is_integral_v<Number> && is_signed_v<Number> && sizeof(Number) <= 8);
        int n = layout_.n, k = groups();
        if (!layout_.fixed && k == numeric_limits<int>::max())
            throw length_error("dynamic assignment: too many active groups");
        local_.assign(group_count, -1);
        for (int c = 0; c < k; ++c)
            local_[layout_.active[c]] = c;
        if (!n)
            return;
        if ((size_t)n > matrix_.max_size() / k)
            throw length_error("dynamic assignment: cost matrix too large");
        matrix_.resize((size_t)n * k);
        for (int i = 0; i < n; ++i)
            for (int c = 0; c < k; ++c)
                matrix_[(size_t)i * k + c] = cost(i, layout_.active[c]);
        independent_ =
            all_of(layout_.ranges.begin(), layout_.ranges.end(), [&](auto r) { return r.lower == 0 && r.upper == n; });
        if (independent_) {
            vector<int> labels(n);
            Wide sum = 0;
            for (int i = 0; i < n; ++i) {
                int c = minimum_row(0, [&](int j) { return row(i)[j]; });
                sum += row(i)[c];
                labels[i] = layout_.active[c];
            }
            total_ = checked_total(sum);
            partition_.emplace(n, group_count, move(labels));
            row_buffer_.resize(k);
            return;
        }
        if (k == 2) {
            rebuild_two(group_count, [&](int i, int c) { return row(i)[c]; });
            return;
        }
        auto lookup = [&](int i, int group) { return row(i)[local_[group]]; };
        clustering_auction_detail::WarmPrices warm;
        auto result = clustering_auction_detail::solve_matrix<true>(layout_, lookup, &warm, &price_, matrix_.data());
        total_ = result.total_cost;
        partition_.emplace(n, group_count, move(result.labels));
        shared_price_ = shared_price(price_, *partition_);
        if (k >= 3 && k <= 512 && n / k >= 4) {
            edges_.resize((size_t)k * k);
            missing_.reserve(k);
        }
        size_t vertices = (size_t)k + !layout_.fixed;
        distance_.resize(vertices);
        prev_group_.resize(vertices);
        prev_point_.resize(vertices);
        settled_.resize(vertices);
        moves_.reserve(vertices);
        row_buffer_.resize(k);
    }

    template <class NewCost> long long repair_row(int i, NewCost next_cost) {
        moves_.clear();
        const int k = groups(), a = owner(i), root = k;
        const int vertices = distance_.size();
        const Wide old_charge = Wide(next_cost(a)) + price_[a];
        Wide least = old_charge;
        for (int c = 0; c < k; ++c) {
            distance_[c] = Wide(next_cost(c)) + price_[c];
            least = min(least, distance_[c]);
            prev_group_[c] = -1;
            prev_point_[c] = -1;
        }
        Wide current = Wide(total_) + Wide(next_cost(a)) - row(i)[a];
        if (least == old_charge)
            return checked_total(current);
        if (!layout_.fixed) {
            distance_[root] = Wide(1) << 124;
            prev_group_[root] = -1;
            prev_point_[root] = -1;
        }
        fill(settled_.begin(), settled_.end(), 0);
        auto relax = [&](int to, Wide value, int from, int point) {
            if (!settled_[to] && value < distance_[to]) {
                distance_[to] = value;
                prev_group_[to] = from;
                prev_point_[to] = point;
            }
        };
        for (;;) {
            // a へ戻る最短路が確定すれば、残りの組の価格は変えなくてよい
            int u = a;
            for (int c = 0; c < vertices; ++c)
                if (!settled_[c] && distance_[c] < distance_[u])
                    u = c;
            if (u == a)
                break;
            settled_[u] = 1;
            if (u == root) {
                for (int c = 0; c < k; ++c)
                    if (count(c) > layout_.ranges[c].lower)
                        relax(c, distance_[u] + price_[c] - shared_price_, root, -1);
            } else {
                if (!layout_.fixed && count(u) < layout_.ranges[u].upper)
                    relax(root, distance_[u] + shared_price_ - price_[u], u, -1);
                relax_members(u, relax);
            }
        }
        long long optimum = checked_total(current + distance_[a] - old_charge);
        int v = a;
        while (prev_group_[v] >= 0) {
            if (prev_point_[v] >= 0)
                moves_.emplace_back(prev_point_[v], layout_.active[v]);
            v = prev_group_[v];
        }
        if (v != a)
            moves_.emplace_back(i, layout_.active[v]);
        // 最短路上では各組に入る点は高々 1 個。所属を変える前に必要な領域を確保する
        for (auto [point, target] : moves_)
            partition_->reserve_members(target, partition_->cluster_size(target) + 1);
        for (auto [point, target] : moves_)
            partition_->move_point(point, target);
        for (int c = 0; c < k; ++c)
            if (distance_[c] < distance_[a])
                price_[c] += distance_[a] - distance_[c];
        if (!layout_.fixed && distance_[root] < distance_[a])
            shared_price_ += distance_[a] - distance_[root];
        Wide base = *min_element(price_.begin(), price_.end());
        for (auto& p : price_)
            p -= base;
        if (!layout_.fixed)
            shared_price_ -= base;
        return optimum;
    }

    static constexpr Wide max_difference = (Wide(1) << 64) - 1;
    // 列全体への定額加算は、その列の価格から同額を引くと全行の順位が元に戻る
    template <class Fee> bool apply_fees(span<const int> cols, span<const Wide> fees, Fee lookup) {
        Wide next = total_;
        for (size_t j = 0; j < cols.size(); ++j)
            next += Wide(count(cols[j])) * fees[j];
        if (groups() == 2) {
            Wide shift = lookup(0) - lookup(1);
            int left = extremes_[1][0], right = extremes_[1][1];
            if (count(0) > binary_low_ && left >= 0 && binary_difference_[left] + shift > 0)
                return false;
            if (count(0) < binary_high_ && right >= 0 && binary_difference_[right] + shift < 0)
                return false;
            total_ = checked_total(next);
            if (shift)
                for (auto& d : binary_difference_)
                    d += shift;
            return true;
        }
        Wide shared = 0;
        if (!layout_.fixed) {
            Wide low = -(Wide(1) << 110), high = -low;
            for (int c = 0; c < groups(); ++c) {
                Wide price = price_[c] - lookup(c);
                if (count(c) < layout_.ranges[c].upper)
                    low = max(low, price);
                if (count(c) > layout_.ranges[c].lower)
                    high = min(high, price);
            }
            if (low > high)
                return false;
            shared = clamp(shared_price_, low, high);
        }
        total_ = checked_total(next);
        for (size_t j = 0; j < cols.size(); ++j) {
            int g = cols[j];
            Wide change = fees[j];
            price_[g] -= change;
            if (!edges_.empty())
                for (int c = 0; c < groups(); ++c) {
                    auto& outgoing = edges_[(size_t)g * groups() + c];
                    auto& incoming = edges_[(size_t)c * groups() + g];
                    if (outgoing.point >= 0)
                        outgoing.lower = clamp(outgoing.lower - change, -max_difference, max_difference);
                    if (incoming.point >= 0)
                        incoming.lower = clamp(incoming.lower + change, -max_difference, max_difference);
                }
        }
        Wide base = *min_element(price_.begin(), price_.end());
        for (auto& v : price_)
            v -= base;
        if (!layout_.fixed)
            shared_price_ = shared - base;
        return true;
    }
    bool can_repair_rows(Wide positive, Wide negative, int columns = 1) const {
        int limit = min(layout_.n / 3,
                        max(8, int(min<long long>(layout_.n, min(12LL, 2LL + columns) * (layout_.n / groups())))));
        return (int)unstable_.size() <= limit && Wide(total_) + positive <= numeric_limits<long long>::max() &&
               Wide(total_) + negative >= numeric_limits<long long>::min();
    }
    void reserve_batch() {
        for (int c = 0; c < groups(); ++c) {
            long long cap = min<long long>(
                {layout_.n, (long long)layout_.ranges[c].upper + 1, (long long)count(c) + (int)unstable_.size() + 1});
            partition_->reserve_members(layout_.active[c], (int)cap);
        }
    }
    // 変更列の退避領域を使い、例外時は元の費用表へ戻す
    template <class Flip> void reset_optimum(Flip flip) {
        int n = layout_.n, k = groups();
        clustering_auction_detail::WarmPrices warm;
        warm.labels.resize(n);
        warm.prices.resize(k);
        for (int i = 0; i < n; ++i)
            warm.labels[i] = owner(i);
        for (int c = 0; c < k; ++c)
            warm.prices[c] = price_[c] * ((long long)n + 1);
        auto lookup = [&](int i, int c) { return row(i)[local_[c]]; };
        flip();
        try {
            vector<Wide> dual;
            auto answer = clustering_auction_detail::solve_matrix<true>(layout_, lookup, &warm, &dual, matrix_.data());
            ClusteringPartition next(n, local_.size(), move(answer.labels));
            Wide shared = shared_price(dual, next);
            partition_ = move(next);
            price_.swap(dual);
            shared_price_ = shared;
            total_ = answer.total_cost;
            fill(edges_.begin(), edges_.end(), Witness{});
        } catch (...) {
            flip();
            throw;
        }
    }
    // δ[v] <= δ[u]+bound[u,v] を満たす価格補正を求める。変更しない組を 1 頂点にまとめている
    bool column_prices(int vertices) {
        constexpr Wide inf = Wide(1) << 110;
        correction_.assign(vertices, 0);
        for (int pass = 0; pass < vertices; ++pass) {
            bool changed = false;
            for (int u = 0; u < vertices; ++u)
                for (int v = 0; v < vertices; ++v) {
                    Wide limit = limits_[(size_t)u * vertices + v];
                    if (limit == inf)
                        continue;
                    Wide next = correction_[u] + limit;
                    if (next < correction_[v]) {
                        correction_[v] = next;
                        changed = true;
                    }
                }
            if (!changed)
                return true;
        }
        return false;
    }

public:
    /// @brief n 点・各組の上下限・符号付き 64 bit 以下のコスト関数から初期最適解を構築する / メモリ O(nk)
    template <class Cost>
    DynamicClusteringAssignment(int n, const vector<ClusterSizeRange>& ranges, Cost cost) : layout_(n, ranges) {
        initialize(ranges.size(), cost);
    }
    /// @brief 各組の点数を固定して初期最適解を構築する
    template <class Cost>
    DynamicClusteringAssignment(const vector<int>& sizes, Cost cost) : layout_(Layout::exact_sizes(sizes)) {
        initialize(sizes.size(), cost);
    }
    /// @brief 現在の最小総コストを返す / O(1)
    long long total_cost() const { return total_; }
    /// @brief 最適な所属をコピーせず参照する / O(1)、参照は次の更新の結果も反映する
    const vector<int>& labels() const {
        static const vector<int> empty;
        return partition_ ? partition_->labels() : empty;
    }
    /// @brief 1 辺のコストを変更して最小総コストを返す / 価格で確認できれば O(1)、再割当は最大 O(nk+k²)
    long long set_cost(int i, int group, long long value) {
        check_point(i);
        if (group < 0 || group >= (int)local_.size())
            throw out_of_range("dynamic assignment: invalid group");
        int c = local_[group];
        if (c < 0)
            return total_;
        long long& old = matrix_[(size_t)i * groups() + c];
        if (old == value)
            return total_;
        if (independent_) {
            int a = owner(i);
            if (c == a && value > old) {
                auto next = [&](int j) { return j == c ? value : row(i)[j]; };
                int best = minimum_row(a, next);
                put_independent(i, best, next(best));
            } else if (c == a || value < row(i)[a])
                put_independent(i, c, value);
            old = value;
            return total_;
        }
        if (groups() == 2)
            return update_two(i, c == 0 ? value : row(i)[0], c == 1 ? value : row(i)[1]);
        int a = owner(i);
        bool repair = false, owner_increased = c == a && value > old;
        if (c == a && value < old)
            total_ = checked_total(Wide(total_) + Wide(value) - old);
        else if (c == a || Wide(value) + price_[c] < Wide(row(i)[a]) + price_[a]) {
            total_ = repair_row(i, [&](int j) { return j == c ? value : row(i)[j]; });
            repair = true;
        }
        old = value;
        if (!edges_.empty()) {
            if (repair)
                for (auto [point, target] : moves_)
                    offer_row(point);
            if (owner(i) == a) {
                if (owner_increased)
                    offer_row(i);
                else if (c != a)
                    offer(i, a, c);
            }
        }
        return total_;
    }
    /// @brief 1 組への全点の費用を変更する。中心移動などに用い、cost(i) は各点で 1 回呼ぶ
    template <class Cost> long long set_column(int group, Cost cost) {
        using Number = remove_cvref_t<invoke_result_t<Cost&, int>>;
        static_assert(is_integral_v<Number> && is_signed_v<Number> && sizeof(Number) <= 8);
        if (group < 0 || group >= (int)local_.size())
            throw out_of_range("dynamic assignment: invalid group");
        int g = local_[group], k = groups(), n = layout_.n;
        if (g < 0)
            return total_;
        column_buffer_.resize(n);
        bool changed = false, constant = true;
        Wide fee = 0;
        for (int i = 0; i < n; ++i) {
            column_buffer_[i] = cost(i);
            Wide delta = Wide(column_buffer_[i]) - row(i)[g];
            if (i == 0)
                fee = delta;
            else
                constant &= fee == delta;
            changed |= delta != 0;
        }
        if (!changed)
            return total_;
        if (independent_) {
            independent_columns(span<const int>(&g, 1),
                                [&](int i, int c) { return c == g ? column_buffer_[i] : row(i)[c]; });
            for (int i = 0; i < n; ++i)
                matrix_[(size_t)i * k + g] = column_buffer_[i];
            return total_;
        }
        if (constant && apply_fees(span<const int>(&g, 1), span<const Wide>(&fee, 1),
                                   [&](int c) { return c == g ? fee : Wide(0); })) {
            for (int i = 0; i < n; ++i)
                matrix_[(size_t)i * k + g] = column_buffer_[i];
            return total_;
        }
        auto value = [&](int i, int c) { return c == g ? column_buffer_[i] : row(i)[c]; };
        if (k == 2)
            rebuild_two(local_.size(), value);
        else {
            // 他の組の価格を固定し、全点が元の組を選べる価格区間を計算する
            Wide low = -(Wide(1) << 100), high = -low, new_total = total_, positive = 0, negative = 0;
            unstable_.clear();
            if (!layout_.fixed) {
                if (count(g) < layout_.ranges[g].upper)
                    high = shared_price_;
                if (count(g) > layout_.ranges[g].lower)
                    low = shared_price_;
            }
            for (int i = 0; i < n; ++i) {
                int a = owner(i);
                Wide next = column_buffer_[i];
                Wide change = next - row(i)[g];
                positive += max(Wide(0), change);
                negative += min(Wide(0), change);
                if (a == g) {
                    new_total += change;
                    Wide ceiling = Wide(1) << 100;
                    for (int c = 0; c < k; ++c)
                        if (c != g)
                            ceiling = min(ceiling, Wide(row(i)[c]) + price_[c] - next);
                    high = min(high, ceiling);
                    if (price_[g] > ceiling)
                        unstable_.push_back(i);
                } else {
                    Wide floor = Wide(row(i)[a]) + price_[a] - next;
                    low = max(low, floor);
                    if (price_[g] < floor)
                        unstable_.push_back(i);
                }
            }
            if (low <= high) {
                total_ = checked_total(new_total);
                price_[g] = clamp(price_[g], low, high);
                Wide base = *min_element(price_.begin(), price_.end());
                for (auto& p : price_)
                    p -= base;
                if (!layout_.fixed)
                    shared_price_ -= base;
                for (int i = 0; i < n; ++i) {
                    long long& old = matrix_[(size_t)i * k + g];
                    bool increased = column_buffer_[i] > old;
                    old = column_buffer_[i];
                    if (!edges_.empty()) {
                        int a = owner(i);
                        if (a != g)
                            offer(i, a, g);
                        else if (increased)
                            offer_row(i);
                    }
                }
                return total_;
            }
            // 今の価格で最適性を失う行が少なければ、残りをまとめて反映してからその行だけを再割当する
            if (can_repair_rows(positive, negative)) {
                reserve_batch();
                size_t bad = 0;
                Wide stable_total = total_;
                for (int i = 0; i < n; ++i) {
                    if (bad < unstable_.size() && unstable_[bad] == i) {
                        ++bad;
                        continue;
                    }
                    long long& old = matrix_[(size_t)i * k + g];
                    if (old == column_buffer_[i])
                        continue;
                    Wide change = Wide(column_buffer_[i]) - old;
                    old = column_buffer_[i];
                    int a = owner(i);
                    if (a == g)
                        stable_total += change;
                    if (!edges_.empty()) {
                        if (a != g)
                            offer(i, a, g);
                        else if (change > 0)
                            offer_row(i);
                    }
                }
                total_ = (long long)stable_total;
                for (int i : unstable_)
                    set_cost(i, group, column_buffer_[i]);
                return total_;
            }
            reset_optimum([&] {
                for (int i = 0; i < n; ++i)
                    swap(matrix_[(size_t)i * k + g], column_buffer_[i]);
            });
            return total_;
        }
        for (int i = 0; i < n; ++i)
            matrix_[(size_t)i * k + g] = column_buffer_[i];
        return total_;
    }

    /// @brief 指定した複数組の費用を同時に変更する。重複した組はまとめ、cost(i,group) は対象の有効な点対ごとに 1 回
    template <class Cost> long long set_columns(span<const int> requested, Cost cost) {
        using Number = remove_cvref_t<invoke_result_t<Cost&, int, int>>;
        static_assert(is_integral_v<Number> && is_signed_v<Number> && sizeof(Number) <= 8);
        const int n = layout_.n, k = groups();
        column_slot_.assign(k, -1);
        columns_.clear();
        for (int group : requested) {
            if (group < 0 || group >= (int)local_.size())
                throw out_of_range("dynamic assignment: invalid group");
            int c = local_[group];
            if (c >= 0 && column_slot_[c] < 0) {
                column_slot_[c] = columns_.size();
                columns_.push_back(c);
            }
        }
        int m = columns_.size();
        if (!m)
            return total_;
        if (m == 1) {
            int c = layout_.active[columns_[0]];
            return set_column(c, [&](int i) { return cost(i, c); });
        }
        column_values_.resize((size_t)n * m);
        fees_.resize(m);
        bool changed = false, constant = true;
        for (int i = 0; i < n; ++i)
            for (int t = 0; t < m; ++t) {
                int c = columns_[t];
                long long x = cost(i, layout_.active[c]);
                column_values_[(size_t)i * m + t] = x;
                Wide delta = Wide(x) - row(i)[c];
                changed |= delta != 0;
                if (i == 0)
                    fees_[t] = delta;
                else
                    constant &= delta == fees_[t];
            }
        if (!changed)
            return total_;
        auto value = [&](int i, int c) {
            int t = column_slot_[c];
            return t < 0 ? row(i)[c] : column_values_[(size_t)i * m + t];
        };
        auto write_row = [&](int i) {
            for (int t = 0; t < m; ++t)
                matrix_[(size_t)i * k + columns_[t]] = column_values_[(size_t)i * m + t];
        };
        if (independent_) {
            independent_columns(columns_, value);
            for (int i = 0; i < n; ++i)
                write_row(i);
            return total_;
        }
        if (constant && apply_fees(columns_, fees_, [&](int c) {
                int t = column_slot_[c];
                return t < 0 ? Wide(0) : fees_[t];
            })) {
            for (int i = 0; i < n; ++i)
                write_row(i);
            return total_;
        }
        if (k == 2) {
            rebuild_two(local_.size(), value);
            for (int i = 0; i < n; ++i)
                write_row(i);
            return total_;
        }
        constexpr Wide inf = Wide(1) << 110;
        bool adjust = m <= 16;
        int vertices = adjust ? m + 1 : 0;
        if (adjust)
            limits_.assign((size_t)vertices * vertices, inf);
        auto constrain = [&](int u, int v, Wide slack) {
            if (adjust) {
                auto& limit = limits_[(size_t)u * vertices + v];
                limit = min(limit, slack);
            }
        };
        if (!layout_.fixed)
            for (int t = 0; t < m; ++t) {
                int c = columns_[t];
                if (count(c) < layout_.ranges[c].upper)
                    constrain(m, t, shared_price_ - price_[c]);
                if (count(c) > layout_.ranges[c].lower)
                    constrain(t, m, price_[c] - shared_price_);
            }
        unstable_.clear();
        Wide next_total = total_, positive = 0, negative = 0;
        for (int i = 0; i < n; ++i) {
            int a = owner(i), from = column_slot_[a];
            Wide charged = Wide(value(i, a)) + price_[a], lo = 0, hi = 0;
            bool bad = false;
            for (int t = 0; t < m; ++t) {
                int c = columns_[t];
                long long x = column_values_[(size_t)i * m + t];
                Wide slack = Wide(x) + price_[c] - charged, change = Wide(x) - row(i)[c];
                bad |= slack < 0;
                constrain(t, from < 0 ? m : from, slack);
                lo = min(lo, change);
                hi = max(hi, change);
            }
            if (from >= 0) {
                Wide best = inf;
                for (int c = 0; c < k; ++c)
                    if (column_slot_[c] < 0)
                        best = min(best, Wide(row(i)[c]) + price_[c] - charged);
                bad |= best < 0;
                constrain(m, from, best);
                next_total += Wide(value(i, a)) - row(i)[a];
            }
            if (bad)
                unstable_.push_back(i);
            positive += hi;
            negative += lo;
        }
        auto commit = [&](int i, int previous, bool repair) {
            bool own_increased = value(i, previous) > row(i)[previous];
            write_row(i);
            if (edges_.empty())
                return;
            if (repair)
                for (auto [point, target] : moves_)
                    if (point != i)
                        offer_row(point);
            int a = owner(i);
            if (a != previous || own_increased)
                offer_row(i);
            else
                for (int c : columns_)
                    if (c != a)
                        offer(i, a, c);
        };
        if (unstable_.empty() || (adjust && column_prices(vertices))) {
            long long optimum = checked_total(next_total);
            if (!unstable_.empty()) {
                for (int t = 0; t < m; ++t)
                    price_[columns_[t]] += correction_[t] - correction_[m];
                Wide base = *min_element(price_.begin(), price_.end());
                for (auto& v : price_)
                    v -= base;
                if (!layout_.fixed)
                    shared_price_ -= base;
            }
            for (int i = 0; i < n; ++i)
                commit(i, owner(i), false);
            return total_ = optimum;
        }
        if (can_repair_rows(positive, negative, m)) {
            reserve_batch();
            size_t bad = 0;
            Wide stable = total_;
            for (int i = 0; i < n; ++i) {
                if (bad < unstable_.size() && unstable_[bad] == i) {
                    ++bad;
                    continue;
                }
                int a = owner(i);
                stable += Wide(value(i, a)) - row(i)[a];
                commit(i, a, false);
            }
            total_ = (long long)stable;
            for (int i : unstable_) {
                int a = owner(i);
                total_ = repair_row(i, [&](int c) { return value(i, c); });
                commit(i, a, true);
            }
        } else {
            reset_optimum([&] {
                for (int i = 0; i < n; ++i)
                    for (int t = 0; t < m; ++t)
                        swap(matrix_[(size_t)i * k + columns_[t]], column_values_[(size_t)i * m + t]);
            });
        }
        return total_;
    }

    /// @brief 点 i の全割当コストをまとめて変更する / cost(group) を有効な組ごとに 1 回呼び、再割当は高々 1 回
    template <class Cost> long long set_row(int i, Cost cost) {
        using Number = remove_cvref_t<invoke_result_t<Cost&, int>>;
        static_assert(is_integral_v<Number> && is_signed_v<Number> && sizeof(Number) <= 8);
        check_point(i);
        if (independent_) {
            for (int c = 0; c < groups(); ++c)
                row_buffer_[c] = cost(layout_.active[c]);
            int best = minimum_row(owner(i), [&](int c) { return row_buffer_[c]; });
            put_independent(i, best, row_buffer_[best]);
            copy(row_buffer_.begin(), row_buffer_.end(), matrix_.begin() + (size_t)i * groups());
            return total_;
        }
        if (groups() == 2) {
            long long c0 = cost(layout_.active[0]), c1 = cost(layout_.active[1]);
            return update_two(i, c0, c1);
        }
        for (int c = 0; c < groups(); ++c)
            row_buffer_[c] = cost(layout_.active[c]);
        total_ = repair_row(i, [&](int c) { return row_buffer_[c]; });
        copy(row_buffer_.begin(), row_buffer_.end(), matrix_.begin() + (size_t)i * groups());
        if (!edges_.empty()) {
            for (auto [point, target] : moves_)
                if (point != i)
                    offer_row(point);
            offer_row(i);
        }
        return total_;
    }
};
}
