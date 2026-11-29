/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/ahc045_roads.cpp
// AHC045 のローカル生成器の入力を読み、クエリなしで構築した道路の長さを比較する。
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <string>
#include <tuple>
#include "titan_cpplib/ahc/clustering/clustering_move.cpp"
#include "titan_cpplib/ahc/clustering/benchmark/ahc045_case.cpp"
#include "titan_cpplib/ahc/clustering/clustering_forest.cpp"
#include "titan_cpplib/ds/union_find.cpp"
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
#include "titan_cpplib/ahc/clustering/clustering_sa.cpp"
using namespace std;
using namespace titan23;

namespace {
using Point = array<double, 2>;
using Edge = pair<int, int>;

using ahc045_benchmark_detail::tree;

// 長さ w+1 の離散一様分布の偶数次キュムラント。
struct AxisMoments {
    double variance, fourth;
    explicit AxisMoments(double w = 0) {
        double v = w * (w + 2), side2 = v + 1;
        variance = v / 12;
        fourth = -v * (side2 + 1) / 120;
    }
};

// D を辺の長さの二乗とし、sqrt(D) を E[D] の周りで 2 次まで展開する。
double expected_length(double dx, double dy, const array<AxisMoments, 2>& a, const array<AxisMoments, 2>& b) {
    double vx = a[0].variance + b[0].variance, vy = a[1].variance + b[1].variance;
    double kx = a[0].fourth + b[0].fourth, ky = a[1].fourth + b[1].fourth;
    double distance = dx * dx + dy * dy, m = distance + vx + vy;
    if (m == 0)
        return 0;
    double v = 4 * (dx * dx * vx + dy * dy * vy) + 2 * (vx * vx + vy * vy) + kx + ky;
    return sqrt(m) * (1 - max(0.0, v) / (8 * m * m));
}

void measure(const string& path, double ms, string method, uint32_t seed) {
    ifstream input(path);
    int n, k, queries, limit, width;
    if (!(input >> n >> k >> queries >> limit >> width) || n <= 0 || k < 1 || k > n)
        throw invalid_argument("invalid AHC045 input");
    vector<int> sizes(k);
    for (int& size : sizes) input >> size;
    auto ranges = make_exact_clustering_size_ranges(sizes);
    check_clustering_size_ranges(n, ranges);
    vector<Point> points(n);
    vector<double> variance(n);
    vector<array<AxisMoments, 2>> moments(n);
    for (int i = 0; i < n; ++i) {
        int lx, rx, ly, ry;
        if (!(input >> lx >> rx >> ly >> ry)) throw invalid_argument("missing bounds");
        points[i] = {(lx + rx) * 0.5, (ly + ry) * 0.5};
        double dx = rx - lx, dy = ry - ly;
        moments[i] = {AxisMoments(dx), AxisMoments(dy)};
        variance[i] = (dx * (dx + 2) + dy * (dy + 2)) / 12;
    }
    Timer timer;
    vector<int> labels;
    vector<Edge> edges;
    bool forest = method.starts_with("forest");
    bool use_moment = method == "forest_moment";
    bool use_variance = method == "forest_rect";
    auto distance = [&](int i, int j) {
        double dx = points[i][0] - points[j][0], dy = points[i][1] - points[j][1];
        if (use_moment)
            return expected_length(dx, dy, moments[i], moments[j]);
        double uncertainty = use_variance ? variance[i] + variance[j] : 0;
        return sqrt(dx * dx + dy * dy + uncertainty);
    };
    double reported_cost = 0;
    if (forest) {
        auto result = clustering_forest(sizes, distance, max(0.0, ms - timer.elapsed()), seed);
        reported_cost = result.total_cost;
        labels = move(result.labels);
        edges = move(result.edges);
    } else if (method == "sa" || method == "roads") {
        auto initial = kmeans_euclidean(points, k, {100, seed});
        auto feasible = repair_clustering_labels(move(initial.labels), ranges, [&](int i, int c) {
            return euclidean_kmeans_detail::SquaredDistance{}(points[i], initial.centers[c]);
        });
        ClusteringSaProblem problem(points);
        double budget = method == "sa" ? ms : ms * 0.5;
        labels = clustering_sa_from_labels(problem, feasible, ranges, max(0.0, budget - timer.elapsed()), {}, seed).labels;
    } else {
        labels = clustering_search(points, sizes, ms, seed).labels;
    }
    ClusteringPartition partition(n, k, move(labels));
    if (method == "roads" && k >= 2) {
        Random random(seed);
        vector<double> costs(k);
        for (int c = 0; c < k; ++c) costs[c] = tree(partition.members(c), points);
        vector<vector<int>> neighbors(n);
        vector<pair<double, int>> order;
        for (int i = 0; i < n; ++i) {
            order.clear();
            for (int j = 0; j < n; ++j) if (i != j) {
                double dx = points[i][0] - points[j][0], dy = points[i][1] - points[j][1];
                order.emplace_back(dx * dx + dy * dy, j);
            }
            int count = min(16, (int)order.size());
            if (count < (int)order.size()) nth_element(order.begin(), order.begin() + count, order.end());
            for (int l = 0; l < count; ++l) neighbors[i].push_back(order[l].second);
        }
        while (timer.elapsed() < ms) {
            int i = random.randrange(n);
            auto proposal = propose_clustering_swap(partition, i, neighbors[i], random);
            if (!proposal) continue;
            int a = proposal->from[0], b = proposal->from[1];
            auto first = partition.members(a), second = partition.members(b);
            swap(first[partition.position_in_cluster(proposal->points[0])],
                 second[partition.position_in_cluster(proposal->points[1])]);
            double ca = tree(first, points), cb = tree(second, points);
            if (ca + cb < costs[a] + costs[b]) {
                proposal->apply(partition, ranges);
                costs[a] = ca;
                costs[b] = cb;
            }
        }
    }
    for (int c = 0; c < k; ++c) {
        if (partition.cluster_size(c) != sizes[c]) throw logic_error("invalid group size");
        if (!forest) tree(partition.members(c), points, &edges);
    }
    double elapsed = timer.elapsed();
    // 採点に渡す辺が指定した各組の全域木を構成していることを確認する。
    if (edges.size() != (size_t)(n - k)) throw logic_error("invalid edge count");
    UnionFind components(n);
    double estimated = 0;
    for (auto [a, b] : edges) {
        if (a < 0 || a >= n || b < 0 || b >= n || partition.label(a) != partition.label(b) || !components.unite(a, b))
            throw logic_error("invalid forest");
        estimated += distance(a, b);
    }
    if (forest && abs(estimated - reported_cost) > 1e-10 * max(1.0, estimated))
        throw logic_error("forest cost mismatch");
    // すべての道路を決定した後に、採点用の真の座標を読み込む。
    long long length = ahc045_benchmark_detail::score(input, n, edges);
    cout << path << ',' << method << ',' << seed << ',' << length << ',' << elapsed << ',' << estimated << '\n';
}
}

int main(int argc, char** argv) {
    if (argc < 4) return 1;
    double ms = stod(argv[1]);
    uint32_t seed = stoul(argv[2]);
    if (!isfinite(ms) || ms < 0) return 1;
    cout << "case,method,seed,road_length,elapsed_ms,estimated_cost\n";
    vector<string> methods{"search", "sa", "roads", "forest", "forest_rect", "forest_moment"};
    int first = 3;
    if (string(argv[3]).starts_with("--methods=")) {
        string list = string(argv[3]).substr(10);
        methods.clear();
        for (size_t l = 0; l < list.size();) {
            size_t r = list.find(',', l);
            string name = list.substr(l, r == string::npos ? r : r - l);
            if (name != "search" && name != "sa" && name != "roads" && name != "forest" && name != "forest_rect" &&
                name != "forest_moment")
                return 1;
            methods.push_back(name);
            if (r == string::npos)
                break;
            l = r + 1;
        }
        first = 4;
        if (methods.empty() || first == argc)
            return 1;
    }
    for (int f = first; f < argc; ++f) {
        for (const auto& method : methods) measure(argv[f], ms, method, seed);
        rotate(methods.begin(), methods.begin() + 1, methods.end());
    }
}
