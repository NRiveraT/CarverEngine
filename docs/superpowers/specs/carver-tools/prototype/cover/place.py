# place.py outName [coverJson material]... : scratch level = BobOmb copy + cover meshes as plain objects
import json,sys,shutil
S='C:/carver-scratch'
src=S+'/uilv/BobOmbBattlefield'; out=S+'/cover/root/levels/'+sys.argv[1]
d=json.load(open(src+'.scene.json',encoding='utf8'))
base=next(e for e in d['materials']['entries'] if e['name']=='Battlefield / Turf')
looks={'grass':((.2016,.348,.066),.9),'snow':((.80,.84,.90),.55),'paving':((.42,.40,.37),.8),'slime':((.17,.46,.10),.22),'sand':((.72,.55,.31),.95),'moss':((.13,.24,.06),.95),'rock':((.40,.36,.31),.9),
       'clay':((.5,.5,.5),.9)}
made=set()
def mat(k):
    if k in made: return 'asset://cover-'+k
    made.add(k); m=json.loads(json.dumps(base)); c,r=looks[k]
    m.update(assetId='cover-'+k,name='Cover / '+k,floorTint={'rgb':[1,1,1]},floorSlope=0.0,roughness=r); m['baseColor']={'rgb':list(c)}; d['materials']['entries'].append(m); return 'asset://cover-'+k
args=sys.argv[2:]
strip=[a for a in args if a.startswith('strip=')]; args=[a for a in args if not a.startswith('strip=')]
d["objects"]=[o for o in d["objects"]]
for a,b in zip(args[::2],args[1::2]):
    j=json.load(open(a)); name='cover_'+j['revision'][:8]
    shutil.copy(S+'/cover/out/assets/imported/'+j['revision']+'.cmesh',S+'/cover/root/assets/imported/')
    d['models'].append({'assetId':'','completeMaps':True,'name':name,'revision':j['revision'],'scale':1.0,'source':'','slots':[{'key':'cover','material':'Cover / '+b,'count':j['count'],'lo':j['lo'],'hi':j['hi']}]}); mid=mat(b)
    o=json.loads(json.dumps(d['objects'][0])); o.update(id=d['nextId'],name='Cover',brushType='Standalone',shape='Box',material=mid,model=name,modelId='',collides=False,bevels=[],cutBevels=[])
    o['transform']={'position':[0,0,0],'rotationDeg':[0,0,0],'scale':[1,1,1]}; o['albedo']={'rgb':[1,1,1]}; d['nextId']+=1; d['objects'].append(o)
json.dump(d,open(out+'.scene.json','w',encoding='utf8'))
c=json.load(open(src+'.carver.json',encoding='utf8'))
json.dump(c,open(out+'.carver.json','w',encoding='utf8'))
print('ok',len(d['objects']))
