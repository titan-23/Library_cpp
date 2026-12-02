/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_two_means.cpp
#pragma once
#include <chrono>
#include "titan_cpplib/ahc/clustering/hartigan.cpp"
#include "titan_cpplib/alg/random.cpp"
using namespace std;

namespace titan23 {
template <class Point> class ClusteringPairRefiner;
namespace clustering_search_detail {
template <class Point>
EuclideanClusteringResult solve_raw(const vector<Point>&, const vector<ClusterSizeRange>&, double, uint32_t,
                                    const vector<int>*, chrono::steady_clock::time_point, EuclideanClusteringResult*);
}
/// @brief 2 組の再分割で点列・射影・並べ替え用の領域を再利用する
class ClusteringTwoMeans {
    struct Vertex {
        double ux, uy, x, y;
    };
    struct Arc {
        Vertex a, b;
        double upper;
    };
    struct Projected {
        double value;
        int id;
        bool operator<(const Projected& b) const { return value > b.value || (value == b.value && id < b.id); }
    };
    vector<double> sites_, axis_, sum_, direction_, best_direction_, scale_;
    vector<Projected> order_;
    vector<int> best_labels_;
    vector<Arc> arcs_;
    int n_ = 0, d_ = 0, low_ = 0, high_ = 0, group_ = 0;
    double best_radius_ = 0;
    bool improved_ = false;

    template <class Points>
    void initialize(const Points& points, const vector<ClusterSizeRange>& ranges,
                    const EuclideanClusteringResult& best) {
        n_ = points.size();
        d_ = points[0].size();
        low_ = max(ranges[0].lower, n_ - ranges[1].upper);
        high_ = min(ranges[0].upper, n_ - ranges[1].lower);
        group_ = low_ > n_ / 2;
        if (group_) {
            int low = n_ - high_;
            high_ = n_ - low_;
            low_ = low;
        }
        if (low_ == n_ - high_)
            high_ = n_ / 2;
        if (points.size() > sites_.max_size() / d_)
            throw length_error("two means: too many coordinates");
        sites_.resize((size_t)n_ * d_);
        axis_.assign(d_, 0);
        sum_.assign(d_, 0);
        direction_.resize(d_);
        best_direction_.resize(d_);
        order_.resize(n_);
        scale_.resize((size_t)high_ + 1);
        for (int m = low_; m <= high_; ++m)
            scale_[m] = 1 / sqrt(double(m) * (n_ - m));
        double maximum = 0;
        for (int i = 0; i < n_; ++i)
            for (int a = 0; a < d_; ++a) {
                double x = double(points[i][a]) - double(points[0][a]);
                sites_[(size_t)i * d_ + a] = x;
                maximum = max(maximum, abs(x));
            }
        // 共通の 2 冪で正規化し、射影値・部分和の二乗のオーバーフローを避ける
        if (!isfinite(maximum)) {
            // 互いに遠い組の絶対座標が double の端にある場合は、引き算の前に半分にする
            maximum = 0;
            for (int i = 0; i < n_; ++i)
                for (int a = 0; a < d_; ++a) {
                    double x = .5 * double(points[i][a]) - .5 * double(points[0][a]);
                    sites_[(size_t)i * d_ + a] = x;
                    maximum = max(maximum, abs(x));
                }
        }
        int exponent = maximum > 0 ? ilogb(maximum) : 0;
        double factor = scalbn(1., clamp(-exponent, -1022, 1023));
        for (int i = 0; i < n_; ++i)
            for (int a = 0; a < d_; ++a) {
                double& x = sites_[(size_t)i * d_ + a];
                x *= factor;
                sum_[a] += x;
            }
        for (double& x : sum_)
            x /= n_;
        fill(best_direction_.begin(), best_direction_.end(), 0);
        int initial_count = best.cluster_sizes[group_];
        int orientation = initial_count > high_ ? -1 : 1;
        for (int i = 0; i < n_; ++i)
            for (int a = 0; a < d_; ++a) {
                double& x = sites_[(size_t)i * d_ + a];
                x -= sum_[a];
                axis_[a] += x * x;
                if (best.labels[i] == group_)
                    best_direction_[a] += x;
            }
        double norm = orientation / sqrt(double(initial_count) * (n_ - initial_count));
        best_radius_ = 0;
        for (double& x : best_direction_) {
            x *= norm;
            best_radius_ += x * x;
        }
        improved_ = false;
    }

