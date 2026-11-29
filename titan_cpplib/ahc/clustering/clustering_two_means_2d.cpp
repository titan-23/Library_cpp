/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_two_means_2d.cpp
#pragma once
#include <boost/multiprecision/cpp_int.hpp>
#include "titan_cpplib/ahc/clustering/detail/coordinates_2d.cpp"
#include "titan_cpplib/ahc/clustering/detail/planar_support.cpp"
#include "titan_cpplib/ahc/clustering/detail/planar_dyadic.cpp"
using namespace std;
namespace titan23 {
namespace planar_two_means_detail {
using Big = boost::multiprecision::int512_t;
using Medium = boost::multiprecision::int256_t;
template <class Axis, class Stop>
PlanarTwoMeansResult solve_lattice(const vector<array<Axis, 2>>& coordinates, int low, int high, int bits, Stop stop,
                                   uint32_t seed) {
    int n = coordinates.size();
    auto initial = [&] {
        PlanarTwoMeansResult r;
        int take = clamp(n / 2, low, high);
        r.labels.assign(n, 1);
        r.sizes = {take, n - take};
        if (bits == 0) {
            fill_n(r.labels.begin(), take, 0);
            r.optimal = true;
            return r;
        }
        vector<int> order(n);
        iota(order.begin(), order.end(), 0);
        nth_element(order.begin(), order.begin() + take, order.end(), [&](int i, int j) {
            return coordinates[i] < coordinates[j] || (coordinates[i] == coordinates[j] && i < j);
        });
        for (int j = 0; j < take; ++j)
            r.labels[order[j]] = 0;
        return r;
    };
    if (bits == 0 || stop())
        return initial();
    if (low == high && min(low, n - high) == 1) {
        array<Axis, 2> total{};
        for (const auto& xy : coordinates) {
            total[0] += xy[0];
            total[1] += xy[1];
        }
        bool complete = true;
        auto farthest = [&]<class Score>() {
            int chosen = 0;
            Score best = -1;
            for (int i = 0; i < n; ++i) {
                if (i && (i & 127) == 0 && stop()) {
                    complete = false;
                    break;
                }
                Axis x = coordinates[i][0] * n - total[0], y = coordinates[i][1] * n - total[1];
                Score value = Score(x) * x + Score(y) * y;
                if (value > best) {
                    best = move(value);
                    chosen = i;
                }
            }
            return chosen;
        };
        int i;
        if constexpr (is_same_v<Axis, __int128>) {
            if (2 * (bits + int(bit_width((unsigned)n))) + 2 < 127)
                i = farthest.template operator()<__int128>();
            else
                i = farthest.template operator()<Big>();
        } else
            i = farthest.template operator()<Axis>();
        int group = low == 1 ? 0 : 1;
        PlanarTwoMeansResult out;
        out.labels.assign(n, 1 - group);
        out.labels[i] = group;
        out.sizes[group] = 1;
        out.sizes[1 - group] = n - 1;
        out.optimal = complete;
        return out;
    }
    int score_bits = 2 * bits + 6 * int(bit_width((unsigned)n)) + 1;
    PlanarTwoMeansResult result;
    {
        if (n >= 12) {
            int m = min(n, 32);
            array<array<Axis, 2>, 32> probe;
            for (int i = 0; i < m; ++i)
                probe[i] = coordinates[(long long)i * n / m];
            sort(probe.begin(), probe.begin() + m);
            if (unique(probe.begin(), probe.begin() + m) - probe.begin() >= min(12, m))
                result = support_detail::search(coordinates, low, high, bits, stop, min(256, n));
        }
    }
    if (result.optimal)
        return result;
    if (stop())
        return result.labels.empty() ? initial() : move(result);
    {
        vector<int> order;
        auto sites = sites_of(coordinates, order);
        auto angular = [&]() {
            if constexpr (!is_same_v<Axis, __int128>) {
                return sweep<Axis, Axis, Axis>(sites, order, low, high, stop, seed);
            } else {
                if (bits <= 31 && score_bits < 127)
                    return sweep<long long, long long, __int128>(sites, order, low, high, stop, seed);
                if (bits <= 63 && score_bits < 127)
                    return sweep<long long, __int128, __int128>(sites, order, low, high, stop, seed);
                if (bits <= 63 && score_bits < 255)
                    return sweep<long long, __int128, Medium>(sites, order, low, high, stop, seed);
                if (bits <= 64)
                    return sweep<__int128, Medium, Big>(sites, order, low, high, stop, seed);
                return sweep<Medium, Big, Big>(sites, order, low, high, stop, seed);
            }
        };
        auto next = angular();
        if (next.optimal || result.labels.empty())
            result = move(next);
        else {
            auto quality = [&](const PlanarTwoMeansResult& r) {
                using Exact = conditional_t<is_same_v<Axis, __int128>, Big, Axis>;
                array<Axis, 2> v{};
                for (int i = 0; i < n; ++i) {
                    int factor = r.labels[i] == 0 ? n - r.sizes[0] : -r.sizes[0];
                    v[0] += coordinates[i][0] * factor;
                    v[1] += coordinates[i][1] * factor;
                }
                return pair<Exact, long long>{Exact(v[0]) * v[0] + Exact(v[1]) * v[1],
                                              (long long)r.sizes[0] * r.sizes[1]};
            };
            auto [p, q] = quality(result);
            auto [u, v] = quality(next);
            if (u * q > p * v)
                result = move(next);
        }
    }
    return result;
}
template <class Point, class X, class Y, class Stop>
PlanarTwoMeansResult solve(const vector<Point>& points, array<ClusterSizeRange, 2> ranges, X x, Y y, Stop stop,
                           uint32_t seed) {
    using TX = remove_cvref_t<invoke_result_t<X&, const Point&>>;
    using TY = remove_cvref_t<invoke_result_t<Y&, const Point&>>;
    if (points.size() < 2 || points.size() > (size_t)numeric_limits<int>::max())
        throw invalid_argument("two means: invalid point count");
    int n = points.size();
    check_clustering_size_ranges(n, vector<ClusterSizeRange>(ranges.begin(), ranges.end()));
    int low = max(ranges[0].lower, n - ranges[1].upper), high = min(ranges[0].upper, n - ranges[1].lower);
    if constexpr (is_floating_point_v<TX> || is_floating_point_v<TY>) {
        return solve_dyadic(points, low, high, x, y, stop, seed,
                            [](const auto& coordinates, int l, int h, int bits, auto done, uint32_t q) {
                                return solve_lattice(coordinates, l, h, bits, done, q);
                            });
    } else {
        static_assert(is_integral_v<TX> && is_integral_v<TY> && sizeof(TX) <= 8 && sizeof(TY) <= 8);
        vector<array<__int128, 2>> coordinates(n);
        for (int i = 0; i < n; ++i)
            coordinates[i] = {__int128(x(points[i])), __int128(y(points[i]))};
        auto minimum = coordinates[0];
        for (auto p : coordinates)
            for (int a = 0; a < 2; ++a)
                minimum[a] = min(minimum[a], p[a]);
        uint64_t span = 0;
        for (auto& p : coordinates)
            for (int a = 0; a < 2; ++a) {
                p[a] -= minimum[a];
                span = max(span, (uint64_t)p[a]);
            }
        auto result = solve_lattice(coordinates, low, high, bit_width(span), stop, seed);
        array<array<__int128, 2>, 2> anchor{}, sum{};
        array<bool, 2> seen{};
        for (int i = 0; i < n; ++i) {
            int c = result.labels[i];
            if (!seen[c]) {
                anchor[c] = coordinates[i];
                seen[c] = true;
            }
            for (int a = 0; a < 2; ++a)
                sum[c][a] += coordinates[i][a] - anchor[c][a];
        }
        array<array<long double, 2>, 2> offset{};
        for (int c = 0; c < 2; ++c)
            for (int a = 0; a < 2; ++a) {
                offset[c][a] = (long double)sum[c][a] / result.sizes[c];
                result.centers[c][a] = (long double)(minimum[a] + anchor[c][a]) + offset[c][a];
            }
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a) {
                int c = result.labels[i];
                long double v = (long double)(coordinates[i][a] - anchor[c][a]) - offset[c][a];
                result.total_cost += v * v;
            }
        return result;
    }
}
}

