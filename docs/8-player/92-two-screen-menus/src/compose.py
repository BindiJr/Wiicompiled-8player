"""Two-screen menu mockups (doc 92), one 1920x1080 picture per TV.

Every page starts from a frame the game drew (Mark, MKW_TEST_RESOLUTION=3, 2675x1368 scaled to 1920x1080):
  hd6/   6 players in Team VS: what one TV of a 12-player game would show today
  hd12/  12 players in Team VS
  p12/   12 players at the game's own 892x456 (the drift page, which the HD run stopped before)
Game parts are moved or scaled, never redrawn. New parts (the TV labels, the waiting line, the panels on Screen
Settings) are drawn here in Arial Rounded MT Bold, standing in for the game's font, and listed in doc 92 section 4.
"""
from PIL import Image, ImageDraw, ImageFont, ImageFilter, ImageEnhance
import numpy as np, os, colorsys

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, 'out')
os.makedirs(OUT, exist_ok=True)
FONT = 'C:/Windows/Fonts/ARLRDBD.TTF'
W, H = 1920, 1080
GREY = (112, 112, 112)

def F(cap): return ImageFont.truetype(FONT, int(round(cap / 0.716)))

def load(src, n):
    p = os.path.join(HERE, src, '%d.png' % n)
    if not os.path.exists(p):  # p12: convert on first use
        b = 'D:/mariokart_8_player/two-screen-caps-mark/p12/tsm12cap/frame-%06d.bmp' % n
        Image.open(b).convert('RGB').resize((W, H), Image.LANCZOS).save(p)
    im = Image.open(p).convert('RGB')
    fix_seam(im)
    return im

def fix_seam(im):
    """A 1-pixel grey line at x 534 in the title bar of every frame at MKW_TEST_RESOLUTION=3 (not in the game at 1x)."""
    a = np.array(im)
    a[:140, 532:538] = a[:140, 530:531]
    im.paste(Image.fromarray(a))

def title(im, text, tv=None):
    """The page title (the game's: grey, x 94, 43 px capitals). Wipes the old one from the empty page first."""
    clean = load('hd6', 600)
    im.paste(clean.crop((0, 0, 700, 128)), (0, 0))
    d = ImageDraw.Draw(im)
    d.text((94, 114), text, font=F(41), fill=GREY, anchor='ls', stroke_width=2, stroke_fill=(255, 255, 255))
    if tv:
        x = 94 + d.textlength(text, font=F(41)) + 34
        tv_glyph(d, (x + 32, 96), tv, GREY, 1.0)

def tv_glyph(d, c, n, col, s=1.0):
    x, y = c
    w, h = 64 * s, 42 * s
    d.rounded_rectangle((x - w / 2, y - h / 2, x + w / 2, y + h / 2), radius=6 * s, outline=col, width=max(2, int(5 * s)))
    d.line((x - 14 * s, y + h / 2 + 8 * s, x + 14 * s, y + h / 2 + 8 * s), fill=col, width=max(2, int(5 * s)))
    d.text((x, y + 2 * s), str(n), font=F(24 * s), fill=col, anchor='mm')

def band(im, text, size=34):
    """The bottom bar's instruction band (the game's, rows 925-992) with new text, right-aligned at x 1820."""
    src = np.array(load('hd12', 660)); a = np.array(im)
    rows = slice(922, 994)
    a[rows, 560:] = src[rows, 560:]
    a[rows, 900:1905] = src[rows, 1905:1906]  # wipe the old text with the band's own colour
    im.paste(Image.fromarray(a))
    d = ImageDraw.Draw(im)
    d.text((1820, 976), text, font=F(size), fill=(255, 255, 255), anchor='rs', stroke_width=4, stroke_fill=(40, 30, 60))

def hue_shift(img, rgb, box=None):
    """Recolour the coloured parts of a game part to a player's colour (keeps its light and shade)."""
    a = np.array(img.convert('RGB')).astype(float) / 255
    mx, mn = a.max(2), a.min(2); sat = (mx - mn) / np.maximum(mx, 1e-3)
    h, s, v = colorsys.rgb_to_hsv(*[c / 255 for c in rgb])
    out = a.copy()
    m = sat > 0.35
    if box is not None:
        mm = np.zeros_like(m); x0, y0, x1, y1 = box; mm[y0:y1, x0:x1] = True; m &= mm
    lum = mx[m]
    tgt = np.array(colorsys.hsv_to_rgb(h, max(s, 0.15) * 0.9, 1.0))
    if s < 0.1:  # white / black players: grey plates
        tgt = np.array([v, v, v]) if v > 0.5 else np.array([0.35, 0.35, 0.35])
    out[m] = lum[:, None] * tgt[None, :]
    res = Image.fromarray((np.clip(out, 0, 1) * 255).astype(np.uint8))
    if img.mode == 'RGBA': res.putalpha(img.split()[3])
    return res

def dim(img, f=0.55):
    return ImageEnhance.Brightness(img).enhance(f)

def arrows(d, box, col, size=22, gap=10):
    x0, y0, x1, y1 = box; cy = (y0 + y1) / 2
    for left in (True, False):
        x = x0 - gap - size * 0.6 if left else x1 + gap + size * 0.6
        pts = [(x + size * 0.6, cy - size), (x + size * 0.6, cy + size), (x - size * 0.6, cy)] if left else \
              [(x - size * 0.6, cy - size), (x - size * 0.6, cy + size), (x + size * 0.6, cy)]
        d.polygon(pts, fill=col, outline=(255, 255, 255))