    // 指定方向の支持点を求める。許容点数間だけをソートし、固定点数なら nth_element 1 回で足りる
    template <int Dim> void support_impl(const vector<double>& u) {
        const int d = Dim ? Dim : d_;
        for (int i = 0; i < n_; ++i) {
            const double* x = sites_.data() + (size_t)i * d;
            double proj = 0;
            if (d == 2)
                proj = x[0] * u[0] + x[1] * u[1];
            else
                for (int a = 0; a < d; ++a)
                    proj += x[a] * u[a];
            order_[i] = {proj, i};
        }
        auto first = order_.begin();
        nth_element(first, first + high_, order_.end());
        if (low_ < high_) {
            nth_element(first, first + low_, first + high_);
            sort(first + low_, first + high_);
        }
        int m = low_;
        if (low_ < high_) {
            double total = 0;
            for (int i = 0; i < low_; ++i)
                total += order_[i].value;
            double highest = total * scale_[m];
            for (int i = low_; i < high_; ++i) {
                total += order_[i].value;
                double v = total * scale_[i + 1];
                if (v > highest) {
                    highest = v;
                    m = i + 1;
                }
            }
        }
        fill(sum_.begin(), sum_.end(), 0);
        for (int i = 0; i < m; ++i) {
            const double* x = sites_.data() + (size_t)order_[i].id * d;
            if (d == 2) {
                sum_[0] += x[0];
                sum_[1] += x[1];
            } else
                for (int a = 0; a < d; ++a)
                    sum_[a] += x[a];
        }
        double radius = 0;
        for (double& x : sum_) {
            x *= scale_[m];
            radius += x * x;
        }
        if (radius > best_radius_ * (1 + 32 * numeric_limits<double>::epsilon())) {
            best_radius_ = radius;
            best_direction_ = sum_;
            improved_ = true;
            best_labels_.assign(n_, 1 - group_);
            for (int i = 0; i < m; ++i)
                best_labels_[order_[i].id] = group_;
        }
    }
    void support(const vector<double>& u) {
        if (d_ == 2)
            support_impl<2>(u);
        else if (d_ == 4)
            support_impl<4>(u);
        else if (d_ == 8)
            support_impl<8>(u);
        else
            support_impl<0>(u);
    }

    // 片方が 1～2 点なら、全体の平均から遠い点と、和のノルムが大きい点対を直接調べる
    template <class Stop> bool small_side(int queries, Stop stop) {
        int left = -1, right = -1;
        for (int i = 0; i < n_; ++i) {
            const double* x = sites_.data() + (size_t)i * d_;
            double squared = inner_product(x, x + d_, x, 0.0);
            order_[i] = {sqrt(squared), i};
            if (low_ == 1 && squared / (n_ - 1) > best_radius_) {
                best_radius_ = squared / (n_ - 1);
                left = i;
                right = -1;
            }
        }
        bool done = true;
        if (high_ == 2) {
            sort(order_.begin(), order_.end());
            int64_t visits = 0, limit = (int64_t)n_ * queries;
            const double den = 2. * (n_ - 2);
            const double slack = 1 + 32. * numeric_limits<double>::epsilon() * d_;
            for (int a = 0; a + 1 < n_ && done; ++a) {
                if (stop()) {
                    done = false;
                    break;
                }
                double bound = order_[a].value + order_[a + 1].value;
                if (bound * bound * slack < best_radius_ * den)
                    break;
                const double* x = sites_.data() + (size_t)order_[a].id * d_;
                for (int b = a + 1; b < n_; ++b) {
                    bound = order_[a].value + order_[b].value;
                    if (bound * bound * slack < best_radius_ * den)
                        break;
                    if (++visits > limit || ((visits & 127) == 0 && stop())) {
                        done = false;
                        break;
                    }
                    const double* y = sites_.data() + (size_t)order_[b].id * d_;
                    double sum = 0;
                    for (int t = 0; t < d_; ++t) {
                        double delta = x[t] + y[t];
                        sum += delta * delta;
                    }
                    double score = sum / den;
                    if (score > best_radius_) {
                        best_radius_ = score;
                        left = order_[a].id;
                        right = order_[b].id;
                    }
                }
            }
        }
        if (left >= 0) {
            best_labels_.assign(n_, 1 - group_);
            best_labels_[left] = group_;
            if (right >= 0)
                best_labels_[right] = group_;
            improved_ = true;
        }
        return done;
    }

    template <class Stop> bool plane(int& queries, int limit, Stop stop) {
        auto sample = [&](double x, double y) {
            direction_[0] = x;
            direction_[1] = y;
            support(direction_);
            ++queries;
            return Vertex{x, y, sum_[0], sum_[1]};
        };
        auto less = [](const Arc& a, const Arc& b) { return a.upper < b.upper; };
        arcs_.clear();
        auto add = [&](Vertex a, Vertex b) {
            if (a.x == b.x && a.y == b.y)
                return;
            double det = a.ux * b.uy - a.uy * b.ux;
            if (det <= 16 * numeric_limits<double>::epsilon())
                return;
            double h1 = a.ux * a.x + a.uy * a.y, h2 = b.ux * b.x + b.uy * b.y;
            double x = (h1 * b.uy - h2 * a.uy) / det, y = (a.ux * h2 - b.ux * h1) / det;
            double upper = x * x + y * y;
            if (upper > best_radius_ * (1 + 64 * numeric_limits<double>::epsilon())) {
                arcs_.push_back({a, b, upper});
                push_heap(arcs_.begin(), arcs_.end(), less);
            }
        };
        array<Vertex, 4> vertex;
        constexpr int ux[] = {1, 0, -1, 0}, uy[] = {0, 1, 0, -1};
        for (int i = 0; i < 4; ++i) {
            if (queries == limit || stop())
                return false;
            vertex[i] = sample(ux[i], uy[i]);
        }
        for (int i = 0; i < 4; ++i)
            add(vertex[i], vertex[(i + 1) % 4]);
        while (!arcs_.empty()) {
            if (arcs_[0].upper <= best_radius_ * (1 + 64 * numeric_limits<double>::epsilon()))
                return true;
            if (queries == limit || stop())
                return false;
            pop_heap(arcs_.begin(), arcs_.end(), less);
            auto [a, b, upper] = arcs_.back();
            arcs_.pop_back();
            double dx = b.y - a.y, dy = a.x - b.x;
            if (a.ux * dy - a.uy * dx <= 1e-12 || dx * b.uy - dy * b.ux <= 1e-12) {
                dx = a.ux + b.ux;
                dy = a.uy + b.uy;
            }
            double length = hypot(dx, dy);
            if (length == 0)
                continue;
            Vertex c = sample(dx / length, dy / length);
            add(a, c);
            add(c, b);
        }
        return true;
    }

