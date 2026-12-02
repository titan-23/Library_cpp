/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/center_grid_2d.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
#include "titan_cpplib/others/simd_int.cpp"
using namespace std;

namespace titan23::kmeans_detail {
class CenterGrid2D {
    struct Entry {
        double x, y;
        int id;
    };
    vector<vector<Entry>> cells;
    vector<double> edges_x, edges_y;
    vector<int> cell_id, position;
    size_t stored_capacity = 0;
    int width = 0, height = 0;
    double origin_x = 0, origin_y = 0, inverse_x = 0, inverse_y = 0;
    static double square(double x) { return simd_vec_detail::round_product(x * x); }

    static int band(const vector<double>& edges, double value, double origin, double inverse) {
        if (edges.empty())
            return 0;
        if (inverse > 0) {
            double t = (value - origin) * inverse;
            int last = edges.size();
            int guess = !(t > 0) ? 0 : t >= last ? last : int(t);
            if (in_band(edges, value, guess))
                return guess;
        }
        return upper_bound(edges.begin(), edges.end(), value) - edges.begin();
    }
    static bool in_band(const vector<double>& edges, double value, int c) {
        return (!c || value >= edges[c - 1]) && (c == (int)edges.size() || value < edges[c]);
    }

    template <class Bound, class Visit> void visit(double x, double y, Bound bound, Visit offer) const {
        int lx = band(edges_x, x, origin_x, inverse_x), rx = lx, ly = band(edges_y, y, origin_y, inverse_y), ry = ly;
        auto cell = [&](int bx, int by) {
            for (const auto& entry : cells[by * width + bx])
                offer(entry);
        };
        cell(lx, ly);
        for (;;) {
            double limit = bound();
            bool l = lx > 0 && square(x - edges_x[lx - 1]) <= limit;
            bool r = rx + 1 < width && square(edges_x[rx] - x) <= limit;
            bool b = ly > 0 && square(y - edges_y[ly - 1]) <= limit;
            bool t = ry + 1 < height && square(edges_y[ry] - y) <= limit;
            if (!l && !r && !b && !t)
                return;
            if (l) {
                --lx;
                for (int j = ly; j <= ry; ++j)
                    cell(lx, j);
            }
            if (r) {
                ++rx;
                for (int j = ly; j <= ry; ++j)
                    cell(rx, j);
            }
            if (b) {
                --ly;
                for (int j = lx; j <= rx; ++j)
                    cell(j, ly);
            }
            if (t) {
                ++ry;
                for (int j = lx; j <= rx; ++j)
                    cell(j, ry);
            }
        }
    }

