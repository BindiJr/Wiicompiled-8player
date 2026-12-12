"""The game's menu file formats as editable data (docs/8-player/92-two-screen-menus.md section 7).

    Yaz0 + U8      .szs archives             yaz0_decode / yaz0_encode, u8_read / u8_write (tree of Node)
    .brctr         controls (variants)       brctr_decode / brctr_encode   -> dict
    .brlyt         layouts (panes)           brlyt_decode / brlyt_encode   -> dict
    .bmg           messages (text)           bmg_decode / bmg_encode       -> dict

Every decoder keeps what it doesn't model, so decode -> encode gives the file back byte for byte
(roundtrip.py checks every file in the menu archives). Layouts as read from the files, Dec 12, 2026.
"""
import struct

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
                cands = heads.get(data[i:i + 3])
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
        at = names_at + (t & 0xFFFFFF)
        return t >> 24, raw[at:raw.index(b'\0', at)].decode('ascii'), a, b

    def build(k):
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
    flat = []

    def walk(node, parent):
        me = len(flat)
        flat.append([node, parent, 0])
        if node.children is not None:
            for c in node.children:
                walk(c, me)
            flat[me][2] = len(flat)
    walk(root, 0)
    names = bytearray()
    offs = []
    for node, _, _ in flat:
        offs.append(len(names))
        names += node.name.encode('ascii') + b'\0'
    root_off = 0x20
    header_size = len(flat) * 12 + len(names)
    data_off = (root_off + header_size + 0x1F) & ~0x1F
    blob, table = bytearray(), bytearray()
    for k, (node, parent, nxt) in enumerate(flat):
        if node.children is not None:
            table += struct.pack('>III', (1 << 24) | offs[k], parent if k else 0, nxt)
        else:
            table += struct.pack('>III', offs[k], data_off + len(blob), len(node.data))
            blob += node.data
            blob += b'\0' * ((-len(blob)) & 0x1F)
    out = bytearray(struct.pack('>IIII', 0x55AA382D, root_off, header_size, data_off) + b'\0' * 16)
    out += table + names
    out += b'\0' * (data_off - len(out))
    return bytes(out + blob)


def u8_files(node, prefix=''):
    """(path, Node) for every file, paths like 'button/ctrl/Back.brctr' (the archive's '.' folder left out)."""
    for c in node.children:
        path = c.name if not prefix and c.name == '.' else (prefix + '/' + c.name if prefix else c.name)
        path = '' if path == '.' else path
        if c.children is None:
            yield path, c
        else:
            yield from u8_files(c, path)


def u8_find(root, path, make_dirs=False):
    node = root
    parts = path.strip('/').split('/')
    if node.children and node.children[0].name == '.' and node.children[0].children is not None:
        node = node.children[0]
    for k, part in enumerate(parts):
        nxt = next((c for c in node.children if c.name == part), None)
        if nxt is None:
            if not make_dirs:
                return None
            nxt = Node(part)
            node.children.append(nxt)
        node = nxt
    return node


def u8_put(root, path, data):
    """Add or replace the file at path."""
    parent = u8_find(root, path.rsplit('/', 1)[0], make_dirs=True) if '/' in path else root
    name = path.rsplit('/', 1)[-1]
    parent.children = [c for c in parent.children if c.name != name]
    parent.children.append(Node(name, data))

# ---- strings (control files) -----------------------------------------------------------------------------------


class Strings:
    """A string table that keeps its original order and offsets and adds new strings at the end."""

    def __init__(self, raw=b''):
        self.raw = bytearray(raw)

    def get(self, off):
        return self.raw[off:self.raw.index(b'\0', off)].decode('latin1')

    def put(self, s):
        key = s.encode('latin1') + b'\0'
        at = 0
        while True:  # an existing string that starts at a string start
            at = self.raw.find(key, at)
            if at < 0:
                break
            if at == 0 or self.raw[at - 1] == 0:
                return at
            at += 1
        at = len(self.raw)
        self.raw += key
        return at

