/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/kmeans.cpp
#pragma once
#include <algorithm>
#include <cstddef>
#include <concepts>
#include <ranges>
#include <cstdint>
#include <limits>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "titan_cpplib/alg/random.cpp"
#include "titan_cpplib/ahc/clustering/detail/kmeans_seeding.cpp"
#include "titan_cpplib/others/simd_int.cpp"
using namespace std;
namespace titan23 {
/// @brief kmeans 系の関数の設定 / max_iterations は反復の上限、seed は K-means++ の乱数のシード
struct KMeansOptions {
    int max_iterations = 100;
    uint32_t seed = 0;
};

/// @brief kmeans 系の関数の結果
template <class Center, class Cost>
struct KMeansResult {
    vector<int> labels;
    vector<Center> centers;
    vector<int> cluster_sizes;
    Cost total_cost;
    int iterations;
    bool converged;
};

namespace kmeans_detail {
inline void check_lloyd_input(size_t point_count, size_t cluster_count, int max_iterations) {
    if (point_count <= 0) throw invalid_argument("kmeans: points must not be empty");
    if (cluster_count <= 0 || cluster_count > point_count) throw invalid_argument("kmeans: cluster_count must be in [1, points.size()]");
    if (point_count > (size_t)numeric_limits<int>::max()) throw invalid_argument("kmeans: points.size() must fit in int");
    if (max_iterations <= 0) throw invalid_argument("kmeans: max_iterations must be positive");
}

inline double random_unit(Random& random) {
    return (double)(random.rand_u64() >> 11) / 9007199254740992.0;
}

// コスト関数の euclidean_squared が true の場合、二乗ユークリッド距離を SIMD で求める
template <class CostFn, class = void>
struct is_euclidean_squared : false_type {};
template <class CostFn>
struct is_euclidean_squared<CostFn, void_t<decltype(CostFn::euclidean_squared)>> : bool_constant<CostFn::euclidean_squared> {};

// 点や中心を軸ごとに並べた表
// 末尾のパディングの座標は +inf で、距離も +inf になる
class Columns {
public:
    using S = SimdVec<double>;
    int k = 0, d = 0, stride = 0;
    vector<double> data;

    template <class Item, class Index = identity> void assign(const vector<Item>& items, Index source = {}) {
        k = items.size();
        d = items[0].size();
        const size_t padded = (items.size() + S::LANES - 1) / S::LANES * S::LANES;
        if (padded > (size_t)numeric_limits<int>::max() || items[0].size() > data.max_size() / padded)
            throw length_error("kmeans: SIMD coordinate table too large");
        stride = (int)padded;
        data.assign((size_t)d * stride, numeric_limits<double>::infinity());
        for (int j = 0; j < k; ++j) {
            const auto& item = items[source(j)];
            for (int a = 0; a < d; ++a)
                data[(size_t)a * stride + j] = double(item[a]);
        }
    }

