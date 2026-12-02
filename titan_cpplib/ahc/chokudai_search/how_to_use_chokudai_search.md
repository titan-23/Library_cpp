# Chokudai Search の使用方法

Chokudai Search は未展開の候補を世代ごとのキューに保存し、世代番号の小さい順に各キューを巡回します。同じ世代ではスコアの小さい候補から展開します。各巡回で選ばれなかった候補もキューに残るため、後の巡回で展開できます。[巡回と枝刈りの図解 (HTML スライド)](slides/html/index.html)

問題ごとに定義する `Action` と `State`、探索設定 `BeamParam`、戻り値 `BeamResult` は既存のビームサーチと共通です。探索中は 1 個の `State` を保持し、`rollback` と `apply_op` で現在の候補から次の候補へ移動します。

## 実装の選択

| | 毎世代型 | ターン指定型 |
|---|---|---|
| インクルードするファイル | `titan_cpplib/ahc/chokudai_search/chokudai_search.cpp` | `titan_cpplib/ahc/chokudai_search/chokudai_search_turn.cpp` |
| 探索クラス | `flying_squirrel::ChokudaiSearch` | `flying_squirrel::ChokudaiSearchTurn` |
| 別名 | `ChokudaiSearchWithTree` | `ChokudaiSearchWithTreeTurn` |
| 1 回の操作で到達する世代 | 現在の世代 + 1 | `Action::target_turn` |
| 対応するビームサーチの `State` | `beam_search.cpp` 用 | `beam_search_turn.cpp` 用 |

両方の実装を同じ C++20 のプログラムで使用できます。探索クラスとその別名には共通のテンプレート引数を指定します。

```cpp
template<typename ScoreType, typename HashType, class Action, class State,
         ScoreType INF, bool record_history = false>
```

問題固有の `Action` と `State` の実装例は、毎世代型が `chokudai_search_state.cpp`、ターン指定型が `chokudai_search_state_turn.cpp` です。共通の探索処理は `chokudai_search_base.cpp`、追加の設定は `chokudai_param.cpp` にあります。表の探索クラスをインクルードすると `BeamParam` と `ChokudaiParam`、`BeamResult` も使用できます。

## 最小の呼び出し例

既存の毎世代型ビームサーチで定義した型 `ScoreType`, `HashType`, `Action`, `State` と定数 `INF` を使用できます。

```cpp
#include "titan_cpplib/ahc/chokudai_search/chokudai_search.cpp"

using Search = flying_squirrel::ChokudaiSearch<
    ScoreType, HashType, Action, State, INF>;

// 最大世代を 100 に設定する
// 1 巡回につき各世代から親を最大 1 個展開する
// 制限時間を 1,900 ms に設定する
flying_squirrel::BeamParam param(100, 1, 1900.0);
Search search;
auto result = search.search(param);

for (const Action &action : result.actions) {
    // 根から順に操作を出力する
}
if (result.final_state) {
    // result.actions を適用した最終状態を参照する
}
```

ターン指定型ではインクルードするファイルと探索クラスを変更します。

```cpp
#include "titan_cpplib/ahc/chokudai_search/chokudai_search_turn.cpp"

using Search = flying_squirrel::ChokudaiSearchTurn<
    ScoreType, HashType, Action, State, INF>;
```

`State` のインターフェースは `beam_search_turn.cpp` と共通です。世代 0 から世代 3 を経由して世代 7 に到達する経路の操作数は 2 です。

## 設定と巡回

`BeamParam(max_turn, beam_width, time_limit_ms)` で最大世代・展開幅・制限時間を指定します。

| 設定 | Chokudai Search での意味 |
|---|---|
| `max_turn` | 到達できる最大の世代番号。正の値を指定する。毎世代型では最大操作数に等しい |
| `beam_width` | 1 巡回につき各世代で展開する親の数の上限。正の値を指定する |
| `time_limit` | 探索開始からの制限時間 [ms]。負の値は無制限 |
| `is_adjusting` | 使用しない。各巡回の展開幅は `beam_width` で固定 |
| `clear_hash_every_turn`, `hash_window_turns`, `seen_hash_capacity_hint` | 使用しない。ハッシュ値ごとの最良スコアは世代別に探索終了まで保持する |

