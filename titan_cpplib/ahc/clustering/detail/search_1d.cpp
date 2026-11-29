/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/search_1d.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_1d.cpp"
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
using namespace std;

namespace titan23::interval_clustering_detail {
struct Deadline {};

// 与えた分割から開始し、完了した段階のうち最良の解だけを残す。
template <class Point, class Stop>
bool improve_line(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
                  double budget_ms, Stop stop) {
    int n = points.size(), k = ranges.size();
    if (stop())
        return false;
    vector<double> values(n);
    for (int i = 0; i < n; ++i)
        values[i] = double(points[i][0]);
    auto order = sorted_order(values);
    vector<long double> x(n);
    for (int i = 0; i < n; ++i)
        x[i] = values[order[i]];
    Variance variance(x);
    if (stop())
        return false;
    size_t queries = 0;
    auto cost = [&](int l, int r) {
        if ((queries++ & 511U) == 0 && stop())
            throw Deadline{};
        return variance(l, r);
    };
    vector<int> groups(k), ends((size_t)k + 1);
    iota(groups.begin(), groups.end(), 0);
    stable_sort(groups.begin(), groups.end(), [&](int a, int b) { return best.centers[a][0] < best.centers[b][0]; });
    vector<ClusterSizeRange> limits;
    bool fixed = true, homogeneous = true;
    for (int i = 0; i < k; ++i) {
        int g = groups[i];
        ends[i + 1] = ends[i] + best.cluster_sizes[g];
        limits.push_back(ranges[g]);
        fixed &= ranges[g].lower == ranges[g].upper;
        homogeneous &= ranges[g].lower == ranges[0].lower && ranges[g].upper == ranges[0].upper;
    }
    long double value = 0;
    for (int i = 0; i < k; ++i)
        value += variance(ends[i], ends[i + 1]);
    auto score = [&](const vector<int>& cut) {
        long double sum = 0;
        for (int i = 0; i < k; ++i)
            sum += cost(cut[i], cut[i + 1]);
        return sum;
    };
    auto adopt = [&](vector<int> cut) {
        long double candidate = score(cut);
        if (candidate <= value) {
            ends = move(cut);
            value = candidate;
        }
    };
    bool optimal = false;
    try {
        if (k == 2) {
            for (int flip = 0; flip < 2; ++flip) {
                int a = flip, b = 1 - a;
                int low = max(ranges[a].lower, n - ranges[b].upper), high = min(ranges[a].upper, n - ranges[b].lower);
                for (int t = low; t <= high; ++t) {
                    long double v = cost(0, t) + cost(t, n);
                    if (v < value) {
                        value = v;
                        ends[1] = t;
                        groups = {a, b};
                    }
                }
            }
            optimal = true;
        } else if (fixed) {
            vector<int> sizes;
            for (int g : groups)
                sizes.push_back(ranges[g].lower);
            size_t cap = (size_t)clamp(budget_ms * 2500, 64.0, 2000000.0);
            auto perm = clustering_size_order_detail::order(sizes, cost, cap, stop);
            if (perm) {
                auto original = groups;
                for (int j = 0; j < k; ++j) {
                    groups[j] = original[(*perm)[j]];
                    ends[j + 1] = ends[j] + ranges[groups[j]].lower;
                }
                optimal = true;
            } else
                for (int pass = 0; pass < 12 && !stop(); ++pass) {
                    bool changed = false;
                    int offset = pass % 2 ? 5 : 0;
                    for (int g = 0; g < k;) {
                        int last = min(k, g + (g == 0 && offset ? offset : 10));
                        vector<int> part;
                        for (int j = g; j < last; ++j)
                            part.push_back(ranges[groups[j]].lower);
                        int start = ends[g];
                        auto local = clustering_size_order_detail::order(
                            part, [&](int l, int r) { return cost(start + l, start + r); }, 1024, stop);
                        if (local) {
                            vector<int> proposed;
                            int cut = start;
                            long double before = 0, after = 0;
                            for (int j = 0; j < (int)local->size(); ++j) {
                                before += cost(ends[g + j], ends[g + j + 1]);
                                int id = groups[g + (*local)[j]], next = cut + ranges[id].lower;
                                proposed.push_back(id);
                                after += cost(cut, next);
                                cut = next;
                            }
                            if (after < before) {
                                for (int j = 0; j < (int)proposed.size(); ++j) {
                                    groups[g + j] = proposed[j];
                                    ends[g + j + 1] = ends[g + j] + ranges[proposed[j]].lower;
                                }
                                changed = true;
                            }
                        }
                        g = last;
                    }
                    if (!changed && pass % 2)
                        break;
                }
        } else {
            size_t target = (size_t)clamp(budget_ms * 1800, 2048.0, 1500000.0);
            if (homogeneous && ranges[0].lower == 1 && ranges[0].upper == n && (uint64_t)k * n > target &&
                k <= (int)(target / k)) {
                int coarse = min<int>(n, min<long long>(max(4LL * k, 256LL), target / k));
                vector<ClusterSizeRange> coarse_limits(k, {1, coarse});
                auto index = [&](int i) { return int((long long)i * n / coarse); };
                auto cut = boundaries(coarse, coarse_limits, [&](int l, int r) { return cost(index(l), index(r)); });
                for (int& i : cut)
                    i = index(i);
                adopt(move(cut));
            }
            bool try_price = homogeneous && use_regularization(n, k, ranges[0]);
            for (int width = max(1, min(n / k / 4, (int)(target / k / 4))); !stop();) {
                if (width >= n || (long long)k * n <= (long long)target || (long long)k * (2LL * width + 1) > 1500000) {
                    adopt(boundaries(n, limits, cost));
                    optimal = homogeneous;
                    break;
                }
                adopt(corridor(ends, limits, width, cost));
                if (try_price) {
                    try_price = false;
                    auto certified = regularized_boundaries(n, k, ranges[0], cost, stop);
                    if (!certified.empty()) {
                        ends = move(certified);
                        optimal = true;
                        break;
                    }
                }
                width = int(min<long long>(n, 2LL * width));
            }
            // 範囲が組ごとに違う場合、隣接 2 組の順序と分割位置を同時に変更できる。
            if (!homogeneous)
                for (int pass = 0; pass < 12 && !stop(); ++pass) {
                    bool changed = false;
                    for (int index = 0; index + 1 < k; ++index) {
                        int j = (pass & 1) ? k - 2 - index : index;
                        int l = ends[j], r = ends[j + 2], a = groups[j], b = groups[j + 1];
                        long double current = cost(l, ends[j + 1]) + cost(ends[j + 1], r);
                        int take = ends[j + 1];
                        bool reverse = false;
                        for (int flip = 0; flip < 2; ++flip) {
                            auto first = ranges[flip ? b : a], second = ranges[flip ? a : b];
                            int low = l + max(first.lower, r - l - second.upper),
                                high = l + min(first.upper, r - l - second.lower);
                            for (int p = low; p <= high; ++p) {
                                long double v = cost(l, p) + cost(p, r);
                                if (v < current) {
                                    current = v;
                                    take = p;
                                    reverse = flip;
                                }
                            }
                        }
                        if (reverse || take != ends[j + 1]) {
                            ends[j + 1] = take;
                            if (reverse)
                                swap(groups[j], groups[j + 1]);
                            changed = true;
                        }
                    }
                    if (!changed)
                        break;
                }
        }
    } catch (const Deadline&) {
    }
    vector<int> labels(n);
    for (int g = 0; g < k; ++g)
        for (int i = ends[g]; i < ends[g + 1]; ++i)
            labels[order[i]] = groups[g];
    auto result = euclidean_kmeans_detail::from_labels(points, labels, ranges);
    if (result.total_cost < best.total_cost)
        best = move(result);
    return optimal;
}
}