    // 要素 j, ..., j + LANES - 1 との二乗距離を返す
    // 軸の順に加算するため、逐次の計算と同じ値になる
    typename S::Vec squared(const double* point, int j) const {
        if (d == 2) {
            const auto dx = S::sub(S::set1(point[0]), S::loadu(data.data() + j));
            const auto dy = S::sub(S::set1(point[1]), S::loadu(data.data() + stride + j));
            return S::add(S::mul_rounded(dx, dx), S::mul_rounded(dy, dy));
        }
        auto acc = S::set1(0);
        for (int a = 0; a < d; ++a) {
            const auto diff = S::sub(S::set1(point[a]), S::loadu(data.data() + (size_t)a * stride + j));
            acc = S::add(acc, S::mul_rounded(diff, diff));
        }
        return acc;
    }
};

template <class Point>
const double* point_coordinates(const Point& point, int d, vector<double>& buffer) {
    if constexpr (ranges::contiguous_range<const Point> &&
                  requires { { ranges::data(point) } -> convertible_to<const double*>; }) {
        return ranges::data(point);
    } else {
        buffer.resize(d);
        for (int a = 0; a < d; ++a) buffer[a] = double(point[a]);
        return buffer.data();
    }
}

// クラスタ j の点の番号を members[offsets[j] .. offsets[j + 1]) に番号の昇順で格納する
inline void build_members(const vector<int>& labels, const vector<int>& counts, vector<int>& offsets, vector<int>& members, vector<int>& cursor) {
    int n = labels.size(), cluster_count = counts.size();
    offsets.resize((size_t)cluster_count + 1);
    offsets[0] = 0;
    for (int j = 0; j < cluster_count; ++j) offsets[j + 1] = offsets[j] + counts[j];
    cursor.resize(cluster_count);
    copy(offsets.begin(), offsets.end() - 1, cursor.begin());
    members.resize(n);
    for (int i = 0; i < n; ++i) members[cursor[labels[i]]++] = i;
}

// 空のクラスタに、2 点以上のクラスタの点のうちコストが最大の点を移動する
template <class Cost>
bool repair_empty_clusters(vector<int>& labels, vector<int>& counts, const vector<Cost>& assigned_cost) {
    const int k = counts.size();
    int empties = count(counts.begin(), counts.end(), 0);
    if (empties == 0) return false;
    auto earlier = [&](int i, int j) {
        if (assigned_cost[j] < assigned_cost[i]) return true;
        if (assigned_cost[i] < assigned_cost[j]) return false;
        return i < j;
    };
    // 各組で最後まで残る 1 点を予約すれば、それ以外の点を全体の優先順で取り出せる。
    vector<int> donors;
    if (empties >= 4) {
        vector<int> reserved(k, -1);
        for (int i = 0; i < (int)labels.size(); ++i) {
            int& last = reserved[labels[i]];
            if (last == -1 || earlier(last, i)) last = i;
        }
        donors.reserve(labels.size() - k + empties);
        for (int i = 0; i < (int)labels.size(); ++i) if (reserved[labels[i]] != i) donors.push_back(i);
        if ((int)donors.size() < empties) throw logic_error("kmeans: empty cluster cannot be repaired");
        if (empties < (int)donors.size()) nth_element(donors.begin(), donors.begin() + empties, donors.end(), earlier);
        sort(donors.begin(), donors.begin() + empties, earlier);
    }
    int next = 0;
    for (int empty = 0; empty < k; ++empty) if (counts[empty] == 0) {
        int selected = -1;
        if (!donors.empty()) selected = donors[next++];
        else {
            for (int i = 0; i < (int)labels.size(); ++i) if (counts[labels[i]] > 1) {
                if (selected == -1 || assigned_cost[selected] < assigned_cost[i]) selected = i;
            }
            if (selected == -1) throw logic_error("kmeans: empty cluster cannot be repaired");
        }
        --counts[labels[selected]];
        labels[selected] = empty;
        ++counts[empty];
    }
    return true;
}

template <class Point, class Center, class CostFn>
auto calculate_total_cost(const vector<Point>& points, const vector<int>& labels, const vector<Center>& centers, CostFn& cost) {
    using Cost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    Cost total = Cost(0);
    for (int i = 0; i < (int)points.size(); ++i) total += cost(points[i], centers[labels[i]]);
    return total;
}

template <class Point, class Center, class CenterFn>
void calculate_centers(const vector<Point>& points, int cluster_count, const vector<int>& offsets, const vector<int>& members, vector<Center>& centers, CenterFn& center_of) {
    centers.clear();
    centers.reserve(cluster_count);
    for (int j = 0; j < cluster_count; ++j) {
        span<const int> cluster_members(members.data() + offsets[j], offsets[j + 1] - offsets[j]);
        centers.emplace_back(center_of(points, cluster_members));
    }
}

// 中心の関数の mean_center が true の場合、点を番号の順に 1 回だけ参照して平均を求める
template <class CenterFn, class = void>
struct is_mean_center : false_type {};
template <class CenterFn>
struct is_mean_center<CenterFn, void_t<decltype(CenterFn::mean_center)>> : bool_constant<CenterFn::mean_center> {};

// 各クラスタの和を点の番号の昇順に加算するため、members を番号順に加算して求めた平均と同じ値になる
template <class Point>
void calculate_mean_centers(const vector<Point>& points, const vector<int>& labels, const vector<int>& counts, vector<vector<double>>& centers) {
    const size_t d = points[0].size();
    centers.resize(counts.size());
    for (auto& center : centers) center.assign(d, 0.0);
    for (size_t i = 0; i < points.size(); ++i) {
        double* center = centers[labels[i]].data();
        for (size_t axis = 0; axis < d; ++axis) center[axis] += double(points[i][axis]);
    }
    for (size_t j = 0; j < centers.size(); ++j) {
        for (double& value : centers[j]) value /= (size_t)counts[j];
    }
}

// 所属から中心を求め直す
template <class Point, class Center, class CenterFn>
void update_centers(const vector<Point>& points, const vector<int>& labels, const vector<int>& counts, vector<int>& offsets, vector<int>& members, vector<int>& cursor, vector<Center>& centers, CenterFn& center_of) {
    if constexpr (is_mean_center<CenterFn>::value && is_same_v<Center, vector<double>>) {
        calculate_mean_centers(points, labels, counts, centers);
    } else {
        build_members(labels, counts, offsets, members, cursor);
        calculate_centers<Point, Center>(points, counts.size(), offsets, members, centers, center_of);
    }
}

// 各点をコストが最小の中心に割り当てる
// コストが等しい場合は前のラベル、番号の小さい中心の順に優先する
template <class Point, class Center, class CostFn>
void assign_nearest(const vector<Point>& points, const vector<Center>& centers, const vector<int>& old_labels, vector<int>& new_labels, vector<int>& counts, vector<remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>>& assigned_cost, CostFn& cost) {
    using Cost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    int n = points.size(), cluster_count = centers.size();
    new_labels.resize(n);
    counts.assign(cluster_count, 0);
    assigned_cost.clear();
    assigned_cost.reserve(n);
    for (int i = 0; i < n; ++i) {
        int initial = old_labels[i] == -1 ? 0 : old_labels[i];
        int best = initial;
        Cost best_cost = cost(points[i], centers[best]);
        for (int j = 0; j < cluster_count; ++j) {
            if (j == initial) continue;
            Cost candidate = cost(points[i], centers[j]);
            if (candidate < best_cost) {
                best = j;
                best_cost = move(candidate);
            }
        }
        new_labels[i] = best;
        ++counts[best];
        assigned_cost.emplace_back(move(best_cost));
    }
}

template <class Point, class Center, class CostFn, class CenterFn>
auto run_lloyd(const vector<Point>& points, vector<Center> centers, CostFn& cost, CenterFn& center_of, int max_iterations) {
    using Cost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    check_lloyd_input(points.size(), centers.size(), max_iterations);
    int n = points.size(), cluster_count = centers.size();
    vector<int> labels(n, -1), new_labels(n), counts, offsets, members, cursor;
    vector<Cost> assigned_cost;
    vector<Center> new_centers;
    new_centers.reserve(cluster_count);
    int iterations = 0;
    bool converged = false;
    while (iterations < max_iterations) {
        assign_nearest(points, centers, labels, new_labels, counts, assigned_cost, cost);
        bool repaired = repair_empty_clusters(new_labels, counts, assigned_cost);
        bool changed = new_labels != labels;
        labels.swap(new_labels);
        if (!changed && !repaired) {
            converged = true;
            break;
        }
        update_centers<Point, Center>(points, labels, counts, offsets, members, cursor, new_centers, center_of);
        centers.swap(new_centers);
        ++iterations;
    }
    Cost total_cost = calculate_total_cost(points, labels, centers, cost);
    return KMeansResult<Center, Cost>{move(labels), move(centers), move(counts), move(total_cost), iterations, converged};
}

struct NeverStop {
    constexpr bool operator()() const { return false; }
};

// 同じ中心と複数点の距離をまとめて計算し、最近距離と D² の区間和を同じ走査で更新する。
template <class Point, class CenterFn, class Stop>
vector<vector<double>> seed_dense(const vector<Point>& points, int k, CenterFn& center_of, uint32_t seed, Stop stop,
                                  int trials, int sample_size) {
    using S = Columns::S;
    constexpr int block = 128, unroll = 4, lanes = S::LANES;
    int n = points.size();
    Columns coordinates;
    coordinates.assign(points);
    int chunks = (n - 1) / block + 1;
    vector<double> weights(coordinates.stride, numeric_limits<double>::infinity());
    vector<long double> sums(chunks);
    vector<unsigned char> selected(n);
    vector<vector<double>> centers;
    centers.reserve(k);
    Random random(seed);
    int chosen = random.randrange(n);
    for (int s = 0; s < k; ++s) {
        if (stop())
            return {};
        selected[chosen] = 1;
        weights[chosen] = 0;
        centers.push_back(center_of(points, span<const int>(&chosen, 1)));
        if (s + 1 == k)
            break;
        const auto& center = centers.back();
        long double total = 0;
        for (int chunk = 0; chunk < chunks; ++chunk) {
            if ((chunk & 31) == 0 && stop())
                return {};
            int begin = chunk * block, end = begin + min(block, n - begin), j = begin;
            auto vsum = S::set1(0);
            for (; j <= end - unroll * lanes; j += unroll * lanes) {
                typename S::Vec acc[unroll];
                for (auto& a : acc)
                    a = S::set1(0);
                for (int axis = 0; axis < coordinates.d; ++axis) {
                    const double* row = coordinates.data.data() + (size_t)axis * coordinates.stride + j;
                    auto v = S::set1(center[axis]);
                    for (int u = 0; u < unroll; ++u) {
                        auto dx = S::sub(S::loadu(row + u * lanes), v);
                        acc[u] = S::add(acc[u], S::mul_rounded(dx, dx));
                    }
                }
                for (int u = 0; u < unroll; ++u) {
                    double* w = weights.data() + j + u * lanes;
                    auto previous = S::loadu(w);
                    auto value = S::select(S::lt(acc[u], previous), acc[u], previous);
                    S::storeu(w, value);
                    vsum = S::add(vsum, value);
                }
            }
            for (; j <= end - lanes; j += lanes) {
                auto v = coordinates.squared(center.data(), j), previous = S::loadu(weights.data() + j);
                v = S::select(S::lt(v, previous), v, previous);
                S::storeu(weights.data() + j, v);
                vsum = S::add(vsum, v);
            }
            double partial[lanes];
            S::storeu(partial, vsum);
            long double weight = accumulate(partial, partial + lanes, 0.0L);
            if (j < end) {
                auto v = coordinates.squared(center.data(), j), previous = S::loadu(weights.data() + j);
                S::storeu(weights.data() + j, S::select(S::lt(v, previous), v, previous));
                for (; j < end; ++j)
                    weight += weights[j];
            }
            if (!isfinite(weight))
                weight = accumulate(weights.begin() + begin, weights.begin() + end, 0.0L);
            sums[chunk] = weight;
            total += weight;
        }
        long double divisor = 1;
        if (!isfinite(total)) {
            divisor = *max_element(weights.begin(), weights.begin() + n);
            if (!isfinite(divisor))
                throw overflow_error("K-means++: nonfinite weight");
            fill(sums.begin(), sums.end(), 0);
            for (int i = 0; i < n; ++i)
                sums[i / block] += weights[i] / divisor;
            total = accumulate(sums.begin(), sums.end(), 0.0L);
        }
        if (total == 0) {
            int count = centers.size();
            if (!draw_zero_weight_points(selected, n - count, k - count, random, stop, [&](int id) {
                    centers.push_back(center_of(points, span<const int>(&id, 1)));
                }))
                return {};
            break;
        }
        vector<long double> cdf;
        if (trials > 1) {
            cdf.resize(chunks);
            partial_sum(sums.begin(), sums.end(), cdf.begin());
        }
        auto draw = [&] {
            long double target = random_unit(random) * total;
            int candidate = 0;
            if (!cdf.empty()) {
                auto it = upper_bound(cdf.begin(), cdf.end(), target);
                candidate = it == cdf.end() ? chunks - 1 : int(it - cdf.begin());
                while (candidate && sums[candidate] == 0)
                    --candidate;
                if (candidate)
                    target -= cdf[candidate - 1];
            } else {
                candidate = -1;
                bool found = false;
                for (int c = 0; c < chunks; ++c)
                    if (sums[c] > 0) {
                        candidate = c;
                        if (target < sums[c]) {
                            found = true;
                            break;
                        }
                        target -= sums[c];
                    }
                if (!found)
                    target = sums[candidate];
            }
            int begin = candidate * block, end = begin + min(block, n - begin);
            int chosen = -1;
            for (int i = begin; i < end; ++i)
                if (weights[i] > 0) {
                    chosen = i;
                    long double w = divisor == 1 ? weights[i] : weights[i] / divisor;
                    if (target < w)
                        break;
                    target -= w;
                }
            if (chosen < 0)
                throw logic_error("K-means++: empty sampling interval");
            return chosen;
        };
        chosen = greedy_candidate(points, weights, draw, trials, sample_size, stop);
        if (chosen < 0)
            return {};
    }
    return centers;
}

// K-means++ で初期の中心を選ぶ。中断時は空の列を返す。
template <class Point, class Center, class CostFn, class CenterFn, class Stop = NeverStop>
vector<Center> initialize_kmeans_pp(const vector<Point>& points, int cluster_count, CostFn& cost, CenterFn& center_of,
                                    uint32_t seed, Stop stop = {}, int trials = 1, int sample_size = 96) {
    using RawCost = remove_cvref_t<invoke_result_t<CostFn&, const Point&, const Center&>>;
    using Weight = conditional_t<is_integral_v<RawCost>, long double, common_type_t<RawCost, double>>;
    check_lloyd_input(points.size(), cluster_count, 1);
    // 二乗ユークリッド距離が指定された場合は D² の更新と重み付き抽出を専用の実装で行う。
    constexpr bool EUCLIDEAN = is_euclidean_squared<CostFn>::value && is_same_v<Center, vector<double>> && is_same_v<Weight, double>;
    if constexpr (EUCLIDEAN && is_mean_center<CenterFn>::value) {
        if (points[0].size() == 2 && cluster_count >= 64)
            return seed_2d(points, cluster_count, seed, stop, trials, sample_size);
    }
    if constexpr (EUCLIDEAN)
        return seed_dense(points, cluster_count, center_of, seed, stop, trials, sample_size);
    int n = points.size();
    Random random(seed);
    vector<unsigned char> selected(n);
    vector<Weight> minimum_cost(n, numeric_limits<Weight>::infinity());
    vector<Center> centers;
    centers.reserve(cluster_count);
    int chosen = random.randrange(n);
    selected[chosen] = true;
    centers.emplace_back(center_of(points, span<const int>(&chosen, 1)));
    while ((int)centers.size() < cluster_count) {
        if (stop()) return {};
        const Center& newest = centers.back();
        // total は未選択の点の minimum_cost / maximum の総和
        // maximum が増加した場合は total に比を掛けて縮小する
        Weight maximum = 0, total = 0;

        for (int i = 0; i < n; ++i) {
            if (selected[i])
                continue;
            Weight value = (Weight)cost(points[i], newest);
            if (value < minimum_cost[i])
                minimum_cost[i] = value;
            if (maximum < minimum_cost[i]) {
                total = maximum == 0 ? 1 : total * (maximum / minimum_cost[i]) + 1;
                maximum = minimum_cost[i];
            } else if (maximum > 0) {
                total += minimum_cost[i] / maximum;
            }
        }
        if (maximum == 0) {
            int rank = random.randrange(n - (int)centers.size());
            chosen = -1;
            for (int i = 0; i < n; ++i) {
                if (selected[i]) continue;
                if (rank-- == 0) {
                    chosen = i;
                    break;
                }
            }
        } else {
            Weight target = (Weight)random_unit(random) * total;
            Weight sum = 0;
            chosen = -1;

            for (int i = 0; i < n; ++i) {
                if (selected[i])
                    continue;
                sum += minimum_cost[i] / maximum;
                if (target < sum) {
                    chosen = i;
                    break;
                }
            }
            if (chosen == -1) for (int i = n - 1; i >= 0; --i) if (!selected[i] && minimum_cost[i] > 0) {
                chosen = i;
                break;
            }
        }
        if (chosen == -1) throw logic_error("kmeans: initial center selection failed");
        selected[chosen] = true;
        centers.emplace_back(center_of(points, span<const int>(&chosen, 1)));
    }
    return centers;
}

// シードを options.seed, options.seed + 1, ... として run を trials 回呼び出し、total_cost が最小の結果のうち最初のものを返す
template <class Options, class RunFn>
auto run_best_of(const char* name, int trials, const Options& options, RunFn run) {
    if (trials <= 0) throw invalid_argument(string(name) + ": trials must be positive");
    auto best = run(options);
    for (int trial = 1; trial < trials; ++trial) {
        Options current = options;
        current.seed = options.seed + uint32_t(trial);
        auto result = run(current);
        if (result.total_cost < best.total_cost) best = move(result);
    }
    return best;
}
}

/// @brief 中心 initial_centers から Lloyd 法で k-means を行う / 1 反復で cost を nk 回呼び出す
/// cost(point, center) は割り当てのコストを返し、center_of(points, members) は members の中心を返す
template <class Point, class Center, class CostFn, class CenterFn>
auto kmeans_from_centers(const vector<Point>& points, const vector<Center>& initial_centers, CostFn cost, CenterFn center_of, int max_iterations = 100) {
    return kmeans_detail::run_lloyd(points, initial_centers, cost, center_of, max_iterations);
}

/// @brief K-means++ で初期化し、Lloyd 法で k-means を行う / 1 反復で cost を nk 回呼び出す
template <class Point, class CostFn, class CenterFn>
auto kmeans(const vector<Point>& points, int cluster_count, CostFn cost, CenterFn center_of, KMeansOptions options = {}) {
    using Center = remove_cvref_t<invoke_result_t<CenterFn&, const vector<Point>&, span<const int>>>;
    kmeans_detail::check_lloyd_input(points.size(), cluster_count, options.max_iterations);
    vector<Center> centers = kmeans_detail::initialize_kmeans_pp<Point, Center>(points, cluster_count, cost, center_of, options.seed);
    return kmeans_detail::run_lloyd(points, move(centers), cost, center_of, options.max_iterations);
}

/// @brief シードを変更して kmeans を trials 回行い、total_cost が最小の結果を返す
template <class Point, class CostFn, class CenterFn>
auto kmeans_best_of(const vector<Point>& points, int cluster_count, int trials, CostFn cost, CenterFn center_of, KMeansOptions options = {}) {
    return kmeans_detail::run_best_of("kmeans_best_of", trials, options, [&](const KMeansOptions& current) {
        return kmeans(points, cluster_count, cost, center_of, current);
    });
}
}
