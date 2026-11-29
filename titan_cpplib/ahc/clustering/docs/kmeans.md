# K-means

## ファイル

- `kmeans.cpp`: Lloyd 法、K-means++、複数の初期値による試行を実装しています。
- `kmeans_hamerly.cpp`: Hamerly 法で距離計算を省略する版です。`kmeans.cpp` を読み込みます。
- `kmeans_balanced.cpp`: 各クラスタの点数制約を整数コストのオークション法で扱います。`kmeans.cpp`、`cluster_size_range.cpp`、`clustering_auction.cpp` を読み込みます。

3 つとも、点と中心の型、コスト関数、中心の計算方法を利用側が渡す汎用的な実装です。数値座標の二乗誤差だけを扱う場合は [e-means](emeans.md) も候補になります。

## 公開関数

```cpp
kmeans(points, k, cost, center_of, options)
kmeans_from_centers(points, initial_centers, cost, center_of, max_iterations)
kmeans_best_of(points, k, trials, cost, center_of, options)

kmeans_hamerly(points, k, cost, metric, center_of, options)
kmeans_hamerly_from_centers(points, initial_centers, cost, metric, center_of, max_iterations)
kmeans_hamerly_best_of(points, k, trials, cost, metric, center_of, options)

kmeans_balanced(points, ranges, cost, flow_cost, center_of, options)
kmeans_balanced_from_centers(points, initial_centers, ranges, cost, flow_cost, center_of, max_iterations)
kmeans_balanced_best_of(points, ranges, trials, cost, flow_cost, center_of, options)

kmeans_balanced_exact(points, sizes, cost, flow_cost, center_of, options)
kmeans_balanced_exact_from_centers(points, initial_centers, sizes, cost, flow_cost, center_of, max_iterations)
kmeans_balanced_exact_best_of(points, sizes, trials, cost, flow_cost, center_of, options)
```

- 接尾辞なし: K-means++ で初期中心を選択してから反復します。
- `_from_centers`: 渡した初期中心から反復します。
- `_best_of`: シード `seed, seed+1, ..., seed+trials-1` で接尾辞なしの版を実行し、`total_cost` が最小の結果を返します。コストが同じ場合は先に実行した試行の結果を返します。

## 設定と結果

```cpp
struct KMeansOptions {
    int max_iterations = 100;
    uint32_t seed = 0;
};
```

通常版と Hamerly 版は `KMeansResult` を返し、個数制約付き版は `KMeansBalancedResult` を返します。

```cpp
result.labels;          // 各点のクラスタ番号
result.centers;         // 各クラスタの中心
result.cluster_sizes;   // 各クラスタの点の個数
result.total_cost;      // cost の合計
result.iterations;      // 中心を更新した回数
result.converged;       // 返す状態が不動点なら true
result.total_flow_cost; // flow_cost の合計 / 個数制約付き版のみ
```

反復回数の上限に達した場合、返す中心は返す所属から計算した値ですが、所属はその中心に対して全点を割り当て直した結果とは限りません。このとき `converged == false` となります。

## 渡す関数

`cost(point, center)` は最小化の対象となる 0 以上の有限値を返します。戻り値の型は 0 からの構築、加算、大小比較、`long double` への変換に対応している必要があります。標準的な K-means では二乗ユークリッド距離を使用します。K-means++ で初期中心をランダムに選択するときも、この値をそのまま重みとして使用し、再度二乗しません。

`center_of(points, members)` は空でないクラスタに属する点から、そのクラスタの中心を返します。

```cpp
Center center_of(const vector<Point>& points, span<const int> members);
```

`Point` と `Center` は別の型でも構いません。`center_of` は同じ入力に対して同じ中心を返し、クラスタ内の `cost` の合計を増やさない必要があります。1 点だけから計算した中心では、その点の `cost` が 0 になることも前提とします。

重み付き K-means は、`cost` に点の重みを掛け、`center_of` で重み付き平均を返すことで実現できます。K-medians は、距離の絶対値和を `cost` とし、`center_of` で各座標の中央値を返すことで実現できます。

## 通常版

