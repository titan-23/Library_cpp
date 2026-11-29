/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/center_swap.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/clustering_bisection.cpp"
using namespace std;
namespace titan23::clustering_swap_detail {
// 代表を 1 個取り除いて追加候補 h を置くときの割当変化を、最近と 2 番目の中心から評価する。
template <class Point, class Stop>
void improve(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, EuclideanClusteringResult& best,
             Random& random, Stop stop) {
    const int n = points.size(), k = ranges.size(), d = points[0].size();
    if (k < 2 || best.total_cost == 0 || stop())
        return;
    struct Sample {
        int point, owner;
        double first, second, weight;
    };
    const int sample_count = min<long long>(n, max(512LL, 8LL * k));
    vector<Sample> sample;
    vector<vector<int>> members(k);
    vector<double> costs(k), penalty(k), candidate(d), winner(d), buffer;
    vector<int> labels(n), counts(k);
    vector<double> assigned(n);
    euclidean_kmeans_detail::SquaredDistance squared;
    kmeans_detail::CenterGrid2D spatial;
    kmeans_detail::Columns columns;
    bool indexed = d == 2 && k >= 64;
    int failures = 0;
    while (failures < 8 && !stop()) {
        for (auto& m : members)
            m.clear();
        fill(costs.begin(), costs.end(), 0);
        for (int i = 0; i < n; ++i) {
            if ((i & 127) == 0 && stop())
                return;
            int c = best.labels[i];
            members[c].push_back(i);
            costs[c] += squared(points[i], best.centers[c]);
        }
        if (indexed)
            spatial.assign(best.centers);
        else
            columns.assign(best.centers);
        sample.clear();
        for (int c = 0; c < k; ++c) {
            auto& m = members[c];
            int take = max(1, int((int64_t(m.size()) * sample_count + n / 2) / n));
            take = min<int>(take, m.size());
            for (int t = 0; t < take; ++t) {
                if ((t & 63) == 0 && stop())
                    return;
                if (take < (int)m.size())
                    swap(m[t], m[random.randrange(t, m.size())]);
                int i = m[t], owner = -1, second_id = -1;
                double first = numeric_limits<double>::infinity(), second = first;
                const double* p = kmeans_detail::point_coordinates(points[i], d, buffer);
                if (indexed)
                    spatial.nearest_pair(p, owner, first, second_id, second);
                else {
                    using S = kmeans_detail::Columns::S;
                    for (int j = 0; j < k; j += S::LANES) {
                        double values[S::LANES];
                        S::storeu(values, columns.squared(p, j));
                        for (int l = 0; l < min(k - j, S::LANES); ++l) {
                            double dist = values[l];
                            if (dist < first) {
                                second = first;
                                first = dist;
                                owner = j + l;
                            } else if (dist < second)
                                second = dist;
                        }
                    }
                }
                if (owner < 0 || !isfinite(second))
                    return;
                sample.push_back({i, owner, first, second, double(m.size()) / take});
            }
        }
        bool changed = false;
        for (int round = 0; round < 4 && !stop(); ++round) {
            int removed = -1;
            double delta = numeric_limits<double>::infinity();
            for (int proposal = 0; proposal < 12 && !stop(); ++proposal) {
                int c = random.randrange(k);
                for (int t = 0; t < 2; ++t) {
                    int j = random.randrange(k);
                    if (costs[j] > costs[c])
                        c = j;
                }
                auto& group = members[c];
                int i = group[random.randrange(group.size())];
                if (proposal % 3 == 0) {
                    // 現在の中心から離れた点を抽出する。
                    for (int t = 0; t < 3; ++t) {
                        int h = group[random.randrange(group.size())];
                        if (squared(points[h], best.centers[c]) > squared(points[i], best.centers[c]))
                            i = h;
                    }
                }
                for (int a = 0; a < d; ++a)
                    candidate[a] = double(points[i][a]);
                if (proposal % 3 == 1) {
                    // 同じ組の近い点を平均し、入力点どうしの間にも候補中心を置く。
                    int count = 1;
                    for (int t = 0; t < 8; ++t) {
                        int h = group[random.randrange(group.size())];
                        if (squared(points[h], points[i]) < squared(points[h], best.centers[c])) {
                            ++count;
                            for (int a = 0; a < d; ++a)
                                candidate[a] += (double(points[h][a]) - candidate[a]) / count;
                        }
                    }
                }
                fill(penalty.begin(), penalty.end(), 0);
                double common = 0;
                for (auto entry : sample) {
                    double distance = squared(points[entry.point], candidate);
                    double nearest = min(distance, entry.first);
                    common += entry.weight * (nearest - entry.first);
                    penalty[entry.owner] += entry.weight * (min(distance, entry.second) - nearest);
                }
                int c0 = min_element(penalty.begin(), penalty.end()) - penalty.begin();
                if (common + penalty[c0] < delta) {
                    delta = common + penalty[c0];
                    removed = c0;
                    winner = candidate;
                }
            }
            if (removed < 0 || stop())
                return;
            fill(counts.begin(), counts.end(), 0);
            for (int i = 0; i < n; ++i) {
                if ((i & 63) == 0 && stop())
                    return;
                int c = best.labels[i];
                double added = squared(points[i], winner), old;
                if (c == removed) {
                    if (indexed) {
                        c = spatial.nearest_other(kmeans_detail::point_coordinates(points[i], d, buffer), removed);
                        old = squared(points[i], best.centers[c]);
                    } else {
                        old = numeric_limits<double>::infinity();
                        for (int j = 0; j < k; ++j)
                            if (j != removed) {
                                double v = squared(points[i], best.centers[j]);
                                if (v < old) {
                                    old = v;
                                    c = j;
                                }
                            }
                    }
                } else
                    old = squared(points[i], best.centers[c]);
                if (added < old) {
                    c = removed;
                    old = added;
                }
                labels[i] = c;
                assigned[i] = old;
                ++counts[c];
            }
            kmeans_detail::repair_empty_clusters(labels, counts, assigned);
            auto next = euclidean_kmeans_detail::from_labels(points, labels, ranges);
            if (next.total_cost < best.total_cost * 1.08)
                clustering_bisection_detail::polish(points, ranges, next, 4, stop);
            if (next.total_cost < best.total_cost) {
                best = move(next);
                failures = 0;
                changed = true;
                break;
            }
            ++failures;
        }
        if (!changed && sample_count == n && failures >= 8)
            break;
    }
}
}
