/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_param.cpp
#pragma once
#include "titan_cpplib/ahc/beam_search/beam_param.cpp"

namespace flying_squirrel {

/// @brief 巡回数と途中候補の件数に上限を指定できる Chokudai Search の設定
/// @note 1 巡につき各世代で親を 1 個展開し、スコアの小さい順に最大 beam_width 件の途中候補を追加する
/// @note time_limit は制限時間 [ms] / 負の値は無制限
/// @note ビーム幅の動的な調整とハッシュの破棄に関する設定は使用しない
struct ChokudaiParam : BeamParam {
    using BeamParam::BeamParam;
    /// @brief 巡回数の上限 / -1 は無制限、0 なら根を展開する前に終了する
    long long max_sweeps = -1;
    /// @brief 各世代のキューで同時に保留する途中候補の上限 / 0 は無制限
    int max_pending_per_turn = 0;
    /// @brief 親ごとに追加する途中候補の上限 / 0 なら beam_width、正の値なら beam_width と指定値の小さい方を使用する
    int max_children_per_expand = 0;
};

} // namespace flying_squirrel
