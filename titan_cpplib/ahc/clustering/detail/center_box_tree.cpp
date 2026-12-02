/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/center_box_tree.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/kmeans.cpp"
using namespace std;
namespace titan23::kmeans_detail {
// Hamerly 法の静的な中心を k-d 木の葉にまとめ、葉の中の距離を SIMD で比較する
class CenterBoxTree {
    static constexpr int leaf_size = 32;
    struct Node {
        int first, last, left = -1, right = -1, parent = -1;
    };
    vector<Node> nodes;
    vector<double> low, high;
    vector<int> ids;
    Columns columns;
    int d = 0;
    static double sq(double x) { return simd_vec_detail::round_product(x * x); }
    double lower(int node, const double* x) const {
        double bound = 0;
        for (int a = 0; a < d; ++a) {
            double l = low[(size_t)node * d + a], h = high[(size_t)node * d + a];
            double v = max({l - x[a], x[a] - h, 0.0});
            bound += sq(v);
        }
        return bound;
    }
    void lookup(const double* p, int excluded, double current_sq, int& id, double& first, double& second) const {
        using S = Columns::S;
        auto bound = [&] { return min(second, max(first, current_sq)); };
        auto visit = [&](auto&& self, int node) -> void {
            const Node& u = nodes[node];
            if (u.left < 0) {
                for (int j = u.first; j < u.last; j += S::LANES) {
                    double dist[S::LANES];
                    S::storeu(dist, columns.squared(p, j));
                    for (int t = 0; t < min(S::LANES, u.last - j); ++t) {
                        int c = ids[j + t];
                        double value = dist[t];
                        if (c == excluded)
                            continue;
                        if (value < first || (value == first && (id < 0 || c < id))) {
                            second = first;
                            first = value;
                            id = c;
                        } else
                            second = min(second, value);
                    }
                }
                return;
            }
            int a = u.left, b = u.right;
            double x = lower(a, p), y = lower(b, p);
            if (y < x) {
                swap(a, b);
                swap(x, y);
            }
            if (x <= bound())
                self(self, a);
            if (y <= bound())
                self(self, b);
        };
        visit(visit, 0);
    }

public:
    /// @brief 中心を軸平行の境界箱に分割する
    template <class Center> void assign(const vector<Center>& centers) {
        const int k = centers.size();
        d = centers[0].size();
        ids.resize(k);
        iota(ids.begin(), ids.end(), 0);
        nodes.clear();
        low.clear();
        high.clear();
        size_t blocks = (k - 1) / leaf_size + 1;
        nodes.reserve(2 * blocks - 1);
        low.reserve((2 * blocks - 1) * d);
        high.reserve((2 * blocks - 1) * d);
        auto build = [&](auto&& self, int l, int r) -> int {
            int node = nodes.size();
            nodes.push_back({l, r});
            size_t offset = (size_t)node * d;
            for (int a = 0; a < d; ++a) {
                low.push_back(double(centers[ids[l]][a]));
                high.push_back(low.back());
            }
            for (int j = l + 1; j < r; ++j)
                for (int a = 0; a < d; ++a) {
                    double x = centers[ids[j]][a];
                    low[offset + a] = min(low[offset + a], x);
                    high[offset + a] = max(high[offset + a], x);
                }
            if (r - l <= leaf_size)
                return node;
            int axis = 0;
            for (int a = 1; a < d; ++a)
                if (high[offset + a] - low[offset + a] > high[offset + axis] - low[offset + axis])
                    axis = a;
            int blocks = (r - l - 1) / leaf_size + 1;
            int mid = l + (blocks / 2) * leaf_size;
            nth_element(ids.begin() + l, ids.begin() + mid, ids.begin() + r, [&](int i, int j) {
                return pair{double(centers[i][axis]), i} < pair{double(centers[j][axis]), j};
            });
            nodes[node].left = self(self, l, mid);
            nodes[node].right = self(self, mid, r);
            return node;
        };
        build(build, 0, k);
        columns.assign(centers, [&](int j) { return ids[j]; });
    }

    /// @brief 中心 start から別の中心までの最小距離を返す
    double separation(const double* point, int start) const {
        int id = -1;
        double first = numeric_limits<double>::infinity(), second = first;
        lookup(point, start, 0, id, first, second);
        return sqrt(first);
    }
    /// @brief 最近と 2 番目の距離を求め、丸めによる同点で追加確認が必要なら false を返す
    bool nearest_two(const double* point, int start, double current, int& id, double& first, double& second) const {
        double nearest = numeric_limits<double>::infinity(), runner = nearest;
        int other = -1;
        lookup(point, start, sq(nextafter(current, numeric_limits<double>::infinity())), other, nearest, runner);
        nearest = sqrt(nearest);
        runner = sqrt(runner);
        if (nearest >= current) {
            id = start;
            first = current;
            second = nearest;
            return true;
        }
        if (nearest == runner)
            return false;
        id = other;
        first = nearest;
        second = min(current, runner);
        return true;
    }
};
}
