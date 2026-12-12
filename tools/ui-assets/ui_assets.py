"""Unpack a menu archive into editable files and pack it back (docs/8-player/92-two-screen-menus.md section 7).

    python tools/ui-assets/ui_assets.py unpack <DATA>/files/Scene/UI/MenuMulti.szs work/MenuMulti
    (edit work/MenuMulti/button/ctrl/TeamSelect_4.brctr.json, add files, ...)
    python tools/ui-assets/ui_assets.py pack work/MenuMulti mods/my-mod/Scene/UI/MenuMulti.szs

Control (.brctr), layout (.brlyt) and message (.bmg) files come out as <name>.json (formats.py); every other file
(textures, animations, fonts) as it is. `_order.txt` keeps the archive's file order; new files go at the end of
their folder. Unpacked game files are the user's own: keep them out of the repo (they stay in the work folder).
"""
import argparse
import json
import os
import sys

from formats import DECODERS, Node, u8_files, u8_put, u8_read, u8_write, yaz0_decode, yaz0_encode


def unpack(src, dst):
    root = u8_read(yaz0_decode(open(src, 'rb').read()))
    order = []
    for path, node in u8_files(root):
        order.append(path)
        out = os.path.join(dst, *path.split('/'))
        os.makedirs(os.path.dirname(out), exist_ok=True)
        ext = os.path.splitext(path)[1]
        if ext in DECODERS:
            with open(out + '.json', 'w', encoding='utf-8') as f:
                json.dump(DECODERS[ext][0](node.data), f, indent=1, ensure_ascii=False)
        else:
            open(out, 'wb').write(node.data)
    open(os.path.join(dst, '_order.txt'), 'w').write('\n'.join(order) + '\n')
    print('unpacked %d files to %s' % (len(order), dst))


def pack(src, dst):
    order_file = os.path.join(src, '_order.txt')
    order = open(order_file).read().split() if os.path.exists(order_file) else []
    found = []
    for base, _, files in os.walk(src):
        for f in files:
            rel = os.path.relpath(os.path.join(base, f), src).replace(os.sep, '/')
            if rel == '_order.txt':
                continue
            if rel.endswith('.json') and os.path.splitext(rel[:-5])[1] in DECODERS:
                rel = rel[:-5]
            found.append(rel)
    known = set(order)
    paths = [p for p in order if p in set(found)] + sorted(p for p in found if p not in known)
    root = Node('')
    root.children.append(Node('.'))
    for path in paths:
        ext = os.path.splitext(path)[1]
        disk = os.path.join(src, *path.split('/'))
        if ext in DECODERS:
            with open(disk + '.json', encoding='utf-8') as f:
                data = DECODERS[ext][1](json.load(f))
        else:
            data = open(disk, 'rb').read()
        u8_put(root, path, data)
    raw = u8_write(root)
    os.makedirs(os.path.dirname(os.path.abspath(dst)), exist_ok=True)
    open(dst, 'wb').write(yaz0_encode(raw))
    print('packed %d files into %s' % (len(paths), dst))


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest='cmd', required=True)
    for name in ('unpack', 'pack'):
        p = sub.add_parser(name)
        p.add_argument('src')
        p.add_argument('dst')
    a = ap.parse_args()
    (unpack if a.cmd == 'unpack' else pack)(a.src, a.dst)


if __name__ == '__main__':
    sys.exit(main())
