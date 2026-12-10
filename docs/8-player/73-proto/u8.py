import sys,struct,os
def yaz0(d):
    assert d[:4]==b'Yaz0'; n=struct.unpack('>I',d[4:8])[0]; o=bytearray(); i=16
    while len(o)<n:
        h=d[i];i+=1
        for b in range(8):
            if len(o)>=n:break
            if h&(0x80>>b): o.append(d[i]);i+=1
            else:
                b1,b2=d[i],d[i+1];i+=2;dist=((b1&0xF)<<8|b2)+1;c=b1>>4
                if c==0: c=d[i]+0x12;i+=1
                else: c+=2
                for _ in range(c): o.append(o[-dist])
    return bytes(o)
def u8(d,out):
    assert d[:4]==b'\x55\xAA\x38\x2D'; root=struct.unpack('>I',d[4:8])[0]
    tot=struct.unpack('>I',d[root+8:root+12])[0]; st=root+tot*12
    def name(o):
        e=d.index(b'\0',st+o); return d[st+o:e].decode()
    path=[];ends=[]
    i=1
    def walk(i,end,prefix):
        while i<end:
            t,no,off,sz=struct.unpack('>BxHII',d[root+i*12:root+i*12+12]); t=d[root+i*12]
            no=struct.unpack('>I',b'\0'+d[root+i*12+1:root+i*12+4])[0]
            nm=name(no)
            if t==1:
                os.makedirs(os.path.join(out,prefix,nm),exist_ok=True); walk(i+1,sz,os.path.join(prefix,nm)); i=sz
            else:
                open(os.path.join(out,prefix,nm),'wb').write(d[off:off+sz]); i+=1
    walk(1,tot,'')
d=open(sys.argv[1],'rb').read()
if d[:4]==b'Yaz0': d=yaz0(d)
u8(d,sys.argv[2])
