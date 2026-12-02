/// https://github.com/titan-23/Library_cpp/blob/main/titan_cpplib/ahc/chokudai_search/chokudai_search.cpp
#pragma once
#include "titan_cpplib/ahc/chokudai_search/chokudai_search_base.cpp"

namespace flying_squirrel {

/// @brief 1 回の操作で次の世代に進み、差分を適用して状態を更新する Chokudai Search
template<typename ScoreType, typename HashType, class Action, class State, ScoreType INF, bool record_history=false>
using ChokudaiSearch = chokudai_detail::Search<ScoreType, HashType, Action, State, INF, false, record_history>;

/// @brief ChokudaiSearch の別名
template<typename ScoreType, typename HashType, class Action, class State, ScoreType INF, bool record_history=false>
using ChokudaiSearchWithTree = ChokudaiSearch<ScoreType, HashType, Action, State, INF, record_history>;

} // namespace flying_squirrel
