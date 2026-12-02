/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_search.cpp
#pragma once
#include <chrono>
#include <numeric>
#include "titan_cpplib/ahc/clustering/emeans.cpp"
#include "titan_cpplib/ahc/clustering/detail/size_matching.cpp"
#include "titan_cpplib/ahc/clustering/clustering_bisection.cpp"
#include "titan_cpplib/ahc/clustering/clustering_repair.cpp"
#include "titan_cpplib/ahc/clustering/clustering_transport.cpp"
#include "titan_cpplib/ahc/clustering/detail/search_1d.cpp"
#include "titan_cpplib/ahc/clustering/detail/center_swap.cpp"
#include "titan_cpplib/ahc/clustering/detail/planar_sweep.cpp"
#include "titan_cpplib/ahc/clustering/detail/capacity_bisection.cpp"
#include "titan_cpplib/ahc/clustering/detail/axis_seed_2d.cpp"
#include "titan_cpplib/ahc/clustering/detail/zero_partition.cpp"
#include "titan_cpplib/ahc/clustering/clustering_pair_refiner.cpp"
#include "titan_cpplib/ahc/clustering/detail/small_refinement.cpp"
#include "titan_cpplib/ahc/clustering/detail/singleton_pairs.cpp"
using namespace std;

namespace titan23 {
namespace clustering_search_detail {
using Clock = chrono::steady_clock;

// 空の組を許さない場合、どの組にも n-k+1 点までしか所属できない
inline bool unrestricted(int n, const vector<ClusterSizeRange>& ranges) {
    int maximum = n - (int)ranges.size() + 1;
    return all_of(ranges.begin(), ranges.end(), [&](auto r) { return r.lower == 1 && r.upper >= maximum; });
}

// 一方に 2/3 より多くの点が集まる場合は、累積点数が半分に近い境界を選ぶ
inline int spatial_middle(const vector<int>& offsets, int l, int r) {
    int m = l + (r - l) / 2, total = offsets[r] - offsets[l], first = offsets[m] - offsets[l];
    if (3LL * first >= total && 3LL * first <= 2LL * total)
        return m;
    int half = offsets[l] + total / 2;
    auto it = lower_bound(offsets.begin() + l + 1, offsets.begin() + r, half);
    int pos = min<int>(it - offsets.begin(), r - 1);
    if (pos > l + 1 && half - offsets[pos - 1] <= offsets[pos] - half)
        --pos;
    return clamp(pos, l + max(1, (r - l) / 8), r - max(1, (r - l) / 8));
}

template <class Point>
vector<int> spatial_labels_2d(const vector<Point>& points, const vector<ClusterSizeRange>& ranges) {
    struct Site {
        double x, y;
        int id;
    };
    int n = points.size(), k = ranges.size();
    auto sizes = clustering_capacity_detail::quotas(n, ranges);
    vector<int> labels(n), offset((size_t)k + 1);
    partial_sum(sizes.begin(), sizes.end(), offset.begin() + 1);
    vector<Site> sites(n);
    for (int i = 0; i < n; ++i)
        sites[i] = {double(points[i][0]), double(points[i][1]), i};
    auto split = [&](auto&& self, int l, int r) -> void {
        int first = offset[l], last = offset[r];
        if (r - l == 1) {
            for (int j = first; j < last; ++j)
                labels[sites[j].id] = l;
            return;
        }
        double x0 = sites[first].x, x1 = x0, y0 = sites[first].y, y1 = y0;
        int sample = min(last - first, 128);
        for (int t = 1; t < sample; ++t) {
            const auto& s = sites[first + (int64_t)t * (last - first) / sample];
            x0 = min(x0, s.x);
            x1 = max(x1, s.x);
            y0 = min(y0, s.y);
            y1 = max(y1, s.y);
        }
        int m = spatial_middle(offset, l, r);
        if (x1 - x0 >= y1 - y0)
            nth_element(sites.begin() + first, sites.begin() + offset[m], sites.begin() + last,
                        [](const auto& a, const auto& b) { return a.x < b.x || (a.x == b.x && a.id < b.id); });
        else
            nth_element(sites.begin() + first, sites.begin() + offset[m], sites.begin() + last,
                        [](const auto& a, const auto& b) { return a.y < b.y || (a.y == b.y && a.id < b.id); });
        self(self, l, m);
        self(self, m, r);
    };
    split(split, 0, k);
    return labels;
}

template <class Point> vector<int> spatial_labels(const vector<Point>& points, const vector<ClusterSizeRange>& ranges) {
    int n = points.size(), k = ranges.size(), d = points[0].size();
    if (d == 2 && k >= 8)
        return spatial_labels_2d(points, ranges);
    auto sizes = clustering_capacity_detail::quotas(n, ranges);
    vector<int> offsets((size_t)k + 1), order(n), labels(n);
    partial_sum(sizes.begin(), sizes.end(), offsets.begin() + 1);
    iota(order.begin(), order.end(), 0);
    vector<double> low(d), high(d), axis_key(n);
    auto split = [&](auto&& self, int l, int r) -> void {
        int begin = offsets[l], end = offsets[r];
        if (r - l == 1) {
            for (int p = begin; p < end; ++p)
                labels[order[p]] = l;
            return;
        }
        int axis = 0;
        if (d > 1) {
            for (int a = 0; a < d; ++a)
                low[a] = high[a] = double(points[order[begin]][a]);
            int sample = min(end - begin, 128);
            for (int t = 1; t < sample; ++t) {
                int pos = begin + (long long)t * (end - begin) / sample;
                const auto& point = points[order[pos]];
                for (int a = 0; a < d; ++a) {
                    low[a] = min(low[a], double(point[a]));
                    high[a] = max(high[a], double(point[a]));
                }
            }
            for (int a = 1; a < d; ++a)
                if (high[a] - low[a] > high[axis] - low[axis])
                    axis = a;
        }
        int m = spatial_middle(offsets, l, r);
        for (int i = begin; i < end; ++i)
            axis_key[order[i]] = double(points[order[i]][axis]);
        nth_element(order.begin() + begin, order.begin() + offsets[m], order.begin() + end,
                    [&](int i, int j) { return axis_key[i] < axis_key[j] || (axis_key[i] == axis_key[j] && i < j); });
        self(self, l, m);
        self(self, m, r);
    };
    split(split, 0, k);
    return labels;
}

// 2 組の全点を再分割する。各候補点の所属費用の差で分割位置を決める。
template <class Point>
void pair_search(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
                 Clock::time_point start, double time_ms, Random& random, int cap = 0) {
    int k = ranges.size(), d = points[0].size();
    if (k < 2 || best.total_cost == 0)
        return;
    auto elapsed = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    if (elapsed() >= time_ms)
        return;
    vector<vector<int>> groups(k);
    auto centers = best.centers;
    auto membership = best.labels;
    vector<double> costs(k, cap ? -1 : 0);
    long double total = best.total_cost;
    euclidean_kmeans_detail::SquaredDistance squared;
    for (int i = 0; i < (int)points.size(); ++i) {
        if ((i & 127) == 0 && elapsed() >= time_ms)
            return;
        int c = best.labels[i];
        groups[c].push_back(i);
        if (!cap)
            costs[c] += squared(points[i], centers[c]);
    }
    auto current_cost = [&](int c) {
        if (costs[c] < 0) {
            double value = 0;
            for (int i : groups[c])
                value += squared(points[i], centers[c]);
            costs[c] = value;
        }
        return costs[c];
    };
    vector<pair<double, int>> order;
    vector<double> left(d), right(d), direction(d);
    kmeans_detail::CenterGrid2D center_grid;
    bool indexed = d == 2 && k >= 64 && !cap;
    if (indexed)
        center_grid.assign(centers);
    vector<double> query, union_mean(d), prefix(d);
    bool improved = false;
    int remaining = cap;
    while ((!cap || remaining-- > 0) && elapsed() < time_ms) {
        int a = random.randrange(k);
        int probe = groups[a][random.randrange(groups[a].size())];
        int b = random.randrange(k - 1);
        if (b >= a)
            ++b;
        if (random.randrange(5) != 0) {
            if (indexed)
                b = center_grid.nearest_other(kmeans_detail::point_coordinates(points[probe], d, query), a);
            else {
                double nearest = squared(points[probe], centers[b]);
                for (int c = 0; c < k; ++c)
                    if (c != a) {
                        double value = squared(points[probe], centers[c]);
                        if (value < nearest) {
                            nearest = value;
                            b = c;
                        }
                    }
            }
        }
        int count = groups[a].size() + groups[b].size();
        if (count == 2)
            continue;
        left = centers[a];
        right = centers[b];
        if (random.randrange(4) == 0) {
            int other = groups[b][random.randrange(groups[b].size())];
            for (int axis = 0; axis < d; ++axis) {
                left[axis] = double(points[probe][axis]);
                right[axis] = double(points[other][axis]);
            }
        }
        // 距離の差の順序は (x - left) と (right - left) の内積の順序と等しい。
        // 個数が異なる 2 組では、反対側の中心にそれぞれの個数を割り当てる場合も調べる。
        if (ranges[a].lower == ranges[a].upper && ranges[b].lower == ranges[b].upper &&
            groups[a].size() != groups[b].size() && random.randrange(4) == 0)
            left.swap(right);
        double separation = 0;
        for (int axis = 0; axis < d; ++axis) {
            direction[axis] = right[axis] - left[axis];
            separation += direction[axis] * direction[axis];
        }
        if (!isfinite(separation))
            continue;
        order.clear();
        int preferred = 0;
        for (int c : {a, b})
            for (int i : groups[c]) {
                double projection = 0;
                for (int axis = 0; axis < d; ++axis)
                    projection += (double(points[i][axis]) - left[axis]) * direction[axis];
                if (!isfinite(projection))
                    continue;
                order.emplace_back(projection, i);
                preferred += projection < separation * 0.5;
            }
        if ((int)order.size() != count)
            continue;
        int low = max(ranges[a].lower, count - ranges[b].upper);
        int high = min(ranges[a].upper, count - ranges[b].lower);
        int take = clamp(preferred, low, high);
        if (low < high && random.randrange(4) == 0) {
            nth_element(order.begin(), order.begin() + low, order.end());
            nth_element(order.begin() + low, order.begin() + high, order.end());
            sort(order.begin() + low, order.begin() + high);
            fill(prefix.begin(), prefix.end(), 0);
            double ratio = double(groups[b].size()) / count;
            for (int axis = 0; axis < d; ++axis)
                union_mean[axis] = centers[a][axis] + ratio * (centers[b][axis] - centers[a][axis]);
            double best_gain = -1;
            for (int p = 0; p < high; ++p) {
                const auto& point = points[order[p].second];
                for (int axis = 0; axis < d; ++axis)
                    prefix[axis] += double(point[axis]) - union_mean[axis];
                int t = p + 1;
                if (t < low)
                    continue;
                double gain = 0;
                for (double x : prefix)
                    gain += (x / t) * (x / (count - t));
                if (gain > best_gain) {
                    best_gain = gain;
                    take = t;
                }
            }
        } else
            nth_element(order.begin(), order.begin() + take, order.end());
        if (take == (int)groups[a].size() &&
            all_of(order.begin(), order.begin() + take, [&](auto entry) { return membership[entry.second] == a; }))
            continue;
        // 実際の所属で中心とコストを求め、改善した分割だけ反映する。
        auto evaluate = [&](int l, int r, vector<double>& center) {
            const auto& origin = points[order[l].second];
            fill(center.begin(), center.end(), 0);
            for (int p = l; p < r; ++p)
                for (int axis = 0; axis < d; ++axis)
                    center[axis] += double(points[order[p].second][axis]) - double(origin[axis]);
            for (int axis = 0; axis < d; ++axis)
                center[axis] = double(origin[axis]) + center[axis] / (r - l);
            double cost = 0;
            for (int p = l; p < r; ++p)
                cost += squared(points[order[p].second], center);
            return cost;
        };
        double ca = evaluate(0, take, left), cb = evaluate(take, count, right);
        if (k == 2 && cap) {
            if (!(ca + cb < total))
                continue;
            total = (long double)ca + cb;
        } else {
            double old_a = current_cost(a), old_b = current_cost(b);
            if (!(ca + cb < old_a + old_b))
                continue;
            if (cap)
                total += ((long double)ca - old_a) + ((long double)cb - old_b);
        }
        costs[a] = ca;
        costs[b] = cb;
        centers[a] = left;
        centers[b] = right;
        if (indexed) {
            center_grid.update(a, left[0], left[1]);
            center_grid.update(b, right[0], right[1]);
        }
        groups[a].clear();
        groups[b].clear();
        for (int p = 0; p < count; ++p) {
            int c = p < take ? a : b;
            membership[order[p].second] = c;
            groups[c].push_back(order[p].second);
        }
        improved = true;
    }
    if (improved && cap && total > best.total_cost * 1e-8 && total < best.total_cost) {
        best.labels = move(membership);
        best.centers = move(centers);
        best.total_cost = (double)total;
        for (int c = 0; c < k; ++c)
            best.cluster_sizes[c] = groups[c].size();
        return;
    }
    if (improved) {
        auto result = euclidean_kmeans_detail::from_labels(points, membership, ranges);
        if (result.total_cost < best.total_cost)
            best = move(result);
    }
}

enum class StartMode { repeat, single, short_sample };

// 標本で e-means を実行し、全点を中心へ割り当てる。途中で期限に達した候補は捨てる。
template <class Point, class Stop>
void sample_starts(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
                   Random& random, uint32_t seed, Stop stop, StartMode mode = StartMode::repeat) {
    const bool quick = mode == StartMode::short_sample;
    const bool single_trial = mode != StartMode::repeat;
    int n = points.size(), k = ranges.size(), d = points[0].size();
    int sample_size = min<long long>(n, (quick ? max(256LL, 8LL * k) : max(256LL, 16LL * k)));
    vector<int> order(sample_size < n ? n : 0);
    iota(order.begin(), order.end(), 0);
    bool constrained = !unrestricted(n, ranges);
    optional<SizeMatching> matching;
    vector<int> identity;
    if (constrained)
        matching.emplace(ranges);
    else {
        identity.resize(k);
        iota(identity.begin(), identity.end(), 0);
    }
    const auto& target = matching ? matching->from : identity;
    vector<vector<double>> sample;
    if (sample_size < n)
        sample.assign(sample_size, vector<double>(d));
    vector<int> labels(n), counts(k);
    euclidean_kmeans_detail::SquaredDistance cost;
    euclidean_kmeans_detail::Mean mean;
    // 標本で候補を増やし、全点を使う試行で外れ値や小クラスタも初期化に反映する。
    bool first_seed = true;
    emeans_detail::Work ema_work;
    auto fit_sample = [&](const auto& input, bool polish) -> optional<EuclideanClusteringResult> {
        using SamplePoint = typename decay_t<decltype(input)>::value_type;
        EMeansOptions options;
        options.seed = seed++;
        if (quick) {
            options.epochs = 2;
            options.batch_size = 96;
        }
        options.polish_iterations = polish ? 100 : 0;
        int trials = first_seed && !quick ? 4 : 1;
        first_seed = false;
        auto seeds = kmeans_detail::initialize_kmeans_pp<SamplePoint, vector<double>>(input, k, cost, mean,
                                                                                      options.seed, stop, trials);
        if (seeds.empty())
            return nullopt;
        return emeans_detail::run_until(input, move(seeds), options, stop, &ema_work);
    };
    bool use_all = sample_size == n || (!constrained && d >= 8 && (long double)n * k * d <= 6000000) ||
                   (constrained && k > 16 && (long double)n * k * d <= 400000);
    if (quick)
        use_all = sample_size == n;
    while (!stop()) {
        optional<EuclideanClusteringResult> fit;
        bool full_run = use_all;
        if (full_run)
            fit = fit_sample(points, !constrained);
        else {
            for (int i = 0; i < sample_size; ++i) {
                swap(order[i], order[random.randrange(i, n)]);
                for (int a = 0; a < d; ++a)
                    sample[i][a] = double(points[order[i]][a]);
            }
            fit = fit_sample(sample, false);
        }
        use_all = sample_size == n || !use_all;
        if (!fit)
            break;
        if (full_run && !constrained) {
            if (fit->total_cost < best.total_cost) {
                if (k <= 128 && best.total_cost < fit->total_cost * 1.15)
                    clustering_transport_detail::combine(points, ranges, *fit, best, random, stop);
                best = move(*fit);
            } else if (k <= 128 && fit->total_cost < best.total_cost * 1.15)
                clustering_transport_detail::combine(points, ranges, best, *fit, random, stop);
            if (single_trial || best.total_cost == 0)
                return;
            continue;
        }
        if (!clustering_bisection_detail::assign_nearest(points, fit->centers, labels, counts, nullptr, stop))
            return;
        if (quick && !constrained) {
            if (find(counts.begin(), counts.end(), 0) != counts.end()) {
                vector<double> errors(n);
                for (int i = 0; i < n; ++i)
                    errors[i] = cost(points[i], fit->centers[labels[i]]);
                kmeans_detail::repair_empty_clusters(labels, counts, errors);
            }
            auto candidate = euclidean_kmeans_detail::from_labels(points, labels, ranges);
            if (candidate.total_cost < best.total_cost)
                best = candidate;
            clustering_bisection_detail::polish(points, ranges, candidate, 3, stop);
            if (candidate.total_cost < best.total_cost)
                best = move(candidate);
            return;
        }
        if (matching) {
            matching->align(
                counts, [&](int a, int b) { return cost(fit->centers[a], fit->centers[b]); }, stop);
            for (int& c : labels)
                c = matching->to[c];
        }
        auto assignment_cost = [&](int i, int c) { return cost(points[i], fit->centers[target[c]]); };
        auto repaired = clustering_repair_detail::repair(labels, ranges, assignment_cost, stop);
        if (!repaired)
            break;
        auto candidate = euclidean_kmeans_detail::from_labels(points, *repaired, ranges);
        if (constrained && k > 16 && (long long)n * k <= 1000000 && !stop()) {
            vector<vector<double>> initial_centers(k);
            for (int c = 0; c < k; ++c)
                initial_centers[c] = fit->centers[target[c]];
            if (candidate.total_cost < best.total_cost)
                best = candidate;
            clustering_transport_detail::refine(points, ranges, candidate, stop, 4, &initial_centers);
        } else
            euclidean_kmeans_detail::hartigan(points, ranges, 2, candidate, stop);
        if (candidate.total_cost < best.total_cost) {
            if (constrained && best.total_cost < candidate.total_cost * 1.2)
                clustering_transport_detail::combine(points, ranges, candidate, best, random, stop);
            best = move(candidate);
        } else if (constrained && candidate.total_cost < best.total_cost * 1.2)
            clustering_transport_detail::combine(points, ranges, best, candidate, random, stop);
        if (single_trial || best.total_cost == 0)
            return;
    }
}

template <class Point>
EuclideanClusteringResult solve_raw(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, double time_ms,
                                    uint32_t seed, const vector<int>* initial, Clock::time_point start,
                                    EuclideanClusteringResult* ready) {
    const int n = points.size(), k = ranges.size(), d = points[0].size();
    const bool supplied = initial != nullptr;
    bool sampled_axis = false, paired_optimum = false;
    auto elapsed = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    auto try_pairs = [&](const vector<int>* labels) {
        return singleton_pairs(points, ranges, labels, [&] { return elapsed() >= time_ms * .45; });
    };
    vector<int> generated;
    if (!initial) {
        if (n >= 256 && k < n)
            if (auto zero = zero_partition(points, ranges))
                return move(*zero);
        if (k < n && n - k <= 32 && time_ms > 0)
            tie(generated, paired_optimum) = try_pairs(nullptr);
        if (k == n) {
            generated.resize(n);
            iota(generated.begin(), generated.end(), 0);
        } else if (generated.empty()) {
            if (time_ms > 0 && d == 2 && k >= 96 && n >= 4096 && unrestricted(n, ranges) &&
                concentrated_2d(points, seed)) {
                auto labels = axis_seed_2d(points, k, seed);
                if (labels) {
                    generated = move(*labels);
                    sampled_axis = true;
                }
            }
            if (generated.empty())
                generated = spatial_labels(points, ranges);
        }
        initial = &generated;
    }
    auto best = ready ? move(*ready) : euclidean_kmeans_detail::from_labels(points, *initial, ranges);
    if (time_ms == 0 || k == 1 || best.total_cost == 0 || paired_optimum)
        return best;
    if (supplied && n >= 256 && k < n)
        if (auto zero = zero_partition(points, ranges))
            return move(*zero);
    if (supplied && n - k <= 32 && elapsed() < time_ms * .20) {
        auto [pairs, optimal] = try_pairs(initial);
        if (!pairs.empty()) {
            auto next = euclidean_kmeans_detail::from_labels(points, pairs, ranges);
            if (next.total_cost < best.total_cost)
                best = move(next);
            if (optimal)
                return best;
        }
    }
    double initial_work_ms = elapsed();
    // 同じ点数の組を選んだ短い探索では、2 組ずつの交換に加えて主成分方向から全組を作り直す。
    if (k >= 6 && k <= 32 && d <= 8 && time_ms <= .5 && (seed & 3u) == 0 && ranges[0].lower >= 4 &&
        elapsed() < time_ms * .7 && all_of(ranges.begin(), ranges.end(), [&](auto r) {
            return r.lower == ranges[0].lower && r.upper == r.lower;
        })) {
        Random split_random(seed);
        auto labels =
            clustering_capacity_detail::build(points, ranges, split_random, [&] { return elapsed() >= time_ms * .7; });
        if (labels) {
            auto next = euclidean_kmeans_detail::from_labels(points, *labels, ranges);
            if (next.total_cost < best.total_cost)
                best = move(next);
        }
    }
    if (k == 2 && d >= 3 && time_ms <= 1 &&
        (time_ms <= 8 * initial_work_ms || (long double)n * d >= time_ms * 85000.)) {
        int low = max(ranges[0].lower, n - ranges[1].upper), high = min(ranges[0].upper, n - ranges[1].lower);
        if (min(high, n - low) > 2) {
            Random pair_random(seed);
            pair_search(points, ranges, best, start, time_ms, pair_random, 3);
            return best;
        }
    }
    if (k == 2 && d > 1) {
        ClusteringTwoMeans split;
        int trials = d == 2 ? 96 : 80;
        bool complete =
            split.improve_until(points, ranges, best, trials, seed, [&] { return elapsed() >= time_ms * 0.75; });
        if (complete || (time_ms <= 5 && n <= 2048))
            return best;
    }
    // 全組の割当を終える余裕が少ないときは、完了した 2 組の再分割を一つずつ採択する
    if (supplied && k >= 3 && d > 1 && time_ms <= 1 &&
        (time_ms <= 7 * initial_work_ms || (long double)n * d * k >= time_ms * 220000.)) {
        Random pair_random(seed);
        pair_search(points, ranges, best, start, time_ms, pair_random, 4);
        return best;
    }
    if (k >= 3 && k <= 12 && d > 1 && n <= 4096 && time_ms <= 5 && elapsed() < time_ms * .50) {
        Random order_random(seed);
        long long lo = 0, hi = 0;
        for (auto r : ranges) {
            lo += r.lower;
            hi += r.upper;
        }
        if (lo < n && n < hi) {
            auto stop_moves = [&] { return elapsed() + initial_work_ms >= time_ms * .28; };
            euclidean_kmeans_detail::hartigan(points, ranges, 1, best, stop_moves, order_random.randrange(n));
        } else
            sampled_permutations(points, ranges, best, order_random, k <= 4 ? 2 : 4,
                                 [&] { return elapsed() >= time_ms * .22; });
        auto centers = small_seeds(points, best, order_random, [&] { return elapsed() >= time_ms * .55; });
        if (!centers.empty())
            small_assignment(
                points, ranges, best, 4, [&] { return elapsed() >= time_ms * .65; }, centers);
        if (elapsed() + 2 * initial_work_ms >= time_ms * .85)
            return best;
        ClusteringPairRefiner<Point> local(points, ranges, best);
        vector<tuple<double, int, int>> pairs;
        auto stop = [&] { return elapsed() >= time_ms * .9; };
        for (int pass = 0; pass < 2 && !stop(); ++pass) {
            pairs.clear();
            for (int a = 0; a < k; ++a)
                for (int b = a + 1; b < k; ++b) {
                    double radii = local.cluster_costs()[a] / local.partition().cluster_size(a) +
                                   local.cluster_costs()[b] / local.partition().cluster_size(b);
                    double near = euclidean_kmeans_detail::SquaredDistance{}(local.centers()[a], local.centers()[b]);
                    pairs.emplace_back(near / max(radii, numeric_limits<double>::min()), a, b);
                }
            sort(pairs.begin(), pairs.end());
            bool improved = false;
            for (auto [priority, a, b] : pairs) {
                if (stop())
                    break;
                improved |= local.improve_pair_until(a, b, pass ? 8 : 3, uint32_t(order_random.rand_u64()), stop) < 0;
            }
            if (!improved && pass)
                break;
        }
        if (local.total_cost() < best.total_cost) {
            auto verified = euclidean_kmeans_detail::from_labels(points, local.partition().labels(), ranges);
            if (verified.total_cost < best.total_cost)
                best = move(verified);
        }
        return best;
    }
    if (supplied && d > 1 && k > 2 && initial_work_ms < time_ms * 0.12) {
        double begin = elapsed();
        auto labels = spatial_labels(points, ranges);
        auto alternative = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        if (alternative.total_cost < best.total_cost)
            best = move(alternative);
        initial_work_ms = max(initial_work_ms, elapsed() - begin);
    }
    if (sampled_axis && elapsed() < time_ms * 0.34)
        clustering_bisection_detail::polish(points, ranges, best, 2, [&] { return elapsed() >= time_ms * 0.34; });
    if (d == 2 && k == 2 && n <= 8192) {
        int low = max(ranges[0].lower, n - ranges[1].upper), high = min(ranges[0].upper, n - ranges[1].lower);
        auto split = planar_two_means_detail::proposal(
            points, low, high, [&] { return elapsed() >= time_ms * 0.65; }, seed, n);
        if (!split.first.empty()) {
            auto candidate = euclidean_kmeans_detail::from_labels(points, split.first, ranges);
            if (candidate.total_cost < best.total_cost)
                best = move(candidate);
            if (split.second)
                return best;
        }
    }
    if (d == 1) {
        bool same = all_of(ranges.begin(), ranges.end(),
                           [&](auto r) { return r.lower == ranges[0].lower && r.upper == ranges[0].upper; });
        double allowance = time_ms * (same ? 1.0 : 0.70);
        bool solved = interval_clustering_detail::improve_line(points, ranges, best, allowance,
                                                               [&] { return elapsed() >= allowance; });
        if (solved || elapsed() >= time_ms)
            return best;
    }
    Random random(seed);
    // 空間分割が得意な低次元・多数クラスタでは、まず境界の改善に時間を残す。
    bool many_small = n / k < 24 && k >= 64;
    bool free = unrestricted(n, ranges);
    if (free && !many_small && time_ms > 0) {
        double initial_ms = initial_work_ms;
        // 二つの初期化を完了しにくい予算では、まず e-means の候補を一つ確保する。
        bool limited = time_ms < 16 * initial_ms;
        bool costly_full = (long double)n * k * d > 6000000;
        // 1 組あたりの点数が多い場合は小標本を先に学習し、全点への割当と平均更新に時間を使う。
        bool quick = costly_full && n / k >= 512 && time_ms < 24 * initial_ms;
        if (quick && elapsed() < time_ms * 0.8) {
            sample_starts(
                points, ranges, best, random, seed++, [&] { return elapsed() >= time_ms * 0.8; },
                StartMode::short_sample);
        } else if (!quick && limited && !costly_full && elapsed() < time_ms * 0.72) {
            sample_starts(
                points, ranges, best, random, seed++, [&] { return elapsed() >= time_ms * 0.72; }, StartMode::single);
        }
        double tree_budget = time_ms * (limited ? (costly_full ? 0.58 : 0.82) : 0.45);
        auto init_stop = [&] { return elapsed() >= tree_budget; };
        double remaining = tree_budget - elapsed();
        // 初期分割の実測時間を基準に、全点を木へ割り当てる時間も残す。
        if (remaining > initial_ms) {
            double fraction = min(1.0, (remaining - initial_ms) / max(0.001, 6 * initial_ms));
            int sample_size = max(k, int(n * fraction));
            Random tree_random(seed);
            auto tree = clustering_bisection_detail::build(points, k, sample_size, tree_random, init_stop);
            if (tree) {
                clustering_bisection_detail::polish(points, ranges, *tree, 8, init_stop);
                if (tree->total_cost < best.total_cost)
                    best = move(*tree);
            }
        }
    }
    bool few = !free && k <= 16;
    if (!free && !few && k <= 32 && elapsed() < time_ms * 0.14)
        sample_starts(
            points, ranges, best, random, seed++, [&] { return elapsed() >= time_ms * 0.14; }, StartMode::single);
    bool short_constraints = !free && !few && time_ms < 16 * initial_work_ms;
    if (!free && !few && elapsed() < time_ms * (short_constraints ? 0.16 : 0.25)) {
        Random split_random(seed);
        auto split = clustering_capacity_detail::build(
            points, ranges, split_random, [&] { return elapsed() >= time_ms * (short_constraints ? 0.16 : 0.25); });
        if (split) {
            auto next = euclidean_kmeans_detail::from_labels(points, *split, ranges);
            if (next.total_cost < best.total_cost)
                best = move(next);
        }
    }
    double start_fraction = free ? 0.72 : few ? 0.42 : 0.30;
    if (many_small)
        start_fraction = 0.12;
    double start_budget = time_ms * start_fraction;
    if (elapsed() < start_budget)
        sample_starts(points, ranges, best, random, seed, [&] { return elapsed() >= start_budget; });
    long long lower_sum = 0, upper_sum = 0;
    for (auto r : ranges) {
        lower_sum += r.lower;
        upper_sum += r.upper;
    }
    bool flexible = !free && lower_sum < (int64_t)n && (int64_t)n < upper_sum;
    if (flexible)
        euclidean_kmeans_detail::hartigan(points, ranges, 8, best, [&] { return elapsed() >= time_ms * 0.56; });
    if (!free && !short_constraints) {
        auto stop = [&] { return elapsed() >= time_ms * (flexible ? 0.84 : 0.88); };
        if (k <= 18 || (d >= 8 && (long long)n * k <= 1100000))
            clustering_transport_detail::explore(points, ranges, best, random, stop);
        else {
            if (k <= 512)
                clustering_transport_detail::boundary(points, ranges, best, random, 8,
                                                      [&] { return elapsed() >= time_ms * (flexible ? 0.70 : 0.57); });
            clustering_transport_detail::refine_blocks(points, ranges, best, random, 10, stop);
        }
    }
    if (free || flexible) {
        auto stop = [&] { return chrono::duration<double, milli>(Clock::now() - start).count() >= time_ms * 0.65; };
        euclidean_kmeans_detail::hartigan(points, ranges, 10, best, stop);
    }
    if (free && k <= 128) {
        auto stop = [&] { return elapsed() >= time_ms * 0.91; };
        double before;
        do {
            before = best.total_cost;
            clustering_bisection_detail::split_merge(points, ranges, best, random, stop);
        } while (best.total_cost < before && !stop());
    }
    if (free && elapsed() < time_ms * 0.94)
        clustering_swap_detail::improve(points, ranges, best, random, [&] { return elapsed() >= time_ms * 0.94; });
    pair_search(points, ranges, best, start, time_ms, random);
    return best;
}
// 所属、平均、SSE の分かっている点群はそのまま探索に渡す。平行移動後は元の座標でも比較する。
template <class Point>
EuclideanClusteringResult solve_prepared(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                                         double time_ms, uint32_t seed, const vector<int>* initial,
                                         Clock::time_point start, EuclideanClusteringResult* previous) {
    if (previous && (time_ms == 0 || previous->total_cost == 0))
        return move(*previous);
    if (auto t = euclidean_kmeans_detail::TranslatedPoints::make(points)) {
        auto result = solve_raw(t->views, ranges, time_ms, seed, initial, start, nullptr);
        t->restore(points, result);
        if (previous && previous->total_cost < result.total_cost)
            return move(*previous);
        return result;
    }
    return solve_raw(points, ranges, time_ms, seed, initial, start, previous);
}
template <class Point>
EuclideanClusteringResult solve(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, double time_ms,
                                uint32_t seed, const vector<int>* initial) {
    auto start = Clock::now();
    if (!isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("clustering_search: invalid time limit");
    if (initial)
        kmeans_detail::check_lloyd_input(points.size(), ranges.size(), 1);
    else
        euclidean_kmeans_detail::check_points(points, ranges.size());
    check_clustering_size_ranges(points.size(), ranges);
    optional<EuclideanClusteringResult> previous;
    if (initial)
        previous = euclidean_kmeans_detail::from_labels<true>(points, *initial, ranges);
    return solve_prepared(points, ranges, time_ms, seed, initial, start, previous ? &*previous : nullptr);
}
}

/// @brief クラスタの点数を上下限に収め、時間予算 [ms] 内で二乗誤差を改善する / 初期解は必ず作成する
template <class Point>
EuclideanClusteringResult clustering_search(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                                            double time_ms, uint32_t seed = 23) {
    return clustering_search_detail::solve(points, ranges, time_ms, seed, nullptr);
}

/// @brief 各クラスタの点数をちょうど sizes にして分割する
template <class Point>
EuclideanClusteringResult clustering_search(const vector<Point>& points, const vector<int>& sizes, double time_ms,
                                            uint32_t seed = 23) {
    return clustering_search(points, make_exact_clustering_size_ranges(sizes), time_ms, seed);
}

/// @brief 数値座標を k 個の空でないクラスタに分割する
template <class Point>
EuclideanClusteringResult clustering_search(const vector<Point>& points, int k, double time_ms, uint32_t seed = 23) {
    kmeans_detail::check_lloyd_input(points.size(), k, 1);
    return clustering_search(points, make_clustering_size_ranges(k, points.size()), time_ms, seed);
}

/// @brief 条件を満たす初期所属から二乗誤差を改善する / 時間予算は ms
template <class Point>
EuclideanClusteringResult clustering_search_from_labels(const vector<Point>& points, const vector<int>& labels,
                                                        const vector<ClusterSizeRange>& ranges, double time_ms,
                                                        uint32_t seed = 23) {
    return clustering_search_detail::solve(points, ranges, time_ms, seed, &labels);
}
/// @brief 各組の点数を sizes に固定し、実行可能な所属から時間予算内で改善する
template <class Point>
EuclideanClusteringResult clustering_search_from_labels(const vector<Point>& points, const vector<int>& labels,
                                                        const vector<int>& sizes, double time_ms, uint32_t seed = 23) {
    return clustering_search_from_labels(points, labels, make_exact_clustering_size_ranges(sizes), time_ms, seed);
}

/// @brief 個数自由の k 組について、空の組を含まない初期所属から二乗誤差を改善する
template <class Point>
EuclideanClusteringResult clustering_search_from_labels(const vector<Point>& points, const vector<int>& labels, int k,
                                                        double time_ms, uint32_t seed = 23) {
    kmeans_detail::check_lloyd_input(points.size(), k, 1);
    return clustering_search_from_labels(points, labels, make_clustering_size_ranges(k, points.size()), time_ms, seed);
}

}
