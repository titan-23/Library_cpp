/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_auction.cpp
#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <functional>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/others/simd_int.cpp"
using namespace std;

namespace titan23 {
namespace clustering_auction_detail {
// 同じ組の枠はすべて同じ割当コストを持つ。満員の組では最小の入札額が現在価格になる。
template <class Value, class Cost>
int best_bid(const Cost* row, const vector<Value>& prices, Value epsilon, Value& amount) {
    if constexpr (is_same_v<Cost, Value> && (is_same_v<Value, double> || is_same_v<Value, float> ||
                                             is_same_v<Value, long long> || is_same_v<Value, int>)) {
        using S = SimdVec<Value>;
        if constexpr (S::LANES > 1)
            if (prices.size() >= 16) {
                constexpr int lanes = S::LANES;
                Value maximum = numeric_limits<Value>::max();
                auto first = S::set1(maximum), runner = first;
                auto index = S::iota(), first_id = S::iset1(-1);
                int j = 0;
                for (; j <= (int)prices.size() - lanes; j += lanes) {
                    auto v = S::add(S::loadu(row + j), S::loadu(prices.data() + j));
                    auto wins = S::lt(v, first);
                    runner = S::select(wins, first, S::select(S::lt(v, runner), v, runner));
                    first = S::select(wins, v, first);
                    first_id = S::iselect(wins, index, first_id);
                    index = S::iadd(index, S::iset1(lanes));
                }
                Value f[lanes], s[lanes];
                typename S::Idx id[lanes];
                S::storeu(f, first);
                S::storeu(s, runner);
                S::istoreu(id, first_id);
                Value best = maximum, second = maximum;
                int chosen = -1;
                auto offer = [&](Value v, int c) {
                    if (v < best || (v == best && (chosen < 0 || c < chosen))) {
                        second = best;
                        best = v;
                        chosen = c;
                    } else if (v < second)
                        second = v;
                };
                for (int l = 0; l < lanes; ++l)
                    offer(f[l], id[l]);
                for (Value v : s)
                    second = min(second, v);
                for (; j < (int)prices.size(); ++j)
                    offer(Value(row[j]) + prices[j], j);
                amount = prices[chosen] + (second - best) + epsilon;
                return chosen;
            }
    }
    Value best = Value(row[0]) + prices[0], second = Value(row[1]) + prices[1];
    int chosen = 0;
    if (second < best) {
        swap(best, second);
        chosen = 1;
    }
    for (int c = 2; c < (int)prices.size(); ++c) {
        Value v = Value(row[c]) + prices[c];
        if (v < best) {
            second = best;
            best = v;
            chosen = c;
        } else if (v < second)
            second = v;
    }
    amount = prices[chosen] + (second - best) + epsilon;
    return chosen;
}

// ε 条件を満たす点の入札を段階の開始価格で残す。残った点の価格は退去するまで上がらない。
template <class Value>
vector<int> retain_owners(const vector<unsigned char>* keep, const vector<int>& labels, const vector<Value>& prices,
                          vector<vector<pair<Value, int>>>& owners) {
    vector<int> pending;
    if (keep) {
        for (int i = 0; i < (int)labels.size(); ++i) {
            if ((*keep)[i])
                owners[labels[i]].emplace_back(prices[labels[i]], i);
            else
                pending.push_back(i);
        }
        // 各ヒープの額は等しく、点番号は昇順なので既に最小ヒープになっている。
    }
    return pending;
}

template <class Bid> void replace_root(Bid* heap, size_t count, Bid value) {
    size_t at = 0;
    while (at < count / 2) {
        size_t child = 2 * at + 1;
        if (child + 1 < count && heap[child + 1] < heap[child])
            ++child;
        if (!(heap[child] < value))
            break;
        heap[at] = heap[child];
        at = child;
    }
    heap[at] = value;
}

template <class Value, class Bidder, class Stop>
bool assign(int n, const vector<int>& sizes, vector<Value>& prices, Bidder bid, vector<int>& labels, Stop stop,
            const vector<unsigned char>* keep = nullptr) {
    const int k = sizes.size();
    using Bid = pair<Value, int>;
    vector<int> offsets((size_t)k + 1), used(k);
    partial_sum(sizes.begin(), sizes.end(), offsets.begin() + 1);
    vector<Bid> owners(n);
    auto current_price = [&](int c) { return prices[c]; };
    auto cheapest_first = greater<Bid>{};
    labels.resize(n);
    vector<int> pending;
    if (keep)
        for (int i = 0; i < n; ++i) {
            int c = labels[i];
            if ((*keep)[i])
                owners[offsets[c] + used[c]++] = {prices[c], i};
            else
                pending.push_back(i);
        }
    const int count = keep ? (int)pending.size() : n;
    unsigned int bids = 0;
    for (int next = 0; next < count; ++next) {
        int i = keep ? pending[next] : next;
        while (i >= 0) {
            if ((bids++ & 63U) == 0 && stop())
                return false;
            Value amount;
            int chosen;
            if constexpr (requires { bid(i, amount, current_price); })
                chosen = bid(i, amount, current_price);
            else
                chosen = bid(i, amount);
            auto* heap = owners.data() + offsets[chosen];
            int& used_count = used[chosen];
            int evicted = -1;
            if (used_count == sizes[chosen]) {
                evicted = heap[0].second;
                replace_root(heap, used_count, Bid{amount, i});
            } else {
                heap[used_count++] = {amount, i};
                push_heap(heap, heap + used_count, cheapest_first);
            }
            if (used_count == sizes[chosen])
                prices[chosen] = heap[0].first;
            labels[i] = chosen;
            i = evicted;
        }
    }
    const Value base = *min_element(prices.begin(), prices.end());
    for (auto& p : prices)
        p -= base;
    return true;
}

// 下限を超える枠は全体で n - Σlower 個。各組の最小入札と、この共有枠の最小入札を管理する。
template <class Value, class Bidder, class Stop>
bool assign_ranges(int n, const vector<ClusterSizeRange>& ranges, vector<int>& sizes, vector<Value>& prices, Bidder bid,
                   vector<int>& labels, Stop stop, const vector<unsigned char>* keep = nullptr) {
    const int k = sizes.size();
    using Bid = pair<Value, int>;
    vector<vector<Bid>> owners(k);
    vector<int> vacant = sizes;
    const vector<Value> reserve = prices;
    vector<Value> lowest = prices;
    for (int c = 0; c < k; ++c)
        owners[c].reserve(sizes[c]);
    labels.resize(n);
    auto pending = retain_owners(keep, labels, prices, owners);
    if (keep)
        for (int c = 0; c < k; ++c)
            vacant[c] -= owners[c].size();
    auto update_lowest = [&](int c) {
        lowest[c] = owners[c].empty() ? reserve[c] : owners[c].front().first;
        if (vacant[c])
            lowest[c] = min(lowest[c], reserve[c]);
    };
    auto shared_victim = [&] {
        int selected = -1;
        for (int c = 0; c < k; ++c)
            if (sizes[c] > ranges[c].lower)
                if (selected < 0 || lowest[c] < lowest[selected])
                    selected = c;
        return selected;
    };
    // 共有枠を持つ組の最小入札を保持する。価格が変わった組の葉だけを直す。
    size_t width = bit_ceil((size_t)k);
    vector<int> tree;
    auto winner = [&](int a, int b) {
        if (a < 0)
            return b;
        if (b < 0)
            return a;
        return lowest[a] < lowest[b] || (lowest[a] == lowest[b] && a < b) ? a : b;
    };
    if (k >= 48) {
        tree.assign(2 * width, -1);
        for (int c = 0; c < k; ++c)
            if (sizes[c] > ranges[c].lower)
                tree[width + c] = c;
        for (size_t v = width - 1; v > 0; --v)
            tree[v] = winner(tree[2 * v], tree[2 * v + 1]);
    }
    auto refresh = [&](int c) {
        size_t v = width + c;
        tree[v] = sizes[c] > ranges[c].lower ? c : -1;
        while ((v /= 2) > 0) {
            int old = tree[v];
            tree[v] = winner(tree[2 * v], tree[2 * v + 1]);
            if (old == tree[v] && old != c)
                break;
        }
    };
    int shared = tree.empty() ? shared_victim() : tree[1];
    auto local_victim = [&](int c) {
        return sizes[c] == ranges[c].upper ||
               (sizes[c] == ranges[c].lower && sizes[c] != 0 && lowest[c] <= lowest[shared]);
    };
    auto current_price = [&](int c) { return local_victim(c) ? lowest[c] : lowest[shared]; };
    constexpr bool lazy = requires(Value & amount) {
        bid(0, amount, current_price);
    };
    if constexpr (!lazy)
        for (int c = 0; c < k; ++c)
            prices[c] = current_price(c);
    const int count = keep ? (int)pending.size() : n;
    unsigned bids = 0;
    auto cheapest_first = greater<Bid>{};
    for (int next = 0; next < count; ++next) {
        int i = keep ? pending[next] : next;
        while (i >= 0) {
            if ((bids++ & 63U) == 0 && stop())
                return false;
            Value amount;
            int c;
            if constexpr (lazy)
                c = bid(i, amount, current_price);
            else
                c = bid(i, amount);
            int old = local_victim(c) ? c : shared;
            Value old_min = lowest[old], dest_min = lowest[c];
            bool old_extra = sizes[old] > ranges[old].lower, dest_extra = sizes[c] > ranges[c].lower;
            Value shared_price = lowest[shared];
            auto& old_heap = owners[old];
            int evicted = -1;
            bool placeholder = vacant[old] && (old_heap.empty() || reserve[old] <= old_heap.front().first);
            if (!placeholder && old == c) {
                evicted = old_heap.front().second;
                replace_root(old_heap.data(), old_heap.size(), Bid{amount, i});
            } else {
                if (placeholder)
                    --vacant[old];
                else {
                    pop_heap(old_heap.begin(), old_heap.end(), cheapest_first);
                    evicted = old_heap.back().second;
                    old_heap.pop_back();
                }
                if (c != old) {
                    --sizes[old];
                    ++sizes[c];
                }
                auto& heap = owners[c];
                heap.emplace_back(amount, i);
                push_heap(heap.begin(), heap.end(), cheapest_first);
                if (c != old && old_heap.capacity() > 4 * ((size_t)sizes[old] + 1))
                    vector<Bid>(old_heap).swap(old_heap);
            }
            labels[i] = c;
            i = evicted;
            update_lowest(old);
            if (c != old)
                update_lowest(c);
            if (!tree.empty()) {
                if (old_min != lowest[old] || old_extra != (sizes[old] > ranges[old].lower))
                    refresh(old);
                if (old != c && (dest_min != lowest[c] || dest_extra != (sizes[c] > ranges[c].lower)))
                    refresh(c);
                shared = tree[1];
            } else if (old == shared || c == shared)
                shared = shared_victim();
            if constexpr (!lazy) {
                if (lowest[shared] != shared_price)
                    for (int j = 0; j < k; ++j)
                        prices[j] = current_price(j);
                else {
                    prices[old] = current_price(old);
                    if (c != old)
                        prices[c] = current_price(c);
                }
            }
        }
    }
    if constexpr (lazy)
        for (int c = 0; c < k; ++c)
            prices[c] = current_price(c);
    const Value base = *min_element(prices.begin(), prices.end());
    for (auto& p : prices)
        p -= base;
    return true;
}

template <class Value, class Cost, class Stop>
bool phase(const vector<Cost>& matrix, const vector<ClusterSizeRange>& ranges, bool fixed, vector<int>& sizes,
           vector<Value>& prices, Value epsilon, vector<int>& labels, Stop stop,
           const vector<unsigned char>* keep = nullptr) {
    int k = sizes.size(), n = matrix.size() / k;
    auto bid = [&](int i, Value& amount) { return best_bid(matrix.data() + (size_t)i * k, prices, epsilon, amount); };
    if (fixed)
        return assign(n, sizes, prices, bid, labels, stop, keep);
    return assign_ranges(n, ranges, sizes, prices, bid, labels, stop, keep);
}

// 同じ個数制約で割当コストだけが変化する場合に、前回の実行可能解と価格を再利用する
struct WarmPrices {
    vector<int> labels;
    vector<__int128> prices;
    void reset(const vector<int>& assignment, size_t groups) {
        labels = assignment;
        prices.assign(groups, 0);
    }
};

template <class Value, class Row>
vector<int> exact_rows(int n, const vector<ClusterSizeRange>& ranges, bool fixed, vector<int> sizes, Value largest,
                       Row row_at, WarmPrices* warm = nullptr) {
    int k = sizes.size();
    vector<Value> prices(k);
    vector<int> labels;
    vector<unsigned char> retained;
    Value epsilon = max<Value>(1, largest / 8);
    if (warm && warm->labels.size() == (size_t)n && warm->prices.size() == (size_t)k) {
        labels = warm->labels;
        fill(sizes.begin(), sizes.end(), 0);
        for (int c : labels)
            ++sizes[c];
        for (int c = 0; c < k; ++c)
            prices[c] = Value(min(warm->prices[c], (__int128)largest));
        vector<Value> regret(n);
        Value worst = 0, gap = 0;
        for (int i = 0; i < n; ++i) {
            auto row = row_at(i);
            Value assigned = row[labels[i]] + prices[labels[i]], least = assigned;
            for (int c = 0; c < k; ++c)
                least = min(least, row[c] + prices[c]);
            regret[i] = assigned - least;
            worst = max(worst, regret[i]);
            if (gap <= Value(n))
                gap += regret[i];
        }
        if (gap <= Value(n)) {
            warm->prices.assign(prices.begin(), prices.end());
            return labels;
        }
        epsilon = min(epsilon, max<Value>(1, worst / 16));
        retained.resize(n);
        for (int i = 0; i < n; ++i)
            retained[i] = regret[i] <= epsilon;
    }
    for (;; epsilon = max<Value>(1, epsilon / 8)) {
        auto bid = [&](int i, Value& amount) { return best_bid(row_at(i), prices, epsilon, amount); };
        auto stop = [] { return false; };
        const auto* keep = retained.empty() ? nullptr : &retained;
        if (fixed)
            assign(n, sizes, prices, bid, labels, stop, keep);
        else
            assign_ranges(n, ranges, sizes, prices, bid, labels, stop, keep);
        retained.clear();
        if (epsilon == 1)
            break;
        // 価格込みコストの各行の最小値からの差が n+1 未満なら、元の整数コストで最適
        Value gap = 0;
        for (int i = 0; i < n && gap <= Value(n); ++i) {
            auto row = row_at(i);
            Value assigned = row[labels[i]] + prices[labels[i]], least = assigned;
            for (int c = 0; c < k; ++c)
                least = min(least, row[c] + prices[c]);
            gap += assigned - least;
        }
        if (gap <= Value(n))
            break;
    }
    if (warm) {
        warm->labels = labels;
        warm->prices.assign(prices.begin(), prices.end());
    }
    return labels;
}
template <class Value>
vector<int> exact(const vector<Value>& costs, const vector<ClusterSizeRange>& ranges, bool fixed, vector<int> sizes,
                  Value largest, WarmPrices* warm = nullptr) {
    const int k = sizes.size();
    return exact_rows((int)(costs.size() / k), ranges, fixed, move(sizes), largest,
                      [&](int i) { return costs.data() + (size_t)i * k; }, warm);
}

}

/// @brief 各点の所属と整数の最小総コスト
struct AuctionAssignmentResult {
    vector<int> labels;
    long long total_cost;
};

namespace clustering_auction_detail {
struct Layout {
    int n;
    bool fixed;
    vector<int> active, capacity;
    vector<ClusterSizeRange> ranges;
    Layout(int n, const vector<ClusterSizeRange>& bounds) : n(n) {
        if (n < 0 || (n && bounds.empty()) || bounds.size() > (size_t)numeric_limits<int>::max())
            throw invalid_argument("auction: invalid dimensions");
        long long lower_sum = 0, upper_sum = 0;
        for (int c = 0; c < (int)bounds.size(); ++c) {
            auto [l, u] = bounds[c];
            if (l < 0 || l > u)
                throw invalid_argument("auction: invalid range");
            u = min(n, u);
            lower_sum += l;
            upper_sum += u;
            if (u > 0) {
                active.push_back(c);
                ranges.push_back({l, u});
            }
        }
        if (lower_sum > n || upper_sum < n)
            throw invalid_argument("auction: infeasible ranges");
        fixed = lower_sum == n || upper_sum == n;
        int extra = n - lower_sum;
        for (auto r : ranges) {
            int add = min(extra, r.upper - r.lower);
            capacity.push_back(r.lower + add);
            extra -= add;
        }
        if (fixed) {
            // 下限の和が n の場合、上限が正でも実際には使えない組がある。
            int kept = 0;
            for (int c = 0; c < (int)capacity.size(); ++c)
                if (capacity[c] > 0) {
                    active[kept] = active[c];
                    capacity[kept] = capacity[c];
                    ranges[kept++] = {capacity[c], capacity[c]};
                }
            active.resize(kept);
            capacity.resize(kept);
            ranges.resize(kept);
        }
    }

