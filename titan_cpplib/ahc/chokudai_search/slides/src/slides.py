"""世代ごとのキューと探索木から Chokudai Search の巡回を図示する"""

from html import escape

from slidekit.html import Document, html


# 縦位置は親ごとに兄弟をまとめるための図中の座標
# ノード名: (親, スコア, 世代, 縦位置)
NODES = {
    "S": (None, 0, 0, 194),
    "A": ("S", 2, 1, 106),
    "B": ("S", 4, 1, 225),
    "C": ("S", 6, 1, 328),
    "D": ("A", 3, 2, 58),
    "E": ("A", 8, 2, 105),
    "F": ("A", 12, 2, 152),
    "G": ("B", 4, 2, 203),
    "H": ("B", 5, 2, 250),
    "I": ("C", 2, 2, 302),
    "J": ("C", 6, 2, 349),
    "U": ("D", 9, 3, 58),
    "V": ("G", 8, 3, 203),
    "X": ("H", 7, 3, 250),
    "W": ("I", 3, 3, 302),
}
GOALS = {"U", "V", "X", "W"}


def children(parent):
    return [name for name, node in NODES.items() if node[0] == parent]


def ranked(names):
    return sorted(names, key=lambda name: NODES[name][1])


def label(name):
    return "S" if name == "S" else f"{name} ({NODES[name][1]})"


def labels(names):
    return ", ".join(map(label, names))


def sweeps(width, count):
    """各巡回の表示に必要な展開前のキューと巡回後の状態を求める"""
    queues = [["S"], [], []]
    states = {"S": ("pending", "保留")}
    finished = []
    for sweep in range(1, count + 1):
        for turn, queue in enumerate(queues):
            order = ranked(queue)
            queues[turn] = order[1:]
            if not order:
                continue
            parent = order[0]
            states[parent] = ("expanded", f"{sweep} 巡目に展開")
            candidates = children(parent)
            finished.extend(child for child in candidates if child in GOALS)
            for rank, child in enumerate(ranked(c for c in candidates if c not in GOALS)):
                if rank < width:
                    queues[turn + 1].append(child)
                    states[child] = ("pending", "保留")
                else:
                    states[child] = ("excluded", "除外")
        for goal in finished:
            states[goal] = ("goal", "完成解")
        best = ranked(finished)[0]
        states[best] = ("best", "最良の解")
        # 最後に訪れた世代 2 の展開前のキューを表示する
        yield states.copy(), order, best


def tree(identifier, description, positions, states, best=None):
    turns = max(t for t, _ in positions.values()) + 1
    columns = [96 + (1040 - 192) * t / (turns - 1) for t in range(turns)]
    half_width = 88 if turns == 4 else 75
    drawing = []
    for turn, x in enumerate(columns):
        drawing.append(f'<line class="guide" x1="{x}" y1="31" x2="{x}" y2="371"/>')
        drawing.append(f'<text class="turn" x="{x}" y="22">世代 {turn}</text>')
    best_path = set()
    while best and NODES[best][0]:
        best_path.add(best)
        best = NODES[best][0]
    for name in states:
        parent = NODES[name][0]
        if parent is None:
            continue
        pturn, py = positions[parent]
        turn, y = positions[name]
        cls = "best-path" if name in best_path else "edge"
        drawing.append(
            f'<line class="{cls}" x1="{columns[pturn]}" y1="{py}" x2="{columns[turn]}" y2="{y}"/>'
        )
    for name, (kind, status) in states.items():
        turn, y = positions[name]
        x = columns[turn]
        r = 18 if kind in ("goal", "best") else 4
        drawing.append(
            f'<rect class="node {kind}" x="{x - half_width}" y="{y - 19}" '
            f'width="{half_width * 2}" height="38" rx="{r}"/>'
        )
        if status:
            drawing.append(
                f'<text class="name" x="{x - half_width + 11}" y="{y + 7}">{label(name)}</text>'
                f'<text class="status" x="{x + half_width - 10}" y="{y + 6}">{status}</text>'
            )
        else:
            drawing.append(f'<text class="name" text-anchor="middle" x="{x}" y="{y + 7}">{label(name)}</text>')
    return html(
        f'<div class="tree-wrap" id="{identifier}"><svg class="tree" viewBox="0 0 1040 378" '
        f'width="1040" height="378" role="img" aria-label="{escape(description, quote=True)}">'
        f'{"".join(drawing)}</svg></div>'
    )


def paragraph(section, identifier, markup, cls=""):
    section.add(html(f'<p id="{identifier}" class="{cls}">{markup}</p>'))


