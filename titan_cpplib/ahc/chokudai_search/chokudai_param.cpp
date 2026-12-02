/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_param.cpp
#pragma once
#include "titan_cpplib/ahc/beam_search/beam_param.cpp"

namespace flying_squirrel {

/// @brief BeamParam に巡回数と途中候補数の上限を追加する
/// @note 各巡回で各世代から親を 1 個取り出し、その親の途中候補をスコア順に最大 beam_width 件追加する
/// @note time_limit は制限時間 [ms] / 負の値は無制限
/// @note ビーム幅の動的な調整とハッシュの破棄に関する設定は使用しない
struct ChokudaiParam : BeamParam {
    using BeamParam::BeamParam;
    /// @brief 世代を昇順にたどる巡回数の上限 / -1 は無制限、0 なら根も展開しない
    long long max_sweeps = -1;
    /// @brief 各世代で同時に保留する途中候補数の上限 / 0 は無制限、正の値ならスコアの小さい候補を優先する
    int max_pending_per_turn = 0;
    /// @brief 親ごとの追加上限をさらに制限する / 0 なら beam_width、正なら両者の小さい方を適用する
    int max_children_per_expand = 0;
};

} // namespace flying_squirrel