最初の巡回では根から展開します。巡回中に生成した子も、その到達世代を訪れた時点で展開の対象になります。同点では先にキューに登録した候補を優先します。完成解と最大世代に到達した候補は評価した時点で経路を比較し、それ以上展開しません。

`BeamParam` を継承する `ChokudaiParam` では巡回数の上限 `max_sweeps` も指定できます。

```cpp
flying_squirrel::ChokudaiParam param(100, 1, -1);
param.max_sweeps = 20;  // 巡回数の上限を 20 に設定する
auto result = search.search(param);
```

`max_sweeps` の既定値は `-1` (無制限) です。`0` なら根を展開する前に終了し、`-1` 未満は不正な設定です。制限時間と巡回数の上限を併用した場合は、どちらかの上限に達した時点で停止します。両方とも無制限なら未展開の候補がなくなるまで探索します。

巡回数や候補数を制限する場合は `ChokudaiParam` 型のまま `search` に渡します。`BeamParam` にコピーするか `BeamParam&` として渡すと、`BeamParam` 用の関数が呼ばれ、追加の 3 項目は適用されません。

巡回数に上限があり、親ごとの候補数制限と履歴記録がともに無効な場合は、残りの巡回で展開されないと判定できた途中候補を保存しません。たとえば、ある世代であと 4 件しか展開できず、新しい候補と同点以上の順位に異なるハッシュ値の候補が 4 件あれば、その 4 件が先に展開の対象になります。同じハッシュ値の候補を更新するにはスコアの改善が必要なので、新しい候補の順位が更新によって繰り上がることもありません。判定は `try_op` の後に行います。完成解と最大世代に到達した候補は常に評価し、`record_history = true` の場合は未展開の候補も履歴に記録します。

### 親ごとの上限と世代ごとの上限

| 設定 | 制限する件数 |
|---|---|
| `max_children_per_expand = K` | 1 回の展開で親から各世代のキューへ渡す途中候補の総数 |
| `max_pending_per_turn = M` | 複数の親や巡回を通じて同じ世代で同時に保留する途中候補の数 |

どちらも既定値は `0` (無制限) です。片方だけでも両方でも指定できます。件数を制限すると除外した候補から先の経路が探索されず、最終スコアが変化することがあります。

```cpp
flying_squirrel::ChokudaiParam param(600, 2, 300.0);
param.max_children_per_expand = 8;
param.max_pending_per_turn = 64;
auto result = search.search(param);
```

この設定では各巡回で世代ごとに最大 2 個の親を展開します。途中候補を選ぶ手順は次のとおりです。

1. 親から可能な操作を評価します。到達世代のキューが満杯で保留中の最大スコア以上の候補や、同じ世代・同じハッシュ値の最良スコアを改善しない候補は除外します。
2. 同じ親の子を到達世代とハッシュ値の組でまとめ、各組でスコアが最小の子を残します。その中からスコア順に最大 8 件を選び、元の列挙順に各世代のキューへ渡します。同点では先に列挙した子を優先します。ターン指定型でも 8 件の上限は全到達世代の合計に適用します。
3. 各世代のキューは最大 64 件を保留します。同じハッシュ値の候補がキューにあれば、より小さいスコアの候補に置き換えます。満杯のキューに別の候補を追加するには、保留中の最大スコアより小さいことが条件です。その場合は順位が最も低い 1 件を除外します。

保留中の候補を展開するとキューの件数が減り、次の候補を追加できます。キューから除外した後も、その世代で採用したハッシュ値ごとの最良スコアは保持します。完成解 (`finished = true`) と最大世代の候補には K, M の上限を適用せず、それぞれの種類で最良の経路を記録します。

## State のインターフェース

両方の型で次の 3 関数を実装します。

```cpp
void init();
void apply_op(const Action &action);
void rollback(const Action &action);
```

探索開始時に `init` を 1 回呼び出します。`try_op` は `State` を変更せずに操作後の状態を評価し、適用と取り消しに必要な情報を `Action` に記録します。`apply_op` は操作を適用し、`rollback` はその操作で生じた変更を取り消します。

### 毎世代型

