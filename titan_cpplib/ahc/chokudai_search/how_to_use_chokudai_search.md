# Chokudai Search の使用方法

Chokudai Search は世代番号の小さい順にキューを巡回します。候補のある世代ではスコアが最小の親を 1 個だけ取り出して展開します。この実装では親ごとにスコアの小さい順に最大 `beam_width` 件の途中候補をキューに追加します。その巡回で展開しなかった候補は次の巡回に残ります。[巡回と枝刈りの図解 (HTML スライド)](slides/html/index.html)

問題ごとに定義する `Action` と `State` は既存のビームサーチと共通です。探索設定には `BeamParam` を使用でき、結果は `BeamResult` で受け取ります。探索中は 1 個の `State` を保持し、次に展開するノードまでの経路に沿って状態を更新します。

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

問題固有の `Action` と `State` の実装例は `chokudai_search_state.cpp` (毎世代型) と `chokudai_search_state_turn.cpp` (ターン指定型) にあります。共通の探索処理は `chokudai_search_base.cpp` に、Chokudai Search 固有の設定は `chokudai_param.cpp` にあります。どちらの探索クラスをインクルードしても `BeamParam`, `ChokudaiParam`, `BeamResult` を使用できます。

## 最小の呼び出し例

既存の毎世代型ビームサーチで定義した型 `ScoreType`, `HashType`, `Action`, `State` と定数 `INF` を使用できます。

```cpp
#include "titan_cpplib/ahc/chokudai_search/chokudai_search.cpp"

using Search = flying_squirrel::ChokudaiSearch<
    ScoreType, HashType, Action, State, INF>;

// 最大世代は 100、親ごとに追加する途中候補は最大 2 件、制限時間は 1,900 ms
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
| `beam_width` | 1 個の親からキューに追加する途中候補の件数の上限。正の値を指定する |
| `time_limit` | 探索開始からの制限時間 [ms]。負の値は無制限 |
| `is_adjusting` | 使用しない。親ごとの子の上限は探索中に変更しない |
| `clear_hash_every_turn`, `hash_window_turns`, `seen_hash_capacity_hint` | 使用しない。ハッシュ値ごとの最良スコアは世代別に探索終了まで保持する |

基本形では各世代で親を 1 個ずつ展開し、生成した子をすべて保留します。この実装では親ごとに保留する子の数に上限を設けています。[chokudai 氏による基本形の説明](https://chokudai.hatenablog.com/entry/2017/04/12/055515)

毎世代型の 1 巡目では根から始め、直前に展開した親の子のうちスコアが最小の途中候補を次に展開します。このとき展開する経路は貪欲探索と一致します。`beam_width = 1` では各親から最大 1 件を採用します。`beam_width` が 2 以上なら次の巡回で兄弟の候補も展開できます。ターン指定型では同じ親の子が異なる世代に到達するため、同じ巡回で複数の子を展開する場合があります。

同点なら先にキューに登録した候補を優先します。完成解と最大世代に到達した候補はそれぞれの最良スコアと比較し、キューへの登録を省略します。

`BeamParam` を継承する `ChokudaiParam` では巡回数の上限 `max_sweeps` も指定できます。

```cpp
flying_squirrel::ChokudaiParam param(100, 2, -1);
param.max_sweeps = 20;  // 巡回数の上限を 20 に設定する
auto result = search.search(param);
```

`max_sweeps` の既定値は `-1` (無制限) です。`0` なら根を展開する前に終了します。`-1` 未満は不正な値です。制限時間と巡回数の上限を併用すると先に達した上限で探索を停止します。両方とも無制限なら未展開の候補がなくなるまで探索します。

巡回数・世代ごとの保留数・親ごとの追加件数の上限を指定する場合は `ChokudaiParam` 型のまま `search` に渡します。`BeamParam` にコピーするか `BeamParam&` として渡すと `BeamParam` 用の関数が呼ばれます。この場合は追加の 3 項目が既定値になります。

### 親ごとの上限と世代ごとの上限

| 設定 | 制限する件数 |
|---|---|
| `beam_width = K` | 1 回の展開で親から各世代のキューへ渡す途中候補の総数 |
| `max_pending_per_turn = M` | 1 つの世代のキューで同時に保留する途中候補の数。以前の巡回で保留した候補も含む |

親ごとの上限 K には正の値を指定します。世代ごとの上限 M の既定値は `0` (無制限) です。`max_children_per_expand` が `0` なら親ごとの上限は K です。正の値を指定すると K と指定値の小さい方を使用します。上限を変更すると探索する経路が変わり、最終スコアにも差が生じる場合があります。

```cpp
flying_squirrel::ChokudaiParam param(600, 8, 300.0);
param.max_pending_per_turn = 64;
auto result = search.search(param);
```

この設定では 1 個の親から最大 8 件の途中候補を選び、各世代のキューで最大 64 件を保留します。

1. 親から可能な操作を評価します。途中候補のスコアが同じ世代・同じハッシュ値の最良スコア以上なら除外します。到達世代のキューが満杯なら保留中の最大スコア以上の候補も除外します。
2. 同じ親の子を到達世代とハッシュ値の組でまとめ、各組でスコアが最小の子を選びます。その中からスコアの小さい順に最大 8 件を選びます。同点なら先に列挙した子を優先します。ターン指定型でも上限の 8 件は全到達世代の合計です。
3. 選んだ子を元の列挙順に到達世代のキューへ登録します。同じハッシュ値の候補があればスコアの小さい方を残します。満杯のキューに新しい候補を追加する場合は保留中の最大スコアより小さい候補だけを採用し、順位が最も低い 1 件と入れ替えます。

候補を展開するとキューの空きが 1 件増えます。候補を展開または除外した後も、その世代で採用したハッシュ値ごとの最良スコアは保持します。完成解 (`finished = true`) と最大世代の候補はそれぞれの最良経路を直接記録するため、どちらの上限にも含めません。

## State のインターフェース

毎世代型とターン指定型のどちらでも、状態の初期化と更新には次の 3 関数を実装します。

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

操作を列挙する関数には `vector<Action>&` に操作を追加する形式も使用できます。

```cpp
void enumerate_actions(vector<Action>& actions, int turn,
                       const Action& last_action, ScoreType threshold) const;
