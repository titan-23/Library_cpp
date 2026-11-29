/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_assignment.cpp
#pragma once
#include <numeric>
#include "titan_cpplib/ahc/clustering/kmeans_balanced.cpp"
using namespace std;

namespace titan23 {
struct ClusteringAssignmentResult {
    vector<int> labels;
    long long total_cost;
    bool certified; // 全クラスタへの割当を含めて最適性を確認した
};

namespace sparse_assignment_detail {
struct Edge {
    int group;
    long long cost;
};

// 現在の候補内の厳密解と、n+1 倍した目的関数に対する価格を返す。
template <class Value>
vector<int> solve(const vector<ClusterSizeRange>& ranges, vector<int> sizes, bool fixed, const vector<size_t>& offsets,
                  const vector<Edge>& edges, const vector<long long>& minima, __int128 initial_gap, __int128 spread,
                  bool full, vector<int> labels, vector<__int128>* dual) {
    int n = minima.size(), k = ranges.size();
    const Value scale = (Value)n + 1, barrier = (Value)(initial_gap + 1) * scale;
    vector<Value> values(edges.size());
    for (size_t i = 0; i < minima.size(); ++i)
        for (size_t e = offsets[i]; e < offsets[i + 1]; ++e)
            values[e] = Value(min(initial_gap + 1, (__int128)edges[e].cost - minima[i])) * scale;
    vector<Value> prices(k), dense;
    if (dual && !dual->empty())
        for (int c = 0; c < k; ++c)
            prices[c] = Value(min((*dual)[c], (__int128)barrier));
    Value epsilon = max<Value>(1, Value(min(initial_gap + 1, spread)) * scale / 8);
    bool warm = dual && !dual->empty();
    auto certificate = [&]() {
        Value gap = 0;
        for (int i = 0; i < n && gap < scale; ++i) {
            Value used = barrier, least = numeric_limits<Value>::max();
            for (size_t e = offsets[i]; e < offsets[i + 1]; ++e) {
                int c = edges[e].group;
                least = min(least, values[e] + prices[c]);
                if (labels[i] == c)
                    used = values[e];
            }
            if (used >= barrier)
                return false;
            gap += used + prices[labels[i]] - least;
        }
        return gap < scale;
    };
    if (warm && certificate()) {
        if (dual)
            dual->assign(prices.begin(), prices.end());
        return labels;
    }

    while (true) {
        auto bid = [&](int i, Value& amount, const auto& price) {
            Value first = numeric_limits<Value>::max(), second = first;
            int best = -1;
            for (size_t e = offsets[i]; e < offsets[i + 1]; ++e) {
                int c = edges[e].group;
                Value v = values[e] + price(c);
                if (v < first || (v == first && c < best)) {
                    second = first;
                    first = v;
                    best = c;
                } else if (v < second)
                    second = v;
            }
            if (!full && first > barrier) {
                // 価格が大きい例外的な行だけ、禁止辺の一律コストと全組を比較する。
                dense.assign(k, barrier);
                for (size_t e = offsets[i]; e < offsets[i + 1]; ++e)
                    dense[edges[e].group] = values[e];
                for (int c = 0; c < k; ++c)
                    dense[c] += price(c);
                int first = 0;
                Value best = dense[0], second = numeric_limits<Value>::max();
                for (int c = 1; c < k; ++c) {
                    Value v = dense[c];
                    if (v < best) {
                        second = best;
                        best = v;
                        first = c;
                    } else
                        second = min(second, v);
                }
                amount = price(first) + (second - best) + epsilon;
                return first;
            }
            if (!full)
                second = min(second, barrier);
            amount = price(best) + (second - first) + epsilon;
            return best;
        };
        auto stop = [] { return false; };
        if (fixed)
            clustering_auction_detail::assign(n, sizes, prices, bid, labels, stop);
        else
            clustering_auction_detail::assign_ranges(n, ranges, sizes, prices, bid, labels, stop);
        if (certificate())
            break;
        if (epsilon == 1)
            throw logic_error("sparse assignment: infeasible final certificate");
        epsilon = max<Value>(1, epsilon / 8);
    }
    if (dual)
        dual->assign(prices.begin(), prices.end());
    return labels;
}

// 現在の所属を残して、価格込みで最も安い候補外の辺を各行から最大 4 本追加する。
// 候補内の双対ギャップは n+1 未満なので、全辺のギャップがそれ以上なら少なくとも 1 本追加できる。
template <class Cost>
bool price_missing(const vector<int>& labels, const vector<int>& group_id, const vector<__int128>& prices,
                   vector<size_t>& offsets, vector<Edge>& edges, Cost& cost, bool expand) {
    const int n = labels.size(), k = group_id.size();
    const __int128 scale = (__int128)n + 1;
    vector<int> visited(k, -1);
    vector<pair<int, Edge>> extra;
    __int128 gap = 0;
    for (int i = 0; i < n; ++i) {
        __int128 best = numeric_limits<__int128>::max(), assigned = 0;
        for (size_t e = offsets[i]; e < offsets[i + 1]; ++e) {
            auto [c, value] = edges[e];
            visited[c] = i;
            __int128 priced = value * scale + prices[c];
            best = min(best, priced);
            if (c == labels[i])
                assigned = priced;
        }
        array<pair<__int128, Edge>, 4> shortlist;
        for (auto& el : shortlist)
            el = {best, {-1, 0}};
        for (int c = 0; c < k; ++c)
            if (visited[c] != i) {
                long long value = cost(i, group_id[c]);
                __int128 priced = value * scale + prices[c];
                if (priced < shortlist.back().first) {
                    pair<__int128, Edge> incoming = {priced, {c, value}};
                    for (auto& e : shortlist)
                        if (incoming.first < e.first)
                            swap(incoming, e);
                }
            }
        __int128 first = shortlist[0].first;
        if (gap < scale)
            gap += assigned - first;
        if (!expand && gap >= scale)
            return false;
        if (expand)
            for (auto e : shortlist)
                if (e.second.group >= 0)
                    extra.push_back({i, e.second});
    }
    if (gap < scale)
        return true;
    vector<Edge> merged;
    merged.reserve(edges.size() + extra.size());
    size_t pos = 0, begin = 0;
    for (int i = 0; i < n; ++i) {
        size_t end = offsets[i + 1];
        merged.insert(merged.end(), edges.begin() + begin, edges.begin() + end);
        while (pos < extra.size() && extra[pos].first == i)
            merged.push_back(extra[pos++].second);
        offsets[i + 1] = merged.size();
        begin = end;
    }
    edges.swap(merged);
    return false;
}
// 全辺の表が大きい場合は、再入札で参照した行だけをキャッシュする。整数最適性の条件は密行列と同じ。
template <class Cost>
ClusteringAssignmentResult solve_uncached(const vector<int>& ids, const vector<ClusterSizeRange>& ranges,
                                          const vector<int>& sizes, bool fixed, int n, Cost& cost) {
    const int k = ids.size();
    const long long scale = (long long)n + 1;
    vector<long long> minima(n);
    __int128 largest = 0;
    for (int i = 0; i < n; ++i) {
        long long lo = cost(i, ids[0]), hi = lo;
        for (int c = 1; c < k; ++c) {
            long long v = cost(i, ids[c]);
            lo = min(lo, v);
            hi = max(hi, v);
        }
        minima[i] = lo;
        largest = max(largest, ((__int128)hi - lo) * scale);
    }
    auto run = [&]<class Value>() {
        constexpr size_t bytes = 16u << 20;
        size_t slots = min<size_t>(n, max<size_t>(1, bytes / sizeof(Value) / k));
        vector<Value> table(slots * k);
        vector<int> owner(slots, -1);
        auto row_at = [&](int i) {
            size_t slot = (size_t)i % slots;
            Value* row = table.data() + slot * k;
            if (owner[slot] != i) {
                for (int c = 0; c < k; ++c) {
                    long long v = cost(i, ids[c]);
                    if constexpr (is_same_v<Value, __int128>)
                        row[c] = ((__int128)v - minima[i]) * scale;
                    else
                        row[c] = (v - minima[i]) * scale;
                }
                owner[slot] = i;
            }
            return row;
        };
        return clustering_auction_detail::exact_rows(n, ranges, fixed, sizes, (Value)largest, row_at);
    };
    vector<int> labels;
    if (largest < numeric_limits<int>::max() / 16)
        labels = run.template operator()<int>();
    else if (largest < numeric_limits<long long>::max() / 16)
        labels = run.template operator()<long long>();
    else
        labels = run.template operator()<__int128>();
    __int128 total = 0;
    for (int i = 0; i < n; ++i) {
        labels[i] = ids[labels[i]];
        total += cost(i, labels[i]);
    }
    if (total < numeric_limits<long long>::min() || total > numeric_limits<long long>::max())
        throw overflow_error("sparse assignment: total cost overflow");
    return {move(labels), (long long)total, true};
}

}

/// @brief 候補辺と元の所属辺で点数制約付きの割当を最適化する。exact なら候補外も検査する
/// cost(i,c) は符号付き 64 bit 以下の整数。初期所属は実行可能で、各点の候補は空でもよい
template <class Cost>
ClusteringAssignmentResult clustering_assign_candidates(const vector<int>& initial_labels,
                                                        const vector<ClusterSizeRange>& ranges,
                                                        const vector<vector<int>>& candidates, Cost cost,
                                                        bool exact = false, size_t dense_entry_limit = 16000000) {
    if (initial_labels.empty()) {
        if (!candidates.empty())
            throw invalid_argument("assignment: invalid candidate count");
        clustering_auction_detail::Layout layout(0, ranges);
        return {{}, 0, true};
    }
    kmeans_detail::check_size_ranges(initial_labels.size(), ranges.size(), ranges, 1);
    int n = initial_labels.size(), k = ranges.size();
    if (candidates.size() != initial_labels.size())
        throw invalid_argument("assignment: invalid candidate count");
    vector<int> sizes(k);
    for (int c : initial_labels) {
        if (c < 0 || c >= k)
            throw invalid_argument("assignment: invalid label");
        ++sizes[c];
    }
    for (int c = 0; c < k; ++c)
        if (sizes[c] < ranges[c].lower || sizes[c] > ranges[c].upper)
            throw invalid_argument("assignment: initial labels must be feasible");

    auto edge_cost = [&](int i, int c) { return kmeans_detail::evaluate_flow_cost(i, c, cost); };
    long long lower = 0, upper = 0;
    for (auto r : ranges) {
        lower += r.lower;
        upper += min(r.upper, n);
    }
    bool fixed = lower == n || upper == n;
    vector<int> map(k, -1), group_id, local_sizes;
    vector<ClusterSizeRange> local_ranges;
    for (int c = 0; c < k; ++c)
        if (fixed ? sizes[c] > 0 : ranges[c].upper > 0) {
            map[c] = group_id.size();
            group_id.push_back(c);
            local_sizes.push_back(sizes[c]);
            local_ranges.push_back(fixed ? ClusterSizeRange{sizes[c], sizes[c]} : ranges[c]);
        }
    vector<size_t> offsets((size_t)n + 1);
    vector<int> seen(k, -1);
    vector<long long> minima(n);
    vector<sparse_assignment_detail::Edge> edges;
    vector<int> labels(n);
    for (int i = 0; i < n; ++i) {
        auto add = [&](int c) {
            if (c < 0 || c >= k)
                throw invalid_argument("assignment: invalid candidate");
            if (map[c] < 0 || seen[c] == i)
                return;
            seen[c] = i;
            edges.push_back({map[c], edge_cost(i, c)});
        };
        labels[i] = map[initial_labels[i]];
        add(initial_labels[i]);
        for (int c : candidates[i])
            add(c);
        offsets[i + 1] = edges.size();
    }
    const size_t columns = group_id.size();
    const uint64_t dense_size = (uint64_t)n * columns;
    vector<__int128> prices;
    for (int round = 0;; ++round) {
        __int128 initial_gap = 0, spread = 0, total = 0;
        for (int i = 0; i < n; ++i) {
            long long lo = numeric_limits<long long>::max(), hi = numeric_limits<long long>::min(), assigned = 0;
            for (size_t e = offsets[i]; e < offsets[i + 1]; ++e) {
                auto [c, value] = edges[e];
                lo = min(lo, value);
                hi = max(hi, value);
                if (c == labels[i])
                    assigned = value;
            }
            minima[i] = lo;
            initial_gap += (__int128)assigned - lo;
            spread = max(spread, (__int128)hi - lo);
        }
        bool full = edges.size() == dense_size;
        auto* dual = exact && !full ? &prices : nullptr;
        if (initial_gap == 0) {
            if (dual)
                prices.assign(columns, 0);
        } else {
            fill(local_sizes.begin(), local_sizes.end(), 0);
            for (int c : labels)
                ++local_sizes[c];
            auto solve = [&]<class Value>() {
                return sparse_assignment_detail::solve<Value>(local_ranges, local_sizes, fixed, offsets, edges, minima,
                                                              initial_gap, spread, full, labels, dual);
            };
            if ((initial_gap + 1) * (n + (__int128)1) < numeric_limits<long long>::max() / 16)
                labels = solve.template operator()<long long>();
            else
                labels = solve.template operator()<__uint128_t>();
        }
        bool expand = round < (dense_size > dense_entry_limit ? 8 : 4) && edges.size() < dense_size / 3;
        if (!full && exact) {
            full = sparse_assignment_detail::price_missing(labels, group_id, prices, offsets, edges, edge_cost, expand);
            if (!full) {
                if (expand)
                    continue;
                vector<sparse_assignment_detail::Edge>().swap(edges);
                if (dense_size > dense_entry_limit) {
                    fill(local_sizes.begin(), local_sizes.end(), 0);
                    for (int c : labels)
                        ++local_sizes[c];
                    return sparse_assignment_detail::solve_uncached(group_id, local_ranges, local_sizes, fixed, n,
                                                                    edge_cost);
                }
                auto dense = clustering_auction_assignment(n, ranges, edge_cost);
                return {move(dense.labels), dense.total_cost, true};
            }
        }
        for (int i = 0; i < n; ++i) {
            auto start = edges.begin() + offsets[i], end = edges.begin() + offsets[i + 1];
            auto it = find_if(start, end, [&](auto e) { return e.group == labels[i]; });
            if (it == end)
                throw logic_error("sparse assignment: forbidden edge");
            total += it->cost;
            labels[i] = group_id[labels[i]];
        }
        if (total > numeric_limits<long long>::max() || total < numeric_limits<long long>::min())
            throw overflow_error("sparse assignment: total cost overflow");
        return {move(labels), (long long)total, full};
    }
}
}
