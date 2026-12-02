# 探索木で見る Chokudai Search

各巡回で各世代の親を 1 個展開し、親から上位 2 個の子をキューに追加する例です。1 巡目の貪欲探索と 2 巡目の解の改善を同じ探索木で示します。後半では世代ごとの保留数の上限と、ターン指定型での状態の差分更新を扱います。HTML はダーク配色で、ブラウザーで直接閲覧できます。[HTML スライド](html/index.html)・[印刷用 PDF](chokudai_search.pdf)

資料は SlideKit で生成します。探索の仕様と計測条件は利用ガイドを参照してください。[編集元](src/slides.py)・[生成設定](src/deck.toml)・[利用ガイド](../how_to_use_chokudai_search.md)
