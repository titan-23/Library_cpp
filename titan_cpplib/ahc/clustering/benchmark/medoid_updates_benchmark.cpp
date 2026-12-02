/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/medoid_updates_benchmark.cpp
// AHC036 の道路グラフの最短距離で、代表点の入れ替えを 2 秒以内に何回評価できるかを計測する
#include <chrono>
#include <ctime>
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <queue>
#include "titan_cpplib/ahc/clustering/kmedoids.cpp"
using namespace std;
using namespace titan23;
namespace {
using Clock = chrono::steady_clock;
void run(string file, string method, bool directed, int k, int budget, uint32_t seed, bool best_swap) {
    ifstream in(file);
    int n, m, t, la, lb;
    if (!(in >> n >> m >> t >> la >> lb) || n <= k || k <= 0)
        throw invalid_argument("medoids benchmark: invalid problem");
    vector<vector<pair<int, int>>> edges(n);
    for (int e = 0; e < m; ++e) {
        int a, b;
        in >> a >> b;
        edges.at(a).push_back({b, 1});
        edges.at(b).push_back({a, directed ? 2 : 1});
    }
    const auto start = Clock::now();
    auto cpu_start = clock();
    auto ms = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    vector<int> matrix((size_t)n * n);
    for (int i = 0; i < n; ++i) {
        int* r = matrix.data() + (size_t)i * n;
        fill_n(r, n, numeric_limits<int>::max());
        r[i] = 0;
        using Pair = pair<int, int>;
        priority_queue<Pair, vector<Pair>, greater<Pair>> q;
        q.push({0, i});
        while (!q.empty()) {
            auto [d, v] = q.top();
            q.pop();
            if (d != r[v])
                continue;
            for (auto [u, w] : edges[v])
                if (d + w < r[u]) {
                    r[u] = d + w;
                    q.push({r[u], u});
                }
        }
        if (find(r, r + n, numeric_limits<int>::max()) != r + n)
            throw invalid_argument("medoids benchmark: disconnected graph");
    }
    double apsp = ms();
    Random random(seed);
    vector<int> order(n);
    iota(order.begin(), order.end(), 0);
    random.shuffle(order);
    vector<int> meds(order.begin(), order.begin() + k), slot(n, -1);
    for (int c = 0; c < k; ++c)
        slot[meds[c]] = c;
    uint64_t calls = 0;
    auto cost = [&](int i, int j) {
        ++calls;
        return matrix[(size_t)i * n + j];
    };
    optional<KMedoidsState<decltype(cost)>> state;
    auto metric_cost = kmedoids_metric_distance(cost);
    optional<KMedoidsState<decltype(metric_cost)>> metric;
    int64_t current = 0;
    if (method == "state" || method == "state-stream") {
        state.emplace(n, meds, cost, method == "state-stream" ? 0 : 4u * 1024u * 1024u);
        current = state->total_cost();
    } else if (method == "metric" || method == "metric-stream") {
        metric.emplace(n, meds, metric_cost, method == "metric-stream" ? 0 : 4u * 1024u * 1024u);
        current = metric->total_cost();
    } else
        for (int i = 0; i < n; ++i) {
            int x = numeric_limits<int>::max();
            for (int c : meds)
                x = min(x, cost(i, c));
            current += x;
        }
    const double init = ms();
    int complete = 0, accepted = 0;
    uint64_t hash = 0;
    vector<int64_t> penalty(k);
    clustering_benchmark_detail::LatencySample sample;
    while (ms() < budget) {
        int pos = k + random.randrange(n - k), h = order[pos], requested = best_swap ? -1 : random.randrange(k);
        double t0 = ms();
        int c = -1;
        int64_t delta;
        if (state) {
            auto swap = state->prepare(h, requested);
            c = swap->cluster;
            delta = swap->delta;
        } else if (metric) {
            auto swap = metric->prepare(h, requested);
            c = swap->cluster;
            delta = swap->delta;
        } else if (!best_swap) {
            c = requested;
            int old = meds[c];
            meds[c] = h;
            int64_t next = 0;
            for (int i = 0; i < n; ++i) {
                int best = numeric_limits<int>::max();
                for (int j : meds)
                    best = min(best, cost(i, j));
                next += best;
            }
            meds[c] = old;
            delta = next - current;
        } else {
            fill(penalty.begin(), penalty.end(), 0);
            int64_t common = 0;
            for (int i = 0; i < n; ++i) {
                int a = numeric_limits<int>::max(), b = a, owner = -1;
                for (int j = 0; j < k; ++j) {
                    int v = cost(i, meds[j]);
                    if (v < a || (v == a && slot[i] == j)) {
                        b = a;
                        a = v;
                        owner = j;
                    } else
                        b = min(b, v);
                }
                int v = cost(i, h), first = min(v, a);
                common += first - a;
                penalty[owner] += min(v, b) - first;
            }
            c = min_element(penalty.begin(), penalty.end()) - penalty.begin();
            delta = common + penalty[c];
        }
        bool accept = random.randrange(16) == 0;
        if (accept) {
            if (state)
                state->advance();
            if (metric)
                metric->advance();
            int old = meds[c];
            meds[c] = h;
            slot[old] = -1;
            slot[h] = c;
            // order の後半は非代表点だけの列として使う
            order[pos] = old;
            current += delta;
        }
        double end = ms();
        if (end >= budget)
            break;
        ++complete;
        accepted += accept;
        sample.observe((end - t0) * 1000);
        hash = hash * 1000003ULL + uint64_t(delta);
        hash = hash * 1000003ULL + c;
        if ((complete & (complete - 1)) == 0)
            cout << file << ',' << method << ',' << directed << ',' << best_swap << ',' << k << ',' << seed
                 << ",prefix," << complete << ',' << accepted << ',' << hash << ',' << current << ',' << calls << ','
                 << apsp << ',' << init << ',' << end << ",0,0," << 1000. * (clock() - cpu_start) / CLOCKS_PER_SEC
                 << '\n';
    }
    double wall = ms(), cpu_ms = 1000. * (clock() - cpu_start) / CLOCKS_PER_SEC;
    int64_t audited = 0;
    for (int i = 0; i < n; ++i) {
        int x = numeric_limits<int>::max();
        for (int c : meds)
            x = min(x, matrix[(size_t)i * n + c]);
        audited += x;
    }
    if (current != audited || (state && (state->total_cost() != audited || state->result().medoids != meds)) ||
        (metric && (metric->total_cost() != audited || metric->result().medoids != meds)))
        throw logic_error("inconsistent medoid state");
    auto percentiles = sample.quantiles();
    cout << file << ',' << method << ',' << directed << ',' << best_swap << ',' << k << ',' << seed << ",final,"
         << complete << ',' << accepted << ',' << hash << ',' << current << ',' << calls << ',' << apsp << ',' << init
         << ',' << wall << ',' << percentiles[0] << ',' << percentiles[2] << ',' << cpu_ms << '\n';
}
}
int main(int argc, char** argv) {
    if (argc < 8)
        return 1;
    string method = argv[1];
    bool directed = stoi(argv[2]), best = stoi(argv[3]);
    int k = stoi(argv[4]), ms = stoi(argv[5]);
    uint32_t seed = stoul(argv[6]);
    if ((method != "state" && method != "metric" && method != "state-stream" && method != "metric-stream" &&
         method != "full") ||
        (directed && (method == "metric" || method == "metric-stream")) || ms < 1 || ms > 2000)
        return 1;
    cout << setprecision(14)
         << "case,method,directed,best_swap,k,seed,kind,steps,accepted,hash,cost,calls,apsp_ms,init_ms,wall_ms,p50_us,"
            "p99_us,cpu_ms\n";
    for (int arg = 7; arg < argc; ++arg)
        run(argv[arg], method, directed, k, ms, seed, best);
}