    template <class Point> friend class ClusteringPairRefiner;
    template <class Point>
    friend EuclideanClusteringResult
    clustering_search_detail::solve_raw(const vector<Point>&, const vector<ClusterSizeRange>&, double, uint32_t,
                                        const vector<int>*, chrono::steady_clock::time_point,
                                        EuclideanClusteringResult*);
    /// @brief 初期解を最大 max_queries 回の射影で改善する。平面なら支持線の交点で探索区間を絞る
    /// 返り値は倍精度の上界で全方向の探索を終えたかどうか。厳密な平面の分割には kmeans_two_2d を使用する
    template <class Point, class Stop>
    bool improve_until(const vector<Point>& points, const vector<ClusterSizeRange>& ranges,
                       EuclideanClusteringResult& best, int max_queries, uint32_t seed, Stop stop) {
        if (max_queries <= 0 || stop() || best.total_cost == 0)
            return best.total_cost == 0;
        initialize(points, ranges, best);
        int queries = 0;
        bool finished = false;
        Random random(seed);
        if (high_ <= 2) {
            finished = small_side(max_queries, stop);
            queries = max_queries;
        } else if (d_ == 1) {
            for (double sign : {1., -1.}) {
                if (queries == max_queries || stop())
                    break;
                direction_[0] = sign;
                support(direction_);
                ++queries;
            }
            finished = queries == 2;
        }
        for (int start = 0; d_ > 1 && queries < max_queries && !stop(); ++start) {
            if (start == 0)
                direction_ = best_direction_;
            else if (start == 1 && d_ == 2) {
                finished = plane(queries, max_queries, stop);
                break;
            } else if (start == 1) {
                fill(direction_.begin(), direction_.end(), 0);
                direction_[max_element(axis_.begin(), axis_.end()) - axis_.begin()] = 1;
                for (int iter = 0; iter < 3; ++iter) {
                    fill(sum_.begin(), sum_.end(), 0);
                    for (int i = 0; i < n_; ++i) {
                        const double* x = sites_.data() + (size_t)i * d_;
                        double projection = inner_product(x, x + d_, direction_.begin(), 0.);
                        for (int a = 0; a < d_; ++a)
                            sum_[a] += x[a] * projection;
                    }
                    double norm = sqrt(inner_product(sum_.begin(), sum_.end(), sum_.begin(), 0.));
                    if (norm == 0)
                        break;
                    for (int a = 0; a < d_; ++a)
                        direction_[a] = sum_[a] / norm;
                }
            } else {
                auto [i, j] = random.rand_pair(n_);
                for (int a = 0; a < d_; ++a)
                    direction_[a] = sites_[(size_t)i * d_ + a] - sites_[(size_t)j * d_ + a];
            }
            if (all_of(direction_.begin(), direction_.end(), [](double x) { return x == 0; }))
                direction_[0] = 1;
            for (int step = 0; step < 12 && queries < max_queries && !stop(); ++step) {
                support(direction_);
                ++queries;
                if (direction_ == sum_)
                    break;
                direction_ = sum_;
            }
        }
        if (improved_) {
            auto next = euclidean_kmeans_detail::from_labels(points, best_labels_, ranges);
            if (next.total_cost < best.total_cost)
                best = move(next);
        }
        return finished;
    }

public:
    /// @brief 2 組の初期所属と点数条件から再分割する / 射影 1 回につき固定個数なら平均 O(nd)、範囲付きなら O(nd+n log n)
    template <class Point>
    EuclideanClusteringResult refine(const vector<Point>& points, const vector<int>& labels,
                                     const vector<ClusterSizeRange>& ranges, int max_queries = 32, uint32_t seed = 23) {
        if (ranges.size() != 2 || max_queries < 0)
            throw invalid_argument("two means: expected two groups and a nonnegative budget");
        euclidean_kmeans_detail::check_points(points, 2);
        check_clustering_size_ranges(points.size(), ranges);
        auto best = euclidean_kmeans_detail::from_labels(points, labels, ranges);
        improve_until(points, ranges, best, max_queries, seed, [] { return false; });
        return best;
    }
};
}
