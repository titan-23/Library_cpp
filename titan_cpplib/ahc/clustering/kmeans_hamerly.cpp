/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/kmeans_hamerly.cpp
#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>
#include "titan_cpplib/ahc/clustering/kmeans.cpp"
#include "titan_cpplib/ahc/clustering/detail/center_grid_2d.cpp"
#include "titan_cpplib/ahc/clustering/detail/center_box_tree.cpp"
using namespace std;
namespace titan23 {
namespace kmeans_detail {
template <class Distance, class Value>
Distance metric_value(Value value) {
    return (Distance)value;
}

// 距離関数の euclidean_metric が true の場合、ユークリッド距離を SIMD で求める
template <class MetricFn, class = void>
struct is_euclidean_metric : false_type {};
template <class MetricFn>
struct is_euclidean_metric<MetricFn, void_t<decltype(MetricFn::euclidean_metric)>> : bool_constant<MetricFn::euclidean_metric> {};

// 二乗距離が最小の中心とその二乗距離を返す
// 二乗距離が等しい場合は番号が最小の中心を返す
inline pair<int, double> nearest_squared(const double* point, const Columns& centers) {
    using S = Columns::S;
    auto best = S::set1(numeric_limits<double>::infinity());
    auto best_index = S::iset1(-1), index = S::iota();
    const auto step = S::iset1(S::LANES);
    auto update = [&](auto value) {
        const auto better = S::lt(value, best);
        best = S::select(better, value, best);
        best_index = S::iselect(better, index, best_index);
        index = S::iadd(index, step);
    };
    int offset = 0;
    // 同じ点の座標を 2 組の SIMD レーンで共有し、距離の加算を独立に進める。
    if (centers.d >= 4) {
        for (; offset <= centers.stride - 2 * S::LANES; offset += 2 * S::LANES) {
            auto first = S::set1(0), second = S::set1(0);
            for (int a = 0; a < centers.d; ++a) {
                const double* row = centers.data.data() + (size_t)a * centers.stride + offset;
                const auto coordinate = S::set1(point[a]);
                const auto x = S::sub(coordinate, S::loadu(row));
                const auto y = S::sub(coordinate, S::loadu(row + S::LANES));
                first = S::add(first, S::mul_rounded(x, x));
                second = S::add(second, S::mul_rounded(y, y));
            }
            update(first);
            update(second);
        }
    }
    for (; offset < centers.stride; offset += S::LANES) update(centers.squared(point, offset));
    const auto [value, j] = S::argmin(best, best_index);
    // どの中心との距離も +inf の場合は、逐次の探索と同じく番号 0 を返す
    if (j < 0) return {0, numeric_limits<double>::infinity()};
    return {(int)j, value};
}

template <int P, bool Weighted = false>
void nearest_squared_batch(const double* const (&points)[P], const Columns& centers, int (&chosen)[P],
                           double (&distances)[P], const double* weights = nullptr, const int* exclude = nullptr) {
    using S = Columns::S;
    typename S::Vec best[P], sum[P];
    typename S::IVec ids[P];
    auto index = S::iota();
    for (int t = 0; t < P; ++t) {
        best[t] = S::set1(numeric_limits<double>::infinity());
        ids[t] = S::iset1(-1);
    }
    for (int c = 0; c < centers.stride; c += S::LANES) {
        for (int t = 0; t < P; ++t)
            sum[t] = S::set1(0);
        for (int a = 0; a < centers.d; ++a) {
            auto v = S::loadu(centers.data.data() + (size_t)a * centers.stride + c);
            for (int t = 0; t < P; ++t) {
                auto dx = S::sub(S::set1(points[t][a]), v);
                sum[t] = S::add(sum[t], S::mul_rounded(dx, dx));
            }
        }
        for (int t = 0; t < P; ++t) {
            auto value = sum[t];
            if constexpr (Weighted) {
                value = S::mul_rounded(value, S::loadu(weights + c));
                value =
                    S::select(S::ieq(index, S::iset1(exclude[t])), S::set1(numeric_limits<double>::infinity()), value);
            }
            auto better = S::lt(value, best[t]);
            best[t] = S::select(better, value, best[t]);
            ids[t] = S::iselect(better, index, ids[t]);
        }
        index = S::iadd(index, S::iset1(S::LANES));
    }
    for (int t = 0; t < P; ++t) {
        auto [cost, id] = S::argmin(best[t], ids[t]);
        chosen[t] = id < 0 ? 0 : (int)id;
        distances[t] = cost;
    }
}

// nearest_two を距離 sqrt(二乗距離) で呼び出した場合と同じ結果を返す
inline void nearest_two_euclidean(const double* point, const Columns& centers, int start, double start_distance,
                                  int& best, double& best_distance, double& second_distance) {
    using S = Columns::S;
    constexpr int L = S::LANES;
    const double inf = numeric_limits<double>::infinity();
    auto first = S::set1(inf), second = S::set1(inf);
    auto index = S::iota(), id = S::iset1(-1);
    const auto excluded = S::iset1(start);
    for (int j = 0; j < centers.stride; j += L) {
        auto v = centers.squared(point, j);
        if (j <= start && start < j + L)
            v = S::select(S::ieq(index, excluded), S::set1(inf), v);
        auto wins = S::lt(v, first);
        second = S::select(wins, first, S::select(S::lt(v, second), v, second));
        first = S::select(wins, v, first);
        id = S::iselect(wins, index, id);
        index = S::iadd(index, S::iset1(L));
    }
    double f[L], s[L];
    typename S::Idx ids[L];
    S::storeu(f, first);
    S::storeu(s, second);
    S::istoreu(ids, id);
    double sq = inf, sq2 = inf;
    int winner = -1;
    for (int i = 0; i < L; ++i)
        if (ids[i] >= 0) {
            if (f[i] < sq || (f[i] == sq && ids[i] < winner)) {
                sq2 = sq;
                sq = f[i];
                winner = ids[i];
            } else
                sq2 = min(sq2, f[i]);
        }
    for (double v : s)
        sq2 = min(sq2, v);
    double nearest = sqrt(sq);
    if (nearest >= start_distance) {
        best = start;
        best_distance = start_distance;
        second_distance = nearest;
        return;
    }
    best = winner;
    best_distance = nearest;
    second_distance = min(start_distance, sqrt(sq2));
    if (best_distance == second_distance) {
        // 平方根を丸めると異なる二乗距離が同値になる場合もある。最小番号を優先する。
        for (int j = 0; j < winner; j += L) {
            S::storeu(f, centers.squared(point, j));
            for (int l = 0; l < min(L, winner - j); ++l)
                if (j + l != start && sqrt(f[l]) == nearest) {
                    best = j + l;
                    return;
                }
        }
    }
}

// nextafter(x, +inf) と同じ値を返す
// double の場合はビット列の加減算で求める
template <class Distance>
Distance next_up(Distance x) {
    if constexpr (is_same_v<Distance, double>) {
        if (!(x < numeric_limits<double>::infinity())) return x;
        if (x == 0) return numeric_limits<double>::denorm_min();
        const uint64_t bits = bit_cast<uint64_t>(x);
        return bit_cast<double>(x > 0 ? bits + 1 : bits - 1);
    } else {
        return nextafter(x, numeric_limits<Distance>::infinity());
    }
}

// x > 0 について nextafter(x, 0) と同じ値を返す
template <class Distance>
Distance next_down_positive(Distance x) {
    if constexpr (is_same_v<Distance, double>) return bit_cast<double>(bit_cast<uint64_t>(x) - 1);
    else return nextafter(x, Distance(0));
}

// 中心が movement だけ移動した後の上界と下界を返す
// 丸め誤差を考慮して 1 ulp 広げる
template <class Distance>
Distance upper_after_move(Distance value, Distance movement) {
    if (movement == 0) return value;
    return next_up(value + movement);
}

template <class Distance>
Distance lower_after_move(Distance value, Distance movement) {
    if (movement == 0) return value;
    if (value <= movement) return 0;
    return next_down_positive(value - movement);
}

// centers[start] との距離を既知として、最も近い中心と 2 番目に小さい距離を求める
// 距離が等しい場合は start、番号の小さい中心の順に優先する
template <class Distance, class Point, class Center, class MetricFn>
void nearest_two(const Point& point, const vector<Center>& centers, int start, Distance start_distance,
                 int& best, Distance& best_distance, Distance& second_distance, MetricFn& metric) {
    best = start;
    best_distance = start_distance;
    second_distance = numeric_limits<Distance>::infinity();
    for (int j = 0; j < (int)centers.size(); ++j) {
        if (j == start) continue;
        Distance candidate = metric_value<Distance>(metric(point, centers[j]));
        if (candidate < best_distance) {
            second_distance = best_distance;
            best_distance = candidate;
            best = j;
        } else if (candidate < second_distance) {
            second_distance = candidate;
        }
    }
}

// 距離がユークリッド距離の場合は SIMD で、それ以外の場合は nearest_two で、最も近い中心と 2 番目に近い中心を求める
template <class Distance, class Point, class Center, class MetricFn>
class NearestTwo {
    static constexpr bool EUCLIDEAN = is_euclidean_metric<MetricFn>::value && is_same_v<Distance, double>;
    const vector<Center>& centers;
    MetricFn& metric;
    Columns columns;
    CenterGrid2D spatial;
    CenterBoxTree indexed_tree;
    bool use_tree = false;
    bool indexed = false;
    vector<double> point_buffer;

public:
    NearestTwo(const vector<Center>& centers, MetricFn& metric) : centers(centers), metric(metric) {
        if constexpr (EUCLIDEAN) {
            indexed = centers[0].size() == 2 && centers.size() >= 96;
            use_tree = (centers[0].size() == 3 || centers[0].size() == 4) &&
                       centers.size() >= (Columns::S::LANES >= 4 ? 512u : 256u);
            if (use_tree)
                indexed_tree.assign(centers);
            else if (indexed)
                spatial.assign(centers);
            else
                columns.assign(centers);
        }
    }

