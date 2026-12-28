# thumbs.py : small crops of the real renders for the preset buttons
import struct,zlib,sys
def rd(p):
    b=open(p,'rb').read(); pos=8; idat=b''
    while pos<len(b):
        n,=struct.unpack_from('>I',b,pos); t=b[pos+4:pos+8]; d=b[pos+8:pos+8+n]; pos+=12+n
        if t==b'IHDR': w,h,bd,ct=struct.unpack_from('>IIBB',d)
        if t==b'IDAT': idat+=d
    ch={2:3,6:4}[ct]; raw=zlib.decompress(idat); st=w*ch; rows=[]; prev=bytearray(st); q=0
    for y in range(h):
        f=raw[q]; line=bytearray(raw[q+1:q+1+st]); q+=1+st
        if f==1:
            for i in range(ch,st): line[i]=(line[i]+line[i-ch])&255
        elif f==2:
            for i in range(st): line[i]=(line[i]+prev[i])&255
        elif f==3:
            for i in range(st): line[i]=(line[i]+(((line[i-ch] if i>=ch else 0)+prev[i])>>1))&255
        elif f==4:
            for i in range(st):
                a=line[i-ch] if i>=ch else 0; b2=prev[i]; c=prev[i-ch] if i>=ch else 0; pp=a+b2-c; pa,pb,pc=abs(pp-a),abs(pp-b2),abs(pp-c)
                line[i]=(line[i]+(a if pa<=pb and pa<=pc else b2 if pb<=pc else c))&255
        rows.append(line); prev=line
    return w,h,ch,rows
def wr(p,w,h,data):
    ch=lambda t,d: struct.pack('>I',len(d))+t+d+struct.pack('>I',zlib.crc32(t+d))
    open(p,'wb').write(b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(data,9))+ch(b'IEND',b''))
def crop(src,dst,x0,y0,k,w,h):
    W,H,c,r=rd(src); out=bytearray()
    for y in range(h):
        out+=b'\0'
        for x in range(w):
            s=[0,0,0]
            for j in range(k):
                row=r[y0+y*k+j]
                for i in range(k):
                    o=(x0+x*k+i)*c; s[0]+=row[o]; s[1]+=row[o+1]; s[2]+=row[o+2]
            out+=bytes(v//(k*k) for v in s)
    wr(dst,w,h,bytes(out))
for s in sys.argv[1:]: crop('p_%s.png'%s,'t_%s.png'%s,430,380,2,180,110)
