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

from formats import brctr_decode, brctr_encode, u8_find, u8_put, u8_read, u8_write, yaz0_decode, yaz0_encode


def team_select_12(team4):
    """Players 5-12's team buttons: the game's TeamSelect_4 with Red above Blue at 0.8 size."""
    d = brctr_decode(team4)
    for v in d['variants']:
        y = 24.0 if v['name'] == 'ButtonRed' else -24.0
        for place in ('place_4_3', 'place_16_9'):
            v[place].update(x=0.0, y=y, sx=0.8, sy=0.8)
    return brctr_encode(d)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True, help='the extracted disc DATA folder (dvd_root)')
    ap.add_argument('--out', required=True, help='the mods folder (MKW_MODS_DIR)')
    ap.add_argument('--mod', default='12p-menu-data')
    a = ap.parse_args()
    src = os.path.join(a.data, 'files', 'Scene', 'UI', 'MenuMulti.szs')
    root = u8_read(yaz0_decode(open(src, 'rb').read()))
    team4 = u8_find(root, 'button/ctrl/TeamSelect_4.brctr')
    u8_put(root, 'button/ctrl/TeamSelect_12.brctr', team_select_12(team4.data))
    raw = u8_write(root)
    assert u8_find(u8_read(raw), 'button/ctrl/TeamSelect_12.brctr') is not None
    dst_dir = os.path.join(a.out, a.mod, 'Scene', 'UI')
    os.makedirs(dst_dir, exist_ok=True)
    dst = os.path.join(dst_dir, 'MenuMulti.szs')
    packed = yaz0_encode(raw)
    assert yaz0_decode(packed) == raw
    open(dst, 'wb').write(packed)
    print('wrote %s (%d bytes, %d unpacked)' % (dst, len(packed), len(raw)))


if __name__ == '__main__':
    sys.exit(main())
