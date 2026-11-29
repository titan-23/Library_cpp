/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_transport.cpp
#pragma once
#include <chrono>
#include "titan_cpplib/ds/union_find.cpp"
#include "titan_cpplib/ahc/clustering/clustering_auction.cpp"
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
#include "titan_cpplib/ahc/clustering/clustering_crossover.cpp"
using namespace std;

namespace titan23 {
namespace clustering_transport_detail {
// 座標を局所原点の近くに移してから float に変換し、多数の中心への二乗距離を一括で求める。
template <class Points> class DistanceTable {
    int n, k, d, stride;
    using S = SimdVec<float>;
    vector<double> origin;
    double scale = 1;
    vector<float> coordinates, columns;

public:
    vector<float> matrix;
    double squared_scale = 1;
    bool usable = false;
    DistanceTable(const Points& points, int clusters) : n(points.size()), k(clusters), d(points[0].size()) {
        size_t padded = ((size_t)k + S::LANES - 1) / S::LANES * S::LANES;
        if (padded > (size_t)numeric_limits<int>::max() || padded > columns.max_size() / (size_t)d ||
            (size_t)n > coordinates.max_size() / (size_t)d || (size_t)n > matrix.max_size() / (size_t)k)
            throw length_error("clustering: distance table too large");
        stride = padded;
        origin.resize(d);
        for (int a = 0; a < d; ++a)
            origin[a] = double(points[0][a]);
        double extent = 0;
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < d; ++a)
                extent = max(extent, abs(double(points[i][a]) - origin[a]));
        if (!isfinite(extent))
            return;
        if (extent > 0)
            scale = scalbn(1.0, clamp(-ilogb(extent), -500, 500));
        squared_scale = scale * scale;
        if (extent * scale > sqrt(double(numeric_limits<float>::max()) / (16.0 * d)))
            return;
        usable = true;
        coordinates.resize((size_t)n * d);
        columns.resize((size_t)d * stride);
        matrix.resize((size_t)n * k);
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < d; ++a)
                coordinates[(size_t)i * d + a] = float((double(points[i][a]) - origin[a]) * scale);
    }

    template <class Stop> float rebuild(const vector<vector<double>>& centers, Stop stop) {
        double limit = sqrt(double(numeric_limits<float>::max()) / (16.0 * d));
        for (int a = 0; a < d; ++a)
            for (int c = 0; c < k; ++c) {
                double v = (centers[c][a] - origin[a]) * scale;
                if (!isfinite(v) || abs(v) > limit)
                    return -1;
                columns[(size_t)a * stride + c] = float(v);
            }
        float maximum = 0;
        for (int i = 0; i < n; ++i) {
            if ((i & 31) == 0 && stop())
                return -1;
            const float* p = coordinates.data() + (size_t)i * d;
            float* row = matrix.data() + (size_t)i * k;
            for (int c = 0; c < k; c += S::LANES) {
                auto sum = S::set1(0);
                for (int a = 0; a < d; ++a) {
                    auto dx = S::sub(S::set1(p[a]), S::loadu(columns.data() + (size_t)a * stride + c));
                    sum = S::add(sum, S::mul_rounded(dx, dx));
                }
                if (c <= k - S::LANES)
                    S::storeu(row + c, sum);
                else {
                    float tail[S::LANES];
                    S::storeu(tail, sum);
                    copy_n(tail, k - c, row + c);
                }
            }
            auto [lo, hi] = minmax_element(row, row + k);
            float minimum = *lo;
            maximum = max(maximum, *hi - minimum);
            for (int c = 0; c < k; ++c)
                row[c] -= minimum;
        }
        return maximum;
    }
};

