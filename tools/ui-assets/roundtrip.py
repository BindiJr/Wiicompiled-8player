"""Check that every control, layout and message file in the disc's menu archives survives decode -> JSON -> encode
byte for byte, and that the archives themselves rebuild.

    python tools/ui-assets/roundtrip.py --data "%LOCALAPPDATA%/Programs/WiiCompiled/GameAssets/DATA"
"""
import argparse
import glob
import json
import os
import sys

from formats import DECODERS, u8_files, u8_read, u8_write, yaz0_decode


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True)
    a = ap.parse_args()
    archives = sorted(glob.glob(os.path.join(a.data, 'files', 'Scene', 'UI', '*.szs')))
    counts, bad = {}, []
    for path in archives:
        raw = yaz0_decode(open(path, 'rb').read())
        root = u8_read(raw)
        again = u8_read(u8_write(root))
        if [(p, n.data) for p, n in u8_files(again)] != [(p, n.data) for p, n in u8_files(root)]:
            bad.append((os.path.basename(path), 'archive rebuild differs'))
        for p, node in u8_files(root):
            ext = os.path.splitext(p)[1]
            if ext not in DECODERS:
                continue
            dec, enc = DECODERS[ext]
            counts[ext] = counts.get(ext, 0) + 1
            try:
                d = json.loads(json.dumps(dec(node.data)))
                out = enc(d)
            except Exception as e:  # noqa: BLE001 (report every file)
                bad.append((os.path.basename(path) + ':' + p, 'error: %s' % e))
                continue
            if out != node.data:
                at = next((i for i in range(min(len(out), len(node.data))) if out[i] != node.data[i]),
                          min(len(out), len(node.data)))
                bad.append((os.path.basename(path) + ':' + p, 'differs at 0x%x (%d vs %d bytes)' % (at, len(out), len(node.data))))
    print('%d archives; ' % len(archives) + ', '.join('%d %s' % (n, e) for e, n in sorted(counts.items())))
    for name, why in bad[:40]:
        print('  BAD', name, why)
    print('%d bad' % len(bad))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