```cpp
#include <bits/stdc++.h>
#include "titan_cpplib/ahc/clustering/kmeans.cpp"
using namespace std;
using Point = pair<double, double>;

double cost(const Point& a, const Point& b) {
    double dx = a.first - b.first;
    double dy = a.second - b.second;
    return dx * dx + dy * dy;
}

Point center_of(const vector<Point>& points, span<const int> members) {
    Point center{};
    for (int i : members) {
        center.first += points[i].first;
        center.second += points[i].second;
    }
    center.first /= members.size();
    center.second /= members.size();
    return center;
}

vector<Point> points = {{0, 0}, {1, 0}, {10, 0}, {11, 0}};
auto result = titan23::kmeans(points, 2, cost, center_of, {.max_iterations = 100, .seed = 23});

vector<Point> initial_centers = {{0, 0}, {10, 0}};
auto from_centers = titan23::kmeans_from_centers(points, initial_centers, cost, center_of, 100);

auto best = titan23::kmeans_best_of(points, 2, 8, cost, center_of, {.max_iterations = 100, .seed = 23});
```

各反復では、全点を `cost` が最小の中心に割り当て、各クラスタの中心を `center_of` で計算し直します。所属が変化しなくなった時点で終了します。コストが同じ中心が複数ある場合、初回は番号が小さい中心を選択し、以降は現在の所属先もコストが最小であれば所属を維持します。

割り当ての後に空のクラスタが生じた場合は、2 点以上を含むクラスタの点のうち現在のコストが最大の点を移動して、空のクラスタを埋めます。コストが等しい場合は番号が小さい点を優先します。空の組が多い場合は各組に最後まで残る点を 1 個ずつ除外し、残りから移動対象を一括で選びます。

## Hamerly 法

```cpp
#include "titan_cpplib/ahc/clustering/kmeans_hamerly.cpp"

double metric(const Point& a, const Point& b) {
    return hypot(a.first - b.first, a.second - b.second);
}

auto result = titan23::kmeans_hamerly(points, 2, cost, metric, center_of, {.max_iterations = 100, .seed = 23});
```

各点について、所属する中心までの距離の上界と、2 番目に近い中心までの距離の下界を保持します。中心の移動量で上界と下界を更新します。上界が、下界と「所属する中心から最も近い別の中心までの距離の半分」の大きい方以下であれば、その点の距離計算を省略します。通常版と同じ所属、中心、反復回数を返すため、解の質は通常版と同じです。

`metric` は点と中心の組、中心同士の組の両方を引数として受け取る必要があります。また、値が有限かつ非負で、対称性と三角不等式を満たす必要があります。中心までの近さを `metric` で比較した結果は、大小と等しさのどちらについても `cost` で比較した結果と一致しなければなりません。標準的な例は、`cost` が二乗ユークリッド距離、`metric` がユークリッド距離の組み合わせです。二乗距離を `metric` に渡してはいけません。整数の距離は、内部で浮動小数点型に変換した後も比較結果が変化しない範囲に収める必要があります。

## 個数制約付き版

```cpp
#include "titan_cpplib/ahc/clustering/kmeans_balanced.cpp"

long long flow_cost(const Point& a, const Point& b) {
    return llround(cost(a, b) * 1000000);
}

vector<titan23::ClusterSizeRange> ranges = {{1, 3}, {1, 3}};
auto result = titan23::kmeans_balanced(points, ranges, cost, flow_cost, center_of, {.max_iterations = 30, .seed = 23});

vector<int> sizes = {2, 2};
auto exact = titan23::kmeans_balanced_exact(points, sizes, cost, flow_cost, center_of, {.max_iterations = 30, .seed = 23});
```

中心を固定し、個数の条件を満たす所属のうち `flow_cost` の合計が最小のものをオークション法で求めます。その後に中心を更新し、これを繰り返します。固定した中心に対しては最適な所属を厳密に求めますが、中心の更新まで含めた全体の最適解は保証しません。`flow_cost` が `cost` を丸めた値の場合、所属の最適性は丸めた後のコストについて成り立ちます。

`cost` と `flow_cost` の大小関係が一致しない場合はコストが単調に減少するとは限らないため、途中で得た状態のうち `total_cost` が最小のものを返します。

