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
            queues[turn] = order[width:]
            for parent in order[:width]:
                states[parent] = ("expanded", f"{sweep} 巡目展開")
                for child in children(parent):
                    if child in GOALS:
                        finished.append(child)
                    else:
                        queues[turn + 1].append(child)
                        states[child] = ("pending", "保留")
        for goal in finished:
            states[goal] = ("goal", "完成解")
        best = ranked(finished)[0]
        states[best] = ("best", "暫定最良")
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
    paragraph(slide, "principle", "浅い世代から順に展開し、候補が尽きるか時間・巡回数の上限に達するまで巡回を繰り返す")
    paragraph(slide, "width", "<code>beam_width = 2</code> なら各世代でスコアの小さい順に最大 2 個を展開し、世代 1 では A (2) と B (4) を選ぶ")
    states, order, best = first
    slide.add(tree("first-tree", "根 S、世代 1 の A と B、世代 2 の D と G を展開して完成解 U と V を得る。"
                   "C, H, E, F は未展開のまま残る。", positions, states, best))
    paragraph(slide, "first-queue", f"<strong>世代 2 の展開前</strong>{labels(order)}", "queue")
    paragraph(slide, "first-result", "D と G の展開でスコア 8 の完成解 V を得て、C, H, E, F を次の巡回に持ち越す", "finding")

    slide = doc.section(id="next-sweep", title="2 巡目の候補選択と解の改善")
    paragraph(slide, "resume", "世代 1 に残った C を展開し、子 I と J を世代 2 のキューに追加する")
    paragraph(slide, "mixed", "幅は 2 なので、新たに生成した I と前の巡回で保留した H をスコア順に展開する")
    states, order, best = second
    slide.add(tree("second-tree", "C から I と J が加わる。世代 2 の上位は I と H で、完成解 W と X を得る。"
                   "スコアが最小の完成解は W。", positions, states, best))
    paragraph(slide, "second-queue", f"<strong>世代 2 の展開前</strong>{labels(order)}", "queue")
    paragraph(slide, "beam", "同じ木を幅 2 のビームサーチで探索すると、世代 1 で C が除外されて最良の解は V (8) となる")
    paragraph(slide, "improvement", "Chokudai Search は C を保留したため、2 巡目に W を発見してスコアを 8 から 3 に改善する", "finding")

    # chokudai_search_base.cpp の accept と子候補の選択、chokudai_frontier.cpp の世代別キュー
    slide = doc.section(id="pruning", title="親ごとの枝刈りと世代ごとの枝刈り")
    paragraph(slide, "cap-intro", "同じ探索木で親ごとの上限を 2、世代ごとの上限を 3 とし、各候補には異なるハッシュを割り当てる")
    slide.add(html(
        '<ul class="cap-defs" id="cap-definitions">'
        '<li><strong>親ごとの上限 K</strong> (<code>max_children_per_expand</code>) は 1 回の展開でキューに渡す子の数を制限する</li>'
        '<li><strong>世代ごとの上限 M</strong> (<code>max_pending_per_turn</code>) は各世代で同時に保留する候補の数を制限する</li>'
        '</ul>'
    ))
    queues = {}
    rows = []
    for parent in ("S", "A", "B"):
        turn = NODES[parent][2] + 1
        candidates = ranked(children(parent))
        selected = candidates[:2]
        queues[turn] = ranked(queues.get(turn, []) + selected)[:3]
        values = [parent, labels(candidates), labels(selected), f"世代 {turn}　{labels(queues[turn])}"]
        rows.append("<tr>" + "".join(f"<td>{v}</td>" for v in values) + "</tr>")
    slide.add(html(
        '<div id="cap-table" class="table-wrap"><table><thead><tr><th>展開した親</th><th>子のスコア</th>'
        '<th>親の上位 2 件</th><th>世代のキュー (上限 3 件)</th></tr></thead><tbody>'
        + "".join(rows) + "</tbody></table></div>"
    ))
    paragraph(slide, "queue-change", "E (8) は親 A の上位 2 件に入るが、B の子を追加すると世代 2 の 4 位になり除外される")
    paragraph(slide, "cap-default", "K と M の既定値は 0 (無制限) で、完成解と最大世代に達した候補は両方の上限の対象外となる")
    paragraph(slide, "cap-loss", "根 S で上位 2 件に絞ると C が除外され、その先の完成解 W (3) に到達できなくなる", "finding")

    # chokudai_search_base.cpp の accept (action.target_turn) と move_to
    slide = doc.section(id="target-turn", title="到達世代の指定と State の差分更新")
    paragraph(slide, "target", "通常型は 1 操作で 1 世代進み、ターン指定型は各操作の <code>target_turn</code> で到達世代を指定する")
    paragraph(slide, "jump-input", "同じ木で A と B の子の到達世代を変更し、親ごとの上限を 2、最大世代を 6 とする")
    jumps = {"S": (0, 192), "A": (1, 107), "B": (1, 246), "C": (1, 345),
             "D": (2, 58), "E": (4, 105), "F": (5, 177), "G": (3, 225), "H": (4, 295)}
    states = {n: ("excluded", "親で除外") if n in {"C", "F"} else ("", "") for n in jumps}
    slide.add(tree("jump-tree", "世代 1 の A の子は D が世代 2、E が世代 4、F が世代 5。"
                   "B の子は G が世代 3、H が世代 4。C と F は親ごとの上限で除外される。",
                   jumps, states))
    paragraph(slide, "jump-cap", "根から 2 操作で到達する D, E, F は世代が異なるが、親 A の上限は合計 2 件なので D と E を採用する")
    paragraph(slide, "move", "<strong>D から G への移動</strong>D → A → S で <code>rollback</code> を 2 回、S → B → G で <code>apply_op</code> を 2 回実行する", "step")
    paragraph(slide, "state", "共通祖先まで操作を戻し、次の候補まで操作を適用するため、探索中の State は 1 個で済む", "finding")
    return doc
