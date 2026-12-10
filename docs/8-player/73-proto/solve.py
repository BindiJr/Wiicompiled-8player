# Throwaway prototype for docs/8-player/73-hud-layout-solver.md: the per-cell HUD layout rule, in Python.
# Not game code. Units: HUD layer units, y up (the layer is [-halfW, halfW] x [-halfH, halfH], halfH = 228).
#
#   python solve.py                  -> the per-grid tables (markdown) at 16:9 and the user's 2560x1360
#   python solve.py game4p           -> the game's own 4P boxes next to the solver's (parity check)
#   python solve.py overlay IN OUT [grid]  -> draws the solved boxes over a capture (any size, Hor+)
import sys

# ---- 1. Measured ink boxes (section 2 of the doc: layout panes x texture alpha), relative to each control's ----
# root pane position, at the control's own 4-player 16:9 variant scale. (x0, x1, y0, y1).
INK = {
    "place": (-41.7, 39.1, -26.7, 34.8),     # position + position_sha, worst-case texture (10th-12th)
    "lap": (-25.9, 21.4, -8.6, 25.4),        # "1/3": current-lap digit (race_null itself), slash, total digit
    "lap_word": (-75.7, 21.4, -8.6, 25.4),   # "LAP 1/3": the LAP texture's ink is only its right 35%
    "item": (-31.5, 31.5, -30.0, 32.25),     # item window: hilight_next's glass box
}
MAP_BOX = 220.0 * 1.3     # map_4 variant: a 220-unit picture at 1.3
MAP_INK = 0.85            # [U] share of the map picture a course outline fills (course-dependent)

PRIORITY = {"place": 0, "item": 1, "lap": 2}   # lower = more important; balloons are handled after the solve
FLOOR = {"place": 11.0, "lap": 11.0, "item": 20.0}  # ink height floor, layer units (26 px at 1080p = 11 units)

# ---- 2. The grid table --------------------------------------------------------------------------------------
# Anchors: ("corner", "top"|"bottom", "outer"|"inner") or ("beside"|"above", other). "outer" = the screen-edge side
# of a mirrored grid (left half: left), or always left in an unmirrored one. Several anchor sets: tried in order,
# the first that fits at full size wins; if none does, the first is shrunk by priority.
ROW = {"item": ("corner", "top", "outer"), "lap": ("corner", "bottom", "outer"), "place": ("beside", "lap")}
STACK = {"item": ("corner", "top", "outer"), "lap": ("corner", "bottom", "outer"), "place": ("above", "lap")}
GAME4P = {"item": ("corner", "top", "outer"), "place": ("corner", "bottom", "outer"), "lap": ("above", "place")}
GAME1P = {"item": ("corner", "top", "outer"), "place": ("corner", "bottom", "outer"), "lap": ("corner", "top", "inner")}
GRIDS = {
    # element = place and item vs their 4P size (doc 71 B); lap_rel / item_rel = relative to that
    "1P": dict(cols=1, rows=1, element=1.6 / 0.9, item_rel=(2.1 / 1.5) / (1.6 / 0.9), lap_rel=(0.8 / 0.6) / (1.6 / 0.9),
               map=0.0, anchors=[GAME1P], word=True, mirror=True, align="centre"),
    "2P": dict(cols=1, rows=2, element=1.2 / 0.9, item_rel=(1.7 / 1.5) / (1.2 / 0.9), lap_rel=(0.7 / 0.6) / (1.2 / 0.9),
               map=0.0, anchors=[GAME1P], word=True, mirror=True, align="centre"),
    "4P": dict(cols=2, rows=2, element=1.0, map=1.0, anchors=[GAME4P], word=True, mirror=True, align="centre"),
    "6 (3x2)": dict(cols=3, rows=2, element=0.80, map=0.50, anchors=[STACK, ROW], word=True, mirror=False, align="outer"),
    "8 (4x2)": dict(cols=4, rows=2, element=0.72, lap_rel=0.85, map=0.55, anchors=[ROW, STACK], word=False, mirror=True,
                    align="outer"),
    "12 (4x3)": dict(cols=4, rows=3, element=0.62, lap_rel=0.85, map=0.45, anchors=[ROW], word=False, mirror=True,
                     align="outer"),
}
MARGIN_SHARE = 0.066  # the game's own 4P lap margin (15 units of a 228-unit quadrant), as a share of cell height
MARGIN_MIN = 6.0      # never closer than this to a screen edge or the divider (layer units)
GAP_SHARE = 0.02      # between two elements, as a share of cell height


def cells(g, halfW, halfH=228.0):
    w, h = 2 * halfW / g["cols"], 2 * halfH / g["rows"]
    for r in range(g["rows"]):
        for c in range(g["cols"]):
            yield r * g["cols"] + c, c, r, (-halfW + c * w, halfH - r * h - h, -halfW + c * w + w, halfH - r * h)


