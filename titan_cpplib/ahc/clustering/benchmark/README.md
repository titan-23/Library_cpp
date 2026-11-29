# クラスタリングのベンチマーク

K-means、Hamerly 法、e-means、個数制約付き K-means、クラスタリング SA を同じ問題で比較します。正しさの検証は `test/` で行い、ここでは複数のシードと実行時間で性能を計測します。

2 秒の探索中に同じライブラリを何回呼べるか、費用変更後の最適値、入力規模ごとの所要時間とメモリは [AHC 向けクラスタリングの計測](optimization_results.md) にまとめています。

## ファイル

- `clustering_benchmark.cpp`: 問題ファイルの読み書き、コストと調整ランド指数の再計算
- `generate_cases.cpp`: 固定した人工問題の生成
- `prepare_public_data.py`: 公開問題と一般的な数値表の変換
- `run_benchmark.cpp`: 各手法の実行と CSV 出力
- `summarize.py`: 問題と手法の組ごとの集計

距離計算や特殊な点数条件だけを計測する場合は以下のプログラムを使用できます。

| ファイル | 比較できる内容 |
|---|---|
| `assignment_benchmark.cpp` | 全辺および候補辺だけの整数割当、最小費用流と比較した厳密解のコスト・所要時間 |
| `medoids_benchmark.cpp` | FasterPAM と時間制限付き K-medoids、対称距離の枝刈り、距離関数の呼び出し回数 |
| `interval_benchmark.cpp` | 第 1 座標に対する区間 DP、K-medians、組を作るコストを加えた DP、時間制限付き探索 |
| `planar_benchmark.cpp` | 整数格子上の厳密な 2 分割、指定時間内の探索 |
| `forest_benchmark.cpp`、`ahc045_roads.cpp` | 密グラフと平面の指定サイズの森、AHC045 の公開長方形を使った道路長 |
| `hierarchy_benchmark.cpp` | 距離表を使う統合と SLINK、距離評価回数と統合距離 |

## ビルドと実行

リポジトリのルートで実行します。`run_benchmark.cpp` はこのリポジトリだけでビルドできます。独立した最小費用流との比較に使用する `assignment_benchmark.cpp` は AtCoder Library を使用します。

```bash
g++ -O3 -march=native -DNDEBUG -std=c++20 -I. \
  titan_cpplib/ahc/clustering/benchmark/generate_cases.cpp -o clustering_generate_cases
g++ -O3 -march=native -DNDEBUG -std=c++20 -I. \
  titan_cpplib/ahc/clustering/benchmark/run_benchmark.cpp -o clustering_benchmark

./clustering_generate_cases titan_cpplib/ahc/clustering/benchmark/data
./clustering_benchmark --output raw.csv --runs 10 --time-ms 200 \
  titan_cpplib/ahc/clustering/benchmark/data/*.tcb
python3 titan_cpplib/ahc/clustering/benchmark/summarize.py raw.csv summary.csv
```

`benchmark/data/` は `.gitignore` で除外しています。公開データは配布元ごとに利用条件が異なるため、変換後もリポジトリに含めません。

途中で中断した場合も、それまでの行は CSV に出力されています。同じ出力ファイルを指定すると、既存のファイルの内容を置き換えます。

## 人工問題

`generate_cases.cpp` は、固定したシードで次の問題を生成します。

- 分離が明確、重なりが大きい、細長い分布、大きさが不均衡、外れ値を含む、同じ座標を含む
- 低次元から 64 次元まで
- 個数自由、個数固定、上下限付き
- 50 から 240 クラスタの個数固定問題
- 一様分布で、点が少ない、またはクラスタが多い個数自由問題

人工問題の正解ラベルは生成に使用した所属であり、二乗誤差を最小にする所属とは限りません。コストと調整ランド指数は別々に評価します。

## 手法

