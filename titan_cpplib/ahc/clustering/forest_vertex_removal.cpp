/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/forest_vertex_removal.cpp
#pragma once
#include "titan_cpplib/ahc/clustering/detail/forest_tree.cpp"
#include "titan_cpplib/ahc/clustering/forest_insertion_cost.cpp"
using namespace std;

namespace titan23 {
/// @brief 無向完全グラフについて、各頂点を 1 個削除した後の MST をまとめて求める
class ForestVertexRemoval {
    using Edge = tuple<double, int, int>;
    vector<Edge> tree_;
    vector<vector<Edge>> reattach_;
    vector<double> costs_;
    static constexpr double infinity = numeric_limits<double>::infinity();
    ForestVertexRemoval() = default;
    void check(int v) const {
        if (v < 0 || v >= (int)costs_.size())
            throw out_of_range("forest removal: invalid vertex");
    }

    template <class Cost> void initialize(int n, vector<Edge> edges, Cost& weight) {
        if (n < 1 || edges.size() != (size_t)n - 1)
            throw invalid_argument("forest removal: invalid tree size");
        vector<vector<int>> adj(n);
        for (int e = 0; e < n - 1; ++e) {
            auto [w, a, b] = edges[e];
            if (a < 0 || b < 0 || a >= n || b >= n || a == b || !isfinite(w) || w < 0)
                throw invalid_argument("forest removal: invalid tree edge");
            adj[a].push_back(e);
            adj[b].push_back(e);
        }
        vector<int> parent(n, -1), open(n), close(n), order, stack{0};
        parent[0] = 0;
        vector<double> parent_weight(n);
        while (!stack.empty()) {
            int v = stack.back();
            stack.pop_back();
            open[v] = order.size();
            order.push_back(v);
            for (int e : adj[v]) {
                auto [w, a, b] = edges[e];
                int u = a == v ? b : a;
                if (parent[u] < 0) {
                    parent[u] = v;
                    parent_weight[u] = w;
                    stack.push_back(u);
                }
            }
        }
        if (order.size() != (size_t)n)
            throw invalid_argument("forest removal: disconnected tree");
        vector<vector<int>> child(n);
        for (int v : order) {
            close[v] = open[v] + 1;
            if (v)
                child[parent[v]].push_back(v);
        }
        vector<long double> subtree(n), outside(n), base(n);
        for (int j = n - 1; j > 0; --j) {
            int v = order[j], p = parent[v];
            close[p] = max(close[p], close[v]);
            subtree[p] += subtree[v] + parent_weight[v];
        }
        for (int v : order) {
            long double prefix = outside[v] + parent_weight[v], suffix = 0;
            base[v] = outside[v];
            for (int c : child[v]) {
                outside[c] = prefix;
                prefix += subtree[c] + parent_weight[c];
                base[v] += subtree[c];
            }
            for (auto it = child[v].rbegin(); it != child[v].rend(); ++it) {
                int c = *it;
                outside[c] += suffix;
                suffix += subtree[c] + parent_weight[c];
            }
        }
        auto cost = [&](int i, int j) {
            double w = weight(i, j);
            if (!isfinite(w) || w < 0)
                throw domain_error("forest removal: invalid edge cost");
            return w;
        };
        // child c の部分木と、parent[c] の部分木の外側を結ぶ最小辺を求める
        vector<Edge> above(n, {infinity, -1, -1});
        vector<double> row(n);
        vector<int> prefix((size_t)n + 1, -1), suffix((size_t)n + 1, -1);
        for (int i : order)
            if (i && parent[i]) {
                auto nearer = [&](int a, int b) { return a < 0 ? b : b < 0 || row[a] <= row[b] ? a : b; };
                for (int j = 0; j < n; ++j) {
                    int b = order[j];
                    row[b] = b == i ? infinity : cost(i, b);
                    prefix[j + 1] = nearer(prefix[j], b);
                }
                for (int j = n - 1; j >= 0; --j)
                    suffix[j] = nearer(suffix[j + 1], order[j]);
                for (int c = i; parent[c]; c = parent[c]) {
                    int p = parent[c], j = nearer(prefix[open[p]], suffix[close[p]]);
                    if (row[j] < get<0>(above[c]))
                        above[c] = {row[j], i, j};
                }
            }
        reattach_.resize(n);
        costs_.resize(n);
        vector<Edge> best;
        vector<unsigned char> used;
        for (int v : order) {
            int children = child[v].size(), deg = children + (v != 0);
            long double sum = base[v];
            if (deg > 1) {
                best.assign(deg, {infinity, -1, -1});
                used.assign(deg, 0);
                best[0] = {0, -1, -1};
                reattach_[v].reserve(deg - 1);
                for (int step = 0; step < deg; ++step) {
                    int a = -1;
                    for (int b = 0; b < deg; ++b)
                        if (!used[b] && (a < 0 || best[b] < best[a]))
                            a = b;
                    used[a] = 1;
                    if (step) {
                        reattach_[v].push_back(best[a]);
                        sum += get<0>(best[a]);
                    }
                    for (int b = 0; b < deg; ++b)
                        if (!used[b]) {
                            if (a == children || b == children)
                                best[b] = min(best[b], above[child[v][min(a, b)]]);
                            else {
                                int x = child[v][a], y = child[v][b];
                                for (int l = open[x]; l < close[x]; ++l)
                                    for (int r = open[y]; r < close[y]; ++r) {
                                        int i = order[l], j = order[r];
                                        double w = cost(i, j);
                                        if (w < get<0>(best[b]))
                                            best[b] = {w, i, j};
                                    }
                            }
                        }
                }
            }
            costs_[v] = (double)sum;
            if (!isfinite(costs_[v]))
                throw overflow_error("forest removal: cost overflow");
        }
        tree_ = move(edges);
    }

public:
    /// @brief 非負で対称な辺重み weight(i,j) から構築する / O(n²) 時間・O(n) メモリ
    template <class Cost> ForestVertexRemoval(int n, Cost weight) {
        if (n < 1)
            throw invalid_argument("forest removal: empty graph");
        clustering_forest_detail::Tree tree;
        tree.build_indexed(n, [&](int a, int b) { return weight(a, b); });
        vector<Edge> edges;
        edges.reserve(n - 1);
        for (int i = 1; i < n; ++i)
            edges.emplace_back(tree.weight[i], i, tree.parent[i]);
        initialize(n, move(edges), weight);
    }