def overlap(a, b, gap):
    return not (a[2] + gap <= b[0] or b[2] + gap <= a[0] or a[3] + gap <= b[1] or b[3] + gap <= a[1])


def solve_cell(g, col, rect, user=1.0):
    """One cell. Returns ({element: (anchor_x, anchor_y, box)}, scales, wanted scales, anchor set index, log)."""
    x0, y0, x1, y1 = rect
    ch = y1 - y0
    m = max(MARGIN_MIN, MARGIN_SHARE * ch)
    gap = GAP_SHARE * ch
    S = (x0 + m, y0 + m, x1 - m, y1 - m)  # the safe rect: one margin at the divider and at the screen edge
    left = col < g["cols"] / 2 if g["mirror"] and g["cols"] > 1 else True
    if g["mirror"] and g["cols"] % 2 == 1 and col == g["cols"] // 2:
        left = True
    ink = dict(INK)
    if g["word"]:
        ink["lap"] = INK["lap_word"]
    want = {"place": g["element"] * user, "item": g["element"] * g.get("item_rel", 1.0) * user,
            "lap": g["element"] * g.get("lap_rel", 1.0) * user}
    mapr = None
    if g["map"] > 0:
        half = MAP_BOX * MAP_INK * g["map"] / 2
        mapr = (-half, -half, half, half)  # mapY = 0 in every grid today

    def layout(anchors, s):
        out = {}

        def put(name, x, edge_y, top, centre_x=None, left_edge=True):
            # left_edge: the ink's left edge goes on x (else its right edge)
            k = s[name]
            b = [v * k for v in ink[name]]
            if centre_x is not None:  # centred on its base, but slid back inside the safe rect (clamp before shrink)
                ax = centre_x - (b[0] + b[1]) / 2
                ax = min(max(ax, S[0] - b[0]), S[2] - b[1])
            else:
                ax = x - b[0] if left_edge else x - b[1]
            ay = edge_y - b[3] if top else edge_y - b[2]
            out[name] = (ax, ay, (ax + b[0], ay + b[2], ax + b[1], ay + b[3]))

        outer, inner = (S[0], S[2]) if left else (S[2], S[0])
        todo = dict(anchors)
        while todo:
            for name, a in list(todo.items()):
                if a[0] == "corner":
                    is_outer = a[2] == "outer"
                    put(name, outer if is_outer else inner, S[3] if a[1] == "top" else S[1], a[1] == "top",
                        left_edge=(left == is_outer))
                elif a[1] in out:
                    base = out[a[1]][2]
                    if a[0] == "beside":   # same bottom line, inward of the base
                        put(name, (base[2] + gap) if left else (base[0] - gap), base[1], False, left_edge=left)
                    else:                  # on top of the base, aligned to its outer edge or its centre
                        cx = (base[0] + base[2]) / 2 if g["align"] == "centre" else None
                        put(name, base[0] if left else base[2], base[3] + gap, False, cx, left_edge=left)
                else:
                    continue
                del todo[name]
        return out

    def problem(out):
        names = sorted(out, key=lambda n: PRIORITY[n])
        for n in names:
            b = out[n][2]
            if b[0] < S[0] - 0.01 or b[2] > S[2] + 0.01 or b[1] < S[1] - 0.01 or b[3] > S[3] + 0.01:
                return n, "margin"
        for i, a in enumerate(names):
            for c in names[i + 1:]:
                if overlap(out[a][2], out[c][2], gap - 0.01):
                    return max(a, c, key=lambda n: PRIORITY[n]), "overlaps " + min(a, c, key=lambda n: PRIORITY[n])
        for n in names[::-1]:
            if mapr and overlap(out[n][2], mapr, gap - 0.01):
                return n, "minimap"
        return None

    # 1. the first anchor set that fits at full size
    for i, anchors in enumerate(g["anchors"]):
        out = layout(anchors, want)
        if problem(out) is None:
            return out, dict(want), want, i, []
    # 2. otherwise the first set, lowest priority shrinks first (3% steps, down to its floor)
    s, log = dict(want), []
    for _ in range(400):
        out = layout(g["anchors"][0], s)
        bad = problem(out)
        if bad is None:
            break
        order = [bad[0]] + [n for n in sorted(out, key=lambda n: -PRIORITY[n]) if n != bad[0]]
        for n in order:
            if (ink[n][3] - ink[n][2]) * s[n] * 0.97 >= FLOOR[n]:
                s[n] *= 0.97
                log.append(f"{n} ({bad[1]})")
                break
        else:
            log.append(f"floors reached: {bad[0]} {bad[1]}")
            break
    return out, s, want, 0, log


