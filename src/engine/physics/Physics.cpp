#include "Physics.h"
#include <game/Gameplay.h>

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <glm/gtc/quaternion.hpp>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/RegisterTypes.h>

#include <SDL3/SDL_log.h>
#include <meshoptimizer.h>

#include <algorithm>
#include <map>
#include <bit>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <cmath>
#include <cstdarg>
#include <thread>

namespace cave {
namespace {

using namespace JPH;

// Layers, as in Jolt's HelloWorld: static geometry and moving things.
namespace Layers {
constexpr ObjectLayer NON_MOVING = 0;
constexpr ObjectLayer MOVING = 1;
constexpr ObjectLayer GHOST = 2;
constexpr ObjectLayer NUM_LAYERS = 3;
}  // namespace Layers

namespace BroadPhaseLayers {
constexpr BroadPhaseLayer NON_MOVING(0);
constexpr BroadPhaseLayer MOVING(1);
constexpr uint NUM_LAYERS(2);
}  // namespace BroadPhaseLayers

class ObjectLayerPairFilterImpl : public ObjectLayerPairFilter {
public:
  bool ShouldCollide(ObjectLayer a, ObjectLayer b) const override
  {
    return a!=Layers::GHOST && b!=Layers::GHOST && (a == Layers::MOVING || b == Layers::MOVING);
  }
};

class BPLayerInterfaceImpl final : public BroadPhaseLayerInterface {
public:
  uint GetNumBroadPhaseLayers() const override { return BroadPhaseLayers::NUM_LAYERS; }
  BroadPhaseLayer GetBroadPhaseLayer(ObjectLayer layer) const override
  {
    return layer == Layers::NON_MOVING ? BroadPhaseLayers::NON_MOVING : BroadPhaseLayers::MOVING;
  }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
  const char* GetBroadPhaseLayerName(BroadPhaseLayer layer) const override
  {
    return layer == BroadPhaseLayers::NON_MOVING ? "NON_MOVING" : "MOVING";
  }
#endif
};

class ObjectVsBroadPhaseLayerFilterImpl : public ObjectVsBroadPhaseLayerFilter {
public:
  bool ShouldCollide(ObjectLayer layer, BroadPhaseLayer bp) const override
  {
    return layer == Layers::MOVING || bp == BroadPhaseLayers::MOVING;
  }
};

void TraceImpl(const char* fmt, ...)
{
  va_list args;
  va_start(args, fmt);
  char buffer[1024];
  vsnprintf(buffer, sizeof(buffer), fmt, args);
  va_end(args);
  SDL_Log("Jolt: %s", buffer);
}

#ifdef JPH_ENABLE_ASSERTS
bool AssertFailedImpl(const char* expr, const char* msg, const char* file, uint line)
{
  SDL_Log("Jolt assert %s:%u: (%s) %s", file, line, expr, msg ? msg : "");
  return true;  // break into the debugger
}
#endif

Vec3 ToJolt(const glm::vec3& v) { return Vec3(v.x, v.y, v.z); }

// Jolt's stair walk lifts the capsule by the step-up, then moves it forward;
// once lifted, the round bottom rolls over any edge below the hemisphere's
// centre. So the height actually climbed is step-up + radius - a small margin
// (measured: tests/test_physics.cpp "stepHeight is the height actually
// climbed"). Subtracting it here makes PlayerDims::stepHeight mean the
// climbable height, which the reachability check relies on. It cannot go below
// about one radius: the round bottom alone climbs that much once stairs are on.
constexpr float kRoundBottomMargin = 0.015f;
float StairStepUp(const PlayerDims& s) { return std::max(0.01f, s.stepHeight - s.radius + kRoundBottomMargin); }
glm::vec3 ToGlm(Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

}  // namespace

struct Physics::Impl {
  std::unique_ptr<TempAllocatorImpl> temp;
  std::unique_ptr<JobSystemThreadPool> jobs;
  BPLayerInterfaceImpl bpInterface;
  ObjectVsBroadPhaseLayerFilterImpl objectVsBp;
  ObjectLayerPairFilterImpl objectPairs;
  PhysicsSystem system;
  struct StaticBody {
    BodyID id;
    uint64_t hash;
    size_t vertices,indices;
  };
  std::map<StaticKey,StaticBody> staticBodies;
  StaticBodyStats staticStats;
  struct Box {
    BodyID id;
    glm::vec3 size;
    glm::mat4 target;
    bool moving=false;
  };
  std::vector<Box> boxes;
  struct Prop {
    BodyID id;
    uint32_t instance=0;
    cave::Transform last;
    ActorState* owner=nullptr; // valid only within StepActors
  };
  std::vector<Prop> props;
  std::vector<glm::mat4> kinematic;
  float remainder=0;
  Ref<CharacterVirtual> character;
  float characterRadius = 0.35f, characterHeight = 1.8f;
  Vec3 gravity{0, -9.81f, 0};
};

Physics::Physics() = default;
Physics::~Physics() { Shutdown(); }

bool Physics::Init()
{
  RegisterDefaultAllocator();
  Trace = TraceImpl;
  JPH_IF_ENABLE_ASSERTS(AssertFailed = AssertFailedImpl;)
  Factory::sInstance = new Factory();
  RegisterTypes();

  impl_ = std::make_unique<Impl>();
  impl_->temp = std::make_unique<TempAllocatorImpl>(16 * 1024 * 1024);
  const int threads = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
  impl_->jobs = std::make_unique<JobSystemThreadPool>(cMaxPhysicsJobs, cMaxPhysicsBarriers, threads);
  impl_->system.Init(65536, 0, 65536, 10240, impl_->bpInterface, impl_->objectVsBp, impl_->objectPairs);
  impl_->system.SetGravity(impl_->gravity);
  return true;
}

void Physics::Shutdown()
{
  if (!impl_) return;
  impl_->character = nullptr;
  ClearActors();
  SetStaticMeshes({});
  impl_.reset();
  UnregisterTypes();
  delete Factory::sInstance;
  Factory::sInstance = nullptr;
}

void Physics::ClearActors()
{
  auto& bodies=impl_->system.GetBodyInterface();
  for (auto& prop:impl_->props) {
    bodies.RemoveBody(prop.id);
    bodies.DestroyBody(prop.id);
  }
  impl_->props.clear();
  impl_->remainder=0;
  SyncBoxes({});
}

static int DegreesOfFreedom(const MeshPart& m)
{
  int bits=(!m.lockX?1:0)|(!m.lockY?2:0)|(!m.lockZ?4:0);
  if (!m.fixedRotation) bits|=(!m.lockPitch?8:0)|(!m.lockYaw?16:0)|(!m.lockRoll?32:0);
  return bits;
}

static Quat Orientation(glm::mat3 basis)
{
  auto q=glm::normalize(glm::quat_cast(basis));
  return Quat(q.x,q.y,q.z,q.w);
}

// Compounds are authored relative to the actor pivot, not the center of mass.
static BodyID CreateProp(BodyInterface& bodies,ActorState& actor,const MeshPart& settings)
{
  auto pose=actor.Pose();
  StaticCompoundShapeSettings compound;
  const auto& parts=actor.asset.components;
  int count=0;
  for (int i=0;i<int(parts.size());++i) {
    auto* mesh=std::get_if<MeshPart>(&parts[i]);
    if (!mesh || !mesh->collisionBox) continue;
    if (++count>32) return {};
    auto shape=glm::scale(glm::mat4(1),pose.scale)*PartTransform(parts,i);
    glm::mat3 axes(shape);
    glm::vec3 half;
    for (int k=0;k<3;++k) {
      float size=glm::length(axes[k]);
      if (!(size>=.002f && size<=10000 && std::abs(shape[3][k])<100000)) return {};
      half[k]=size*.5f;
      axes[k]/=size;
    }
    if (glm::determinant(axes)<0) axes[0]=-axes[0];
    compound.AddShape(ToJolt(glm::vec3(shape[3])),Orientation(axes),new BoxShape(ToJolt(half),0));
  }
  auto result=compound.Create();
  if (result.HasError()) return {};
  BodyCreationSettings body(result.Get(),ToJolt(pose.position),Orientation(RotationMatrix(pose.rotationDeg)),
                            EMotionType::Dynamic,actor.collisionEnabled?Layers::MOVING:Layers::GHOST);
  body.mOverrideMassProperties=EOverrideMassProperties::CalculateInertia;
  body.mMassPropertiesOverride.mMass=std::clamp(settings.massKg,.01f,10000.f);
  body.mAllowedDOFs=static_cast<EAllowedDOFs>(DegreesOfFreedom(settings));
  body.mMotionQuality=EMotionQuality::LinearCast;
  body.mFriction=std::clamp(settings.friction,0.f,1.f);
  body.mRestitution=std::clamp(settings.restitution,0.f,1.f);
  body.mLinearDamping=std::clamp(settings.linearDamping,0.f,1.f);
  body.mAngularDamping=std::clamp(settings.angularDamping,0.f,1.f);
  body.mGravityFactor=std::clamp(settings.gravityFactor,-10.f,10.f);
  body.mLinearVelocity=ToJolt(actor.velocity);
  return bodies.CreateAndAddBody(body,EActivation::Activate);
}

void Physics::StepActors(ActorWorld& world,float dt)
{
  auto& bodies=impl_->system.GetBodyInterface();
  auto& props=impl_->props;
  for (auto& prop:props) prop.owner=nullptr;
  for (auto& actor:world.RuntimeTargets()) {
    actor.dynamicBody=false;
    if (!actor.alive || !actor.simulating || actor.holder!=-2 || actor.parented || actor.mobility!=Mobility::Movable) continue;
    auto pose=actor.Pose();
    auto it=std::find_if(props.begin(),props.end(),[&](auto& p){return p.instance==actor.instance;});
    if (it==props.end()) {
      if (props.size()>=256) continue;
      const MeshPart* settings=nullptr;
      for (auto& part:actor.asset.components) {
        settings=std::get_if<MeshPart>(&part);
        if (settings && settings->collisionBox) break;
        settings=nullptr;
      }
      if (!settings || !DegreesOfFreedom(*settings)) continue;
      auto id=CreateProp(bodies,actor,*settings);
      if (id.IsInvalid()) continue;
      props.push_back({id,actor.instance,pose});
      it=props.end()-1;
    }
    it->owner=&actor;
    actor.dynamicBody=true;
    if (pose.position!=it->last.position || pose.rotationDeg!=it->last.rotationDeg)
      bodies.SetPositionAndRotation(it->id,ToJolt(pose.position),Orientation(RotationMatrix(pose.rotationDeg)),EActivation::Activate);
    auto layer=actor.collisionEnabled?Layers::MOVING:Layers::GHOST;
    if (bodies.GetObjectLayer(it->id)!=layer) bodies.SetObjectLayer(it->id,layer);
    // Integrate frame forces as momentum even on frames shorter than one tick.
    actor.impulse+=actor.force*std::clamp(dt,0.f,4.f/60);
    if (actor.impulse!=glm::vec3(0)) {
      bodies.AddImpulse(it->id,ToJolt(actor.impulse));
      actor.impulse={};
    }
  }
  std::erase_if(props,[&](auto& prop){
    if (prop.owner) return false;
    bodies.RemoveBody(prop.id);
    bodies.DestroyBody(prop.id);
    return true;
  });
  world.CollectBoxes(impl_->kinematic);
  constexpr float step=1.f/60;
  impl_->remainder=std::clamp(impl_->remainder+dt,0.f,4*step);
  const float interval=std::floor(impl_->remainder/step)*step;
  const bool integrate=!props.empty() && interval>0;
  SyncBoxes(impl_->kinematic,integrate?interval:dt,integrate);
  while (impl_->remainder>=step) {
    if (!props.empty()) {
      impl_->system.Update(step,1,impl_->temp.get(),impl_->jobs.get());
    }
    impl_->remainder-=step;
  }
  for (auto& prop:props) {
    auto& actor=*prop.owner;
    actor.force={};
    actor.velocity=ToGlm(bodies.GetLinearVelocity(prop.id));
    auto q=bodies.GetRotation(prop.id);
    auto angles=RotationDegFromMatrix(glm::mat3_cast(glm::quat(q.GetW(),q.GetX(),q.GetY(),q.GetZ())));
    actor.base.rotationDeg+=angles-actor.Pose().rotationDeg;
    actor.base.position+=ToGlm(bodies.GetPosition(prop.id))-actor.Pose().position;
    prop.last=actor.Pose();
    prop.owner=nullptr;
  }
  if (!props.empty()) {
    LogicContext frame;
    frame.actors=&world.Actors();
    if (world.ResolveParents(frame,true)) {
      world.CollectBoxes(impl_->kinematic);
      SyncBoxes(impl_->kinematic,dt,false,true);
    }
  }
}

void Physics::SyncBoxes(const std::vector<glm::mat4>& boxes,float dt,bool integrate,bool afterPhysics)
{
  auto& pool=impl_->boxes;
  auto& bodies=impl_->system.GetBodyInterface();
  size_t used=0;
  for (const auto& world:boxes) {
    if (used>=1024) break;
    glm::mat3 basis(world);
    glm::vec3 extent;
    bool valid=true;
    for (int i=0;i<3;++i) {
      float length=glm::length(basis[i]);
      if (!(length>=.002f && length<=10000 && std::abs(world[3][i])<1000000)) { valid=false; break; }
      extent[i]=length*.5f;
      basis[i]/=length;
    }
    if (!valid || !(std::abs(glm::determinant(basis))>.9999f)) continue;
    if (glm::determinant(basis)<0) basis[0]=-basis[0];
    auto q=glm::normalize(glm::quat_cast(basis));
    Quat orientation(q.x,q.y,q.z,q.w);
    auto center=ToJolt(glm::vec3(world[3]));
    if (used==pool.size()) {
      BodyCreationSettings body(new BoxShape(ToJolt(extent),0),center,orientation,
                                EMotionType::Kinematic,Layers::MOVING);
      auto id=bodies.CreateAndAddBody(body,EActivation::DontActivate);
      if (id.IsInvalid()) break;
      pool.push_back({id,extent,world});
    } else {
      auto& slot=pool[used];
      if (world==slot.target) {
        // A second sync for simulated branches must not zero the ground
        // velocity of an unrelated platform that just moved.
        if (slot.moving && !afterPhysics) {
          bodies.SetLinearAndAngularVelocity(slot.id,Vec3::sZero(),Vec3::sZero());
          slot.moving=false;
        }
        ++used;
        continue;
      }
      slot.target=world;
      if (glm::any(glm::greaterThan(glm::abs(slot.size-extent),glm::vec3(.00001f)))) {
        bodies.SetShape(slot.id,new BoxShape(ToJolt(extent),0),true,EActivation::DontActivate);
        slot.size=extent;
      }
      // MoveKinematic provides ground velocity to the character and contacts
      // to free bodies. Without a rigid-body step publish the pose ourselves.
      const auto displacement=center-bodies.GetPosition(slot.id);
      const bool continuous=dt>1.e-6f && displacement.LengthSq()<16.f;
      slot.moving=continuous;
      if (continuous) bodies.MoveKinematic(slot.id,center,orientation,dt);
      else bodies.SetLinearAndAngularVelocity(slot.id,Vec3::sZero(),Vec3::sZero());
      if (!integrate || !continuous)
        bodies.SetPositionAndRotationWhenChanged(slot.id,center,orientation,EActivation::DontActivate);
    }
    ++used;
  }
  while (pool.size()>used) {
    auto id=pool.back().id;
    bodies.RemoveBody(id);
    bodies.DestroyBody(id);
    pool.pop_back();
  }
}

bool Physics::MatchesStatic(StaticKey key,uint64_t hash,size_t vertices,size_t indices) const
{
  if (!impl_ || !hash || key.kind==StaticKey::Anonymous) return false;
  auto it=impl_->staticBodies.find(key);
  if (it==impl_->staticBodies.end()) return false;
  auto& old=it->second;
  return old.hash==hash && old.vertices==vertices && old.indices==indices;
}

StaticBodyStats Physics::StaticStats() const {return impl_ ? impl_->staticStats : StaticBodyStats{};}

static uint64_t StaticFingerprint(const StaticMesh& mesh)
{
  uint64_t h=1469598103934665603ull;
  for (auto p:mesh.positions)
    for (int axis=0;axis<3;++axis) h=(h^std::bit_cast<uint32_t>(p[axis]))*1099511628211ull;
  for (auto i:mesh.indices) h=(h^i)*1099511628211ull;
  return h ? h : 1;
}

void Physics::SetStaticMeshes(const std::vector<StaticMesh>& meshes)
{
  BodyInterface& bi=impl_->system.GetBodyInterface();
  auto& current=impl_->staticBodies;
  auto& stats=impl_->staticStats;
  stats={};
  std::map<StaticKey,Impl::StaticBody> next;
  auto wake=[&](BodyID id) {
    if (impl_->props.empty()) return;
    auto bounds=bi.GetTransformedShape(id).GetWorldSpaceBounds();
    bounds.ExpandBy(Vec3::sReplicate(.05f));
    bi.ActivateBodiesInAABox(bounds,SpecifiedBroadPhaseLayerFilter(BroadPhaseLayers::MOVING),
                              SpecifiedObjectLayerFilter(Layers::MOVING));
  };
  auto remove=[&](BodyID id) {
    wake(id);
    bi.RemoveBody(id);
    bi.DestroyBody(id);
    ++stats.removed;
  };
  int64_t anonymous=0;
  for (const StaticMesh& mesh:meshes) {
    auto key=mesh.key;
    const bool keyed=key.kind!=StaticKey::Anonymous;
    if (!keyed) key.x=++anonymous;
    if (next.contains(key)) { ++stats.rejected; continue; }
    const uint64_t hash=!keyed ? 0 : mesh.hash ? mesh.hash : StaticFingerprint(mesh);
    auto old=current.find(key);
    if (keyed && old!=current.end() && hash==old->second.hash &&
        (mesh.retain || MatchesStatic(key,hash,mesh.positions.size(),mesh.indices.size()))) {
      next.insert(current.extract(old));
      ++stats.reused;
      continue;
    }
    if (mesh.retain || mesh.indices.size()<3 || mesh.indices.size()%3 ||
        *std::max_element(mesh.indices.begin(),mesh.indices.end())>=mesh.positions.size()) {
      ++stats.rejected;
      if (old!=current.end() && keyed) next.insert(current.extract(old));
      continue;
    }
    // Weld identical positions first: Jolt finds triangle neighbours through
    // shared vertex indices, and needs them to tell real corners from flat
    // internal edges.
    std::vector<unsigned int> remap(mesh.positions.size());
    const size_t unique = meshopt_generateVertexRemap(remap.data(), mesh.indices.data(), mesh.indices.size(),
                                                      mesh.positions.data(), mesh.positions.size(), sizeof(glm::vec3));
    std::vector<glm::vec3> welded(unique);
    meshopt_remapVertexBuffer(welded.data(), mesh.positions.data(), mesh.positions.size(), sizeof(glm::vec3), remap.data());
    std::vector<unsigned int> indices(mesh.indices.size());
    meshopt_remapIndexBuffer(indices.data(), mesh.indices.data(), mesh.indices.size(), remap.data());

    VertexList verts;
    verts.reserve(welded.size());
    for (const glm::vec3& p : welded) verts.push_back(Float3(p.x, p.y, p.z));
    IndexedTriangleList tris;
    tris.reserve(indices.size() / 3);
    for (size_t i = 0; i + 2 < indices.size(); i += 3)
      tris.push_back(IndexedTriangle(indices[i], indices[i + 1], indices[i + 2]));
    MeshShapeSettings settings(std::move(verts), std::move(tris));
    ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) {
      SDL_Log("Jolt mesh shape: %s", result.GetError().c_str());
      ++stats.rejected;
      if (old!=current.end() && keyed) next.insert(current.extract(old));
      continue;
    }
    BodyCreationSettings body(result.Get(), RVec3::sZero(), Quat::sIdentity(), EMotionType::Static, Layers::NON_MOVING);
    const BodyID id=bi.CreateAndAddBody(body,EActivation::DontActivate);
    if (id.IsInvalid()) {
      ++stats.rejected;
      if (old!=current.end() && keyed) next.insert(current.extract(old));
      continue;
    }
    if (old!=current.end()) {
      remove(old->second.id);
      current.erase(old);
    }
    next.emplace(key,Impl::StaticBody{id,hash,mesh.positions.size(),mesh.indices.size()});
    ++stats.created;
    wake(id);
  }
  for (auto& [key,entry]:current) remove(entry.id);
  current.swap(next);
  if (stats.created || stats.removed) impl_->system.OptimizeBroadPhase();
}

// A capsule standing on the origin: the character's position is its feet.
static RefConst<Shape> CharacterCapsule(float radius, float height)
{
  const float halfCylinder = std::max(0.01f, 0.5f * height - radius);
  return RotatedTranslatedShapeSettings(Vec3(0, halfCylinder + radius, 0), Quat::sIdentity(), new CapsuleShape(halfCylinder, radius))
      .Create()
      .Get();
}

void Physics::CreateCharacter(const PlayerDims& s, const glm::vec3& feet)
{
  const float radius = s.radius;
  RefConst<Shape> shape = CharacterCapsule(radius, s.height);
  impl_->characterRadius = radius;
  impl_->characterHeight = s.height;
  Ref<CharacterVirtualSettings> settings = new CharacterVirtualSettings();
  settings->mShape = shape;
  settings->mMaxSlopeAngle = DegreesToRadians(s.maxSlopeDeg);
  settings->mSupportingVolume = Plane(Vec3::sAxisY(), -radius);  // only the bottom sphere supports
  impl_->character = new CharacterVirtual(settings, RVec3(feet.x, feet.y, feet.z), Quat::sIdentity(), &impl_->system);
}

// As Jolt's CharacterVirtual sample crouches: swap the shape, refused when the
// new one would overlap something (no room to stand up).
bool Physics::SetCharacterHeight(float height)
{
  CharacterVirtual* c = impl_->character;
  if (!c) return false;
  if (std::abs(height - impl_->characterHeight) < 1e-4f) return true;
  RefConst<Shape> shape = CharacterCapsule(impl_->characterRadius, height);
  if (!c->SetShape(shape, 1.5f * impl_->system.GetPhysicsSettings().mPenetrationSlop,
                   impl_->system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING), impl_->system.GetDefaultLayerFilter(Layers::MOVING), {},
                   {}, *impl_->temp))
    return false;
  impl_->characterHeight = height;
  return true;
}

