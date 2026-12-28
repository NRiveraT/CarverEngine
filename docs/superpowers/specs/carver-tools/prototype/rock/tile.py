# tile.py source.json out.json copies : the level's landmasses only, repeated side by side
import json,sys,copy
d=json.load(open(sys.argv[1],encoding='utf-8-sig')); k=int(sys.argv[3])
lm=[s for s in d['shapes'] if s.get('terrain',{}).get('kind')=='Landmass']
for s in lm:
    s.setdefault('layer',{})['visible']=True; s.pop('sculpt',None); s.pop('attach',None)
xs=[s['pos'][0]+p[0] for s in lm for p in s['pathPoints']]; zs=[s['pos'][2]+p[2] for s in lm for p in s['pathPoints']]
w=max(xs)-min(xs)+10; h=max(zs)-min(zs)+10
out=[]; n=1
for c in range(k):
    for s in lm:
        t=copy.deepcopy(s); t['id']=n; n+=1; t['pos'][0]+=w*(c%4); t['pos'][2]+=h*(c//4)
        t.get('layer',{}).pop('support',None)
        out.append(t)
d['shapes']=out; d['nextId']=n
for key in('chambers','passages'): d[key]=[]
d['sculpt']={'blocks':[]} if isinstance(d.get('sculpt'),dict) and 'blocks' in d['sculpt'] else d.get('sculpt')
d.pop('paint',None)
json.dump(d,open(sys.argv[2],'w'))
print(k,'copies',len(out),'landmasses',round(w),'x',round(h),'m each')
