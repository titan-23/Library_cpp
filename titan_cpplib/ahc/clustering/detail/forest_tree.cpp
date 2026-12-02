/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/forest_tree.cpp
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>
using namespace std;

namespace titan23::clustering_forest_detail {
// parent と order は members 内の位置で表す。order では必ず親が子よりも先に現れる。
struct Tree {
    vector<int> parent, order;
    vector<double> weight, nearest;

    template <class Distance> double build_indexed(int n, Distance distance) {
        parent.assign(n, -1);
        weight.resize(n);
        order.clear();
        nearest.assign(n, numeric_limits<double>::infinity());
        nearest[0] = 0;
        double cost = 0;
        for (int step = 0; step < n; ++step) {
            int v = -1;
            for (int i = 0; i < n; ++i)
                if (nearest[i] >= 0 && (v == -1 || nearest[i] < nearest[v]))
                    v = i;
            order.push_back(v);
            weight[v] = nearest[v];
            cost += weight[v];
            nearest[v] = -1;
            for (int j = 0; j < n; ++j)
                if (nearest[j] >= 0) {
                    double w = distance(v, j);
                    if (!isfinite(w) || w < 0)
                        throw domain_error("clustering_forest: invalid edge cost");
                    if (w < nearest[j]) {
                        nearest[j] = w;
                        parent[j] = v;
                    }
                }
        }
        if (!isfinite(cost))
            throw overflow_error("clustering_forest: nonfinite tree cost");
        return cost;
    }

    // 入力辺を頂点 0 が根の木に直す。parent と weight の添字は members 内での位置にそろえる。
    template <class Distance> double from_edges(int n, const vector<pair<int, int>>& edges, Distance distance) {
        if (edges.size() != (size_t)n - 1)
            throw invalid_argument("clustering_forest: expected n-1 tree edges");
        vector<vector<int>> adjacency(n);
        for (auto [a, b] : edges) {
            if (a < 0 || b < 0 || a >= n || b >= n || a == b)
                throw invalid_argument("clustering_forest: invalid tree edge");
            adjacency[a].push_back(b);
            adjacency[b].push_back(a);
        }
        parent.assign(n, -1);
        weight.assign(n, 0);
        order.assign(1, 0);
        parent[0] = 0;
        double total = 0;
        for (size_t i = 0; i < order.size(); ++i) {
            int v = order[i];
            for (int u : adjacency[v])
                if (parent[u] < 0) {
                    double value = distance(v, u);
                    if (!isfinite(value) || value < 0)
                        throw domain_error("clustering_forest: invalid edge cost");
                    parent[u] = v;
                    weight[u] = value;
                    order.push_back(u);
                    total += value;
                }
        }
        if (order.size() != (size_t)n)
            throw invalid_argument("clustering_forest: tree is disconnected");
        if (!isfinite(total))
            throw overflow_error("clustering_forest: nonfinite tree cost");
        parent[0] = -1;
        return total;
    }

    template <class Distance> double build(const vector<int>& members, Distance& distance) {
        if constexpr (requires { distance.minimum_spanning_tree(members); }) {
            if (members.size() >= 192) {
                auto edges = distance.minimum_spanning_tree(members);
                return from_edges(members.size(), edges,
                                  [&](int i, int j) { return distance(members[i], members[j]); });
            }
        }
        return build_indexed(members.size(), [&](int v, int j) { return distance(members[v], members[j]); });
    }

