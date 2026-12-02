# AHC ライブラリ概要

`titan_cpplib/ahc/` には AHC の提出コードへ組み込む探索部品、問題ごとのテンプレート、実験用コード、解法設計の文書があります。
各 `.cpp` はほかの `titan_cpplib` と同様に提出コードから直接 `include` して使用します。

## ビームサーチ

`beam_search/` の中心は、状態を 1 つだけ保持し、`apply_op` と `rollback` で探索木を巡回する実装です。

- `beam_search.cpp`: 深さが固定の標準版です。ハッシュによる重複除去と上位 `beam_width` 件の保持を行います。
- `beam_search_turn.cpp`: 操作ごとに進む論理ターンが異なる問題向けの実装です。`Action::target_turn` ごとに候補を管理します。
- `naive_beam_search.cpp`: 各候補が `State` を複製する比較用の単純版です。
- `beam_search_compose.cpp`: 子が 1 つだけの親の操作を `Action::compose` で子と合成する派生版です。
- `beam_search_radix.cpp`: 合成した操作を辺に保持する圧縮木版です。
- `beam_param.cpp`: 最大ターン、ビーム幅、制限時間、重複除去の方法などの設定です。
- `candidates.cpp`: ハッシュで重複を除去し、上位の候補を保持する共通部品です。
- `beam_log.cpp`, `beam_history.cpp`: ログと探索履歴を出力します。
- `beam_search_state.cpp`, `beam_search_state_turn.cpp`: 問題固有の `Action` と `State` を実装するためのテンプレートです。
- `how_to_use_beam_search.md`: 標準版と可変ターン版の利用方法を説明します。
- `dynamic_beam_width_proposal.md`: 現行の動的ビーム幅を置き換える未実装の設計案です。
- `old/`: 過去の実装です。
- `test/`: 問題への組み込み例と比較用コードです。

標準版では主に次の関数を問題側で用意します。

- `State::init`
- `State::enumerate_actions`
- `State::try_op`
- `State::apply_op`
- `State::rollback`

スコアは小さいほど良いものとして扱います。ハッシュが同じ状態の中では、スコアが最も小さい候補だけを残します。

## Chokudai Search

各巡回では世代番号の小さい順にキューを訪れ、候補のある世代でスコアが最小の親を 1 個展開します。`beam_width` は親ごとにキューへ追加する途中候補の上限です。`max_pending_per_turn` は各世代で同時に保留する候補の上限です。完成解を得た後も探索を続け、終了時にスコアが最小の完成解があればその経路を返します。

- 毎世代型の `ChokudaiSearch` は 1 回の操作で次の世代に進みます。[毎世代型の実装](chokudai_search/chokudai_search.cpp)
- ターン指定型の `ChokudaiSearchTurn` は操作ごとに `Action::target_turn` で到達世代を指定します。[ターン指定型の実装](chokudai_search/chokudai_search_turn.cpp)
- `ChokudaiParam` は `BeamParam` を継承し、巡回数の上限 `max_sweeps` や世代ごとの保留数の上限を指定できます。[探索設定](chokudai_search/chokudai_param.cpp)

両方の型を同じプログラムで使用できます。各型は対応するビームサーチの `Action` と `State` をそのまま使用でき、探索設定 `BeamParam` と結果型 `BeamResult` も共通です。[毎世代型の State の実装例](chokudai_search/chokudai_search_state.cpp)・[ターン指定型の State の実装例](chokudai_search/chokudai_search_state_turn.cpp)

呼び出し例・設定・計算量・メモリ使用量は利用ガイドに、巡回と枝刈りの図解はスライドにあります。[利用ガイド](chokudai_search/how_to_use_chokudai_search.md)・[HTML スライド](chokudai_search/slides/html/index.html)

## 焼きなまし

`sa/sa.cpp` が焼きなましの本体であり、問題固有の処理は `State` に分離されています。

- `sa_run`: 単一の状態で行う通常の焼きなましです。提出では主にこの関数を使用します。
- `sa_multi_run`: 複数の初期状態を短時間ずつ探索し、最良の状態から残りの時間で探索を続けます。
- `replica_run`: 複数の温度を OpenMP で並列に探索するレプリカ交換法です。主にローカルでの調査に使用します。
- `sa_state.cpp`: `modify`、`rollback`、`advance` などを実装するためのテンプレートです。
- `how_to_use_sa.md`: 状態の更新手順、差分計算、採択判定、並列実行時の注意を説明します。
- `test/vis_replica.py`: レプリカ交換の記録を描画する補助処理です。

焼きなましでもスコアは小さいほど良いものとして扱います。`modify` で変更の候補を作成し、不採択の場合は `rollback`、採択の場合は `advance` を呼び出します。

引数のある状態を使用する場合は、先に状態を構築し、初期化済みの状態を受け取る `sa_run` へ渡します。TSP の初期局所探索などの探索前の処理は、状態を構築する前に行います。

## 巡回セールスマン問題

`tsp/` は対称 TSP の巡回路を改善する探索と、焼きなましに組み込むための状態と近傍操作を提供します。巡回順を求める場合は `solve_tsp` または `tsp_iterated_local_search` を基本にします。