# ---- .brctr ----------------------------------------------------------------------------------------------------
# Header (0x14): 'bctr', u16 version (2), u16 layout, u16 layout_dir, u16 extra_layout (string offsets), u16 groups
# section, u16 variants section, u16 strings, u16 0.
# Groups section: u16 8, u16 group count, u16 animations (from the section), u16 animation count; groups of
# (u16 name, u16 pane, u16 first animation, u16 count); animations of (u16 name, u16 file, u16 the animation
# that plays after it ('' for none), u16 flags, f32 speed).
# Variants section: u16 12, u16 count, u16 messages (from the section), u16 message count, u16 pictures,
# u16 picture count; variants of 0x3C: u16 name, u16 flags, u16 a, u16 b, u32 c, then (x, y, z, scale x, scale y)
# for 4:3 and for 16:9, then u16 first message, u16 message count, u16 first picture, u16 picture count.
# Messages of (u16 pane, u16 flags, u32 message id); pictures of (u16 pane, u16 picture) (as read; few files have any).

V_NAMES = ('x', 'y', 'z', 'sx', 'sy')


def brctr_decode(b):
    if b[:4] != b'bctr':
        raise ValueError('not a control file')
    ver, lay, laydir, extra, g_at, v_at, s_at, tail = struct.unpack('>8H', b[4:0x14])
    st = Strings(b[s_at:])
    S = st.get
    hs, gn, a_rel, an = struct.unpack('>4H', b[g_at:g_at + 8])
    groups = []
    for k in range(gn):
        name, pane, first, count = struct.unpack('>4H', b[g_at + 8 + k * 8:g_at + 16 + k * 8])
        groups.append({'name': S(name), 'pane': S(pane), 'first': first, 'count': count})
    anims = []
    for k in range(an):
        o = g_at + a_rel + k * 12
        name, file, then, flags, speed = struct.unpack('>HHHHf', b[o:o + 12])
        anims.append({'name': S(name), 'file': S(file), 'then': S(then), 'flags': flags, 'speed': speed})
    vhs, vn, m_rel, mn, p_rel, pn = struct.unpack('>6H', b[v_at:v_at + 12])
    variants = []
    for k in range(vn):
        o = v_at + vhs + k * 0x3C
        name, flags, a, bb, c = struct.unpack('>HHHHI', b[o:o + 12])
        f = struct.unpack('>10f', b[o + 12:o + 52])
        mf, mc, pf, pc = struct.unpack('>4H', b[o + 52:o + 60])
        variants.append({'name': S(name), 'flags': flags, 'a': a, 'b': bb, 'c': c,
                         'place_4_3': dict(zip(V_NAMES, f[:5])), 'place_16_9': dict(zip(V_NAMES, f[5:])),
                         'messages': [mf, mc], 'pictures': [pf, pc]})
    messages = []
    for k in range(mn):
        o = v_at + m_rel + k * 8
        pane, mflags, mid = struct.unpack('>HHI', b[o:o + 8])
        messages.append({'pane': S(pane), 'flags': mflags, 'id': mid})
    pictures = []
    for k in range(pn):
        o = v_at + p_rel + k * 4
        pane, pic = struct.unpack('>HH', b[o:o + 4])
        pictures.append({'pane': S(pane), 'picture': S(pic)})
    return {'format': 'brctr', 'version': ver, 'tail': tail, 'layout': S(lay), 'layout_dir': S(laydir),
            'extra_layout': S(extra), 'groups': groups, 'animations': anims, 'variants': variants,
            'messages': messages, 'pictures': pictures,
            '_strings': bytes(st.raw).hex(), '_layout_gap': b[v_at + vhs + vn * 0x3C:v_at + m_rel].hex(),
            '_pic_gap': b[v_at + m_rel + mn * 8:v_at + p_rel].hex(),
            '_str_gap': b[v_at + p_rel + pn * 4:s_at].hex(),
            '_anim_gap': b[g_at + 8 + gn * 8:g_at + a_rel].hex(), '_var_gap': b[g_at + a_rel + an * 12:v_at].hex()}


