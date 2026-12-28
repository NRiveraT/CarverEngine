# sheet.py out cols w h file[:x,y,w,h]... : put pictures side by side, scaled by whole steps (plain BMP in, PNG out)
import struct,sys,zlib
def bmp(p):
    b=open(p,'rb').read(); o,=struct.unpack_from('<I',b,10); w,h=struct.unpack_from('<ii',b,18); n=struct.unpack_from('<H',b,28)[0]//8; st=(w*n+3)//4*4; H=abs(h)
    return w,H,n,lambda y:b[o+(y if h<0 else H-1-y)*st:o+(y if h<0 else H-1-y)*st+w*n]
out,cols,W,H=sys.argv[1],int(sys.argv[2]),int(sys.argv[3]),int(sys.argv[4]); files=sys.argv[5:]; gap=8; rows=-(-len(files)//cols); TW=cols*W+(cols-1)*gap; TH=rows*H+(rows-1)*gap; img=[bytearray(b'\xff'*(TW*3)) for _ in range(TH)]
for i,f in enumerate(files):
    c=f.split('@'); w,h,n,row=bmp(c[0]); x0,y0,cw,ch=map(int,c[1].split(',')) if len(c)>1 else (0,0,w,h); s=cw//W; X=(i%cols)*(W+gap); Y=(i//cols)*(H+gap)
    for y in range(H):
        acc=[0]*(W*3)
        for sy in range(s):
            r=row(y0+y*s+sy)
            for k in range(3):
                ch3=r[x0*n+2-k:(x0+W*s)*n:n]
                for sx in range(s):
                    part=ch3[sx::s]
                    for q in range(W): acc[q*3+k]+=part[q]
        d=s*s; img[Y+y][X*3:(X+W)*3]=bytes(a//d for a in acc)
c=lambda t,d: struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
open(out,'wb').write(b'\x89PNG\r\n\x1a\n'+c(b'IHDR',struct.pack('>IIBBBBB',TW,TH,8,2,0,0,0))+c(b'IDAT',zlib.compress(b''.join(b'\0'+bytes(r) for r in img),6))+c(b'IEND',b''))
