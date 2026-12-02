/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_search_base.cpp
#pragma once
#include <bits/stdc++.h>
#include "titan_cpplib/ahc/chokudai_search/chokudai_param.cpp"
#include "titan_cpplib/ahc/chokudai_search/chokudai_frontier.cpp"
#include "titan_cpplib/ds/_wbt_node_pool.cpp"
#include "titan_cpplib/ds/wordsize_tree_set.cpp"
#include "titan_cpplib/ahc/beam_search/beam_result.cpp"
#include "titan_cpplib/ahc/beam_search/beam_history.cpp"
using namespace std;

namespace flying_squirrel::chokudai_detail {

/// @brief 世代ごとに未展開の候補を保持し、1 巡回につき各世代でスコアの小さい順に最大 beam_width 個を展開する
template<typename ScoreType, typename HashType, class Action, class State, ScoreType INF,
         bool variable_turn, bool record_history>
class Search {
    using Result = BeamResult<ScoreType, Action, State>;
    using Clock = chrono::steady_clock;

    struct Node {
        Action action{};
        Node* parent = nullptr;
        int depth = 0, refs = 1, history_id = -1;

        Node() = default;
        Node(const Action& action, Node* parent, int history_id)
            : action(action), parent(parent), depth(parent->depth + 1), history_id(history_id) {}
    };
    struct Best {
        Node* node = nullptr;
        ScoreType score = INF;
    };
    using Generation = Frontier<HashType, ScoreType, Node, INF, record_history>;
    // 約 32 KiB のブロック単位で確保し、submit 中も Action と親ノードのアドレスを維持する
    static constexpr unsigned block_bits = std::bit_width(std::max(size_t(1), 32768 / sizeof(Node))) - 1;
    using Pool = titan23::detail::WBNodePool<Node, block_bits>;
    unique_ptr<Pool> nodes;
    size_t live_nodes = 0;
    Node* current = nullptr;
    vector<Node*> current_path;  // 根から current までの経路 / 添字は根からの操作数
    vector<unique_ptr<Generation>> generations;
    titan23::WordsizeTreeSet active_turns;
    vector<ScoreType> thresholds;
    vector<int> sample;
    size_t expansion_budget = 0;
    vector<Action> actions;
    vector<HistoryNode<ScoreType, HashType>> history;
    vector<TurnSnapshot> snapshots;
    struct Child {
        Action action;
        HashType hash;
        ScoreType score;
        int turn, history_id;

        Child(const Action& action, const HashType& hash, ScoreType score, int turn, int history_id)
            : action(action), hash(hash), score(score), turn(turn), history_id(history_id) {}
    };
    int child_limit = 0;
    ScoreType child_cutoff = INF;
    vector<Child> children, kept_children;
    vector<size_t> child_order, child_buckets;
    vector<uint8_t> keep_child;
    [[no_unique_address]] std::hash<HashType> child_hasher;
    [[no_unique_address]] std::equal_to<HashType> child_equal;
    Clock::time_point started;
    double time_limit = -1;
    int max_turn = 0, best_partial_turn = 0, pending_limit = 0;
    Best best_finished, best_full, best_partial;
    int turns_done = 0;
    uint64_t next_order = 0;
    bool timed_out = false;

    double elapsed() const {
        return chrono::duration<double, milli>(Clock::now() - started).count();
    }

    bool expired() {
        if (!timed_out && time_limit >= 0 && elapsed() >= time_limit) timed_out = true;
        return timed_out;
    }

    Generation& generation(int turn) {
        if (!generations[turn]) generations[turn] = make_unique<Generation>(pending_limit);
        return *generations[turn];
    }

    Node* allocate(const Action& action, int history_id) {
        Node* node = nodes->emplace(action, current, history_id);
        ++current->refs;
        ++live_nodes;
        return node;
    }

    void release(Node* node) {
        while (node && --node->refs == 0) {
            Node* parent = node->parent;
            nodes->release(node);
            --live_nodes;
            node = parent;
        }
    }