| 名前 | 内容 | 終了条件 |
|---|---|---|
| `kmeans` | Lloyd 法、K-means++ で初期化 | 収束または反復上限 |
| `hamerly` | Hamerly 法、K-means++ で初期化 | 収束または反復上限 |
| `emeans_greedy`、`emeans_greedy_repeated` | D² 候補を 4 個抽出し、96 点の標本で比較する e-means | 1 回、または総時間 |
| `emeans` | e-means の既定設定 | 収束または反復上限 |
| `hamerly_repeated` | シードを変更して Hamerly 法を繰り返し、最良の結果を残す | 総時間 |
| `emeans_repeated` | シードを変更して e-means を繰り返し、最良の結果を残す | 総時間 |
| `hamerly_repaired` | Hamerly 法の所属を個数条件に合わせて補正した簡易な初期解 | 1 回 |
| `balanced` | 整数オークション法で個数条件を満たす K-means | 収束または反復上限 |
| `balanced_repeated` | シードを変更して `balanced` を繰り返す | 総時間 |
| `sa` | `hamerly_repaired` の所属を初期解とする SA | 初期解を含む総時間 |
| `sa_balanced` | `balanced` の所属を初期解とする SA | 初期解を含む総時間 |
| `sa_no_relocate` など | 1 点の移動、2 点の交換、3 点の循環、再構築のいずれかを除いた SA | 初期解を含む総時間 |
| `sa_no_rebuild_three` | 3 クラスタの再構築だけを除いた SA | 初期解を含む総時間 |

個数条件を考慮しない `kmeans`、`hamerly`、`emeans`、`*_repeated` は個数自由の問題だけで実行します。`hamerly_repaired`、`balanced` 系、`sa_balanced` は個数条件のある問題だけで実行します。実行しなかった問題と手法の組は `status=skipped` として出力します。

`hamerly_repaired` は、各クラスタで中心に近い点から目標の点数だけ残し、目標を超えた分の点を、点数が不足するクラスタに近い順に割り当てます。少ない計算量で有効な初期解を作成するための処理であり、割り当ての最適性は保証しません。

`balanced` は固定した中心への割当を整数コストで解くため、二乗距離に倍率を掛けて丸めます。過去の最小費用流の計測と比較できるよう、倍率は従来と同じ基準で 100 万以下に設定しています。実際の倍率は `flow_cost_scale` 列に出力します。倍率が小さい問題では、多くの辺のコストが同じ整数に丸められます。

実行する手法を限定する場合は、カンマ区切りで指定します。

```bash
./clustering_benchmark --output raw.csv --methods hamerly_repeated,emeans_repeated,sa case1.tcb case2.tcb
```

## 引数

| 引数 | 既定値 | 意味 |
|---|---:|---|
| `--output` | 必須 | 出力 CSV |
| `--tag` | 空文字 | ビルド設定や実験名を区別する任意の文字列 |
| `--runs` | 30 | 問題と手法の組ごとの試行数 |
| `--seed` | 23 | 基準のシードで、試行 `r` では `seed + r * 1000003` を使用する |
| `--time-ms` | 1000 | 総時間で比較する手法の 1 試行あたりの時間 |
| `--max-iterations` | 100 | K-means 系の 1 回あたりの反復上限 |
| `--balanced-edge-limit` | 50000 | 最小費用流で使用する、点とクラスタを結ぶ辺の本数の上限 |
| `--methods` | 全手法 | 実行する手法 |

手法の実行順は試行ごとに 1 つずつずらし、同じ手法が常に最初または最後に実行されないようにします。

## 時間の扱い

- 問題ファイルの読み込みは計測に含めません。
- SA の総時間には、SA 用の問題データと初期解の作成を含めます。初期解の作成だけで総時間に達した場合は、その初期解を返します。
- K-means の 1 回の実行、整数割当の 1 回の計算、SA の状態の構築は途中で中断しないため、その分だけ上限を超える場合があります。
- `kmeans`、`hamerly`、`emeans`、`balanced` は完了まで実行して時間を計測し、1 回の実行の速さと基本的な解の質を評価します。

総時間を 10、30、100、300、1000 ミリ秒のように変更して別々に実行すると、実行時間を延ばしたときの解の改善を確認できます。比較する場合は、同じ計算機、ビルド設定、実行時間、問題順を使用します。

## 出力 CSV

主な列は次のとおりです。

