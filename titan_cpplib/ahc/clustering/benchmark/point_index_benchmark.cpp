/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/point_index_benchmark.cpp
// 固定した点群で中心を 1 個ずつ入れ替え、最近中心への二乗誤差と所属を求める
#include <chrono>
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include "titan_cpplib/ahc/clustering/euclidean_point_index.cpp"
using namespace std;
using namespace titan23;
int main(int argc, char** argv) {
    if (argc < 8)
        return 1;
    string mode = argv[1];
    int ncap = stoi(argv[2]), k = stoi(argv[3]), produce = stoi(argv[4]), budget = stoi(argv[5]);
    uint32_t seed = stoul(argv[6]);
    if ((mode != "index" && mode != "dense" && mode != "grid" && mode != "seed-index" && mode != "seed-scan") ||
        ncap < 1 || k < 1 || budget < 1 || budget > 2000 || (produce != 0 && produce != 1))
        return 1;
    cout << setprecision(16)
         << "case,n,d,k,mode,labels,seed,record,calls,hash,cost,index_ms,wall_ms,cpu_ms,p50_us,p99_us\n";
    for (int arg = 7; arg < argc; ++arg) {
        auto data = read_clustering_benchmark_case(argv[arg]);
        if ((int)data.points.size() > ncap)
            data.points.resize(ncap);
        int n = data.points.size(), d = data.points[0].size();
        if (n <= k || (int64_t)n * d * k > 50000000)
            continue;
        vector<vector<double>> centers;
        for (int c = 0; c < k; ++c)
            centers.push_back(data.points[(long long)c * n / k]);
        Random random(seed);
        auto start = chrono::steady_clock::now();
        auto cpu = clock();
        auto ms = [&] { return chrono::duration<double, milli>(chrono::steady_clock::now() - start).count(); };
        optional<EuclideanPointIndex> index;
        if (mode == "index" || mode == "seed-index")
            index.emplace(data.points);
        double build = ms(), wall = 0;
        uint64_t hash = 0;
        int steps = 0;
        long double last = 0;
        vector<int> labels(n);
        kmeans_detail::Columns cols;
        kmeans_detail::CenterGrid2D grid;
        clustering_benchmark_detail::LatencySample sample;
        bool seeding = mode == "seed-index" || mode == "seed-scan";
        vector<vector<double>> proposal;
        while (ms() < budget) {
            if (!seeding) {
                int c = random.randrange(k), h = random.randrange(n);
                centers[c] = data.points[h];
            }
            double begin = ms();
            long double value = 0;
            if (seeding) {
                proposal = index ? index->kmeans_pp_centers(k, seed + 1000003u * steps)
                                 : kmeans_pp_centers(data.points, k, seed + 1000003u * steps);
            } else if (index)
                value = produce ? index->assign(centers, labels) : index->assignment_cost(centers);
            else if (mode == "grid" && d == 2 && k >= 64) {
                grid.assign(centers);
                for (int i = 0; i < n; ++i) {
                    auto [id, cost] = grid.nearest_squared(data.points[i].data());
                    value += cost;
                    if (produce)
                        labels[i] = id;
                }
            } else {
                cols.assign(centers);
                int i = 0;
                for (; i + 4 <= n; i += 4) {
                    const double* p[4];
                    int chosen[4];
                    double cost[4];
                    for (int t = 0; t < 4; ++t)
                        p[t] = data.points[i + t].data();
                    kmeans_detail::nearest_squared_batch(p, cols, chosen, cost);
                    for (int t = 0; t < 4; ++t) {
                        value += cost[t];
                        if (produce)
                            labels[i + t] = chosen[t];
                    }
                }
                for (; i < n; ++i) {
                    auto [id, v] = kmeans_detail::nearest_squared(data.points[i].data(), cols);
                    value += v;
                    if (produce)
                        labels[i] = id;
                }
            }
            wall = ms();
            if (wall >= budget)
                break;
            if (seeding)
                centers.swap(proposal);
            sample.observe((wall - begin) * 1000);
            ++steps;
            if (produce && !seeding)
                for (int c : labels)
                    hash = hash * 1000003u + c;
            last = value;
            if ((steps & (steps - 1)) == 0)
                cout << data.name << ',' << n << ',' << d << ',' << k << ',' << mode << ',' << produce << ',' << seed
                     << ",prefix," << steps << ',' << hash << ',' << last << ',' << build << ',' << wall << ','
                     << 1000. * (clock() - cpu) / CLOCKS_PER_SEC << ",0,0\n";
        }
        double measured_cpu = 1000. * (clock() - cpu) / CLOCKS_PER_SEC;
        if (seeding) {
            last = 0;
            euclidean_kmeans_detail::SquaredDistance squared;
            for (const auto& point : data.points) {
                double best = numeric_limits<double>::infinity();
                for (const auto& center : centers)
                    best = min(best, squared(point, center));
                last += best;
            }
        }
        auto [p50, p95, p99] = sample.quantiles();
        cout << data.name << ',' << n << ',' << d << ',' << k << ',' << mode << ',' << produce << ',' << seed
             << ",final," << steps << ',' << hash << ',' << last << ',' << build << ',' << wall << ',' << measured_cpu
             << ',' << p50 << ',' << p99 << '\n';
    }
}
