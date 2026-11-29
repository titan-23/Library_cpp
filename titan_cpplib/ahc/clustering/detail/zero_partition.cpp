/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/detail/zero_partition.cpp
#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <unordered_map>
#include "titan_cpplib/ahc/clustering/detail/capacity_bisection.cpp"
#include "titan_cpplib/ahc/clustering/detail/size_matching.cpp"
using namespace std;

namespace titan23::clustering_search_detail {
// 同一座標の点数から、各組の二乗誤差がすべて 0 になる所属を構成する
template <class Point>
optional<EuclideanClusteringResult> zero_partition(const vector<Point>& points,
                                                   const vector<ClusterSizeRange>& ranges) {
    const int n = points.size(), k = ranges.size(), d = points[0].size();
    using Coordinate = remove_cvref_t<decltype(points[0][0])>;
    auto same = [&](int i, int j) {
        for (int a = 0; a < d; ++a) {
            if constexpr (is_arithmetic_v<Coordinate>) {
                if (points[i][a] != points[j][a])
                    return false;
            } else if (double(points[i][a]) != double(points[j][a]))
                return false;
        }
        return true;
    };
    auto center = [&](int i) {
        vector<double> x(d);
        for (int a = 0; a < d; ++a)
            x[a] = double(points[i][a]);
        return x;
    };
    ClusterSizeRange common = ranges[0];
    bool uniform = all_of(ranges.begin() + 1, ranges.end(),
                          [&](auto r) { return r.lower == common.lower && r.upper == common.upper; });
    if (!uniform &&
        all_of(ranges.begin(), ranges.end(), [&](auto r) { return r.lower == 1 && r.upper >= n - k + 1; })) {
        uniform = true;
        common = {1, n};
    }
    EuclideanClusteringResult result{};
    // 各座標から 1 点ずつ順に並んでいる入力でも最初の k 点はすべて異なる。
    bool repeated_after_k = k < n && same(0, k);
    if (!uniform) {
        int first_different = 1;
        while (first_different < n && same(0, first_different))
            ++first_different;
        if (first_different == n) {
            result.cluster_sizes = clustering_capacity_detail::quotas(n, ranges);
            result.labels.reserve(n);
            for (int c = 0; c < k; ++c)
                result.labels.insert(result.labels.end(), result.cluster_sizes[c], c);
            result.centers.assign(k, center(0));
            return result;
        }
        if (first_different == 1 && !repeated_after_k) {
            // 普通の連続座標では、最初の 1 軸だけで重複の少ない入力を安く除ける。
            array<double, 64> sample;
            int length = min<int64_t>({n, (int64_t)k + 1, (int64_t)sample.size()});
            for (int j = 0; j < length; ++j)
                sample[j] = double(points[j][0]);
            sort(sample.begin(), sample.begin() + length);
            if (adjacent_find(sample.begin(), sample.begin() + length) == sample.begin() + length)
                return nullopt;
        }
    }
    auto hash = [&](int i) -> size_t {
        uint64_t h = 0x9e3779b97f4a7c15ULL;
        for (int a = 0; a < d; ++a) {
            uint64_t key;
            if constexpr (is_integral_v<Coordinate>)
                key = uint64_t(points[i][a]);
            else if constexpr (is_same_v<Coordinate, long double>)
                key = std::hash<long double>{}(points[i][a]);
            else {
                double x = double(points[i][a]);
                key = bit_cast<uint64_t>(x == 0 ? 0.0 : x);
            }
            h ^= key + (h << 6) + (h >> 2);
            h *= 0x9e3779b97f4a7c15ULL;
        }
        return h ^ (h >> 32);
    };
    const int probe = min<int64_t>({64, n, (int64_t)k + 1});
    unordered_map<int, int, decltype(hash), decltype(same)> site(0, hash, same);
    site.reserve(probe);
    vector<int> counts, representative;
    result.labels.reserve(probe);
    for (int i = 0; i < n; ++i) {
        auto [it, inserted] = site.try_emplace(i, (int)counts.size());
        if (inserted) {
            if ((int)counts.size() == k)
                return nullopt;
            counts.push_back(0);
            representative.push_back(i);
        }
        result.labels.push_back(it->second);
        ++counts[it->second];
        // 先頭の標本に重複がなければ通常の初期化に進む
        if (i + 1 == probe && i + 1 < n && (int)counts.size() == probe && !repeated_after_k)
            return nullopt;
    }
    if (!uniform) {
        if ((int)counts.size() != k)
            return nullopt;
        SizeMatching matching(ranges);
        if (!matching.fit(counts))
            return nullopt;
        result.centers.resize(k);
        result.cluster_sizes.resize(k);
        for (int j = 0; j < k; ++j) {
            int c = matching.to[j];
            result.centers[c] = center(representative[j]);
            result.cluster_sizes[c] = counts[j];
        }
        for (int& c : result.labels)
            c = matching.to[c];
        return result;
    }
    vector<int> groups(counts.size()), base(counts.size()), seen(counts.size());
    long long required = 0, allowed = 0;
    for (size_t j = 0; j < counts.size(); ++j) {
        int low = 1 + (counts[j] - 1) / common.upper, high = counts[j] / common.lower;
        if (low > high)
            return nullopt;
        groups[j] = low;
        required += low;
        allowed += high;
    }
    if (required > k || k > allowed)
        return nullopt;
    int extra = k - (int)required;
    result.centers.reserve(k);
    for (size_t j = 0; j < counts.size(); ++j) {
        int add = min(extra, counts[j] / common.lower - groups[j]);
        groups[j] += add;
        extra -= add;
        base[j] = result.centers.size();
        result.centers.insert(result.centers.end(), groups[j], center(representative[j]));
    }
    result.cluster_sizes.assign(k, 0);
    for (int& label : result.labels) {
        int j = label, pos = seen[j]++;
        label = base[j] + (int)((int64_t)pos * groups[j] / counts[j]);
        ++result.cluster_sizes[label];
    }
    return result;
}
}
