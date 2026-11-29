/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/forest_insertion_cost.cpp
#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <tuple>
#include <vector>
#include "titan_cpplib/ds/union_find.cpp"
using namespace std;

namespace titan23 {
/// @brief 既存の最小全域木に 1 頂点を追加したときの最小全域木コストを、反復して求める
class ForestInsertionCost {
    struct Merge {
        int a, b;
        double weight;
    };
    int n_ = 0;
    vector<Merge> merges_;

public:
    /// @brief 初期化前の空の木を作る
    ForestInsertionCost() = default;

    /// @brief n 頂点の MST の辺 (重み, 頂点, 頂点) を設定する / O(n log n)
    void build(int n, vector<tuple<double, int, int>> edges) {
        if (n < 0 || n > numeric_limits<int>::max() / 2 || edges.size() != (size_t)max(0, n - 1))
            throw invalid_argument("forest insertion: invalid tree size");
        for (auto [w, a, b] : edges)
            if (!isfinite(w) || a < 0 || b < 0 || a >= n || b >= n)
                throw invalid_argument("forest insertion: invalid edge");
        sort(edges.begin(), edges.end());
        UnionFind sets(n);
        vector<int> node(n);
        iota(node.begin(), node.end(), 0);
        vector<Merge> merges;
        merges.reserve(edges.size());
        for (auto [w, a, b] : edges) {
            int x = sets.root(a), y = sets.root(b);
            if (x == y)
                throw invalid_argument("forest insertion: cycle");
            merges.push_back({node[x], node[y], w});
            sets.unite(x, y);
            node[sets.root(x)] = n + (int)merges.size() - 1;
        }
        n_ = n;
        merges_.swap(merges);
    }

    /// @brief cost(i) を新頂点と元の頂点 i の辺重みとする MST の総コスト / O(n)、作業領域は再利用できる
    template <class Cost> double added_cost(Cost cost, vector<double>& work) const {
        if (n_ == 0)
            return 0;
        work.resize(n_ + merges_.size());
        for (int i = 0; i < n_; ++i) {
            work[i] = cost(i);
            if (!isfinite(work[i]))
                throw domain_error("forest insertion: nonfinite edge");
        }
        double sum = 0;
        int id = n_;
        for (auto m : merges_) {
            double a = work[m.a], b = work[m.b];
            sum += min(m.weight, max(a, b));
            work[id++] = min(a, b);
        }
        sum += work.back();
        if (!isfinite(sum))
            throw overflow_error("forest insertion: nonfinite cost");
        return sum;
    }
};
}