def brctr_encode(d):
    st = Strings(bytes.fromhex(d.get('_strings', '00')))
    P = st.put
    gn, an = len(d['groups']), len(d['animations'])
    gsec = bytearray(struct.pack('>4H', 8, gn, 0, an))
    for g in d['groups']:
        gsec += struct.pack('>4H', P(g['name']), P(g['pane']), g['first'], g['count'])
    gsec += bytes.fromhex(d.get('_anim_gap', ''))
    struct.pack_into('>H', gsec, 4, len(gsec))
    for a in d['animations']:
        gsec += struct.pack('>HHHHf', P(a['name']), P(a['file']), P(a.get('then', '')), a['flags'], a['speed'])
    gsec += bytes.fromhex(d.get('_var_gap', ''))
    vn, mn, pn = len(d['variants']), len(d['messages']), len(d['pictures'])
    vsec = bytearray(struct.pack('>6H', 12, vn, 0, mn, 0, pn))
    for v in d['variants']:
        f = [v['place_4_3'][k] for k in V_NAMES] + [v['place_16_9'][k] for k in V_NAMES]
        vsec += struct.pack('>HHHHI', P(v['name']), v['flags'], v['a'], v['b'], v['c'])
        vsec += struct.pack('>10f', *f) + struct.pack('>4H', *v['messages'], *v['pictures'])
    vsec += bytes.fromhex(d.get('_layout_gap', ''))
    struct.pack_into('>H', vsec, 4, len(vsec))
    for m in d['messages']:
        vsec += struct.pack('>HHI', P(m['pane']), m.get('flags', 0), m['id'])
    vsec += bytes.fromhex(d.get('_pic_gap', ''))
    struct.pack_into('>H', vsec, 8, len(vsec))
    for p in d['pictures']:
        vsec += struct.pack('>HH', P(p['pane']), P(p['picture']))
    vsec += bytes.fromhex(d.get('_str_gap', ''))
    lay, laydir, extra = P(d['layout']), P(d['layout_dir']), P(d['extra_layout'])
    g_at = 0x14
    v_at = g_at + len(gsec)
    s_at = v_at + len(vsec)
    head = b'bctr' + struct.pack('>8H', d['version'], lay, laydir, extra, g_at, v_at, s_at, d['tail'])
    return head + bytes(gsec) + bytes(vsec) + bytes(st.raw)

# ---- .brlyt ----------------------------------------------------------------------------------------------------
# 'RLYT', u16 0xFEFF, u16 version, u32 file size, u16 header size (0x10), u16 section count; then sections of
# (magic, u32 size). Panes (pan1, pic1, txt1, wnd1, bnd1) start with: u8 flags, u8 origin, u8 alpha, u8 0,
# char name[16], char user[8], f32 translate[3], rotate[3], scale[2], size[2]. Those fields are decoded and
# editable; the rest of each section is kept as it is. A new pane is a copied section with a new name.

PANES = (b'pan1', b'pic1', b'txt1', b'wnd1', b'bnd1')


def _cstr(b):
    return b.split(b'\0', 1)[0].decode('latin1')


def brlyt_decode(b):
    if b[:4] != b'RLYT':
        raise ValueError('not a layout file')
    bom, ver, size, hsize, count = struct.unpack('>HHIHH', b[4:16])
    secs = []
    o = hsize
    for _ in range(count):
        magic = b[o:o + 4]
        n = struct.unpack('>I', b[o + 4:o + 8])[0]
        body = b[o + 8:o + n]
        s = {'section': magic.decode('latin1')}
        if magic in PANES:
            flags, origin, alpha, pad = body[0:4]
            f = struct.unpack('>10f', body[28:68])
            s['pane'] = {'name': _cstr(body[4:20]), 'user': _cstr(body[20:28]), 'flags': flags, 'origin': origin,
                         'alpha': alpha, 'translate': list(f[0:3]), 'rotate': list(f[3:6]), 'scale': list(f[6:8]),
                         'size': list(f[8:10])}
            s['_head'] = body[:68].hex()
            s['_rest'] = body[68:].hex()
            if magic == b'txt1':
                s['text'] = _txt1_text(body)
        else:
            s['_body'] = body.hex()
        secs.append(s)
        o += n
    return {'format': 'brlyt', 'version': ver, 'sections': secs, '_tail': b[o:size].hex(), '_after': b[size:].hex()}


def _txt1_text(body):
    buf_len, str_len = struct.unpack('>HH', body[68:72])
    str_off = struct.unpack('>I', body[76:80])[0] - 8
    raw = body[str_off:str_off + str_len]
    return raw.decode('utf-16-be').rstrip('\0')


