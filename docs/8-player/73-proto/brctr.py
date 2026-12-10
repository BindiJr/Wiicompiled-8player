import sys,struct
d=open(sys.argv[1],'rb').read()
# header: magic, ver; strings after records; records of 0x40 bytes start where name offsets point
strbase=None
# find layout name start: first record offset table
nrec=struct.unpack('>H',d[0x12:0x14])[0] if False else None
# scan for records: pattern xx xx 00 ff 00 01
recs=[]
i=0x20
while i+0x3C<=len(d):
    if d[i+2:i+6]==b'\x00\xff\x00\x01':
        recs.append(i); i+=0x3C
    else: i+=2
end=recs[-1]+0x3C
# string table begins at end (skip zero padding)
st=end
def s(o):
    e=d.index(b'\0',st+o); return d[st+o:e].decode()
for r in recs:
    no=struct.unpack('>H',d[r:r+2])[0]
    f=struct.unpack('>10f',d[r+0xC:r+0x34])
    print(f"{s(no):28s} 4:3 pos ({f[0]:7.1f},{f[1]:7.1f}) sc {f[3]:.2f}  16:9 pos ({f[5]:7.1f},{f[6]:7.1f}) sc {f[8]:.2f},{f[9]:.2f}")