- `status`: `ok`、`skipped`、`error` のいずれかです。所属が個数条件を満たさない場合と、コストが有限の非負値でない場合も `error` になります。
- `elapsed_ms`: 実測時間です。SA では `initialization_ms` と `search_ms` に分けた値も出力します。
- `reported_cost`, `recalculated_cost`: ライブラリが返したコストと、所属から long double の精度で再計算したコスト
- `difference_from_best_percent`: 既知の最良コストからの差の割合
- `adjusted_rand_index`: 正解ラベルとの調整ランド指数
- `valid`: 所属が個数条件を満たすかどうか
- `trials`: 時間内に完了した試行の数
- `initial_cost`, `improvement_from_initial_percent`: SA の初期解のコストと、そこからの改善率
- `iterations`, `converged`: K-means の反復回数と収束状態です。SA の行では、初期解を作成した K-means の値を出力します。
- `label_hash`: 同じ所属を再現したかを確認するための値
- `attempts_*`, `valid_*`, `accepted_*`, `improvements_*`, `rebuild_three_*`: SA の近傍ごとの統計

`reported_cost` と `recalculated_cost` が大きく異なる場合は、コストの差分更新か数値範囲に原因があると考えられます。`valid` が 0 の行は比較の対象外とします。

`summarize.py` は、問題と手法の組ごとに次の値を出力します。

- コストと実行時間の最良値、中央値、悪い側の 90 パーセンタイル
- 調整ランド指数
- 近傍ごとの試行速度、有効率、採択率、改善量

最良の 1 回だけでなく、中央値と悪い側の値も確認します。

## 問題ファイル

拡張子は `.tcb` とします。点群、クラスタ数、個数条件、既知の最良コスト、正解ラベルを 1 つのファイルに格納します。

```text
titan_clustering_benchmark_v1
name "sample"
source "example"
points 4
dimension 2
clusters 2
best_known_cost none
ranges 1 4 1 4
reference_labels present 0 0 1 1
data
0 0
1 0
10 0
11 0
```

`ranges` にはクラスタごとの下限と上限を順に記載します。個数自由の場合は全クラスタを `[1,n]` とし、個数固定の場合は下限と上限を同じ値にします。SA は空のクラスタを扱わないため、下限は 1 以上にします。`best_known_cost` と `reference_labels` が不明な場合は `none` とします。正解ラベルは二乗誤差の最適解と一致するとは限らず、ラベルの種類数がクラスタ数と異なっていてもかまいません。

## 公開問題

### SOS-SDP の結果がある小規模問題