float Physics::CharacterHeight() const { return impl_ ? impl_->characterHeight : 0.0f; }

void Physics::TeleportCharacter(const glm::vec3& feet)
{
  if (!impl_->character) return;
  impl_->character->SetPosition(RVec3(feet.x, feet.y, feet.z));
  impl_->character->SetLinearVelocity(Vec3::sZero());
}

void Physics::UpdateCharacter(float dt, const glm::vec3& wish, bool jump, const PlayerDims& s, float airControl)
{
  CharacterVirtual* c = impl_->character;
  if (!c || dt <= 0.0f) return;
  c->SetMaxSlopeAngle(DegreesToRadians(s.maxSlopeDeg));
  c->UpdateGroundVelocity();

  // Velocity rule from Jolt's CharacterVirtual sample.
  const Vec3 current = c->GetLinearVelocity();
  const Vec3 desired = ToJolt(wish);
  Vec3 velocity;
  if (c->GetGroundState() == CharacterBase::EGroundState::OnGround) {
    velocity = c->GetGroundVelocity() + desired;
    if (jump && s.jumpHeight > 0.0f) velocity += Vec3(0, std::sqrt(2.0f * 9.81f * s.jumpHeight), 0);
  } else {
    // Steer towards the wished velocity by airControl; keep the vertical.
    const float a = std::clamp(airControl, 0.0f, 1.0f);
    velocity = Vec3(current.GetX() + (desired.GetX() - current.GetX()) * a, current.GetY(),
                    current.GetZ() + (desired.GetZ() - current.GetZ()) * a);
  }
  velocity += impl_->gravity * dt;
  c->SetLinearVelocity(velocity);

  CharacterVirtual::ExtendedUpdateSettings update;
  update.mWalkStairsStepUp = Vec3(0, StairStepUp(s), 0);
  update.mStickToFloorStepDown = Vec3(0, -s.stepHeight, 0);
  c->ExtendedUpdate(dt, impl_->gravity, update,
                    impl_->system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING),
                    impl_->system.GetDefaultLayerFilter(Layers::MOVING), {}, {}, *impl_->temp);
}