// 現在の中心に対する割当を価格付きで更新する。完了した割当だけを実コストで比較する。
template <class Points, class Stop, class Evaluate>
void refine_with(const Points& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
                 Stop stop, int max_phases, const vector<vector<double>>* initial_centers, Evaluate evaluate,
                 vector<double>* shadow = nullptr) {
    const int n = points.size(), k = ranges.size();
    if (k < 2 || best.total_cost == 0 || stop())
        return;
    if ((size_t)n > vector<double>().max_size() / k)
        throw length_error("clustering: distance matrix too large");
    long long lower_sum = 0, upper_sum = 0;
    for (auto r : ranges) {
        lower_sum += r.lower;
        upper_sum += r.upper;
    }
    const bool fixed = lower_sum == n || upper_sum == n;
    DistanceTable<Points> table(points, k);
    if (!table.usable)
        return;
    vector<float> prices(k);
    vector<int> labels;
    float epsilon = float((best.total_cost / n * table.squared_scale) * 0.125), floor = 0;
    bool rebuild = true;
    auto sizes = best.cluster_sizes;
    for (int phase = 0; phase < max_phases && !stop(); ++phase) {
        if (rebuild) {
            float maximum = table.rebuild(initial_centers && phase == 0 ? *initial_centers : best.centers, stop);
            if (!(maximum > 0) || !isfinite(maximum))
                return;
            float mean = min(maximum, float((best.total_cost / n) * table.squared_scale));
            floor = max({mean * 0.0001f, maximum * 2e-6f, numeric_limits<float>::min()});
            epsilon = min(epsilon, maximum);
            for (float& price : prices)
                price = min(price, maximum + epsilon);
            rebuild = false;
        }
        epsilon = max(epsilon, floor);
        if (!clustering_auction_detail::phase(table.matrix, ranges, fixed, sizes, prices, epsilon, labels, stop))
            return;
        if (shadow) {
            shadow->resize(k);
            for (int c = 0; c < k; ++c)
                (*shadow)[c] = prices[c] / table.squared_scale;
        }
        double previous = best.total_cost;
        if (labels != best.labels) {
            auto candidate = evaluate(labels);
            if (candidate.total_cost < previous || (phase == 0 && initial_centers)) {
                candidate.iterations = best.iterations + 1;
                best = move(candidate);
                rebuild = true;
            }
        }
        if (best.total_cost >= previous * 0.98) {
            if (!rebuild && epsilon == floor)
                return;
            epsilon *= 0.2;
        }
        if (best.total_cost == 0)
            return;
    }
}

template <class Points, class Stop>
void refine(const Points& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best, Stop stop,
            int max_phases = 64, const vector<vector<double>>* seeds = nullptr) {
    refine_with(points, ranges, best, stop, max_phases, seeds, [&](const vector<int>& labels) {
        return euclidean_kmeans_detail::from_labels(points, labels, ranges);
    });
}