/// @brief 平面の整数・2 進浮動小数座標を厳密に 2 組に分ける / 異なる座標 U 個で O(n log n + U² log(U+1)) 回の比較
template <class Point, class X, class Y>
PlanarTwoMeansResult kmeans_two_2d(const vector<Point>& points, array<ClusterSizeRange, 2> ranges, X x, Y y) {
    return planar_two_means_detail::solve(
        points, ranges, move(x), move(y), [] { return false; }, 23);
}

/// @brief 2 次元座標と個数条件から最適な 2 分割を返す
template <class Point>
PlanarTwoMeansResult kmeans_two_2d(const vector<Point>& points, array<ClusterSizeRange, 2> ranges) {
    return kmeans_two_2d(points, ranges, clustering_detail::Coordinate2D<0>{}, clustering_detail::Coordinate2D<1>{});
}

/// @brief 座標を取り出す関数を指定し、時間予算 [ms] 内で平面の 2 分割を改善する
template <class Point, class X, class Y>
PlanarTwoMeansResult kmeans_two_2d_timed(const vector<Point>& points, array<ClusterSizeRange, 2> ranges, X x, Y y,
                                         double ms, uint32_t seed = 23) {
    using Clock = chrono::steady_clock;
    auto start = Clock::now();
    if (!isfinite(ms) || ms < 0)
        throw invalid_argument("two means: invalid time limit");
    return planar_two_means_detail::solve(
        points, ranges, move(x), move(y),
        [&] { return chrono::duration<double, milli>(Clock::now() - start).count() >= ms; }, seed);
}

/// @brief 時間予算内に調べた平面の分割の最良解を返す / 全方位を完了したとき optimal が true
template <class Point>
PlanarTwoMeansResult kmeans_two_2d_timed(const vector<Point>& points, array<ClusterSizeRange, 2> ranges, double ms,
                                         uint32_t seed = 23) {
    return kmeans_two_2d_timed(points, ranges, clustering_detail::Coordinate2D<0>{},
                               clustering_detail::Coordinate2D<1>{}, ms, seed);
}

/// @brief 空でない 2 組への制約なしの最適分割を返す
template <class Point> PlanarTwoMeansResult kmeans_two_2d(const vector<Point>& points) {
    if (points.size() > (size_t)numeric_limits<int>::max())
        throw length_error("two means: too many points");
    int n = points.size();
    return kmeans_two_2d(points, array<ClusterSizeRange, 2>{{{1, n}, {1, n}}});
}
}
