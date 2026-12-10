import sys,struct
d=open(sys.argv[1],'rb').read()
off=struct.unpack('>H',d[12:14])[0]; n=struct.unpack('>H',d[14:16])[0]
tex=[];mats=[]
for _ in range(n):
    m=d[off:off+4]; sz=struct.unpack('>I',d[off+4:off+8])[0]
    if m==b'txl1':
        c=struct.unpack('>H',d[off+8:off+10])[0]; b=off+12
        for k in range(c):
            o=struct.unpack('>I',d[b+k*8:b+k*8+4])[0]; tex.append(d[b+o:d.index(b'\0',b+o)].decode())
    if m==b'mat1':
        c=struct.unpack('>H',d[off+8:off+10])[0]
        for k in range(c):
            mo=off+struct.unpack('>I',d[off+12+k*4:off+16+k*4])[0]
            nm=d[mo:mo+20].split(b'\0')[0].decode()
            flags=struct.unpack('>I',d[mo+0x3C:mo+0x40])[0]; nt=flags&0xF
            ts=[tex[struct.unpack('>H',d[mo+0x40+j*4:mo+0x42+j*4])[0]] for j in range(nt)]
            mats.append((nm,ts))
    if m==b'pic1':
        name=d[off+12:off+28].split(b'\0')[0].decode()
        mi=struct.unpack('>H',d[off+0x5C:off+0x5E])[0]
        print(name,'->',mats[mi] if mi<len(mats) else mi)
    off+=sz