```cpp
template<class Submit>
void enumerate_actions(int turn, const Action &last_action,
                       Submit &&submit) const {
    // turn == 0 は根を表すため last_action を参照しない
    Action action;
    // 合法な操作ごとに action を設定して submit(action) を呼び出す
    // submit.threshold() は INF を返す
}

tuple<ScoreType, HashType, bool>
try_op(Action &action, ScoreType threshold) const;
```

操作を列挙する関数には、ベクターを受け取る形式 `enumerate_actions(vector<Action>& actions, int turn, const Action& last_action, ScoreType threshold)` も使用できます。両形式を実装した場合は `submit` を受け取る形式を使用します。

### ターン指定型

```cpp
struct Action {
    int target_turn = -1;
    // 操作とロールバックに必要な情報
};

template<class Submit>
void enumerate_actions(const Action &last_action, Submit &&submit) const {
    // last_action.target_turn == -1 なら初期状態
    // 合法な操作ごとに submit(action) を呼び出す
    // submit.threshold(target_turn) は INF を返す
}

tuple<ScoreType, HashType, bool>
try_op(Action &action, const vector<ScoreType> &thresholds) const;
```

`try_op` で操作の到達世代を `action.target_turn` に設定します。採用する候補は `現在の世代 < action.target_turn <= max_turn` を満たす必要があります。同じ親から異なる世代に到達する操作も列挙できます。`thresholds` の要素数は `max_turn + 1` です。`thresholds[action.target_turn]` を参照する前に添字が範囲内にあることを確認してください。

### スコア・閾値・重複除去

`try_op` は操作後のスコア、ハッシュ値、完成解かどうかをこの順に返します。スコアが `INF` 以上の候補は採用しません。

`submit.threshold()` と `submit.threshold(target_turn)` の戻り値、ならびに `try_op` に渡す閾値はいずれも `INF` です。完成解かどうかは `try_op` の戻り値で判定するため、親ごと・世代ごとの件数制限は評価後の途中候補に適用します。

途中候補は到達世代とハッシュ値の組で識別します。初めて採用した組について最良スコアを記録し、以降はスコアがそれより小さい場合だけ更新します。展開済みでも、より小さいスコアで同じ状態に到達した場合は再び展開の対象になります。ハッシュ値にはその世代以降の遷移と評価に必要な状態を反映してください。

`finished = true` は完成解を表します。完成解を得た後も探索を続け、より小さいスコアの完成解が見つかった時点で記録を更新します。完成解と最大世代の候補は種類別にスコアを比較するため、途中候補とハッシュ値が一致しても評価の対象になります。遷移先のない未完成状態では `finished = false` とし、操作を列挙する際に `submit` を呼び出しません。

## 戻り値と停止理由

戻り値は既存のビームサーチと共通の `BeamResult<ScoreType, Action, State>` です。次の優先順位で候補を選び、根からその候補までの経路を返します。

1. 完成解のうちスコアが最小の候補
2. 完成解がなければ、最大世代に到達した候補のうちスコアが最小の候補
3. どちらもなければ、採用した途中候補の到達世代が最も大きく、その世代でスコアが最小の候補

| フィールド | 意味 |
|---|---|
| `actions` | 根から選択した候補までの操作列 |
| `score` | 選択した候補のスコア。経路がなければ `INF` |
| `turns_done` | 探索中に生成した有効な候補の到達世代の最大値 |
| `elapsed_ms` | 探索開始から操作列の復元までの経過時間 [ms]。最終状態の復元時間は含まない |
| `status` | 返した解の種類または停止理由を表す `BeamStatus` |
| `final_state` | 根から `actions` を適用した最終状態。経路がない場合や最終状態の復元を省略した場合は `nullptr` |

| `BeamStatus` | 条件 |
|---|---|
| `Finished` | 完成解を返した |
| `MaxTurnReached` | 完成解がなく、最大世代に到達した経路を返した |
| `TimeLimitReached` | 完成解も最大世代の経路もなく、制限時間に達した |
| `SweepLimitReached` | 完成解も最大世代の経路もなく、巡回数の上限に達した |
| `NoCandidates` | 完成解も最大世代の経路もなく、未展開の候補が尽きた |
| `InvalidParameter` | `max_turn <= 0`, `beam_width <= 0`, `max_sweeps < -1` のいずれかに該当する、K または M が負、あるいは `time_limit` が NaN または無限大 |

