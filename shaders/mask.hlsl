#include "material_depth.hlsli"
void PSMain(VSOut i) { SurfaceOpacity(i,matLayers.x); }
