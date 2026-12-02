/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/forest_benchmark.cpp
// 最初の 2 座標を整数格子へ丸め、同じ点数制約でユークリッド全域木の森を比較する。
#include <chrono>
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/clustering_forest_2d.cpp"
using namespace std;
using namespace titan23;

int main(int argc, char** argv) {
    if (argc < 6)
        return 1;
    string method = argv[1];
    int maximum = stoi(argv[2]), target = stoi(argv[3]);
    double limit = stod(argv[4]);
    if ((method != "dense" && method != "delaunay") || maximum < 1 || target < 1 || !(limit >= 0) || !isfinite(limit))
        return 1;
    cout << "case,method,n,k,cost,lower_bound,elapsed_ms\n";
    for (int arg = 5; arg < argc; ++arg) {
        auto data = read_clustering_benchmark_case(argv[arg]);
        int n = min<int>(maximum, data.points.size()), k = max(1, n / target);
        if (!n || data.points[0].size() < 2)
            return 1;
        vector<IntegerPoint> points(n);
        auto coordinate = [](double value) {
            double x = round(value * 16);
            if (!(x >= numeric_limits<int>::min() && x <= numeric_limits<int>::max()))
                throw invalid_argument("forest benchmark: coordinate is outside the integer grid");
            return int(x);
        };
        for (int i = 0; i < n; ++i)
            points[i] = {coordinate(data.points[i][0]), coordinate(data.points[i][1])};
        vector<int> sizes(k, n / k);
        for (int j = 0; j < n % k; ++j)
            ++sizes[j];
        auto distance = [&](int i, int j) {
            return double(sqrt((long double)euclidean_mst_detail::squared_distance(points[i], points[j])));
        };
        auto start = chrono::steady_clock::now();
        auto tree =
            method == "dense" ? clustering_forest(sizes, distance, limit) : clustering_forest_2d(points, sizes, limit);
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
        if (tree.labels.size() != points.size() || tree.edges.size() != (size_t)(n - k))
            throw logic_error("invalid forest size");
        vector<int> counts(k);
        for (int c : tree.labels)
            ++counts.at(c);
        if (counts != sizes)
            throw logic_error("invalid group sizes");
        UnionFind components(n);
        long double cost = 0;
        for (auto [a, b] : tree.edges) {
            if (tree.labels.at(a) != tree.labels.at(b) || !components.unite(a, b))
                throw logic_error("invalid forest edge");
            cost += distance(a, b);
        }
        if (abs(cost - tree.total_cost) > 1e-9L * max(1.0L, cost) || tree.lower_bound > tree.total_cost)
            throw logic_error("invalid forest cost");
        cout << data.name << ',' << method << ',' << n << ',' << k << ',' << setprecision(17) << cost << ','
             << tree.lower_bound << ',' << ms << '\n';
    }
}
