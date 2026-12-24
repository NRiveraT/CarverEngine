# level.py : the test cliff. Writes cl_drawn (as drawn), cl_base (walls set back), and the scene file that both share.
# level.py add name base side.json...  : scene with pieces added as plain objects
import json,copy,sys,math,shutil,os
P='C:/carver-scratch'; L=P+'/cover/root/levels/'
CAM=[float(x) for x in os.environ.get('CAM','6,1.7,21').split(',')]
src=json.load(open(L+'s_none.carver.json')); sc=json.load(open(L+'s_none.scene.json')); basin=json.load(open('C:/Dev/CarverEngine/levels/MiningPlazaV3.scene.json'))
cliff=copy.deepcopy(next(m for m in basin['materials']['entries'] if 'Bedded cliff' in m['name'])); cliff.update(assetId='test-cliff',name='Test / Cliff'); 
for k,v in json.loads(os.environ.get('CLIFF','{}')).items(): cliff[k]=v
cliff['floorTint']={'rgb':json.loads(os.environ.get('MOSS','[0.44,0.74,0.24]'))}; cliff['floorSlope']=.62
turf=next(m for m in sc['materials']['entries'] if m['assetId']=='bob34-turf')
extra=[]
DRY=os.environ.get('LAND')=='dry'
for k,(col,r) in {'grass':((.125,.215,.055),.95),'moss':((.13,.24,.06),.95),'crystal':((.16,.55,.80),.12),'blade-r':((.070,.115,.031),.85),'blade-a':((.095,.180,.040),.8),'blade-b':((.135,.235,.048),.8),'blade-c':((.205,.300,.070),.8),'blade-d':((.40,.35,.15),.85),'leaf-i':((.010,.022,.008),.9),'leaf-a':((.036,.088,.024),.7),'leaf-b':((.075,.150,.034),.7),'leaf-c':((.145,.225,.055),.7),'flower':((.86,.80,.52),.8)}.items():
    col=[col[0]*2.0+.01,col[1]*1.15,col[2]*1.9] if DRY and k.startswith('leaf') else col; m=copy.deepcopy(turf); m.update(assetId='test-'+k,name='Test / '+k,floorTint={'rgb':[1,1,1]},floorSlope=0.0,roughness=r,baseColor={'rgb':list(col)}); extra.append(m)
soil=copy.deepcopy(next(m for m in basin['materials']['entries'] if os.environ.get('SOILMAT','Sandy gravel') in m['name'])); soil.update(assetId='test-soil',name='Test / soil',floorTint={'rgb':[1,1,1]},floorSlope=0.0,baseColor={'rgb':json.loads(os.environ.get('SOIL','[0.165,0.245,0.080]'))}); extra.append(soil)
base=[x for x in src['shapes'] if x['id']==18][0]
def land(id,name,pts,pos,depth,skirt,blend,mat,noise=0,freq=.12):
    s=copy.deepcopy(base); s.update(id=id,name=name,pathPoints=[[p[0],0,p[1]] for p in pts],pos=pos,blend=blend,rotationDeg=[0,0,0])
    s['terrain'].update(depth=depth,skirt=skirt,noise=noise,frequency=freq,material=('asset://'+mat if mat else ''),overrides=[]); return s
def area(p): return sum(p[i][0]*p[(i+1)%len(p)][1]-p[(i+1)%len(p)][0]*p[i][1] for i in range(len(p)))/2
def inset(p,d):
    s=1 if area(p)>0 else -1; out=[]; n=len(p)
    for i in range(n):
        a,b,c=p[i-1],p[i],p[(i+1)%n]
        def nor(u,v): l=math.hypot(v[0]-u[0],v[1]-u[1]); return (-(v[1]-u[1])/l*s,(v[0]-u[0])/l*s)
        n1,n2=nor(a,b),nor(b,c); k=1+n1[0]*n2[0]+n1[1]*n2[1]; out.append([b[0]+d*(n1[0]+n2[0])/max(k,.4),b[1]+d*(n1[1]+n2[1])/max(k,.4)])
    return out
front=[[-36,4],[-29,6.5],[-23,3],[-17,-1.5],[-10,-2],[-5,1.8],[1,3.6],[6,1],[11,-3.5],[17,-3],[22,1.5],[29,4],[36,1]]
if os.environ.get('MOVE'):
    i,dx,dz=os.environ['MOVE'].split(','); front[int(i)][0]+=float(dx); front[int(i)][1]+=float(dz)