    void save_edges(const vector<int>& ids, vector<pair<int, int>>& edges) const {
        edges.clear();
        edges.reserve(ids.size() - 1);
        for (size_t i = 1; i < ids.size(); ++i)
            edges.emplace_back(ids[i], ids[parent[i]]);
    }
};

// 根付き木の末端から指定サイズの組を切り出す。完全に切り出せる枝では最も重い親辺を優先する。
inline vector<int> cut_initial_tree(const Tree& tree, const vector<int>& sizes, int root = 0, bool both_sides = false,
                                    double internal_weight = 0, bool best_fit = false) {
    int n = tree.parent.size(), k = sizes.size();
    vector<vector<int>> pending((size_t)n + 1);
    for (int c = k - 1; c >= 0; --c)
        pending[sizes[c]].push_back(c);
    vector<vector<pair<int, double>>> adjacency(n);
    for (int v = 1; v < n; ++v) {
        int p = tree.parent[v];
        double w = tree.weight[v];
        adjacency[p].emplace_back(v, w);
        adjacency[v].emplace_back(p, w);
    }
    vector<int> order, stack{root}, parent(n, -1), begin(n), end(n);
    vector<double> weight(n);
    while (!stack.empty()) {
        int v = stack.back();
        stack.pop_back();
        begin[v] = order.size();
        order.push_back(v);
        for (auto [u, w] : adjacency[v])
            if (u != parent[v]) {
                parent[u] = v;
                weight[u] = w;
                stack.push_back(u);
            }
    }
    for (int v : order)
        end[v] = begin[v] + 1;
    for (int i = n - 1; i > 0; --i) {
        int v = order[i];
        end[parent[v]] = max(end[parent[v]], end[v]);
    }
    vector<int> labels(n, -1), count(n), below((size_t)n + 1);
    vector<double> internal(n);
    // 大規模入力では、指定サイズに一致する部分木を後順に切り、残りを巡回順に割り当てる。
    if ((int64_t)n * k > 2000000) {
        vector<int> mark(n, -1), unused;
        for (int i = n - 1; i >= 0; --i) {
            int v = order[i];
            ++count[v];
            auto& bucket = pending[count[v]];
            if (!bucket.empty()) {
                mark[v] = bucket.back();
                bucket.pop_back();
            } else if (v != root)
                count[parent[v]] += count[v];
        }
        for (int v : order) {
            labels[v] = mark[v] >= 0 ? mark[v] : (v == root ? -1 : labels[parent[v]]);
            if (labels[v] < 0)
                unused.push_back(v);
        }
        size_t index = 0;
        for (auto& bucket : pending)
            for (int c : bucket)
                for (int j = 0; j < sizes[c]; ++j)
                    labels[unused[index++]] = c;
        return labels;
    }
    int smallest = 1, remaining = n;
    for (int part = 0; part < k; ++part) {
        while (pending[smallest].empty())
            ++smallest;
        if (best_fit) {
            int previous = 0;
            for (int z = 1; z <= remaining; ++z) {
                if (!pending[z].empty())
                    previous = z;
                below[z] = previous;
            }
        }
        fill(internal.begin(), internal.end(), 0);
        for (int v = 0; v < n; ++v)
            count[v] = labels[v] < 0;
        for (int i = n - 1; i >= 0; --i) {
            int v = order[i];
            if (!count[v] || v == root || labels[v] >= 0)
                continue;
            count[parent[v]] += count[v];
            internal[parent[v]] += internal[v] + weight[v];
        }
        int cut = -1, size = 0, fallback = -1, fallback_size = 0;
        bool outside = false;
        double best = -numeric_limits<double>::infinity();
        auto consider = [&](int v, int num, bool complement, double sum) {
            if (num <= 0 || pending[num].empty())
                return;
            double score = (v == root ? 0 : weight[v]) - internal_weight * (num > 1 ? sum / (num - 1) : 0);
            if (score > best) {
                best = score;
                cut = v;
                size = num;
                outside = complement;
            }
        };
        for (int i = n - 1; i >= 0; --i) {
            int v = order[i];
            if (labels[v] >= 0)
                continue;
            consider(v, count[v], false, internal[v]);
            if (both_sides && v != root)
                consider(v, remaining - count[v], true, internal[root] - internal[v] - weight[v]);
            int want = best_fit ? below[count[v]] : smallest;
            if (want > 0 && count[v] >= want &&
                (fallback < 0 || count[v] - want < count[fallback] - fallback_size ||
                 (count[v] - want == count[fallback] - fallback_size && weight[v] > weight[fallback]))) {
                fallback = v;
                fallback_size = want;
            }
        }
        if (cut < 0) {
            cut = fallback;
            size = fallback_size;
        }
        int c = pending[size].back();
        pending[size].pop_back();
        remaining -= size;
        if (outside) {
            for (int v : order)
                if (labels[v] < 0 && (begin[v] < begin[cut] || begin[v] >= end[cut]))
                    labels[v] = c;
            root = cut;
        } else {
            for (int i = end[cut] - 1; size > 0; --i) {
                int v = order[i];
                if (labels[v] < 0) {
                    labels[v] = c;
                    --size;
                }
            }
        }
    }
    return labels;
}

// 併合した木の辺を 1 本、または 2 本切る。2 本切ると両端の成分を別の辺で結べる。
struct CutWork {
    static constexpr int matrix_limit = 96;
    vector<int> subtree, begin, cursor, euler;
    vector<double> weights, down, prefix, suffix;
    int cut = -1, other = -1;
    bool nested = false;
    int selected_size = 0;
    uint64_t exact_mask = 0;
    vector<tuple<double, int, int>> sorted_edges;

    bool contains(int root, int v) const { return begin[root] <= begin[v] && begin[v] < begin[root] + subtree[root]; }
    bool selected(int v) const {
        if (exact_mask)
            return (exact_mask >> v) & 1;
        if (other < 0)
            return contains(cut, v);
        if (nested)
            return contains(other, v) && !contains(cut, v);
        return !contains(cut, v) && !contains(other, v);
    }