def build(context):
    doc = Document(context)
    doc.add_css("search.css")
    first, second = sweeps(width=2, count=2)
    positions = {name: (turn, y) for name, (_, _, turn, y) in NODES.items()}

    # chokudai_search_base.cpp の run と accept
    slide = doc.section(id="first-sweep", title="1 巡目の展開と保留")
    paragraph(slide, "principle", "世代を番号順に巡回し、各世代のキューからスコアが最小の親を 1 個取り出して展開する")
    paragraph(slide, "width", "この実装では <code>beam_width = 2</code> とすると、親ごとにスコアの小さい子を最大 2 個キューに追加する")
    states, order, best = first
    slide.add(tree("first-tree", "根 S の子 A と B を追加し、A を展開する。A の子 D と E を追加し、D を展開して完成解 U を得る。"
                   "B と E は次の巡回に残り、親の上位 2 件に入らなかった C と F は除外される。", positions, states, best))
    paragraph(slide, "first-queue", f"<strong>世代 2 の展開前</strong>{labels(order)}", "queue")
    paragraph(slide, "first-result", "毎世代型の 1 巡目は貪欲探索と同じ経路 S → A → D → U をたどり、B と E を次の巡回に残す", "finding")

    slide = doc.section(id="next-sweep", title="2 巡目の候補選択と解の改善")
    paragraph(slide, "resume", "世代 1 に保留した B を展開し、子 G (4) と H (5) を世代 2 のキューに追加する")
    paragraph(slide, "mixed", "世代 2 では以前から保留している E (8) も含めて比較し、スコアが最小の G だけを展開する")
    states, order, best = second
    slide.add(tree("second-tree", "B の子 G と H を世代 2 に追加する。G を展開して完成解 V を得る。"
                   "次の巡回には H と E が残る。", positions, states, best))
    paragraph(slide, "second-queue", f"<strong>世代 2 の展開前</strong>{labels(order)}", "queue")
    paragraph(slide, "beam", "同じ木で幅 2 のビームサーチを実行すると、世代 1 の A と B を両方展開してから世代 2 の候補を選ぶ")
    paragraph(slide, "improvement", "B を次の巡回に残したことで完成解 V が得られ、最良スコアは U の 9 から V の 8 に改善する", "finding")

    # chokudai_search_base.cpp の accept と子候補の選択、chokudai_frontier.cpp の世代別キュー
    slide = doc.section(id="pruning", title="親ごとの枝刈りと世代ごとの枝刈り")
    paragraph(slide, "cap-intro", "親から追加する子と世代に保留する候補に、それぞれ 2 件の上限を設定する")
    slide.add(html(
        '<ul class="cap-defs" id="cap-definitions">'
        '<li><strong>親ごとの上限 K</strong> (<code>beam_width</code>) は 1 回の展開でキューに渡す子の総数を制限する</li>'
        '<li><strong>世代ごとの上限 M</strong> (<code>max_pending_per_turn</code>) は各世代で同時に保留する候補の数を制限する</li>'
        '</ul>'
    ))
    queues = {}
    rows = []
    for parent in ("S", "A", "B"):
        if parent == "B":
            queues[2].remove("D")  # 1 巡目に世代 2 から D を取り出す
        turn = NODES[parent][2] + 1
        candidates = ranked(children(parent))
        selected = candidates[:2]
        queues[turn] = ranked(queues.get(turn, []) + selected)[:2]
        values = [parent, labels(candidates), labels(selected), f"世代 {turn}　{labels(queues[turn])}"]
        rows.append("<tr>" + "".join(f"<td>{v}</td>" for v in values) + "</tr>")
    slide.add(html(
        '<div id="cap-table" class="table-wrap"><table><thead><tr><th>展開した親</th><th>子のスコア</th>'
        '<th>追加する子 (上限 2 件)</th><th>追加後のキュー (上限 2 件)</th></tr></thead><tbody>'
        + "".join(rows) + "</tbody></table></div>"
    ))
    paragraph(slide, "queue-change", "1 巡目に D を展開すると E が残り、2 巡目に B の子を追加すると E の順位は世代 2 で 3 位になる")
    paragraph(slide, "cap-default", "世代の保留数は既定で無制限とし、完成解と最大世代に到達した候補はどちらの件数制限からも除く")
    paragraph(slide, "cap-loss", "F は親 A の上位 2 件に入らず、E は世代 2 の保留数が上限を超えた時点で除外される", "finding")

    # chokudai_search_base.cpp の accept (action.target_turn) と move_to
    slide = doc.section(id="target-turn", title="到達世代の指定と State の差分更新")
    paragraph(slide, "target", "毎世代型は 1 回の操作で次の世代に進み、ターン指定型は操作ごとに <code>target_turn</code> で到達世代を指定する")
    paragraph(slide, "jump-input", "同じ木で A と B の子の到達世代を変更し、親ごとの上限を 2、最大世代を 6 とする")
    jumps = {"S": (0, 192), "A": (1, 107), "B": (1, 246), "C": (1, 345),
             "D": (2, 58), "E": (4, 105), "F": (5, 177), "G": (3, 225), "H": (4, 295)}
    states = {n: ("excluded", "除外") if n in {"C", "F"} else ("", "") for n in jumps}
    slide.add(tree("jump-tree", "世代 1 の A の子は D が世代 2、E が世代 4、F が世代 5。"
                   "B の子は G が世代 3、H が世代 4。C と F は親ごとの上限で除外される。",
                   jumps, states))
    paragraph(slide, "jump-cap", "根から 2 操作で到達する D, E, F は世代が異なるが、親 A の上限は合計 2 件なので D と E を採用する")
    paragraph(slide, "move", "<strong>D から G への移動</strong>D → A → S で <code>rollback</code> を 2 回、S → B → G で <code>apply_op</code> を 2 回実行する", "step")
    paragraph(slide, "state", "現在の候補と移動先の最近共通祖先 (LCA) を経由し、探索中の 1 個の State を更新する", "finding")
    return doc