outline=front+[[38,-30],[-38,-30]]
H=float(os.environ.get('HEIGHT','13'))
floor=land(1,'floor',[[-90,-60],[90,-60],[90,60],[-90,60]],[0,0,0],3,0,0,os.environ.get('FLOOR','test-grass'))
hill=[[-24,2],[-15,8],[-3,10],[9,7],[20,9],[27,1],[22,-12],[4,-17],[-16,-14]]
def level(name,pts,h=H,skirt=1.4,noise=.5,blend=.5,mat=''):
    d=copy.deepcopy(src); d['shapes']=[floor,land(18,'cliff',pts,[0,h,0],h+2,skirt,blend,mat,noise,.11)]; d['nextId']=100
    json.dump(d,open(L+name+'.carver.json','w'))
def scene(name,sides):
    d=copy.deepcopy(sc); d['materials']['entries']=[m for m in d['materials']['entries'] if m['assetId'].startswith('bob34')]+[cliff]+extra; d['materials'].update(rock='asset://bob34-turf',cliff={'enabled':True,'material':'asset://test-cliff','slope':50.0,'slopeFade':8.0,'weathering':.35},terrainContrast=.85); d['actors']=[]; d['lights']=[]; d['organization']=[]; d['playerStart']=[0,.2,50]
    d['render']['sun'].update(azimuthDeg=float(os.environ.get('SUN','130').split(',')[0]),elevationDeg=float(os.environ.get('SUN','130,42').split(',')[1]))
    d['render']['fovDeg']=float(os.environ.get('FOV','75'))
    for k,v in json.loads(os.environ.get('RENDER','{"skyOcclusion":false,"skyAmbientFloor":0.41}')).items(): d['render'][k]=v
    proto=copy.deepcopy(sc['objects'][0]); d['objects']=[]; d['models']=[]
    o=copy.deepcopy(proto); o.update(id=900,name='Stand',brushType='Standalone',shape='Box',material='',model='',modelId='',collides=True,castShadows=False,bevels=[],cutBevels=[])
    o['transform']={'position':[CAM[0],CAM[1]-1.72,CAM[2]],'rotationDeg':[0,0,0],'scale':[.5,.1,.5]}; d['objects'].append(o)
    n=0
    for f,mat in sides:
        js=json.load(open(f)); js=js if isinstance(js,list) else [js]; m=next(e for e in d['materials']['entries'] if e['assetId']==mat); src_=os.path.dirname(f) or '.'
        for j in js:
            mm='side_'+j['revision'][:10]; q=src_+'/'+j['revision']+'.cmesh'; q=q if os.path.exists(q) else src_+'/assets/imported/'+j['revision']+'.cmesh'; shutil.copy(q,P+'/cover/root/assets/imported/')
            d['models'].append({'assetId':'','completeMaps':True,'name':mm,'revision':j['revision'],'scale':1.0,'source':'','slots':[{'key':'cover','material':m['name'],'count':j['count'],'lo':j['lo'],'hi':j['hi']}]})
            o=copy.deepcopy(proto); o.update(id=910+n,name='Pieces',brushType='Standalone',shape='Box',material='asset://'+mat,model=mm,modelId='',collides=False,bevels=[],cutBevels=[]); o['transform']={'position':[0,0,0],'rotationDeg':[0,0,0],'scale':[1,1,1]}; o['albedo']={'rgb':[1,1,1]}; d['objects'].append(o); n+=1
    d['nextId']=1000; json.dump(d,open(L+name+'.scene.json','w'))
if len(sys.argv)>1 and sys.argv[1]=='add':
    name,b=sys.argv[2:4]; shutil.copy(L+b+'.carver.json',L+name+'.carver.json'); a=sys.argv[4:]; scene(name,list(zip(a[::2],a[1::2]))); print(name,'ok')
elif len(sys.argv)>1 and sys.argv[1]=='one':
    name,b,sides=sys.argv[2:5]; open(L+name+'.carver.json','w').write(open(L+b+'.carver.json').read().replace('asset://test-grass','asset://test-soil')); js=sum((json.load(open(f)) for f in sys.argv[5:]),[]); tmp=[]
    for m in sorted({j['mat'] for j in js}): f=os.path.dirname(sys.argv[5])+'/_'+m+'.json'; json.dump([j for j in js if j['mat']==m],open(f,'w')); tmp.append((f,m))
    scene(name,[(sides,'test-cliff')]+tmp); f=L+name+'.scene.json'; d=json.load(open(f)); d['materials']['rock']='asset://test-soil'; json.dump(d,open(f,'w'))   # the land under the soil has the soil's colour
else:
    level('hl_drawn',hill,7.5,15,1.1,2.5,'test-grass'); scene('hl_drawn',[]); level('cl_drawn',outline); level('cl_base',inset(outline,float(os.environ.get('BACK','1.0')))); scene('cl_drawn',[]); scene('cl_base',[]); print('area',area(outline))