    template <class Distance>
    bool choose(Tree& tree, const vector<int>& ids, int size_a, double incumbent, Distance& distance, bool& optimal,
                bool exhaustive) {
        int n = ids.size(), size_b = n - size_a;
        const bool dense = n <= matrix_limit;
        if (dense)
            weights.resize((size_t)n * n);
        auto edge = [&](int i, int j) {
            double w = distance(ids[i], ids[j]);
            if (dense)
                weights[(size_t)i * n + j] = weights[(size_t)j * n + i] = w;
            return w;
        };
        double total = dense ? tree.build_indexed(n, edge) : tree.build(ids, distance);
        double lower = total - *max_element(tree.weight.begin(), tree.weight.end());
        optimal = incumbent <= lower + 8 * numeric_limits<double>::epsilon() * abs(total);
        if (optimal)
            return false;
        exact_mask = 0;
        // 可能な分割が少ない場合は、昇順の同じ辺列で両側の Kruskal 法を行う。
        int small = min(size_a, size_b);
        uint64_t ways = n <= 48 ? 1 : 257;
        for (int j = 1; j <= small && ways <= 256; ++j)
            ways = ways * (n - j + 1) / j;
        if (exhaustive && dense && n <= 48 && ways <= 256) {
            sorted_edges.clear();
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < i; ++j)
                    sorted_edges.emplace_back(weights[(size_t)i * n + j], i, j);
            sort(sorted_edges.begin(), sorted_edges.end());
            uint64_t mask = (uint64_t(1) << small) - 1, end = uint64_t(1) << n;
            double best = incumbent;
            array<int, 48> parent{};
            while (mask < end) {
                if (size_a != size_b || (mask & 1)) {
                    iota(parent.begin(), parent.begin() + n, 0);
                    auto root = [&](int i) {
                        while (parent[i] != i) {
                            parent[i] = parent[parent[i]];
                            i = parent[i];
                        }
                        return i;
                    };
                    double score = 0;
                    int used = 0;
                    for (auto [w, i, j] : sorted_edges) {
                        if (((mask >> i) ^ (mask >> j)) & 1)
                            continue;
                        int a = root(i), b = root(j);
                        if (a == b)
                            continue;
                        parent[a] = b;
                        score += w;
                        if (score >= best || ++used == n - 2)
                            break;
                    }
                    if (score < best) {
                        best = score;
                        exact_mask = mask;
                        selected_size = small;
                    }
                }
                uint64_t bit = mask & -mask, up = mask + bit;
                mask = up + (((up ^ mask) / bit) >> 2);
            }
            optimal = true;
            return exact_mask != 0;
        }

        subtree.assign(n, 1);
        for (int t = n - 1; t > 0; --t) {
            int v = tree.order[t];
            subtree[tree.parent[v]] += subtree[v];
        }
        begin.resize(n);
        cursor.resize(n);
        euler.resize(n);
        begin[0] = euler[0] = 0;
        cursor[0] = 1;
        for (int t = 1; t < n; ++t) {
            int v = tree.order[t], p = tree.parent[v];
            begin[v] = cursor[p];
            cursor[p] += subtree[v];
            cursor[v] = begin[v] + 1;
            euler[begin[v]] = v;
        }
        cut = other = -1;
        double best = incumbent;
        for (int v = 1; v < n; ++v)
            if (subtree[v] == size_a || subtree[v] == size_b) {
                double value = total - tree.weight[v];
                if (value < best) {
                    best = value;
                    cut = v;
                    selected_size = subtree[v];
                }
            }
        if (best <= lower || !dense)
            return cut >= 0;

        // 行 u に、部分木 u のいずれかの点から各点への最小の重みを格納する。
        for (int u = 0; u < n; ++u)
            weights[(size_t)u * n + u] = numeric_limits<double>::infinity();
        for (int t = n - 1; t > 0; --t) {
            int u = tree.order[t];
            double* row = weights.data() + (size_t)tree.parent[u] * n;
            const double* child = weights.data() + (size_t)u * n;
            for (int j = 0; j < n; ++j)
                row[j] = min(row[j], child[j]);
        }
        prefix.resize(n + 1);
        suffix.resize(n + 1);
        prefix[0] = suffix[n] = numeric_limits<double>::infinity();
        for (int u = 1; u < n; ++u) {
            const double* row = weights.data() + (size_t)u * n;
            down.assign(row, row + n);
            for (int t = n - 1; t > 0; --t) {
                int v = tree.order[t], p = tree.parent[v];
                down[p] = min(down[p], down[v]);
            }
            for (int t = 0; t < n; ++t)
                prefix[t + 1] = min(prefix[t], row[euler[t]]);
            for (int t = n - 1; t >= 0; --t)
                suffix[t] = min(suffix[t + 1], row[euler[t]]);
            for (int v = 1; v < n; ++v) {
                if (u == v || contains(u, v))
                    continue;
                bool inside = contains(v, u);
                if (!inside && v > u)
                    continue;
                int middle = inside ? subtree[v] - subtree[u] : n - subtree[v] - subtree[u];
                if (middle != size_a && middle != size_b)
                    continue;
                double link = inside ? min(prefix[begin[v]], suffix[begin[v] + subtree[v]]) : down[v];
                double value = total - tree.weight[u] - tree.weight[v] + link;
                if (value >= best)
                    continue;
                best = value;
                cut = u;
                other = v;
                nested = inside;
                selected_size = middle;
            }
        }
        return cut >= 0;
    }
};
}
