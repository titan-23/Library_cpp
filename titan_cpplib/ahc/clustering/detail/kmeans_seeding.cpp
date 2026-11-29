/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/kmeans_seeding.cpp
#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>
#include "titan_cpplib/alg/random.cpp"
#include "titan_cpplib/others/simd_int.cpp"
using namespace std;
namespace titan23::kmeans_detail {
// 複数の D² 候補のうち、現在の二乗誤差の減少量が大きい点を選ぶ
template <class Points, class Draw, class Stop>
int greedy_candidate(const Points& points, const vector<double>& weights, Draw draw, int trials, int sample_size,
                     Stop stop) {
    if (trials == 1)
        return draw();
    const int n = points.size(), d = points[0].size(), count = min(n, trials);
    vector<int> candidates(count);
    for (int t = 0; t < count; ++t) {
        if ((t & 63) == 0 && stop())
            return -1;
        candidates[t] = draw();
    }
    if (all_of(candidates.begin() + 1, candidates.end(), [&](int h) { return h == candidates[0]; }))
        return candidates[0];
    const bool full = !sample_size || n <= sample_size;
    vector<int> sample(full ? 0 : sample_size);
    for (size_t j = 0; j < sample.size(); ++j) {
        if ((j & 127) == 0 && stop())
            return -1;
        sample[j] = draw();
    }
    long double maximum = full ? *max_element(weights.begin(), weights.begin() + n) : 1;
    long double best = -1;
    int chosen = candidates[0];
    for (int h : candidates) {
        long double gain = 0;
        for (int j = 0; j < (full ? n : sample_size); ++j) {
            if ((j & 255) == 0 && stop())
                return -1;
            int i = full ? j : sample[j];
            if (weights[i] == 0)
                continue;
            double square = 0;
            for (int a = 0; a < d; ++a) {
                double dx = double(points[i][a]) - double(points[h][a]);
                square += dx * dx;
            }
            if (square < weights[i])
                gain += full ? (weights[i] - square) / maximum : 1 - square / weights[i];
        }
        if (gain > best) {
            best = gain;
            chosen = h;
        }
    }
    return chosen;
}

// D² がすべて 0 のとき、残った入力番号を等確率・非復元で選ぶ。
template <class Selected, class Stop, class Emit>
bool draw_zero_weight_points(Selected& used, int remaining, int needed, Random& random, Stop stop, Emit emit) {
    constexpr int block = 32;
    int n = used.size(), chunks = (n - 1) / block + 1;
    size_t base = bit_ceil((size_t)chunks);
    vector<int> counts(2 * base);
    for (int i = 0; i < n; ++i)
        if (!used[i])
            ++counts[base + i / block];
    for (size_t v = base - 1; v; --v)
        counts[v] = counts[2 * v] + counts[2 * v + 1];
    for (int j = 0; j < needed; ++j) {
        if (stop())
            return false;
        int rank = random.randrange(remaining--);
        size_t v = 1;
        while (v < base) {
            v *= 2;
            if (rank >= counts[v]) {
                rank -= counts[v];
                ++v;
            }
        }
        int i = (int)(v - base) * block;
        while (used[i] || rank > 0) {
            if (!used[i])
                --rank;
            ++i;
        }
        used[i] = 1;
        emit(i);
        while (v) {
            --counts[v];
            v /= 2;
        }
    }
    return true;
}

// 点を空間的な小区画に格納し、最近中心までの距離が減る区画だけを更新する。
// 重みのサンプリングは入力番号の順に行う。正の項から小区間の和を作り直すので減算誤差を累積しない。
template <class Point, class Stop>
vector<vector<double>> seed_2d(const vector<Point>& points, int k, uint32_t seed, Stop stop, int trials = 1,
                               int sample_size = 96) {
    const int n = points.size(), block = 16;
    double xmin = double(points[0][0]), xmax = xmin, ymin = double(points[0][1]), ymax = ymin;
    for (const auto& p : points) {
        xmin = min(xmin, double(p[0]));
        xmax = max(xmax, double(p[0]));
        ymin = min(ymin, double(p[1]));
        ymax = max(ymax, double(p[1]));
    }
    const int cells = max(1, n / 32);
    double dx = xmax - xmin, dy = ymax - ymin;
    if (!isfinite(dx) || !isfinite(dy))
        throw overflow_error("K-means++: coordinate spread overflow");
    double aspect = dy == 0 ? double(cells) : dx / dy;
    if (!isfinite(aspect))
        aspect = 1;
    aspect = clamp(aspect, 1.0 / cells, double(cells));
    const int nx = clamp(int(sqrt(cells * aspect) + 0.5), 1, cells);
    const int ny = max(1, (cells + nx - 1) / nx);
    struct Box {
        int begin = 0, end = 0;
        double lo[2]{}, hi[2]{}, maximum = numeric_limits<double>::infinity();
    };
    vector<Box> boxes((size_t)nx * ny);
    vector<int> id(n), order(n), cursor(boxes.size());
    auto index = [](double x, double low, double high, int count) {
        if (count == 1 || low == high)
            return 0;
        long double unit = ((long double)x - low) / ((long double)high - low);
        return clamp(int(unit * count), 0, count - 1);
    };
    for (int i = 0; i < n; ++i) {
        int c = id[i] = index(double(points[i][1]), ymin, ymax, ny) * nx + index(double(points[i][0]), xmin, xmax, nx);
        ++boxes[c].end;
    }
    int offset = 0;
    for (int c = 0; c < (int)boxes.size(); ++c) {
        boxes[c].begin = cursor[c] = offset;
        offset += boxes[c].end;
        boxes[c].end = offset;
    }
    for (int i = 0; i < n; ++i)
        order[cursor[id[i]]++] = i;
    erase_if(boxes, [](auto& b) { return b.begin == b.end; });
    vector<double> x(n), y(n), nearest(n, numeric_limits<double>::infinity()), weights(n);
    for (auto& b : boxes) {
        b.lo[0] = b.hi[0] = double(points[order[b.begin]][0]);
        b.lo[1] = b.hi[1] = double(points[order[b.begin]][1]);
        for (int j = b.begin; j < b.end; ++j) {
            x[j] = double(points[order[j]][0]);
            y[j] = double(points[order[j]][1]);
            b.lo[0] = min(b.lo[0], x[j]);
            b.hi[0] = max(b.hi[0], x[j]);
            b.lo[1] = min(b.lo[1], y[j]);
            b.hi[1] = max(b.hi[1], y[j]);
        }
    }
    const int chunks = (n - 1) / block + 1;
    size_t base = bit_ceil((size_t)chunks);
    vector<long double> sums(2 * base);
    vector<int> dirty, mark(chunks, -1);
    vector<bool> selected(n);
    vector<vector<double>> centers;
    centers.reserve(k);
    Random random(seed);
    int pick = random.randrange(n);
    long double divisor = 1;
    auto square = [](double t) { return simd_vec_detail::round_product(t * t); };
    for (int step = 0; step < k; ++step) {
        if (stop())
            return {};
        const double cx = double(points[pick][0]), cy = double(points[pick][1]);
        centers.push_back({cx, cy});
        selected[pick] = true;
        if (step + 1 == k)
            break;
        dirty.clear();
        for (auto& b : boxes) {
            double ax = clamp(cx, b.lo[0], b.hi[0]) - cx, ay = clamp(cy, b.lo[1], b.hi[1]) - cy;
            if (b.begin == b.end || (step && square(ax) + square(ay) >= b.maximum))
                continue;
            double maximum = 0;
            for (int j = b.begin; j < b.end; ++j) {
                double sq = square(cx - x[j]) + square(cy - y[j]);
                if (step == 0 && !isfinite(sq))
                    throw overflow_error("K-means++: squared distance overflow");
                if (sq < nearest[j]) {
                    nearest[j] = weights[order[j]] = sq;
                    int c = order[j] / block;
                    if (mark[c] != step) {
                        mark[c] = step;
                        dirty.push_back(c);
                    }
                }
                maximum = max(maximum, nearest[j]);
            }
            b.maximum = maximum;
        }
        bool rebuild = dirty.size() > base / 8;
        for (int c : dirty) {
            int begin = c * block, end = begin + min(block, n - begin);
            long double weight = 0;
            if (divisor == 1)
                for (int i = begin; i < end; ++i)
                    weight += weights[i];
            else
                for (int i = begin; i < end; ++i)
                    weight += weights[i] / divisor;
            size_t v = base + c;
            sums[v] = weight;
            if (!rebuild)
                while (v > 1) {
                    v /= 2;
                    sums[v] = sums[2 * v] + sums[2 * v + 1];
                }
        }
        if (rebuild)
            for (size_t v = base - 1; v > 0; --v)
                sums[v] = sums[2 * v] + sums[2 * v + 1];
        if (!isfinite(sums[1]) || (sums[1] == 0 && divisor != 1)) {
            double maximum = *max_element(weights.begin(), weights.end());
            if (!isfinite(maximum))
                throw overflow_error("K-means++: nonfinite weight");
            divisor = maximum > 0 ? maximum : 1;
            fill(sums.begin(), sums.end(), 0);
            for (int i = 0; i < n; ++i)
                sums[base + i / block] += weights[i] / divisor;
            for (size_t v = base - 1; v; --v)
                sums[v] = sums[2 * v] + sums[2 * v + 1];
        }
        if (sums[1] == 0) {
            int count = centers.size();
            if (!draw_zero_weight_points(selected, n - count, k - count, random, stop, [&](int i) {
                    centers.push_back({double(points[i][0]), double(points[i][1])});
                }))
                return {};
            break;
        }
        if (!isfinite(sums[1]))
            throw overflow_error("K-means++: weight sum overflow");
        auto draw = [&] {
            long double target = (double)(random.rand_u64() >> 11) / 9007199254740992.0 * sums[1];
            size_t v = 1;
            while (v < base) {
                v *= 2;
                if (sums[v + 1] > 0 && target >= sums[v]) {
                    target -= sums[v];
                    ++v;
                }
            }
            int begin = (int)(v - base) * block, end = begin + min(block, n - begin);
            int pick = -1;
            for (int i = begin; i < end; ++i)
                if (weights[i] > 0) {
                    pick = i;
                    long double w = divisor == 1 ? weights[i] : weights[i] / divisor;
                    if (target < w)
                        break;
                    target -= w;
                }
            if (pick < 0)
                throw logic_error("K-means++: empty weight interval");
            return pick;
        };
        pick = greedy_candidate(points, weights, draw, trials, sample_size, stop);
        if (pick < 0)
            return {};
    }
    return centers;
}
}
