/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_auction_2d.cpp
#pragma once
#include <array>
#include <bit>
#include <boost/multiprecision/cpp_int.hpp>
#include "titan_cpplib/ahc/clustering/clustering_auction.cpp"
#include "titan_cpplib/ahc/clustering/detail/coordinates_2d.cpp"
using namespace std;

namespace titan23 {
namespace planar_auction_detail {
template <class V, class Coordinate> class PriceTree {
    using XY = array<Coordinate, 2>;
    static constexpr int leaf_capacity = 12;
    struct Node {
        XY lo, hi;
        int l, r, up, child[2]{-1, -1};
        V minimum{};
    };
    const vector<XY>& centers;
    vector<Node> nodes;
    vector<int> order, leaf_of, second_hint;
    V scale;
    V squared_norm(Coordinate x, Coordinate y) const { return V(x) * x + V(y) * y; }
    V lower_cost(const XY& p, int i) const {
        const auto& v = nodes[i];
        Coordinate x = max({v.lo[0] - p[0], p[0] - v.hi[0], Coordinate(0)}),
                   y = max({v.lo[1] - p[1], p[1] - v.hi[1], Coordinate(0)});
        return squared_norm(x, y) * scale + v.minimum;
    }

public:
    /// @brief 固定中心の境界箱を持つ k-d 木を作る
    PriceTree(const vector<XY>& cs, V scale)
        : centers(cs), order(cs.size()), leaf_of(cs.size()), second_hint(cs.size()), scale(scale) {
        iota(order.begin(), order.end(), 0);
        auto build = [&](auto&& self, int l, int r, int up) -> int {
            int id = nodes.size();
            Node v{cs[order[l]], cs[order[l]], l, r, up};
            for (int j = l + 1; j < r; ++j)
                for (int a = 0; a < 2; ++a) {
                    v.lo[a] = min(v.lo[a], cs[order[j]][a]);
                    v.hi[a] = max(v.hi[a], cs[order[j]][a]);
                }
            nodes.push_back(v);
            if (r - l > leaf_capacity) {
                int a = (v.hi[1] - v.lo[1] > v.hi[0] - v.lo[0]), m = l + (r - l) / 2;
                nth_element(order.begin() + l, order.begin() + m, order.begin() + r,
                            [&](int x, int y) { return cs[x][a] < cs[y][a]; });
                nodes[id].child[0] = self(self, l, m, id);
                nodes[id].child[1] = self(self, m, r, id);
            } else
                for (int j = l; j < r; ++j) {
                    leaf_of[order[j]] = id;
                    second_hint[order[j]] = order[j + 1 < r ? j + 1 : l];
                }
            return id;
        };
        build(build, 0, cs.size(), -1);
    }
    /// @brief 点と中心 c の二乗距離に n+1 を掛けた整数コスト
    V cost(const XY& p, int c) const { return squared_norm(p[0] - centers[c][0], p[1] - centers[c][1]) * scale; }
    /// @brief 現在価格から各部分木の最小価格を構築する / O(k)
    template <class Price> void reset(Price price) {
        for (int i = (int)nodes.size() - 1; i >= 0; --i) {
            auto& v = nodes[i];
            if (v.child[0] < 0) {
                v.minimum = price(order[v.l]);
                for (int j = v.l + 1; j < v.r; ++j)
                    v.minimum = min(v.minimum, price(order[j]));
            } else
                v.minimum = min(nodes[v.child[0]].minimum, nodes[v.child[1]].minimum);
        }
    }
    /// @brief 価格が変化した中心の葉から、最小価格が変化する祖先まで更新する
    template <class Price> void update(int c, V was, Price price) {
        int i = leaf_of[c];
        if (was != nodes[i].minimum || was == price(c))
            return;
        V v = price(order[nodes[i].l]);
        for (int j = nodes[i].l + 1; j < nodes[i].r; ++j)
            v = min(v, price(order[j]));
        for (;;) {
            if (nodes[i].minimum == v)
                return;
            nodes[i].minimum = v;
            i = nodes[i].up;
            if (i < 0)
                return;
            v = min(nodes[nodes[i].child[0]].minimum, nodes[nodes[i].child[1]].minimum);
        }
    }
    /// @brief 価格込みコストの最近中心を返す。Two が真なら異なる中心の 2 位も求める
    template <bool Two, class Price> int query(const XY& p, int first_guess, Price price, V& first, V& second) const {
        int other = second_hint[first_guess], best = first_guess;
        first = cost(p, first_guess) + price(first_guess);
        if constexpr (Two) {
            second = other != first_guess ? cost(p, other) + price(other) : numeric_limits<V>::max();
            if (second < first || (second == first && other < best)) {
                best = other;
                swap(first, second);
            }
        }
        auto visit = [&](auto&& self, int i) -> void {
            const auto& v = nodes[i];
            if (v.child[0] < 0) {
                for (int j = v.l; j < v.r; ++j) {
                    int c = order[j];
                    if (c == first_guess || (Two && c == other))
                        continue;
                    V x = cost(p, c) + price(c);
                    if (x < first || (x == first && c < best)) {
                        if constexpr (Two)
                            second = first;
                        first = x;
                        best = c;
                    } else if constexpr (Two)
                        second = min(second, x);
                }
            } else {
                int a = v.child[0], b = v.child[1];
                V x = lower_cost(p, a), y = lower_cost(p, b);
                if (y < x) {
                    swap(a, b);
                    swap(x, y);
                }
                if (x <= (Two ? second : first))
                    self(self, a);
                if (y <= (Two ? second : first))
                    self(self, b);
            }
        };
        visit(visit, 0);
        return best;
    }
};
template <class Value, class Coordinate>
AuctionAssignmentResult solve(const vector<array<Coordinate, 2>>& points, const vector<array<Coordinate, 2>>& centers,
                              const clustering_auction_detail::Layout& layout, Value maximum) {
    const int n = layout.n, k = centers.size();
    const Value scale = Value(n) + 1;
    vector<int> labels(n), sizes(k);
    auto finish = [&] {
        Value total = 0;
        for (int i = 0; i < n; ++i) {
            const auto& c = centers[labels[i]];
            Coordinate dx = points[i][0] - c[0], dy = points[i][1] - c[1];
            total += Value(dx) * dx + Value(dy) * dy;
            labels[i] = layout.active[labels[i]];
        }
        if (total > numeric_limits<long long>::max())
            throw overflow_error("planar auction: total cost does not fit in long long");
        return AuctionAssignmentResult{move(labels), (long long)total};
    };
    int other = 1;
    while (other < k && centers[other] == centers[0])
        ++other;
    if (other == k) {
        int i = 0;
        for (int c = 0; c < k; ++c)
            for (int t = 0; t < layout.capacity[c]; ++t)
                labels[i++] = c;
        return finish();
    }
    if (layout.fixed && k > 2) {
        Coordinate vx = centers[other][0] - centers[0][0], vy = centers[other][1] - centers[0][1];
        bool line = all_of(centers.begin(), centers.end(), [&](auto c) {
            return Value(vx) * (c[1] - centers[0][1]) == Value(vy) * (c[0] - centers[0][0]);
        });
        if (line) {
            // 射影値の順に割り当てれば、所属の交差を交換して減らせるコストが残らない
            auto projection = [&](auto p) -> Value { return Value(vx) * p[0] + Value(vy) * p[1]; };
            vector<pair<Value, int>> order;
            order.reserve(n);
            for (int i = 0; i < n; ++i)
                order.emplace_back(projection(points[i]), i);
            sort(order.begin(), order.end());
            vector<int> groups(k);
            iota(groups.begin(), groups.end(), 0);
            sort(groups.begin(), groups.end(), [&](int a, int b) {
                return pair{projection(centers[a]), a} < pair{projection(centers[b]), b};
            });
            int pos = 0;
            for (int c : groups)
                for (int t = 0; t < layout.capacity[c]; ++t)
                    labels[order[pos++].second] = c;
            return finish();
        }
    }
    PriceTree<Value, Coordinate> tree(centers, scale);
    vector<Value> prices(k);
    auto price = [&](int c) { return prices[c]; };
    Value nearest_total = 0;
    for (int i = 0; i < n; ++i) {
        Value first, second;
        int c = tree.template query<false>(points[i], 0, price, first, second);
        ++sizes[c];
        labels[i] = c;
        nearest_total += first / scale;
    }
    bool feasible = true;
    for (int c = 0; c < k; ++c)
        feasible &= layout.ranges[c].lower <= sizes[c] && sizes[c] <= layout.ranges[c].upper;
    if (feasible)
        return finish();
    if (k == 2) {
        labels = clustering_auction_detail::two_columns(
            n, layout.ranges, [&](int i) -> Value { return tree.cost(points[i], 0) - tree.cost(points[i], 1); });
        return finish();
    }
    sizes = layout.capacity;
    auto guess = labels;
    Value epsilon = max<Value>(1, (nearest_total + nearest_total / n) / 2 + maximum / (Value(16) * k));
    for (;;) {
        tree.reset(price);
        unsigned bids = 0;
        int last = -1;
        Value old = 0;
        auto bid = [&](int i, Value& amount, const auto& current) {
            if (layout.fixed) {
                if (last >= 0)
                    tree.update(last, old, current);
            } else if ((bids++ & 127U) == 0)
                tree.reset(current);
            Value first, second;
            int c = tree.template query<true>(points[i], guess[i], current, first, second);
            last = c;
            old = current(c);
            amount = old + (second - first) + epsilon;
            guess[i] = c;
            return c;
        };
        auto stop = [] { return false; };
        if (layout.fixed)
            clustering_auction_detail::assign(n, sizes, prices, bid, labels, stop);
        else
            clustering_auction_detail::assign_ranges(n, layout.ranges, sizes, prices, bid, labels, stop);
        if (epsilon == 1)
            break;
        // 価格の共通部分を引いた後の木を構築し直し、すべての中心に対する双対下界を求める
        tree.reset(price);
        Value gap = 0;
        for (int i = 0; i < n && gap < scale; ++i) {
            Value best, second;
            tree.template query<false>(points[i], labels[i], price, best, second);
            gap += tree.cost(points[i], labels[i]) + price(labels[i]) - best;
        }
        if (gap < scale)
            break;
        epsilon = max<Value>(1, epsilon / 8);
    }
    return finish();
}

template <class Point> array<__int128, 2> coordinates(const Point& point) {
    auto x = clustering_detail::Coordinate2D<0>{}(point);
    auto y = clustering_detail::Coordinate2D<1>{}(point);
    static_assert(is_integral_v<decltype(x)> && is_integral_v<decltype(y)> && sizeof(x) <= 8 && sizeof(y) <= 8);
    return {__int128(x), __int128(y)};
}

template <class Point, class Center>
AuctionAssignmentResult dispatch(const vector<Point>& points, const vector<Center>& centers,
                                 const clustering_auction_detail::Layout& layout) {
    const int n = layout.n;
    if (!n)
        return {{}, 0};
    auto low = coordinates(points[0]), high = low;
    auto extend = [&](const auto& p) {
        auto x = coordinates(p);
        for (int a = 0; a < 2; ++a) {
            low[a] = min(low[a], x[a]);
            high[a] = max(high[a], x[a]);
        }
    };
    for (const auto& p : points)
        extend(p);
    for (int c : layout.active)
        extend(centers[c]);
    __uint128_t dx = high[0] - low[0], dy = high[1] - low[1], span = dx | dy;
    int width = (span >> 64) ? 64 + int(bit_width((uint64_t)(span >> 64))) : int(bit_width((uint64_t)span));
    // 二乗距離・n+1 倍の整数価格・入札額をすべて同じ型に収める
    int bits = 2 * width + (int)bit_width((unsigned)n + 1u) + 5;
    auto run = [&]<class Value, class Coordinate>() {
        using XY = array<Coordinate, 2>;
        auto shift = [&](const auto& point) -> XY {
            auto x = coordinates(point);
            return {Coordinate(x[0] - low[0]), Coordinate(x[1] - low[1])};
        };
        vector<XY> query, sites;
        query.reserve(n);
        sites.reserve(layout.active.size());
        for (const auto& p : points)
            query.push_back(shift(p));
        for (int c : layout.active)
            sites.push_back(shift(centers[c]));
        Value maximum = (Value(dx) * dx + Value(dy) * dy) * (Value(n) + 1);
        return solve(query, sites, layout, maximum);
    };
    if (bits <= 63)
        return run.template operator()<long long, long long>();
    constexpr auto narrow = []<class T>() {
        return sizeof(decltype(clustering_detail::Coordinate2D<0>{}(declval<const T&>()))) <= 4 &&
               sizeof(decltype(clustering_detail::Coordinate2D<1>{}(declval<const T&>()))) <= 4;
    };
    if constexpr (narrow.template operator()<Point>() && narrow.template operator()<Center>())
        return run.template operator()<__int128, long long>();
    else {
        if (bits <= 127)
            return run.template operator()<__int128, long long>();
        if (width <= 63)
            return run.template operator()<boost::multiprecision::int256_t, long long>();
        return run.template operator()<boost::multiprecision::int256_t, __int128>();
    }
}
}

/// @brief 平面の整数座標を固定中心に割り当て、各組の点数範囲で二乗距離の総和を厳密に最小化する
/// 各軸は符号付きまたは符号なし 64 bit 以下。追加メモリ O(n+k)、返す総コストは long long
template <class Point, class Center>
AuctionAssignmentResult clustering_auction_2d(const vector<Point>& points, const vector<Center>& centers,
                                              const vector<ClusterSizeRange>& ranges) {
    if (points.size() > (size_t)numeric_limits<int>::max() || ranges.size() != centers.size())
        throw invalid_argument("planar auction: invalid dimensions");
    return planar_auction_detail::dispatch(points, centers, clustering_auction_detail::Layout(points.size(), ranges));
}

/// @brief 平面の固定中心への整数二乗距離の総和を、各組ちょうど sizes[c] 点で最小化する
template <class Point, class Center>
AuctionAssignmentResult clustering_auction_2d(const vector<Point>& points, const vector<Center>& centers,
                                              const vector<int>& sizes) {
    auto layout = clustering_auction_detail::Layout::exact_sizes(sizes);
    if (points.size() != (size_t)layout.n || centers.size() != sizes.size())
        throw invalid_argument("planar auction: inconsistent sizes");
    return planar_auction_detail::dispatch(points, centers, layout);
}
}