各範囲が `0 <= lower <= upper` を満たし、点の個数が下限の合計以上かつ上限の合計以下である必要があります。下限が 0 のクラスタは空でも構いません。空のクラスタの中心は前回の値を維持し、整数コストを最小化した所属は変更しません。

`flow_cost` は 0 以上の値を `long long` 以下の幅の符号付き整数型で返します。返す割当のコストの総和が `long long` に収まる必要があります。浮動小数点数からの丸め方は問題ごとに異なるため、ライブラリ内では変換しません。

## 計算量

点の個数を `n`、クラスタ数を `k`、中心の更新回数を `I`、複数の初期値での試行回数を `r` とします。Hamerly 法については、反復 `i` で全中心との距離を計算し直す点の個数を `q_i`、空のクラスタの個数を `e_i` とします。`cost`、`metric`、1 点あたりの中心計算は定数時間とみなします。

| 処理 | 時間 | 追加メモリ |
|---|---:|---:|
| K-means++ | `O(nk)` | `O(n+k)` |
| Lloyd 法 | `O(Ink)` | `O(n+k)` |
| Hamerly 法 | `O(nk + Σ(k²+n+q_i k+e_i log(e_i+1)))` | `O(n+k)` |
| 個数制約付き版 | 各反復で行列構築 `O(nk)` と入札。1 入札に `O(k+log n)` | `O(nk+n+k)` |
| 複数の初期値 | 各方式の時間の `r` 倍 | 各方式と同じ |

表の空クラスタの補正には `nth_element` の平均計算量を使用しています。Hamerly 法では `0 <= q_i <= n`、`0 <= e_i < k` です。最悪計算量の単純な上界は `O(nk+I(k²+nk))` ですが、クラスタが分離している場合は `q_i` が小さくなりやすく、多くの距離計算を省略できます。

個数制約付き版の入札回数は点群と整数コストに依存します。固定中心に対する最適性と数値範囲は [整数コストの割当](auction_assignment.md) に記載しています。

中心の計算自体に時間がかかる場合は、その計算量を反復の回数分加えます。

## 入力条件

- 初期中心を自動的に選択する場合は、`points` が空でなく、`1 <= k <= n` である必要があります。
- 初期中心を指定する通常版と Hamerly 版でも、`1 <= k <= n` が必要です。
- 初期中心を指定する個数制約付き版では、範囲が実現可能であれば `k > n` も許容します。
- `max_iterations >= 1` が必要です。複数の初期値で実行する場合は `trials >= 1` も必要です。
- 点数とクラスタ数はそれぞれ `int` に収まる必要があります。
- コスト、距離、中心計算の各関数は、同じ入力に対して同じ結果を返し、点と中心を変更しない必要があります。
- `cost` の各値と全点分の合計は、戻り値の型で有限かつ非負であり、桁あふれしない必要があります。

## 座標が固定された点群で何度も計算する場合

`EuclideanPointIndex index(points)` は座標をコピーして k-d 木を作る。`index.kmeans_pp_indices(k,seed)` は K-means++ で選んだ元の点番号を、`index.kmeans_pp_centers(k,seed)` はその座標を返す。任意の中心列に対する二乗誤差の和だけなら `index.assignment_cost(centers)`、各点の所属も必要なら `index.assign(centers,labels)` を使用する。所属は入力順で、同距離なら小さい中心番号を選ぶ。[実装](../euclidean_point_index.cpp)・[中心を繰り返し変更する例](../benchmark/point_index_benchmark.cpp)

初期中心を 1 個追加したときは、各部分木の境界箱と、各点から既出の最近中心までの二乗距離の最大値を比較する。箱までの距離だけですでにその最大値を超えていれば、部分木の点の重みは変わらない。各節には重みの和も保持し、左・右の部分木の和に比例して進むことで D² サンプリングを行う。点を空間順に並べて抽選するため、通常の `kmeans_pp_centers` と同じシードで選ぶ点番号は異なり得る。