def _name16(s, n):
    e = s.encode('latin1')
    if len(e) > n:
        raise ValueError('pane name too long: %s' % s)
    return e


def brlyt_encode(d):
    out = bytearray()
    for s in d['sections']:
        magic = s['section'].encode('latin1')
        if 'pane' in s:
            head = bytearray(bytes.fromhex(s['_head']))
            p = s['pane']
            head[0:4] = bytes([p['flags'], p['origin'], p['alpha'], head[3]])
            old = _cstr(head[4:20])
            if p['name'] != old:  # keep the original bytes after the name unless it changed
                head[4:20] = _name16(p['name'], 16).ljust(16, b'\0')
            if p['user'] != _cstr(head[20:28]):
                head[20:28] = _name16(p['user'], 8).ljust(8, b'\0')
            head[28:68] = struct.pack('>10f', *p['translate'], *p['rotate'], *p['scale'], *p['size'])
            body = bytes(head) + bytes.fromhex(s['_rest'])
        else:
            body = bytes.fromhex(s['_body'])
        out += magic + struct.pack('>I', len(body) + 8) + body
    out += bytes.fromhex(d.get('_tail', ''))
    size = 16 + len(out)
    return b'RLYT' + struct.pack('>HHIHH', 0xFEFF, d['version'], size, 16, len(d['sections'])) + bytes(out) + \
        bytes.fromhex(d.get('_after', ''))

# ---- .bmg ------------------------------------------------------------------------------------------------------
# 'MESGbmg1', u32 size, u32 section count, u8 encoding (2 = UTF-16), 15 bytes 0. INF1: u16 count, u16 entry size
# (8), u32 0, entries (u32 offset into DAT1, u32 attributes). DAT1: UTF-16 strings. MID1: u16 count, u8 format,
# u8 0, u32 0, u32 ids. Sections padded to 32 bytes. Text keeps the game's control codes as [1a:...hex...].


def _bmg_text(raw):
    out = []
    i = 0
    while i + 1 < len(raw):
        c = struct.unpack('>H', raw[i:i + 2])[0]
        if c == 0:
            break
        if c == 0x1A:
            n = raw[i + 2]
            out.append('[1a:%s]' % raw[i + 2:i + n].hex())
            i += n
            continue
        if c in (0x5B,):
            out.append('[[')
        else:
            out.append(raw[i:i + 2].decode('utf-16-be'))
        i += 2
    return ''.join(out)


def _bmg_raw(text):
    out = bytearray()
    i = 0
    while i < len(text):
        if text.startswith('[[', i):
            out += b'\0['
            i += 2
        elif text.startswith('[1a:', i):
            j = text.index(']', i)
            out += b'\0\x1a' + bytes.fromhex(text[i + 4:j])
            i = j + 1
        else:
            out += text[i].encode('utf-16-be')
            i += 1
    return bytes(out) + b'\0\0'


def bmg_decode(b):
    if b[:8] != b'MESGbmg1':
        raise ValueError('not a message file')
    size, nsec, enc = struct.unpack('>IIB', b[8:17])
    o = 0x20
    sec = {}
    order = []
    for _ in range(nsec):
        magic = b[o:o + 4]
        n = struct.unpack('>I', b[o + 4:o + 8])[0]
        sec[magic] = b[o:o + n]
        order.append(magic.decode())
        o += n
    inf, dat, mid = sec[b'INF1'], sec[b'DAT1'], sec.get(b'MID1')
    count, esize, inf_x = struct.unpack('>HHI', inf[8:16])
    ids = []
    mid_head = ''
    if mid:
        mc, fmt, z, mx = struct.unpack('>HBBI', mid[8:16])
        ids = list(struct.unpack('>%dI' % mc, mid[16:16 + 4 * mc]))
        mid_head = mid[8:16].hex()
    msgs = []
    for k in range(count):
        e = inf[16 + k * esize:16 + (k + 1) * esize]
        off = struct.unpack('>I', e[:4])[0]
        msgs.append({'id': ids[k] if k < len(ids) else None, 'attr': e[4:].hex(), 'offset': off,
                     'text': _bmg_text(dat[8 + off:])})
    return {'format': 'bmg', 'encoding': enc, 'sections': order, 'messages': msgs, '_head': b[8:0x20].hex(),
            '_inf_head': inf[8:16].hex(), '_inf_pad': inf[16 + count * esize:].hex(), '_dat': dat[8:].hex(),
            '_mid_head': mid_head, '_mid_pad': mid[16 + 4 * len(ids):].hex() if mid else '',
            '_after': b[o:].hex()}


