/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/emeans.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <numeric>
#include <queue>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
#include "titan_cpplib/ahc/clustering/detail/translated_points.cpp"
using namespace std;
namespace titan23 {
/// @brief emeans の設定 / 既定値は原論文と異なり、K-means++ で初期化し、最後に Hamerly 法を行う
/// 参考: https://arxiv.org/abs/2611.09501
struct EMeansOptions {
    int epochs = 3;
    int batch_size = 0;               // 0 なら n, k, 次元, epochs から決定する
    double alpha0 = 0;               // 0 なら n, k, バッチの点数, epochs から決定する
    double revival_threshold = -1;   // -1 なら d <= 2 の場合は 0、それ以外は 0.1 とする
    bool kmeans_pp = true;
    int warmup_iterations = 0;       // EMA の前に行う Hamerly 法の反復の上限 / 0 なら行わない
    int polish_iterations = 100;     // 0 なら最後のエポックの所属を返す
    uint32_t seed = 0;
    bool distance_aware_revival = false;  // 孤立した小クラスタを保護する
    bool hierarchical_init = false;       // 粗い分割の誤差に応じて初期中心を配分する
    int hartigan_passes = 0;              // 最後に逐次の 1 点移動を行う周回数
    int seeding_trials = 1;               // 各 K-means++ 初期中心の候補数
    int seeding_sample_size = 96;         // 候補の評価に使う点数。0 は全点を使用
    bool hartigan_batches = false;        // 2 周目から EMA の推定点数を割当に使用する
};

namespace emeans_detail {
using euclidean_kmeans_detail::SquaredDistance;
using euclidean_kmeans_detail::Metric;
using euclidean_kmeans_detail::Mean;

template <class Point>
void check_input(const vector<Point>& points, size_t k, const EMeansOptions& options) {
    euclidean_kmeans_detail::check_points(points, k);
    if (options.seeding_trials < 1 || options.seeding_sample_size < 0 || options.hartigan_passes < 0 ||
        options.epochs < 1 || options.batch_size < 0 || options.warmup_iterations < 0 || options.polish_iterations < 0)
        throw invalid_argument("emeans: invalid iteration count or batch size");
    if (!isfinite(options.alpha0) || options.alpha0 < 0 || options.alpha0 > 1)
        throw invalid_argument("emeans: alpha0 must be in [0, 1]");
    if (!isfinite(options.revival_threshold) || (options.revival_threshold != -1 &&
        (options.revival_threshold < 0 || options.revival_threshold > 1)))
        throw invalid_argument("emeans: revival_threshold must be -1 or in [0, 1]");
}

inline double round_power_of_two(double value) {
    return exp2(round(log2(max(1.0, value))));
}

inline int batch_size(int n, int k, size_t dimension, const EMeansOptions& options) {
    if (options.batch_size > 0) return min(n, options.batch_size);
    // 低次元では Faiss の現行の設定に合わせ、バッチを約 8 分の 1 にする
    double coefficient = dimension <= 16 ? 0.00439175 : 0.035134;
    double batch = round_power_of_two(coefficient * pow(k, 0.134749) * pow(n, 0.876473) * pow(options.epochs, 0.813344));
    double cap = dimension <= 16 ? double(n / 2) : round_power_of_two(n / 2.0);
    return int(max(1.0, min({batch, cap, double(n)})));
}

inline bool revive(vector<vector<double>>& centers, vector<double>& mass, double threshold_ratio, Random& random,
                   vector<int>& last_hit, int step, int stale_steps, double max_neighbor_distance_sq) {
    if (threshold_ratio == 0) return false;
    int k = centers.size();
    double threshold = threshold_ratio * accumulate(mass.begin(), mass.end(), 0.0) / k;
    vector<int> unused;
    for (int j = 0; j < k; ++j) if (mass[j] < threshold) {
        if (!last_hit.empty() && step - last_hit[j] < stale_steps) {
            bool near = false;
            for (int c = 0; c < k && !near; ++c) if (c != j)
                near = SquaredDistance{}(centers[j], centers[c]) <= max_neighbor_distance_sq;
            if (!near) continue;
        }
        unused.push_back(j);
    }
    if (unused.empty()) return false;
    vector<pair<double, int>> donors;
    donors.reserve(k - unused.size());
    for (int j = 0; j < k; ++j) if (mass[j] >= threshold && mass[j] > 0) {
        // 独立な Gumbel キーを使用した重み付き非復元抽出
        double u = max(kmeans_detail::random_unit(random), numeric_limits<double>::min());
        donors.emplace_back(log(mass[j]) - log(-log(u)), j);
    }
    size_t count = min(unused.size(), donors.size());
    partial_sort(donors.begin(), donors.begin() + count, donors.end(), greater<pair<double, int>>{});
    for (size_t i = 0; i < count; ++i) {
        int source = donors[i].second, target = unused[i];
        mass[source] *= 0.5;
        mass[target] = mass[source];
        if (!last_hit.empty()) last_hit[target] = step;
        for (size_t axis = 0; axis < centers[source].size(); ++axis) {
            double value = centers[source][axis];
            double delta = axis % 2 == 0 ? 1e-4 : -1e-4;
            centers[source][axis] = value * (1 - delta);
            centers[target][axis] = value * (1 + delta);
        }
        if (centers[source] == centers[target]) centers[target][0] = nextafter(centers[target][0], numeric_limits<double>::infinity());
    }
    return count != 0;
}

struct Work {
    vector<int> order, touched, last_hit, light, offsets, members, cursor;
    vector<double> mass, sums, buffers[4], point_buffer, join, leave, rates;
    kmeans_detail::CenterGrid2D spatial;
    kmeans_detail::Columns columns;
    tuple<int, int, size_t, int, int, double> recipe{};
    int batch = 0;
    double alpha = 0;
    int rate_steps = 0;
    double rate_peak = 0;
    void begin_rates(int steps, double peak) {
        if (steps != rate_steps || peak != rate_peak) {
            rates.clear();
            rate_steps = steps;
            rate_peak = peak;
        }
    }
    double rate(int step) {
        if (step < (int)rates.size())
            return rates[step];
        double value = rate_peak * (.1 + .45 * (1 + cos(acos(-1.0) * step / rate_steps)));
        if (step < 65536)
            rates.push_back(value);
        return value;
    }
};

// 現所属から抜けるときの減少量と、別の組に加えるときの増加量を比較する。
// ここでの点数は EMA からの推定値。バッチ内では中心と重みを固定する。
inline pair<int, double> hartigan_assignment(const double* x, int owner, const kmeans_detail::Columns& centers,
                                             const vector<double>& join, const vector<double>& leave) {
    using S = kmeans_detail::Columns::S;
    auto squared = [&](int c) {
        double sq = 0;
        for (int a = 0; a < centers.d; ++a) {
            double t = x[a] - centers.data[(size_t)a * centers.stride + c];
            sq += t * t;
        }
        return sq;
    };
    double original = squared(owner);
    if (leave[owner] == 0 || original == 0)
        return {owner, original};
    const double stay = original * leave[owner];
    auto best = S::set1(stay);
    auto id = S::iset1(owner), index = S::iota();
    const auto inf = S::set1(numeric_limits<double>::infinity());
    for (int c = 0; c < centers.stride; c += S::LANES) {
        auto raw = centers.squared(x, c);
        auto weighted = S::mul_rounded(raw, S::loadu(join.data() + c));
        weighted = S::select(S::ieq(index, S::iset1(owner)), inf, weighted);
        auto better = S::lt(weighted, best);
        best = S::select(better, weighted, best);
        id = S::iselect(better, index, id);
        index = S::iadd(index, S::iset1(S::LANES));
    }
    auto [score, selected] = S::argmin(best, id);
    if (score >= stay)
        return {owner, original};
    return {int(selected), squared(int(selected))};
}

template <class Point, class Stop>
optional<EuclideanClusteringResult> run_until(const vector<Point>& points, vector<vector<double>> centers,
                                              const EMeansOptions& options, Stop stop, Work* reuse = nullptr) {
    int n = points.size(), k = centers.size();
    size_t d = points[0].size();
    Work local;
    Work& work = reuse ? *reuse : local;
    auto key = tuple{n, k, d, options.epochs, options.batch_size, options.alpha0};
    bool cached = reuse && key == work.recipe;
    int batch = cached ? work.batch : batch_size(n, k, d, options);
    long long updates = (long long)options.epochs * ((n - 1) / batch + 1);
    if (updates + options.hartigan_passes + options.warmup_iterations + options.polish_iterations + 1 > numeric_limits<int>::max())
        throw invalid_argument("emeans: total update count must fit in int");
    auto finish = [&](EuclideanClusteringResult result) {
        if (options.hartigan_passes > 0)
            euclidean_kmeans_detail::hartigan(points, make_clustering_size_ranges(k, n), options.hartigan_passes,
                                              result, stop);
        return result;
    };
    int iterations = 0;
    if (options.warmup_iterations > 0) {
        SquaredDistance squared;
        Metric metric;
        Mean mean;
        auto warmup =
            kmeans_detail::run_hamerly(points, move(centers), squared, metric, mean, options.warmup_iterations, stop);
        if (warmup.converged) return finish(move(warmup));
        iterations = warmup.iterations;
        centers = move(warmup.centers);
    }
    double alpha0 = cached ? work.alpha : options.alpha0;
    if (alpha0 == 0) alpha0 = clamp(0.8244 * pow(k, -0.4617) * pow(batch, 0.9003) * pow(n, -0.4498) * pow(options.epochs, -0.1057), 1e-4, 1.0);
    if (reuse) {
        work.recipe = key;
        work.batch = batch;
        work.alpha = alpha0;
        work.begin_rates((int)updates, alpha0);
    }
    double revival = options.revival_threshold < 0 ? (d <= 2 ? 0 : 0.1) : options.revival_threshold;
    auto& mass = work.mass;
    mass.assign(k, exp2(-16));
    auto& sums = work.sums;
    sums.assign((size_t)k * d, 0);
    const bool sparse_updates = (long long)batch * 3 < k;
    auto& touched = work.touched;
    touched.clear();
    if (sparse_updates)
        touched.reserve(batch);
    auto& order = work.order;
    order.resize(n);
    vector<int> labels(n), counts(k);
    Random split_random(options.seed);
    SquaredDistance cost;
    auto& columns = work.columns;
    constexpr int P = 4;
    auto& buffers = work.buffers;
    auto& point_buffer = work.point_buffer;
    auto& spatial = work.spatial;
    bool indexed = d == 2 && k >= 96;
    if (indexed)
        spatial.assign(centers);
    if (!indexed || options.hartigan_batches)
        columns.assign(centers);
    auto& last_hit = work.last_hit;
    last_hit.assign(options.distance_aware_revival && revival > 0 ? k : 0, 0);
    double running_mse = 0;
    const int stale_steps = int(min(2LL * ((n - 1) / batch + 1), (long long)numeric_limits<int>::max()));
    auto& join = work.join;
    auto& leave = work.leave;
    auto& light = work.light;
    if (options.hartigan_batches) {
        join.assign(columns.stride, numeric_limits<double>::infinity());
        leave.resize(k);
    }
    int step = 0;
    for (int epoch = 0; epoch < options.epochs; ++epoch) {
        if (stop()) {
            if (epoch == 0) return nullopt;
            break;
        }
        iota(order.begin(), order.end(), 0);
        Random random(options.seed * 1000003u + uint32_t(epoch));
        random.shuffle(order);
        for (int begin = 0; begin < n;) {
            if (stop()) {
                if (epoch == 0) return nullopt;
                break;
            }
            int end = begin + min(batch, n - begin);
            double batch_error = 0;
            auto record = [&](int i, int best, double error, const double* coords) {
                if (!last_hit.empty())
                    batch_error += error;
                labels[i] = best;
                if (sparse_updates && counts[best] == 0)
                    touched.push_back(best);
                ++counts[best];
                for (size_t axis = 0; axis < d; ++axis)
                    sums[(size_t)best * d + axis] += coords[axis];
            };
            int pos = begin;
            if (options.hartigan_batches && epoch > 0) {
                light.clear();
                for (int c = 0; c < k; ++c) {
                    double size = mass[c] * (double(n) / batch);
                    join[c] = size > 0 ? size / (size + 1) : numeric_limits<double>::infinity();
                    leave[c] = size > 1 ? size / (size - 1) : 0;
                    if (indexed && join[c] < .5)
                        light.push_back(c);
                }
                constexpr int lanes = kmeans_detail::Columns::S::LANES;
                bool weighted_grid = indexed && k >= 32 * lanes * lanes && (int)light.size() < k / 5;
                if (!weighted_grid && d >= 3)
                    for (; pos <= end - P; pos += P) {
                        const double* x[P];
                        int owners[P], ids[P];
                        double scores[P];
                        for (int t = 0; t < P; ++t) {
                            int i = order[pos + t];
                            x[t] = kmeans_detail::point_coordinates(points[i], d, buffers[t]);
                            owners[t] = labels[i];
                        }
                        kmeans_detail::nearest_squared_batch<P, true>(x, columns, ids, scores, join.data(), owners);
                        for (int t = 0; t < P; ++t) {
                            int i = order[pos + t], a = owners[t];
                            double original = cost(points[i], centers[a]), err = original;
                            int to = a;
                            if (leave[a] > 0 && scores[t] < original * leave[a]) {
                                to = ids[t];
                                if (!last_hit.empty())
                                    err = cost(points[i], centers[to]);
                            }
                            record(i, to, err, x[t]);
                        }
                    }
                for (; pos < end; ++pos) {
                    int i = order[pos];
                    const double* x = kmeans_detail::point_coordinates(points[i], d, point_buffer);
                    auto [best, err] = weighted_grid
                                           ? spatial.weighted_destination(x, labels[i], leave[labels[i]], join, light)
                                           : hartigan_assignment(x, labels[i], columns, join, leave);
                    record(i, best, err, x);
                }
            } else if (!indexed && d >= 3)
                for (; pos <= end - P; pos += P) {
                    const double* coords[P];
                    int ids[P];
                    double distances[P];
                    for (int t = 0; t < P; ++t)
                        coords[t] = kmeans_detail::point_coordinates(points[order[pos + t]], d, buffers[t]);
                    kmeans_detail::nearest_squared_batch(coords, columns, ids, distances);
                    for (int t = 0; t < P; ++t)
                        record(order[pos + t], ids[t], distances[t], coords[t]);
                }
            for (; pos < end; ++pos) {
                int i = order[pos];
                const double* coords = kmeans_detail::point_coordinates(points[i], d, point_buffer);
                auto [best, error] =
                    indexed ? spatial.nearest_squared(coords) : kmeans_detail::nearest_squared(coords, columns);
                record(i, best, error, coords);
            }
            double alpha = reuse ? work.rate(step) : alpha0 * (0.1 + 0.45 * (1 + cos(acos(-1.0) * step / updates)));
            if (!last_hit.empty()) {
                const double mse = batch_error / (end - begin);
                running_mse = step == 0 ? mse : running_mse + alpha * (mse - running_mse);
            }
            for (double& value : mass)
                value *= 1 - alpha;
            auto update = [&](int j) {
                if (!last_hit.empty())
                    last_hit[j] = step + 1;
                mass[j] += alpha * counts[j];
                double weight = alpha * counts[j] / mass[j];
                for (size_t axis = 0; axis < d; ++axis) {
                    double mean = sums[(size_t)j * d + axis] / counts[j];
                    centers[j][axis] = weight == 1 ? mean : centers[j][axis] + weight * (mean - centers[j][axis]);
                    if (!indexed || options.hartigan_batches)
                        columns.data[axis * columns.stride + j] = centers[j][axis];
                    sums[(size_t)j * d + axis] = 0;
                }
                if (indexed)
                    spatial.update(j, centers[j][0], centers[j][1]);
                counts[j] = 0;
            };
            if (sparse_updates) {
                for (int j : touched)
                    update(j);
                touched.clear();
            } else
                for (int j = 0; j < k; ++j)
                    if (counts[j])
                        update(j);
            if (++step % 5 == 0 &&
                revive(centers, mass, revival, split_random, last_hit, step, stale_steps, 4 * running_mse)) {
                if (indexed)
                    spatial.assign(centers);
                if (!indexed || options.hartigan_batches)
                    columns.assign(centers);
            }
            begin = end;
        }
    }
    iterations += step;
    // 最後のエポックの所属で中心を求め直す
    // 重複点や再配置で空になったクラスタには点を移動する
    counts.assign(k, 0);
    for (int label : labels) ++counts[label];
    if (find(counts.begin(), counts.end(), 0) != counts.end()) {
        vector<double> assigned_cost(n);
        for (int i = 0; i < n; ++i) assigned_cost[i] = cost(points[i], centers[labels[i]]);
        kmeans_detail::repair_empty_clusters(labels, counts, assigned_cost);
    }
    auto& offsets = work.offsets;
    auto& members = work.members;
    auto& cursor = work.cursor;
    Mean mean;
    kmeans_detail::update_centers<Point, vector<double>>(points, labels, counts, offsets, members, cursor, centers, mean);
    ++iterations;
    if (options.polish_iterations > 0 && !stop()) {
        Metric metric;
        auto result = kmeans_detail::run_hamerly(points, move(centers), cost, metric, mean, options.polish_iterations, stop);
        result.iterations += iterations;
        return finish(move(result));
    }
    double total_cost = kmeans_detail::calculate_total_cost(points, labels, centers, cost);
    return finish({move(labels), move(centers), move(counts), total_cost, iterations, false});
}

template <class Point>
EuclideanClusteringResult run(const vector<Point>& points, vector<vector<double>> centers, const EMeansOptions& options,
                              Work* reuse = nullptr) {
    return *run_until(points, move(centers), options, kmeans_detail::NeverStop{}, reuse);
}

// 粗い分割の SSE に比例して中心を配分する。各組の点数を配分の上限とする。
template<class Point>
vector<vector<double>> hierarchical_centers(const vector<Point>& points, int k, uint32_t seed) {
    int coarse_count = max(1, k / 16);
    auto coarse = kmeans_hamerly(points, coarse_count, SquaredDistance{}, Metric{}, Mean{}, {3, seed});
    vector<vector<int>> members(coarse_count);
    vector<double> error(coarse_count);
    for (int i = 0; i < (int)points.size(); ++i) {
        int c = coarse.labels[i];
        members[c].push_back(i);
        error[c] += SquaredDistance{}(points[i], coarse.centers[c]);
    }
    vector<int> children(coarse_count, 1);
    priority_queue<pair<double, int>> queue;
    for (int c = 0; c < coarse_count; ++c)
        if (members[c].size() > 1) queue.emplace(error[c] / 2, c);
    for (int j = coarse_count; j < k; ++j) {
        int c = queue.top().second;
        queue.pop();
        if (++children[c] < (int)members[c].size()) queue.emplace(error[c] / (children[c] + 1.0), c);
    }
    vector<vector<double>> centers;
    centers.reserve(k);
    Random random(seed);
    for (int c = 0; c < coarse_count; ++c) {
        if (children[c] == 1) { centers.push_back(move(coarse.centers[c])); continue; }
        random.shuffle(members[c]);
        vector<vector<double>> local, seeds;
        local.reserve(members[c].size());
        for (int i : members[c]) {
            local.emplace_back(points[i].size());
            for (size_t a = 0; a < points[i].size(); ++a) local.back()[a] = double(points[i][a]);
        }
        if (children[c] < (int)local.size()) {
            seeds.assign(local.begin(), local.begin() + children[c]);
            local = kmeans_hamerly_from_centers(local, seeds, SquaredDistance{}, Metric{}, Mean{}, 2).centers;
        }
        for (auto& center : local) centers.push_back(move(center));
    }
    return centers;
}

}

namespace emeans_detail {
/// @brief 初期中心 initial_centers から e-means を行う / 中心は vector<double> で返す
template <class Point, class Center>
auto fit_from_centers(const vector<Point>& points, const vector<Center>& initial_centers, const EMeansOptions& options,
                      Work* reuse) {
    emeans_detail::check_input(points, initial_centers.size(), options);
    vector<vector<double>> centers;
    centers.reserve(initial_centers.size());
    for (const auto& center : initial_centers) {
        if (center.size() != points[0].size()) throw invalid_argument("emeans: center dimension must match points");
        centers.emplace_back(center.size());
        for (size_t axis = 0; axis < center.size(); ++axis) {
            double value = double(center[axis]);
            if (!isfinite(value)) throw invalid_argument("emeans: centers must be finite doubles");
            centers.back()[axis] = value;
        }
    }
    if (auto t = euclidean_kmeans_detail::TranslatedPoints::make(points)) {
        bool usable = true;
        for (auto& c : centers)
            for (size_t a = 0; a < c.size(); ++a)
                usable &= isfinite(c[a] - t->origin[a]);
        if (usable) {
            for (auto& c : centers)
                for (size_t a = 0; a < c.size(); ++a)
                    c[a] -= t->origin[a];
            auto r = emeans_detail::run(t->views, move(centers), options, reuse);
            t->restore(points, r);
            return r;
        }
    }
    return emeans_detail::run(points, move(centers), options, reuse);
}

/// @brief points を cluster_count 個のクラスタに分割し、二乗距離の総和を小さくする / 1 <= cluster_count <= n
template <class Point>
auto fit(const vector<Point>& points, int cluster_count, const EMeansOptions& options, Work* reuse) {
    emeans_detail::check_input(points, cluster_count, options);
    auto fit = [&](const auto& input) {
        using Input = typename decay_t<decltype(input)>::value_type;
        using namespace emeans_detail;
        vector<vector<double>> centers;
        Mean mean;
        if (options.hierarchical_init && cluster_count >= 32) {
            centers = hierarchical_centers(input, cluster_count, options.seed);
        } else if (options.kmeans_pp) {
            SquaredDistance cost;
            centers = kmeans_detail::initialize_kmeans_pp<Input, vector<double>>(
                input, cluster_count, cost, mean, options.seed, kmeans_detail::NeverStop{}, options.seeding_trials,
                options.seeding_sample_size);
        } else {
            vector<int> indices(input.size());
            iota(indices.begin(), indices.end(), 0);
            Random random(options.seed);
            centers.reserve(cluster_count);
            for (int i = 0; i < cluster_count; ++i) {
                swap(indices[i], indices[random.randrange(i, input.size())]);
                centers.push_back(mean(input, span<const int>(&indices[i], 1)));
            }
        }
        return run(input, move(centers), options, reuse);
    };
    if (auto t = euclidean_kmeans_detail::TranslatedPoints::make(points)) {
        auto r = fit(t->views);
        t->restore(points, r);
        return r;
    }
    return fit(points);
}

}

/// @brief e-means の作業領域とステップサイズを次の呼び出しに使い回す
class EMeansWorkspace {
    emeans_detail::Work work_;

public:
    /// @brief 点を k 組に分ける。同じ形状・設定の連続呼び出しではバッチ幅と学習率を再利用する
    template <class Point>
    EuclideanClusteringResult fit(const vector<Point>& points, int k, EMeansOptions options = {}) {
        return emeans_detail::fit(points, k, options, &work_);
    }
    /// @brief 指定した初期中心から e-means を行う。前回の結果は独立に保持できる
    template <class Point, class Center>
    EuclideanClusteringResult fit_from_centers(const vector<Point>& points, const vector<Center>& centers,
                                               EMeansOptions options = {}) {
        return emeans_detail::fit_from_centers(points, centers, options, &work_);
    }
};

/// @brief 初期中心から e-means を行い、各点の所属と平均を返す
template <class Point, class Center>
auto emeans_from_centers(const vector<Point>& points, const vector<Center>& centers, EMeansOptions options = {}) {
    return emeans_detail::fit_from_centers(points, centers, options, nullptr);
}
/// @brief 数値座標を k 組に分割し、二乗距離の総和を小さくする
template <class Point> auto emeans(const vector<Point>& points, int k, EMeansOptions options = {}) {
    return emeans_detail::fit(points, k, options, nullptr);
}

/// @brief シード seed, seed + 1, ... で trials 回 emeans を行い、コストが最小の結果を返す
template <class Point>
auto emeans_best_of(const vector<Point>& points, int cluster_count, int trials, EMeansOptions options = {}) {
    EMeansWorkspace workspace;
    return kmeans_detail::run_best_of("emeans_best_of", trials, options, [&](const EMeansOptions& current) {
        return workspace.fit(points, cluster_count, current);
    });
}
}