// 異なる局所解の共通部分を維持し、点数条件を保つ移動列のうち二乗誤差が減るものを採用する。
template <class Point, class Stop>
void combine(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
             const EuclideanClusteringResult& other, Random& random, Stop stop) {
    int k = ranges.size(), d = points[0].size();
    if (k > 256 || stop() || other.labels == best.labels)
        return;
    auto target = clustering_crossover_detail::align(best.labels, other.labels, ranges, stop);
    if (target.empty() || target == best.labels || stop())
        return;
    auto labels = best.labels;
    auto means = best.centers;
    auto sizes = best.cluster_sizes;
    vector<int> remap(k), leaving(k, -1), entering(k, -1), changed;
    UnionFind components(k);
    for (int i = 0; i < (int)points.size(); ++i) {
        components.unite(labels[i], target[i]);
        remap[target[i]] = other.labels[i];
    }
    vector<double> first_cost(k), second_cost(k);
    for (int i = 0; i < (int)points.size(); ++i) {
        int root = components.root(labels[i]);
        first_cost[root] += euclidean_kmeans_detail::SquaredDistance{}(points[i], means[labels[i]]);
        second_cost[root] += euclidean_kmeans_detail::SquaredDistance{}(points[i], other.centers[other.labels[i]]);
    }
    bool improved = false;
    for (int c = 0; c < k; ++c)
        if (second_cost[components.root(c)] < first_cost[components.root(c)]) {
            means[c] = other.centers[remap[c]];
            sizes[c] = other.cluster_sizes[remap[c]];
            improved = true;
        }
    for (int i = 0; i < (int)points.size(); ++i) {
        int root = components.root(labels[i]);
        if (second_cost[root] < first_cost[root])
            swap(labels[i], target[i]);
    }
    const auto source = labels;
    for_each_clustering_exchange(source, target, k, random, [&](span<const int> exchange) {
        if (stop())
            return;
        changed.clear();
        for (int i : exchange) {
            int a = source[i], b = target[i];
            if (entering[a] < 0 && leaving[a] < 0)
                changed.push_back(a);
            if (entering[b] < 0 && leaving[b] < 0)
                changed.push_back(b);
            leaving[a] = entering[b] = i;
        }
        double delta = 0;
        euclidean_kmeans_detail::SquaredDistance sq;
        for (int c : changed) {
            int x = leaving[c], y = entering[c];
            if (x >= 0 && y >= 0)
                delta += sq(points[y], means[c]) - sq(points[x], means[c]) - sq(points[x], points[y]) / sizes[c];
            else if (x >= 0)
                delta -= sq(points[x], means[c]) * (double(sizes[c]) / (sizes[c] - 1));
            else
                delta += sq(points[y], means[c]) * (double(sizes[c]) / (sizes[c] + 1.0));
        }
        if (delta < 0) {
            for (int c : changed) {
                int x = leaving[c], y = entering[c];
                sizes[c] += (y >= 0) - (x >= 0);
                for (int axis = 0; axis < d; ++axis) {
                    double move = 0;
                    if (x >= 0)
                        move -= double(points[x][axis]) - means[c][axis];
                    if (y >= 0)
                        move += double(points[y][axis]) - means[c][axis];
                    means[c][axis] += move / sizes[c];
                }
            }
            for (int i : exchange)
                labels[i] = target[i];
            improved = true;
        }
        for (int c : changed)
            leaving[c] = entering[c] = -1;
    });
    if (improved) {
        auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        if (next.total_cost < best.total_cost)
            best = move(next);
    }
}