def _pad32(b):
    return b + b'\0' * ((-len(b)) & 0x1F)


def _bmg_end(dat, off):
    """End of the string at off (after its 0x0000), stepping over control codes."""
    i = off
    while i + 1 < len(dat):
        c = struct.unpack('>H', dat[i:i + 2])[0]
        if c == 0:
            return i + 2
        i += dat[i + 2] if c == 0x1A else 2
    return len(dat)


def bmg_add(d, mid, text, attr=None):
    """Add or change message `mid`, kept in id order (as the game's lists are)."""
    for m in d['messages']:
        if m['id'] == mid:
            m['text'] = text
            return
    attr = attr or next((m['attr'] for m in d['messages'] if m['text']), d['messages'][0]['attr'])
    at = next((k for k, m in enumerate(d['messages']) if m['id'] is not None and m['id'] > mid), len(d['messages']))
    d['messages'].insert(at, {'id': mid, 'attr': attr, 'text': text})


def bmg_encode(d):
    """Messages whose text is unchanged keep their place in DAT1; new or changed ones go after the last string."""
    dat = bytearray(bytes.fromhex(d['_dat']))
    entries = []
    for m in d['messages']:
        off = m.get('offset')
        if off is None or off >= len(dat) or _bmg_text(dat[off:]) != m['text']:
            raw = _bmg_raw(m['text'])
            used = max([_bmg_end(dat, e[0]) for e in entries] +
                       [_bmg_end(dat, x['offset']) for x in d['messages'] if x.get('offset') is not None
                        and x['offset'] < len(dat)] + [0])
            off = used
            dat[used:used + len(raw)] = raw
            m['offset'] = off
        entries.append((off, bytes.fromhex(m['attr'])))
    count = len(entries)
    inf_head = bytearray(bytes.fromhex(d['_inf_head']))
    struct.pack_into('>H', inf_head, 0, count)
    esize = struct.unpack('>H', inf_head[2:4])[0]
    inf = bytearray(inf_head)
    for off, attr in entries:
        inf += struct.pack('>I', off) + attr
    inf = _keep_pad(inf, d['_inf_pad'], 8 + count * esize)
    secs = {'INF1': b'INF1' + struct.pack('>I', len(inf) + 8) + bytes(inf)}
    dsec = _pad32(b'DAT1' + struct.pack('>I', 0) + bytes(dat))
    secs['DAT1'] = dsec[:4] + struct.pack('>I', len(dsec)) + dsec[8:]
    if d['_mid_head']:
        mh = bytearray(bytes.fromhex(d['_mid_head']))
        struct.pack_into('>H', mh, 0, count)
        mid = bytearray(mh) + b''.join(struct.pack('>I', m['id'] or 0) for m in d['messages'])
        mid = _keep_pad(mid, d['_mid_pad'], 8 + 4 * count)
        secs['MID1'] = b'MID1' + struct.pack('>I', len(mid) + 8) + bytes(mid)
    body = b''.join(secs[s] for s in d['sections'])
    head = bytearray(bytes.fromhex(d['_head']))
    struct.pack_into('>I', head, 0, 0x20 + len(body))
    return b'MESGbmg1' + bytes(head) + body + bytes.fromhex(d.get('_after', ''))


def _keep_pad(sec, pad_hex, used):
    """Section body sec (without magic and size, `used` bytes long): the original padding when it still fits the
    32-byte rule, else zeros to the next 32 bytes."""
    pad = bytes.fromhex(pad_hex)
    if len(sec) == used and (used + 8 + len(pad)) % 32 == 0:
        return bytes(sec) + pad
    return bytes(sec) + b'\0' * ((-(len(sec) + 8)) & 0x1F)

# ---- by extension ----------------------------------------------------------------------------------------------


DECODERS = {'.brctr': (brctr_decode, brctr_encode), '.brlyt': (brlyt_decode, brlyt_encode),
            '.bmg': (bmg_decode, bmg_encode)}