```

両形式を実装した場合は `submit` を受け取る関数が呼ばれます。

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

`try_op` で操作の到達世代を `action.target_turn` に設定します。有効な到達世代は現在の世代より大きく `max_turn` 以下です。同じ親から異なる世代に到達する操作も列挙できます。`thresholds` の要素数は `max_turn + 1` です。`thresholds[action.target_turn]` を参照する前に添字が範囲内にあることを確認してください。

### スコア・閾値・重複除去

`try_op` は操作後のスコア・ハッシュ値・完成条件の判定結果をこの順に返します。スコアが `INF` 以上の候補は採用しません。

`submit.threshold()` と `submit.threshold(target_turn)` は常に `INF` を返します。`try_op` に渡す閾値も `INF` です。探索側は `try_op` の戻り値から完成解かどうかを判定した後で、途中候補に親ごと・世代ごとの上限を適用します。

途中候補は到達世代とハッシュ値の組で識別します。各組の最良スコアを記録し、より小さいスコアの候補だけを新たに採用します。展開済みの状態も同じ世代でスコアが改善すれば再び展開の対象になります。ハッシュ値には以降の遷移と評価に必要な状態を反映してください。

`finished = true` は完成解を表します。完成解を得た後も探索を続け、スコアが改善するたびに最良の完成解を更新します。完成解と最大世代の候補は途中候補とハッシュ値が一致しても評価します。完成条件を満たさず遷移先もない状態では `finished = false` とし、`enumerate_actions` で操作を列挙せずに終了します。

## 戻り値と停止理由

戻り値は既存のビームサーチと共通の `BeamResult<ScoreType, Action, State>` です。次の優先順位で候補を選び、根からその候補までの経路を返します。

1. 完成解のうちスコアが最小の候補
2. 最大世代に到達した候補のうちスコアが最小の候補
3. 採用した途中候補のうち到達世代が最も大きい候補。同じ世代ならスコアが最小の候補

| フィールド | 意味 |
|---|---|
| `actions` | 根から選択した候補までの操作列 |
| `score` | 選択した候補のスコア。経路がなければ `INF` |
| `turns_done` | 探索中に生成した有効な候補の到達世代の最大値 |
| `elapsed_ms` | 探索開始から操作列の復元までの経過時間 [ms]。最終状態の復元時間は含まない |
| `status` | 返した解の種類または停止理由を表す `BeamStatus` |
| `final_state` | 根から `actions` を適用した最終状態。経路がない場合や最終状態の復元を省略した場合は `nullptr` |

完成解があれば終了時の `status` は `Finished` です。完成解がなくても最大世代に到達していれば `MaxTurnReached` になります。それ以外の場合は探索の停止理由を示します。

| `BeamStatus` | 意味 |
|---|---|
| `Finished` | 完成解を返した |
| `MaxTurnReached` | 最大世代に到達した経路を返した |
| `TimeLimitReached` | 制限時間に達した |
| `SweepLimitReached` | 巡回数の上限に達した |
| `NoCandidates` | 未展開の候補が尽きた |
| `InvalidParameter` | 探索設定に不正な値がある |

`max_turn` と `beam_width` は正の整数、`max_sweeps` は −1 以上、`max_children_per_expand` と `max_pending_per_turn` は 0 以上の整数で指定します。`time_limit` には有限の値を指定します。

`TimeLimitReached`, `SweepLimitReached`, `NoCandidates` の場合も途中経路を返すことがあります。`result.finished()` は `status == Finished` のとき、`result.has_path()` は操作列が空でないときに `true` を返します。

最終状態の復元が不要な場合は `search.search<false>(param)` を使用します。この形式はコピーもムーブもできない `State` にも対応します。既定の `search<true>` では `State` をムーブまたはコピーして結果に格納します。

## 既存ビームサーチからの移行

対応する型の `Action`, `State`, `BeamParam` と結果を処理するコードを再利用できます。インクルードするファイルと探索クラスを変更し、次の設定と終了条件を確認してください。

- ビームサーチの `beam_width` は世代全体で選ぶ候補の上限です。Chokudai Search では 1 個の親から追加する子の上限を指定します。
- `time_limit` は `is_adjusting` の値にかかわらず適用されます。負の値は無制限です。
- 完成解を得た後も、未展開の候補が尽きるか、制限時間または巡回数の上限に達するまで探索します。
- ハッシュに関する `BeamParam` の設定は使用しません。最良スコアは世代とハッシュ値の組ごとに保存します。
- 既存の閾値判定は引き続き使用できます。探索から渡す閾値は常に `INF` です。
- 候補が尽きても途中経路を返す場合があります。停止理由は `status`、経路の有無は `has_path()` で確認します。

## 計算量・メモリ使用量・探索履歴

### 制限時間と計算量

候補の展開前と `submit` の呼び出し時に経過時間を確認します。`enumerate_actions` が次に `submit` を呼び出すまでの処理と実行中の `try_op` は中断しません。制限時間を設定するときはこれらの処理に加え、経路の復元と結果の出力に必要な時間も見込みます。

履歴を記録しない場合は世代ごとの 4 分ヒープで未展開の候補を管理します。ハッシュ表にはハッシュ値ごとの最良スコアとヒープ内の位置を記録します。世代ごとの保留数に上限がある場合は順位が最も低い候補を取り出すための最大ヒープも保持します。世代内で同時に保留する候補数を N とすると、ヒープへの追加・更新・取り出しは `O(log N)` です。ハッシュ表の検索は期待 `O(1)`、登録は期待償却 `O(1)` です。

現在のノードから次に展開するノードへ移動するときは、両者の最近共通祖先 (LCA) まで `rollback` で操作を取り消します。そこから移動先までは `apply_op` で経路上の操作を順に適用します。探索木の深さは根からの操作数です。最大の深さを D とすると 1 回の移動に必要な差分更新は最悪 `O(D)` 回です。このほかに操作の列挙・評価と世代の巡回に時間を要します。

### メモリ使用量

探索中は 1 個の `State` を更新し、各ノードには親への参照と操作を保持します。参照がなくなったノードの領域は再利用します。一方、キューから候補を除外した後も世代とハッシュ値の組ごとに最良スコアを保持します。この記録に必要なメモリは探索中に採用した組の数に応じて増加します。

親ごとの上限を K とすると、最大 2K 件の子から重複を除いて上位 K 件を選ぶための作業領域は `O(K)` です。世代ごとの上限 M で制限できるのは各キューの保留数です。

### ログと探索履歴

`verbose = true` を指定すると探索結果を標準エラー出力に記録します。
テンプレート引数 `record_history = true` と出力先 `history_file` を指定すると、既存のビームサーチと同じ形式で探索履歴を JSON に出力します。履歴に操作と状態を記録するため、問題側に `Action::to_string() const` と `State::get_state_info() const` を実装します。

```cpp
flying_squirrel::ChokudaiSearch<
    ScoreType, HashType, Action, State, INF, true> logged_search;
