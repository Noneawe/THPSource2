import sys,struct,zlib
from pathlib import Path
def read_ppm(p):
    d=Path(p).read_bytes()
    parts=d.split(b'\n',3)
    w,h=map(int,parts[1].split())
    return w,h,parts[3]
def png(path,w,h,rgb):
    def ch(t,b): return struct.pack('>I',len(b))+t+b+struct.pack('>I',zlib.crc32(t+b)&0xffffffff)
    raw=b''.join(b'\0'+rgb[y*w*3:(y+1)*w*3] for y in range(h))
    Path(path).write_bytes(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(raw,6))+ch(b'IEND',b''))
levels=[int(x) for x in sys.argv[2:]]
tile=300
tiles=[]
for l in levels:
    w,h,px=read_ppm(f'build/w5/cover_L{l}.ppm')
    s=max(w,h)/tile
    out=bytearray(tile*tile*3)
    for y in range(tile):
        sy=min(h-1,int(y*s))
        for x in range(tile):
            sx=int(x*s)
            if sx<w and int(y*s)<h:
                i=(sy*w+sx)*3
                out[(y*tile+x)*3:(y*tile+x)*3+3]=px[i:i+3]
    tiles.append(bytes(out))
cols=4
rows=(len(tiles)+cols-1)//cols
W,H=tile*cols,tile*rows
canvas=bytearray(W*H*3)
for k,t in enumerate(tiles):
    x0,y0=(k%cols)*tile,(k//cols)*tile
    for y in range(tile):
        canvas[((y0+y)*W+x0)*3:((y0+y)*W+x0+tile)*3]=t[y*tile*3:(y+1)*tile*3]
png(sys.argv[1],W,H,bytes(canvas))
print(sys.argv[1],W,H,levels)