    /// @brief 与えた MST の辺 (重み, 端点, 端点) から各削除後の木を構築する / O(n²) 時間・O(n) メモリ
    template <class Cost> static ForestVertexRemoval from_mst(int n, vector<Edge> edges, Cost weight) {
        ForestVertexRemoval result;
        result.initialize(n, move(edges), weight);
        return result;
    }
    /// @brief 頂点 v を削除した後の MST の重みを返す / O(1)
    double cost_without(int v) const {
        check(v);
        return costs_[v];
    }
    /// @brief v の削除で分かれる成分をつなぐ辺を返す / O(1)、辺数は元の木での次数 − 1
    const vector<Edge>& reconnections(int v) const {
        check(v);
        return reattach_[v];
    }
    /// @brief 削除後の MST の辺を元の頂点番号で返す / O(n)
    vector<Edge> edges_without(int v) const {
        check(v);
        vector<Edge> edges;
        edges.reserve(costs_.size() > 1 ? costs_.size() - 2 : 0);
        for (auto e : tree_)
            if (get<1>(e) != v && get<2>(e) != v)
                edges.push_back(e);
        edges.insert(edges.end(), reattach_[v].begin(), reattach_[v].end());
        return edges;
    }
    /// @brief v を消した木に対する頂点追加の評価器を返す。追加時の番号 j は元の j+(j>=v) に対応する / O(n log n)
    ForestInsertionCost insertion_profile(int v) const {
        auto edges = edges_without(v);
        for (auto& [weight, i, j] : edges) {
            i -= i > v;
            j -= j > v;
        }
        ForestInsertionCost result;
        result.build(costs_.size() - 1, move(edges));
        return result;
    }
};
}