    static Layout exact_sizes(const vector<int>& sizes) {
        vector<ClusterSizeRange> bounds;
        long long n = 0;
        for (int size : sizes) {
            if (size < 0 || (n += size) > numeric_limits<int>::max())
                throw invalid_argument("auction: invalid size");
            bounds.push_back({size, size});
        }
        return Layout((int)n, bounds);
    }
};

template <class Difference>
vector<int> two_columns(int n, const vector<ClusterSizeRange>& ranges, Difference difference) {
    using Value = remove_cvref_t<invoke_result_t<Difference&, int>>;
    vector<pair<Value, int>> order;
    order.reserve(n);
    int negative = 0;
    for (int i = 0; i < n; ++i) {
        Value delta = difference(i);
        order.emplace_back(delta, i);
        negative += delta < 0;
    }
    int take = clamp(negative, max(ranges[0].lower, n - ranges[1].upper), min(ranges[0].upper, n - ranges[1].lower));
    if (take < n)
        nth_element(order.begin(), order.begin() + take, order.end());
    vector<int> labels(n);
    for (int p = take; p < n; ++p)
        labels[order[p].second] = 1;
    return labels;
}

// 倍率 Q=n+1 の費用表を、その要素型のまま走査して厳密な整数価格に丸める
template <class Value>
vector<__int128> round_prices(const vector<Value>& matrix, const vector<int>& labels, const vector<__int128>& scaled) {
    const int n = labels.size(), k = scaled.size();
    const long long q = (long long)n + 1;
    vector<int> coverage((size_t)q + 1);
    vector<Value> prices(scaled.begin(), scaled.end());
    vector<long long> start(k);
    for (int c = 0; c < k; ++c)
        start[c] = (q - (long long)(scaled[c] % q)) % q;
    auto forbid = [&](long long l, long long r) {
        ++coverage[l];
        --coverage[r];
    };
    for (int i = 0; i < n; ++i) {
        const Value* row = matrix.data() + (size_t)i * k;
        int owner = labels[i];
        Value used = row[owner] + prices[owner], least = used;
        int c = 0;
        if constexpr (is_same_v<Value, int> || is_same_v<Value, long long>) {
            using S = SimdVec<Value>;
            if (k >= 2 * S::LANES) {
                auto best = S::set1(least);
                for (; c <= k - S::LANES; c += S::LANES) {
                    auto v = S::add(S::loadu(row + c), S::loadu(prices.data() + c));
                    best = S::select(S::lt(v, best), v, best);
                }
                Value lanes[S::LANES];
                S::storeu(lanes, best);
                least = *min_element(lanes, lanes + S::LANES);
            }
        }
        for (; c < k; ++c)
            least = min(least, Value(row[c] + prices[c]));
        Value gap = used - least;
        if (!gap)
            continue;
        if (gap >= q)
            throw logic_error("auction: invalid dual gap");
        long long l = start[owner], r = l + (long long)gap;
        if (r <= q)
            forbid(l, r);
        else {
            forbid(l, q);
            forbid(0, r - q);
        }
    }
    int covered = 0;
    long long t = 0;
    for (; t < q; ++t) {
        covered += coverage[t];
        if (!covered)
            break;
    }
    if (t == q)
        throw logic_error("auction: no integer price shift");
    vector<__int128> result(k);
    for (int c = 0; c < k; ++c)
        result[c] = (scaled[c] + t) / q;
    return result;
}
template <bool Cached = false, class Cost>
AuctionAssignmentResult solve_matrix(const Layout& layout, Cost& cost, WarmPrices* warm,
                                     vector<__int128>* integer_dual = nullptr, const long long* table = nullptr) {
    WarmPrices temporary;
    if (integer_dual && !warm)
        warm = &temporary;
    using Number = remove_cvref_t<invoke_result_t<Cost&, int, int>>;
    static_assert(is_integral_v<Number> && is_signed_v<Number> && sizeof(Number) <= sizeof(long long));
    const int n = layout.n;
    const bool fixed = layout.fixed;
    const auto& active = layout.active;
    const auto& ranges = layout.ranges;
    const auto& capacity = layout.capacity;
    const int k = active.size();
    if (n == 0) {
        if (integer_dual)
            integer_dual->clear();
        return {{}, 0};
    }
    if ((size_t)n > vector<long long>().max_size() / k)
        throw length_error("auction: cost matrix too large");
    using Stored = conditional_t<(sizeof(Number) <= sizeof(int)), int, long long>;
    vector<Stored> raw;
    const Stored* values;
    if constexpr (Cached) {
        static_assert(is_same_v<Stored, long long>);
        if (!table)
            throw invalid_argument("auction: missing cost table");
        values = table;
    } else {
        raw.resize((size_t)n * k);
        values = raw.data();
    }
    vector<long long> minima(n);
    __int128 row_offset = 0;
    vector<int> cheapest(n), used(k);
    __int128 largest = 0;
    for (int i = 0; i < n; ++i) {
        size_t offset = (size_t)i * k;
        if constexpr (!Cached)
            for (int c = 0; c < k; ++c)
                raw[offset + c] = cost(i, active[c]);
        const Stored* row = values + offset;
        auto [lo, hi] = minmax_element(row, row + k);
        cheapest[i] = lo - row;
        ++used[cheapest[i]];
        minima[i] = *lo;
        row_offset += *lo;
        largest = max(largest, (__int128)*hi - *lo);
    }
    vector<int> labels(n);
    __int128 sum = row_offset;
    bool feasible_minima = true;
    for (int c = 0; c < k; ++c)
        feasible_minima &= ranges[c].lower <= used[c] && used[c] <= ranges[c].upper;
    if (feasible_minima)
        labels = move(cheapest);
    else if (largest == 0) {
        int i = 0;
        for (int c = 0; c < k; ++c)
            for (int j = 0; j < capacity[c]; ++j)
                labels[i++] = c;
    } else if (k == 2) {
        // 組 0 と 1 へのコスト差が小さい順に組 0 へ割り当てる。
        labels =
            two_columns(n, ranges, [&](int i) { return (__int128)values[(size_t)i * 2] - values[(size_t)i * 2 + 1]; });
        for (int i = 0; i < n; ++i)
            sum += (__int128)values[(size_t)i * k + labels[i]] - minima[i];
    } else {
        const long long scale = (long long)n + 1;
        largest *= scale;
        auto solve_scaled = [&]<class Value>() {
            vector<Value> scaled;
            const Stored* source = values;
            if constexpr (!Cached && is_same_v<Stored, Value>) {
                scaled = move(raw);
                source = scaled.data();
            } else
                scaled.resize((size_t)n * k);
            for (int i = 0; i < n; ++i)
                for (int c = 0; c < k; ++c) {
                    size_t j = (size_t)i * k + c;
                    if constexpr (is_same_v<Value, __int128>)
                        scaled[j] = ((__int128)source[j] - minima[i]) * scale;
                    else
                        scaled[j] = (source[j] - minima[i]) * scale;
                }
            if constexpr (!is_same_v<Stored, Value>)
                vector<Stored>().swap(raw);
            labels = clustering_auction_detail::exact(scaled, ranges, fixed, capacity, (Value)largest, warm);
            if (integer_dual)
                *integer_dual = round_prices(scaled, labels, warm->prices);
            for (int i = 0; i < n; ++i)
                sum += scaled[(size_t)i * k + labels[i]] / scale;
        };
        if (k >= 8 && largest < numeric_limits<int>::max() / 16)
            solve_scaled.template operator()<int>();
        else if (largest < numeric_limits<long long>::max() / 16)
            solve_scaled.template operator()<long long>();
        else
            solve_scaled.template operator()<__int128>();
    }
    if (integer_dual && (feasible_minima || largest == 0 || k == 2)) {
        integer_dual->assign(k, 0);
        if (k == 2 && !feasible_minima && largest) {
            __int128 lo = -(__int128(1) << 100), hi = -lo;
            for (int i = 0; i < n; ++i) {
                __int128 diff = __int128(values[(size_t)i * 2]) - values[(size_t)i * 2 + 1];
                if (labels[i] == 0)
                    lo = max(lo, diff);
                else
                    hi = min(hi, diff);
            }
            if (lo > hi)
                throw logic_error("auction: invalid two-column split");
            __int128 threshold = clamp(__int128(0), lo, hi);
            if (threshold > 0)
                (*integer_dual)[1] = threshold;
            else
                (*integer_dual)[0] = -threshold;
        }
    }
    if (warm && (feasible_minima || largest == 0 || k == 2))
        warm->reset(labels, k);
    for (int& c : labels)
        c = active[c];
    if (sum < numeric_limits<long long>::min() || sum > numeric_limits<long long>::max())
        throw overflow_error("auction: total cost does not fit in long long");
    return {move(labels), (long long)sum};
}
}

/// @brief n 点を個数の上下限内に割り当て、整数コストの総和を厳密に最小化する
/// cost(i,c) は符号付き 64 bit 以下の整数。負のコストと下限 0 を許容する。追加メモリ O(nk+n+k)
template <class Cost>
AuctionAssignmentResult clustering_auction_assignment(int n, const vector<ClusterSizeRange>& bounds, Cost cost) {
    return clustering_auction_detail::solve_matrix(clustering_auction_detail::Layout(n, bounds), cost, nullptr);
}

/// @brief 各組の点数を sizes に固定して最小コストの割当を返す
template <class Cost> AuctionAssignmentResult clustering_auction_assignment(const vector<int>& sizes, Cost cost) {
    return clustering_auction_detail::solve_matrix(clustering_auction_detail::Layout::exact_sizes(sizes), cost,
                                                   nullptr);
}

/// @brief 同じ点数制約で割当コストが変化する問題を繰り返し解く。前回の所属と価格を次回に使用する
class ClusteringAuction {
    clustering_auction_detail::Layout layout_;
    clustering_auction_detail::WarmPrices warm_;

public:
    /// @brief n 点と各組の点数範囲を設定する / 下限・上限 0 を指定できる
    ClusteringAuction(int n, const vector<ClusterSizeRange>& ranges) : layout_(n, ranges) {}

    /// @brief 各組の点数を固定する / サイズ 0 を指定できる
    explicit ClusteringAuction(const vector<int>& sizes)
        : layout_(clustering_auction_detail::Layout::exact_sizes(sizes)) {}

    /// @brief 今回の整数コストで厳密な最小割当を返す。コスト関数は呼び出しごとに変更できる
    template <class Cost> AuctionAssignmentResult solve(Cost cost) {
        auto next = warm_;
        auto result = clustering_auction_detail::solve_matrix(layout_, cost, &next);
        warm_ = move(next);
        return result;
    }
};
}
