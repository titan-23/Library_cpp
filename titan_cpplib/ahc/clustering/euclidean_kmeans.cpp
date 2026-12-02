/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/euclidean_kmeans.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/kmeans_hamerly.cpp"
#include "titan_cpplib/ahc/clustering/detail/translated_points.cpp"
using namespace std;
namespace titan23 {
namespace euclidean_kmeans_detail {
struct SquaredDistance {
    // この定数が true の場合、K-means++ の初期化は同じ値を SIMD で求める
    static constexpr bool euclidean_squared = true;
    template <class Point, class Center>
    double operator()(const Point& point, const Center& center) const {
        double result = 0;
        for (size_t axis = 0; axis < center.size(); ++axis) {
            double difference = double(point[axis]) - double(center[axis]);
            result += difference * difference;
        }
        return result;
    }
};

struct Metric {
    // この定数が true の場合、Hamerly 法は同じ値を SIMD で求める
    static constexpr bool euclidean_metric = true;
    template <class Point, class Center>
    double operator()(const Point& point, const Center& center) const {
        return sqrt(SquaredDistance{}(point, center));
    }
};

struct Mean {
    // この定数が true の場合、中心の計算は点を番号の順に 1 回だけ参照して同じ値を求める
    static constexpr bool mean_center = true;
    template <class Point>
    vector<double> operator()(const vector<Point>& points, span<const int> members) const {
        vector<double> center(points[0].size());
        for (int i : members) for (size_t axis = 0; axis < center.size(); ++axis) center[axis] += double(points[i][axis]);
        for (double& value : center) value /= members.size();
        return center;
    }
};

template<class Point>
void check_points(const vector<Point>& points, size_t k) {
    kmeans_detail::check_lloyd_input(points.size(), k, 1);
    if (points[0].size() > (size_t)numeric_limits<int>::max()) throw length_error("euclidean k-means: too many dimensions");
    if (points[0].size() == 0) throw invalid_argument("euclidean k-means: dimension must be positive");
    for (const auto& point : points) {
        if (point.size() != points[0].size()) throw invalid_argument("euclidean k-means: dimensions must match");
        for (size_t axis = 0; axis < point.size(); ++axis) {
            if (!isfinite(double(point[axis]))) throw invalid_argument("euclidean k-means: coordinates must be finite doubles");
        }
    }
}
}

/// @brief 数値座標から K-means++ の初期中心を返す。trials > 1 なら D² 候補の誤差減少量を比較する
/// sample_size は候補評価の標本数。0 なら全点で比較する
template <class Point>
vector<vector<double>> kmeans_pp_centers(const vector<Point>& points, int k, uint32_t seed = 0, int trials = 1,
                                         int sample_size = 96) {
    using namespace euclidean_kmeans_detail;
    check_points(points, k);
    if (trials < 1 || sample_size < 0)
        throw invalid_argument("kmeans_pp_centers: invalid sampling options");
    SquaredDistance cost;
    Mean mean;
    return kmeans_detail::initialize_kmeans_pp<Point, vector<double>>(points, k, cost, mean, seed,
                                                                      kmeans_detail::NeverStop{}, trials, sample_size);
}

/// @brief 数値座標を二乗距離と平均でクラスタリングする / K-means++ 初期化と Hamerly 法
template<class Point>
auto kmeans_euclidean(const vector<Point>& points, int k, KMeansOptions options = {}) {
    using namespace euclidean_kmeans_detail;
    check_points(points, k);
    if (auto t = TranslatedPoints::make(points)) {
        auto result = kmeans_hamerly(t->views, k, SquaredDistance{}, Metric{}, Mean{}, options);
        t->restore(points, result);
        return result;
    }
    return kmeans_hamerly(points, k, SquaredDistance{}, Metric{}, Mean{}, options);
}
}
