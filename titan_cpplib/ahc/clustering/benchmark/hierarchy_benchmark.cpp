/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/hierarchy_benchmark.cpp
// 同じ距離関数から統合木を作成し、計算時間と距離の評価回数を比較する
#include <chrono>
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/single_linkage.cpp"
using namespace std;
using namespace titan23;

int main(int argc, char** argv) {
    if (argc < 4)
        return 1;
    string method = argv[1];
    int maximum = stoi(argv[2]);
    if (maximum < 1 || (method != "single" && method != "linear" && method != "complete" && method != "average"))
        return 1;
    cout << "case,method,n,elapsed_ms,evaluations,merge_distance_sum,cut_sse\n";
    for (int index = 3; index < argc; ++index) {
        auto p = read_clustering_benchmark_case(argv[index]);
        int n = min<int>(maximum, p.points.size());
        uint64_t calls = 0;
        auto distance = [&](int a, int b) {
            ++calls;
            double value = 0;
            for (size_t j = 0; j < p.points[a].size(); ++j)
                value += abs(p.points[a][j] - p.points[b][j]);
            return value;
        };
        auto start = chrono::steady_clock::now();
        auto linkage = method == "complete"  ? HierarchicalLinkage::complete
                       : method == "average" ? HierarchicalLinkage::average
                                             : HierarchicalLinkage::single;
        auto result = method == "linear" ? single_linkage_by_index(n, distance)
                                         : hierarchical_clustering_by_index(n, distance, linkage);
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
        long double sum = 0;
        for (auto merge : result.merges)
            sum += merge.distance;
        p.cluster_count = min(p.cluster_count, n);
        p.points.resize(n);
        p.ranges.assign(p.cluster_count, {1, n});
        double cost = clustering_benchmark_cost(p, result.labels(p.cluster_count));
        if (!isfinite(cost))
            throw logic_error("hierarchy benchmark: invalid partition");
        cout << p.name << ',' << method << ',' << n << ',' << setprecision(17) << ms << ',' << calls << ',' << sum
             << ',' << cost << '\n';
    }
}
