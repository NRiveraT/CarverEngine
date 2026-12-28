// Glass that water covers. Water replaces the picture behind it, so this glass
// has to be in that picture already. Drawn once into the picture behind the
// water, with the parts on the far side of the surface. For an eye in the water it
// is drawn once more over the water, with the parts on the near side.
#define CARVER_WATER 1
#define CARVER_LIT 1
#define CARVER_GLASS 1
#define PSMain MeshPixel
#include "mesh.hlsl"
#undef PSMain
// WaterPass.inl binds these to slots that glass has no use for.
#define fields lampMap
#define fieldState lampSampler
#define groundMap occlusionMap
#define groundState occlusionSampler
#define sheetMap contactMap
#define sheetState contactSampler
#include "water_height.hlsli"
#define WATER_EVEN 1
#include "water_murk.hlsli"
bool Covered(float3 p) {return Within(water,p.xz) && p.y<SurfaceHeight(water,p.xz);}
float4 PSMain(VSOut i,bool front : SV_IsFrontFace) : SV_Target0 {
  float4 color=MeshPixel(i,front);
  const float3 ray=i.worldPos-frame.cameraPos.xyz;
  const float3 lens=frame.cameraPos.xyz+ray*(water.view.x/max(dot(ray,frame.viewProj[3].xyz),1e-3));
  const bool under=Covered(i.worldPos),eye=Covered(lens);
  // options.y: 1 = over the water, 0 = into the picture behind it
  if((under==eye)!=(water.options.y>.5)) discard;
  if(eye && under) {
    const float metres=length(ray);
    const Murk murk=Through(frame.cameraPos.xyz,ray/max(metres,1e-4),metres,0,0);
    color.rgb=color.rgb*murk.left+murk.added;
  }
  return color;
}
