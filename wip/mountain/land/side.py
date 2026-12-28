# side.py out.bmp a.bmp b.bmp ... : pictures of equal height side by side
import struct,sys
def bmp(p):
    b=open(p,'rb').read(); o=struct.unpack_from('<I',b,10)[0]; w,h=struct.unpack_from('<ii',b,18); return b[o:],w,h
ims=[bmp(k) for k in sys.argv[2:]]; h=ims[0][2]; W=sum(i[1] for i in ims); st=(W*3+3)&~3; body=bytearray()
for y in range(h):
    r=b"".join(d[y*((w*3+3)&~3):][:w*3] for d,w,_ in ims); body+=r+b"\0"*(st-W*3)
open(sys.argv[1],"wb").write(b"BM"+struct.pack("<IHHI",54+len(body),0,0,54)+struct.pack("<IiiHHIIiiII",40,W,h,1,24,0,0,0,0,0,0)+body)
