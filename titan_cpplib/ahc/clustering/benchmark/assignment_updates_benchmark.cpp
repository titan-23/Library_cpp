/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/assignment_updates_benchmark.cpp
// 2 秒の外側ループで、1 辺または 1 点の変更後に最適な割当を何回返せるかを計測する
#include <chrono>
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include <iomanip>
#include <iostream>
#include <random>
#include "titan_cpplib/ahc/clustering/benchmark/assignment_reference.cpp"
#include "titan_cpplib/ahc/clustering/dynamic_clustering_assignment.cpp"
using namespace std;
using namespace titan23;

namespace {
using Clock = chrono::steady_clock;
struct Trace {
    int n, k, levels;
    mt19937_64 random;
    vector<long long> table, offset;
    Trace(int n, int k, int levels, uint64_t seed)
        : n(n), k(k), levels(levels), random(seed), table((size_t)n * k), offset(n) {
        for (int i = 0; i < n; ++i) {
            offset[i] = (i % 2 == 0 ? 1 : -1) * 10000000000LL;
            for (int c = 0; c < k; ++c)
                table[(size_t)i * k + c] = value(i, c);
        }
    }
    long long value(int i, int c) {
        int delta = (i % k) - c;
        return offset[i] + (long long)delta * delta + int(random() % levels) - levels / 2;
    }
};
void run(string method, string change, int n, int k, int ranged, int levels, int ms, int max_steps, uint64_t seed,
         int batch_width) {
    Trace trace(n, k, levels, seed);
    vector<ClusterSizeRange> ranges(k);
    for (int c = 0; c < k; ++c) {
        int size = n / k + (c < n % k);
        int slack = ranged ? max(1, size / 4) : 0;
        ranges[c] = ranged == 2 ? ClusterSizeRange{0, n} : ClusterSizeRange{max(0, size - slack), min(n, size + slack)};
    }
    auto cost = [&](int i, int c) { return trace.table[(size_t)i * k + c]; };
    vector<int> ids(n), columns(k), counts, labels;
    iota(ids.begin(), ids.end(), 0);
    iota(columns.begin(), columns.end(), 0);
    optional<DynamicClusteringAssignment> state;
    optional<ClusteringAuction> warm;
    auto solve = [&]() -> long long {
        if (method == "flow") {
            vector<long long> mins(n);
            __int128 offset = 0;
            for (int i = 0; i < n; ++i) {
                auto a = trace.table.begin() + (size_t)i * k;
                mins[i] = *min_element(a, a + k);
                offset += mins[i];
            }
            auto shifted = [&](int i, int c) { return cost(i, c) - mins[i]; };
            clustering_benchmark_detail::reference_flow(ids, columns, ranges, labels, counts, shifted);
            for (int i = 0; i < n; ++i)
                offset += shifted(i, labels[i]);
            return (long long)offset;
        }
        auto result = method == "cold" ? clustering_auction_assignment(n, ranges, cost) : warm->solve(cost);
        labels = move(result.labels);
        return result.total_cost;
    };
    clustering_benchmark_detail::LatencySample sample;
    auto start = Clock::now();
    auto t = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    long long total = 0;
    if (method == "dynamic" || method == "separate") {
        state.emplace(n, ranges, cost);
        total = state->total_cost();
    } else {
        if (method == "warm")
            warm.emplace(n, ranges);
        total = solve();
    }
    const double init = t();
    uint64_t checksum = 0, boundary_checksum = 0;
    int steps = 0;
    double finished = init;
    vector<int> shuffled = columns;
    vector<int> batch;
    batch.reserve(batch_width);
    for (int iter = 1; iter <= max_steps && t() < ms; ++iter) {
        double begin = t();
        int i = trace.random() % n, c = trace.random() % k;
        bool batched = change == "columns" || change == "fees";
        batch.clear();
        if (batched)
            for (int q = 0; q < batch_width; ++q) {
                swap(shuffled[q], shuffled[q + trace.random() % (k - q)]);
                int g = shuffled[q];
                batch.push_back(g);
                long long fee = int(trace.random() % 31) - 15;
                for (int j = 0; j < n; ++j) {
                    if (change == "fees")
                        trace.table[(size_t)j * k + g] += fee;
                    else
                        trace.table[(size_t)j * k + g] = trace.value(j, g);
                }
            }
        bool column = change == "column" || change == "drift" || (change == "all" && trace.random() % 7 == 0);
        bool row = !column && (change == "row" || ((change == "mixed" || change == "all") && trace.random() % 4 == 0));
        if (!batched && column) {
            long long fee = (trace.random() & 1) ? 1 : -1;
            for (int j = 0; j < n; ++j) {
                long long& v = trace.table[(size_t)j * k + c];
                if (change == "drift")
                    v += fee;
                else
                    v = trace.value(j, c);
            }
        } else if (row) {
            int new_site = trace.random() % n;
            for (int j = 0; j < k; ++j)
                trace.table[(size_t)i * k + j] = trace.value(new_site, j) - trace.offset[new_site] + trace.offset[i];
        } else if (!batched) {
            long long& v = trace.table[(size_t)i * k + c];
            v = trace.value(i, c);
        }
        if (state && batched) {
            if (method == "dynamic")
                total = state->set_columns(batch, cost);
            else
                for (int g : batch)
                    total = state->set_column(g, [&](int j) { return cost(j, g); });
        } else if (state && column)
            total = state->set_column(c, [&](int j) { return cost(j, c); });
        else if (state)
            total = row ? state->set_row(i, [&](int j) { return cost(i, j); }) : state->set_cost(i, c, cost(i, c));
        else
            total = solve();
        finished = t();
        if (finished > ms)
            break;
        steps = iter;
        sample.observe((finished - begin) * 1000);
        checksum = checksum * 0x9e3779b97f4a7c15ULL + (uint64_t)total;
        if ((iter & (iter - 1)) == 0) {
            boundary_checksum = checksum;
            cout << method << ',' << change << ',' << n << ',' << k << ',' << ranged << ',' << levels << ',' << seed
                 << ",prefix," << iter << ',' << checksum << ',' << total << ',' << init << ',' << finished
                 << ",0,0,0\n";
        }
    }
    const auto& result = state ? state->labels() : labels;
    counts.assign(k, 0);
    __int128 audit = 0;
    for (int i = 0; i < n; ++i) {
        int c = result.at(i);
        ++counts.at(c);
        audit += cost(i, c);
    }
    for (int c = 0; c < k; ++c)
        if (counts[c] < ranges[c].lower || counts[c] > ranges[c].upper)
            throw logic_error("infeasible update");
    if (audit != total)
        throw logic_error("invalid update cost");
    auto [p50, p95, p99] = sample.quantiles();
    cout << method << ',' << change << ',' << n << ',' << k << ',' << ranged << ',' << levels << ',' << seed
         << ",final," << steps << ',' << boundary_checksum << ',' << total << ',' << init << ',' << finished << ','
         << p50 << ',' << p95 << ',' << p99 << '\n';
}
}
int main(int argc, char** argv) {
    if (argc != 10 && argc != 11)
        return 1;
    string method = argv[1], change = argv[2];
    if (method != "cold" && method != "warm" && method != "dynamic" && method != "separate" && method != "flow")
        return 1;
    if (change != "edge" && change != "row" && change != "mixed" && change != "column" && change != "drift" &&
        change != "all" && change != "columns" && change != "fees")
        return 1;
    int n = stoi(argv[3]), k = stoi(argv[4]), ranged = stoi(argv[5]), levels = stoi(argv[6]), ms = stoi(argv[7]),
        steps = stoi(argv[8]);
    if (n < 1 || k < 1 || levels < 1 || ms < 1 || ms > 2000 || steps < 1)
        return 1;
    cout << setprecision(12)
         << "method,change,n,k,ranged,levels,seed,kind,steps,hash,cost,init_ms,wall_ms,p50_us,p95_us,p99_us\n";
    int width = argc == 11 ? stoi(argv[10]) : min(4, k);
    if (width < 1 || width > k)
        return 1;
    run(method, change, n, k, ranged, levels, ms, steps, stoull(argv[9]), width);
}
