/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/assignment_benchmark.cpp
// 指定した点群の中心を固定し、同じ整数コストで割当時間を比較する。
#include <chrono>
#include <atcoder/mincostflow>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/clustering_assignment.cpp"
#include "titan_cpplib/ahc/clustering/clustering_auction.cpp"
#include "titan_cpplib/ahc/clustering/clustering_auction_2d.cpp"
#include "titan_cpplib/ahc/clustering/dynamic_clustering_assignment.cpp"
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
using namespace std;
using namespace titan23;

#include "titan_cpplib/ahc/clustering/benchmark/assignment_reference.cpp"
using titan23::clustering_benchmark_detail::reference_flow;

int main(int argc, char** argv) {
    if (argc < 3)
        return 1;
    string method = argv[1];
    bool sparse = method == "sparse-auction" || method == "sparse-certified" || method == "sparse-flow";
    bool planar = method == "planar" || method == "planar-dense" || method == "planar-flow";
    bool updates =
        method == "column-updates" || method == "warm-updates" || method == "cold-updates" || method == "flow-updates";
    if (!planar && !sparse && !updates && method != "auction" && method != "flow")
        return 1;
    cout << "case,method,n,k,assignment_cost,elapsed_ms,step\n";
    for (int arg = 2; arg < argc; ++arg) {
        auto data = read_clustering_benchmark_case(argv[arg]);
        int n = data.points.size(), k = data.cluster_count;
        vector<ClusterSizeRange> ranges;
        for (auto [l, u] : data.ranges)
            ranges.push_back({l, u});
        auto initial = clustering_search(data.points, ranges, 0);
        auto cost = [&](int i, int c) {
            double sq = euclidean_kmeans_detail::SquaredDistance{}(data.points[i], initial.centers[c]);
            long double scaled = (long double)sq * 1000000;
            if (scaled >= (long double)numeric_limits<long long>::max())
                throw overflow_error("benchmark: cost too large");
            return llround(scaled);
        };
        if (planar) {
            using XY = array<long long, 2>;
            vector<XY> points(n), centers(k);
            auto rounded = [](double x) {
                long double v = round((long double)x * 16);
                if (v < numeric_limits<int>::min() || v > numeric_limits<int>::max())
                    throw overflow_error("benchmark: planar coordinate");
                return (long long)v;
            };
            if (data.points[0].size() < 2)
                throw invalid_argument("benchmark: planar cases require two coordinates");
            for (int i = 0; i < n; ++i)
                for (int a = 0; a < 2; ++a)
                    points[i][a] = rounded(data.points[i][a]);
            for (int c = 0; c < k; ++c)
                for (int a = 0; a < 2; ++a)
                    centers[c][a] = rounded(initial.centers[c][a]);
            auto square = [&](int i, int c) {
                __int128 dx = points[i][0] - centers[c][0], dy = points[i][1] - centers[c][1], v = dx * dx + dy * dy;
                if (v > numeric_limits<long long>::max())
                    throw overflow_error("benchmark: planar row cost");
                return (long long)v;
            };
            auto start = chrono::steady_clock::now();
            AuctionAssignmentResult r;
            if (method == "planar")
                r = clustering_auction_2d(points, centers, ranges);
            else if (method == "planar-dense")
                r = clustering_auction_assignment(n, ranges, square);
            else {
                vector<int> ids(n), groups(k), counts;
                iota(ids.begin(), ids.end(), 0);
                iota(groups.begin(), groups.end(), 0);
                reference_flow(ids, groups, ranges, r.labels, counts, square, nullptr);
                r.total_cost = kmeans_detail::calculate_total_flow_cost(ids, r.labels, groups, square);
            }
            double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
            __int128 actual = 0;
            for (int i = 0; i < n; ++i)
                actual += square(i, r.labels[i]);
            if (actual != r.total_cost || !clustering_benchmark_valid_labels(data, r.labels))
                throw logic_error("invalid planar assignment");
            cout << data.name << ',' << method << ',' << n << ',' << k << ',' << r.total_cost << ',' << ms << ",0"
                 << endl;
            continue;
        }
        if (updates) {
            ClusteringAuction solver(n, ranges);
            optional<DynamicClusteringAssignment> dynamic;
            vector<long long> baseline(n);
            vector<vector<int>> members(k);
            vector<int> ids(n), groups(k);
            iota(ids.begin(), ids.end(), 0);
            iota(groups.begin(), groups.end(), 0);
            __int128 offset = 0;
            for (int i = 0; i < n; ++i) {
                members[initial.labels[i]].push_back(i);
                baseline[i] = cost(i, initial.labels[i]);
                offset += baseline[i];
            }
            for (int step = 0; step < 8; ++step) {
                if (step) {
                    int c = (step * 17) % k, source = step == 4 ? (c + 1) % k : c;
                    const auto& points = members[source];
                    int i = points[(step * 13u) % points.size()];
                    for (size_t a = 0; a < initial.centers[c].size(); ++a)
                        initial.centers[c][a] += 0.2 * (data.points[i][a] - initial.centers[c][a]);
                }
                auto signed_cost = [&](int i, int c) { return cost(i, c) - baseline[i]; };
                auto start = chrono::steady_clock::now();
                vector<int> labels;
                __int128 total;
                if (method == "column-updates") {
                    if (!dynamic)
                        dynamic.emplace(n, ranges, signed_cost);
                    else {
                        int changed = (step * 17) % k;
                        dynamic->set_column(changed, [&](int i) { return signed_cost(i, changed); });
                    }
                    labels = dynamic->labels();
                    total = dynamic->total_cost();
                } else if (method == "flow-updates") {
                    vector<int> counts;
                    reference_flow(ids, groups, ranges, labels, counts, cost, nullptr);
                    total = (__int128)kmeans_detail::calculate_total_flow_cost(ids, labels, groups, cost) - offset;
                } else {
                    auto result = method == "warm-updates" ? solver.solve(signed_cost)
                                                           : clustering_auction_assignment(n, ranges, signed_cost);
                    labels = move(result.labels);
                    total = result.total_cost;
                }
                double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
                __int128 actual = 0;
                for (int i = 0; i < n; ++i)
                    actual += signed_cost(i, labels[i]);
                if (actual != total || !clustering_benchmark_valid_labels(data, labels))
                    throw logic_error("invalid updated assignment");
                if (total < numeric_limits<long long>::min() || total > numeric_limits<long long>::max())
                    throw overflow_error("benchmark: updated cost");
                cout << data.name << ',' << method << ',' << n << ',' << k << ',' << (long long)total << ',' << ms
                     << ',' << step << endl;
            }
            continue;
        }
        vector<vector<int>> neighbors(sparse ? n : 0);
        if (sparse) {
            vector<pair<long long, int>> nearest(k);
            int keep = min(4, k);
            for (int i = 0; i < n; ++i) {
                for (int c = 0; c < k; ++c)
                    nearest[c] = {cost(i, c), c};
                partial_sort(nearest.begin(), nearest.begin() + keep, nearest.end());
                neighbors[i].push_back(initial.labels[i]);
                for (int j = 0; j < keep; ++j)
                    if (nearest[j].second != initial.labels[i])
                        neighbors[i].push_back(nearest[j].second);
            }
        }
        vector<int> labels;
        long long total;
        auto start = chrono::steady_clock::now();
        if (method == "auction") {
            auto result = clustering_auction_assignment(n, ranges, cost);
            labels = move(result.labels);
            total = result.total_cost;
        } else if (method == "sparse-auction" || method == "sparse-certified") {
            auto result =
                clustering_assign_candidates(initial.labels, ranges, neighbors, cost, method == "sparse-certified");
            labels = move(result.labels);
            total = result.total_cost;
        } else {
            vector<int> ids(n), centers(k), counts;
            iota(ids.begin(), ids.end(), 0);
            iota(centers.begin(), centers.end(), 0);
            reference_flow(ids, centers, ranges, labels, counts, cost, sparse ? &neighbors : nullptr);
            total = kmeans_detail::calculate_total_flow_cost(ids, labels, centers, cost);
        }
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
        if (!clustering_benchmark_valid_labels(data, labels))
            throw logic_error("infeasible assignment");
        __int128 actual = 0;
        for (int i = 0; i < n; ++i)
            actual += cost(i, labels[i]);
        if (actual != total)
            throw logic_error("inconsistent integer cost");
        cout << data.name << ',' << method << ',' << n << ',' << k << ',' << total << ',' << ms << ",0" << endl;
    }
}
