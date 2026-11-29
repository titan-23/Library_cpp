/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/planar_sweep.cpp
#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/alg/random.cpp"
using namespace std;

namespace titan23 {
struct PlanarTwoMeansResult {
    vector<int> labels;
    array<int, 2> sizes{};
    array<array<long double, 2>, 2> centers{};
    long double total_cost = 0;
    bool optimal = false;
};

namespace planar_two_means_detail {

template <class Axis> struct Site {
    Axis x, y;
    int count, begin;
};
template <class Coordinate> struct Ray {
    Coordinate dx, dy;
    int id;
    bool enter;
};

template <class Angle, class Coordinate> Angle cross(Coordinate ax, Coordinate ay, Coordinate bx, Coordinate by) {
    return Angle(ax) * by - Angle(ay) * bx;
}
// 64 bit 座標の差の絶対値は 2^64-1 以下。符号の異なる積は減算せず、絶対値の積を比較する。
template <class Angle, class Coordinate> int cross_sign(Coordinate ax, Coordinate ay, Coordinate bx, Coordinate by) {
    if constexpr (sizeof(Coordinate) <= 8 || (!is_integral_v<Coordinate> && !is_same_v<Coordinate, __int128>)) {
        Angle value = cross<Angle>(ax, ay, bx, by);
        return (value > 0) - (value < 0);
    } else {
        bool left_negative = ax != 0 && by != 0 && ((ax < 0) != (by < 0));
        bool right_negative = ay != 0 && bx != 0 && ((ay < 0) != (bx < 0));
        if (left_negative != right_negative)
            return left_negative ? -1 : 1;
        auto magnitude = [](Coordinate x) { return uint64_t(x < 0 ? -x : x); };
        __uint128_t left = (__uint128_t)magnitude(ax) * magnitude(by);
        __uint128_t right = (__uint128_t)magnitude(ay) * magnitude(bx);
        int sign = (left > right) - (left < right);
        return left_negative ? -sign : sign;
    }
}
template <class Coordinate> bool upper(Coordinate x, Coordinate y) {
    return y > 0 || (y == 0 && x > 0);
}

inline int bits128(__uint128_t value) {
    uint64_t hi = (uint64_t)(value >> 64);
    return hi ? 64 + bit_width(hi) : bit_width((uint64_t)value);
}
// 二乗和の上下界を共通の 2 冪倍で表す。上界でも届かない場合だけ多倍長の比較を省く
struct ScoreBounds {
    uint64_t lower, upper;
    int shift;
};
inline ScoreBounds score_bounds(__int128 dx, __int128 dy) {
    __uint128_t x = dx < 0 ? -dx : dx, y = dy < 0 ? -dy : dy;
    int drop = max(0, bits128(x | y) - 26);
    uint64_t a = x >> drop, b = y >> drop;
    uint64_t lo = a * a + b * b;
    if (drop) {
        ++a;
        ++b;
    }
    return {lo, a * a + b * b, 2 * drop};
}
inline bool below_scaled(__uint128_t a, int e, __uint128_t b, int f) {
    if (!a || !b)
        return a <= b;
    int width_a = bits128(a) + e, width_b = bits128(b) + f;
    if (width_a != width_b)
        return width_a < width_b;
    return e >= f ? (a << (e - f)) <= b : a <= (b << (f - e));
}
template <class Coordinate, class Angle, class Score, class Axis, class Stop>
PlanarTwoMeansResult sweep(const vector<Site<Axis>>& sites, const vector<int>& order, int low, int high, Stop stop,
                           uint32_t seed) {
    const int n = order.size(), u = sites.size();
    Axis total_x = 0, total_y = 0;
    for (const auto& p : sites) {
        total_x += p.x * p.count;
        total_y += p.y * p.count;
    }
    struct Candidate {
        int pivot = -1, amount = 0;
        Coordinate dx = 0, dy = 0;
        bool initial = true, flipped = false;
    };
    Candidate best;
    int best_count = clamp(n / 2, low, high);
    long long denominator = (long long)best_count * (n - best_count);
    Axis sx = 0, sy = 0;
    for (const auto& p : sites) {
        int count = clamp(best_count - p.begin, 0, p.count);
        sx += p.x * count;
        sy += p.y * count;
    }
    Axis initial_x = n * sx - best_count * total_x, initial_y = n * sy - best_count * total_y;
    Score best_numerator = Score(initial_x) * initial_x + Score(initial_y) * initial_y;
    ScoreBounds incumbent{};
    if constexpr (is_same_v<Axis, __int128> && !is_same_v<Score, __int128>)
        incumbent = score_bounds(initial_x, initial_y);
    vector<int> pivot_order(u);
    iota(pivot_order.begin(), pivot_order.end(), 0);
    Random random(seed);
    random.shuffle(pivot_order);
    vector<Ray<Coordinate>> rays;
    rays.reserve(u - 1);
    array<pair<int, int>, 2> allowed{{{low, high}, {n - high, n - low}}};
    if (allowed[1] < allowed[0])
        swap(allowed[0], allowed[1]);
    int bands = 2;
    if (allowed[0].second >= allowed[1].first - 1) {
        allowed[0].second = max(allowed[0].second, allowed[1].second);
        bands = 1;
    }
    bool completed = true;
    for (int pivot : pivot_order) {
        if (stop()) {
            completed = false;
            break;
        }
        const auto& origin = sites[pivot];
        rays.clear();
        int count = 0;
        sx = sy = 0;
        for (int i = 0; i < u; ++i)
            if (i != pivot) {
                const auto& p = sites[i];
                Coordinate dx = Coordinate(p.x - origin.x), dy = Coordinate(p.y - origin.y);
                bool inside = upper(dx, dy);
                rays.push_back({inside ? dx : -dx, inside ? dy : -dy, i, !inside});
                if (inside) {
                    count += p.count;
                    sx += p.x * p.count;
                    sy += p.y * p.count;
                }
            }
        auto consider = [&](Coordinate dx, Coordinate dy, bool initial) {
            for (int band = 0; band < bands; ++band) {
                int first = max(0, allowed[band].first - count), last = min(origin.count, allowed[band].second - count);
                if (first > last)
                    continue;
                for (int take : {first, last}) {
                    int size = count + take;
                    long long den = (long long)size * (n - size);
                    Axis dxn = n * (sx + origin.x * take) - size * total_x,
                         dyn = n * (sy + origin.y * take) - size * total_y;
                    ScoreBounds estimate{};
                    if constexpr (is_same_v<Axis, __int128> && !is_same_v<Score, __int128>) {
                        estimate = score_bounds(dxn, dyn);
                        if (below_scaled((__uint128_t)estimate.upper * denominator, estimate.shift,
                                         (__uint128_t)incumbent.lower * den, incumbent.shift)) {
                            if (first == last)
                                break;
                            continue;
                        }
                    }
                    Score num = Score(dxn) * dxn + Score(dyn) * dyn;
                    if (num * denominator > best_numerator * den) {
                        best_numerator = num;
                        denominator = den;
                        best_count = size;
                        if constexpr (is_same_v<Axis, __int128> && !is_same_v<Score, __int128>)
                            incumbent = estimate;
                        best = {pivot, take, dx, dy, initial, size < low || size > high};
                    }
                    if (first == last)
                        break;
                }
            }
        };
        consider(0, 0, true);
        sort(rays.begin(), rays.end(),
             [](const auto& a, const auto& b) { return cross_sign<Angle>(a.dx, a.dy, b.dx, b.dy) > 0; });
        for (size_t j = 0; j < rays.size();) {
            auto ray = rays[j];
            do {
                auto move = rays[j++];
                int amount = move.enter ? sites[move.id].count : -sites[move.id].count;
                count += amount;
                sx += sites[move.id].x * amount;
                sy += sites[move.id].y * amount;
            } while (j < rays.size() && cross_sign<Angle>(ray.dx, ray.dy, rays[j].dx, rays[j].dy) == 0);
            consider(ray.dx, ray.dy, false);
        }
    }
    PlanarTwoMeansResult result;
    result.labels.resize(n);
    result.optimal = completed;
    for (int i = 0; i < u; ++i) {
        const auto& p = sites[i];
        int take = 0;
        if (best.pivot < 0)
            take = clamp(best_count - p.begin, 0, p.count);
        else if (i == best.pivot)
            take = best.amount;
        else {
            Coordinate dx = Coordinate(p.x - sites[best.pivot].x), dy = Coordinate(p.y - sites[best.pivot].y);
            bool inside = upper(dx, dy);
            if (!best.initial) {
                int det = cross_sign<Angle>(best.dx, best.dy, dx, dy);
                inside = det > 0 || (det == 0 && upper(dx, dy) != upper(best.dx, best.dy));
            }
            take = inside ? p.count : 0;
        }
        for (int j = 0; j < p.count; ++j) {
            int g = (j >= take) ^ best.flipped;
            result.labels[order[p.begin + j]] = g;
            ++result.sizes[g];
        }
    }
    return result;
}

template <class Axis> vector<Site<Axis>> sites_of(const vector<array<Axis, 2>>& coordinates, vector<int>& order) {
    const int n = coordinates.size();
    order.resize(n);
    iota(order.begin(), order.end(), 0);
    sort(order.begin(), order.end(),
         [&](int a, int b) { return coordinates[a] < coordinates[b] || (coordinates[a] == coordinates[b] && a < b); });
    vector<Site<Axis>> sites;
    for (int j = 0; j < n; ++j) {
        const auto& p = coordinates[order[j]];
        if (sites.empty() || sites.back().x != p[0] || sites.back().y != p[1])
            sites.push_back({p[0], p[1], 0, j});
        ++sites.back().count;
    }
    return sites;
}

// 時間制限付き探索の候補。整数座標が 128 bit の比較範囲に収まれば元の問題をそのまま解く。
template <class Points, class Stop>
pair<vector<int>, bool> proposal(const Points& points, int low, int high, Stop stop, uint32_t seed, int pivot_limit) {
    int n = points.size();
    using T = remove_cvref_t<decltype(points[0][0])>;
    int keep = min(30, (124 - 6 * (int)bit_width((unsigned)n)) / 2);
    if (keep < 1 || stop())
        return {{}, false};
    vector<array<__int128, 2>> coords(n);
    bool exact = false;
    if constexpr (is_integral_v<T> && sizeof(T) <= 8) {
        array<__int128, 2> minimum{__int128(points[0][0]), __int128(points[0][1])};
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a)
                minimum[a] = min(minimum[a], __int128(points[i][a]));
        uint64_t span = 0;
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a) {
                coords[i][a] = __int128(points[i][a]) - minimum[a];
                span = max(span, (uint64_t)coords[i][a]);
            }
        int shift = max(0, (int)bit_width(span) - keep);
        exact = shift == 0;
        if (exact)
            for (const auto& point : points)
                for (int a = 0; a < 2; ++a)
                    if ((__int128)(double)point[a] != (__int128)point[a])
                        exact = false;
        if (shift)
            for (auto& c : coords)
                for (auto& v : c)
                    v >>= shift;
    } else {
        array<long double, 2> minimum{(long double)points[0][0], (long double)points[0][1]}, maximum = minimum;
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a) {
                long double x = points[i][a];
                minimum[a] = min(minimum[a], x);
                maximum[a] = max(maximum[a], x);
            }
        long double extent = max(maximum[0] - minimum[0], maximum[1] - minimum[1]);
        if (!isfinite(extent))
            return {{}, false};
        // 差の丸め残差と 2 冪倍した値の整数性を確認すれば、小数入力でも格子が正確に使える。
        exact = true;
        int exponent = extent > 0 ? keep - 1 - ilogb(extent) : 0;
        for (int i = 0; i < n && exact; ++i)
            for (int a = 0; a < 2; ++a) {
                long double x = points[i][a], origin = minimum[a], delta = x - origin;
                long double recovered = x - delta;
                long double error = (x - (delta + recovered)) + (recovered - origin);
                long double scaled = scalbn(delta, exponent);
                if (error != 0 || (long double)(double)x != x || (scaled == 0 && delta != 0) ||
                    scaled != trunc(scaled) || scaled < 0 || scaled > ((1u << keep) - 1)) {
                    exact = false;
                    break;
                }
                coords[i][a] = (__int128)scaled;
            }
        if (!exact) {
            for (int i = 0; i < n; ++i)
                for (int a = 0; a < 2; ++a) {
                    long double v = extent ? ((long double)points[i][a] - minimum[a]) / extent : 0;
                    coords[i][a] = (long long)(v * ((1u << keep) - 1) + 0.5L);
                }
        }
    }
    vector<int> order;
    auto sites = sites_of(coords, order);
    int pivots = 0;
    auto result = sweep<long long, long long, __int128>(
        sites, order, low, high, [&] { return pivots++ >= pivot_limit || stop(); }, seed);
    return {move(result.labels), exact && result.optimal};
}
}
}
