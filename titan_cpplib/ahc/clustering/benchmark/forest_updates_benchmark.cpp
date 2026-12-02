/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/forest_updates_benchmark.cpp
// 固定した点群から 1 点を抜く場合と、別の点を入れ直す場合を同じ順序で繰り返す
#include <chrono>
#include <iomanip>
#include <iostream>
#include <optional>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/forest_vertex_removal.cpp"
using namespace std;
using namespace titan23;
namespace {
using Clock = chrono::steady_clock;
void run(const ClusteringBenchmarkCase& data, string method, int n, int trials, int budget) {
    n = min<int>(n, data.points.size() / 2);
    if (n < 2 || data.points[0].size() < 2)
        throw invalid_argument("forest updates: too few coordinates");
    vector<array<double, 2>> points;
    for (const auto& v : data.points)
        points.push_back({v[0], v[1]});
    int64_t calls = 0;
    auto weight = [&](int a, int b) {
        ++calls;
        double x = points[a][0] - points[b][0], y = points[a][1] - points[b][1];
        return floor(sqrt(x * x + y * y));
    };
    auto start = Clock::now();
    auto ms = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    optional<ForestVertexRemoval> removal;
    if (method == "all")
        removal.emplace(n, weight);
    clustering_forest_detail::Tree tree;
    vector<double> work;
    int done = 0;
    uint64_t hash = 0;
    const double setup = ms();
    for (int i = 0; i < n && ms() < budget; ++i) {
        auto index = [&](int a) { return a + (a >= i); };
        double deleted;
        ForestInsertionCost insert;
        if (removal) {
            deleted = removal->cost_without(i);
            if (trials)
                insert = removal->insertion_profile(i);
        } else {
            deleted = tree.build_indexed(n - 1, [&](int a, int b) { return weight(index(a), index(b)); });
            if (method == "profile" && trials) {
                vector<tuple<double, int, int>> edges;
                for (int j = 1; j < n - 1; ++j)
                    edges.emplace_back(tree.weight[j], j, tree.parent[j]);
                insert.build(n - 1, move(edges));
            }
        }
        uint64_t row = uint64_t(deleted);
        if (n <= 64 && removal) {
            auto edges = removal->edges_without(i);
            if ((int)edges.size() != n - 2)
                throw logic_error("invalid deletion edge count");
            double sum = 0;
            for (auto [w, a, b] : edges) {
                if (a == i || b == i)
                    throw logic_error("removed vertex in tree");
                sum += w;
            }
            if (sum != deleted)
                throw logic_error("inconsistent removal cost");
        }
        bool complete = true;
        for (int q = 0; q < trials; ++q) {
            if (ms() >= budget) {
                complete = false;
                break;
            }
            int h = n + (size_t(196613) * i + size_t(6700417) * q) % (points.size() - n);
            double cost;
            if (method == "prim")
                cost = tree.build_indexed(n, [&](int a, int b) { return weight(a == i ? h : a, b == i ? h : b); });
            else
                cost = insert.added_cost([&](int a) { return weight(h, index(a)); }, work);
            row = row * 0x9e3779b97f4a7c15ULL + uint64_t(cost);
        }
        if (!complete || ms() > budget)
            break;
        hash = hash * 0x9e3779b97f4a7c15ULL + row;
        ++done;
        if ((done & (done - 1)) == 0)
            cout << data.name << ',' << method << ',' << n << ',' << trials << ",prefix," << done << ',' << hash << ','
                 << calls << ',' << setup << ',' << ms() << '\n';
    }
    cout << data.name << ',' << method << ',' << n << ',' << trials << ",final," << done << ',' << hash << ',' << calls
         << ',' << setup << ',' << ms() << '\n';
}
}
int main(int argc, char** argv) {
    if (argc < 6)
        return 1;
    string method = argv[1];
    int n = stoi(argv[2]), trials = stoi(argv[3]), budget = stoi(argv[4]);
    if ((method != "all" && method != "prim" && method != "profile") || n < 2 || trials < 0 || budget < 1 ||
        budget > 2000)
        return 1;
    cout << setprecision(15) << "case,method,n,trials,kind,done,hash,weight_calls,setup_ms,total_ms\n";
    for (int i = 5; i < argc; ++i)
        run(read_clustering_benchmark_case(argv[i]), method, n, trials, budget);
}
