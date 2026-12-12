from compose import *

def arrow_parts(p):
    """The vehicle page's own left / right buttons (player 10's, hd12 2250), recoloured to player p."""
    src = load('hd12', 2250)
    l = src.crop((1296, 672, 1338, 742)); r = src.crop((1660, 672, 1702, 742))
    return hue_shift(l, COL[p]), hue_shift(r, COL[p])

def page_base(title_text, hint):
    im = load('hd6', 1470)          # empty page with the flag (Check Teams fading in)
    title(im, title_text)
    band(im, hint)
    return im

def panel(im, cx, tv, players, choosing, per_row, scale, top=150, h=None, cap=6):
    d = ImageDraw.Draw(im, 'RGBA')
    bw, bh = int(229 * scale), int(232 * scale)
    gap = 18
    rows = 2
    pw = per_row * bw + (per_row - 1) * gap + 70
    ph = h or (70 + rows * bh + gap + 40)
    x0, y0 = cx - pw // 2, top
    # new part: a quiet frame like the game's Revise button (dark fill, thin dim-gold line)
    d.rounded_rectangle((x0, y0, x0 + pw, y0 + ph), radius=10, fill=(0, 0, 0, 120), outline=(150, 135, 40, 255), width=3)
    # header: TV glyph + "Screen n", white with the game's dark outline
    tv_glyph(d, (x0 + 60, y0 + 38), tv, (255, 255, 255), 0.9)
    d.text((x0 + 108, y0 + 52), 'Screen %d' % tv, font=F(30), fill=(255, 255, 255), anchor='ls', stroke_width=4, stroke_fill=(30, 25, 10))
    d.text((x0 + pw - 24, y0 + 52), '%d / %d' % (len(players), cap), font=F(24), fill=(200, 200, 200), anchor='rs', stroke_width=3, stroke_fill=(30, 25, 10))
    gx = cx - (per_row * bw + (per_row - 1) * gap) // 2
    gy = y0 + 78
    for i, p in enumerate(players):
        c, r = i % per_row, i // per_row
        x, y = gx + c * (bw + gap), gy + r * (bh + gap)
        box = ctrl_box(p).resize((bw, bh), Image.LANCZOS)
        if p in choosing:
            box = dim(box, 0.6)
        im.paste(box, (x, y))
        if p in choosing:
            l, rr = arrow_parts(p)
            s = bh * 0.42 / l.height
            l = l.resize((int(l.width * s), int(l.height * s)), Image.LANCZOS); rr = rr.resize(l.size, Image.LANCZOS)
            im.paste(l, (x - l.width + 6, y + (bh - l.height) // 2))
            im.paste(rr, (x + bw - 6, y + (bh - rr.height) // 2))
    return (x0, y0, x0 + pw, y0 + ph)

def ok_bar(im, y, w=860, lit=False):
    bar = load('hd6', 1530).crop((380, 738, 1542, 890))
    bar = bar.resize((w, int(bar.height * w / bar.width)), Image.LANCZOS)
    if not lit:
        bar = dim(bar, 0.45)
    im.paste(bar, ((W - w) // 2, y))

def screen_settings(n):
    im = page_base('Screen Settings', 'Choose a TV with the Control Stick, then press A.')
    if n == 12:
        s1, s2, choosing, per_row, sc = [1, 2, 3, 4, 5, 6], [7, 8, 9, 10, 11, 12], {6, 9}, 3, 0.72
        top = 150
    else:
        s1, s2, choosing, per_row, sc = [1, 2, 3, 4], [5, 6, 7, 8], {4}, 2, 0.72
        top = 150
    cap = 6 if n == 12 else 4
    a = panel(im, 490, 1, s1, choosing, per_row, sc, top=top, cap=cap)
    b = panel(im, 1430, 2, s2, choosing, per_row, sc, top=top, cap=cap)
    ok_bar(im, max(a[3], b[3]) + 22, lit=False)
    sz = int(229 * sc)
    save(im, 'b%d-screen-settings-%d' % (1 if n == 8 else 2, n),
         ['mockup, doc 92 | shared page, same picture on both TVs',
          'boxes: Controller Registration (hd12 660) at x%.2f = %d x %d px; arrows: Vehicles page' % (sc, sz, int(232 * sc)),
          'OK bar: Check Teams (dim until everyone has pressed A); new: panels, "Screen n" headers'])

def how_many_screens():
    im = load('hd6', 660)            # Multiplayer: VS / Battle, settled
    title(im, 'Multiplayer (12P)')
    band(im, 'Players split across two TVs, 6 on each.')
    # the two picture buttons: top (384,193)-(1536,507) chosen, bottom (442,541)-(1478,823)
    one = Image.open('C:/Users/Mason/AppData/Roaming/Claude/side-session-notes/local_95fc6cde-1d56-4ab2-bc40-b70443e99ca0/twelve-m3/finish-12screens.png').convert('RGB')
    two = Image.open('C:/Users/Mason/AppData/Roaming/Claude/side-session-notes/local_95fc6cde-1d56-4ab2-bc40-b70443e99ca0/dual-display/12p-step001200.png').convert('RGB')
    flag = load('hd6', 1470)
    def fill(box, pic, word, chosen):
        x0, y0, x1, y1 = box
        w, h = x1 - x0, y1 - y0
        inner = flag.crop(box)                       # the flag behind, as the game's buttons show it
        p = pic.copy(); p.thumbnail((10000, h))
        if p.width < w * 0.7: p = pic.resize((int(w * 0.7), h), Image.LANCZOS)
        p = p.crop((0, 0, min(p.width, w), h))
        alpha = np.clip(1.25 - np.linspace(0, 1, p.width) * 1.4, 0, 1) * 255
        m = Image.fromarray(np.repeat(alpha[None, :], h, axis=0).astype(np.uint8))
        inner.paste(p, (0, 0), m)
        if not chosen: inner = dim(inner, 0.55)
        im.paste(inner, (x0, y0))
        d = ImageDraw.Draw(im)
        d.text((x0 + w // 2 + 40, y0 + h // 2), word, font=F(50 if chosen else 44), anchor='mm',
               fill=(255, 255, 255) if chosen else (200, 190, 170), stroke_width=6, stroke_fill=(90, 60, 10))
    # keep the game's frames: fill only inside them (4 px in)
    fill((390, 199, 1530, 501), two, 'Two Screens', True)
    fill((448, 547, 1472, 817), one, 'One Screen', False)
    save(im, 'a1-how-many-screens', ['mockup, doc 92 | the Multiplayer page (hd6 660) with new pictures and words',
                                     'buttons 1146 x 314 and 1036 x 282 px, as the game\'s VS / Battle'])

if __name__ == '__main__':
    screen_settings(12); screen_settings(8); how_many_screens()
