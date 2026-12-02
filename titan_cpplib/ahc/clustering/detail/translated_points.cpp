/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/translated_points.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>
using namespace std;

namespace titan23::euclidean_kmeans_detail {
// 原点からの距離に比べて狭い範囲に集まる座標を、近くの 2 冪の倍数を原点にして扱う
struct TranslatedPoints {
    vector<double> origin, coordinates;
    vector<span<const double>> views;
    TranslatedPoints() = default;
    TranslatedPoints(const TranslatedPoints&) = delete;
    TranslatedPoints& operator=(const TranslatedPoints&) = delete;
    TranslatedPoints(TranslatedPoints&&) = default;
    TranslatedPoints& operator=(TranslatedPoints&&) = default;

    template <class Point> static optional<TranslatedPoints> make(const vector<Point>& points) {
        int n = points.size(), d = points[0].size(), sample = min(12, n);
        double location = 0, range = 0;
        for (int a = 0; a < d; ++a)
            location = max(location, abs(double(points[0][a])));
        if (location == 0)
            return nullopt;
        for (int j = 0; j < sample; ++j) {
            const auto& point = points[(long long)j * n / sample];
            for (int a = 0; a < d; ++a)
                range = max(range, abs(double(point[a]) - double(points[0][a])));
        }
        if (!(range < location / 256))
            return nullopt;
        for (const auto& point : points)
            for (int a = 0; a < d; ++a)
                range = max(range, abs(double(point[a]) - double(points[0][a])));
        if (!(range < location / 256))
            return nullopt;
        TranslatedPoints t;
        t.origin.resize(d);
        double unit = range > 0 ? scalbn(1., clamp(ilogb(range) + 4, -1074, 1023)) : 1.;
        for (int a = 0; a < d; ++a) {
            double x = double(points[0][a]);
            if (abs(x) / 32 > range || !range) {
                double anchor = range > 0 ? x - remainder(x, unit) : x;
                t.origin[a] = isfinite(anchor) ? anchor : x;
            }
        }
        if (points.size() > t.coordinates.max_size() / d)
            throw length_error("euclidean k-means: coordinate array too large");
        t.coordinates.resize(points.size() * d);
        t.views.reserve(n);
        for (int i = 0; i < n; ++i) {
            double* x = t.coordinates.data() + (size_t)i * d;
            for (int a = 0; a < d; ++a)
                x[a] = double(points[i][a]) - t.origin[a];
            t.views.emplace_back(x, d);
        }
        return t;
    }

    template <class Points, class Result> void restore(const Points& points, Result& result) const {
        bool rounded = false;
        for (auto& center : result.centers)
            for (size_t a = 0; a < origin.size(); ++a) {
                double relative = center[a];
                center[a] += origin[a];
                rounded |= center[a] - origin[a] != relative;
            }
        double sum = 0;
        for (size_t i = 0; i < points.size(); ++i) {
            double value = 0;
            for (size_t a = 0; a < origin.size(); ++a) {
                double v = double(points[i][a]) - result.centers[result.labels[i]][a];
                value += v * v;
            }
            sum += value;
        }
        if (!isfinite(sum))
            throw overflow_error("euclidean k-means: nonfinite total cost");
        result.total_cost = sum;
        if (rounded && sum > 0)
            result.converged = false;
    }
};
}
