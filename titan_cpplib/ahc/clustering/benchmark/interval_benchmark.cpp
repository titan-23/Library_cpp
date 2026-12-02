/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/interval_benchmark.cpp
// 各問題の第 1 座標を使用し、点数条件を左から順に与えた区間クラスタリングを計測する。
#include <chrono>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/clustering_1d.cpp"
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
using namespace std;
using namespace titan23;

int main(int argc, char** argv) {
    if (argc < 3)
        return 1;
    string method = argv[1];
    int first = 2, groups = 0, lower = 1, upper = numeric_limits<int>::max();
    bool range_given = false;
    double time_ms = 50;
    long double opening_cost = 1;
    while (first < argc && string(argv[first]).starts_with("--")) {
        string option = argv[first++];
        if (option == "--groups" && first < argc)
            groups = stoi(argv[first++]);
        else if (option == "--range" && first + 1 < argc) {
            range_given = true;
            lower = stoi(argv[first++]);
            upper = stoi(argv[first++]);
        } else if (option == "--time-ms" && first < argc)
            time_ms = stod(argv[first++]);
        else if (option == "--opening-cost" && first < argc)
            opening_cost = stold(argv[first++]);
        else
            return 1;
    }
    if (first == argc || groups < 0 || lower < 1 || upper < lower || !(time_ms >= 0) || !isfinite(time_ms))
        return 1;
    cout << "case,method,n,k,cost,elapsed_ms\n";
    for (int f = first; f < argc; ++f) {
        auto data = read_clustering_benchmark_case(argv[f]);
        if (groups || range_given) {
            if (groups > (int)data.points.size())
                return 1;
            if (groups)
                data.cluster_count = groups;
            data.ranges.assign(data.cluster_count, {lower, min<int>(upper, data.points.size())});
        }
        vector<double> x;
        vector<array<double, 1>> points;
        for (const auto& p : data.points) {
            x.push_back(p[0]);
            points.push_back({p[0]});
        }
        vector<ClusterSizeRange> limits;
        for (auto r : data.ranges)
            limits.push_back({r.lower, r.upper});
        auto start = chrono::steady_clock::now();
        vector<int> labels;
        long double cost = 0;
        if (method == "dp") {
            auto r = kmeans_1d_ordered(x, limits);
            labels = move(r.labels);
            cost = r.total_cost;
        } else if (method == "penalized") {
            ClusterSizeRange bound{lower, min<int>(upper, x.size())};
            auto r = kmeans_1d_penalized(x, opening_cost, bound);
            labels = move(r.labels);
            cost = r.total_cost;
            data.cluster_count = r.centers.size();
            data.ranges.assign(data.cluster_count, {bound.lower, bound.upper});
            limits.assign(data.cluster_count, bound);
        } else if (method == "medians") {
            vector<long long> integer;
            for (double v : x)
                integer.push_back(llround(v * 1000));
            auto r = kmedians_1d_ordered(integer, limits);
            labels = move(r.labels);
            cost = (long double)r.total_cost;
        } else if (method == "search") {
            auto r = clustering_search(points, limits, time_ms);
            labels = move(r.labels);
            cost = r.total_cost;
        } else
            return 1;
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
        if (!clustering_benchmark_valid_labels(data, labels))
            throw logic_error("invalid interval sizes");
        cout << data.name << ',' << method << ',' << x.size() << ',' << limits.size() << ',' << setprecision(18) << cost
             << ',' << ms << endl;
    }
}
