import json,sys
S='C:/carver-scratch'
for l in sys.argv[1:]:
    p=S+'/cover/root/levels/'+l+'.carver.json'; d=json.load(open(p,encoding='utf8')); d['params']['mesher']='DualContouring'; json.dump(d,open(p,'w',encoding='utf8'))