    bool separation(vector<Distance>& separation) {
        if constexpr (EUCLIDEAN)
            if (use_tree) {
                separation.resize(centers.size());
                for (int c = 0; c < (int)centers.size(); ++c) {
                    double r =
                        indexed_tree.separation(point_coordinates(centers[c], centers[0].size(), point_buffer), c) * .5;
                    separation[c] =
                        r > 0 && isfinite(r)
                            ? next_down_positive(r * (1 - 16 * centers[0].size() * numeric_limits<double>::epsilon()))
                            : r;
                }
                return true;
            }
        if constexpr (EUCLIDEAN)
            if (indexed) {
                separation.resize(centers.size());
                for (int c = 0; c < (int)centers.size(); ++c) {
                    double v = spatial.nearest_other_distance(double(centers[c][0]), double(centers[c][1]), c,
                                                              [&](int j) { return metric(centers[c], centers[j]); });
                    v *= 0.5;
                    separation[c] = v > 0 && isfinite(v) ? next_down_positive(v) : v;
                }
                return true;
            }
        return false;
    }

    void operator()(const Point& point, int start, Distance start_distance, int& best, Distance& best_distance, Distance& second_distance) {
        if constexpr (EUCLIDEAN) {
            const double* coords = point_coordinates(point, centers[0].size(), point_buffer);
            if (use_tree &&
                indexed_tree.nearest_two(coords, start, start_distance, best, best_distance, second_distance))
                return;
            if (indexed && spatial.nearest_two(coords, start, start_distance, best, best_distance, second_distance))
                return;
            if (columns.k == 0)
                columns.assign(centers);
            nearest_two_euclidean(coords, columns, start, start_distance, best, best_distance, second_distance);
        } else {
            nearest_two(point, centers, start, start_distance, best, best_distance, second_distance, metric);
        }
    }
};

template <class Distance, class Point, class Center, class MetricFn>
void assign_all_metric(const vector<Point>& points, const vector<Center>& centers, vector<int>& labels,
                       vector<int>& counts, vector<Distance>& upper, vector<Distance>& lower, MetricFn& metric) {
    int n = points.size(), cluster_count = centers.size();
    counts.assign(cluster_count, 0);
    upper.resize(n);
    lower.resize(n);
    NearestTwo<Distance, Point, Center, MetricFn> nearest(centers, metric);
    for (int i = 0; i < n; ++i) {
        int initial = labels[i] == -1 ? 0 : labels[i];
        int best;
        Distance best_distance, second_distance;
        nearest(points[i], initial, metric_value<Distance>(metric(points[i], centers[initial])), best, best_distance, second_distance);
        labels[i] = best;
        ++counts[best];
        upper[i] = best_distance;
        lower[i] = second_distance;
    }
}

// separation[j] は、中心 j から他の中心までの距離の最小値の半分を 1 ulp 小さくした値である
template <class Distance, class Center, class MetricFn>
void calculate_separation(const vector<Center>& centers, vector<Distance>& separation, MetricFn& metric) {
    int cluster_count = centers.size();
    separation.assign(cluster_count, numeric_limits<Distance>::infinity());
    for (int i = 0; i < cluster_count; ++i) for (int j = i + 1; j < cluster_count; ++j) {
        Distance distance = metric_value<Distance>(metric(centers[i], centers[j]));
        if (distance < separation[i]) separation[i] = distance;
        if (distance < separation[j]) separation[j] = distance;
    }
    for (Distance& value : separation) {
        value *= Distance(0.5);
        if (value > 0 && value < numeric_limits<Distance>::infinity()) value = next_down_positive(value);
    }
}

// 上界が max(下界, separation) 以下の点は、最近傍の探索を省略する
template <class Distance, class Point, class Center, class MetricFn>
bool assign_hamerly(const vector<Point>& points, const vector<Center>& centers, vector<int>& labels,
                    vector<int>& counts, vector<Distance>& upper, vector<Distance>& lower,
                    vector<Distance>& separation, MetricFn& metric) {
    int n = points.size();
    NearestTwo<Distance, Point, Center, MetricFn> nearest(centers, metric);
    if (!nearest.separation(separation))
        calculate_separation<Distance>(centers, separation, metric);
    bool changed = false;
    for (int i = 0; i < n; ++i) {
        int assigned = labels[i];
        Distance boundary = max(lower[i], separation[assigned]);
        if (upper[i] <= boundary) continue;
        upper[i] = metric_value<Distance>(metric(points[i], centers[assigned]));
        if (upper[i] <= boundary) continue;
        int best;
        Distance best_distance, second_distance;
        nearest(points[i], assigned, upper[i], best, best_distance, second_distance);
        upper[i] = best_distance;
        lower[i] = second_distance;
        if (best != assigned) {
            labels[i] = best;
            --counts[assigned];
            ++counts[best];
            changed = true;
        }
    }
    return changed;
}

// 中心の移動量で上界と下界を更新する
// 空のクラスタを修復した場合は上界を求め直し、下界を 0 にする
template <class Distance, class Point, class Center, class MetricFn>
void update_hamerly_bounds(const vector<Point>& points, const vector<int>& labels, const vector<Center>& old_centers, const vector<Center>& new_centers, vector<Distance>& upper, vector<Distance>& lower, vector<Distance>& movement, bool repaired, MetricFn& metric) {
    int cluster_count = old_centers.size();
    if (repaired) {
        for (int i = 0; i < (int)points.size(); ++i) {
            upper[i] = metric_value<Distance>(metric(points[i], new_centers[labels[i]]));
            lower[i] = 0;
        }
        return;
    }
    movement.resize(cluster_count);
    for (int j = 0; j < cluster_count; ++j) movement[j] = metric_value<Distance>(metric(old_centers[j], new_centers[j]));
    Distance largest = 0, second_largest = 0;
    int largest_index = -1;
    for (int j = 0; j < cluster_count; ++j) {
        if (largest < movement[j]) {
            second_largest = largest;
            largest = movement[j];
            largest_index = j;
        } else if (second_largest < movement[j]) {
            second_largest = movement[j];
        }
    }
    for (int i = 0; i < (int)points.size(); ++i) {
        int assigned = labels[i];
        upper[i] = upper_after_move(upper[i], movement[assigned]);
        Distance other_move = assigned == largest_index ? second_largest : largest;
        lower[i] = lower_after_move(lower[i], other_move);
    }
}

template <class Point, class Center, class CostFn, class MetricFn, class CenterFn, class Stop = NeverStop>
auto run_hamerly(const vector<Point>& points, vector<Center> centers, CostFn& cost, MetricFn& metric, CenterFn& center_of, int max_iterations, Stop stop = {}) {
    using Cost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    using PointDistance = remove_cvref_t<invoke_result_t<MetricFn&, const Point&, const Center&>>;
    using CenterDistance = remove_cvref_t<invoke_result_t<MetricFn&, const Center&, const Center&>>;
    using RawDistance = common_type_t<PointDistance, CenterDistance>;
    using Distance = conditional_t<is_integral_v<RawDistance>, long double, common_type_t<RawDistance, double>>;
    check_lloyd_input(points.size(), centers.size(), max_iterations);
    int n = points.size(), cluster_count = centers.size();
    vector<int> labels(n, -1), counts, offsets, members, cursor;
    vector<Distance> upper, lower, separation, movement;
    vector<Cost> assigned_cost;
    vector<Center> new_centers;
    new_centers.reserve(cluster_count);
    int iterations = 0;
    bool converged = false, first = true;
    while (iterations < max_iterations && (first || !stop())) {
        bool changed = true;
        if (first) assign_all_metric<Distance>(points, centers, labels, counts, upper, lower, metric);
        else {
            changed = assign_hamerly<Distance>(points, centers, labels, counts, upper, lower, separation, metric);
        }
        bool has_empty = find(counts.begin(), counts.end(), 0) != counts.end();
        bool repaired = false;
        if (has_empty) {
            assigned_cost.clear();
            assigned_cost.reserve(n);
            for (int i = 0; i < n; ++i) assigned_cost.emplace_back(cost(points[i], centers[labels[i]]));
            repaired = repair_empty_clusters(labels, counts, assigned_cost);
        }
        if (!first && !changed && !repaired) {
            converged = true;
            break;
        }
        update_centers<Point, Center>(points, labels, counts, offsets, members, cursor, new_centers, center_of);
        update_hamerly_bounds<Distance>(points, labels, centers, new_centers, upper, lower, movement, repaired, metric);
        centers.swap(new_centers);
        ++iterations;
        first = false;
    }
    Cost total_cost = calculate_total_cost(points, labels, centers, cost);
    return KMeansResult<Center, Cost>{move(labels), move(centers), move(counts), move(total_cost), iterations, converged};
}
}

/// @brief 中心 initial_centers から Hamerly 法で k-means を行う
/// 割り当ては metric で決定し、cost は total_cost の計算と空のクラスタの修復に使用する / metric は三角不等式を満たすこと
template <class Point, class Center, class CostFn, class MetricFn, class CenterFn>
auto kmeans_hamerly_from_centers(const vector<Point>& points, const vector<Center>& initial_centers, CostFn cost, MetricFn metric, CenterFn center_of, int max_iterations = 100) {
    return kmeans_detail::run_hamerly(points, initial_centers, cost, metric, center_of, max_iterations);
}

/// @brief K-means++ で初期化し、Hamerly 法で k-means を行う
template <class Point, class CostFn, class MetricFn, class CenterFn>
auto kmeans_hamerly(const vector<Point>& points, int cluster_count, CostFn cost, MetricFn metric, CenterFn center_of, KMeansOptions options = {}) {
    using Center = remove_cvref_t<invoke_result_t<CenterFn&, const vector<Point>&, span<const int>>>;
    kmeans_detail::check_lloyd_input(points.size(), cluster_count, options.max_iterations);
    vector<Center> centers = kmeans_detail::initialize_kmeans_pp<Point, Center>(points, cluster_count, cost, center_of, options.seed);
    return kmeans_detail::run_hamerly(points, move(centers), cost, metric, center_of, options.max_iterations);
}

/// @brief シードを変更して kmeans_hamerly を trials 回行い、total_cost が最小の結果を返す
template <class Point, class CostFn, class MetricFn, class CenterFn>
auto kmeans_hamerly_best_of(const vector<Point>& points, int cluster_count, int trials, CostFn cost, MetricFn metric, CenterFn center_of, KMeansOptions options = {}) {
    return kmeans_detail::run_best_of("kmeans_hamerly_best_of", trials, options, [&](const KMeansOptions& current) {
        return kmeans_hamerly(points, cluster_count, cost, metric, center_of, current);
    });
}
}
