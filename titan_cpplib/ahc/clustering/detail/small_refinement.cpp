/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/small_refinement.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_transport.cpp"
#include "titan_cpplib/ahc/clustering/clustering_permutation.cpp"
using namespace std;

namespace titan23::clustering_search_detail {
// 小標本で D² 初期化と 2 回の平均更新を行い、標本上の点数と元の組の点数を対応させる
template <class Point, class Stop>
vector<vector<double>> small_seeds(const vector<Point>& points, const EuclideanClusteringResult& best, Random& rng,
                                   Stop stop) {
    int n = points.size(), k = best.centers.size(), d = points[0].size();
    int sample = min(n, max(32, 8 * k));
    vector<int> ids(sample), counts(k), groups(k), order(k);
    int begin = rng.randrange(n);
    for (int j = 0; j < sample; ++j) {
        int l = (long long)j * n / sample, r = (long long)(j + 1) * n / sample;
        ids[j] = (int)(((long long)begin + rng.randrange(l, r)) % n);
    }
    vector<vector<double>> centers(k, vector<double>(d)), sums(k, vector<double>(d));
    vector<double> nearest(sample, numeric_limits<double>::infinity());
    int pick = rng.randrange(sample);
    euclidean_kmeans_detail::SquaredDistance squared;
    for (int c = 0; c < k; ++c) {
        if (stop())
            return {};
        for (int a = 0; a < d; ++a)
            centers[c][a] = double(points[ids[pick]][a]);
        if (c + 1 < k) {
            double total = 0;
            for (int j = 0; j < sample; ++j) {
                nearest[j] = min(nearest[j], squared(points[ids[j]], centers[c]));
                total += nearest[j];
            }
            double r = kmeans_detail::random_unit(rng) * total;
            pick = sample - 1;
            if (isfinite(r) && total > 0) {
                for (int j = 0; j < sample; ++j)
                    if ((r -= nearest[j]) < 0) {
                        pick = j;
                        break;
                    }
            } else
                pick = rng.randrange(sample);
        }
    }
    for (int iter = 0; iter < 2; ++iter) {
        fill(counts.begin(), counts.end(), 0);
        for (auto& s : sums)
            fill(s.begin(), s.end(), 0);
        int checked = 0;
        for (int i : ids) {
            if ((checked++ & 15) == 0 && stop())
                return {};
            int c = 0;
            double v = squared(points[i], centers[0]);
            for (int g = 1; g < k; ++g) {
                double t = squared(points[i], centers[g]);
                if (t < v) {
                    c = g;
                    v = t;
                }
            }
            ++counts[c];
            for (int a = 0; a < d; ++a)
                sums[c][a] += double(points[i][a]) - centers[c][a];
        }
        for (int c = 0; c < k; ++c)
            if (counts[c])
                for (int a = 0; a < d; ++a)
                    centers[c][a] += sums[c][a] / counts[c];
    }
    iota(groups.begin(), groups.end(), 0);
    iota(order.begin(), order.end(), 0);
    stable_sort(groups.begin(), groups.end(),
                [&](int a, int b) { return best.cluster_sizes[a] < best.cluster_sizes[b]; });
    stable_sort(order.begin(), order.end(), [&](int a, int b) { return counts[a] < counts[b]; });
    for (int j = 0; j < k; ++j)
        sums[groups[j]].swap(centers[order[j]]);
    return sums;
}

// 少数組の部分問題で各点を最安の組へ割り当て、余った点をコスト増分の小さい順に不足する組へ移す
template <class Point, class Stop>
void small_assignment(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                      EuclideanClusteringResult& best, int rounds, Stop stop, const vector<vector<double>>& seeds) {
    const int n = points.size(), k = ranges.size();
    if (rounds <= 0 || stop())
        return;
    clustering_transport_detail::DistanceTable<vector<Point>> table(points, k);
    if (!table.usable)
        return;
    struct Transfer {
        float loss;
        int point, target;
        bool operator<(const Transfer& b) const { return tie(loss, point, target) > tie(b.loss, b.point, b.target); }
    };
    vector<Transfer> moves;
    moves.reserve(n);
    vector<int> labels(n), counts(k), target(k), lacking;
    vector<float> price(k), change(k);
    bool rebuild = true;
    EuclideanClusteringResult current;
    current.centers = seeds;
    current.total_cost = numeric_limits<double>::infinity();
    current.cluster_sizes = best.cluster_sizes;
    float maximum = 0;
    for (int r = 0; r < rounds && !stop(); ++r) {
        if (rebuild) {
            maximum = table.rebuild(current.centers, stop);
            if (!(maximum >= 0) || !isfinite(maximum))
                return;
        }
        fill(counts.begin(), counts.end(), 0);
        for (int i = 0; i < n; ++i) {
            if ((i & 63) == 0 && stop())
                return;
            const float* row = table.matrix.data() + (size_t)i * k;
            int chosen = 0;
            float v = row[0] + price[0];
            for (int c = 1; c < k; ++c)
                if (row[c] + price[c] < v) {
                    chosen = c;
                    v = row[c] + price[c];
                }
            labels[i] = chosen;
            ++counts[chosen];
        }
        int extra = n;
        for (int c = 0; c < k; ++c) {
            target[c] = clamp(counts[c], ranges[c].lower, ranges[c].upper);
            extra -= target[c];
        }
        for (int c = 0; c < k && extra; ++c) {
            int gap = current.cluster_sizes[c] - target[c];
            int adjust = extra > 0 ? clamp(gap, 0, extra) : clamp(gap, extra, 0);
            target[c] += adjust;
            extra -= adjust;
        }
        lacking.clear();
        int remaining = 0;
        for (int c = 0; c < k; ++c)
            if (counts[c] < target[c]) {
                lacking.push_back(c);
                remaining += target[c] - counts[c];
            }
        moves.clear();
        fill(change.begin(), change.end(), 0);
        if (remaining) {
            auto cheapest = [&](int i) {
                int a = labels[i], to = -1;
                const float* row = table.matrix.data() + (size_t)i * k;
                float value = numeric_limits<float>::infinity();
                for (int c : lacking)
                    if (counts[c] < target[c] && row[c] + price[c] < value) {
                        to = c;
                        value = row[c] + price[c];
                    }
                return Transfer{value - (row[a] + price[a]), i, to};
            };
            for (int i = 0; i < n; ++i) {
                if ((i & 63) == 0 && stop())
                    return;
                if (counts[labels[i]] > target[labels[i]])
                    moves.push_back(cheapest(i));
            }
            make_heap(moves.begin(), moves.end());
            int examined = 0;
            while (remaining) {
                if ((examined++ & 31) == 0 && stop())
                    return;
                auto [loss, i, c] = moves.front();
                pop_heap(moves.begin(), moves.end());
                moves.pop_back();
                int a = labels[i];
                if (counts[a] <= target[a])
                    continue;
                if (counts[c] >= target[c]) {
                    moves.push_back(cheapest(i));
                    push_heap(moves.begin(), moves.end());
                    continue;
                }
                --counts[a];
                ++counts[c];
                --remaining;
                labels[i] = c;
                change[a] = max(change[a], loss);
                change[c] = min(change[c], -loss);
            }
            for (int c = 0; c < k; ++c)
                price[c] = clamp(price[c] * .75f + change[c] * .5f, -maximum, maximum);
        }
        rebuild = false;
        if (labels != current.labels && !stop()) {
            auto candidate = euclidean_kmeans_detail::from_labels(points, labels, ranges);
            if (candidate.total_cost < current.total_cost) {
                current = move(candidate);
                rebuild = true;
                if (current.total_cost < best.total_cost)
                    best = current;
            }
        }
        if (!rebuild && lacking.empty())
            return;
    }
}
// 各組から 1 点ずつ選び、同時に置換したときの真の SSE 増分を割当問題で最小化する
template <class Point, class Stop>
void sampled_permutations(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                          EuclideanClusteringResult& best, Random& random, int trials, Stop stop) {
    if (trials <= 0 || stop())
        return;
    int k = ranges.size(), d = points[0].size();
    ClusteringPartition part(points.size(), k, best.labels);
    auto centers = best.centers;
    vector<int> selected(k);
    euclidean_kmeans_detail::SquaredDistance distance;
    bool changed = false;
    for (int trial = 0; trial < trials && !stop(); ++trial) {
        for (int c = 0; c < k; ++c) {
            const auto& group = part.members(c);
            int target = random.randrange(k - 1);
            target += target >= c;
            double priority = -numeric_limits<double>::infinity();
            selected[c] = group[0];
            for (int j = 0; j < min<int>(4, group.size()); ++j) {
                int i = group[random.randrange(group.size())];
                double score = distance(points[i], centers[c]) - distance(points[i], centers[target]);
                if (score > priority) {
                    priority = score;
                    selected[c] = i;
                }
            }
        }
        double safe = sqrt(numeric_limits<double>::max() / (256. * k * d));
        bool usable = true;
        for (int c = 0; c < k && usable; ++c)
            for (int a = 0; a < d; ++a)
                if (abs(double(points[selected[c]][a])) > safe || abs(centers[c][a]) > safe) {
                    usable = false;
                    break;
                }
        if (!usable)
            return;
        auto difference = [&](int c, int removed, int added) {
            double dot = 0, norm = 0;
            for (int a = 0; a < d; ++a) {
                double old = double(points[removed][a]), v = double(points[added][a]) - old;
                dot += v * (old - centers[c][a]);
                norm += v * v;
            }
            return 2 * dot + (1 - 1. / part.cluster_size(c)) * norm;
        };
        auto move = best_clustering_permutation(part, selected, difference);
        if (move.proposed_cost >= move.previous_cost)
            continue;
        for (int c = 0; c < k; ++c) {
            int i = selected[c], j = selected[move.incoming[c]];
            if (i == j)
                continue;
            for (int a = 0; a < d; ++a)
                centers[c][a] += (double(points[j][a]) - double(points[i][a])) / part.cluster_size(c);
        }
        move.apply(part);
        changed = true;
    }
    if (changed) {
        auto next = euclidean_kmeans_detail::from_labels(points, part.labels(), ranges);
        if (next.total_cost < best.total_cost)
            best = move(next);
    }
}

}
