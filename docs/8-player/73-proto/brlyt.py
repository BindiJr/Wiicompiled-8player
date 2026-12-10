import sys,struct
d=open(sys.argv[1],'rb').read()
assert d[:4]==b'RLYT'
off=struct.unpack('>H',d[12:14])[0]; n=struct.unpack('>H',d[14:16])[0]
depth=0
for _ in range(n):
    m=d[off:off+4]; sz=struct.unpack('>I',d[off+4:off+8])[0]
    if m==b'lyt1':
        print('layout size',struct.unpack('>ff',d[off+12:off+20]))
    if m in (b'pan1',b'pic1',b'txt1',b'wnd1',b'bnd1'):
        flags,origin,alpha=d[off+8],d[off+9],d[off+10]
        name=d[off+12:off+28].split(b'\0')[0].decode()
        tx,ty,tz,rx,ry,rz,sx,sy,w,h=struct.unpack('>10f',d[off+36:off+76])
        print('  '*depth+f"{m.decode()} {name:20s} pos ({tx:.1f},{ty:.1f}) scale ({sx:.2f},{sy:.2f}) size {w:.1f}x{h:.1f} origin {origin} alpha {alpha} vis {flags&1}")
    if m==b'pas1': depth+=1
    if m==b'pae1': depth-=1
    off+=sz