// 同じ所属に収束した後は、一部の中心を再配置して別の割当を探索する。
template <class Point, class Stop>
void explore(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
             Random& random, Stop stop) {
    refine(points, ranges, best, stop);
    int k = ranges.size(), n = points.size(), d = points[0].size();
    if (k < 2 || stop() || best.total_cost == 0)
        return;
    vector<vector<int>> members(k);
    vector<double> costs(k), direction(d), axis(d);
    euclidean_kmeans_detail::SquaredDistance squared;
    bool refresh = true;
    int stale = 0;
    for (int trial = 0; stale < max(12, k) && !stop(); ++trial) {
        if (refresh) {
            for (auto& group : members)
                group.clear();
            fill(costs.begin(), costs.end(), 0);
            for (int i = 0; i < n; ++i) {
                int c = best.labels[i];
                members[c].push_back(i);
                costs[c] += squared(points[i], best.centers[c]);
            }
            refresh = false;
        }
        auto seeds = best.centers;
        int a = random.randrange(k);
        for (int q = 0; q < 2; ++q) {
            int c = random.randrange(k);
            if (costs[c] > costs[a])
                a = c;
        }
        int b = -1;
        double closest = numeric_limits<double>::infinity();
        int probe = members[a][random.randrange(members[a].size())];
        for (int c = 0; c < k; ++c)
            if (c != a) {
                double v = squared(points[probe], seeds[c]);
                if (v < closest) {
                    closest = v;
                    b = c;
                }
            }
        if (b < 0)
            return;
        if (trial % 3 == 0 && k >= 3) {
            // 別の 2 組を併合する位置に中心を置き、空いた中心と a を a 内の離れた 2 点に置く。
            int c = -1;
            closest = numeric_limits<double>::infinity();
            for (int j = 0; j < k; ++j)
                if (j != a && j != b) {
                    double size_b = members[b].size(), size_j = members[j].size();
                    double increase = (size_b * size_j / (size_b + size_j)) * squared(seeds[b], seeds[j]);
                    if (increase < closest) {
                        closest = increase;
                        c = j;
                    }
                }
            if (c < 0)
                return;
            double ratio = double(members[b].size()) / (members[b].size() + members[c].size());
            for (int l = 0; l < d; ++l)
                seeds[c][l] += ratio * (seeds[b][l] - seeds[c][l]);
            int far = probe;
            double maximum = -1;
            for (int i : members[a]) {
                double v = squared(points[i], points[probe]);
                if (v > maximum) {
                    maximum = v;
                    far = i;
                }
            }
            for (int l = 0; l < d; ++l) {
                seeds[a][l] = double(points[probe][l]);
                seeds[b][l] = double(points[far][l]);
            }
        } else if (trial % 3 == 1 && members[a].size() != members[b].size())
            swap(seeds[a], seeds[b]);
        else {
            // 既存の中心を結ぶ方向に直交する方向から、隣接する 2 組を分け直す。
            int j = members[b][random.randrange(members[b].size())];
            double dot = 0, norm = 0;
            for (int l = 0; l < d; ++l) {
                direction[l] = double(points[probe][l]) - double(points[j][l]);
                axis[l] = seeds[b][l] - seeds[a][l];
                dot += direction[l] * axis[l];
                norm += axis[l] * axis[l];
            }
            if (norm > 0 && d > 1)
                for (int l = 0; l < d; ++l)
                    direction[l] -= (dot / norm) * axis[l];
            vector<pair<double, int>> projection;
            for (int c : {a, b})
                for (int i : members[c]) {
                    double v = 0;
                    for (int l = 0; l < d; ++l)
                        v += (double(points[i][l]) - seeds[a][l]) * direction[l];
                    projection.emplace_back(v, i);
                }
            int count = members[a].size();
            nth_element(projection.begin(), projection.begin() + count, projection.end());
            for (int c : {a, b})
                fill(seeds[c].begin(), seeds[c].end(), 0);
            for (int i = 0; i < (int)projection.size(); ++i) {
                int c = i < count ? a : b, id = projection[i].second;
                for (int l = 0; l < d; ++l)
                    seeds[c][l] += double(points[id][l]) - best.centers[c][l];
            }
            for (int c : {a, b})
                for (int l = 0; l < d; ++l)
                    seeds[c][l] = best.centers[c][l] + seeds[c][l] / members[c].size();
        }
        auto next = best;
        refine(points, ranges, next, stop, 8, &seeds);
        if (next.total_cost < best.total_cost) {
            best = move(next);
            refine(points, ranges, best, stop, 12);
            refresh = true;
            stale = 0;
        } else {
            double before = best.total_cost;
            if (next.total_cost < best.total_cost * 1.2)
                combine(points, ranges, best, next, random, stop);
            refresh = best.total_cost < before;
            stale = refresh ? 0 : stale + 1;
        }
    }
}

template <class Point> struct Subset {
    const vector<Point>& points;
    const vector<int>& indices;
    size_t size() const { return indices.size(); }
    const Point& operator[](size_t i) const { return points[indices[i]]; }
};

