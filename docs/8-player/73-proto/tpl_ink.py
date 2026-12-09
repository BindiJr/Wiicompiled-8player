# Texture ink: the alpha bounding box of each HUD texture (RGB5A3, IA8, IA4). Usage: HUD_EXTRACT=<folder> python tpl_ink.py "raceU/**/tt_lap_E.tpl" ...
import struct,glob,os,sys
from PIL import Image
S=os.environ.get('HUD_EXTRACT', '.')  # folder holding the extracted race/ and raceU/ trees
def decode(path):
    d=open(path,'rb').read()
    to=struct.unpack('>I',d[8:12])[0]; ho=struct.unpack('>I',d[to:to+4])[0]
    h,w,fm,do=struct.unpack('>HHII',d[ho:ho+12])
    A=[[0]*w for _ in range(h)]; img=Image.new('RGBA',(w,h))
    px=img.load()
    if fm==5: bw,bh,bpp=4,4,16
    elif fm==3: bw,bh,bpp=4,4,16
    elif fm==2: bw,bh,bpp=8,4,8
    else: return None
    p=do
    for by in range(0,h,bh):
        for bx in range(0,w,bw):
            for y in range(bh):
                for x in range(bw):
                    if fm==5:
                        v=struct.unpack('>H',d[p:p+2])[0]; p+=2
                        if v&0x8000: a=255; r=((v>>10)&31)*8; g=((v>>5)&31)*8; b=(v&31)*8
                        else: a=((v>>12)&7)*36; r=((v>>8)&15)*17; g=((v>>4)&15)*17; b=(v&15)*17
                    elif fm==3:
                        a=d[p]; r=g=b=d[p+1]; p+=2
                    else:
                        v=d[p]; p+=1; a=(v>>4)*17; r=g=b=(v&15)*17
                    X,Y=bx+x,by+y
                    if X<w and Y<h: A[Y][X]=a; px[X,Y]=(r,g,b,a)
    return w,h,fm,A,img
def bbox(A,w,h,thr=32):
    xs=[x for y in range(h) for x in range(w) if A[y][x]>thr]; ys=[y for y in range(h) for x in range(w) if A[y][x]>thr]
    return (min(xs),min(ys),max(xs)+1,max(ys)+1) if xs else None
for pat in sys.argv[1:]:
    for t in sorted(glob.glob(S+'/**/'+pat, recursive=True)):
        if '/race/control' in t or '/race/control' in t: continue
        r=decode(t)
        if not r: print(os.path.basename(t),'fmt?'); continue
        w,h,fm,A,img=r; b=bbox(A,w,h)
        img.save(os.path.join(S, 'tex_'+os.path.basename(t))+'.png')
        print(f"{os.path.basename(t):42s} {w}x{h} ink x {b[0]}..{b[2]} y {b[1]}..{b[3]}  = l {b[0]/w:.2f} r {(w-b[2])/w:.2f} t {b[1]/h:.2f} b {(h-b[3])/h:.2f}")