    // 移動先の参照を引き継ぎ、現在のノードと移動先の最近共通祖先まで戻って経路を更新する
    void move_to(State& state, Node* target) {
        int depth = current->depth;
        Node* to = target;
        const int target_depth = target->depth;
        if (current_path.size() <= size_t(target_depth)) current_path.resize(size_t(target_depth) + 1);
        while (depth > target_depth) state.rollback(current_path[depth--]->action);
        for (int d = target_depth; d > depth; --d) {
            current_path[d] = to;
            to = to->parent;
        }
        while (current_path[depth] != to) {
            state.rollback(current_path[depth]->action);
            current_path[depth--] = to;
            to = to->parent;
        }
        while (depth < target_depth) state.apply_op(current_path[++depth]->action);
        release(current);
        current = target;
    }

    int record(State& state, const Action& action, int turn, ScoreType score, const HashType& hash, int status) {
        if constexpr (record_history) {
            int id = (int)history.size();
            history.push_back({id, current->history_id, turn, score, hash,
                               action.to_string(), state.get_state_info(), status});
            return id;
        } else {
            return -1;
        }
    }

    void discard(int hid) {
        if constexpr (record_history) history[hid].status = 1;
    }

    // 途中候補を到達世代のキューに登録する / 同じ親の子も 1 件ずつ登録時のキューと比較する
    void enqueue(const Action& action, int turn, ScoreType score, const HashType& hash, int hid) {
        Generation& gen = generation(turn);
        if (gen.outside_limit(score)) {
            discard(hid);
            return;
        }
        if constexpr (!record_history) {
            if (expansion_budget && !gen.can_expand(score, expansion_budget, sample)) return;
        }
        int index = gen.find_or_insert(hash);
        if (!(score < gen.best_score(index))) {
            discard(hid);
            return;
        }
        Node* old = gen.pending_node(index);
        if constexpr (record_history) {
            if (old) history[old->history_id].status = 1;
        }
        Node* node = allocate(action, hid);
        if (gen.empty()) active_turns.add(turn);
        if (Node* dropped = gen.push_or_improve(index, score, next_order++, node)) {
            if constexpr (record_history) history[dropped->history_id].status = 1;
            release(dropped);
        }
        release(old);
        if (turn > best_partial_turn || (turn == best_partial_turn && score < best_partial.score)) {
            release(best_partial.node);
            ++node->refs;
            best_partial = {node, score};
            best_partial_turn = turn;
        }
    }

    // 最大 2K 件の子を到達世代とハッシュ値の組でまとめ、スコア順に上位 K 件を選ぶ / 同点では列挙順を優先する
    void select_children(bool flush) {
        const size_t n = children.size(), k = size_t(child_limit);
        const size_t capacity = std::bit_ceil(2 * n);
        child_buckets.assign(capacity, n);
        keep_child.assign(n, 0);
        for (size_t i = 0; i < n; ++i) {
            const Child& child = children[i];
            size_t pos = (child_hasher(child.hash) + uint64_t(child.turn) * 0x9e3779b97f4a7c15ULL) & (capacity - 1);
            while (child_buckets[pos] != n) {
                const Child& prior = children[child_buckets[pos]];
                if (prior.turn == child.turn && child_equal(prior.hash, child.hash)) break;
                pos = (pos + 1) & (capacity - 1);
            }
            size_t prior = child_buckets[pos];
            if (prior != n) {
                if (!(child.score < children[prior].score)) continue;
                keep_child[prior] = 0;
            }
            child_buckets[pos] = i;
            keep_child[i] = 1;
        }
        if (n >= k) {
            child_order.clear();
            for (size_t i = 0; i < n; ++i) if (keep_child[i]) child_order.push_back(i);
            if (child_order.size() >= k) {
                auto kth = child_order.begin() + (k - 1);
                std::nth_element(child_order.begin(), kth, child_order.end(), [&](size_t a, size_t b) {
                    if (children[a].score < children[b].score) return true;
                    if (children[b].score < children[a].score) return false;
                    return a < b;
                });
                child_cutoff = children[*kth].score;
                for (auto it = kth + 1; it != child_order.end(); ++it) keep_child[*it] = 0;
            }
        }
        // 同点の登録順を保つため、選んだ子を元の列挙順に処理する / 列挙中は次の選択まで保持する
        for (size_t i = 0; i < n; ++i) {
            Child& child = children[i];
            if (!keep_child[i]) discard(child.history_id);
            else if (flush) enqueue(child.action, child.turn, child.score, child.hash, child.history_id);
            else kept_children.push_back(std::move_if_noexcept(child));
        }
        children.clear();
        if (!flush) children.swap(kept_children);
    }

