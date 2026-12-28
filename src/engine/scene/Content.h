#pragma once
#include "BodyRig.h"
#include "Scene.h"
#include <atomic>

namespace cave {
// A revision is a snapshot. Levels pin their own cache keys until explicitly
// updated, so publishing another revision never invalidates an open level.
struct SourceNode {
  std::string name;
  int parent=-1, mesh=-1;
  std::vector<float> local;
  bool active=false;
};
BOOST_DESCRIBE_STRUCT(SourceNode,(),(name,parent,mesh,local))

struct SourceSlot {
  std::string key, alpha="OPAQUE", occlusion;
  bool doubleSided=false;
  float cutoff=.5f;
  SurfaceMaterial surface;
  glm::vec3 average{1};
};
BOOST_DESCRIBE_STRUCT(SourceSlot,(),(key,alpha,occlusion,doubleSided,cutoff,surface,average))

struct ContentAsset {
  int version=1;
  int selectedNode=-1; // -1 imports the active static scene
  std::string label;
  ModelAsset model;
  std::vector<SourceNode> nodes;
  std::vector<SourceSlot> materials;
  std::vector<std::string> textures;
  size_t bytes=0,vertices=0,indices=0,images=0,masked=0;
};
BOOST_DESCRIBE_STRUCT(ContentAsset,(),(version,selectedNode,label,model,nodes,materials,textures,bytes,vertices,indices,images,masked))

struct ImportProgress {
  std::atomic<bool> cancel=false;
  std::atomic<int> percent=0;
};
struct ContentResult {
  std::string clipBaseRevision;
  ContentAsset asset;
  std::string error;
};
ContentResult ConvertContent(const std::filesystem::path&,const std::string&,float,
                             const std::string& id,bool analysis,ImportProgress&,int node=-1,
                             bool leaveMoves=false); // leaveMoves: moves of assets/moves are not kept in the mesh
// A person: her bones become Carver's (BodyRig.h) before anything is stored. `report` says what was found, also after an error.
ContentResult ConvertPerson(const std::filesystem::path&,const std::string& name,const std::string& id,const RigSettings&,
                            BodyReport& report,ImportProgress&);
ContentResult AttachAnimation(const std::filesystem::path& path,const std::string& assetId,ImportProgress& progress);
std::vector<std::string> ContentIndex(bool surfaces=false);
std::string NewContentId();
size_t CatalogGeneration();
bool SaveSurface(SurfaceMaterial&,std::string& status);
SurfaceMaterial ReadSurface(const std::string&);
bool UseSurface(MaterialLibrary&,const std::string&,std::string& status);
ContentAsset ReadContent(const std::string& id);
bool PublishContent(const ContentAsset&,std::string& error);
bool AttachContent(Scene&,const ContentAsset&,std::string& status,bool preserve=true);
} // namespace cave
