/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/capacity_bisection.cpp
#pragma once
#include <bit>
#include <numeric>
#include <optional>
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
using namespace std;

namespace titan23 {
namespace clustering_capacity_detail {
// 範囲内で点数をできるだけ均等に分け、合計を n に合わせる。
inline vector<int> quotas(int n, const vector<ClusterSizeRange>& ranges) {
    auto total = [&](int level) {
        long long sum = 0;
        for (auto r : ranges)
            sum += clamp(level, r.lower, r.upper);
        return sum;
    };
    int lo = 0, hi = n;
    while (lo < hi) {
        int mid = hi - (hi - lo) / 2;
        if (total(mid) <= n)
            lo = mid;
        else
            hi = mid - 1;
    }
    vector<int> sizes;
    int remainder = n - total(lo);
    for (auto r : ranges) {
        int size = clamp(lo, r.lower, r.upper);
        if (remainder && size == lo && size < r.upper) {
            ++size;
            --remainder;
        }
        sizes.push_back(size);
    }
    return sizes;
}

template <class Point, class Stop>
optional<vector<int>> build(const vector<Point>& points, const vector<ClusterSizeRange>& ranges, Random& random,
                            Stop stop) {
    int n = points.size(), k = ranges.size(), d = points[0].size();
    vector<int> labels(n), order(n), initial(k);
    iota(order.begin(), order.end(), 0);
    iota(initial.begin(), initial.end(), 0);
    random.shuffle(initial);
    vector<double> projection(n);
    auto split = [&](auto&& self, int begin, int end, const vector<int>& clusters) -> bool {
        const int m = end - begin, g = clusters.size();
        if (g == 1) {
            for (int p = begin; p < end; ++p)
                labels[order[p]] = clusters[0];
            return true;
        }
        vector<ClusterSizeRange> local;
        local.reserve(g);
        for (int c : clusters)
            local.push_back(ranges[c]);
        auto sizes = quotas(m, local);
        auto finish = [&] {
            int p = begin;
            for (int j = 0; j < g; ++j)
                for (int t = 0; t < sizes[j]; ++t)
                    labels[order[p++]] = clusters[j];
            return true;
        };
        if (stop())
            return finish();
        // 標本の共分散行列に対するべき乗法。行列を構築せず、中心化した点との内積で方向を求める。
        const int sample = min(m, 96);
        vector<double> values((size_t)sample * d), mean(d), direction(d), next(d);
        const auto& origin = points[order[begin]];
        vector<int> sample_ids(sample);
        for (int i = 0; i < sample; ++i) {
            int pos = sample == m ? begin + i : random.randrange(begin, end);
            sample_ids[i] = order[pos];
            const auto& point = points[order[pos]];
            for (int a = 0; a < d; ++a) {
                double value = double(point[a]) - double(origin[a]);
                values[(size_t)i * d + a] = value;
                mean[a] += value;
            }
        }
        for (double& v : mean)
            v /= sample;
        for (int i = 0; i < sample; ++i)
            for (int a = 0; a < d; ++a) {
                double& v = values[(size_t)i * d + a];
                v -= mean[a];
                next[a] += v * v;
            }
        direction[max_element(next.begin(), next.end()) - next.begin()] = 1;
        for (int iter = 0; iter < 3; ++iter) {
            fill(next.begin(), next.end(), 0);
            for (int i = 0; i < sample; ++i) {
                const double* row = values.data() + (size_t)i * d;
                double dot = inner_product(row, row + d, direction.begin(), 0.0);
                for (int a = 0; a < d; ++a)
                    next[a] += dot * row[a];
            }
            double scale = 0;
            for (double v : next)
                scale = max(scale, abs(v));
            if (!(scale > 0) || !isfinite(scale))
                break;
            for (int a = 0; a < d; ++a)
                direction[a] = next[a] / scale;
        }
        double average = 0;
        for (int p = begin; p < end; ++p) {
            int i = order[p];
            double dot = 0;
            for (int a = 0; a < d; ++a)
                dot += (double(points[i][a]) - double(origin[a])) * direction[a];
            projection[i] = dot;
            average += dot;
        }
        if (!isfinite(average))
            return false;
        average /= m;
        auto less = [&](int i, int j) {
            return projection[i] < projection[j] || (projection[i] == projection[j] && i < j);
        };
        bool sampled = m > 2 * sample;
        if (!sampled)
            sort(order.begin() + begin, order.begin() + end, less);
        else
            sort(sample_ids.begin(), sample_ids.end(), less);
        bool equal = all_of(sizes.begin(), sizes.end(), [&](int v) { return v == sizes[0]; });
        vector<int> parent;
        if (!equal) {
            parent.assign((size_t)m + 1, -1);
            vector<uint64_t> bits((size_t)m / 64 + 1);
            bits[0] = 1;
            int total = 0;
            for (int j = 0; j < g; ++j) {
                if ((j & 15) == 0 && stop())
                    return finish();
                int value = sizes[j], words = value / 64, shift = value % 64;
                total += value;
                for (int w = total / 64; w >= words; --w) {
                    uint64_t moved = bits[w - words] << shift;
                    if (shift && w > words)
                        moved |= bits[w - words - 1] >> (64 - shift);
                    uint64_t fresh = moved & ~bits[w];
                    bits[w] |= moved;
                    while (fresh) {
                        parent[w * 64 + countr_zero(fresh)] = j;
                        fresh &= fresh - 1;
                    }
                }
            }
        }
        int resolution = sampled ? sample : m;
        vector<double> gain(resolution);
        if (sampled) {
            average = 0;
            for (int i : sample_ids)
                average += projection[i];
            average /= sample;
        }
        double sum = 0;
        for (int h = 1; h < resolution; ++h) {
            int i = sampled ? sample_ids[h - 1] : order[begin + h - 1];
            sum += projection[i] - average;
            gain[h] = (sum / h) * (sum / (resolution - h));
        }
        auto score = [&](int t) {
            if (!sampled)
                return gain[t];
            double rank = double(t) * resolution / m;
            int j = clamp((int)rank, 1, resolution - 1);
            if (j == resolution - 1 || rank <= j)
                return gain[j];
            return lerp(gain[j], gain[j + 1], rank - j);
        };
        double best = -1;
        int take = 0;
        for (int t = 1; t < m; ++t)
            if (equal ? t % sizes[0] == 0 : parent[t] >= 0) {
                double value = score(t);
                if (value > best || (value == best && abs(m - 2LL * t) < abs(m - 2LL * take))) {
                    best = value;
                    take = t;
                }
            }
        if (!take)
            return false;
        vector<bool> left(g);
        if (equal)
            fill(left.begin(), left.begin() + take / sizes[0], true);
        else
            for (int t = take; t > 0;) {
                int j = parent[t];
                left[j] = true;
                t -= sizes[j];
            }
        vector<int> first, second;
        long long l1 = 0, l2 = 0, u1 = 0, u2 = 0;
        for (int j = 0; j < g; ++j) {
            auto [l, u] = local[j];
            if (left[j]) {
                first.push_back(clusters[j]);
                l1 += l;
                u1 += u;
            } else {
                second.push_back(clusters[j]);
                l2 += l;
                u2 += u;
            }
        }
        int low = max(l1, m - u2), high = min(u1, m - l2);
        best = score(take);
        for (int t = low; t <= high; ++t) {
            double value = score(t);
            if (value > best) {
                take = t;
                best = value;
            }
        }
        if (sampled)
            nth_element(order.begin() + begin, order.begin() + begin + take, order.begin() + end, less);
        return self(self, begin, begin + take, first) && self(self, begin + take, end, second);
    };
    if (!split(split, 0, n, initial))
        return nullopt;
    return labels;
}
}
}