    void accept(State& state, Action& action, int parent_turn) {
        if (expired()) return;
        auto [score, hash, finished] = [&] {
            if constexpr (variable_turn) return state.try_op(action, thresholds);
            else return state.try_op(action, INF);
        }();
        int turn = parent_turn + 1;
        if constexpr (variable_turn) turn = action.target_turn;
        if (!(score < INF) || turn <= parent_turn || turn > max_turn) {
            record(state, action, turn, score, hash, 2);
            return;
        }
        turns_done = max(turns_done, turn);

        // 完成解と最大世代の候補は別々に最良スコアを更新し、探索を続ける
        // 途中候補との重複判定は省略する
        if (finished || turn == max_turn) {
            Best& best = finished ? best_finished : best_full;
            bool improves = score < best.score;
            int hid = record(state, action, turn, score, hash, improves ? 0 : 1);
            if (improves) {
                release(best.node);
                best = {allocate(action, hid), score};
            }
            return;
        }

        int hid = record(state, action, turn, score, hash, 0);
        if (!child_limit) {
            enqueue(action, turn, score, hash, hid);
            return;
        }
        // 到達世代のキューに登録できない子を親の上位 K 件から除外する
        const auto& gen = generations[turn];
        if (!(score < child_cutoff) ||
            (gen && (gen->outside_limit(score) || !(score < gen->best_score_for(hash))))) {
            discard(hid);
            return;
        }
        children.emplace_back(action, hash, score, turn, hid);
        if (children.size() == 2 * size_t(child_limit)) select_children(false);
    }

    struct Submitter {
        Search& search;
        State& state;
        int parent_turn;
        // try_op で完成解を判定してから途中候補の件数を制限する
        ScoreType threshold() const { return INF; }
        ScoreType threshold(int) const { return INF; }
        void operator()(Action& action) { search.accept(state, action, parent_turn); }
    };

    void expand(State& state, int parent_turn) {
        const Action& last_action = current->action;
        Submitter submit{*this, state, parent_turn};
        if constexpr (variable_turn) {
            state.enumerate_actions(last_action, submit);
        } else if constexpr (requires { state.enumerate_actions(0, last_action, submit); }) {
            state.enumerate_actions(parent_turn, last_action, submit);
        } else {
            actions.clear();
            state.enumerate_actions(actions, parent_turn, last_action, INF);
            for (Action& action : actions) {
                if (expired()) break;
                submit(action);
            }
        }
        if (child_limit) {
            if (children.size() == 1) {
                const Child& child = children.front();
                enqueue(child.action, child.turn, child.score, child.hash, child.history_id);
                children.clear();
            } else if (!children.empty()) {
                select_children(true);
            }
            child_cutoff = INF;
        }
    }

    void init(const BeamParam& param) {
        started = Clock::now();
        time_limit = param.time_limit;
        max_turn = param.max_turn;
        best_partial_turn = turns_done = 0;
        best_finished = best_full = best_partial = {};
        timed_out = false;
        expansion_budget = 0;
        next_order = 1;
        nodes = make_unique<Pool>();
        live_nodes = 1;
        generations.clear();
        generations.resize((size_t)max_turn + 1);
        active_turns = titan23::WordsizeTreeSet(std::max(1, max_turn - 1));
        if constexpr (variable_turn) thresholds.assign((size_t)max_turn + 1, INF);
        actions.clear();
        children.clear();
        kept_children.clear();
        child_cutoff = INF;
        history.clear();
        snapshots.clear();
        current = nodes->emplace();
        current_path.assign(1, current);
        if constexpr (variable_turn) current->action.target_turn = -1;
        current->refs = 2; // current と世代 0 のキューが根を参照する
        generation(0).push_root(current);
        active_turns.add(0);
    }

    // 巡回を繰り返した際のオーバーフローを防ぐため、int 型の集計値は最大値で飽和させる
    // 集計値は探索順や展開数の決定には使用しない
    void timestamp(BeamParam& param, int expanded, double duration) const {
        auto add = [](int value, size_t delta) {
            return (int)min<long long>(numeric_limits<int>::max(), (long long)value + (long long)delta);
        };
        param.pool_size_sum = add(param.pool_size_sum, live_nodes);
        param.beam_width_sum = add(param.beam_width_sum, expanded);
        param.turn_sum = add(param.turn_sum, 1);
        param.time_sum += duration;
        param.width_hist.push_back(expanded);
    }

