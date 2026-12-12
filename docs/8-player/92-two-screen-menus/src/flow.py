from compose import *

O = os.path.join(HERE, 'out')
steps = [
    ('Controller Registration', load('hd12', 660), 'shared', 'game'),
    ('How many screens?', Image.open(os.path.join(O, 'a1-how-many-screens.png')), 'shared', 'new'),
    ('Screen Settings', Image.open(os.path.join(O, 'b2-screen-settings-12.png')), 'shared', 'new'),
    ('VS / Battle', load('hd6', 660), 'shared', 'game'),
    ('Solo / Team Race', load('hd12', 900), 'shared', 'game'),
    ('Characters', Image.open(os.path.join(O, 'c1-characters-tv1.png')), 'per TV', 'changed'),
    ('Team Settings', load('hd6', 1350), 'per TV', 'game'),
    ('Check Teams', load('hd12', 2040), 'shared', 'game'),
    ('Vehicles', Image.open(os.path.join(O, 'c2-vehicles-tv1.png')), 'per TV', 'changed'),
    ('Drift', Image.open(os.path.join(O, 'c3-drift-tv1.png')), 'per TV', 'changed'),
    ('Cups / Courses', load('hd6', 1950), 'shared', 'game'),
    ('Race (doc 91)', Image.open('C:/Users/Mason/AppData/Roaming/Claude/side-session-notes/local_95fc6cde-1d56-4ab2-bc40-b70443e99ca0/dual-display/12p-step001200.png').convert('RGB'), 'split', 'game'),
]
tw, th = 400, 225
cols = 4
pad = 40
S = Image.new('RGB', (cols * (tw + pad) + pad, 3 * (th + 120) + 90), (24, 24, 28))
d = ImageDraw.Draw(S)
d.text((pad, 24), 'Two TVs: the menu flow (12 players). Shared pages show the same picture on both TVs; per-TV pages show each TV its own players.',
       font=ImageFont.truetype(FONT, 24), fill=(230, 230, 230))
TAG = {'new': ((255, 90, 190), 'NEW'), 'changed': ((90, 200, 255), 'CHANGED'), 'game': ((150, 150, 150), "GAME'S")}
for i, (name, im, mode, kind) in enumerate(steps):
    c, r = i % cols, i // cols
    x, y = pad + c * (tw + pad), 80 + r * (th + 120)
    t = im.copy(); t = t.resize((tw, th) if t.width / t.height < 2.5 else (tw, int(tw * t.height / t.width)), Image.LANCZOS)
    if mode == 'per TV':
        S.paste(dim(t, 0.5), (x + 14, y + 10)); S.paste(t, (x, y))
        d.text((x + tw - 8, y + th - 8), 'x2', font=ImageFont.truetype(FONT, 30), fill=(255, 255, 255), anchor='rs', stroke_width=3, stroke_fill=(0, 0, 0))
    else:
        S.paste(t, (x, y + (th - t.height) // 2))
    col, word = TAG[kind]
    d.text((x, y + th + 22), '%d. %s' % (i + 1, name), font=ImageFont.truetype(FONT, 26), fill=(255, 255, 255))
    d.text((x, y + th + 58), '%s  |  %s' % (word, mode), font=ImageFont.truetype(FONT, 20), fill=col)
    if c < cols - 1 and i < len(steps) - 1:
        ax = x + tw + 8; ay = y + th // 2
        d.polygon([(ax, ay - 12), (ax, ay + 12), (ax + 22, ay)], fill=(200, 200, 255))
S.save(os.path.join(O, 'a0-flow.png'))
print(S.size)
