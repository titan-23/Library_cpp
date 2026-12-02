/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/inner_loop_benchmark.cpp
// 全体の時間を固定し、近い複数組の再分割を何回採択できるか計測する
#include <chrono>
#include "titan_cpplib/ahc/clustering/benchmark/latency_sample.cpp"
#include <ctime>
#include <iomanip>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/benchmark/ahc045_case.cpp"
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
#include "titan_cpplib/ahc/clustering/clustering_refiner.cpp"
using namespace std;
using namespace titan23;

namespace {
using Clock = chrono::steady_clock;
struct InnerResult {
    vector<int> labels;
    double initial = 0, cost = 0, setup = 0, solver_ms = 0, mean_points = 0, p50 = 0, p95 = 0, p99 = 0, wall = 0;
    size_t complete = 0, accepted = 0, cache_hits = 0;
    double cpu_ms = 0;
};
InnerResult run(const ClusteringBenchmarkCase& data, double outer_ms, double call_ms, int width, uint32_t seed,
                const string& mode, int pair_queries) {
    bool cold = mode == "cold";
    const int n = data.points.size(), k = data.cluster_count, d = data.points[0].size();
    if (k < 2) {
        InnerResult answer;
        answer.labels.assign(n, 0);
        answer.cost = answer.initial = clustering_benchmark_cost(data, answer.labels);
        return answer;
    }
    auto start = Clock::now();
    auto cpu_start = clock();
    auto elapsed = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    Random random(seed);
    vector<int> order(n), sizes(k);
    iota(order.begin(), order.end(), 0);
    sort(order.begin(), order.end(), [&](int a, int b) {
        return pair{data.points[a][0], a} < pair{data.points[b][0], b};
    });
    long long lower = 0, upper = 0;
    for (auto r : data.ranges) {
        lower += r.lower;
        upper += r.upper;
    }
    bool flexible_sizes = lower < n && n < upper;
    int remain = n;
    for (int c = 0; c < k; ++c) {
        auto r = data.ranges[c];
        lower -= r.lower;
        upper -= r.upper;
        int minimum = max<long long>(r.lower, remain - upper), maximum = min<long long>(r.upper, remain - lower);
        sizes[c] = clamp(int(((long long)remain + k - c - 1) / (k - c)), minimum, maximum);
        remain -= sizes[c];
    }
    vector<vector<int>> groups(k);
    int pos = 0;
    vector<vector<double>> centers(k, vector<double>(d));
    vector<double> costs(k);
    euclidean_kmeans_detail::SquaredDistance sq;
    for (int c = 0; c < k; ++c) {
        groups[c].assign(order.begin() + pos, order.begin() + pos + sizes[c]);
        pos += sizes[c];
        auto& origin = data.points[groups[c][0]];
        for (int i : groups[c])
            for (int a = 0; a < d; ++a)
                centers[c][a] += data.points[i][a] - origin[a];
        for (int a = 0; a < d; ++a)
            centers[c][a] = origin[a] + centers[c][a] / sizes[c];
        for (int i : groups[c])
            costs[c] += sq(data.points[i], centers[c]);
    }
    const double initial = accumulate(costs.begin(), costs.end(), 0.0);
    double setup = elapsed();
    vector<int> chosen, ids, labels;
    vector<span<const double>> points;
    vector<ClusterSizeRange> bounds;
    vector<pair<double, int>> near;
    clustering_benchmark_detail::LatencySample durations;
    size_t complete = 0, accepted = 0, points_seen = 0, cache_hits = 0;
    double solver_ms = 0, accepted_cost = initial;
    width = min(width, k);
    vector<vector<int>> next_groups(width);
    vector<double> next_costs(width);
    optional<ClusteringRefiner<vector<double>>> state;
    if (pair_queries > 0 || mode == "window") {
        vector<int> initial_labels(n);
        for (int c = 0; c < k; ++c)
            for (int i : groups[c])
                initial_labels[i] = c;
        vector<ClusterSizeRange> rs;
        for (auto r : data.ranges)
            rs.push_back({r.lower, r.upper});
        state.emplace(data.points, move(initial_labels), move(rs));
        setup = elapsed();
    }
    bool allow_merge = mode.starts_with("merge-") && k >= 3 && flexible_sizes;
    while (elapsed() < outer_ms) {
        int anchor = random.randrange(k);
        near.clear();
        const auto& current_centers = state ? state->centers() : centers;
        for (int c = 0; c < k; ++c)
            if (c != anchor)
                near.emplace_back(sq(current_centers[anchor], current_centers[c]), c);
        int pool = min<long long>(k - 1, 2 * (long long)width - 1LL);
        partial_sort(near.begin(), near.begin() + pool, near.end());
        for (int j = 0; j < width - 1; ++j)
            if (random.randrange(4) == 0)
                swap(near[j], near[random.randrange(j, pool)]);
        chosen.assign(1, anchor);
        for (int j = 0; j < width - 1; ++j)
            chosen.push_back(near[j].second);
        if (state) {
            int count = 0;
            for (int c : chosen)
                count += state->partition().cluster_size(c);
            double begin = elapsed(), deadline = min(outer_ms, begin + call_ms);
            if (begin >= outer_ms)
                break;
            double delta;
            if (mode == "window") {
                delta = state->improve_groups(chosen, max(0., deadline - elapsed()), uint32_t(random.rand_u64()));
            } else {
                int b = chosen[1];
                auto stop = [&] { return elapsed() >= deadline; };
                uint32_t proposal_seed = uint32_t(random.rand_u64());
                int split = -1;
                if (allow_merge && random.randrange(12) == 0) {
                    for (int trial = 0; trial < 8; ++trial) {
                        int c = random.randrange(k);
                        if (c != anchor && c != b &&
                            (split < 0 || state->cluster_costs()[c] > state->cluster_costs()[split]))
                            split = c;
                    }
                }

                if (split >= 0) {
                    count += state->partition().cluster_size(split);
                    delta = state->merge_split_until(anchor, b, split, pair_queries, proposal_seed, stop);
                } else
                    delta = state->improve_pair_until(anchor, b, pair_queries, proposal_seed, stop);
            }
            double end = elapsed();
            durations.observe(end - begin);
            solver_ms += end - begin;
            if (end >= outer_ms)
                break;
            ++complete;
            points_seen += count;
            cache_hits += state->last_cache_hit();
            if (delta < 0) {
                accepted_cost = state->total_cost();
                ++accepted;
            }
            continue;
        }
        ids.clear();
        points.clear();
        labels.clear();
        bounds.clear();
        double prior = 0;
        for (int j = 0; j < width; ++j) {
            int c = chosen[j];
            prior += costs[c];
            bounds.push_back({data.ranges[c].lower, data.ranges[c].upper});
            for (int i : groups[c]) {
                ids.push_back(i);
                points.emplace_back(data.points[i]);
                labels.push_back(j);
            }
        }
        for (auto& r : bounds)
            r.upper = min<int>(r.upper, points.size());
        double begin = elapsed();
        if (begin >= outer_ms)
            break;
        double limit = min(call_ms, outer_ms - begin);
        uint32_t call_seed = uint32_t(random.rand_u64());
        auto result = cold ? clustering_search(points, bounds, limit, call_seed)
                           : clustering_search_from_labels(points, labels, bounds, limit, call_seed);
        double duration = elapsed() - begin;
        durations.observe(duration);
        solver_ms += duration;
        if (elapsed() >= outer_ms)
            break;
        ++complete;
        points_seen += ids.size();
        if (prior - result.total_cost <= 1e-12 * max(1.0, prior))
            continue;
        for (auto& group : next_groups)
            group.clear();
        fill(next_costs.begin(), next_costs.end(), 0);
        for (size_t q = 0; q < ids.size(); ++q) {
            int j = result.labels[q], i = ids[q];
            next_groups[j].push_back(i);
            next_costs[j] += sq(data.points[i], result.centers[j]);
        }
        double after = accumulate(next_costs.begin(), next_costs.end(), 0.0);
        if (after >= prior)
            continue;
        if (elapsed() >= outer_ms)
            break;
        auto commit = [&] {
            for (int j = 0; j < width; ++j) {
                int c = chosen[j];
                groups[c].swap(next_groups[j]);
                centers[c].swap(result.centers[j]);
                swap(costs[c], next_costs[j]);
            }
        };
        commit();
        if (elapsed() >= outer_ms) {
            commit();
            break;
        }
        accepted_cost += after - prior;
        ++accepted;
    }
    double wall = elapsed(), cpu_ms = 1000. * (clock() - cpu_start) / CLOCKS_PER_SEC;
    vector<int> final_labels(n);
    for (int c = 0; c < k; ++c)
        for (int i : groups[c])
            final_labels[i] = c;
    if (state)
        final_labels = state->partition().labels();
    double actual = clustering_benchmark_cost(data, final_labels);
    double audit = state ? state->total_cost() : accepted_cost;
    if (!isfinite(actual) || abs(audit - actual) > 1e-8 * max(1.0, actual))
        throw logic_error("inner loop: inconsistent score");
    auto [p50, p95, p99] = durations.quantiles();
    return {move(final_labels),
            initial,
            state ? accepted_cost : actual,
            setup,
            solver_ms,
            complete ? double(points_seen) / complete : 0,
            p50,
            p95,
            p99,
            wall,
            complete,
            accepted,
            cache_hits,
            cpu_ms};
}
// 長方形の中点だけで所属と道路を決め、道路まで間に合った解を採用する
void roads(const string& path, string mode, double limit, double call_ms, int width, uint32_t seed, int queries) {
    auto start = Clock::now();
    auto cpu_start = clock();
    auto elapsed = [&] { return chrono::duration<double, milli>(Clock::now() - start).count(); };
    ifstream input(path);
    int n, k, q, l, w;
    if (!(input >> n >> k >> q >> l >> w) || n < 1 || k < 1 || k > n)
        throw invalid_argument("invalid AHC045 input");
    ClusteringBenchmarkCase data;
    data.name = path;
    data.cluster_count = k;
    vector<int> sizes(k);
    for (int& count : sizes) {
        input >> count;
        data.ranges.push_back({count, count});
    }
    if (accumulate(sizes.begin(), sizes.end(), 0LL) != n || *min_element(sizes.begin(), sizes.end()) < 1)
        throw invalid_argument("invalid AHC045 sizes");
    vector<ahc045_benchmark_detail::Point> positions(n);
    for (auto& xy : positions) {
        int lx, rx, ly, ry;
        if (!(input >> lx >> rx >> ly >> ry))
            throw invalid_argument("missing AHC045 rectangle");
        xy = {(lx + rx) * .5, (ly + ry) * .5};
        data.points.emplace_back(xy.begin(), xy.end());
    }
    vector<int> presorted(n), fallback(n);
    iota(presorted.begin(), presorted.end(), 0);
    sort(presorted.begin(), presorted.end(), [&](int i, int j) {
        return pair{positions[i][0], i} < pair{positions[j][0], j};
    });
    int pos = 0;
    for (int c = 0; c < k; ++c)
        for (int i = 0; i < sizes[c]; ++i)
            fallback[presorted[pos++]] = c;
    auto build = [&](const vector<int>& labels) {
        vector<vector<int>> groups(k);
        for (int i = 0; i < n; ++i)
            groups[labels.at(i)].push_back(i);
        vector<ahc045_benchmark_detail::Edge> edges;
        edges.reserve(n - k);
        for (int c = 0; c < k; ++c) {
            if ((int)groups[c].size() != sizes[c])
                throw logic_error("invalid road partition");
            ahc045_benchmark_detail::tree(groups[c], positions, &edges);
        }
        return edges;
    };
    auto edges = build(fallback);
    double baseline_build = elapsed(), reserve = 5 + 3 * baseline_build;
    InnerResult candidate = run(data, max(0., limit - elapsed() - reserve), call_ms, width, seed, mode, queries);
    auto proposed = build(candidate.labels);
    bool ready = elapsed() <= limit;
    if (ready)
        edges.swap(proposed);
    double wall = elapsed();
    double cpu_ms = 1000. * (clock() - cpu_start) / CLOCKS_PER_SEC;
    if (ready && wall > limit) {
        edges.swap(proposed);
        ready = false;
    }
    long long length = ahc045_benchmark_detail::score(input, n, edges);
    if (baseline_build > limit)
        length = -1;
    double sse = clustering_benchmark_cost(data, ready ? candidate.labels : fallback);
    cout << path << ',' << mode << ',' << seed << ',' << width << ',' << limit << ',' << call_ms << ',' << length << ','
         << setprecision(16) << sse << ',' << candidate.complete << ',' << candidate.accepted << ','
         << candidate.cache_hits << ',' << candidate.p50 << ',' << candidate.p99 << ',' << wall << ',' << ready << ','
         << cpu_ms << '\n';
}

}
int main(int argc, char** argv) {
    if (argc < 7)
        return 1;
    string mode = argv[1];
    double outer = stod(argv[2]), per_call = stod(argv[3]);
    int width = stoi(argv[4]);
    uint32_t seed = stoul(argv[5]);
    int pair_queries = 0;
    if (mode.starts_with("pair-") || mode.starts_with("merge-")) {
        pair_queries = stoi(mode.substr(mode.find('-') + 1));
        if (width != 2 || pair_queries < 1)
            return 1;
    }
    if ((!pair_queries && mode != "warm" && mode != "cold" && mode != "window") || !isfinite(outer) || outer <= 0 ||
        !isfinite(per_call) || per_call < 0 || width < 2)
        return 1;
    bool official = string(argv[6]) == "--ahc045";
    if (official) {
        if (argc < 8 || outer > 2000)
            return 1;
        cout << "case,mode,seed,width,outer_ms,call_limit_ms,road_length,sse,complete_calls,accepted,cache_hits,p50_"
                "call_ms,p99_call_ms,wall_ms,deadline_met,cpu_ms\n";
        for (int i = 7; i < argc; ++i)
            roads(argv[i], mode, outer, per_call, width, seed, pair_queries);
    } else {
        cout << "case,mode,seed,width,outer_ms,call_limit_ms,initial,cost_at_deadline,complete_calls,accepted,mean_"
                "points,setup_ms,solver_ms,p50_call_ms,p95_call_ms,p99_call_ms,wall_ms,cache_hits,cpu_ms\n";
        for (int i = 6; i < argc; ++i) {
            auto data = read_clustering_benchmark_case(argv[i]);
            auto r = run(data, outer, per_call, width, seed, mode, pair_queries);
            cout << data.name << ',' << mode << ',' << seed << ',' << width << ',' << outer << ',' << per_call << ','
                 << setprecision(16) << r.initial << ',' << r.cost << ',' << r.complete << ',' << r.accepted << ','
                 << r.mean_points << ',' << r.setup << ',' << r.solver_ms << ',' << r.p50 << ',' << r.p95 << ','
                 << r.p99 << ',' << r.wall << ',' << r.cache_hits << ',' << r.cpu_ms << '\n';
        }
    }
}