    template<bool materialize_final_state>
    Result run(BeamParam& param, long long max_sweeps, int limit, int per_expand,
               bool verbose, const string& history_file) {
        if (param.max_turn <= 0 || param.beam_width <= 0 ||
            !isfinite(param.time_limit) || max_sweeps < -1 || limit < 0 || per_expand < 0) {
            return {{}, INF, 0, 0.0, BeamStatus::InvalidParameter, nullptr};
        }
        pending_limit = limit;
        child_limit = per_expand;
        init(param);
        State state;
        state.init();
        long long sweeps = 0;
        BeamStatus status = BeamStatus::NoCandidates;
        while (active_turns.len() > 0) {
            if (expired()) {
                status = BeamStatus::TimeLimitReached;
                break;
            }
            if (max_sweeps >= 0 && sweeps >= max_sweeps) {
                status = BeamStatus::SweepLimitReached;
                break;
            }
            if constexpr (!record_history) {
                if (max_sweeps >= 0 && !child_limit) {
                    // 子は現在より後の世代に到達するため、残りの展開数には今回の巡回も含める
                    long long remaining = max_sweeps - sweeps;
                    int width = param.beam_width;
                    expansion_budget = remaining > INT_MAX / width ? INT_MAX : remaining * width;
                }
            }
            ++sweeps;
            int turn = active_turns.ge(0);
            while (turn != -1) {
                Generation& gen = *generations[turn];
                double before = elapsed();
                int expanded = 0;
                while (expanded < param.beam_width && !gen.empty()) {
                    if (expired()) break;
                    move_to(state, gen.pop());
                    expand(state, turn);
                    ++expanded;
                }
                if (gen.empty()) active_turns.remove(turn);
                timestamp(param, expanded, elapsed() - before);
                if constexpr (record_history) {
                    snapshots.push_back({turn, gen.history_ids()});
                }
                if (timed_out) break;
                turn = active_turns.gt(turn);
            }
            if (timed_out) {
                status = BeamStatus::TimeLimitReached;
                break;
            }
        }

        Best best = best_partial;
        if (best_finished.node) {
            best = best_finished;
            status = BeamStatus::Finished;
        } else if (best_full.node) {
            best = best_full;
            status = BeamStatus::MaxTurnReached;
        }
        vector<Action> path;
        if (best.node) {
            path.reserve(best.node->depth);
            for (Node* node = best.node; node->parent; node = node->parent) path.push_back(node->action);
            reverse(path.begin(), path.end());
        }
        double elapsed_ms = elapsed();
        if constexpr (record_history) {
            if (!history_file.empty()) dump_history_json(history_file, INF, history, snapshots);
        }
        if (verbose) {
            cerr << (variable_turn ? "ChokudaiSearchTurn" : "ChokudaiSearch")
                 << ": sweeps=" << sweeps << ", turns=" << turns_done
                 << ", score=" << best.score << ", elapsed_ms=" << elapsed_ms << '\n';
        }
        unique_ptr<State> final_state;
        if constexpr (materialize_final_state) {
            if (best.node) {
                for (int depth = current->depth; depth > 0; --depth) {
                    state.rollback(current_path[depth]->action);
                }
                final_state = make_final_state<true>(state, path);
            }
        }
        return {move(path), best.score, turns_done, elapsed_ms, status, move(final_state)};
    }

public:
    /// @brief BeamParam で探索して BeamResult を返す / 巡回数と途中候補の件数は無制限
    template<bool materialize_final_state=true>
    Result search(BeamParam& param, bool verbose=false, const string& history_file="") {
        return run<materialize_final_state>(param, -1, 0, 0, verbose, history_file);
    }

    /// @brief 巡回数・親ごとの子の数・世代ごとの保留数に ChokudaiParam の上限を適用して探索する
    template<bool materialize_final_state=true>
    Result search(ChokudaiParam& param, bool verbose=false, const string& history_file="") {
        return run<materialize_final_state>(param, param.max_sweeps, param.max_pending_per_turn,
                                             param.max_children_per_expand, verbose, history_file);
    }
};

} // namespace flying_squirrel::chokudai_detail
