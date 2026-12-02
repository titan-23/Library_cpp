# 探索木で見る Chokudai Search

[HTML スライド](html/index.html)はダーク配色で、ブラウザーで直接開けます。幅 2 の探索木を 2 巡し、新しく生成した候補と前の巡回で保留した候補から次に展開する 2 個を選ぶ過程を示します。スコアは小さいほど良いものとします。

資料は [SlideKit の編集元](src/slides.py)から生成します。設定は [deck.toml](src/deck.toml)、実装の詳細とベンチマークの条件は[利用ガイド](../how_to_use_chokudai_search.md)にあります。