auto result = logged_search.search(param, true, "chokudai_history.json");
```

履歴を記録する場合は世代ごとに順序付き集合でキューを管理します。親を展開するたびにその世代で保留中の候補を展開順に記録します。生成した候補の記録にも実行時間とメモリを使用します。`BeamParam` の `int` 型の集計値は型の最大値で飽和します。これらの値は統計の出力に使用し、探索順や展開数には影響しません。

## 検証

```bash
bash test/ahc/chokudai_search.sh
CHOKUDAI_SANITIZE=1 bash test/ahc/chokudai_search.sh
```

ランダムに生成した入力に対して参照実装と探索結果を比較します。確認項目には複数巡回による解の改善、同じ状態の再展開、世代のスキップ、状態の差分更新と経路の復元があります。制限時間と巡回数の上限による停止、履歴の出力も確認します。

## 展開数・実行時間・ピークメモリの計測

計測にはスライドパズルと AHC064 の `State` を使用します。コマンドはリポジトリのルートで実行します。既定ではウォームアップを 1 回実行してから 5 回計測します。

| 出力項目 | 計測内容 |
|---|---|
| `ms` | 探索の実行時間 [ms] |
| `expansions` | 展開した親の数 (`enumerate_actions` の呼び出し回数) |
| `evaluations` | 評価した子の数 (`try_op` の呼び出し回数) |
| `peak_rss_KiB` | Linux プロセスのピーク RSS [KiB] |
| `score`, `path_hash` | 返した解のスコアと経路のハッシュ値 |
| `window_score`, `score_turn`, `score_kind` | `--window-ms` 指定時に記録する候補のスコア・到達世代・種類 |

```bash
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-fixed
g++ -std=c++20 -O3 -DNDEBUG -march=native -I. -DCHOKUDAI_BENCH_TURN test/ahc/chokudai_search_benchmark.cpp -o /tmp/chokudai-turn
/tmp/chokudai-fixed chokudai 300 2 120 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-fixed beam     300 120 -1 -1 < titan_cpplib/ahc/beam_search/test/in/0000.txt
/tmp/chokudai-turn chokudai 600 8 32 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam     600 32 -1 -1 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

