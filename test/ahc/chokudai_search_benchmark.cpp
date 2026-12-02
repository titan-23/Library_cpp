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

struct CountedState : State {
    static inline uint64_t evaluations = 0, expansions = 0;
    static inline bool timed = false;
    static inline BenchClock::time_point deadline;

    template<class... Args>
    void enumerate_actions(Args&&... args) const {
        if (timed && BenchClock::now() >= deadline) throw EndOfWindow{};
        ++expansions;
        State::enumerate_actions(std::forward<Args>(args)...);
    }

    template<class Threshold>
    auto try_op(Action& action, const Threshold& threshold) const {
        ++evaluations;
        return State::try_op(action, threshold);
    }
};

#ifdef CHOKUDAI_BENCH_TURN
using Chokudai = flying_squirrel::ChokudaiSearchTurn<ScoreType, HashType, Action, CountedState, INF>;
#else
using Chokudai = flying_squirrel::ChokudaiSearch<ScoreType, HashType, Action, CountedState, INF>;
#endif
using Beam = flying_squirrel::BeamSearchWithTree<ScoreType, HashType, Action, CountedState, INF>;

// Linux のプロセスのピーク RSS [KiB] を返す / 試行ごとの比較には別々のプロセスを使用する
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
    cout << "ms\texpansions\tevaluations\tpeak_rss_KiB\tscore\tpath_hash\n";
    for (int run = 0; run < (single ? 1 : 6); ++run) {
        brnd = seed;
        CountedState::evaluations = CountedState::expansions = 0;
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
