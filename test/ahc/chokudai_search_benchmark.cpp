// 既定ではスライドパズルで計測し、CHOKUDAI_BENCH_TURN を定義した場合は AHC064 で計測する
#include "titan_cpplib/ahc/chokudai_search/chokudai_search.cpp"
#include "titan_cpplib/ahc/chokudai_search/chokudai_search_turn.cpp"

#define main beam_example_main
#ifdef CHOKUDAI_BENCH_TURN
#define TURN_BEAM_AHC064_OPTIMIZED
#include "titan_cpplib/ahc/beam_search/test/ahc064.cpp"
#else
#include "titan_cpplib/ahc/beam_search/test/a.cpp"
#endif
#undef main

using namespace beam_search;
using BenchClock = chrono::steady_clock;
struct EndOfWindow {};

struct WindowBest {
    ScoreType score = INF;
    int turn = 0;
    bool finished = false;

    /// @brief 完成解の最小スコアを記録する
    /// 完成解がなければ到達した最大の世代での最小スコアを記録する
    void observe(ScoreType value, int generation, bool goal) {
        const pair rank{goal, goal ? 0 : generation};
        const pair best_rank{finished, finished ? 0 : turn};
        if (rank > best_rank || (rank == best_rank && value < score)) {
            score = value;
            turn = generation;
            finished = goal;
        }
    }
};

struct CountedState : State {
    static inline uint64_t evaluations = 0, expansions = 0;
    static inline bool timed = false;
    static inline BenchClock::time_point deadline;
    static inline WindowBest window_best;
    static inline int max_turn = 0;
    mutable int parent_turn = 0;

    template<class First, class... Args>
    void enumerate_actions(First&& first, Args&&... args) const {
        if (timed && BenchClock::now() >= deadline) throw EndOfWindow{};
#ifdef CHOKUDAI_BENCH_TURN
        parent_turn = std::max(0, first.target_turn);
#else
        parent_turn = first;
#endif
        ++expansions;
        State::enumerate_actions(std::forward<First>(first), std::forward<Args>(args)...);
    }

    template<class Threshold>
    auto try_op(Action& action, const Threshold& threshold) const {
        ++evaluations;
        auto result = State::try_op(action, threshold);
        if (timed && std::get<0>(result) < INF) {
#ifdef CHOKUDAI_BENCH_TURN
            const int generation = action.target_turn;
#else
            const int generation = parent_turn + 1;
#endif
            if (parent_turn < generation && generation <= max_turn) {
                window_best.observe(std::get<0>(result), generation, std::get<2>(result));
            }
        }
        return result;
    }
};

#ifdef CHOKUDAI_BENCH_TURN
using Chokudai = flying_squirrel::ChokudaiSearchTurn<ScoreType, HashType, Action, CountedState, INF>;
#else
using Chokudai = flying_squirrel::ChokudaiSearch<ScoreType, HashType, Action, CountedState, INF>;
#endif
using Beam = flying_squirrel::BeamSearchWithTree<ScoreType, HashType, Action, CountedState, INF>;

// Linux で現在のプロセスのピーク RSS [KiB] を返す
// 試行ごとに計測する場合はプロセスを毎回起動する
long peak_rss_kib() {
    ifstream status("/proc/self/status");
    string name;
    while (status >> name) {
        if (name == "VmHWM:") {
            long kib;
            if (status >> kib) return kib;
        }
        status.ignore(numeric_limits<streamsize>::max(), '\n');
    }
    return -1;
}

template<class Param>
void set_limits(Param& param, int limit, int children) {
    if constexpr (requires { param.max_pending_per_turn = limit; }) param.max_pending_per_turn = limit;
    else if (limit > 0) throw invalid_argument("this revision does not support max_pending_per_turn");
    if constexpr (requires { param.max_children_per_expand = children; }) param.max_children_per_expand = children;
    else if (children > 0) throw invalid_argument("this revision does not support max_children_per_expand");
}

template<class Search>
void measure(int turns, int width, long long sweeps, double time_ms, int limit, int children, bool single, int window_ms) {
    const auto seed = brnd;
    cout << "ms\texpansions\tevaluations\tpeak_rss_KiB\tscore\tpath_hash";
    if (window_ms > 0) cout << "\twindow_score\tscore_turn\tscore_kind";
    cout << '\n';
    for (int run = 0; run < (single ? 1 : 6); ++run) {
        brnd = seed;
        CountedState::evaluations = CountedState::expansions = 0;
        CountedState::window_best = {};
        CountedState::max_turn = turns;
        flying_squirrel::ChokudaiParam param(turns, width, time_ms);
        param.max_sweeps = sweeps;
        set_limits(param, limit, children);
        auto start = BenchClock::now();
        CountedState::timed = window_ms > 0;
        CountedState::deadline = start + chrono::milliseconds(window_ms);
        Search search;
        optional<ScoreType> score;
        uint64_t path_hash = 0;
        double ms;
        try {
            auto result = search.template search<false>(param);
            ms = chrono::duration<double, milli>(BenchClock::now() - start).count();
            score = result.score;
            for (const Action& a : result.actions) path_hash = 31 * path_hash + a.nxt_hash;
        } catch (const EndOfWindow&) {
            ms = chrono::duration<double, milli>(BenchClock::now() - start).count();
        }
        if (single || run != 0) {
            cout << ms << '\t' << CountedState::expansions << '\t' << CountedState::evaluations
                 << '\t' << peak_rss_kib() << '\t';
            if (score) cout << *score << '\t' << path_hash;
            else cout << "-\t-";
            if (window_ms > 0) {
                const WindowBest& best = CountedState::window_best;
                if (best.turn == 0) cout << "\t-\t-\tnone";
                else {
                    const char* kind = best.finished ? "finished" : (best.turn == turns ? "max_turn" : "partial");
                    cout << '\t' << best.score << '\t' << best.turn << '\t' << kind;
                }
            }
            cout << '\n';
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 6 || (string(argv[1]) != "chokudai" && string(argv[1]) != "beam")) {
        cerr << "usage: benchmark {chokudai|beam} max_turn width max_sweeps time_limit_ms "
                "[--single] [--window-ms ms] [--pending n] [--children n] < input\n";
        return 1;
    }
    int limit = 0, children = 0, window_ms = 0;
    bool single = false;
    for (int i = 6; i < argc; ++i) {
        string flag = argv[i];
        if (flag == "--single") single = true;
        else if (flag == "--window-ms" && i + 1 < argc) window_ms = stoi(argv[++i]);
        else if (flag == "--pending" && i + 1 < argc) limit = stoi(argv[++i]);
        else if (flag == "--children" && i + 1 < argc) children = stoi(argv[++i]);
        else return 1;
    }
    if (limit < 0 || children < 0 || window_ms < 0 || ((limit || children) && string(argv[1]) == "beam")) return 1;
    input();
    beam_init();
    int turns = stoi(argv[2]), width = stoi(argv[3]);
    long long sweeps = stoll(argv[4]);
    double time_ms = stod(argv[5]);
    if (string(argv[1]) == "beam") measure<Beam>(turns, width, sweeps, time_ms, limit, children, single, window_ms);
    else measure<Chokudai>(turns, width, sweeps, time_ms, limit, children, single, window_ms);
}
