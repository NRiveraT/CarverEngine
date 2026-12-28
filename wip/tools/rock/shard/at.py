# at.py level name x y z dist up : truth, today and new of a place from four sides, side by side
import subprocess,sys,math,os
lv,name=sys.argv[1],sys.argv[2]; x,y,z,d,u=map(float,sys.argv[3:8]); views=[]
for yaw in (0,90,180,270):
    a=math.radians(yaw); views+=['%.3f'%(x+math.sin(a)*d),'%.3f'%(y+u),'%.3f'%(z+math.cos(a)*d),str(yaw),'%.1f'%(-math.degrees(math.atan2(u,d)))]
w,h='460','330'; subprocess.run(['./march.exe',lv,name+'_t.bmp',w,h,'60']+views,check=True)
for tag,env in (('o',{'CL_OLD':'1'}),('n',{})):
    e=dict(os.environ); e.update(env); r=subprocess.run(['./shard.exe',lv,str(x),str(y),str(z),'2',name+'_'+tag+'.bmp',w,h,'60']+views,env=e,capture_output=True,text=True); print(tag,r.stdout.splitlines()[1],r.stdout.splitlines()[-1])
subprocess.run([sys.executable,'../../crop.py',','.join(name+'_'+t+'.bmp' for t in 'ton'),name+'.png'],check=True)