// 各組の境界付近の点だけを全組へ再割当する。凍結した点が平均を引き戻す分も評価に含める。
template <class Point, class Stop>
void boundary(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
              Random& random, int quota, Stop stop) {
    const int n = points.size(), k = ranges.size(), d = points[0].size();
    if (stop() || k < 2 || best.total_cost == 0)
        return;
    euclidean_kmeans_detail::SquaredDistance squared;
    vector<double> price(k);
    vector<vector<int>> neighbor(k);
    vector<pair<double, int>> candidates;
    candidates.reserve(k);
    vector<vector<pair<double, int>>> ranked(k);
    vector<unsigned char> selected(n);
    vector<int> ids, original;
    int stale = 0;
    for (int round = 0; stale < 3 && !stop(); ++round) {
        for (int c = 0; c < k; ++c) {
            if ((c & 15) == 0 && stop())
                return;
            candidates.clear();
            for (int j = 0; j < k; ++j)
                if (c != j)
                    candidates.emplace_back(squared(best.centers[c], best.centers[j]) + price[j], j);
            int take = min<int>(8, candidates.size());
            if (take < (int)candidates.size())
                nth_element(candidates.begin(), candidates.begin() + take, candidates.end());
            neighbor[c].clear();
            for (int t = 0; t < take; ++t)
                neighbor[c].push_back(candidates[t].second);
            ranked[c].clear();
        }
        for (int i = 0; i < n; ++i) {
            if ((i & 127) == 0 && stop())
                return;
            int a = best.labels[i];
            double alternative = numeric_limits<double>::infinity();
            for (int b : neighbor[a])
                alternative = min(alternative, squared(points[i], best.centers[b]) + price[b]);
            ranked[a].emplace_back(alternative - squared(points[i], best.centers[a]) - price[a], i);
        }
        vector<int> frozen(k);
        fill(selected.begin(), selected.end(), 0);
        ids.clear();
        original.clear();
        vector<ClusterSizeRange> bounds(k);
        for (int c = 0; c < k; ++c) {
            auto& row = ranked[c];
            int take = min<int>(row.size(), quota);
            if (take < (int)row.size()) {
                int preferred = take - max(1, take / 4);
                nth_element(row.begin(), row.begin() + preferred, row.end());
                for (int i = preferred; i < take; ++i)
                    swap(row[i], row[random.randrange(i, row.size())]);
            }
            for (int i = 0; i < take; ++i) {
                ids.push_back(row[i].second);
                original.push_back(c);
                selected[row[i].second] = 1;
            }
            frozen[c] = row.size() - take;
            bounds[c] = {max(0, ranges[c].lower - frozen[c]), ranges[c].upper - frozen[c]};
        }
        // 初期所属に含まれる各組から少なくとも 1 点を選ぶので、どの組にも入札可能な枠がある。
        auto anchor = best.centers;
        vector<vector<double>> offsets(k, vector<double>(d));
        for (int i = 0; i < n; ++i)
            if (!selected[i]) {
                int c = best.labels[i];
                for (int a = 0; a < d; ++a)
                    offsets[c][a] += double(points[i][a]) - anchor[c][a];
            }
        for (int c = 0; c < k; ++c)
            if (frozen[c])
                for (int a = 0; a < d; ++a)
                    anchor[c][a] += offsets[c][a] / frozen[c];
        Subset<Point> subset{points, ids};
        auto evaluate = [&](const vector<int>& labels) {
            EuclideanClusteringResult r{};
            r.labels = labels;
            r.cluster_sizes.assign(k, 0);
            r.centers.assign(k, vector<double>(d));
            for (int i = 0; i < (int)ids.size(); ++i) {
                int c = labels[i];
                ++r.cluster_sizes[c];
                for (int a = 0; a < d; ++a)
                    r.centers[c][a] += double(subset[i][a]) - anchor[c][a];
            }
            for (int c = 0; c < k; ++c) {
                int total = frozen[c] + r.cluster_sizes[c];
                for (int a = 0; a < d; ++a)
                    r.centers[c][a] = anchor[c][a] + r.centers[c][a] / total;
                r.total_cost += frozen[c] * squared(r.centers[c], anchor[c]);
            }
            for (int i = 0; i < (int)ids.size(); ++i)
                r.total_cost += squared(subset[i], r.centers[labels[i]]);
            return r;
        };
        auto local = evaluate(original);
        double before = local.total_cost;
        refine_with(subset, bounds, local, stop, 4, nullptr, evaluate, &price);
        ++stale;
        if (local.total_cost < before) {
            auto labels = best.labels;
            for (int i = 0; i < (int)ids.size(); ++i)
                labels[ids[i]] = local.labels[i];
            auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
            if (next.total_cost < best.total_cost) {
                best = move(next);
                stale = 0;
            }
        }
    }
}