引数は探索の種類、最大世代、幅、巡回数の上限、制限時間 [ms] の順に指定します。上記の設定では各世代で展開できる親の総数の上限を両手法でそろえています。

同じ制限時間で展開数とスコアを比較するには両手法に `--window-ms 300` を指定します。期限前に展開を始めた親の子はすべて計測し、300 ms 経過後に次の親を展開する直前で停止します。期限前に探索が終了した場合も `ms` は実際の経過時間を示します。

`window_score` は計測中に `try_op` が評価した有効な候補から求めます。完成解があればその最小スコアを記録します (`score_kind = finished`)。完成解がなければ到達した最大の世代での最小スコアを記録します。`score_kind` はその世代が `max_turn` に達していれば `max_turn`、手前なら `partial`、有効な候補がなければ `none` です。期限で計測を中断した場合も観測結果を出力します。この場合は探索関数が経路を返さないため `score` と `path_hash` は `-` です。

```bash
/tmp/chokudai-turn chokudai 600 8 -1 -1 --single --window-ms 300 --pending 64 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
/tmp/chokudai-turn beam   600 160 -1 -1 --single --window-ms 300 < titan_cpplib/ahc/beam_search/test/inahc064/0000.txt
```

`--single` はウォームアップを省略して 1 回だけ計測します。ピーク RSS はプロセス開始以降の最大値なので、比較するときは試行ごとに新しいプロセスを起動します。巡回数を固定してメモリ使用量を比較する場合は `--window-ms` を省略し、各設定での展開数と評価数も確認します。

