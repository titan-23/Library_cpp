/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/medoids_benchmark.cpp
// 距離を表に保持しない K-medoids の解と距離関数の呼び出し回数を比較する。
#include <chrono>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/kmedoids.cpp"
using namespace std;
using namespace titan23;
int main(int argc, char** argv) {
    if (argc < 5)
        return 1;
    string method = argv[1];
    double ms = stod(argv[2]);
    uint32_t seed = stoul(argv[3]);
    if (!isfinite(ms) || ms < 0)
        return 1;
    cout << "case,method,seed,n,k,cost,calls,swaps,converged,elapsed_ms\n";
    for (int arg = 4; arg < argc; ++arg) {
        auto p = read_clustering_benchmark_case(argv[arg]);
        int n = p.points.size(), k = p.cluster_count;
        uint64_t calls = 0;
        auto distance = [&](int i, int j) {
            ++calls;
            double value = 0;
            for (size_t a = 0; a < p.points[i].size(); ++a)
                value += abs(p.points[i][a] - p.points[j][a]);
            return value;
        };
        auto start = chrono::steady_clock::now();
        auto elapsed = [&] { return chrono::duration<double, milli>(chrono::steady_clock::now() - start).count(); };
        KMedoidsResult result;
        if (method == "pam")
            result = kmedoids(n, k, distance, 3, seed);
        else if (method == "pam-metric")
            result = kmedoids(n, k, kmedoids_metric_distance(distance), 3, seed);
        else if (method == "search-metric")
            result = kmedoids_search(n, k, kmedoids_metric_distance(distance), ms, seed);
        else if (method == "search")
            result = kmedoids_search(n, k, distance, ms, seed);
        else if (method == "uniform" || method == "weighted") {
            Random random(seed);
            vector<int> order(n);
            iota(order.begin(), order.end(), 0);
            auto run = [&](auto& state) {
                while (elapsed() < ms && state.result.total_cost > 0) {
                    random.shuffle(order);
                    bool changed = false;
                    for (int i : order) {
                        if (elapsed() >= ms)
                            break;
                        changed |= state.try_swap(i, [&] { return elapsed() >= ms; });
                    }
                    if (!changed && elapsed() < ms) {
                        state.result.converged = true;
                        break;
                    }
                }
                return move(state.result);
            };
            if (method == "uniform") {
                vector<int> init = order;
                for (int i = 0; i < k; ++i)
                    swap(init[i], init[random.randrange(i, n)]);
                init.resize(k);
                kmedoids_detail::State state(n, move(init), distance);
                result = run(state);
            } else {
                kmedoids_detail::State state(n, k, distance, random);
                result = run(state);
            }
        } else
            return 1;
        double duration = elapsed();
        uint64_t training_calls = calls;
        long double checked = 0;
        for (int c = 0; c < k; ++c)
            if (result.labels.at(result.medoids.at(c)) != c)
                throw logic_error("invalid representative");
        for (int i = 0; i < n; ++i)
            checked += distance(i, result.medoids.at(result.labels.at(i)));
        if (checked != result.total_cost)
            throw logic_error("inconsistent medoid cost");
        cout << p.name << ',' << method << ',' << seed << ',' << n << ',' << k << ',' << setprecision(18) << checked
             << ',' << training_calls << ',' << result.swaps << ',' << result.converged << ',' << duration << endl;
    }
}