COL = {1: (235, 215, 30), 2: (40, 120, 255), 3: (235, 40, 40), 4: (40, 200, 70), 5: (150, 80, 230),
       6: (255, 140, 20), 7: (20, 190, 180), 8: (255, 90, 190), 9: (150, 95, 50), 10: (160, 230, 30),
       11: (235, 235, 235), 12: (60, 60, 60)}

# ---- parts cut from the game's frames -------------------------------------------------------------------------
def ctrl_box(p):
    """Player p's Controller Registration box (hd12 frame 660: 4 x 3, 253 px apart, 237 down)."""
    c, r = (p - 1) % 4, (p - 1) // 4
    x0, y0 = 113 + 253.5 * c, 188 + 236.5 * r
    return load('hd12', 660).crop((int(x0), int(y0), int(x0 + 229), int(y0 + 232)))

# Check Teams plates (hd6 frame 1530): left column x 285-842, right 1073-1632; rows from y 158, 95 apart, 89 tall.
PLATE_AT = {'Mario': ('L', 0), 'Yoshi': ('L', 1), 'Donkey Kong': ('L', 2), 'Koopa Troopa': ('L', 3), 'Peach': ('L', 4),
            'Luigi': ('L', 5), 'Toad': ('R', 0), 'Wario': ('R', 1), 'Baby Mario': ('R', 2), 'Baby Peach': ('R', 3),
            'Bowser': ('R', 4), 'Waluigi': ('R', 5)}
def plate(name, p=None, lit=True):
    side, row = PLATE_AT[name]
    x0 = 280 if side == 'L' else 1068
    y0 = 156 + 95 * row
    im = load('hd6', 1530).crop((x0, y0, x0 + 566, y0 + 93))
    if p is not None:
        im = hue_shift(im, COL[p], box=(78, 0, 566, 93))
    if not lit:
        im = dim(im, 0.5)
    return im

# 12-player vehicle cards (hd12 frame 2250): rows 125.5 apart from y 205; left: kart x 40-200, box 218-625;
# right: box 1295-1702, kart 1715-1885.
def kart_card(p, src=('hd12', 2250), y0=205.0, pitch=125.5):
    row = (p - 1) // 2
    cy = y0 + pitch * row
    left = p % 2 == 1
    box = (36, int(cy - 62), 630, int(cy + 62)) if left else (1292, int(cy - 62), 1890, int(cy + 62))
    return load(*src).crop(box), left

def paste(im, part, xy, scale=1.0):
    if scale != 1.0:
        part = part.resize((int(part.width * scale), int(part.height * scale)), Image.LANCZOS)
    if part.mode == 'RGBA':
        im.paste(part, (int(xy[0]), int(xy[1])), part)
    else:
        im.paste(part, (int(xy[0]), int(xy[1])))
    return part.size

# ---- the other TV's strip ---------------------------------------------------------------------------------------
STRIP_Y = 826            # top of the strip: below the last card row (~815 at 6 players), above the bottom bar
STRIP_H = 64

def strip(im, tv, items):
    """items: one game part per player of the other TV, already in its state (lit = picked, dim = choosing)."""
    d = ImageDraw.Draw(im)
    # label: TV glyph + number, in the game's light purple accent
    tv_glyph(d, (58, STRIP_Y + STRIP_H / 2 - 4), tv, (200, 200, 255), 0.9)
    x = 110
    wslot = (1905 - x - 5 * 10) / 6
    for part in items:
        s = min(wslot / part.width, STRIP_H / part.height)
        q = part.resize((int(part.width * s), int(part.height * s)), Image.LANCZOS)
        paste(im, q, (x + (wslot - q.width) / 2, STRIP_Y + (STRIP_H - q.height) / 2))
        x += wslot + 10
    return wslot

TV2_CHARS = {7: 'Toad', 8: 'Koopa Troopa', 9: 'Luigi', 10: 'Yoshi', 11: 'Peach', 12: 'Wario'}  # hd12's picks for 7-12
TV1_CHARS = {1: 'Mario', 2: 'Toad', 3: 'Yoshi', 4: 'Wario', 5: 'Donkey Kong', 6: 'Koopa Troopa'}  # hd6's picks

def note(im, lines):
    d = ImageDraw.Draw(im)
    f = ImageFont.truetype('C:/Windows/Fonts/consola.ttf', 17)
    y = 4
    for t in lines:
        d.text((1914, y), t, font=f, fill=(255, 60, 170), anchor='ra', stroke_width=3, stroke_fill=(0, 0, 0))
        y += 20

def save(im, name, notes=()):
    if notes: note(im, notes)
    im.save(os.path.join(OUT, name + '.png'))
    print('wrote', name)

def row_part(p, src, xl, xr, half=46, y0=208.0, pitch=125.4):
    """Player p's part of a 12-player pick page row: x range xl (odd players, left) or xr (even, right)."""
    cy = y0 + pitch * ((p - 1) // 2)
    x0, x1 = xl if p % 2 == 1 else xr
    return load(*src).crop((x0, int(cy - half), x1, int(cy + half)))
