# ground.py land x z eye : height for a camera that stands on the land, engine coordinates
import struct,sys
f=open(sys.argv[1],'rb'); h=struct.unpack('<4I4f',f.read(32)); n=h[2]; x,z=float(sys.argv[2]),float(sys.argv[3]); i=round((x+(n-1)*h[4]/2)/h[4]); j=round((z+(n-1)*h[4]/2)/h[4]); f.seek(32+4*(j*n+i)); print('%.2f'%(struct.unpack('<f',f.read(4))[0]+float(sys.argv[4])))
