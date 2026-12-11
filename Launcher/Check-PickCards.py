# Pick-page check (doc 85): no figure may reach across the gap between two cards. For each side's picture column and
# each boundary between rows, the gutter's middle rows must be background only.
# Usage: python Check-PickCards.py <capture.bmp> <players> [chars|karts]
# The capture is a MKW_CAPTURE_FRAMES frame of the character select (chars) or the vehicle / drift select (karts),
# 456 lines high (892 wide at 16:9, 1170 at 21:9). Exit code 1 when a gap is crossed.
import sys, math
from PIL import Image
f, n = sys.argv[1], int(sys.argv[2]); page = sys.argv[3] if len(sys.argv) > 3 else 'chars'
im = Image.open(f).convert('RGB'); W, H = im.size; px = im.load()
half = 304.0 * W / 892.0; rows = (n + 1) // 2; pitch = 318.0 / rows; h = pitch - 6
outer = half - 7; width = outer - 138
if page == 'chars':
    pw = max(0, min(0.4 * width, width - 107 * 0.73 - 6)); k = min((pw - 4) / 135, (h - 4) / 166); pw = k * 135 + 4
else:
    pw = 0.4 * width; k = min((pw - 4) / 120, (h - 4) / 92); pw = k * 120 + 4
def X(x): return int(W / 2 + x * 892.0 / 608.0)
def fig(c):
    mx, mn = max(c), min(c); return mx > 110 or (mx - mn) > 50
bad = 0
for side, (x0, x1) in (('left', (X(-outer) - 4, X(-outer + pw) + 4)), ('right', (X(outer - pw) - 4, X(outer) + 4))):
    for r in range(1, rows):
        y = int(round(228 - (168 - pitch * r)))
        cnt = sum(1 for yy in (y - 1, y, y + 1) for x in range(max(0, x0), min(W, x1)) if fig(px[x, yy]))
        if cnt > 6:
            bad += 1; print(f'  OVERLAP {side} between rows {r} and {r + 1}: {cnt} figure pixels in the gap (y={y})')
print(('FAIL' if bad else 'PASS'), f, f'{n} players', page, f'{bad} gaps crossed')
sys.exit(1 if bad else 0)
