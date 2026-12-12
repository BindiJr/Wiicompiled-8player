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
import struct
import sys

# ---- Yaz0 ------------------------------------------------------------------------------------------------------


def yaz0_decode(src):
    if src[:4] != b'Yaz0':
        return bytes(src)
    size = struct.unpack('>I', src[4:8])[0]
    out = bytearray()
    i = 16
    while len(out) < size:
        code = src[i]
        i += 1
        for bit in range(8):
            if len(out) >= size:
                break
            if code & (0x80 >> bit):
                out.append(src[i])
                i += 1
            else:
                b1, b2 = src[i], src[i + 1]
                i += 2
                dist = ((b1 & 0xF) << 8 | b2) + 1
                n = b1 >> 4
                if n == 0:
                    n = src[i] + 0x12
                    i += 1
                else:
                    n += 2
                for _ in range(n):
                    out.append(out[-dist])
    return bytes(out)


def yaz0_encode(data):
    """Greedy Yaz0 with a hash of 3-byte runs (window 4096, length up to 273)."""
    n = len(data)
    out = bytearray(b'Yaz0' + struct.pack('>I', n) + b'\0' * 8)
    heads = {}
    i = 0
    while i < n:
        code_at = len(out)
        out.append(0)
        code = 0
        for bit in range(8):
            if i >= n:
                break
            best_len, best_pos = 0, 0
            if i + 3 <= n:
                key = data[i:i + 3]
                cands = heads.get(key)
                if cands:
                    limit = min(273, n - i)
                    for p in reversed(cands[-24:]):
                        if i - p > 4096:
                            break
                        length = 3
                        while length < limit and data[p + length] == data[i + length]:
                            length += 1
                        if length > best_len:
                            best_len, best_pos = length, p
                            if length == limit:
                                break
            if best_len >= 3:
                dist = i - best_pos - 1
                if best_len >= 0x12:
                    out += bytes([dist >> 8, dist & 0xFF, best_len - 0x12])
                else:
                    out += bytes([((best_len - 2) << 4) | (dist >> 8), dist & 0xFF])
                step = best_len
            else:
                code |= 0x80 >> bit
                out.append(data[i])
                step = 1
            for k in range(i, min(i + step, n - 2)):
                heads.setdefault(data[k:k + 3], []).append(k)
            i += step
        out[code_at] = code
    return bytes(out)

# ---- U8 archives -----------------------------------------------------------------------------------------------


class Node:
    def __init__(self, name, data=None):
        self.name, self.data, self.children = name, data, ([] if data is None else None)


def u8_read(raw):
    magic, root_off, header_size, data_off = struct.unpack('>IIII', raw[:16])
    if magic != 0x55AA382D:
        raise ValueError('not a U8 archive')
    count = struct.unpack('>I', raw[root_off + 8:root_off + 12])[0]
    names_at = root_off + count * 12

    def entry(k):
        t, a, b = struct.unpack('>III', raw[root_off + k * 12:root_off + k * 12 + 12])
        name_off = t & 0xFFFFFF
        end = raw.index(b'\0', names_at + name_off)
        return t >> 24, raw[names_at + name_off:end].decode('ascii'), a, b

    def build(k):  # directory at entry k -> (Node, next index)
        _, name, _, nxt = entry(k)
        node = Node(name)
        j = k + 1
        while j < nxt:
            t, cname, a, b = entry(j)
            if t == 1:
                child, j = build(j)
                node.children.append(child)
            else:
                node.children.append(Node(cname, raw[a:a + b]))
                j += 1
        return node, nxt
    return build(0)[0]


