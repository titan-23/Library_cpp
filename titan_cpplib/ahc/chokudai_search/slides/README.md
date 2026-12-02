# Chokudai Search の巡回と枝刈り

親ごとに最大 2 件の子をキューに追加する設定で最初の 2 巡を図示します。1 巡目は貪欲探索と同じ経路をたどります。2 巡目は前の巡回で保留した候補を展開し、より小さいスコアの完成解を得ます。後半では親ごと・世代ごとの枝刈りと、到達世代を指定する場合の状態の差分更新を扱います。

- 閲覧用の資料　[HTML スライド (ダークモード)](html/index.html)・[印刷用 PDF](chokudai_search.pdf)
- SlideKit の編集元　[スライド本文と探索木](src/slides.py)・[生成設定](src/deck.toml)
- 探索の仕様と計測条件　[利用ガイド](../how_to_use_chokudai_search.md)