    template <bool Two>
    void scan(double x, double y, int start, double start_sq, int& id, double& first, double& second) const {
        visit(
            x, y, [&] { return Two ? min(second, max(start_sq, first)) : first; },
            [&](const Entry& e) {
                if constexpr (Two)
                    if (e.id == start)
                        return;
                double sq = square(x - e.x) + square(y - e.y);
                if (sq < first || (sq == first && (id < 0 || e.id < id))) {
                    if constexpr (Two)
                        second = first;
                    first = sq;
                    id = e.id;
                } else if constexpr (Two)
                    second = min(second, sq);
            });
    }

public:
    /// @brief 平面上の全中心を格子に登録する
    template <class Center> void assign(const vector<Center>& centers) {
        int k = centers.size();
        double xmin = centers[0][0], xmax = xmin, ymin = centers[0][1], ymax = ymin;
        for (const auto& c : centers) {
            xmin = min(xmin, double(c[0]));
            xmax = max(xmax, double(c[0]));
            ymin = min(ymin, double(c[1]));
            ymax = max(ymax, double(c[1]));
        }
        double dx = xmax - xmin, dy = ymax - ymin;
        int target = max(1, k / 6);
        double aspect = dy == 0 ? double(target) : dx / dy;
        if (!isfinite(aspect))
            aspect = 1;
        aspect = clamp(aspect, 1.0 / target, double(target));
        width = clamp(int(sqrt(target * aspect) + 0.5), 1, target);
        height = max(1, (target + width - 1) / width);
        origin_x = xmin;
        origin_y = ymin;
        inverse_x = dx > 0 ? width / dx : 0;
        inverse_y = dy > 0 ? height / dy : 0;
        if (!isfinite(inverse_x))
            inverse_x = 0;
        if (!isfinite(inverse_y))
            inverse_y = 0;
        edges_x.resize(width - 1);
        edges_y.resize(height - 1);
        for (int i = 1; i < width; ++i)
            edges_x[i - 1] = lerp(xmin, xmax, double(i) / width);
        for (int i = 1; i < height; ++i)
            edges_y[i - 1] = lerp(ymin, ymax, double(i) / height);
        if (stored_capacity > 4 * (size_t)k)
            cells.clear();
        cells.resize((size_t)width * height);
        stored_capacity = 0;
        for (auto& bucket : cells) {
            bucket.clear();
            stored_capacity += bucket.capacity();
        }
        cell_id.resize(k);
        position.resize(k);
        for (int i = 0; i < k; ++i) {
            double x = centers[i][0], y = centers[i][1];
            int c = band(edges_y, y, origin_y, inverse_y) * width + band(edges_x, x, origin_x, inverse_x);
            cell_id[i] = c;
            position[i] = cells[c].size();
            size_t capacity = cells[c].capacity();
            cells[c].push_back({x, y, i});
            stored_capacity += cells[c].capacity() - capacity;
        }
    }
    /// @brief 中心 i の座標を変更する
    void update(int i, double x, double y) {
        int old = cell_id[i];
        if (in_band(edges_x, x, old % width) && in_band(edges_y, y, old / width)) {
            cells[old][position[i]] = {x, y, i};
            return;
        }
        int c = band(edges_y, y, origin_y, inverse_y) * width + band(edges_x, x, origin_x, inverse_x);
        int target_position = cells[c].size();
        size_t capacity = cells[c].capacity();
        cells[c].push_back({x, y, i});
        stored_capacity += cells[c].capacity() - capacity;
        int pos = position[i];
        auto& bucket = cells[old];
        bucket[pos] = bucket.back();
        position[bucket[pos].id] = pos;
        bucket.pop_back();
        cell_id[i] = c;
        position[i] = target_position;
        if (stored_capacity > 8 * cell_id.size()) {
            stored_capacity = 0;
            for (auto& b : cells) {
                if (b.capacity() > 2 * b.size() + 8)
                    vector<Entry>(b).swap(b);
                stored_capacity += b.capacity();
            }
        }
    }
    /// @brief 最も近い中心の番号と二乗距離を返す
    pair<int, double> nearest_squared(const double* point) const {
        int id = -1;
        double first = numeric_limits<double>::infinity(), second = first;
        scan<false>(point[0], point[1], -1, first, id, first, second);
        return {id < 0 ? 0 : id, first};
    }
    /// @brief 点数補正を掛けた移動先を求める。重みが 1/2 未満の中心は先にすべて調べる
    pair<int, double> weighted_destination(const double* point, int owner, double leave, const vector<double>& weights,
                                           const vector<int>& light) const {
        double x = point[0], y = point[1];
        const auto& old = cells[cell_id[owner]][position[owner]];
        double raw = square(x - old.x) + square(y - old.y);
        double best = leave * raw;
        int chosen = owner;
        if (!leave || !raw)
            return {chosen, raw};
        auto offer = [&](const Entry& e) {
            if (e.id == owner || !isfinite(weights[e.id]))
                return;
            double sq = square(x - e.x) + square(y - e.y), value = weights[e.id] * sq;
            if (value < best || (value == best && chosen != owner && e.id < chosen)) {
                best = value;
                raw = sq;
                chosen = e.id;
            }
        };
        for (int c : light)
            offer(cells[cell_id[c]][position[c]]);
        visit(
            x, y, [&] { return 2 * nextafter(best, numeric_limits<double>::infinity()); },
            [&](const Entry& e) {
                if (weights[e.id] >= .5)
                    offer(e);
            });
        return {chosen, raw};
    }
    /// @brief 指定した中心を除き、最小のユークリッド距離を返す
    template <class Metric> double nearest_other_distance(double x, double y, int exclude, Metric metric) const {
        double best = numeric_limits<double>::infinity(), limit = best;
        visit(
            x, y, [&] { return limit; },
            [&](const Entry& e) {
                if (e.id == exclude)
                    return;
                double v = metric(e.id);
                if (v < best) {
                    best = v;
                    limit = square(nextafter(best, numeric_limits<double>::infinity()));
                }
            });
        return best;
    }
    /// @brief 最近と 2 番目の中心番号と二乗距離を求める
    void nearest_pair(const double* point, int& first_id, double& first, int& second_id, double& second) const {
        first_id = second_id = -1;
        first = second = numeric_limits<double>::infinity();
        visit(
            point[0], point[1], [&] { return second; },
            [&](const Entry& e) {
                double sq = square(point[0] - e.x) + square(point[1] - e.y);
                if (sq < first || (sq == first && (first_id < 0 || e.id < first_id))) {
                    second = first;
                    second_id = first_id;
                    first = sq;
                    first_id = e.id;
                } else if (sq < second || (sq == second && (second_id < 0 || e.id < second_id))) {
                    second = sq;
                    second_id = e.id;
                }
            });
    }
    // 各中心の距離に掛ける係数が 1/2 以上のとき、2 倍した現在コストを枝刈りに使用できる。
    /// @brief Hartigan 法でコストが最小になる移動先を調べる
    template <class Evaluate>
    int hartigan_destination(double x, double y, int source, double best, Evaluate evaluate) const {
        int result = source;
        visit(
            x, y, [&] { return 2 * nextafter(best, numeric_limits<double>::infinity()); },
            [&](const Entry& entry) {
                if (entry.id == source)
                    return;
                double value = evaluate(entry.id);
                if (value < best || (value == best && result != source && entry.id < result)) {
                    result = entry.id;
                    best = value;
                }
            });
        return result;
    }
    /// @brief 指定した中心を除き、最近中心の番号を返す
    int nearest_other(const double* point, int exclude) const {
        int id = -1;
        double first = numeric_limits<double>::infinity(), second = first;
        scan<true>(point[0], point[1], exclude, 0, id, first, second);
        return id;
    }
    /// @brief 現在の中心を同点時に優先し、上位 2 距離を求める。丸めで順位が定まらない場合は false
    bool nearest_two(const double* point, int start, double current, int& best, double& nearest, double& second) const {
        int id = -1;
        double sq = numeric_limits<double>::infinity(), sq2 = sq;
        double start_sq = square(nextafter(current, numeric_limits<double>::infinity()));
        scan<true>(point[0], point[1], start, start_sq, id, sq, sq2);
        double other = sqrt(sq);
        if (other >= current) {
            best = start;
            nearest = current;
            second = other;
            return true;
        }
        double next = sqrt(sq2);
        if (other == next)
            return false;
        best = id;
        nearest = other;
        second = min(next, current);
        return true;
    }
};
}