- `tsp.cpp`: 問題、候補表、単一の巡回路の状態、最近傍法による初期解
- `tsp_symmetric_moves.cpp`: 2-opt、Or-opt、反転 Or-opt、Double Bridge
- `tsp_local_search.cpp`: 全探索または候補制限付きの 2-opt 局所探索
- `tsp_iterated_local_search.cpp`: 2-opt、Or-opt、3-opt の局所探索と Double Bridge を繰り返す反復局所探索、`solve_tsp`
- `atsp_iterated_local_search.cpp`: 辺のコストが向きによって異なる問題の反復局所探索、`solve_atsp`、始点から戻らない経路を求める `solve_atsp_path`
- `tsp_guided_local_search.cpp`: 標準的な誘導局所探索
- `tsp_initial_state.cpp`: SA の初期状態を改善する方法の切り替え
- `multiple_tours.cpp`: 固定デポがある複数の巡回路での区間の移動と交換
- `how_to_use_tsp.md`: 使用例、利用条件、計算量
- `test/`: コストの差分、状態の不変条件、探索結果、SA との連携の確認
- `examples/`: SA の使用例、TSPLIB の入力、可視化スクリプト

巡回順、点から位置への逆引き、巡回路のコストは `TspState` がまとめて管理します。近傍操作では先にコストの差分だけを計算し、採択後に状態へ適用できます。このため、焼きなましで操作の適用を採択後まで遅延させる場合に使用できます。

## クラスタリング

座標を指定点数の組に分ける場合は [4 点を 2 点ずつに分ける最小例](clustering/examples/partition_points.cpp) を参照してください。道路の総延長を短くする場合や、探索中に所属・中心・割当コストを更新する場合の推奨ファイルと使用例は [クラスタリングの選び方](clustering/README.md) にまとめています。

## グリッド

- `grid/`: Bitboard による盤面処理、鏡で光を反射させる盤面を扱う MirrorGrid、一般的な Grid 実装の設計案があります。選び方と文書一覧は `grid/README.md` を参照してください。

## その他の共通部品

- `timer.cpp`: 実時間をミリ秒で計測します。
- `cpu_timer.cpp`: プロセスの CPU 時間をミリ秒で計測します。
- `profiler.cpp`: 名前を付けた処理区間の回数、合計時間、平均時間を集計します。
- `state_pool.cpp`: 状態を番号で確保して再利用する簡易的な領域管理です。
- `pruner/hoeffding_pruner.cpp`: 同じ入力で得たスコア差を Hoeffding の不等式で判定します。
- `pruner/wilcoxon_pruner.cpp`: 同じ入力で得たスコア差を Wilcoxon 符号順位検定で判定します。
- `pruner/successive_halving_pruner.cpp`: 評価の途中で候補数を段階的に減らします。
- `tsp/`: 対称 TSP の状態、近傍、局所探索、誘導局所探索、複数巡回路があります。
- `normal_distribution.cpp`: 正規分布の確率、密度、逆累積確率などを計算します。
- `mcmc.cpp`: 線形な正規分布モデルに特化した Gibbs sampler です。

AHC 専用ではありませんが、空間的な近傍の候補を作成する部品として次のファイルも利用できます。

- `geometry/delaunay_triangulation.cpp`: 整数座標の点のドロネー三角形分割と隣接点
- `geometry/voronoi_diagram.cpp`: 指定した長方形で切り取ったボロノイ領域
- `geometry/kd_tree.cpp`: 多次元の点の最近点、上位 k 点、半径内の点を検索する k-d tree
- `geometry/kd_tree_2d.cpp`: 検索の定数倍とメモリを抑えた静的な 2 次元 k-d tree
- `geometry/incremental_kd_tree_2d.cpp`: 点番号を維持したまま点を追加できる 2 次元 k-d tree
- `geometry/how_to_use_delaunay_voronoi.md`: 重複点と退化入力の扱い、使用例、計算量
- `geometry/how_to_use_kd_tree.md`: 点の型、所有関係、検索方法、計算量
- `geometry/how_to_use_kd_tree_2d.md`: 静的版と追加に対応した版の選び方、所有関係、追加、計算量
- `geometry/benchmark/kd_tree_benchmark.cpp`: 各 k-d tree の構築、検索、追加の定数倍を比較する
  ベンチマーク

## 解法設計の文書

- `典型.md`: 問題の言い換え、分割、探索法の選択、評価関数、構築法などの総合的なメモです。後半には AI 向けの質問文も含みます。
- `貪欲.md`: 貪欲法の派生と評価関数の設計方法を説明します。
- `過去改変.md`: 現在の操作を改善するために、過去の操作列に挿入、置換、削除を行う構築法を整理した文書です。

## ファイルの位置付け

- 提出用の主な候補: `beam_search.cpp`、`beam_search_turn.cpp`、`sa.cpp`、Bitboard、各種タイマー
- 問題ごとに変更するファイル: `beam_search_state*.cpp`、`sa_state.cpp`
- 比較用と高度な派生版: 状態複製版、操作合成版、圧縮木版、レプリカ交換版
- 個別の実験: `beam_search/test/`、`sa/test/`、`clustering/test/`、`clustering/benchmark/`、`tsp/examples/`
- 設計だけの文書: `dynamic_beam_width_proposal.md`、日本語の解法文書
- 過去の実装: `beam_search/old/`

`beam_search.cpp`、`beam_search_compose.cpp`、`beam_search_turn.cpp` は同名のクラスを定義するため、同時には使用せず、目的に応じて 1 つを選択します。
