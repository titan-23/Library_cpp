/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_frontier.cpp
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstddef>
#include <functional>
#include <set>
#include <utility>
#include <type_traits>
#include <vector>

namespace flying_squirrel::chokudai_detail {

/// @brief 1 世代の未展開候補とハッシュ値ごとの最良スコアを管理する
template<class Hash, class Score, class Node, Score INF, bool record_history>
class Frontier {
    struct Record {
        Hash key;
        Node* node = nullptr;
        uint64_t order = 0;
        Score score = INF;
        int slot = -1;  // 未展開候補のヒープ内の位置 / 展開後も score を保持する
    };
    static bool precedes(const Score& a, uint64_t order_a, const Score& b, uint64_t order_b) {
        if (a < b) return true;
        if (b < a) return false;
        return order_a < order_b;
    }
    struct HistoryEntry {
        Score score;
        uint64_t order;
        int id;
        bool operator<(const HistoryEntry& rhs) const {
            return precedes(score, order, rhs.score, rhs.order);
        }
    };
    static constexpr int arity = 4;
    [[no_unique_address]] std::hash<Hash> hasher;
    [[no_unique_address]] std::equal_to<Hash> equal;
    std::vector<Record> records;
    std::vector<int> buckets;
    // 履歴を記録する場合は順序付き集合で未展開候補を保持し、巡回ごとに展開順で出力する
    using Heap = std::vector<int>;
    std::conditional_t<record_history, std::set<HistoryEntry>, Heap> pending;
    // 保留数の上限を適用する場合は逆順のヒープと各候補の位置も保持する
    Heap worst, worst_slots;
    int pending_limit;
    Score cutoff = INF;
    size_t next_sample_size = 0, sampled_budget = 0;

    size_t bucket(const Hash& key) const {
        // ハッシュ値の上位ビットも線形探査の開始位置に反映する
        uint64_t h = hasher(key);
        h ^= h >> 32;
        h *= 0x9e3779b97f4a7c15ULL;
        return (h ^ (h >> 32)) & (buckets.size() - 1);
    }

    size_t locate(const Hash& key) const {
        size_t pos = bucket(key);
        while (buckets[pos] != -1 && !equal(records[buckets[pos]].key, key)) {
            pos = (pos + 1) & (buckets.size() - 1);
        }
        return pos;
    }

    template<bool worst_first>
    bool earlier(int lhs, int rhs) const {
        if constexpr (worst_first) std::swap(lhs, rhs);
        const Record& a = records[lhs];
        const Record& b = records[rhs];
        return precedes(a.score, a.order, b.score, b.order);
    }

    template<bool worst_first>
    int& slot_of(int id) {
        if constexpr (worst_first) return worst_slots[id];
        else return records[id].slot;
    }

    template<bool worst_first>
    void place(Heap& heap, int slot, int id) {
        heap[slot] = id;
        slot_of<worst_first>(id) = slot;
    }

    template<bool worst_first>
    void sift_up(Heap& heap, int slot, int id) {
        while (slot > 0) {
            int parent = (slot - 1) / arity;
            if (!earlier<worst_first>(id, heap[parent])) break;
            place<worst_first>(heap, slot, heap[parent]);
            slot = parent;
        }
        place<worst_first>(heap, slot, id);
    }

    template<bool worst_first>
    void sift_down(Heap& heap, int slot, int id) {
        int n = (int)heap.size();
        while (n > 1 && slot <= (n - 2) / arity) {
            int first = arity * slot + 1, child = first;
            for (int k = 1; k < arity && k < n - first; ++k) {
                if (earlier<worst_first>(heap[first + k], heap[child])) child = first + k;
            }
            if (!earlier<worst_first>(heap[child], id)) break;
            place<worst_first>(heap, slot, heap[child]);
            slot = child;
        }
        place<worst_first>(heap, slot, id);
    }

    template<bool worst_first>
    void insert_or_improve(Heap& heap, int id) {
        int slot = slot_of<worst_first>(id);
        if (slot == -1) {
            slot = (int)heap.size();
            heap.push_back(id);
        } else if constexpr (worst_first) {
            // スコアが改善した候補は最大ヒープの下方へ移動することがある
            sift_down<true>(heap, slot, id);
            return;
        }
        sift_up<worst_first>(heap, slot, id);
    }

    template<bool worst_first>
    void erase(Heap& heap, int id) {
        int slot = slot_of<worst_first>(id);
        slot_of<worst_first>(id) = -1;
        int last = heap.back();
        heap.pop_back();
        if (slot == (int)heap.size()) return;
        if (slot && earlier<worst_first>(last, heap[(slot - 1) / arity])) {
            sift_up<worst_first>(heap, slot, last);
        } else {
            sift_down<worst_first>(heap, slot, last);
        }
    }

    Node* remove_pending(int id) {
        Record& r = records[id];
        if constexpr (record_history) {
            pending.erase({r.score, r.order, id});
        } else {
            erase<false>(pending, id);
            if (pending_limit) erase<true>(worst, id);
        }
        return std::exchange(r.node, nullptr);
    }

