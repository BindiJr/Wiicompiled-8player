"""Build the menu archives our own menu data needs (docs/8-player/92-two-screen-menus.md section 7).

Reads the user's own disc menu archive (Scene/UI/MenuMulti.szs under the extracted DATA/files folder), adds our
control files, and writes the archive into a mods folder that MKW_MODS_DIR loads (doc 51 section 4). Nintendo's
files never go in the repo: only the changes below do.

    python tools/ui-assets/build_ui_assets.py --data "%LOCALAPPDATA%/Programs/WiiCompiled/GameAssets/DATA" \
        --out D:/mods                      # writes D:/mods/12p-menu-data/Scene/UI/MenuMulti.szs
    then run the game with MKW_MODS_DIR=D:/mods MKW_MENU_LAYOUT_DATA=1

What it adds (the prototype, Dec 12):
    button/ctrl/TeamSelect_12.brctr   players 5-12's Red / Blue team buttons, stacked (Red above Blue) instead of
                                      side by side; made from the game's TeamSelect_4.brctr with new positions.
"""
import argparse
import os
import sys

import re

from formats import (bmg_add, bmg_decode, bmg_encode, brctr_decode, brctr_encode, u8_find, u8_put, u8_read, u8_write,
                     yaz0_decode, yaz0_encode)

HERE = os.path.dirname(os.path.abspath(__file__))
TEXTS_H = os.path.join(HERE, '..', '..', 'runtime', 'src', 'hle', 'eight_view', 'menu_bmg_texts.h')
TEXT_ARCHIVES = [a + '_' + lang for a in ('Title', 'MenuMulti', 'MenuSingle') for lang in 'UMQ']


def team_select_12(team4):
    """Players 5-12's team buttons: the game's TeamSelect_4 with Red above Blue at 0.8 size."""
    d = brctr_decode(team4)
    for v in d['variants']:
        y = 24.0 if v['name'] == 'ButtonRed' else -24.0
        for place in ('place_4_3', 'place_16_9'):
            v[place].update(x=0.0, y=y, sx=0.8, sy=0.8)
    return brctr_encode(d)


def menu_texts():
    """(id, style, text) from menu_bmg_texts.h, the table the game code uses."""
    src = open(TEXTS_H, encoding='utf-8').read()
    marker = re.search(r'kMenuBmgMarker = "([^"]+)"', src).group(1)
    return marker, [(int(a), int(b), c) for a, b, c in re.findall(r'\{(\d+), (\d+), "((?:[^"\\]|\\.)*)"\}', src)]


def add_texts(root, marker, texts):
    """Our texts into message/Menu.bmg, with each style message's attributes; "#4P:<n>" is the style text with its
    leading 4 replaced (it keeps the game's size tag)."""
    node = u8_find(root, 'message/Menu.bmg')
    d = bmg_decode(node.data)
    by_id = {m['id']: m for m in d['messages']}
    for mid, style, text in texts:
        st = by_id.get(style)
        if text.startswith('#4P:'):
            if st is None or not st['text'].startswith('4'):
                raise ValueError('style message %d is not the "4 Players" text' % style)
            text = text[4:] + st['text'][1:]
        bmg_add(d, mid, text, st['attr'] if st else None)
    node.data = bmg_encode(d)
    u8_put(root, marker, b'WiiCompiled 12-Player menu texts, menu_bmg_texts.h\n')


def write_archive(out_dir, name, root):
    raw = u8_write(root)
    packed = yaz0_encode(raw)
    assert yaz0_decode(packed) == raw
    dst = os.path.join(out_dir, name + '.szs')
    open(dst, 'wb').write(packed)
    print('wrote %s (%d bytes, %d unpacked)' % (dst, len(packed), len(raw)))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True, help='the extracted disc DATA folder (dvd_root)')
    ap.add_argument('--out', required=True, help='the mods folder (MKW_MODS_DIR)')
    ap.add_argument('--mod', default='12p-menu-data')
    a = ap.parse_args()
    ui = os.path.join(a.data, 'files', 'Scene', 'UI')
    dst_dir = os.path.join(a.out, a.mod, 'Scene', 'UI')
    os.makedirs(dst_dir, exist_ok=True)
    root = u8_read(yaz0_decode(open(os.path.join(ui, 'MenuMulti.szs'), 'rb').read()))
    team4 = u8_find(root, 'button/ctrl/TeamSelect_4.brctr')
    u8_put(root, 'button/ctrl/TeamSelect_12.brctr', team_select_12(team4.data))
    write_archive(dst_dir, 'MenuMulti', root)
    marker, texts = menu_texts()
    for name in TEXT_ARCHIVES:
        root = u8_read(yaz0_decode(open(os.path.join(ui, name + '.szs'), 'rb').read()))
        add_texts(root, marker, texts)
        write_archive(dst_dir, name, root)


if __name__ == '__main__':
    sys.exit(main())
