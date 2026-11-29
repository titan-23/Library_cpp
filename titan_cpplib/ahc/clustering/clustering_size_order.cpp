/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/clustering/clustering_size_order.cpp
#pragma once
#include <algorithm>
#include <limits>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <vector>
#include <utility>
using namespace std;

namespace titan23 {
// 同じ長さの組は区別せず、長さごとの使用個数で状態を表す。
namespace clustering_size_order_detail {
template <class Cost, class Stop>
optional<vector<int>> order(const vector<int>& sizes, Cost cost, size_t state_limit, Stop stop) {
    if (sizes.empty() || sizes.size() > (size_t)numeric_limits<int>::max())
        throw invalid_argument("clustering size order: invalid group count");
    vector<int> ids(sizes.size());
    iota(ids.begin(), ids.end(), 0);
    sort(ids.begin(), ids.end(), [&](int a, int b) { return sizes[a] < sizes[b] || (sizes[a] == sizes[b] && a < b); });
    vector<int> lengths, counts, offsets;
    int n = 0;
    for (int id : ids) {
        int v = sizes[id];
        if (v <= 0 || v > numeric_limits<int>::max() - n)
            throw invalid_argument("clustering size order: invalid size");
        n += v;
        if (lengths.empty() || lengths.back() != v) {
            offsets.push_back(lengths.empty() ? 0 : offsets.back() + counts.back());
            lengths.push_back(v);
            counts.push_back(0);
        }
        ++counts.back();
    }
    if (lengths.size() == 1)
        return ids;
    vector<size_t> step;
    size_t states = 1;
    for (int count : counts) {
        size_t radix = (size_t)count + 1;
        if (states > state_limit / radix)
            return nullopt;
        step.push_back(states);
        states *= radix;
    }
    using Raw = remove_cvref_t<decltype(cost(0, n))>;
    using Value = conditional_t<is_integral_v<Raw>, __int128, Raw>;
    vector<Value> dp(states);
    vector<int> previous(states), used(counts.size());
    int end = 0;
    for (size_t state = 1; state < states; ++state) {
        if ((state & 255) == 0 && stop())
            return nullopt;
        int digit = 0;
        while (used[digit] == counts[digit]) {
            end -= used[digit] * lengths[digit];
            used[digit] = 0;
            ++digit;
        }
        ++used[digit];
        end += lengths[digit];
        int best = -1;
        Value value{};
        for (int t = 0; t < (int)counts.size(); ++t)
            if (used[t]) {
                Value candidate = dp[state - step[t]] + cost(end - lengths[t], end);
                if (best < 0 || candidate < value) {
                    best = t;
                    value = candidate;
                }
            }
        previous[state] = best;
        dp[state] = value;
    }
    vector<int> result(ids.size());
    size_t state = states - 1;
    for (int i = (int)result.size() - 1; i >= 0; --i) {
        int t = previous[state];
        result[i] = ids[offsets[t] + --counts[t]];
        state -= step[t];
    }
    return result;
}
}

/// @brief 指定長の各区間を並べ替え、cost(l,r) の和が最小となるグループ番号の順列を返す
/// 長さの種類数を g、各種類の個数を m として S=Π(m+1)。時間 O(gS)、メモリ O(S+k)。上限を超えると nullopt
template <class Cost>
optional<vector<int>> clustering_size_order(const vector<int>& sizes, Cost cost, size_t state_limit) {
    return clustering_size_order_detail::order(sizes, move(cost), state_limit, [] { return false; });
}
}