    int worst_id() const {
        if constexpr (record_history) return pending.rbegin()->id;
        else return worst.front();
    }

public:
    /// @brief 世代の保留数に上限を設定する / 0 は無制限
    explicit Frontier(int limit) : pending_limit(limit) {}

    /// @brief 保留数が上限に達し、新規候補のスコアが保留中の最大スコア以上なら true を返す / O(1)
    bool outside_limit(Score score) const {
        return pending_limit && pending.size() == size_t(pending_limit)
            && !(score < records[worst_id()].score);
    }

    /// @brief ハッシュ値を指定せずに世代 0 のキューに根を登録する / O(1)
    void push_root(Node* node) {
        records.emplace_back();
        if (pending_limit && !record_history) worst_slots.push_back(-1);
        push_or_improve(0, INF, 0, node);
    }

    /// @brief 残りの展開数の上限 budget (> 0) で新規候補が展開される可能性を判定する / 閾値の再計算は平均 O(budget)
    bool can_expand(Score score, size_t budget, std::vector<int>& sample) requires(!record_history) {
        const auto& heap = pending;
        if (!(score < cutoff)) return false;
        if (budget <= heap.size() / 2 &&
            (heap.size() >= next_sample_size || budget <= sampled_budget / 2)) {
            // この世代であと budget 件展開できるとき、標本内のスコアが小さい順に budget 件を選ぶ
            // 同点では登録順を優先するため、その最大スコア以上の新規候補は残りの巡回で展開されない
            sample.assign(heap.begin(), heap.begin() + 2 * budget);
            auto kth = sample.begin() + (budget - 1);
            std::nth_element(sample.begin(), kth, sample.end(), [&](int a, int b) {
                return records[a].score < records[b].score;
            });
            if (records[*kth].score < cutoff) cutoff = records[*kth].score;
            sampled_budget = budget;
            next_sample_size = heap.size() + budget;
        }
        return score < cutoff;
    }

    /// @brief ハッシュ値に対応するレコード番号を返す / 未登録ならレコードを追加する / 期待償却 O(1)
    int find_or_insert(const Hash& key) {
        if (buckets.empty()) buckets.assign(8, -1);
        size_t pos = locate(key);
        if (buckets[pos] != -1) return buckets[pos];
        if (records.size() >= buckets.size() * 3 / 4) {
            buckets.assign(2 * buckets.size(), -1);
            for (int i = 0; i < (int)records.size(); ++i) {
                buckets[locate(records[i].key)] = i;
            }
            pos = locate(key);
        }
        int id = (int)records.size();
        records.push_back({key});
        if (pending_limit && !record_history) worst_slots.push_back(-1);
        buckets[pos] = id;
        return id;
    }

    /// @brief 指定したハッシュ値の最良スコアを返す / 未登録なら追加せず INF を返す / 期待 O(1)
    Score best_score_for(const Hash& key) const {
        if (buckets.empty()) return INF;
        int id = buckets[locate(key)];
        return id == -1 ? INF : records[id].score;
    }

    /// @brief 指定したレコードに記録した最良スコアを返す / O(1)
    Score best_score(int id) const { return records[id].score; }

    /// @brief 指定したレコードの未展開候補を返す / 候補がなければ nullptr を返す / O(1)
    Node* pending_node(int id) const { return records[id].node; }

    /// @brief 未展開候補がなければ true を返す / O(1)
    bool empty() const { return pending.empty(); }

    /// @brief 候補を登録または更新し、保留数の上限により除外したノードを返す / 除外しなければ nullptr / O(log N)
    Node* push_or_improve(int id, Score score, uint64_t order, Node* node) {
        Record& r = records[id];
        Node* dropped = nullptr;
        if (!r.node && pending_limit && pending.size() == size_t(pending_limit)) {
            dropped = remove_pending(worst_id());
        }
        if constexpr (record_history) {
            if (r.node) pending.erase({r.score, r.order, id});
            pending.insert({score, order, id});
        }
        r.score = score;
        r.order = order;
        r.node = node;
        if constexpr (!record_history) {
            insert_or_improve<false>(pending, id);
            if (pending_limit) insert_or_improve<true>(worst, id);
        }
        return dropped;
    }

    /// @brief 最良の未展開候補を取り出す / O(log N)
    Node* pop() {
        if constexpr (record_history) return remove_pending(pending.begin()->id);
        else return remove_pending(pending.front());
    }

    /// @brief 履歴用に未展開候補の ID を展開順に並べて返す / O(N)
    std::vector<int> history_ids() const requires(record_history) {
        std::vector<int> ids;
        ids.reserve(pending.size());
        for (const auto& entry : pending) ids.push_back(records[entry.id].node->history_id);
        return ids;
    }
};

} // namespace flying_squirrel::chokudai_detail