中心列を評価するときは、ある中心が別の中心より箱内の全点で遠ければ、その中心を候補から外す。二乗距離の差は点の座標の一次関数なので、箱の中心での差と、各軸で動ける幅から判定できる。残りの中心が 1 個なら、節内の平均からの二乗誤差に「点数 × 節の平均から中心までの二乗距離」を足せばよい。誤差の和だけを求める場合は、その節の点を個別に参照する必要がない。葉に複数の候補が残れば SIMD で距離を比較する。計算量は点と中心の分布に左右される。[Pelleg・Moore による幾何学的な候補除外](https://www.cs.cmu.edu/~dpelleg/download/kmeans.pdf)

### 中心を 1 個ずつ動かす探索

`EuclideanCenterState state(points,centers)` は各点の最近・次近中心と二乗距離を保持する。`state.prepare(c,next)` は中心 `c` を任意の座標 `next` に置いたときの SSE の増分を返す。外す中心も選びたいときは `state.prepare_best(next)` を使う。戻り値は中心番号と増分の組である。採択には `advance()`、棄却には `rollback()` を使う。次の候補を直接 `prepare` に渡すこともできる。採択が決まっている移動には `set_center(c,next)` が使え、更新後の SSE が返る。[実装](../euclidean_center_state.cpp)・[探索ループの例](../benchmark/center_updates_benchmark.cpp)

最近・次近の二乗距離を `aᵢ,bᵢ`、新しい中心までの二乗距離を `zᵢ` とする。最近中心を残す点の新コストは `min(zᵢ,aᵢ)`、最近中心を外す点では `min(zᵢ,bᵢ)` となる。この 2 項の差を元の最近中心ごとに合計すれば、新座標への距離を 1 回ずつ調べるだけで、外す中心を全候補から選べる。合計が同じなら最小の中心番号を返す。旧中心が上位 2 個の外にあった点は、それまでの 2 個と新中心を比べれば順位が決まる。旧中心が上位 2 個に入り、新中心が以前の 2 位より後ろに下がった点では、以前の 3 位が浮上する可能性がある。このときだけ全中心を再度比較する。同距離なら中心番号が小さい方を選ぶ。組が空になる移動も扱える。この集計は FastPAM の交換費用の分解を、任意の座標の中心に適用したもの。[FastPAM の原論文](https://arxiv.org/abs/1810.05691)

`n` 点、`k` 中心、`d` 次元で、初期構築は `O(nkd)`。通常の候補評価は中心を指定すれば `O(nd)`、全交換先から選ぶと `O(nd+k)`。距離表が第 3 引数のバイト数（既定 4 MiB）に収まれば、次近の再探索は行当たり `O(k)`、保存予算が 0 の場合は `O(kd)` である。点や中心を広い指数範囲で与えた場合は `long double` で距離を求める。途中で初めて広い型が必要になったときは、既に保存してある距離の型を 1 回変換する。所属は `labels()`、採択済みの中心は `centers()` から参照できる。

通常の精度で計算する範囲は、0 を除く座標の絶対値が `2^-450` 以上 `2^450` 以下のときである。倍精度で異なる 2 座標の差を二乗してもこの範囲ではアンダーフローせず、点数と次元が `int` に収まれば重みなしの SSE の上限も倍精度に収まる。新しい中心だけにこの範囲を超える座標が現れたときは、採択済みの距離と順位を引き継いで広い型に切り替える。

地点によって需要量が違う場合は `EuclideanCenterState state(points,centers,weights)` に有限・非負の重みを渡す。各点の寄与をその重み倍した総和と差分が返る。重み 0 の点も所属を取得できる。距離表の保存予算はこの形式では第 4 引数に指定する。

### 個数制約付き Lloyd 反復で中心が一部だけ変わる場合

反復上限が 12 以上、組数が 8 以上、平均点数が 1 組当たり 32 以上で、費用表が 400 万要素以下なら、`kmeans_balanced` は中心の移動を列の変更として一括処理する。所属する点に変化がなかった組は、中心と割当費用を再利用する。固定中心に対する各回の整数割当は最適である。同じ整数コストの所属が複数ある場合は選ばれる所属が異なり、その後の平均更新の結果にも差が出る。[費用を変更する割当](auction_assignment.md#複数の中心を同時に動かす場合)