[Ground truth clustering is not the optimum clustering](https://github.com/shudianzhao/GroundTruth_VS_OptimalCluster) には、二乗誤差のクラスタリングを SOS-SDP で解いた 13 種類の実データがあります。次のコマンドは固定したコミットを取得し、`データ名 × クラスタ数` ごとに `.tcb` を作成します。公開された所属から二乗誤差を再計算し、`best_known_cost` に設定します。

```bash
python3 titan_cpplib/ahc/clustering/benchmark/prepare_public_data.py \
  download-sos-sdp-reference titan_cpplib/ahc/clustering/benchmark/data
```

取得 URL、コミット、ZIP の SHA-256 は `sos_sdp_reference_source.txt` に保存されます。展開済みの配布物がある場合は、通信せずに変換できます。

```bash
python3 titan_cpplib/ahc/clustering/benchmark/prepare_public_data.py \
  sos-sdp-reference /path/to/GroundTruth_VS_OptimalCluster titan_cpplib/ahc/clustering/benchmark/data
```

配布元のライセンスは GPLv3 です。`best_known_cost` は公開された所属のコストであり、最適性が証明された値としては扱いません。`iono, k=4` では、複数の初期値から実行した Hamerly 法の結果がこの値を約 0.03% 下回りました。`difference_from_best_percent` が負の場合は、所属とコストを再確認したうえで、より良い解として扱います。

### 中規模・大規模問題

[Clustering basic benchmark](https://cs.uef.fi/sipu/datasets/) には次の問題があります。

- S1-S4: 5000 点、15 クラスタ
- A1-A3: 3000〜7500 点、20〜50 クラスタ
- Birch: 100000 点、100 クラスタ
- Unbalance、DIM、G2 など

[Clustering Benchmarks](https://clustering-benchmarks.gagolewski.com/) は、複数の問題集をバージョン付きでまとめています。これらの正解ラベルは比較用の情報であり、二乗誤差の最適解ではありません。

ヘッダのない空白区切りの座標の表は `convert-table` で変換します。

```bash
python3 titan_cpplib/ahc/clustering/benchmark/prepare_public_data.py \
  convert-table s1.txt s1.tcb --name s1 --source "SIPU clustering basic benchmark" \
  --dimension 2 --clusters 15 --labels s1-label.pa --label-base 1
```

### 個数固定の問題

[Cardinality-constrained minimum sum-of-squares clustering](https://link.springer.com/article/10.1007/s10107-023-02021-8) には、個数を固定した 29 個の実データ問題の最適値があります。実装は [cc-sos-sdp](https://github.com/antoniosudoso/cc-sos-sdp) で公開されています。数値表を、`点数 次元数` の行の後に座標を並べた形式にすると、汎用の変換コマンドを使用できます。

```bash
python3 titan_cpplib/ahc/clustering/benchmark/prepare_public_data.py \
  convert input.txt output.tcb --name problem_name --source "cc-sos-sdp benchmark" \
  --clusters 3 --sizes 20,30,50 --best-known 123.456
```

論文の値を転記する場合は、座標の前処理、クラスタ数、個数の順序、コストの定義が同じかを確認します。同じ名前のデータでも、標準化や列の除去によって二乗誤差は変化します。

### 独立した実装との比較

[University of Eastern Finland のクラスタリングソフトウェア](https://cs.uef.fi/ml/software/) には Random Swap などの実装があります。`run_benchmark.cpp` は外部の実装を呼び出さないため、比較する場合は入出力を変換する小さなプログラムを別に用意します。

## 時間制限付き探索の計測

2026 年 11 月 28 日に AMD Ryzen Threadripper 3990X、GCC 12.3.0、`-std=c++20 -O3 -DNDEBUG` で計測しました。各プロセスは CPU 1 コアに固定しました。時間予算には初期化を含めます。時間で打ち切る手法は、同じシードでも試行数が変動します。

### 個数条件別の二乗誤差

変更前のコミット `e0eaed9` に含まれる 32 問を使用しました。各問題で 50 ms を指定し、5 シードの `recalculated_cost` の中央値を取りました。次の表は、問題ごとに `100 × (新 / 旧 − 1)` を求め、さらに問題間の中央値を取った値です。

| 個数条件 | 問題数 | 変更前の比較対象 | `clustering_search` のコスト変化 |
|---|---:|---|---:|
| 固定 | 13 | Hamerly 法、個数補正、SA | −16.77% |
| 上下限 | 7 | Hamerly 法、個数補正、SA | −0.42% |
| 自由 | 12 | e-means の複数回実行 | +0.02% |

個数固定では 13 件中 10 件で改善しました。`elongated_8000_2_160_exact` の二乗誤差は 239,849 から 53,911 に減りました。一方、個数自由の `overlapping_5000_64_16_free` では、変更前の e-means が 626,413、新しい探索が 673,469 でした。実測時間の中央値はそれぞれ 57.6 ms と 50.4 ms です。K-means 系の複数回実行は最後の試行が完了するまで待つため、短い予算ほど実測時間も併せて比較する必要があります。

### e-means の速度と設定

変更前の `e0eaed9` と同じ入力、同じ設定で 9 回ずつ交互に実行した中央値です。点の型は、明記した場合を除き `vector<double>` です。7 条件すべてで既存ベンチマークが出力する所属のハッシュ、反復回数、表示精度でのコストが一致しました。[計測プログラム](../../../../test/ahc/clustering/emeans_speed_benchmark.cpp)

| 点数 | 次元 | クラスタ数 | 変更前 (ms) | 変更後 (ms) |
|---:|---:|---:|---:|---:|
| 200 | 2 | 20 | 0.139 | 0.107 |
| 5,000 | 2 | 500 | 31.64 | 29.56 |
| 10,000 | 2 | 50 | 15.92 | 14.61 |
| 20,000 | 16 | 100 | 62.80 | 56.71 |
| 5,000 | 64 | 20 | 14.60 | 12.36 |
| 30,000 | 2 (`array<double, 2>`) | 30 | 14.74 | 13.81 |
| 30,000 | 3 (`vector<int>`) | 30 | 17.52 | 17.70 |

`emeans_hartigan` は 3 周までの Hartigan 法、`emeans_hierarchical` は階層的な初期化を有効にし、それぞれ時間内に試行を繰り返します。再配置の比較には `emeans_no_revival`、`emeans_count_revival`、`emeans_distance_revival` を使用します。後の 2 つはともに点数の閾値を 0.1 に設定します。

少数の孤立点を含む入力を加え、各 50 ms、10 シードで再配置の規則を比較しました。値は各設定での二乗誤差の中央値です。

| 入力 | 再配置なし | 点数のみ | 点数と距離 |
|---|---:|---:|---:|
| 2 次元、4,000 点、16 組。うち 8 組は離れた位置の 1 点 | 8,794 | 29,364 | 8,789 |
| 8 次元、10,000 点、32 組、外れ値あり | 561,378 | 471,770 | 561,378 |
| 2 次元、5,000 点、500 組の一様分布 | 1,259,576 | 1,306,291 | 1,301,389 |

50 ms 指定の一様分布 (5,000 点、500 組) では、Hartigan 法を 3 周追加すると二乗誤差の中央値が 1,256,958 から 1,225,936 に減りました。実測時間も 51.3 ms から 85.5 ms に増えました。階層的な初期化は同じ条件で 1,303,040、58.2 ms でした。どちらも利用側で選択する設定です。

2 次元の孤立点を保持する条件では、再配置を無効にする設定と距離を考慮する設定が同程度でした。8 次元の外れ値を含む条件では点数のみによる再配置の方が良く、従来の次元別の既定値を維持しました。

### 候補辺を限定した割当

`clustering_sparse` は各点の近い 4 中心と現在の所属先を候補にします。`clustering_sparse_exact` は候補外も調べ、固定中心に対する整数コストの最適性を確認します。`clustering_dense` は同じ初期解から全辺を使用します。`overlapping_2000_4_10_exact` で反復上限を 2 とした場合、初期二乗誤差は 18,051.86 でした。候補限定版は 15,790.73、厳密版と全辺版はいずれも 15,791.18 でした。固定中心への割当後に平均も動かすため、次の反復で使う中心は手法により異なります。

### AHC045 の道路長

公式生成器形式の入力 0030〜0059、シード 23、各 50 ms で比較しました。クエリは使用せず、各長方形の中点でグループを決め、各グループに推定距離で最小全域木を張りました。全道路を決定した後で真の座標を読み、辺ごとに距離の小数部を切り捨てて総延長を計算しました。[ベンチマーク](ahc045_roads.cpp)・[AHC045 問題文](https://atcoder.jp/contests/ahc045/tasks/ahc045_a?lang=ja)

Hamerly 法、点数補正、SA の組合せに対する道路長の変化は、問題別の比の中央値で、`clustering_search` が +2.01%、SA の後に推定道路長を近傍交換で改善する方法が +0.23% でした。後者は 30 件中 13 件で道路長が減り、1 件で同値でした。二乗誤差と、座標に不確実性のある道路長では、手法の順位が異なりました。

```bash
g++ -std=c++20 -O3 -DNDEBUG -I. titan_cpplib/ahc/clustering/benchmark/ahc045_roads.cpp -o /tmp/ahc045_roads
/tmp/ahc045_roads 50 23 /path/to/ahc045/in/{0030..0059}.txt
```

## 二分割と全域木の計測

今回の基準は、前節の整備を終えた時点の `clustering_search` と `ahc045_roads` です。AMD Ryzen Threadripper 3990X の 1 コアに固定し、同じ GCC 12.3.0、`-std=c++20 -O3 -DNDEBUG` で変更前後を比較しました。

### 二乗誤差

人工問題 33 件を各 7 シード、10・50・200 ms で計測しました。さらに、入力生成シードに 100,000 を加えて点群を生成し直し、同じ 33 条件を各 7 シード、50 ms で計測しました。生成器の第 2 引数にシードの加算値を指定できます。所属から再計算した二乗誤差で比較し、全試行で個数条件を確認しました。

次は生成シードを変更した入力での、50 ms・7 シードの中央値です。

| 入力 | 条件 | 変更前 | 変更後 | 変化 |
|---|---|---:|---:|---:|
| 重なりが大きい 5,000 点、64 次元、16 組 | 自由 | 674,244 | 626,829 | −7.03% |
| 重なりが大きい 50,000 点、8 次元、32 組 | 自由 | 841,026 | 786,398 | −6.50% |
| 孤立した小さな組を含む 4,000 点、2 次元、16 組 | 自由 | 8,608 | 7,856 | −8.73% |
| 大きさが偏った 6,000 点、8 次元、60 組 | 固定 | 118,821 | 113,483 | −4.49% |
| 外れ値を含む 10,000 点、8 次元、32 組 | 自由 | 478,205 | 480,447 | +0.47% |

各入力で求めた変化率の中央値は、点数自由 13 件で 0.00%、固定 13 件で −0.16%、上下限付き 7 件で 0.00% でした。`bisection` は二分割で初期解を 1 回作る比較用の手法、`clustering_search` は時間内の改善を含む手法です。

空クラスタの補正は、2 次元の 16,000 点 (点 `i` の座標は `(i % 4, i % 11)`) と、原点に重ねた 512 個の初期中心でも計測しました。`emeans_from_centers` を 1 バッチ・1 周、最後の Hamerly 法なしで 15 回ずつ交互に実行した中央値は 14.37 ms から 7.68 ms に短縮され、所属のハッシュと出力コストは一致しました。

### AHC045 の全域木

調整に使用していない入力 0120〜0179 の 60 件、シード 23、時間予算 50 ms で比較しました。基準は変更前の `roads` (SA と、長方形の中点で求めた全域木長による 2 点交換) です。クエリは使用しません。道路をすべて決定した後、指定サイズと、各組が木になっていることを確認し、真の座標から総延長を計算しました。変化率は各入力で求めた比の中央値です。

| 手法 | 辺重み | 道路長の変化 | 短縮／同値／悪化 | 実測時間の中央値 |
|---|---|---:|---:|---:|
| `forest` | 従来と同じ中点間距離 | −3.05% | 56／2／2 | 32.08 ms |
| `forest_rect` | 中点間距離と長方形内の座標分散 | −11.94% | 60／0／0 | 32.70 ms |

`forest_rect` は、各点の各座標が与えられた整数区間で独立な一様分布に従うと仮定します。区間の両端の差を `w` とすると、分散は `w(w+2)/12` です。2 点間の辺重みには、中点間の二乗距離に両点の各軸の分散を加え、平方根を取った値を使用します。この値は仮定した分布での二乗距離の期待値の平方根です。ライブラリ側は辺重みの定義に依存しません。時間内に改善候補を調べ終えれば、その時点で終了します。[比較用の C++ 実装](ahc045_roads.cpp)

## 反復呼び出しを計測する

1 回のクラスタリングに割り当てた時間と、解全体に使える時間は別に指定できます。`inner_loop_benchmark.cpp` は、現在の解から近い組を選び、まとめて再分割して SSE が下がった場合に採択します。出力には期限内に完了した回数、採択回数、最終 SSE、1 回の所要時間の 50・95・99 パーセンタイル、プロセス CPU 時間が含まれます。

```bash
g++ -std=c++20 -O3 -DNDEBUG -I. titan_cpplib/ahc/clustering/benchmark/inner_loop_benchmark.cpp -o /tmp/clustering-inner
/tmp/clustering-inner warm 2000 0.1 8 23 input.tcb
/tmp/clustering-inner pair-32 2000 1 2 23 input.tcb
/tmp/clustering-inner merge-32 2000 0.1 2 23 input.tcb
/tmp/clustering-inner window 2000 0.1 8 23 input.tcb
/tmp/clustering-inner warm 2000 0.25 4 23 --ahc045 in/0000.txt
```

引数は順に、手法、全体の時間（ms）、1 呼び出しの上限（ms）、選ぶ組数、シード、入力です。`warm` は現所属から改善し、`cold` はその部分問題の初期所属を作り直します。`pair-32` は 2 組を選び、最大 32 方向の射影を調べます。`merge-32` はサイズに余裕があれば、12 回に 1 回の確率で近い 2 組の併合と別の組の分割も試します。`window` は任意の組数の部分問題を同じ `ClusteringRefiner` 上で解き、所属・中心を引き継ぎます。`cache_hits` は変更のない組の結果を再利用した回数です。AHC045 の場合は道路を作る時間も全体の予算に含めます。真の座標を使うのは完成した道路を採点するときだけです。

固定中心で費用が変わる用途は `assignment_updates_benchmark.cpp` で比較できます。ACL は独立な最小費用流との比較に使用します。ライブラリ本体の整数割当は ACL に依存しません。

```bash
g++ -std=c++20 -O3 -DNDEBUG -I. -I"$ACL" titan_cpplib/ahc/clustering/benchmark/assignment_updates_benchmark.cpp -o /tmp/clustering-updates
/tmp/clustering-updates dynamic row 1024 64 0 1000 2000 2147483646 23
/tmp/clustering-updates warm row 1024 64 0 1000 2000 2147483646 23
/tmp/clustering-updates dynamic columns 1024 64 0 1000 2000 2147483646 23 4
```

`ACL` は `atcoder/mincostflow` を含むディレクトリです。引数は手法、更新の種類、点数、組数、点数制約（0 は固定、1 は上下限、2 は各組に 0 点から全点までを許可）、費用の乱数幅、時間（ms）、更新回数の上限、シード、同時に変更する組数です。`cold` は全費用から構築し直し、`warm` は所属と価格を引き継いで全費用を渡します。`dynamic` は変更箇所を指定します。`separate` は複数列を 1 列ずつ反映します。`prefix` 行には同じ更新回数での最適値と、それまでの最適値列のハッシュを出力します。

| C++ ファイル | 計測する操作 |
|---|---|
| [移動の差分](move_benchmark.cpp) | 指定した移動・交換・3 点循環の評価と採択 |
| [代表点の交換](medoid_updates_benchmark.cpp) | AHC036 の道路グラフの最短距離で、指定した代表点または最良の交換相手を評価。全点対距離の準備も時間に含む |
| [全域木の更新](forest_updates_benchmark.cpp) | 各頂点の削除、削除した場所への別の点の追加 |
| [固定点群の索引](point_index_benchmark.cpp) | 中心を 1 個ずつ入れ替える場合の SSE・所属と、シードを変える K-means++ 初期化 |
| [平面の 2 分割](planar_benchmark.cpp) | 指定点数の厳密解、時間を区切った解、整数格子と元の 2 進浮動小数での比較 |

### 1 個の中心を動かす場合

`center_updates_benchmark.cpp` は、同じ点群・初期中心・乱数列に対して、候補の評価、採択、所属の取得を 2 秒の中で繰り返します。

```bash
g++ -std=c++20 -O3 -DNDEBUG -I. titan_cpplib/ahc/clustering/benchmark/center_updates_benchmark.cpp -o /tmp/center-updates
/tmp/center-updates state 800 250 8 1 midpoint 2000 23 input.tcb
/tmp/center-updates index 800 250 8 1 midpoint 2000 23 input.tcb
/tmp/center-updates best-state 800 32 8 1 lattice 2000 23 input.tcb
/tmp/center-updates best-scan 800 32 8 1 lattice 2000 23 input.tcb
```

引数は順に手法、使用点数の上限、中心数、何回に 1 回採択するか、所属も取得するか、候補座標の作り方、全体の時間（ms）、シード、入力です。`state` は `EuclideanCenterState`、`stream` は距離表を保存しない設定、`index` は点群の k-d 木から毎回 SSE を求める方法です。`best-state` は `prepare_best` で外す中心を選び、`best-scan` は同じ状態で `prepare` を全中心に試します。`best-index` は全候補を k-d 木で個別に評価します。`point` は入力点、`midpoint` は 2 入力点の中点、`lattice` は各座標を 1/8 刻みに丸めた入力での中点を候補にします。`prefix` 行には完了回数が 2 のべきに達した時点での SSE、候補のコストの累計、選んだ中心と所属のハッシュを出力します。入力ファイルの直前に `--weighted` を指定すると、各点に 0 から 32 の整数の重みを付けて同じ計測を行います。
