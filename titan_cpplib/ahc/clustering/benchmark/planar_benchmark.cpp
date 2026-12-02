/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/benchmark/planar_benchmark.cpp
// 公開問題を整数格子に丸めた 2 次元点群で、2 分割の時間と目的値を比較する。
#include <chrono>
#include <iostream>
#include "titan_cpplib/ahc/clustering/benchmark/clustering_benchmark.cpp"
#include "titan_cpplib/ahc/clustering/clustering_search.cpp"
#include "titan_cpplib/ahc/clustering/clustering_two_means_2d.cpp"
using namespace std;
using namespace titan23;
int main(int argc, char** argv) {
    if (argc < 4)
        return 1;
    int maximum = stoi(argv[1]);
    if (maximum < 2)
        return 1;
    long long scale = 1;
    int first = 3;
    bool certificate = false;
    string balance = "range", method = argv[2];
    double time_ms = 10;
    while (first < argc && string(argv[first]).starts_with("--")) {
        string opt = argv[first++];
        if (first == argc)
            return 1;
        if (opt == "--scale")
            scale = stoll(argv[first++]);
        else if (opt == "--certificate")
            certificate = stoi(argv[first++]) != 0;
        else if (opt == "--size")
            balance = argv[first++];
        else if (opt == "--time-ms")
            time_ms = stod(argv[first++]);
        else
            return 1;
    }
    if (first == argc || scale < 1 || time_ms < 0 || !isfinite(time_ms) ||
        (balance != "range" && balance != "free" && balance != "half"))
        return 1;
    for (int arg = first; arg < argc; ++arg) {
        auto data = read_clustering_benchmark_case(argv[arg]);
        int n = min<int>(maximum, data.points.size());
        vector<array<long long, 2>> points(n);
        for (int i = 0; i < n; ++i)
            for (int a = 0; a < 2; ++a) {
                long double v = round((long double)data.points[i].at(a) * 16) * scale;
                if (!(v >= (long double)numeric_limits<long long>::min() && v <= numeric_limits<long long>::max()))
                    throw out_of_range("planar benchmark: scaled coordinate");
                points[i][a] = (long long)v;
            }
        array<ClusterSizeRange, 2> ranges{{{max(1, n / 4), max(1, n / 3)}, {n - max(1, n / 3), n - max(1, n / 4)}}};
        if (balance == "free")
            ranges = {ClusterSizeRange{1, n}, ClusterSizeRange{1, n}};
        if (balance == "half")
            ranges = {ClusterSizeRange{n / 2, n / 2}, ClusterSizeRange{n - n / 2, n - n / 2}};
        auto start = chrono::steady_clock::now();
        long double score;
        bool optimal = false;
        vector<int> labels;
        if (method == "binary64" || method == "binary64-timed") {
            vector<array<double, 2>> fp(n);
            for (int i = 0; i < n; ++i)
                fp[i] = {data.points[i][0], data.points[i][1]};
            auto fit = method == "binary64" ? kmeans_two_2d(fp, ranges) : kmeans_two_2d_timed(fp, ranges, time_ms);
            double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
            cout << data.name << ',' << n << ',' << method << ',' << fit.sizes[0] << ',' << setprecision(20)
                 << fit.total_cost << ',' << ms << ',' << fit.optimal << endl;
            continue;
        }
        if (method == "sweep") {
            auto result = kmeans_two_2d(points, ranges);
            score = result.total_cost;
            optimal = result.optimal;
            labels = move(result.labels);
        } else if (method == "timed") {
            auto result = kmeans_two_2d_timed(points, ranges, time_ms);
            score = result.total_cost;
            optimal = result.optimal;
            labels = move(result.labels);
        } else if (method == "search-float") {
            vector<array<double, 2>> fp(n);
            for (int i = 0; i < n; ++i)
                for (int a = 0; a < 2; ++a)
                    fp[i][a] = double(points[i][a]) / 4;
            auto result = clustering_search(fp, vector<ClusterSizeRange>(ranges.begin(), ranges.end()), time_ms);
            score = (long double)result.total_cost * 16;
            labels = move(result.labels);
        } else if (method == "search") {
            auto result = clustering_search(points, vector<ClusterSizeRange>(ranges.begin(), ranges.end()), time_ms);
            score = result.total_cost;
            labels = move(result.labels);
        } else
            return 1;
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - start).count();
        int size = count(labels.begin(), labels.end(), 0);
        if (size < ranges[0].lower || size > ranges[0].upper)
            throw logic_error("invalid size");
        cout << data.name << ',' << n << ',' << argv[2] << ',' << size << ',' << setprecision(17) << score << ',' << ms;
        if (certificate) {
            using Big = boost::multiprecision::cpp_int;
            array<Big, 2> v{};
            for (int i = 0; i < n; ++i)
                for (int a = 0; a < 2; ++a)
                    v[a] += Big(points[i][a]) * (labels[i] == 0 ? n - size : -size);
            Big num = v[0] * v[0] + v[1] * v[1];
            long long den = (long long)size * (n - size), g = gcd(den, (long long)(num % den));
            cout << ',' << optimal << ',' << num / g << '/' << den / g;
        }
        cout << endl;
    }
}
