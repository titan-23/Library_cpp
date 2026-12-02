/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/planar_support.cpp
#pragma once
#include <boost/multiprecision/cpp_int.hpp>
#include <optional>
#include "titan_cpplib/ahc/clustering/detail/planar_sweep.cpp"
using namespace std;

namespace titan23::planar_two_means_detail {
namespace support_detail {
using Integer = boost::multiprecision::cpp_int;
using I256 = boost::multiprecision::int256_t;
using I512 = boost::multiprecision::int512_t;
constexpr long long unit = 1LL << 22;

struct Direction {
    long long x, y;
};
template <class Axis> struct Vertex {
    Direction u;
    Axis x, y;
    long long den;
    long double px, py;
};
inline long long det(Direction a, Direction b) {
    return a.x * b.y - a.y * b.x;
}
inline long long dot(Direction a, Direction b) {
    return a.x * b.x + a.y * b.y;
}
template <class Axis> Integer numerator(const Vertex<Axis>& a) {
    return Integer(a.x) * a.x + Integer(a.y) * a.y;
}

// 2 本の支持線の交点が最良半径の円内にあるかを、平方根を取らずに判定する
template <class Axis>
bool covered(const Vertex<Axis>& a, const Vertex<Axis>& b, const Integer& best, long long best_den) {
    Integer h = Integer(a.u.x) * a.x + Integer(a.u.y) * a.y, g = Integer(b.u.x) * b.x + Integer(b.u.y) * b.y;
    long long cross = det(a.u, b.u);
    if (a.den == b.den) {
        Integer x = h * b.u.y - g * a.u.y, y = g * a.u.x - h * b.u.x;
        return (x * x + y * y) * best_den <= best * cross * cross * a.den;
    }
    Integer lhs = (h * h * dot(b.u, b.u) * b.den + g * g * dot(a.u, a.u) * a.den) * best_den -
                  best * cross * cross * a.den * b.den;
    if (lhs <= 0)
        return true;
    Integer rhs = 2 * h * g * dot(a.u, b.u) * best_den;
    return rhs >= 0 && lhs * lhs <= rhs * rhs * a.den * b.den;
}

// 整数の方向を選ぶ。丸めた方向が扇形を分割できない場合は角度の二等分線を試す
template <class Axis> optional<Direction> split_direction(const Vertex<Axis>& a, const Vertex<Axis>& b) {
    auto rounded = [](long double x, long double y) {
        long double scale = max(abs(x), abs(y));
        if (scale == 0)
            return Direction{0, 0};
        return Direction{llround(x / scale * unit), llround(y / scale * unit)};
    };
    auto chord = rounded(b.py - a.py, a.px - b.px);
    if (det(a.u, chord) > 0 && det(chord, b.u) > 0)
        return chord;
    long double al = hypotl(a.u.x, a.u.y), bl = hypotl(b.u.x, b.u.y);
    auto mid = rounded(a.u.x / al + b.u.x / bl, a.u.y / al + b.u.y / bl);
    if (det(a.u, mid) > 0 && det(mid, b.u) > 0)
        return mid;
    return nullopt;
}

template <class H, class Score> bool better_height(const H& x, long long den, const H& best, long long best_den) {
    if (den == best_den)
        return x > best;
    if constexpr (is_same_v<Score, __int128>)
        return Score(x) * x * best_den > Score(best) * best * den;
    else {
        auto bounds = [](const H& v) {
            int bits;
            if constexpr (is_same_v<H, __int128>)
                bits = bits128((__uint128_t)v);
            else
                bits = v ? int(boost::multiprecision::msb(v)) + 1 : 0;
            int shift = max(0, bits - 30);
            uint64_t lo = (uint64_t)(v >> shift), hi = lo + (shift != 0);
            return ScoreBounds{lo * lo, hi * hi, 2 * shift};
        };
        auto a = bounds(x), b = bounds(best);
        if (below_scaled((__uint128_t)a.upper * best_den, a.shift, (__uint128_t)b.lower * den, b.shift))
            return false;
        if (!below_scaled((__uint128_t)a.lower * best_den, a.shift, (__uint128_t)b.upper * den, b.shift))
            return true;
    }
    return Score(x) * x * best_den > Score(best) * best * den;
}

template <class Projection, class Height, class Score, class Axis, class Stop>
PlanarTwoMeansResult solve(const vector<array<Axis, 2>>& coordinates, int low, int high, Stop stop, int max_queries,
                           int approx_shift = 0) {
    using V = Vertex<Axis>;
    auto approximate = [&](const Axis& x) -> long double {
        if constexpr (is_same_v<Axis, __int128>)
            return (long double)x;
        else {
            if (x == 0)
                return 0;
            Axis mag = x < 0 ? -x : x;
            int drop = max(0, (int)boost::multiprecision::msb(mag) - numeric_limits<long double>::digits - 2);
            long double value = ldexp((long double)(mag >> drop), drop - approx_shift);
            return x < 0 ? -value : value;
        }
    };
    const int n = coordinates.size();
    const int first = min(low, n - high), last = high <= n / 2 ? high : low > n / 2 ? n - low : n / 2;
    array<Axis, 2> total{};
    for (const auto& v : coordinates) {
        total[0] += v[0];
        total[1] += v[1];
    }
    vector<pair<Projection, int>> order(n);
    PlanarTwoMeansResult result;
    Integer best = -1;
    long long best_den = 1;
    auto support = [&](Direction u) {
        for (int i = 0; i < n; ++i) {
            const auto& v = coordinates[i];
            order[i] = {Projection(v[0]) * u.x + Projection(v[1]) * u.y, i};
        }
        auto greater = [](const auto& a, const auto& b) { return a > b; };
        nth_element(order.begin(), order.begin() + last, order.end(), greater);
        int size = first;
        if (first < last) {
            nth_element(order.begin(), order.begin() + first, order.begin() + last, greater);
            sort(order.begin() + first, order.begin() + last, greater);
            Axis prefix = 0, projected_total = Axis(u.x) * total[0] + Axis(u.y) * total[1];
            for (int i = 0; i < first; ++i)
                prefix += order[i].first;
            Height height = Height(prefix) * n - Height(projected_total) * first, best_height = height;
            long long den = (long long)first * (n - first);
            for (int i = first; i < last; ++i) {
                height += Axis(order[i].first) * n - projected_total;
                long long candidate_den = (long long)(i + 1) * (n - i - 1);
                if (better_height<Height, Score>(height, candidate_den, best_height, den)) {
                    best_height = height;
                    den = candidate_den;
                    size = i + 1;
                }
            }
        }
        array<Axis, 2> sum{};
        for (int i = 0; i < size; ++i) {
            const auto& xy = coordinates[order[i].second];
            sum[0] += xy[0];
            sum[1] += xy[1];
        }
        V v{u, n * sum[0] - size * total[0], n * sum[1] - size * total[1], (long long)size * (n - size), 0, 0};
        long double scale = 1 / sqrt((long double)v.den);
        v.px = approximate(v.x) * scale;
        v.py = approximate(v.y) * scale;
        auto num = numerator(v);
        if (num * best_den > best * v.den) {
            best = move(num);
            best_den = v.den;
            int group = size < low || size > high;
            result.labels.assign(n, 1 - group);
            result.sizes[group] = size;
            result.sizes[1 - group] = n - size;
            for (int i = 0; i < size; ++i)
                result.labels[order[i].second] = group;
        }
        return v;
    };
    struct Arc {
        V a, b;
        long double upper;
    };
    auto less = [](const Arc& a, const Arc& b) { return a.upper < b.upper; };
    vector<Arc> arcs;
    auto add = [&](const V& a, const V& b) {
        if (covered(a, b, best, best_den))
            return;
        // この浮動小数の上界は、未探索区間を調べる順序にだけ使用する
        long double h = a.u.x * a.px + a.u.y * a.py;
        long double g = b.u.x * b.px + b.u.y * b.py;
        long double cross = det(a.u, b.u), x = (h * b.u.y - g * a.u.y) / cross, y = (g * a.u.x - h * b.u.x) / cross;
        arcs.push_back({a, b, x * x + y * y});
        push_heap(arcs.begin(), arcs.end(), less);
    };
    const Direction compass[] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
    V v[4];
    int queries = 0;
    for (int i = 0; i < 4; ++i) {
        if (stop())
            return result;
        v[i] = support(compass[i]);
        ++queries;
    }
    for (int i = 0; i < 4; ++i)
        add(v[i], v[(i + 1) % 4]);
    while (!arcs.empty()) {
        pop_heap(arcs.begin(), arcs.end(), less);
        auto arc = arcs.back();
        arcs.pop_back();
        if (covered(arc.a, arc.b, best, best_den))
            continue;
        if (queries >= max_queries || stop())
            return result;
        auto direction = split_direction(arc.a, arc.b);
        if (!direction)
            return result;
        V mid = support(*direction);
        ++queries;
        add(arc.a, mid);
        add(mid, arc.b);
    }
    result.optimal = true;
    return result;
}

template <class Stop>
PlanarTwoMeansResult search(const vector<array<__int128, 2>>& p, int low, int high, int bits, Stop stop,
                            int max_queries) {
    int nb = bit_width((unsigned)p.size());
    // 方向成分は 2^22 以下。射影は bits+24 bit、n 倍した中心化部分和はさらに 2nb bit 以内
    int proj_bits = bits + 24, height_bits = proj_bits + 2 * nb, score_bits = 2 * height_bits + 2 * nb;
    if (score_bits < 127)
        return solve<long long, __int128, __int128>(p, low, high, stop, max_queries);
    if (proj_bits < 63 && score_bits < 255)
        return solve<long long, __int128, I256>(p, low, high, stop, max_queries);
    if (height_bits < 127 && score_bits < 255)
        return solve<__int128, __int128, I256>(p, low, high, stop, max_queries);
    if (height_bits < 127)
        return solve<__int128, __int128, I512>(p, low, high, stop, max_queries);
    return solve<__int128, I256, I512>(p, low, high, stop, max_queries);
}
template <class Stop>
PlanarTwoMeansResult search(const vector<array<Integer, 2>>& points, int low, int high, int bits, Stop stop,
                            int max_queries) {
    int nb = bit_width((unsigned)points.size());
    return solve<Integer, Integer, Integer>(points, low, high, stop, max_queries, max(0, bits + 2 * nb - 400));
}
}
}