def table(halfW, user=1.0):
    rows = []
    for name, g in GRIDS.items():
        worst, sets, why = {}, set(), set()
        for idx, col, row, rect in cells(g, halfW):
            out, s, want, i, log = solve_cell(g, col, rect, user)
            sets.add(i)
            for n in out:
                worst[n] = min(worst.get(n, 9), s[n] / want[n])
            why.update(l.split(" (")[1].rstrip(")") if " (" in l else l for l in log)
        x0, y0, x1, y1 = next(cells(g, halfW))[3]
        rows.append((name, f"{x1 - x0:.0f} x {y1 - y0:.0f}", f"{max(MARGIN_MIN, MARGIN_SHARE * (y1 - y0)):.0f}",
                     sorted(sets), want_scales(g, user), worst, sorted(why)))
    return rows


def want_scales(g, user):
    return (g["element"] * user, g["element"] * g.get("item_rel", 1.0) * user, g["element"] * g.get("lap_rel", 1.0) * user)


def print_tables():
    names = ["ROW", "STACK"]
    for label, halfW in (("16:9 (832 x 456 layer)", 416.0), ("the user's 2560x1360 window (Hor+: 858 x 456)", 228.0 * 2560 / 1360)):
        for user in (0.85, 1.0, 1.2, 1.4):
            print(f"\n#### {label}, HUD size {user:.0%}\n")
            print("| Grid | Cell | Margin | Place / item / lap (x 4P) | Anchor set used | Kept after the solve (worst cell) | Why |")
            print("|---|---|---|---|---|---|---|")
            for name, cell, m, sets, (ps, it, ls), worst, why in table(halfW, user):
                kept = ", ".join(f"{n} {v:.0%}" for n, v in sorted(worst.items(), key=lambda kv: PRIORITY[kv[0]]))
                g = GRIDS[name]
                used = "/".join(("row" if g["anchors"][i] is ROW else "stack" if g["anchors"][i] is STACK else "game")
                                for i in sets)
                print(f"| {name} | {cell} | {m} | {ps:.2f} / {it:.2f} / {ls:.2f} | {used} | {kept} | {', '.join(why) or '-'} |")


def game4p():
    # The game's own CtrlRace*_4_0 variants (16:9), quadrant 0 = x -416..0, y 0..228
    pos = {"item": (-350, 180), "place": (-330, 45), "lap": (-325, 90)}
    g = GRIDS["4P"]
    out, s, want, i, log = solve_cell(g, 0, (-416.0, 0.0, 0.0, 228.0))
    print("| Element | Game 4P ink box (from left, from bottom) | Solver | Difference in x / y |")
    print("|---|---|---|---|")
    for n, (x, y) in pos.items():
        b = INK["lap_word" if n == "lap" else n]
        gb = (x + b[0], y + b[2], x + b[1], y + b[3])
        sb = out[n][2]
        print(f"| {n} | x {gb[0] + 416:.0f}..{gb[2] + 416:.0f}, y {gb[1]:.0f}..{gb[3]:.0f} | "
              f"x {sb[0] + 416:.0f}..{sb[2] + 416:.0f}, y {sb[1]:.0f}..{sb[3]:.0f} | {sb[0] - gb[0]:+.0f} / {sb[1] - gb[1]:+.0f} |")


def overlay(inp, outp, grid="12 (4x3)"):
    from PIL import Image, ImageDraw
    im = Image.open(inp).convert("RGB")
    W, H = im.size
    halfH = 228.0
    halfW = halfH * W / H
    g = GRIDS[grid]
    d = ImageDraw.Draw(im)
    px = lambda x, y: ((x + halfW) / (2 * halfW) * W, (halfH - y) / (2 * halfH) * H)
    colour = {"place": (255, 60, 60), "lap": (60, 220, 255), "item": (255, 220, 0)}
    for idx, c, r, rect in cells(g, halfW):
        x0, y0, x1, y1 = rect
        m = max(MARGIN_MIN, MARGIN_SHARE * (y1 - y0))
        d.rectangle([px(x0 + m, y1 - m), px(x1 - m, y0 + m)], outline=(255, 255, 255), width=1)
        out, s, want, i, log = solve_cell(g, c, rect)
        for n, (ax, ay, b) in out.items():
            d.rectangle([px(b[0], b[3]), px(b[2], b[1])], outline=colour[n], width=3)
    if g["map"]:
        half = MAP_BOX * MAP_INK * g["map"] / 2
        d.rectangle([px(-half, half), px(half, -half)], outline=(255, 128, 255), width=2)
    im.save(outp)


if __name__ == "__main__":
    if len(sys.argv) > 3 and sys.argv[1] == "overlay":
        overlay(sys.argv[2], sys.argv[3], sys.argv[4] if len(sys.argv) > 4 else "12 (4x3)")
    elif len(sys.argv) > 1 and sys.argv[1] == "game4p":
        game4p()
    else:
        print_tables()
