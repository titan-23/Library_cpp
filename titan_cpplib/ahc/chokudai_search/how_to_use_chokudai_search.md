# Chokudai Search の使用方法

Chokudai Search は未展開の候補を世代ごとのキューに保存し、世代番号の小さい順に巡回します。各巡回で各世代からスコアが最小の親を 1 個取り出して展開します。取り出さなかった候補は次の巡回に残ります。[巡回と枝刈りの図解 (HTML スライド)](slides/html/index.html)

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
// 各世代から親を 1 個展開し、各親の子を最大 2 個キューに追加する
// 制限時間を 1,900 ms に設定する
flying_squirrel::BeamParam param(100, 2, 1900.0);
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

`BeamParam(max_turn, beam_width, time_limit_ms)` で最大世代・親ごとの子の上限・制限時間を指定します。

| 設定 | Chokudai Search での意味 |
|---|---|
| `max_turn` | 到達できる最大の世代番号。正の値を指定する。毎世代型では最大操作数に等しい |
| `beam_width` | 1 個の親からキューに追加する途中候補数の上限。スコアの小さい順に選ぶ。正の値を指定する |
| `time_limit` | 探索開始からの制限時間 [ms]。負の値は無制限 |
| `is_adjusting` | 使用しない。親ごとの子の上限は探索中に変更しない |
| `clear_hash_every_turn`, `hash_window_turns`, `seen_hash_capacity_hint` | 使用しない。ハッシュ値ごとの最良スコアは世代別に探索終了まで保持する |