### 300 ms での実測例

スライドパズルと AHC064 でそれぞれ入力 `0000` を使用しました。最大世代はパズルが 300、AHC064 が 600 です。Chokudai Search の巡回数は無制限とし、親ごとの上限 K (`beam_width`) と世代ごとの上限 M (`max_pending_per_turn`) を変更しました。ビームサーチの幅はパズルが 4096、AHC064 が 160 です。

GCC 15.2 で `-O3 -DNDEBUG -march=native` を指定してビルドしました。同じ論理 CPU に固定し、設定ごとにプロセスを起動し直して 5 回ずつ計測しました。表は各指標の中央値です。スコアには `State::try_op` の評価値を使用し、小さい値ほど良い結果を表します。

| 探索設定 | パズルのスコア | 展開数 | 評価数 | RSS [MiB] | AHC064 のスコア | 展開数 | 評価数 | RSS [MiB] |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| K = 2、M は無制限 | 790 | 176,727 | 465,066 | 57.6 | −1010 | 21,668 | 863,934 | 8.6 |
| K = 8、M は無制限 | 788 | 169,203 | 447,729 | 70.9 | −1533 | 20,053 | 666,804 | 27.9 |
| K = 2、M = 64 | 790 | 162,835 | 428,327 | 30.2 | −887 | 4,397 | 176,518 | 5.2 |
| K = 8、M = 64 | 790 | 152,520 | 403,433 | 32.5 | −1444 | 24,151 | 756,513 | 10.8 |
| ビームサーチ | 974 (途中) | 537,373 | 1,437,701 | 40.1 | −856 (途中) | 25,150 | 1,453,231 | 14.1 |

どの試行でも完成条件を満たす候補は見つかりませんでした。Chokudai Search は全試行で最大世代に到達したため、表のスコアはその世代の評価値です。ビームサーチの「途中」は時間内に到達した最大の世代での評価値を表します。到達世代の中央値はパズルが 140、AHC064 が 300 でした。

AHC064 で K = 2, M = 64 のときは未展開の候補が尽きたため、約 59 ms で探索が終了しました。他の設定では約 300 ms 探索しました。

AHC064 で巡回数を 16 に固定した計測では、K = 2 の最終スコアは M が無制限でも 64 でも −848 でした。K = 8 の最終スコアは M が無制限なら −1374、M = 64 なら −1373 でした。
