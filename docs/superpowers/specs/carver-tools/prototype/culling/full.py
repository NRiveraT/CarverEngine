S='C:/carver-scratch/cl/'
t=open(S+'src/shaders/scene_cull.hlsl',encoding='utf8').read().replace('\r\n','\n')
def r(a,b):
    global t
    assert t.count(a)==1,a; t=t.replace(a,b)
r('  float2 l=(float2(low.x,-high.y)*.5+.5)*screen.xy-2;\n  float2 h=(float2(high.x,-low.y)*.5+.5)*screen.xy+2;\n  if(any(l<0)||any(h>=screen.xy)) return true;\n',
  '  float2 l=max((float2(low.x,-high.y)*.5+.5)*screen.xy-2,0);\n  float2 h=min((float2(high.x,-low.y)*.5+.5)*screen.xy+2,screen.xy-1);\n')
r('  if(any(last-first>4)) return true;\n','')
open(S+'full_src/scene_cull.hlsl','w',encoding='utf8').write(t); print('ok')
