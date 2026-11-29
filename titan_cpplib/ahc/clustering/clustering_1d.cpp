/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_1d.cpp
#pragma once
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include "titan_cpplib/ahc/clustering/cluster_size_range.cpp"
#include "titan_cpplib/ahc/clustering/clustering_size_order.cpp"
using namespace std;

namespace titan23 {
template <class Center, class Cost> struct IntervalClusteringResult {
    vector<int> labels, cluster_sizes;
    vector<Center> centers;
    Cost total_cost{};
};

namespace interval_clustering_detail {
template <class T> vector<int> sorted_order(const vector<T>& x) {
    static_assert(is_arithmetic_v<T> && !is_same_v<T, bool>);
    if (x.empty() || x.size() > (size_t)numeric_limits<int>::max())
        throw invalid_argument("clustering_1d: invalid point count");
    if constexpr (is_floating_point_v<T>)
        for (T v : x)
            if (!isfinite(v))
                throw invalid_argument("clustering_1d: nonfinite coordinate");
    vector<int> order(x.size());
    iota(order.begin(), order.end(), 0);
    if (!is_sorted(x.begin(), x.end()))
        sort(order.begin(), order.end(), [&](int a, int b) { return x[a] < x[b] || (x[a] == x[b] && a < b); });
    return order;
}

// 区間コストの Monge 性を利用し、各行の最小列を求める。列・行の番号はともに昇順。
template <class Better>
void row_minima(int first, int count, int64_t step, const vector<int>& cols, int* output, int origin, Better& better) {
    vector<int> reduced;
    reduced.reserve(min<size_t>(count, cols.size()));
    for (int c : cols) {
        while (!reduced.empty()) {
            int row = first + (reduced.size() - 1) * step;
            if (!better(row, reduced.back(), c))
                break;
            reduced.pop_back();
        }
        if ((int)reduced.size() < count)
            reduced.push_back(c);
    }
    if (count >= 2)
        row_minima(first + step, count / 2, step * 2, reduced, output, origin, better);
    size_t lo = 0;
    for (int64_t i = 0; i < count; i += 2) {
        int row = first + i * step;
        size_t hi = lo;
        if (i + 1 < count) {
            int next = output[row + step - origin];
            while (reduced[hi] != next)
                ++hi;
        } else
            hi = reduced.size() - 1;
        int best = reduced[lo];
        for (size_t j = lo + 1; j <= hi; ++j)
            if (better(row, best, reduced[j]))
                best = reduced[j];
        output[row - origin] = best;
        lo = hi;
    }
}

template <class Value> struct Band {
    int lo = 0;
    vector<Value> v;
    const Value& operator[](int i) const { return v[i - lo]; }
    int hi() const { return lo + ((int)v.size() - 1); }
};
struct Trace {
    int lo;
    vector<int> split;
};

template <class Value, class Interval>
Band<Value> layer(const Band<Value>& previous, int lo, int hi, int low, int high, Interval interval,
                  vector<int>& split) {
    Band<Value> next{lo, vector<Value>((size_t)hi - lo + 1)};
    split.resize(next.v.size());
    auto eval = [&](int row, int col) -> Value { return previous[col] + interval(row, col); };
    auto choose = [&](int row, int a, int b) {
        // a<b。許容列の左右の境界が行番号とともに右へ移るため、この順序でも全単調である。
        if (b > row - low)
            return false;
        if (a < row - high)
            return true;
        return eval(row, b) < eval(row, a);
    };
    if (high - low <= 5 || previous.v.size() <= 5 || next.v.size() <= 2) {
        for (size_t i = 0; i < next.v.size(); ++i) {
            int row = lo + (int)i;
            int start = max(previous.lo, row - high), end = min(previous.hi(), row - low);
            int best = start;
            Value value = eval(row, best);
            for (int col = start + 1; col <= end; ++col) {
                Value v = eval(row, col);
                if (v < value) {
                    value = v;
                    best = col;
                }
            }
            split[row - lo] = best;
            next.v[row - lo] = value;
        }
    } else {
        vector<int> cols(previous.v.size());
        iota(cols.begin(), cols.end(), previous.lo);
        row_minima(lo, next.v.size(), 1, cols, split.data(), lo, choose);
        for (size_t i = 0; i < next.v.size(); ++i)
            next.v[i] = eval(lo + (int)i, split[i]);
    }
    return next;
}

// 前半または後半の群を処理して、端から何点使用するかごとの最小コストを返す。
template <class Cost>
auto profile(int left, int right, int g0, int g1, int layers, bool reverse, const vector<ClusterSizeRange>& limits,
             Cost& cost, vector<Trace>* trace) {
    using Value = decltype(cost(left, right));
    int n = right - left;
    long long processed_lo = 0, processed_hi = 0, rest_lo = 0, rest_hi = 0;
    for (int g = g0; g < g1; ++g) {
        rest_lo += limits[g].lower;
        rest_hi += limits[g].upper;
    }
    Band<Value> previous{0, {Value(0)}};
    for (int level = 0; level < layers; ++level) {
        auto [low, high] = limits[reverse ? g1 - 1 - level : g0 + level];
        processed_lo += low;
        processed_hi += high;
        rest_lo -= low;
        rest_hi -= high;
        int lo = max(processed_lo, n - rest_hi), hi = min(processed_hi, n - rest_lo);
        vector<int> split;
        auto next = layer(
            previous, lo, hi, low, high,
            [&](int row, int col) { return reverse ? cost(right - row, right - col) : cost(left + col, left + row); },
            split);
        if (trace)
            trace->push_back({lo, move(split)});
        previous = move(next);
    }
    return previous;
}

template <class Cost> vector<int> boundaries(int n, const vector<ClusterSizeRange>& limits, Cost cost) {
    int k = limits.size();
    vector<int> ends((size_t)k + 1);
    ends[k] = n;
    auto recover = [&](auto&& self, int l, int r, int g0, int g1) -> void {
        ends[g0] = l;
        ends[g1] = r;
        if (g1 - g0 == 1)
            return;
        long long lo = 0, hi = 0;
        for (int g = g0; g < g1; ++g) {
            lo += limits[g].lower;
            hi += limits[g].upper;
        }
        if (lo == r - l || hi == r - l) {
            for (int g = g0; g < g1; ++g)
                ends[g + 1] = ends[g] + (lo == r - l ? limits[g].lower : limits[g].upper);
            return;
        }
        // 上下限から各層で到達できる点数の幅を求める。狭い表なら分割位置を保存する。
        long long pl = 0, ph = 0, states = 0;
        for (int g = g0; g < g1; ++g) {
            pl += limits[g].lower;
            ph += limits[g].upper;
            states += min(ph, (r - l) - (lo - pl)) - max(pl, (r - l) - (hi - ph)) + 1;
        }
        if (states <= 1000000) {
            vector<Trace> trace;
            profile(l, r, g0, g1, g1 - g0, false, limits, cost, &trace);
            int cur = r - l;
            for (int g = g1; g > g0; --g) {
                const auto& layer = trace[g - g0 - 1];
                cur = layer.split[cur - layer.lo];
                ends[g - 1] = l + cur;
            }
            return;
        }
        int mid = g0 + (g1 - g0) / 2, count = 0;
        {
            auto f = profile(l, r, g0, g1, mid - g0, false, limits, cost, nullptr);
            auto b = profile(l, r, g0, g1, g1 - mid, true, limits, cost, nullptr);
            int first = max(f.lo, r - l - b.hi()), last = min(f.hi(), r - l - b.lo);
            count = first;
            auto best = f[first] + b[r - l - first];
            for (int i = first + 1; i <= last; ++i) {
                auto value = f[i] + b[r - l - i];
                if (value < best) {
                    best = value;
                    count = i;
                }
            }
        }
        self(self, l, l + count, g0, mid);
        self(self, l + count, r, mid, g1);
    };
    recover(recover, 0, n, 0, k);
    return ends;
}

// 実行可能な境界を中心に各層の区間を限定する。幅を広げると、前回の解を常に含む。
template <class Cost>
vector<int> corridor(const vector<int>& center, const vector<ClusterSizeRange>& ranges, int width, Cost cost) {
    int k = ranges.size(), n = center.back();
    vector<int> lo((size_t)k + 1), hi((size_t)k + 1);
    for (int c = 1; c < k; ++c) {
        lo[c] = max(lo[c - 1] + ranges[c - 1].lower, max(0, center[c] - width));
        hi[c] =
            min<long long>((long long)hi[c - 1] + ranges[c - 1].upper, min<long long>(n, (long long)center[c] + width));
    }
    lo[k] = hi[k] = n;
    for (int c = k - 1; c >= 0; --c) {
        lo[c] = max(lo[c], lo[c + 1] - ranges[c].upper);
        hi[c] = min(hi[c], hi[c + 1] - ranges[c].lower);
    }
    using Value = decltype(cost(0, n));
    Band<Value> prior{0, {Value(0)}};
    vector<vector<int>> trace(k);
    for (int c = 0; c < k; ++c) {
        auto r = ranges[c];
        prior = layer(
            prior, lo[c + 1], hi[c + 1], r.lower, r.upper, [&](int row, int col) { return cost(col, row); }, trace[c]);
    }
    vector<int> ends((size_t)k + 1);
    ends[k] = n;
    for (int c = k - 1; c >= 0; --c)
        ends[c] = trace[c][ends[c + 1] - lo[c + 1]];
    return ends;
}

template <class Value> struct PenalizedPartition {
    vector<int> ends;
    Value within = 0;
};

// 1 区間につき penalty を加えた最短路。新しい始点が古い始点に勝つ終点は接尾区間になる。
template <class Cost, class Stop>
auto penalized_partition(int n, ClusterSizeRange bound, Cost cost, decltype(cost(0, n)) numerator, int denominator,
                         Stop stop) -> PenalizedPartition<decltype(cost(0, n))> {
    using Value = decltype(cost(0, n));
    struct Candidate {
        int from, first;
    };
    vector<Candidate> queue;
    queue.reserve((size_t)n + 1);
    size_t head = 0;
    vector<Value> sum((size_t)n + 1);
    vector<int> groups((size_t)n + 1, -1), parent((size_t)n + 1);
    groups[0] = 0;
    auto wins = [&](int old, int next, int end) {
        Value change = (sum[next] - sum[old]) + (cost(next, end) - cost(old, end));
        if constexpr (is_floating_point_v<Value>)
            change += (numerator / denominator) * (groups[next] - groups[old]);
        else
            change = change * denominator + numerator * (groups[next] - groups[old]);
        return change < 0 || (change == 0 && groups[next] < groups[old]);
    };
    for (int64_t row = 1; row <= n; ++row) {
        int r = row;
        if ((r & 63) == 0 && stop())
            return {};
        while (head < queue.size() && r - queue[head].from > bound.upper)
            ++head;
        while (head + 1 < queue.size() && queue[head + 1].first <= r)
            ++head;
        int next = r - bound.lower;
        if (next >= 0 && groups[next] >= 0) {
            int start = r;
            bool useful = true;
            while (queue.size() > head) {
                auto last = queue.back();
                int first = max(r, last.first);
                if (wins(last.from, next, first)) {
                    queue.pop_back();
                    continue;
                }
                int end = (int)min<int64_t>(n, (int64_t)last.from + bound.upper);
                if (!wins(last.from, next, end)) {
                    if (end == n)
                        useful = false;
                    else
                        start = end + 1;
                } else {
                    int lo = first, hi = end;
                    while (hi - lo > 1) {
                        int mid = lo + (hi - lo) / 2;
                        if (wins(last.from, next, mid))
                            hi = mid;
                        else
                            lo = mid;
                    }
                    start = hi;
                }
                break;
            }
            if (useful)
                queue.push_back({next, start});
        }
        if (head == queue.size() || queue[head].first > r)
            continue;
        int left = queue[head].from;
        sum[r] = sum[left] + cost(left, r);
        groups[r] = groups[left] + 1;
        parent[r] = left;
    }
    if (groups[n] < 0)
        return {};
    vector<int> ends((size_t)groups[n] + 1);
    for (int j = groups[n], r = n; j > 0; --j) {
        ends[j] = r;
        r = parent[r];
    }
    return {move(ends), sum[n]};
}

inline bool use_regularization(int n, int k, ClusterSizeRange bound) {
    if (k < 40 || bound.lower == bound.upper || (int64_t)k * bound.lower > n || (int64_t)k * bound.upper < n)
        return false;
    int64_t states = 0;
    for (int64_t j = 1; j <= k; ++j) {
        int64_t lo = max(j * bound.lower, n - (k - j) * bound.upper);
        int64_t hi = min(j * bound.upper, n - (k - j) * bound.lower);
        states += hi - lo + 1;
        if (states >= 16LL * n)
            return true;
    }
    return false;
}

// ペナルティ付き最適分割の組数が k なら、同じ組数を持つどの分割よりも区間コストが小さいか等しい。
template <class Cost, class Stop>
vector<int> regularized_boundaries(int n, int k, ClusterSizeRange bound, Cost cost, Stop stop) {
    vector<int> initial((size_t)k + 1);
    using Value = decltype(cost(0, n));
    Value within = 0;
    for (int64_t j = 1; j <= k; ++j) {
        initial[j] = (int)((int64_t)j * n / k);
        within += cost(initial[j - 1], initial[j]);
    }
    if (within == 0)
        return initial;
    if constexpr (!is_floating_point_v<Value>) {
        // 区間コストが整数なら、2 つの解の目的値が一致するペナルティを分子と分母に分けて扱える。
        struct Sample {
            int count;
            Value within;
        };
        Sample left{}, right{};
        Value full = cost(0, n);
        Value numerator = min(full + 1, 2 * within / k + 1);
        int denominator = 1;
        for (int round = 0; round < 16 && !stop(); ++round) {
            auto solution = penalized_partition(n, bound, cost, numerator, denominator, stop);
            if (solution.ends.empty())
                return {};
            int count = (int)(solution.ends.size() - 1);
            if (count == k)
                return move(solution.ends);
            if ((within - solution.within) * denominator + numerator * (k - count) == 0)
                return initial;
            auto& side = count > k ? left : right;
            if (side.count == count)
                return {};
            side = {count, solution.within};
            if (left.count && right.count) {
                numerator = right.within - left.within;
                denominator = left.count - right.count;
                if (numerator < 0 || denominator <= 0)
                    return {};
            } else {
                numerator = left.count ? full + 1 : 0;
                denominator = 1;
            }
        }
        return {};
    } else {
        if (!isfinite(within))
            return {};
        struct Sample {
            long double price, within;
            int count;
        };
        Sample left{0, 0, 0}, right{0, 0, 0};
        long double price = within / k * 2;
        for (int round = 0; round < 16 && !stop(); ++round) {
            auto solution = penalized_partition(n, bound, cost, price, 1, stop);
            if (solution.ends.empty())
                return {};
            int count = (int)(solution.ends.size() - 1);
            if (count == k)
                return move(solution.ends);
            auto& side = count > k ? left : right;
            side = {price, solution.within, count};
            if (left.count && right.count) {
                if (!(left.price < right.price) || left.count <= right.count)
                    return {};
                long double next = (right.within - left.within) / (left.count - right.count);
                if (!(left.price < next && next < right.price))
                    next = midpoint(left.price, right.price);
                if (next == price || next == left.price || next == right.price)
                    return {};
                price = next;
            } else {
                long double ratio = (long double)count / k;
                long double factor = ratio * ratio * ratio;
                price *= count > k ? clamp(factor, 1.5L, 256.0L) : clamp(factor, 1 / 256.0L, 2 / 3.0L);
                if (!isfinite(price) || price == 0)
                    return {};
            }
        }
        return {};
    }
}

// 近い累積和どうしの差を避けるための区間集計。必要になった時点で構築する。
template <bool Scatter> class StableMoments {
    const vector<long double>& x;
    struct Moment {
        int anchor = 0, count = 0;
        long double offset = 0, scatter = 0;
    };
    vector<Moment> tree;
    size_t base = 0;
    Moment merge(Moment a, Moment b) const {
        if (!a.count)
            return b;
        if (!b.count)
            return a;
        long double shift = (x[b.anchor] - x[a.anchor]) + (b.offset - a.offset);
        int total = a.count + b.count;
        long double fraction = (long double)b.count / total;
        long double scatter = 0;
        if constexpr (Scatter) {
            long double weight = a.count * fraction;
            scatter = a.scatter + b.scatter + (weight < 1 ? (shift * weight) * shift : (shift * shift) * weight);
            if (!isfinite(scatter))
                scatter = numeric_limits<long double>::infinity();
        }
        return {a.anchor, total, a.offset + shift * fraction, scatter};
    }

public:
    explicit StableMoments(const vector<long double>& values) : x(values) {}
    Moment range(int l, int r) {
        if (tree.empty()) {
            base = bit_ceil(x.size());
            tree.resize(2 * base);
            for (size_t i = 0; i < x.size(); ++i)
                tree[base + i] = {(int)i, 1, 0, 0};
            for (size_t v = base - 1; v; --v)
                tree[v] = merge(tree[2 * v], tree[2 * v + 1]);
        }
        Moment a, b;
        for (size_t i = base + l, j = base + r; i < j; i /= 2, j /= 2) {
            if (i & 1)
                a = merge(a, tree[i++]);
            if (j & 1)
                b = merge(tree[--j], b);
        }
        return merge(a, b);
    }
};

// 基準座標からの累積和を使い、桁落ちの大きい区間は分散の併合で計算する。
class Variance {
    const vector<long double>& x;
    vector<long double> sum, square_sum;
    StableMoments<true> stable;

public:
    explicit Variance(const vector<long double>& points)
        : x(points), sum(x.size() + 1), square_sum(x.size() + 1), stable(points) {
        long double origin = x[x.size() / 2], s = 0, q = 0, sc = 0, qc = 0;
        for (size_t i = 0; i < x.size(); ++i) {
            long double value = x[i] - origin, v = value - sc, ns = s + v;
            sc = (ns - s) - v;
            s = ns;
            v = value * value - qc;
            long double nq = q + v;
            qc = (nq - q) - v;
            q = nq;
            sum[i + 1] = s;
            square_sum[i + 1] = q;
        }
        // 累積二乗和があふれても、最適解に使う短い区間の分散は有限の場合がある。
    }
    long double operator()(int l, int r) {
        if (x[l] == x[r - 1])
            return 0;
        long double s = sum[r] - sum[l], q = square_sum[r] - square_sum[l];
        long double mean = s / (r - l), value = q - s * mean;
        long double scale = square_sum[r] + (abs(sum[r]) + abs(sum[l])) * abs(mean);
        if (value > scale * (65536 * numeric_limits<long double>::epsilon()))
            return value;
        return stable.range(l, r).scatter;
    }
};
template <class Cost> vector<int> fixed_count_boundaries(int n, const vector<ClusterSizeRange>& ranges, Cost cost) {
    int k = ranges.size();
    if (use_regularization(n, k, ranges[0]) && all_of(ranges.begin(), ranges.end(), [&](auto r) {
            return r.lower == ranges[0].lower && r.upper == ranges[0].upper;
        })) {
        auto ends = regularized_boundaries(n, k, ranges[0], cost, [] { return false; });
        if (!ends.empty())
            return ends;
    }
    return boundaries(n, ranges, cost);
}

inline IntervalClusteringResult<long double, long double> mean_result(const vector<long double>& sorted,
                                                                      const vector<int>& order, const vector<int>& ends,
                                                                      const vector<int>& group_order = {}) {
    int k = (int)(ends.size() - 1);
    IntervalClusteringResult<long double, long double> result;
    result.labels.resize(sorted.size());
    result.centers.resize(k);
    result.cluster_sizes.resize(k);
    for (int j = 0; j < k; ++j) {
        int c = group_order.empty() ? j : group_order[j], l = ends[j], r = ends[j + 1];
        long double offset = 0;
        for (int i = l; i < r; ++i) {
            result.labels[order[i]] = c;
            offset += sorted[i] - sorted[l];
        }
        offset /= r - l;
        result.centers[c] = sorted[l] + offset;
        result.cluster_sizes[c] = r - l;
        for (int i = l; i < r; ++i) {
            long double dx = (sorted[i] - sorted[l]) - offset;
            result.total_cost += dx * dx;
        }
    }
    if (!isfinite(result.total_cost))
        throw overflow_error("kmeans_1d: nonfinite cost");
    return result;
}

}

/// @brief 座標昇順のクラスタに指定した点数範囲を課し、区間内二乗誤差和を最小化する
template <class T>
IntervalClusteringResult<long double, long double> kmeans_1d_ordered(const vector<T>& values,
                                                                     const vector<ClusterSizeRange>& ranges) {
    auto order = interval_clustering_detail::sorted_order(values);
    int n = order.size();
    check_clustering_size_ranges(n, ranges);
    vector<long double> x;
    x.reserve(n);
    for (int i : order)
        x.push_back(values[i]);
    interval_clustering_detail::Variance variance(x);
    auto cost = [&](int l, int r) { return variance(l, r); };
    auto ends = interval_clustering_detail::fixed_count_boundaries(n, ranges, cost);
    return interval_clustering_detail::mean_result(x, order, ends);
}

/// @brief 組数も選び、区間内二乗誤差和 + opening_cost × 組数を最小化する / total_cost は二乗誤差和
/// 各組の点数を bound 内に収める。ソート後 O(n log n) 回の区間コスト評価、O(n) メモリ
template <class T>
IntervalClusteringResult<long double, long double>
kmeans_1d_penalized(const vector<T>& values, long double opening_cost,
                    ClusterSizeRange bound = {1, numeric_limits<int>::max()}) {
    if (!isfinite(opening_cost) || opening_cost < 0)
        throw invalid_argument("kmeans_1d: invalid opening cost");
    auto order = interval_clustering_detail::sorted_order(values);
    int n = order.size();
    bound.upper = min(n, bound.upper);
    if (bound.lower <= 0 || bound.lower > bound.upper || (n - 1) / bound.upper + 1 > n / bound.lower)
        throw invalid_argument("kmeans_1d: infeasible size range");
    vector<long double> x;
    x.reserve(n);
    for (int i : order)
        x.push_back(values[i]);
    interval_clustering_detail::Variance variance(x);
    auto cost = [&](int l, int r) { return variance(l, r); };
    auto part = interval_clustering_detail::penalized_partition(n, bound, cost, opening_cost, 1, [] { return false; });
    return interval_clustering_detail::mean_result(x, order, part.ends);
}

/// @brief 1 次元の k-means を区間 DP で解く / 戻り値の所属は元の入力順
template <class T> auto kmeans_1d(const vector<T>& values, int k) {
    if (values.size() > (size_t)numeric_limits<int>::max())
        throw length_error("kmeans_1d: too many points");
    return kmeans_1d_ordered(values, make_clustering_size_ranges(k, values.size()));
}

/// @brief 座標昇順の各組に点数範囲を指定し、中央値までの距離の総和を最小化する / 整数座標は 128 bit 整数で評価する
template <class T> auto kmedians_1d_ordered(const vector<T>& values, const vector<ClusterSizeRange>& ranges) {
    auto order = interval_clustering_detail::sorted_order(values);
    int n = order.size(), k = ranges.size();
    check_clustering_size_ranges(n, ranges);
    using Cost = conditional_t<is_integral_v<T>, __int128, long double>;
    vector<Cost> sum((size_t)n + 1);
    vector<long double> sorted_float;
    if constexpr (!is_integral_v<T>) {
        sorted_float.reserve(n);
        for (int i : order)
            sorted_float.push_back(values[i]);
    }
    interval_clustering_detail::StableMoments<false> stable(sorted_float);
    Cost origin = values[order[n / 2]];
    for (int i = 0; i < n; ++i)
        sum[i + 1] = sum[i] + (Cost(values[order[i]]) - origin);
    auto cost = [&](int l, int r) -> Cost {
        if (values[order[l]] == values[order[r - 1]])
            return 0;
        int m = l + (r - l - 1) / 2;
        Cost median = Cost(values[order[m]]) - origin;
        Cost result = median * (m - l) - (sum[m] - sum[l]) + (sum[r] - sum[m]) - median * (r - m);
        if constexpr (!is_integral_v<T>) {
            long double scale = abs(median) * (r - l) + abs(sum[r]) + 2 * abs(sum[m]) + abs(sum[l]);
            if (!(result > scale * (65536 * numeric_limits<long double>::epsilon()))) {
                auto left = stable.range(l, m + 1), right = stable.range(m, r);
                auto distance = [&](auto moment) {
                    return moment.count * abs((sorted_float[m] - sorted_float[moment.anchor]) - moment.offset);
                };
                result = distance(left) + distance(right);
            }
        }
        return result;
    };
    auto ends = interval_clustering_detail::fixed_count_boundaries(n, ranges, cost);
    IntervalClusteringResult<T, Cost> result;
    result.labels.resize(n);
    for (int c = 0; c < k; ++c) {
        int l = ends[c], r = ends[c + 1];
        T median = values[order[l + (r - l - 1) / 2]];
        result.centers.push_back(median);
        result.cluster_sizes.push_back(r - l);
        for (int i = l; i < r; ++i) {
            result.labels[order[i]] = c;
            Cost diff = Cost(values[order[i]]) - Cost(median);
            result.total_cost += diff < 0 ? -diff : diff;
        }
    }
    if constexpr (!is_integral_v<T>)
        if (!isfinite(result.total_cost))
            throw overflow_error("kmedians_1d: nonfinite cost");
    return result;
}

/// @brief 1 次元の k-medians を区間 DP で解く / 整数座標は同点を含めて整数で比較する
template <class T> auto kmedians_1d(const vector<T>& values, int k) {
    if (values.size() > (size_t)numeric_limits<int>::max())
        throw length_error("kmedians_1d: too many points");
    return kmedians_1d_ordered(values, make_clustering_size_ranges(k, values.size()));
}

/// @brief サイズを指定し、各組を左右どの順に置くかも含めて 1 次元 k-means を最適化する
/// 異なるサイズの個数の組合せが state_limit を超えると nullopt
template <class T>
optional<IntervalClusteringResult<long double, long double>>
kmeans_1d_fixed_sizes(const vector<T>& values, const vector<int>& sizes, size_t state_limit) {
    auto sorted = interval_clustering_detail::sorted_order(values);
    int total = 0;
    for (int z : sizes) {
        if (z <= 0 || z > (int)values.size() - total)
            throw invalid_argument("kmeans_1d: invalid group size");
        total += z;
    }
    if (total != (long long)values.size())
        throw invalid_argument("kmeans_1d: sizes must sum to n");
    vector<long double> x;
    x.reserve(sorted.size());
    for (int i : sorted)
        x.push_back(values[i]);
    interval_clustering_detail::Variance variance(x);
    auto groups = clustering_size_order(
        sizes, [&](int l, int r) { return variance(l, r); }, state_limit);
    if (!groups)
        return nullopt;
    vector<int> ends(groups->size() + 1);
    for (size_t j = 0; j < groups->size(); ++j)
        ends[j + 1] = ends[j] + sizes[(*groups)[j]];
    return interval_clustering_detail::mean_result(x, sorted, ends, *groups);
}
}
