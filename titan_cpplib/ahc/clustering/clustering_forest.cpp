/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_forest.cpp
#pragma once
#include <algorithm>
#include <array>
#include <tuple>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <memory>
#include <unordered_map>
#include <vector>
#include "titan_cpplib/ahc/clustering/clustering_partition.cpp"
#include "titan_cpplib/ahc/clustering/detail/forest_tree.cpp"
#include "titan_cpplib/ahc/clustering/clustering_size_order.cpp"
#include "titan_cpplib/ahc/clustering/forest_vertex_removal.cpp"
#include "titan_cpplib/ahc/clustering/clustering_permutation.cpp"
#include "titan_cpplib/alg/random.cpp"
using namespace std;

namespace titan23 {
struct ClusteringForestResult {
    vector<int> labels;
    vector<pair<int, int>> edges;
    double total_cost = 0;
    double lower_bound = 0;
};

namespace clustering_forest_detail {
using Clock = chrono::steady_clock;

template <class Distance>
ClusteringForestResult improve(vector<int> labels, int k, const vector<vector<int>>& neighbors, Distance& distance,
                               Clock::time_point start, double ms, uint32_t seed) {
    int n = labels.size();
    if (neighbors.size() != labels.size())
        throw invalid_argument("clustering_forest: invalid neighbor count");
    size_t candidate_count = 0;
    for (const auto& row : neighbors) {
        candidate_count += row.size();
        for (int j : row)
            if (j < 0 || j >= n)
                throw invalid_argument("clustering_forest: invalid neighbor");
    }
    ClusteringPartition part(n, k, move(labels));
    Tree tree;
    auto expired = [&] { return chrono::duration<double, milli>(Clock::now() - start).count() >= ms; };
    Tree second_tree;
    vector<double> costs(k);
    vector<vector<pair<int, int>>> edges(k);
    for (int c = 0; c < k; ++c) {
        if (part.members(c).empty())
            throw invalid_argument("clustering_forest: empty group");
        costs[c] = tree.build(part.members(c), distance);
        tree.save_edges(part.members(c), edges[c]);
    }
    auto pack = [&] {
        ClusteringForestResult result;
        result.labels = part.labels();
        result.total_cost = accumulate(costs.begin(), costs.end(), 0.0);
        if (!isfinite(result.total_cost))
            throw overflow_error("clustering_forest: nonfinite total cost");
        result.edges.reserve(n - k);
        for (const auto& group_edges : edges)
            result.edges.insert(result.edges.end(), group_edges.begin(), group_edges.end());
        return result;
    };
    if (candidate_count == 0 || k == 1 || k == n || expired())
        return pack();
    vector<int> order(n), joined, give, take;
    CutWork cuts;
    vector<uint64_t> revision(k);
    uint64_t generation = 0;
    vector<size_t> offsets((size_t)n + 1);
    for (int i = 0; i < n; ++i)
        offsets[i + 1] = offsets[i] + neighbors[i].size();
    vector<uint64_t> examined(candidate_count, numeric_limits<uint64_t>::max());
    struct CheckedPair {
        uint64_t version;
        bool optimal;
    };
    unordered_map<uint64_t, CheckedPair> checked;
    Random random(seed);
    iota(order.begin(), order.end(), 0);
    auto accept = [&](int a, int b) {
        double first = tree.build(part.members(a), distance);
        double second = second_tree.build(part.members(b), distance);
        double previous = costs[a] + costs[b];
        if (previous - (first + second) <= 8 * numeric_limits<double>::epsilon() * previous)
            return false;
        tree.save_edges(part.members(a), edges[a]);
        second_tree.save_edges(part.members(b), edges[b]);
        costs[a] = first;
        costs[b] = second;
        revision[a] = revision[b] = ++generation;
        return true;
    };
    auto cut_pair = [&](int a, int b, bool& optimal) {
        joined.assign(part.members(a).begin(), part.members(a).end());
        joined.insert(joined.end(), part.members(b).begin(), part.members(b).end());
        const int size_a = part.cluster_size(a);
        if (!cuts.choose(tree, joined, size_a, costs[a] + costs[b], distance, optimal, k == 2 || n <= 96))
            return false;
        const bool a_inside = cuts.selected_size == size_a;
        give.clear();
        take.clear();
        for (int v = 0; v < (int)joined.size(); ++v) {
            bool into_a = cuts.selected(v) == a_inside;
            if (v < size_a && !into_a)
                give.push_back(joined[v]);
            if (v >= size_a && into_a)
                take.push_back(joined[v]);
        }
        if (give.empty())
            return false;
        for (size_t i = 0; i < give.size(); ++i)
            part.swap_points(give[i], take[i]);
        if (accept(a, b))
            return true;
        for (size_t i = 0; i < give.size(); ++i)
            part.swap_points(give[i], take[i]);
        return false;
    };

    // 近傍の無向辺に両方向の「1 点を置き換えた木の重み」を保持する。
    // 組の構成が変わるまで、同じ置換の再計算を省く。
    vector<double> replacement;
    vector<size_t> original_arcs(candidate_count);
    vector<uint64_t> replacement_stamp;
    if (k >= 3 && candidate_count && !expired()) {
        unordered_map<uint64_t, size_t> ids;
        for (int i = 0; i < n; ++i)
            for (size_t z = 0; z < neighbors[i].size(); ++z) {
                int j = neighbors[i][z];
                if (i == j)
                    continue;
                uint64_t key = (uint64_t(min(i, j)) << 32) | uint32_t(max(i, j));
                size_t e = ids.try_emplace(key, ids.size()).first->second;
                original_arcs[offsets[i] + z] = 2 * e + (i > j);
            }
        replacement.resize(2 * ids.size());
        replacement_stamp.assign(replacement.size(), numeric_limits<uint64_t>::max());
    }
    struct Base {
        int removed = -1;
        uint64_t stamp = 0;
        vector<int> members;
        ForestInsertionCost insertion;
    };
    constexpr int cache_slots = 3;
    vector<array<Base, cache_slots>> bases(k);
    struct RemovalCache {
        uint64_t version = numeric_limits<uint64_t>::max();
        int misses = 0;
        unique_ptr<ForestVertexRemoval> all;
    };
    vector<RemovalCache> removals(k);
    vector<int> slot(k);
    vector<double> star;
    auto replace_cost = [&](int u, int v) {
        int c = part.label(u), pos = part.position_in_cluster(u);
        const auto& group = part.members(c);
        if (group.size() < 9)
            return tree.build_indexed(
                group.size(), [&](int a, int b) { return distance(a == pos ? v : group[a], b == pos ? v : group[b]); });
        Base* base = nullptr;
        for (auto& item : bases[c])
            if (item.removed == u && item.stamp == revision[c]) {
                base = &item;
                break;
            }
        if (!base) {
            base = &bases[c][slot[c]];
            slot[c] = (slot[c] + 1) % cache_slots;
            base->members.clear();
            for (int i : group)
                if (i != u)
                    base->members.push_back(i);
            vector<tuple<double, int, int>> remaining;
            remaining.reserve(group.size() - 2);
            int degree = 0;
            for (auto [a, b] : edges[c])
                degree += (a == u || b == u);
            if (degree == 1) {
                for (auto [a, b] : edges[c])
                    if (a != u && b != u) {
                        int x = part.position_in_cluster(a), y = part.position_in_cluster(b);
                        remaining.emplace_back(distance(a, b), x - (x > pos), y - (y > pos));
                    }
            } else {
                auto& cache = removals[c];
                if (cache.version != revision[c]) {
                    cache.version = revision[c];
                    cache.misses = 0;
                    cache.all.reset();
                }
                if (group.size() >= 16 && group.size() <= 160 && !cache.all && ++cache.misses >= 5) {
                    vector<tuple<double, int, int>> local_edges;
                    local_edges.reserve(edges[c].size());
                    for (auto [a, b] : edges[c])
                        local_edges.emplace_back(distance(a, b), part.position_in_cluster(a),
                                                 part.position_in_cluster(b));
                    cache.all = make_unique<ForestVertexRemoval>(ForestVertexRemoval::from_mst(
                        group.size(), move(local_edges), [&](int a, int b) { return distance(group[a], group[b]); }));
                }
                if (cache.all) {
                    remaining = cache.all->edges_without(pos);
                    for (auto& [weight, i, j] : remaining) {
                        i -= i > pos;
                        j -= j > pos;
                    }
                } else {
                    tree.build(base->members, distance);
                    for (int j = 1; j < (int)base->members.size(); ++j)
                        remaining.emplace_back(tree.weight[j], j, tree.parent[j]);
                }
            }
            base->insertion.build(base->members.size(), move(remaining));
            base->stamp = revision[c];
            base->removed = u;
        }
        return base->insertion.added_cost([&](int i) { return distance(v, base->members[i]); }, star);
    };
    auto replacing = [&](int u, int v, size_t id) {
        int c = part.label(u);
        if (replacement_stamp[id] != revision[c]) {
            replacement[id] = replace_cost(u, v);
            replacement_stamp[id] = revision[c];
        }
        return replacement[id];
    };
    auto permute_points = [&] {
        int wanted = min(k, 12);
        vector<int> region{random.randrange(k)}, chosen;
        if (k <= wanted) {
            region.resize(k);
            iota(region.begin(), region.end(), 0);
        } else
            for (int attempt = 0; attempt < 12 * wanted && (int)region.size() < wanted; ++attempt) {
                int c = region[random.randrange(region.size())];
                const auto& group = part.members(c);
                int i = group[random.randrange(group.size())];
                if (neighbors[i].empty())
                    continue;
                int other = part.label(neighbors[i][random.randrange(neighbors[i].size())]);
                if (find(region.begin(), region.end(), other) == region.end())
                    region.push_back(other);
            }
        if (region.size() < 3)
            return false;
        for (int c : region) {
            const auto& group = part.members(c);
            int selected = group[random.randrange(group.size())];
            double score = numeric_limits<double>::infinity();
            for (int t = 0; t < 4; ++t) {
                int i = group[random.randrange(group.size())];
                for (int j : neighbors[i])
                    if (part.label(j) != c && find(region.begin(), region.end(), part.label(j)) != region.end()) {
                        double v = distance(i, j);
                        if (v < score) {
                            score = v;
                            selected = i;
                        }
                        break;
                    }
            }
            chosen.push_back(selected);
        }
        auto proposal = best_clustering_permutation(
            part, chosen, [&](int c, int i, int j) { return i == j ? costs[c] : replace_cost(i, j); });
        if (proposal.previous_cost - proposal.proposed_cost <=
            16 * numeric_limits<double>::epsilon() * proposal.previous_cost)
            return false;
        proposal.apply(part);
        vector<vector<pair<int, int>>> proposed_edges(region.size());
        vector<double> proposed_costs(region.size());
        double actual = 0;
        for (int r = 0; r < (int)region.size(); ++r) {
            int c = region[r];
            if (proposal.incoming[r] == r)
                proposed_costs[r] = costs[c];
            else {
                proposed_costs[r] = tree.build(part.members(c), distance);
                tree.save_edges(part.members(c), proposed_edges[r]);
            }
            actual += proposed_costs[r];
        }
        if (actual >= proposal.previous_cost) {
            for (int r = 0; r < (int)region.size(); ++r)
                proposal.sources[r] = part.label(chosen[r]);
            vector<int> inverse(region.size());
            for (int r = 0; r < (int)region.size(); ++r)
                inverse[proposal.incoming[r]] = r;
            proposal.incoming = move(inverse);
            proposal.apply(part);
            return false;
        }
        for (int r = 0; r < (int)region.size(); ++r)
            if (proposal.incoming[r] != r) {
                int c = region[r];
                costs[c] = proposed_costs[r];
                edges[c] = move(proposed_edges[r]);
                revision[c] = ++generation;
            }
        return true;
    };
    // 隣接する複数の組をまとめ、木の巡回順に沿った区間へ再分割する。
    auto rebuild_region = [&](int wanted, bool force) {
        vector<int> region{random.randrange(k)};
        for (int attempt = 0; attempt < 8 * wanted && (int)region.size() < wanted; ++attempt) {
            int c = region[random.randrange(region.size())];
            const auto& group = part.members(c);
            int i = group[random.randrange(group.size())];
            if (neighbors[i].empty())
                continue;
            int other = part.label(neighbors[i][random.randrange(neighbors[i].size())]);
            if (find(region.begin(), region.end(), other) == region.end())
                region.push_back(other);
        }
        if (region.size() < 3)
            return false;
        vector<int> ids, sizes;
        double before = 0;
        int max_size = 0;
        for (int c : region) {
            const auto& group = part.members(c);
            ids.insert(ids.end(), group.begin(), group.end());
            sizes.push_back(group.size());
            max_size = max<int>(max_size, group.size());
            before += costs[c];
        }
        if (before == 0 || ids.size() > 384 || expired())
            return false;
        int m = ids.size();
        tree.build(ids, distance);
        vector<vector<int>> adjacency(m);
        for (int i = 1; i < m; ++i) {
            int p = tree.parent[i];
            adjacency[p].push_back(i);
            adjacency[i].push_back(p);
        }
        vector<int> visit, parent(m, -1), stack{random.randrange(m)};
        visit.reserve(m);
        while (!stack.empty()) {
            int v = stack.back();
            stack.pop_back();
            visit.push_back(ids[v]);
            random.shuffle(adjacency[v]);
            for (int u : adjacency[v])
                if (u != parent[v]) {
                    parent[u] = v;
                    stack.push_back(u);
                }
        }
        vector<double> path(m);
        for (int i = 1; i < m; ++i)
            path[i] = path[i - 1] + distance(visit[i - 1], visit[i]);
        vector<double> memo;
        if (max_size <= 16)
            memo.assign((size_t)(max_size + 1) * (m + 1), -1);
        auto segment_cost = [&](int l, int r) {
            if (memo.empty())
                return path[r - 1] - path[l];
            int len = r - l;
            double& value = memo[(size_t)len * (m + 1) + l];
            if (value < 0)
                value = tree.build_indexed(len, [&](int a, int b) { return distance(visit[l + a], visit[l + b]); });
            return value;
        };
        auto perm = clustering_size_order_detail::order(sizes, segment_cost, 1024, expired);
        if (!perm || expired())
            return false;
        vector<double> after_cost(region.size());
        vector<vector<pair<int, int>>> after_edges(region.size());
        int l = 0;
        double after = 0;
        for (int g : *perm) {
            int len = sizes[g];
            after_cost[g] = tree.build_indexed(len, [&](int a, int b) { return distance(visit[l + a], visit[l + b]); });
            for (int i = 1; i < len; ++i)
                after_edges[g].emplace_back(visit[l + i], visit[l + tree.parent[i]]);
            after += after_cost[g];
            l += len;
        }
        if (!force && before - after <= 8 * numeric_limits<double>::epsilon() * before)
            return false;
        bool different = false;
        l = 0;
        for (int g : *perm)
            for (int i = 0; i < sizes[g]; ++i)
                different |= part.label(visit[l++]) != region[g];
        if (!different)
            return false;
        l = 0;
        for (int g : *perm) {
            int c = region[g];
            for (int i = 0; i < sizes[g]; ++i)
                part.move_point(visit[l++], c);
            costs[c] = after_cost[g];
            edges[c] = move(after_edges[g]);
            revision[c] = ++generation;
        }
        return true;
    };
    vector<int> best_labels;
    vector<vector<pair<int, int>>> best_edges;
    vector<double> best_costs;
    double best_value = numeric_limits<double>::infinity();
    int failures = 0;
    bool changed = k > 1 && k < n && candidate_count > 0;
    while (changed && !expired()) {
        changed = false;
        if (checked.size() > candidate_count)
            checked.clear();
        random.shuffle(order);
        for (int i : order) {
            if (expired())
                break;
            for (size_t index = 0; index < neighbors[i].size(); ++index) {
                int j = neighbors[i][index];
                int a = part.label(i), b = part.label(j);
                if (a == b || (part.cluster_size(a) == 1 && part.cluster_size(b) == 1))
                    continue;
                if (a > b)
                    swap(a, b);
                uint64_t key = (uint64_t(a) << 32) | uint32_t(b);
                uint64_t version = max(revision[a], revision[b]);
                auto& seen = examined[offsets[i] + index];
                if (seen == version)
                    continue;
                seen = version;
                auto it = checked.find(key);
                if (it == checked.end() || it->second.version != version) {
                    bool optimal = false;
                    bool moved = cut_pair(a, b, optimal);
                    checked[key] = {moved && optimal ? max(revision[a], revision[b]) : version, optimal};
                    if (moved) {
                        changed = true;
                        break;
                    }
                    if (optimal)
                        continue;
                } else if (it->second.optimal)
                    continue;
                if (!replacement.empty()) {
                    size_t arc = original_arcs[offsets[i] + index];
                    double proposed = replacing(i, j, arc) + replacing(j, i, arc ^ 1);
                    if (proposed >= costs[a] + costs[b])
                        continue;
                }
                part.swap_points(i, j);
                if (accept(a, b)) {
                    changed = true;
                    break;
                }
                part.swap_points(i, j);
                if (expired())
                    break;
            }
        }
        if (!changed && !expired())
            for (int attempt = 0; attempt < 6 && !changed && !expired(); ++attempt)
                changed = permute_points();
        if (!changed && !expired()) {
            double value = accumulate(costs.begin(), costs.end(), 0.0);
            if (value < best_value) {
                best_value = value;
                best_costs = costs;
                best_edges = edges;
                best_labels = part.labels();
                failures = 0;
            } else {
                part = ClusteringPartition(n, k, best_labels);
                costs = best_costs;
                edges = best_edges;
                fill(revision.begin(), revision.end(), ++generation);
                ++failures;
            }
            for (int attempt = 0; attempt < 4 && !changed && !expired(); ++attempt)
                changed = rebuild_region(min(k, 3 + random.randrange(5)), attempt == 3 && failures % 2 == 1);
            if (changed)
                continue;
            // 停滞したら近い点を数組交換し、その周囲で再び降下する。
            const int depth = min(8, 2 + failures / 2);
            int kicked = 0;
            for (int attempt = 0; attempt < 12 * depth && kicked < depth; ++attempt) {
                int i = random.randrange(n);
                if (neighbors[i].empty())
                    continue;
                int j = neighbors[i][random.randrange(neighbors[i].size())];
                int a = part.label(i), b = part.label(j);
                if (a == b || (part.cluster_size(a) == 1 && part.cluster_size(b) == 1))
                    continue;
                part.swap_points(i, j);
                for (int g : {a, b}) {
                    costs[g] = tree.build(part.members(g), distance);
                    tree.save_edges(part.members(g), edges[g]);
                    revision[g] = ++generation;
                }
                ++kicked;
            }
            changed = kicked != 0;
        }
    }
    if (!best_labels.empty() && best_value < accumulate(costs.begin(), costs.end(), 0.0)) {
        part = ClusteringPartition(n, k, move(best_labels));
        edges = move(best_edges);
        costs = move(best_costs);
    }
    return pack();
}

inline int point_count(const vector<int>& sizes) {
    if (sizes.empty())
        throw invalid_argument("clustering_forest: empty size list");
    int n = 0;
    for (int s : sizes) {
        if (s < 1 || s > numeric_limits<int>::max() - n)
            throw invalid_argument("clustering_forest: invalid size");
        n += s;
    }
    return n;
}

template <class Distance>
ClusteringForestResult initialize(const vector<int>& sizes, const vector<vector<int>>* supplied, int neighbor_count,
                                  Distance& distance, double ms, uint32_t seed,
                                  const vector<pair<int, int>>* supplied_mst = nullptr,
                                  Clock::time_point start = Clock::now()) {
    if (!isfinite(ms) || ms < 0 || neighbor_count < 0)
        throw invalid_argument("clustering_forest: invalid arguments");
    int n = point_count(sizes);
    if (supplied && supplied->size() != (size_t)n)
        throw invalid_argument("clustering_forest: invalid neighbor count");
    vector<vector<int>> automatic(supplied ? 0 : n);
    const auto& neighbors = supplied ? *supplied : automatic;
    vector<int> ids(n);
    iota(ids.begin(), ids.end(), 0);
    if (supplied_mst && (sizes.size() == 1 || sizes.size() == (size_t)n)) {
        Tree tree;
        double value = tree.from_edges(n, *supplied_mst, distance);
        for (const auto& row : neighbors)
            for (int j : row)
                if (j < 0 || j >= n)
                    throw invalid_argument("clustering_forest: invalid neighbor");
        ClusteringForestResult result;
        if (sizes.size() == 1) {
            fill(ids.begin(), ids.end(), 0);
            result.edges = *supplied_mst;
            result.total_cost = result.lower_bound = value;
        }
        result.labels = move(ids);
        return result;
    }
    if (sizes.size() == 1 || sizes.size() == (size_t)n) {
        if (sizes.size() == 1)
            fill(ids.begin(), ids.end(), 0);
        auto answer = improve(move(ids), sizes.size(), neighbors, distance, start, ms, seed);
        answer.lower_bound = answer.total_cost;
        return answer;
    }
    auto solve = [&](auto& cost) -> ClusteringForestResult {
        Tree tree;
        if (supplied_mst)
            tree.from_edges(n, *supplied_mst, cost);
        else if (supplied || ms == 0 || neighbor_count == 0)
            tree.build(ids, cost);
        else {
            const int keep = min(neighbor_count, n - 1);
            vector<vector<pair<double, int>>> heaps(n);
            auto offer = [&](int i, pair<double, int> entry) {
                auto& heap = heaps[i];
                if ((int)heap.size() == keep) {
                    if (entry >= heap.front())
                        return;
                    pop_heap(heap.begin(), heap.end());
                    heap.back() = entry;
                } else
                    heap.push_back(entry);
                push_heap(heap.begin(), heap.end());
            };
            // Prim 法で各無向辺の重みを 1 回ずつ求めるときに、両端の近傍候補も集計する。
            auto observe = [&](int i, int j) {
                double w = cost(i, j);
                if (!isfinite(w) || w < 0)
                    throw domain_error("clustering_forest: invalid edge cost");
                offer(i, {w, j});
                offer(j, {w, i});
                return w;
            };
            tree.build(ids, observe);
            for (int i = 0; i < n; ++i) {
                sort_heap(heaps[i].begin(), heaps[i].end());
                automatic[i].reserve(heaps[i].size());
                for (auto [w, j] : heaps[i])
                    automatic[i].push_back(j);
            }
        }
        // 全体の MST の軽い n-k 辺は、個数制約を外した最小全域森を与える。
        const int retained = n - (int)sizes.size();
        vector<int> children(n - 1);
        iota(children.begin(), children.end(), 1);
        nth_element(children.begin(), children.begin() + retained, children.end(), [&](int a, int b) {
            return tree.weight[a] < tree.weight[b] || (tree.weight[a] == tree.weight[b] && a < b);
        });
        vector<unsigned char> keep(n);
        double lower = 0;
        for (int i = 0; i < retained; ++i) {
            int v = children[i];
            keep[v] = 1;
            lower += tree.weight[v];
        }
        vector<int> component(n), counts(n), roots, groups(sizes.size());
        for (int v : tree.order) {
            component[v] = keep[v] ? component[tree.parent[v]] : v;
            if (!counts[component[v]]++)
                roots.push_back(component[v]);
        }
        iota(groups.begin(), groups.end(), 0);
        stable_sort(roots.begin(), roots.end(), [&](int a, int b) { return counts[a] < counts[b]; });
        stable_sort(groups.begin(), groups.end(), [&](int a, int b) { return sizes[a] < sizes[b]; });
        if (equal(roots.begin(), roots.end(), groups.begin(), [&](int r, int c) { return counts[r] == sizes[c]; })) {
            if (supplied)
                for (const auto& row : *supplied)
                    for (int j : row)
                        if (j < 0 || j >= n)
                            throw invalid_argument("clustering_forest: invalid neighbor");
            ClusteringForestResult answer;
            for (int g = 0; g < (int)groups.size(); ++g)
                counts[roots[g]] = groups[g];
            answer.labels.resize(n);
            for (int v = 0; v < n; ++v)
                answer.labels[v] = counts[component[v]];
            answer.edges.reserve(retained);
            for (int i = 0; i < retained; ++i) {
                int v = children[i];
                answer.edges.emplace_back(v, tree.parent[v]);
            }
            answer.total_cost = answer.lower_bound = lower;
            return answer;
        }
        auto labels = cut_initial_tree(tree, sizes);
        auto elapsed = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
        if (elapsed() < ms * 0.23) {
            Tree work;
            auto evaluate = [&](const vector<int>& lab) {
                vector<vector<int>> groups(sizes.size());
                for (int i = 0; i < n; ++i)
                    groups[lab[i]].push_back(i);
                double sum = 0;
                for (const auto& group : groups)
                    sum += work.build(group, cost);
                return sum;
            };
            double incumbent = evaluate(labels);
            Random random(seed);
            for (int trial = 0; trial < 8 && elapsed() < ms * 0.23; ++trial) {
                auto alternative =
                    cut_initial_tree(tree, sizes, random.randrange(n), true, (trial % 3) * 0.35, trial % 2 == 0);
                double value = evaluate(alternative);
                if (value < incumbent) {
                    incumbent = value;
                    labels = move(alternative);
                }
            }
        }
        if (!supplied && ms > 0 && neighbor_count > 0 && elapsed() < ms * 0.65) {
            vector<vector<int>> groups(sizes.size()), contacts(sizes.size());
            for (int i = 0; i < n; ++i)
                groups[labels[i]].push_back(i);
            for (int v = 1; v < n; ++v) {
                int a = labels[v], b = labels[tree.parent[v]];
                if (a != b) {
                    contacts[a].push_back(b);
                    contacts[b].push_back(a);
                }
            }
            for (auto& list : contacts) {
                sort(list.begin(), list.end());
                list.erase(unique(list.begin(), list.end()), list.end());
            }
            for (int i = 0; i < n; ++i) {
                int a = labels[i], outside = 0;
                for (int j : automatic[i])
                    outside += labels[j] != a;
                if (outside >= 3)
                    continue;
                array<pair<double, int>, 3> best;
                best.fill({numeric_limits<double>::infinity(), -1});
                for (int group : contacts[a])
                    for (int j : groups[group]) {
                        auto candidate = pair(double(cost(i, j)), j);
                        if (candidate >= best.back())
                            continue;
                        for (auto& value : best)
                            if (candidate < value)
                                swap(candidate, value);
                    }
                for (auto [w, j] : best)
                    if (j >= 0 && find(automatic[i].begin(), automatic[i].end(), j) == automatic[i].end())
                        automatic[i].push_back(j);
            }
        }
        auto answer = improve(move(labels), sizes.size(), neighbors, cost, start, ms, seed);
        answer.lower_bound = min(lower, answer.total_cost);
        return answer;
    };
    // 最初の Prim 法が全点対を参照する小規模入力では、その重みを局所探索にも使用する。
    if (!supplied_mst && ms > 0 && (long long)n * n <= 1500000) {
        vector<double> table((size_t)n * n);
        for (int i = 0; i < n; ++i)
            for (int j = 0; j < i; ++j) {
                double w = distance(i, j);
                if (!isfinite(w) || w < 0)
                    throw domain_error("clustering_forest: invalid edge cost");
                table[(size_t)i * n + j] = table[(size_t)j * n + i] = w;
            }
        auto lookup = [&](int i, int j) { return table[(size_t)i * n + j]; };
        return solve(lookup);
    }
    return solve(distance);
}
}

/// @brief 指定サイズの各組に全域木を張り、辺重みの総和を改善する / 時間予算は ms
/// distance(i,j) は有限・非負・対称な辺重み。各点の近い neighbor_count 点を自動で候補にする
template <class Distance>
ClusteringForestResult clustering_forest(const vector<int>& sizes, Distance distance, double time_ms,
                                         uint32_t seed = 23, int neighbor_count = 8) {
    return clustering_forest_detail::initialize(sizes, nullptr, neighbor_count, distance, time_ms, seed);
}

/// @brief 点ごとに交換先の候補を指定してサイズ固定の森を構築する / 初期化 O(n² + 候補数の合計)
template <class Distance>
ClusteringForestResult clustering_forest(const vector<int>& sizes, const vector<vector<int>>& neighbors,
                                         Distance distance, double time_ms, uint32_t seed = 23) {
    return clustering_forest_detail::initialize(sizes, &neighbors, 0, distance, time_ms, seed);
}

/// @brief 全点の最小全域木が既知の場合に、その辺から指定サイズの森を作る / 全点対の初期走査を省く
/// mst は点番号の対 n-1 個。distance の最小全域木を指定する。neighbors は局所探索で試す交換相手
template <class Distance>
ClusteringForestResult clustering_forest_from_mst(const vector<int>& sizes, const vector<pair<int, int>>& mst,
                                                  const vector<vector<int>>& neighbors, Distance distance,
                                                  double time_ms, uint32_t seed = 23) {
    return clustering_forest_detail::initialize(sizes, &neighbors, 0, distance, time_ms, seed, &mst);
}

/// @brief 初期所属の各組の点数を維持し、全域木の総コストを改善する / 最良の所属と木の辺を返す
template <class Distance>
ClusteringForestResult clustering_forest_from_labels(const vector<int>& labels, int k,
                                                     const vector<vector<int>>& neighbors, Distance distance,
                                                     double time_ms, uint32_t seed = 23) {
    auto start = clustering_forest_detail::Clock::now();
    if (!isfinite(time_ms) || time_ms < 0 || labels.size() > (size_t)numeric_limits<int>::max() || k < 1 ||
        (size_t)k > labels.size())
        throw invalid_argument("clustering_forest: invalid arguments");
    return clustering_forest_detail::improve(labels, k, neighbors, distance, start, time_ms, seed);
}
}