制限時間に達しても完成解があれば `status` は `Finished` です。`TimeLimitReached`, `SweepLimitReached`, `NoCandidates` の場合は途中経路を返すことがあります。`result.finished()` は `status == Finished` のとき、`result.has_path()` は操作列が空でないときに `true` を返します。

最終状態が不要なら `search.search<false>(param)` を呼び出します。この形式はコピーもムーブもできない `State` に対応します。既定の `search<true>` では `State` をムーブまたはコピーして結果に格納します。

## 既存ビームサーチからの移行

対応する型の `Action`, `State`, `BeamParam` と結果を処理するコードを再利用できます。インクルードするファイルと探索クラスを変更し、次の設定と終了条件を確認してください。

- `beam_width` には 1 巡回につき各世代で展開する親の数を指定します。`1` などの小さい値から調整できます。
- `time_limit` は `is_adjusting` の値にかかわらず適用されます。負の値は無制限です。
- 完成解を得た後も、未展開の候補が尽きるか、制限時間または巡回数の上限に達するまで探索します。
- ハッシュに関する `BeamParam` の設定は使用しません。最良スコアは世代とハッシュ値の組ごとに保存します。
- 既存の閾値判定は引き続き使用できます。閾値は常に `INF` なので、展開幅に応じて閾値が変化することはありません。
- 候補が尽きても途中経路を返す場合があります。停止理由は `status`、経路の有無は `has_path()` で確認します。

## 計算量・メモリ使用量・探索履歴

### 制限時間と計算量

候補の展開前と `submit` の呼び出し時に経過時間を確認します。`enumerate_actions` が次に `submit` を呼ぶまでの処理や、実行中の `try_op` は途中で中断しません。提出用の制限時間を設定する際は、これらの処理と経路の復元、結果の出力に必要な時間を見込みます。

履歴を記録しない場合は世代ごとに 4 分ヒープで未展開の候補を管理し、ハッシュ表に各候補の最良スコアとヒープ内の位置を記録します。世代ごとの上限 M が正の場合は、順位が最も低い候補を取り出すための最大ヒープも保持します。採用した候補数を N とすると、ヒープへの追加・更新・取り出しは `O(log N)`、ハッシュ表の検索・登録は期待償却 `O(1)` です。

現在の候補から次に展開する候補へ移動するときは、両候補の最近共通祖先 (LCA) まで `rollback` し、そこから移動先まで `apply_op` します。探索木の深さは根からの操作数です。最大操作数を D とすると、1 回の移動に必要な差分更新は最悪 `O(D)` 回です。このほかに操作の列挙・評価と世代の巡回に時間を要します。

### メモリ使用量

探索中は 1 個の `State` を更新します。各ノードには親への参照と操作を保持し、未展開の候補や返却する経路などから参照されなくなったノードの領域を再利用します。途中候補をキューから除外した後も、採用した世代とハッシュ値の組ごとに最良スコアを保持します。このため、探索が進むと使用メモリが増える場合があります。

主なメモリ使用量は採用した候補数と世代数に依存します。展開幅 `beam_width` は 1 巡回で処理する親の数を制限します。親ごとの上限 K が正の場合は、最大 2K 件の子から重複を除いて上位 K 件を選ぶため、1 個の親の候補選択には `O(K)` の作業領域を使用します。世代ごとの上限 M は各キューで同時に保留する件数に適用します。

### ログと探索履歴

`verbose = true` を指定すると探索結果を標準エラー出力に記録します。
テンプレート引数 `record_history = true` と出力先 `history_file` を指定すると、既存のビームサーチと同じ形式で探索履歴を JSON に出力します。履歴に操作と状態を記録するため、問題側に `Action::to_string() const` と `State::get_state_info() const` を実装します。

```cpp
flying_squirrel::ChokudaiSearch<
    ScoreType, HashType, Action, State, INF, true> logged_search;
auto result = logged_search.search(param, true, "chokudai_history.json");
```

履歴を記録する場合は世代ごとに順序付き集合を保持し、各巡回で未展開の候補を展開順に出力します。生成した候補の情報も保存するため、履歴記録には追加の実行時間とメモリが必要です。`BeamParam` の `int` 型の集計値は型の最大値で飽和します。集計値は探索順や展開数の決定には使用しません。

## 検証