基本形では各世代の親を 1 個ずつ展開し、生成した子をすべて保留します。この実装では親ごとに保留する子を `beam_width` 件までに制限します。毎世代型の 1 巡目で展開する経路は貪欲探索と同じです。`beam_width = 1` では兄弟を保留せず、`2` 以上なら次の巡回で別の経路を探索できます。ターン指定型では同じ親の子が異なる世代に入り、同じ巡回で複数の子が展開される場合があります。[chokudai 氏による基本形の説明](https://chokudai.hatenablog.com/entry/2017/04/12/055515)

最初の巡回では根から展開します。巡回中に生成した子も、その到達世代を訪れた時点で展開の対象になります。同点では先にキューに登録した候補を優先します。完成解と最大世代に到達した候補は評価した時点で経路を比較し、それ以上展開しません。

`BeamParam` を継承する `ChokudaiParam` では巡回数の上限 `max_sweeps` も指定できます。

```cpp
flying_squirrel::ChokudaiParam param(100, 2, -1);
param.max_sweeps = 20;  // 巡回数の上限を 20 に設定する
auto result = search.search(param);
```

`max_sweeps` の既定値は `-1` (無制限) です。`0` なら根を展開する前に終了し、`-1` 未満は不正な設定です。制限時間と巡回数の上限を併用した場合は、どちらかの上限に達した時点で停止します。両方とも無制限なら未展開の候補がなくなるまで探索します。

巡回数・世代の保留数・親ごとの追加制限を指定する場合は `ChokudaiParam` 型のまま `search` に渡します。`BeamParam` にコピーするか `BeamParam&` として渡すと、`BeamParam` 用の関数が呼ばれ、追加の 3 項目は適用されません。

### 親ごとの上限と世代ごとの上限

| 設定 | 制限する件数 |
|---|---|
| `beam_width = K` | 1 回の展開で親から各世代のキューへ渡す途中候補の総数 |
| `max_pending_per_turn = M` | 複数の親や巡回を通じて同じ世代で同時に保留する途中候補の数 |

K には正の値を指定します。M の既定値は `0` (無制限) です。既存の `max_children_per_expand` も指定できます。`0` なら K をそのまま使用し、正の値なら K と指定値の小さい方を使用します。除外した子から先の経路は探索されず、最終スコアが変化する場合があります。

```cpp
flying_squirrel::ChokudaiParam param(600, 8, 300.0);
param.max_pending_per_turn = 64;
auto result = search.search(param);
```

この設定では各巡回で各世代から親を 1 個取り出し、親ごとに最大 8 件の子を選びます。途中候補を選ぶ手順は次のとおりです。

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

- ビームサーチの `beam_width` は世代全体で選ぶ候補の上限です。Chokudai Search では 1 個の親から追加する子の上限を指定します。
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

主なメモリ使用量は採用した候補数と世代数に依存します。親ごとの上限を K とすると、最大 2K 件の子から重複を除いて上位 K 件を選ぶため、候補選択の作業領域は `O(K)` です。世代ごとの上限 M は各キューで同時に保留する件数に適用します。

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
| `window_score`, `score_turn`, `score_kind` | `--window-ms` 指定時に計測した候補のスコア、到達世代、候補の種類 |

```bash
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-fixed
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. -DCHOKUDAI_BENCH_TURN test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-turn
/tmp/chokudai-fixed chokudai 300 2 120 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-fixed beam     300 120 -1 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-turn chokudai 600 8 32 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam     600 32 -1 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

引数は探索の種類、最大世代、幅、巡回数の上限、制限時間 [ms] の順に指定します。上記の設定では各世代で展開できる親の総数の上限を両手法でそろえています。

同じ制限時間で展開数とスコアを比較するには、両方に `--window-ms 300` を指定します。300 ms が経過した後、次の親を展開する直前に計測を終了します。期限前に展開を開始した親の子は計測に含めます。探索が先に終了した場合は実行時間を `ms` で確認できます。

`window_score` は計測中に `try_op` で評価できた有効な候補から求めます。完成解があればその最小スコア (`finished`)、完成解がなければ最も大きい到達世代での最小スコアを記録します。その世代が `max_turn` なら `max_turn`、手前なら `partial` と表示します。候補がまだなければ `none` です。計測を中断して探索関数が経路を返さなかった場合もこの観測値を出力し、戻り値に対応する `score` と `path_hash` は `-` とします。

```bash
/tmp/chokudai-turn chokudai 600 8 -1 -1 --single --window-ms 300 --pending 64 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam   600 160 -1 -1 --single --window-ms 300 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

`--single` はウォームアップを省略して 1 回だけ計測します。ピーク RSS はプロセスの開始以降の最大値なので、設定と試行ごとに新しいプロセスで実行します。巡回数を固定して同じ仕事量でメモリを比較する場合は `--window-ms` を省略し、展開数と評価数も確認します。

### 300 ms での実測例

スライドパズルと AHC064 の入力 `0000` で計測しました。最大世代はそれぞれ 300 と 600 です。Chokudai Search の巡回数は無制限とし、親ごとの上限 K に `beam_width` を指定しました。世代ごとの上限 M は `max_pending_per_turn` で指定しています。ビームサーチの幅はスライドパズルで 4096、AHC064 で 160 です。

GCC 15.2 の `-O3 -DNDEBUG -march=native` でビルドし、同じ論理 CPU に固定して設定ごとに別プロセスで 5 回ずつ計測しました。表は各指標の中央値です。スコアは `State::try_op` が返す探索評価値で、小さいほど良い値です。

| 探索設定 | パズルのスコア | 展開数 | 評価数 | RSS [MiB] | AHC064 のスコア | 展開数 | 評価数 | RSS [MiB] |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| K = 2、M は無制限 | 790 | 176,727 | 465,066 | 57.6 | −1010 | 21,668 | 863,934 | 8.6 |
| K = 8、M は無制限 | 788 | 169,203 | 447,729 | 70.9 | −1533 | 20,053 | 666,804 | 27.9 |
| K = 2、M = 64 | 790 | 162,835 | 428,327 | 30.2 | −887 | 4,397 | 176,518 | 5.2 |
| K = 8、M = 64 | 790 | 152,520 | 403,433 | 32.5 | −1444 | 24,151 | 756,513 | 10.8 |
| ビームサーチ | 974 (途中) | 537,373 | 1,437,701 | 40.1 | −856 (途中) | 25,150 | 1,453,231 | 14.1 |

全試行で完成条件を満たした候補はありませんでした。Chokudai Search のスコアはすべて最大世代 (パズル 300、AHC064 は 600) の評価値です。ビームサーチの「途中」は各試行の最深世代での評価値で、到達世代の中央値はパズルが 140、AHC064 が 300 でした。

AHC064 の K = 2、M = 64 では候補が尽き、約 59 ms で探索が終了しました。他の設定では約 300 ms 探索しています。別に AHC064 で巡回数を 16 に固定したとき、K = 2 の最終スコアは M が無制限でも 64 でも −848 でした。K = 8 では M が無制限で −1374、M = 64 で −1373 でした。
