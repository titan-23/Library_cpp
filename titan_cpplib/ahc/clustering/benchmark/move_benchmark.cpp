/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/move_benchmark.cpp
// 同じ移動・交換・循環を外側の探索から指定し、差分と所属全体からの再計算を比較する
#include <chrono>
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/clustering_sa.cpp"
using namespace std;
using namespace titan23;

namespace {
using Clock = chrono::steady_clock;
void run(const ClusteringBenchmarkCase& data, string method, int budget, int iterations, uint32_t seed) {
    int n = data.points.size(), k = data.cluster_count;
    vector<int> labels(n);
    vector<ClusterSizeRange> ranges;
    long long rest = n;
    for (auto r : data.ranges) {
        ranges.push_back({r.lower, r.upper});
        rest -= r.lower;
    }
    vector<int> sizes(k);
    for (int c = 0; c < k; ++c)
        sizes[c] = ranges[c].lower;
    while (rest)
        for (int c = 0; c < k && rest; ++c)
            if (sizes[c] < ranges[c].upper) {
                ++sizes[c];
                --rest;
            }
    int position = 0;
    for (int c = 0; c < k; ++c)
        for (int j = 0; j < sizes[c]; ++j)
            labels[position++] = c;
    Random rng(seed);
    rng.shuffle(labels);
    auto start = Clock::now();
    auto ms = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    ClusteringSaProblem problem(data.points);
    optional<ClusteringSaState> state;
    optional<ClusteringPartition> whole;
    if (method == "delta")
        state.emplace(problem, labels, ranges);
    else
        whole.emplace(n, k, labels);
    double cost = state ? state->total_cost() : clustering_sa_detail::measure(problem, labels, ranges, nullptr);
    const double setup = ms();
    double last_time = setup;
    uint64_t hash = 0;
    int evaluated = 0, accepted = 0;
    clustering_benchmark_detail::LatencySample sample;
    for (int step = 0; step < iterations && ms() < budget; ++step) {
        const auto& part = state ? state->partition() : *whole;
        auto move = propose_clustering_move(part, ranges, 1 + rng.randrange(3), rng);
        if (!move)
            continue;
        double begin = ms();
        double change;
        if (state) {
            auto result = state->prepare(*move);
            if (!result)
                throw logic_error("lost a feasible proposal");
            change = *result;
        } else {
            for (int j = 0; j < move->count; ++j)
                labels[move->points[j]] = move->to[j];
            change = clustering_sa_detail::measure(problem, labels, ranges, nullptr) - cost;
            for (int j = 0; j < move->count; ++j)
                labels[move->points[j]] = move->from[j];
        }
        // 両方式で同じ状態列をたどるため、採択は候補番号から決める
        bool accept = (rng.rand_u64() & 15) == 0;
        if (accept) {
            if (state) {
                state->advance();
                cost = state->total_cost();
            } else {
                move->apply(*whole, ranges);
                for (int j = 0; j < move->count; ++j)
                    labels[move->points[j]] = move->to[j];
                cost += change;
            }
        } else if (state)
            state->rollback();
        last_time = ms();
        if (last_time > budget)
            break;
        sample.observe((last_time - begin) * 1000.);
        ++evaluated;
        accepted += accept;
        hash = hash * 0x9e3779b97f4a7c15ULL + move->points[0] + uint64_t(accept) * n;
        if ((evaluated & (evaluated - 1)) == 0)
            cout << data.name << ',' << method << ',' << seed << ",prefix," << evaluated << ',' << accepted << ','
                 << hash << ',' << cost << ',' << setup << ',' << last_time << ",0,0,0\n";
    }
    const auto& current = state ? state->partition().labels() : whole->labels();
    double actual = clustering_sa_detail::measure(problem, current, ranges, nullptr);
    if (abs(cost - actual) > 1e-8 * max(1., actual))
        throw logic_error("inconsistent local move SSE");
    auto [p50, p95, p99] = sample.quantiles();
    cout << data.name << ',' << method << ',' << seed << ",final," << evaluated << ',' << accepted << ',' << hash << ','
         << actual << ',' << setup << ',' << last_time << ',' << p50 << ',' << p95 << ',' << p99 << '\n';
}
}
int main(int argc, char** argv) {
    if (argc < 6)
        return 1;
    string method = argv[1];
    int ms = stoi(argv[2]), iterations = stoi(argv[3]);
    uint32_t seed = stoul(argv[4]);
    if ((method != "delta" && method != "full") || ms < 1 || ms > 2000 || iterations < 1)
        return 1;
    cout << setprecision(16)
         << "case,method,seed,kind,evaluated,accepted,hash,sse,setup_ms,wall_ms,p50_us,p95_us,p99_us\n";
    for (int i = 5; i < argc; ++i)
        run(read_clustering_benchmark_case(argv[i]), method, ms, iterations, seed);
}
