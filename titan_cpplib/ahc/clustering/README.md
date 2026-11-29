# クラスタリング

座標があり、近い点を同じ組にまとめたい場合は **[clustering_search.cpp](clustering_search.cpp)** を使用します。各点から所属する組の平均までの二乗距離の和 (SSE) を小さくします。

- [組数だけを指定する最小例](examples/clustering_search_minimal.cpp) は `clustering_search(points, 2, 1.0)` で 4 点を 2 組に分けます。
- [各組の点数を指定する例](examples/partition_points.cpp) は `clustering_search(points, sizes, 1.0)` に `sizes = {2, 2}` を渡して 2 点ずつに分けます。

[コスト表・道路・施設の配置](#距離やコストに合わせて手法を選ぶ) ／ [探索ループでの差分更新](#探索ループで同じデータを繰り返し使う) ／ [厳密解と階層型クラスタリング](#特殊な条件に使う実装)

## 最初の分割を作る

組数だけを指定する最小例では、x 座標が 0, 1, 2, 10 で y 座標がすべて 0 の点を渡します。出力は入力順の組番号です。たとえば `0 0 0 1` なら、最初の 3 点が同じ組で、離れた最後の 1 点が別の組です。

リポジトリのルートで次のコマンドを実行できます。C++20 と Boost のヘッダを使用します。

```sh
g++ -std=c++20 -O2 -I. titan_cpplib/ahc/clustering/examples/clustering_search_minimal.cpp -o /tmp/clustering_search_minimal
/tmp/clustering_search_minimal
```

`clustering_search(points, 条件, time_ms)` の第 2 引数は、問題で指定された条件に合わせて選びます。

| 問題で決まっていること | 第 2 引数 | 4 点を分ける例 |
|---|---|---|
| 組数だけが決まっている | 組数 `k` | 2 組を作り、各組の点数は探索で決める |
| 各組の点数が決まっている | `vector<int>` で各組の点数 | 1 点と 3 点に分けるなら `vector<int>{1, 3}` |
| 各組の点数に上下限がある | `vector<ClusterSizeRange>` で各組の下限と上限 | `{{1, 2}, {2, 3}}` なら組 0 は 1〜2 点、組 1 は 2〜3 点 |

`time_ms` は 1 回の探索に使うミリ秒数です。実行可能な初期解だけ必要なら 0 を渡します。戻り値の `labels[i]` は点 `i` の組番号、`centers[c]` は組 `c` の平均、`total_cost` は SSE です。既に所属がある場合は、同じファイルの `clustering_search_from_labels` でそこから改善できます。[点数条件と時間予算](docs/clustering_search.md#二乗誤差の探索)

## 距離やコストに合わせて手法を選ぶ

| 目的 | 推奨ファイルと呼び出し | 最小例 |
|---|---|---|
| 各点の行き先とその整数コストが与えられ、各組の点数を満たす最小コストの割当が欲しい | [clustering_auction.cpp](clustering_auction.cpp) の `clustering_auction_assignment` | [4 点を 2 か所に割り当てる](examples/assign_costs.cpp) |
| 平面の整数座標で、指定点数の組ごとに道路を張り、総延長を短くしたい | [clustering_forest_2d.cpp](clustering_forest_2d.cpp) の `clustering_forest_2d`。採用した辺は `edges` に入る | [5 都市を 2 都市と 3 都市に分けて結ぶ](examples/connect_groups.cpp) |
| 入力点から施設を選び、各点から最寄り施設までの距離の和を小さくしたい | [kmedoids.cpp](kmedoids.cpp) の `kmedoids_search`。選んだ入力点の番号は `medoids` に入る | [距離表から 2 施設を選ぶ](examples/choose_medoids.cpp) |

道路の重みを自分で計算する場合は [clustering_forest.cpp](clustering_forest.cpp) の `clustering_forest` に点対の重みを返す関数を渡します。重みは有限、非負、対称とします。[指定サイズの森](docs/clustering_search.md#指定サイズの最小全域木の森)

## 探索ループで同じデータを繰り返し使う

全体に 2 秒を使える問題でクラスタリングを何度も呼ぶ場合は、下表の状態をループの前に 1 回構築します。

| 1 回の操作で何を変えるか | 推奨ファイルと呼び出し | 最小例 |
|---|---|---|
| 選んだ組の間で点を移したい。各組の点数条件は維持する | [clustering_refiner.cpp](clustering_refiner.cpp) の `ClusteringRefiner::improve_groups`。組番号と局所探索の予算 (ms) を渡すと、SSE が下がる分割を採択する | [現在の所属から 2 組ずつ再分割する](examples/refine_groups.cpp) |
| 中心を 1 個動かしたい。各点は最も近い中心に所属する | [euclidean_center_state.cpp](euclidean_center_state.cpp) の `EuclideanCenterState::prepare` で SSE の増分を取得し、`advance` で採択、`rollback` で棄却する | [中心の移動を差分評価する](examples/replace_center.cpp) |
| 整数コスト表の一部を変えた後も、点数条件を満たす最適な所属が欲しい | [dynamic_clustering_assignment.cpp](dynamic_clustering_assignment.cpp) の `DynamicClusteringAssignment`。1 要素の変更は `set_cost`、1 点分の変更は `set_row` | [1 行を変更して最小コストを更新する](examples/update_costs.cpp) |
| 点数制約はなく、座標を更新しながら e-means を何度も実行したい | [emeans.cpp](emeans.cpp) の `EMeansWorkspace`。初回は `fit`、前回の中心から始める場合は `fit_from_centers` | [座標を変更して前回の中心から再開する](examples/reuse_emeans.cpp) |

分割状態 `ClusteringRefiner` は元の点列を参照します。使用中は点列を保持し、座標を固定してください。各方式の反復数と最終 SSE は [2 秒の探索ループでの計測](benchmark/optimization_results.md) にまとめています。

## 特殊な条件に使う実装

| 条件 | 推奨ファイル | 詳細 |
|---|---|---|
| 直線上で二乗誤差、または中央値までの距離の和を最小化する | [clustering_1d.cpp](clustering_1d.cpp) | [1 次元の区間分割](docs/exact_clustering.md#直線上の区間への分割) |
| 平面をちょうど 2 組に分けて最適解を求める | [clustering_two_means_2d.cpp](clustering_two_means_2d.cpp) | [整数座標と小数座標の扱い](docs/exact_clustering.md#平面の整数座標を-2-組に分ける) |
| 点数固定の整数割当で、コストが整数座標の点と中心の二乗距離で決まる | [clustering_auction_2d.cpp](clustering_auction_2d.cpp) | [整数コストの割当](docs/auction_assignment.md) |
| 中心を複数入れ替え、固定した点群の SSE や所属を何度も求める | [euclidean_point_index.cpp](euclidean_point_index.cpp) | [点群の索引](docs/kmeans.md#座標が固定された点群で何度も計算する場合) |
| 自作の焼きなましで点の移動や交換を評価する | [clustering_sa.cpp](clustering_sa.cpp) | [近傍の差分評価](docs/clustering_sa.md#自分の探索ループから候補を評価する) |
| 階層的に組を併合し、後から組数を指定する | [hierarchical_clustering.cpp](hierarchical_clustering.cpp) | [統合木の利用方法](docs/hierarchical_clustering.md) |

各組の点数が自由で、試行回数を決めて異なる初期値を比較したい場合は、[emeans.cpp](emeans.cpp) の `emeans_best_of` が最小の SSE を記録した結果を返します。独自のコスト関数と中心の計算方法を指定する場合は [kmeans.cpp](kmeans.cpp) の `kmeans` を使用します。[e-means の設定](docs/emeans.md) ／ [K-means の設定](docs/kmeans.md)

<details>
<summary>実装ファイルと依存関係の一覧</summary>

| ファイル | 内容 | include するファイル |
|---|---|---|
| `kmeans.cpp` | Lloyd 法、K-means++、複数の初期値からの実行 | `alg/random.cpp`、`others/simd_int.cpp` |
| `kmeans_hamerly.cpp` | Hamerly 法で距離計算を省略する K-means | `kmeans.cpp` |
| `euclidean_kmeans.cpp`、`hartigan.cpp` | 数値座標用の Hamerly 法と、平均の移動を考慮した 1 点移動 | `kmeans_hamerly.cpp` ほか |
| `emeans.cpp` | EMA のミニバッチ更新、階層的な初期化、最後の局所探索 | `hartigan.cpp` |
| `clustering_search.cpp`、`clustering_repair.cpp` | 時間制限付き探索と個数条件の補正 | `emeans.cpp`、`cluster_size_range.cpp` ほか |
| `clustering_bisection.cpp` | 二分割による初期化、中心の併合と再分割 | `hartigan.cpp` |
| `clustering_forest.cpp` | 指定サイズの全域木の森 | `clustering_partition.cpp`、`alg/random.cpp` |
| `clustering_assignment.cpp`、`clustering_flow_refine.cpp` | 候補辺を指定する割当と中心の更新 | `kmeans_balanced.cpp` ほか |
| `clustering_1d.cpp`、`clustering_size_order.cpp` | 直線上の区間 DP、各組のサイズの並べ替え | `cluster_size_range.cpp` ほか |
| `clustering_auction_2d.cpp` | 固定中心への整数二乗距離を、価格付き k-d 木で最小化 | `clustering_auction.cpp`、Boost.Multiprecision |
| `euclidean_center_state.cpp` | 任意の座標への中心の移動、交換先の選択 | `euclidean_kmeans.cpp` |
| `euclidean_point_index.cpp` | 同一点群での K-means++ 初期化と固定中心の二乗誤差 | `euclidean_kmeans.cpp` |
| `clustering_refiner.cpp` | 部分問題の再分割と所属・中心の差分更新 | `clustering_pair_refiner.cpp`、`clustering_search.cpp` |
| `clustering_two_means.cpp`、`clustering_pair_refiner.cpp` | 作業領域を使い回す 2 組の再分割 | `hartigan.cpp`、`clustering_partition.cpp` |
| `dynamic_clustering_assignment.cpp` | 1 辺・1 点・1 組分の整数費用変更後の厳密割当 | `clustering_auction.cpp`、`clustering_partition.cpp` |
| `forest_vertex_removal.cpp` | 1 頂点を外した全域木の一括計算 | `forest_insertion_cost.cpp` |
| `clustering_two_means_2d.cpp` | 整数・2 進浮動小数座標の厳密な 2 分割 | Boost.Multiprecision ほか |
| `clustering_forest_2d.cpp`、`forest_insertion_cost.cpp` | 平面上の指定サイズの森、頂点追加後の MST コスト | Boost.Polygon ほか |
| `clustering_transport.cpp`、`clustering_crossover.cpp`、`clustering_permutation.cpp` | 上下限付きの二乗誤差の改善、両親の所属の交叉、複数組の点の置換 | `clustering_auction.cpp`、`graph/hungarian.cpp` ほか |
| `clustering_move.cpp` | 問題固有の評価関数で使用する移動・交換・循環 | `clustering_partition.cpp` ほか |
| `kmedoids.cpp` | K-medoids の代表点交換 | `alg/random.cpp` |
| `cluster_size_range.cpp` | 点数の範囲 `ClusterSizeRange` と、範囲の作成と確認を行う関数 | なし |
| `kmeans_balanced.cpp`、`clustering_auction.cpp` | 点数の上下限を満たす K-means とオークション法による整数割当 | `kmeans.cpp`、`cluster_size_range.cpp` ほか |
| `clustering_partition.cpp` | 所属の管理。1 点の移動、2 点の交換、3 点の循環を `O(1)` で行う | なし |
| `clustering_sa.cpp` | 二乗誤差の焼きなまし | `cluster_size_range.cpp`、`clustering_partition.cpp`、`ahc/sa/sa.cpp` |
| `hierarchical_clustering.cpp` | 単連結、完全連結、群平均、Ward 法の階層型クラスタリング | なし |
| `single_linkage.cpp` | 単連結法、点の逐次追加、辺が既知のグラフの統合木 | `hierarchical_clustering.cpp`、`ds/union_find.cpp` |
| `euclidean_single_linkage.cpp` | 二次元整数座標の単連結法 | `hierarchical_clustering.cpp`、`geometry/delaunay_triangulation.cpp` (Boost.Polygon) |

- [examples/](examples/): 目的別の最小例
- `docs/`: 各実装の使用方法と仕組み
- `test/`: 正しさの検証
- `benchmark/`: 手法の性能比較。使用方法は [benchmark/README.md](benchmark/README.md)

</details>

<details>
<summary>共通の仕様と既存テストの実行方法</summary>

- 所属 `labels[i]` は `0` 以上クラスタ数未満の整数です。
- コストは最小化します。K-means 系の `total_cost` は `cost(point, center)` の総和、e-means と SA では中心までの二乗距離の総和です。
- `kmeans`、`kmeans_hamerly`、`emeans`、SA は空のクラスタを返しません。`kmeans_balanced` では下限が 0 のクラスタだけが空になる可能性があります。
- 点数の範囲 `ClusterSizeRange{lower, upper}` は両端を含みます。`ClusteringSizeRange` は同じ型の別名です。
- 同じ入力と同じ `seed` からは同じ結果を返します。ただし SA と時間制限付き探索は時間で打ち切るため、実行ごとに結果が異なる場合があります。

リポジトリのルートで実行します。

```bash
for t in kmeans emeans clustering_sa hierarchical_clustering; do
  g++ -std=c++20 -O2 -I. titan_cpplib/ahc/clustering/test/${t}_test.cpp -o /tmp/${t}_test && /tmp/${t}_test
done
g++ -std=c++20 -O2 -I. titan_cpplib/ahc/clustering/test/kmeans_balanced_test.cpp -o /tmp/kmeans_balanced_test && /tmp/kmeans_balanced_test
# Boost が必要
g++ -std=c++20 -O2 -I. titan_cpplib/ahc/clustering/test/euclidean_single_linkage_test.cpp -o /tmp/euclidean_single_linkage_test && /tmp/euclidean_single_linkage_test
```

各テストは失敗すると `assert` で停止します。

</details>
