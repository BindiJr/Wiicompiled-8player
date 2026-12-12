from compose import *

PICK_NOTE = 'mockup, doc 92 | game frame: 6 players (hd6 %d) + strip of the other TV'

# ---- (c) one TV's character select: own 6 as the game draws them at 6 players, the other TV in the strip ------
def characters():
    im = load('hd6', 1230)
    title(im, 'Characters', tv=1)
    picked = {7: True, 8: False, 9: True, 10: True, 11: False, 12: True}
    items = [plate(TV2_CHARS[p], p, lit=picked[p]) for p in range(7, 13)]
    w = strip(im, 2, items)
    save(im, 'c1-characters-tv1', [PICK_NOTE % 1230, 'strip slot %d px, plate %d x %d px, name ~24 px caps' % (w, w, int(w * 93 / 566))])

def vehicles():
    im = load('hd6', 1620)
    title(im, 'Vehicles', tv=1)
    items = []
    for p in range(7, 13):
        items.append(row_part(p, ('hd12', 2250), (214, 632), (1288, 1708), half=40, y0=205.0, pitch=125.5))
    w = strip(im, 2, items)
    save(im, 'c2-vehicles-tv1', [PICK_NOTE % 1620, "strip: 7-12's name boxes from the 12-player page (hd12 2250)"])

def drift(n=1800, src=('p12', 2490), name='c3-drift-tv1', waiting=False):
    im = load('hd6', n)
    title(im, 'Drift', tv=1)
    items = []
    for p in range(7, 13):
        items.append(row_part(p, src, (228, 812), (1120, 1704), half=46))
    strip(im, 2, items)
    notes = [PICK_NOTE % n, 'strip: the 12-player drift cards for 7-12 (p12 %d, 892 px frame)' % src[1]]
    if waiting:
        wait_bar(im)
        notes.append('waiting: Check Teams OK bar, dimmed, with new text')
    save(im, name, notes)

def wait_bar(im):
    """All of this TV's players have picked: the game's long OK bar (Check Teams) without its OK, the new line on it."""
    bar = load('hd6', 1530).crop((380, 738, 1542, 890))
    bar = dim(bar, 0.85)
    bw, bh = 640, 96
    bar = bar.resize((bw, bh), Image.LANCZOS)
    x, y = (W - bw) // 2, 600
    # the bar's own 'OK' sits in its middle: wipe it with the bar's own stripes from its left end
    a = np.array(bar)
    a[10:bh - 10, int(bw * 0.3):int(bw * 0.7)] = a[10:bh - 10, 12:12 + int(bw * 0.7) - int(bw * 0.3)]
    bar = Image.fromarray(a)
    im.paste(bar, (x, y))
    d = ImageDraw.Draw(im)
    d.text((W // 2, y + bh // 2 + 2), 'Waiting for Screen 2', font=F(32), fill=(255, 255, 255), anchor='mm',
           stroke_width=5, stroke_fill=(70, 55, 10))

if __name__ == '__main__':
    characters(); vehicles(); drift()
    drift(n=1860, src=('p12', 2370), name='d1-waiting-tv1', waiting=True)