```bash
bash test/ahc/chokudai_search.sh
CHOKUDAI_SANITIZE=1 bash test/ahc/chokudai_search.sh
```

ランダムに生成した入力で独立した参照実装と探索結果を比較します。巡回による解の改善・同じ状態の再展開・世代のスキップのほか、状態の差分更新、経路の復元、制限時間と巡回数の上限、履歴出力を確認します。

## 展開数・実行時間・ピークメモリの計測

リポジトリのルートで次のコマンドを実行すると、スライドパズルと AHC064 の `State` を使用して両手法を比較できます。計測プログラムは既定で 1 回のウォームアップ後に 5 回計測し、次の値を出力します。

| 出力項目 | 計測内容 |
|---|---|
| `ms` | 探索の実行時間 [ms] |
| `expansions` | 展開した親の数 (`enumerate_actions` の呼び出し回数) |
| `evaluations` | 評価した子の数 (`try_op` の呼び出し回数) |
| `peak_rss_KiB` | Linux プロセスのピーク RSS [KiB] |
| `score`, `path_hash` | 返した解のスコアと経路のハッシュ値 |

```bash
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-fixed
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. -DCHOKUDAI_BENCH_TURN test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-turn
/tmp/chokudai-fixed chokudai 300 2 60 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-fixed beam     300 120 -1 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-turn chokudai 600 2 16 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam     600 32 -1 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

引数は探索の種類、最大世代、展開幅、巡回数の上限、制限時間 [ms] の順に指定します。上記の設定では各世代で展開できる親の総数の上限を両手法でそろえています。

同じ制限時間で展開数を比較するには、両方に `--window-ms 300` を指定します。計測開始から 300 ms が経過した後、最初に `enumerate_actions` を呼び出した時点で、その親を展開する前に計測を終了します。この条件で中断した場合、スコアと経路のハッシュ値には `-` を出力します。探索が先に終了した場合は `ms` で実行時間を確認できます。

```bash
/tmp/chokudai-turn chokudai 600 2 -1 300 --single --window-ms 300 --children 8 --pending 64 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam   600 160 -1 300 --single --window-ms 300 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

`--single` はウォームアップを省略して 1 回だけ計測します。ピーク RSS はプロセスの開始以降の最大値なので、設定と試行ごとに新しいプロセスで実行します。巡回数を固定して同じ仕事量でメモリを比較する場合は `--window-ms` を省略し、展開数と評価数も確認します。

### 300 ms での実測例

いずれも入力 `0000` を使用しました。最大世代はスライドパズルが 300、AHC064 が 600 です。Chokudai Search の展開幅は両方とも 2 で、巡回数は無制限です。ビームサーチの幅はスライドパズルで 4096、AHC064 で 160 としました。

GCC 15.2 の `-O3 -DNDEBUG -march=native` でビルドし、同じ論理 CPU に固定して設定ごとに別プロセスで 5 回計測しました。表は各指標の中央値です。親ごとの上限 K を指定した場合はスライドパズルで 2、AHC064 で 8 とし、世代ごとの上限 M を指定した場合は両方とも 64 としました。

| 探索方法 | パズルの展開数 | 評価数 | RSS [MiB] | AHC064 の展開数 | 評価数 | RSS [MiB] |
|---|---:|---:|---:|---:|---:|---:|
| Chokudai Search (件数制限なし) | 178,251 | 474,686 | 76.0 | 10,062 | 533,206 | 88.9 |
| 親ごとの上限 K のみ | 174,819 | 460,200 | 56.9 | 18,304 | 681,372 | 24.8 |
| 世代ごとの上限 M のみ | 174,831 | 465,439 | 33.2 | 13,769 | 729,911 | 21.5 |
| K と M を併用 | 163,798 | 430,774 | 28.9 | 22,735 | 795,792 | 10.5 |
| ビームサーチ | 529,709 | 1,417,110 | 39.5 | 25,226 | 1,460,246 | 14.1 |

別に AHC064 で巡回数を 16 に固定した計測では、件数制限なしの場合と M = 64 のみの場合で最終スコアはいずれも −2203 でした。K = 8 と M = 64 を併用した場合は −1453 でした。ターン指定型で K を指定すると、同じ親から異なる世代に到達する子もまとめて比較するため、展開数と最終スコアが変化することがあります。