glm::vec3 Physics::CharacterFeet() const
{
  if (!impl_ || !impl_->character) return glm::vec3(0.0f);
  const RVec3 p = impl_->character->GetPosition();
  return {static_cast<float>(p.GetX()), static_cast<float>(p.GetY()), static_cast<float>(p.GetZ())};
}

bool Physics::CharacterOnGround() const
{
  return impl_ && impl_->character && impl_->character->GetGroundState() == CharacterBase::EGroundState::OnGround;
}

bool Physics::Raycast(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, RayHit& hit,bool terrainOnly) const
{
  RRayCast ray(RVec3(origin.x, origin.y, origin.z), ToJolt(glm::normalize(dir) * maxDistance));
  RayCastResult result;
  const auto& query=impl_->system.GetNarrowPhaseQuery();
  if (terrainOnly) {
    if (!query.CastRay(ray,result,{},SpecifiedObjectLayerFilter(Layers::NON_MOVING))) return false;
  } else if (!query.CastRay(ray,result)) return false;
  hit.distance = result.mFraction * maxDistance;
  hit.position = origin + glm::normalize(dir) * hit.distance;
  BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
  if (lock.Succeeded())
    hit.normal = ToGlm(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, ray.GetPointOnRay(result.mFraction)));
  return true;
}

}  // namespace cave