// 近い組をまとめて再割当する。選んだ組の全点を扱うため、範囲制約をそのまま使える。
template <class Point, class Stop>
void refine_blocks(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
                   Random& random, int block_size, Stop stop) {
    const int k = ranges.size();
    if (k < 2 || stop())
        return;
    const int n = points.size();
    vector<vector<int>> members(k);
    vector<double> costs(k);
    for (int i = 0; i < n; ++i) {
        int c = best.labels[i];
        members[c].push_back(i);
        costs[c] += euclidean_kmeans_detail::SquaredDistance{}(points[i], best.centers[c]);
    }
    vector<vector<double>> centers = best.centers;
    vector<int> available(k), block, indices;
    vector<pair<double, int>> near;
    vector<ClusterSizeRange> local_ranges;
    bool improved = false;
    int stagnant = 0;
    while (stagnant < 4 && !stop()) {
        bool changed = false;
        available.resize(k);
        iota(available.begin(), available.end(), 0);
        random.shuffle(available);
        while (available.size() >= 2 && !stop()) {
            int anchor = available.back();
            available.pop_back();
            near.clear();
            for (int j = 0; j < (int)available.size(); ++j) {
                int c = available[j];
                double distance = euclidean_kmeans_detail::SquaredDistance{}(centers[anchor], centers[c]);
                near.emplace_back(distance, j);
            }
            int take = min<int>(min(28, block_size * (1 + stagnant)) - 1, near.size());
            if (take < (int)near.size())
                nth_element(near.begin(), near.begin() + take, near.end());
            sort(near.begin(), near.begin() + take, [](auto a, auto b) { return a.second > b.second; });
            block.assign(1, anchor);
            for (int j = 0; j < take; ++j) {
                int index = near[j].second;
                block.push_back(available[index]);
                available[index] = available.back();
                available.pop_back();
            }
            EuclideanClusteringResult local{};
            indices.clear();
            local_ranges.clear();
            int count = block.size();
            for (int j = 0; j < count; ++j) {
                int c = block[j];
                indices.insert(indices.end(), members[c].begin(), members[c].end());
                local.labels.insert(local.labels.end(), members[c].size(), j);
                local.centers.push_back(centers[c]);
                local.cluster_sizes.push_back(members[c].size());
                local.total_cost += costs[c];
                local_ranges.push_back(ranges[c]);
            }
            for (auto& r : local_ranges)
                r.upper = min<int>(r.upper, indices.size());
            double before = local.total_cost;
            Subset<Point> subset{points, indices};
            vector<vector<double>> perturbed;
            if (stagnant > 0) {
                perturbed = local.centers;
                auto [a, b] = random.rand_pair(count);
                swap(perturbed[a], perturbed[b]);
            }
            refine(subset, local_ranges, local, stop, 3, perturbed.empty() ? nullptr : &perturbed);
            if (local.total_cost >= before)
                continue;
            for (int j = 0; j < count; ++j) {
                int c = block[j];
                members[c].clear();
                costs[c] = 0;
                centers[c] = move(local.centers[j]);
            }
            for (int i = 0; i < (int)indices.size(); ++i) {
                int c = block[local.labels[i]], point = indices[i];
                members[c].push_back(point);
                costs[c] += euclidean_kmeans_detail::SquaredDistance{}(points[point], centers[c]);
            }
            changed = improved = true;
        }
        stagnant = changed ? 0 : stagnant + 1;
    }
    if (improved) {
        vector<int> labels(n);
        for (int c = 0; c < k; ++c)
            for (int i : members[c])
                labels[i] = c;
        auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        if (next.total_cost < best.total_cost)
            best = move(next);
    }
}

}

/// @brief 個数制約を満たす所属から、価格付き割当と中心更新で二乗誤差を改善する / 時間は ms、メモリ O(nk + (n+k)d)
template <class Point>
EuclideanClusteringResult clustering_transport_refine(const vector<Point>& points, const vector<int>& labels,
                                                      const vector<ClusterSizeRange>& ranges, double time_ms) {
    using Clock = chrono::steady_clock;
    auto start = Clock::now();
    if (!isfinite(time_ms) || time_ms < 0)
        throw invalid_argument("clustering_transport_refine: invalid time limit");
    euclidean_kmeans_detail::check_points(points, ranges.size());
    check_clustering_size_ranges(points.size(), ranges);
    auto result = euclidean_kmeans_detail::from_labels(points, labels, ranges);
    clustering_transport_detail::refine(points, ranges, result, [&] {
        return chrono::duration<double, milli>(Clock::now() - start).count() >= time_ms;
    });
    return result;
}
}
