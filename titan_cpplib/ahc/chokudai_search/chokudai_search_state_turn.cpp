/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_search_state_turn.cpp
#pragma once
#include <bits/stdc++.h>
#include "titan_cpplib/alg/random.cpp"
#include "titan_cpplib/others/print.cpp"
#include "titan_cpplib/ahc/chokudai_search/chokudai_search_turn.cpp"
using namespace std;

// Chokudai Search 用の Action と State の実装例
namespace chokudai_search {

using ScoreType = double;
using HashType = unsigned long long;
constexpr ScoreType INF = 1e18; // TODO すべての有効なスコアより大きい値を指定する
titan23::Random brnd;

/// @brief 探索を開始する前に共通データを 1 回だけ初期化する
void chokudai_init() {
    // TODO Zobrist ハッシュを使用する場合は乱数表を初期化する
}

// TODO Action を問題に合わせて実装する
// 操作の差分からスコアやハッシュ値を復元できる場合は対応するフィールドを省略できる
/// @brief 操作の適用と取り消しに必要な差分を保持する
/// target_turn はこの操作で到達する世代を表す
struct Action {
    ScoreType pre_score, nxt_score;
    HashType pre_hash, nxt_hash;
    int pre_turn, target_turn;

    Action() : pre_score(INF), nxt_score(INF), pre_hash(0), nxt_hash(0), pre_turn(0), target_turn(-1) {}
    /// @brief 操作の出力形式を定義する
    friend ostream& operator<<(ostream& os, const Action &action) {
        return os;
    }

    /// @brief 履歴に記録する操作を文字列で返す
    string to_string() const {
        return "";
    }
};

/// @brief 操作の適用と取り消しによって更新する探索状態
class State {
private:
    ScoreType score;
    HashType hash;
    int turn; // 現在の世代

public:
    /// @brief 状態を初期化する
    void init() {
        // TODO
        score = 0;
        hash = 0;
        turn = 0;
    }

    /// @brief 現在の状態で可能な操作を列挙し、操作ごとに submit(action) を呼び出す
    /// last_action は現在の状態への遷移に使用した操作を表す
    /// 根では last_action.target_turn が -1 となる
    /// submit.threshold(target_turn) は常に INF を返す
    template<typename Submit>
    void enumerate_actions(const Action &last_action, Submit &&submit) const {
        // TODO 各操作に対応する Action を生成して submit に渡す
    }

    /// @brief 操作後のスコア・ハッシュ値・完成条件の判定結果を返す
    /// スコアが INF 以上の候補は探索の対象外とする
    /// rollback に必要な情報はすべて action に記録する
    /// 到達世代を確定し、スコアが thresholds[target_turn] 以上と判明した時点で評価を終了してよい
    tuple<ScoreType, HashType, bool> try_op(Action &action, const vector<ScoreType> &thresholds) const {
        action.pre_score = score;
        action.pre_hash = hash;
        action.pre_turn = turn;
        ScoreType nxt_score = score;
        HashType nxt_hash = hash;
        bool finished = false;

        // TODO
        // action.target_turn に現在の世代 turn より大きい世代番号を設定する

        if (action.target_turn <= turn || action.target_turn >= (int)thresholds.size()) {
            return {INF, 0, false};
        }

        action.nxt_score = nxt_score;
        action.nxt_hash = nxt_hash;
        return {nxt_score, nxt_hash, finished};
    }

    /// @brief 現在の状態に action を適用する
    void apply_op(const Action &action) {
        // TODO
        score = action.nxt_score;
        hash = action.nxt_hash;
        turn = action.target_turn;
    }

    /// @brief action を適用する前の状態に戻す
    void rollback(const Action &action) {
        // TODO
        score = action.pre_score;
        hash = action.pre_hash;
        turn = action.pre_turn;
    }

    /// @brief デバッグ用に現在の状態を出力する
    void print() const {
    }

    /// @brief 履歴に記録する状態を JSON 文字列で返す
    /// 記録する項目がなければ空のオブジェクト "{}" を返す
    string get_state_info() const {
        return "{}";
    }
};

/// @brief 最大世代と親ごとに追加する途中候補の上限を指定する / 制限時間は無制限
flying_squirrel::ChokudaiParam gen_param(int max_turn, int beam_width) {
    return {max_turn, beam_width, -1};
}

/// @brief 最大世代・親ごとに追加する途中候補の上限・制限時間 [ms] を指定する
/// 制限時間が負なら無制限とする
flying_squirrel::ChokudaiParam gen_param(int max_turn, int beam_width, double time_limit) {
    return {max_turn, beam_width, time_limit};
}

using Result = flying_squirrel::BeamResult<ScoreType, Action, State>;

/// @brief param に従って ChokudaiSearchTurn を実行し、結果を返す
template<bool materialize_final_state=true, class Param>
Result search(Param &param, const bool verbose=false, const string& history_file = "") {
    flying_squirrel::ChokudaiSearchTurn<ScoreType, HashType, Action, State, INF, false> bs;
    return bs.search<materialize_final_state>(param, verbose, history_file);
}
} // namespace chokudai_search
