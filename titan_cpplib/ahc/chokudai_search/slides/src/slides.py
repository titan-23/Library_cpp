"""Chokudai Search の各巡回で展開するノードとキューに残る候補を図示する"""

from html import escape

from slidekit.html import Document, html


# 各ノードに親・スコア・世代・図中の縦座標を指定する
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
    """巡回ごとに各ノードの状態、世代 2 の展開前のキュー、最良の完成解を返す"""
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
    paragraph(slide, "principle", "世代番号の小さい順にキューを巡回し、各世代でスコアが最小の親を 1 個展開する")
    paragraph(slide, "width", "<code>beam_width = 2</code> のときは親ごとにスコアの小さい順に最大 2 件の途中候補をキューに追加する")
    states, order, best = first
    slide.add(tree("first-tree", "根 S の子 A, B のうち A を展開し、その子 D, E のうち D を展開して完成解 U を得る。"
                   "B と E は保留する。C と F はそれぞれの親でスコアが 3 位のため除外する。", positions, states, best))
    paragraph(slide, "first-queue", f"<strong>展開前の世代 2 のキュー</strong>{labels(order)}", "queue")
    paragraph(slide, "first-result", "1 巡目は貪欲探索と同じ経路 S → A → D → U をたどり、B と E を次の巡回まで保留する", "finding")

    slide = doc.section(id="next-sweep", title="2 巡目の候補選択と解の改善")
    paragraph(slide, "resume", "1 巡目に保留した B を世代 1 で展開し、その子 G (4) と H (5) を世代 2 に追加する")
    paragraph(slide, "mixed", "世代 2 では保留中の E (8) と新しい候補 G (4), H (5) のうちスコアが最小の G を展開する")
    states, order, best = second
    slide.add(tree("second-tree", "B の子 G と H を世代 2 に追加する。G を展開して完成解 V を得る。"
                   "H と E は次の巡回で展開する候補として残る。", positions, states, best))
    paragraph(slide, "second-queue", f"<strong>展開前の世代 2 のキュー</strong>{labels(order)}", "queue")
    paragraph(slide, "beam", "幅 2 のビームサーチでは世代 1 の A と B を展開してから世代 2 の候補を選ぶ")
    paragraph(slide, "improvement", "2 巡目に B → G → V を探索し、完成解の最良スコアが 9 から 8 に改善する", "finding")

    # chokudai_search_base.cpp の accept と子候補の選択、chokudai_frontier.cpp の世代別キュー
    slide = doc.section(id="pruning", title="親ごと・世代ごとの枝刈り")
    paragraph(slide, "cap-intro", "親から追加する途中候補は最大 2 件とし、各世代で保留する候補も 2 件までとする")
    slide.add(html(
        '<ul class="cap-defs" id="cap-definitions">'
        '<li><strong>親ごとの上限 K</strong> (<code>beam_width</code>) は 1 回の展開でキューに追加する途中候補の総数を制限する</li>'
        '<li><strong>世代ごとの上限 M</strong> (<code>max_pending_per_turn</code>) は各キューの保留数を制限する (既定は無制限)</li>'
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
        '<div id="cap-table" class="table-wrap"><table><thead><tr><th>展開した親</th><th>生成した子とスコア</th>'
        '<th>追加する子 (上限 2 件)</th><th>追加後のキュー (上限 2 件)</th></tr></thead><tbody>'
        + "".join(rows) + "</tbody></table></div>"
    ))
    paragraph(slide, "queue-change", "1 巡目に D を展開した後の世代 2 のキューには E (8) が残る")
    paragraph(slide, "cap-default", "完成解と最大世代の候補は最良スコアと直接比較するため、どちらの上限にも含めない")
    paragraph(slide, "cap-loss", "F (12) は親 A の子の中で 3 位、E (8) は G, H の追加後に世代 2 で 3 位となり、それぞれ除外される", "finding")

    # chokudai_search_base.cpp の accept (action.target_turn) と move_to
    slide = doc.section(id="target-turn", title="到達世代の指定と State の差分更新")
    paragraph(slide, "target", "毎世代型は操作ごとに 1 世代進み、ターン指定型は <code>target_turn</code> で指定した世代に進む")
    paragraph(slide, "jump-input", "図では親ごとの上限を 2 件、最大世代を 6 とし、A と B の子に異なる到達世代を指定する")
    jumps = {"S": (0, 192), "A": (1, 107), "B": (1, 246), "C": (1, 345),
             "D": (2, 58), "E": (4, 105), "F": (5, 177), "G": (3, 225), "H": (4, 295)}
    states = {n: ("excluded", "除外") if n in {"C", "F"} else ("", "") for n in jumps}
    slide.add(tree("jump-tree", "A の子 D, E, F はそれぞれ世代 2, 4, 5 に到達する。"
                   "B の子 G, H はそれぞれ世代 3, 4 に到達する。親ごとの上限により C と F を除外する。",
                   jumps, states))
    paragraph(slide, "jump-cap", "親 A の上限は全世代で合計 2 件なので、D (3), E (8), F (12) から D と E を選ぶ")
    paragraph(slide, "move", "<strong>D から G への移動</strong><code>rollback</code> で D → A → S と戻り、<code>apply_op</code> で S → B → G と進む", "step")
    paragraph(slide, "state", "最近共通祖先 (LCA) の S まで操作を取り消し、S から移動先までの操作を同じ <code>State</code> に適用する", "finding")
    return doc