def u8_write(root):
    flat = []  # (node, parent index)

    def walk(node, parent):
        me = len(flat)
        flat.append([node, parent, 0])
        if node.children is not None:
            for c in node.children:
                walk(c, me)
            flat[me][2] = len(flat)
    walk(root, 0)
    names = bytearray()
    name_offs = []
    for node, _, _ in flat:
        name_offs.append(len(names))
        names += node.name.encode('ascii') + b'\0'
    root_off = 0x20
    header_size = len(flat) * 12 + len(names)
    data_off = (root_off + header_size + 0x1F) & ~0x1F
    blob = bytearray()
    table = bytearray()
    for k, (node, parent, nxt) in enumerate(flat):
        if node.children is not None:
            table += struct.pack('>III', (1 << 24) | name_offs[k], parent if k else 0, nxt)
        else:
            at = data_off + len(blob)
            table += struct.pack('>III', name_offs[k], at, len(node.data))
            blob += node.data
            blob += b'\0' * ((-len(blob)) & 0x1F)
    out = bytearray(struct.pack('>IIII', 0x55AA382D, root_off, header_size, data_off) + b'\0' * 16)
    out += table + names
    out += b'\0' * (data_off - len(out))
    out += blob
    return bytes(out)


def find(root, path):
    node = root
    for part in path.strip('/').split('/'):
        node = next((c for c in node.children if c.name == part), None)
        if node is None:
            return None
    return node

# ---- .brctr variants -------------------------------------------------------------------------------------------
# Layout of the game's control files as read from TeamSelect_4.brctr (Dec 12): a variant record is 0x3C bytes,
# starting with its name (u16 offset into the string table), then at +0xC two sets of (x, y, z, scale x, scale y),
# one for 4:3 and one for 16:9. The variant table follows the animation groups; its records are found by name.


def brctr_strings_at(b):
    """Offset of the string table: it starts with an empty string (offset 0), then the layout name."""
    return b.index(b'\0common_') if b'\0common_' in b else None


def brctr_set_variant(b, name, x, y, sx, sy):
    b = bytearray(b)
    table = brctr_strings_at(b)
    name_off = b.index(name.encode() + b'\0', table) - table
    rec = None
    for at in range(0, table - 0x3C, 2):
        if struct.unpack('>H', b[at:at + 2])[0] == name_off and b[at + 2:at + 4] == b'\x00\xff':
            rec = at
            break
    if rec is None:
        raise ValueError('variant %s not found' % name)
    for s in (rec + 0xC, rec + 0x20):
        b[s:s + 8] = struct.pack('>ff', x, y)
        b[s + 12:s + 20] = struct.pack('>ff', sx, sy)
    return bytes(b)

# ---- what we add ---------------------------------------------------------------------------------------------


def team_select_12(team4):
    b = brctr_set_variant(team4, 'ButtonRed', 0.0, 24.0, 0.8, 0.8)
    return brctr_set_variant(b, 'ButtonBlue', 0.0, -24.0, 0.8, 0.8)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--data', required=True, help='the extracted disc DATA folder (dvd_root)')
    ap.add_argument('--out', required=True, help='the mods folder (MKW_MODS_DIR)')
    ap.add_argument('--mod', default='12p-menu-data')
    a = ap.parse_args()
    src = os.path.join(a.data, 'files', 'Scene', 'UI', 'MenuMulti.szs')
    root = u8_read(yaz0_decode(open(src, 'rb').read()))
    ctrl = find(root, './button/ctrl') or find(root, 'button/ctrl')
    team4 = next(c for c in ctrl.children if c.name == 'TeamSelect_4.brctr')
    ctrl.children = [c for c in ctrl.children if c.name != 'TeamSelect_12.brctr']
    ctrl.children.append(Node('TeamSelect_12.brctr', team_select_12(team4.data)))
    raw = u8_write(root)
    assert find(u8_read(raw), './button/ctrl/TeamSelect_12.brctr') or find(u8_read(raw), 'button/ctrl/TeamSelect_12.brctr')
    dst_dir = os.path.join(a.out, a.mod, 'Scene', 'UI')
    os.makedirs(dst_dir, exist_ok=True)
    dst = os.path.join(dst_dir, 'MenuMulti.szs')
    packed = yaz0_encode(raw)
    assert yaz0_decode(packed) == raw
    open(dst, 'wb').write(packed)
    print('wrote %s (%d bytes, %d unpacked)' % (dst, len(packed), len(raw)))


if __name__ == '__main__':
    sys.exit(main())
