/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/center_updates_benchmark.cpp
// 中心を 1 個動かす候補を繰り返し評価し、採択頻度ごとの二乗誤差と処理回数を計測する。
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include "titan_cpplib/ahc/clustering/euclidean_center_state.cpp"
#include "titan_cpplib/ahc/clustering/euclidean_point_index.cpp"
using namespace std;
using namespace titan23;

namespace {
void run(ClusteringBenchmarkCase data, const string& method, int cap, int k, int accept_every, bool labels_needed,
         const string& proposal, int budget, uint32_t seed, bool weighted) {
    if ((int)data.points.size() > cap)
        data.points.resize(cap);
    const int n = data.points.size(), d = data.points[0].size();
    if (proposal == "lattice")
        for (auto& point : data.points)
            for (double& x : point)
                x = round(8 * x) / 8;
    vector<vector<double>> centers;
    for (int c = 0; c < k; ++c)
        centers.push_back(data.points[(int64_t)c * n / k]);
    auto begin = chrono::steady_clock::now();
    clock_t cpu = clock();
    auto elapsed = [&] { return chrono::duration<double, milli>(chrono::steady_clock::now() - begin).count(); };
    optional<EuclideanCenterState> state;
    optional<EuclideanPointIndex> index;
    bool best = method.starts_with("best-");
    vector<int> weights, labels, scratch_labels;
    if (weighted) {
        for (int i = 0; i < n; ++i)
            weights.push_back(i % 17 == 0 ? 0 : 1 + int((uint64_t(i) * 2654435761u) % 32));
    }
    if (method == "index" || method == "best-index")
        index.emplace(data.points);
    else if (weighted)
        state.emplace(data.points, centers, weights, method == "stream" ? 0 : 4u * 1024u * 1024u);
    else
        state.emplace(data.points, centers, method == "stream" ? 0 : 4u * 1024u * 1024u);
    auto index_cost = [&](bool save_labels) {
        if (!weighted && !save_labels)
            return index->assignment_cost(centers);
        auto& out = save_labels ? labels : scratch_labels;
        long double value = index->assign(centers, out);
        if (!weighted)
            return value;
        value = 0;
        for (int i = 0; i < n; ++i)
            if (weights[i]) {
                long double squared = 0;
                for (int a = 0; a < d; ++a) {
                    long double v = (long double)data.points[i][a] - centers[out[i]][a];
                    squared += v * v;
                }
                value += weights[i] * squared;
            }
        return value;
    };
    long double committed = state ? state->total_cost() : index_cost(labels_needed);
    double setup = elapsed(), end = setup;
    Random random(seed);
    vector<double> next(d);
    uint64_t label_hash = 0, last_label_hash = 0, choice_hash = 0;
    int steps = 0;
    long double previous = committed, proposal_sum = 0;
    clustering_benchmark_detail::LatencySample samples;
    auto emit = [&](string_view kind, double p50, double p99) {
        cout << data.name << ',' << n << ',' << d << ',' << k << ',' << method << ',' << accept_every << ','
             << labels_needed << ',' << proposal << ',' << seed << ',' << kind << ',' << steps << ',' << choice_hash
             << ',' << last_label_hash << ',' << previous << ',' << proposal_sum << ',' << setup << ',' << end << ','
             << 1000. * (clock() - cpu) / CLOCKS_PER_SEC << ',' << p50 << ',' << p99 << ',' << weighted << '\n';
    };
    while (elapsed() < budget) {
        int c = random.randrange(k), h = random.randrange(n);
        next = data.points[h];
        if (proposal != "point") {
            const auto& other = data.points[random.randrange(n)];
            for (int a = 0; a < d; ++a)
                next[a] = midpoint(next[a], other[a]);
        }
        double start = elapsed();
        bool take = steps % accept_every == 0;
        long double value;
        if (state) {
            if (!best && accept_every == 1) {
                value = state->set_center(c, next);
            } else {
                long double delta;
                if (method == "best-scan") {
                    c = 0;
                    delta = state->prepare(c, next);
                    for (int id = 1; id < k; ++id) {
                        long double trial = state->prepare(id, next);
                        if (trial < delta) {
                            delta = trial;
                            c = id;
                        }
                    }
                    if (c != k - 1)
                        delta = state->prepare(c, next);
                } else if (best)
                    tie(c, delta) = state->prepare_best(next);
                else
                    delta = state->prepare(c, next);
                value = state->total_cost() + delta;
                if (take)
                    state->advance();
                else
                    state->rollback();
            }
            if (take)
                committed = state->total_cost();
            if (labels_needed)
                labels = state->labels();
        } else {
            if (best) {
                long double lowest = numeric_limits<long double>::infinity();
                for (int id = 0; id < k; ++id) {
                    centers[id].swap(next);
                    long double trial = index_cost(false);
                    centers[id].swap(next);
                    if (trial < lowest) {
                        lowest = trial;
                        c = id;
                    }
                }
            }
            centers[c].swap(next);
            value = index_cost(take && labels_needed);
            if (take)
                committed = value;
            else
                centers[c].swap(next);
        }
        if (labels_needed)
            for (int id : labels)
                label_hash = label_hash * 1000003u + id;
        end = elapsed();
        if (end >= budget)
            break;
        ++steps;
        last_label_hash = label_hash;
        samples.observe((end - start) * 1000);
        previous = committed;
        choice_hash = choice_hash * 1000003u + c;
        proposal_sum += value;
        if ((steps & (steps - 1)) == 0)
            emit("prefix", 0, 0);
    }
    auto [p50, p95, p99] = samples.quantiles();
    emit("final", p50, p99);
}
}
int main(int argc, char** argv) {
    if (argc < 10)
        return 1;
    string method = argv[1], proposal = argv[6];
    int n = stoi(argv[2]), k = stoi(argv[3]), every = stoi(argv[4]), labels = stoi(argv[5]), ms = stoi(argv[7]);
    uint32_t seed = stoul(argv[8]);
    if ((method != "state" && method != "stream" && method != "index" && method != "best-state" &&
         method != "best-scan" && method != "best-index") ||
        (proposal != "point" && proposal != "midpoint" && proposal != "lattice") || n < 1 || k < 1 || every < 1 ||
        (labels != 0 && labels != 1) || ms < 1 || ms > 2000)
        return 1;
    cout << setprecision(18)
         << "case,n,d,k,mode,accept_every,labels,proposal,seed,record,calls,choice_hash,label_hash,cost,"
            "proposal_sum,setup_ms,wall_ms,cpu_ms,p50_us,p99_us,weighted\n";
    bool weighted = string_view(argv[9]) == "--weighted";
    int first = weighted ? 10 : 9;
    if (first == argc)
        return 1;
    for (int i = first; i < argc; ++i)
        run(read_clustering_benchmark_case(argv[i]), method, n, k, every, labels, proposal, ms, seed, weighted);
}
