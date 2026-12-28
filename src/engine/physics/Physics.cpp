#include "Physics.h"
#include <engine/scene/WaterField.h>
#include <game/Gameplay.h>

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Body/BodyFilter.h>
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
#include <set>
#include <unordered_map>
#include <bit>
#include <Jolt/Physics/Collision/TransformedShape.h>
#include <cmath>
#include <cstdarg>
#include <mutex>
#include <tuple>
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

glm::vec3 ToGlm(Vec3Arg v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

// A body carries the instance id of its actor plus one, zero is the level.
uint64 OwnerData(uint32_t instance) { return uint64(instance)+1; }
int64_t OwnerOf(uint64 data) { return data ? int64_t(data)-1 : BodyHit::kLevel; }

// Jolt reports touches from its worker threads, and one for every triangle. Boards want one per pair: the hardest.
class Touches final : public ContactListener, public CharacterContactListener {
public:
  void OnContactAdded(const Body& a, const Body& b, const ContactManifold& contact, ContactSettings&) override
  {
    const RVec3 at=contact.GetWorldSpaceContactPointOn1(0);
    const auto towards=contact.mWorldSpaceNormal;  // from a to b
    const float speed=(a.GetPointVelocity(at)-b.GetPointVelocity(at)).Dot(towards);
    Add({OwnerOf(a.GetUserData()),OwnerOf(b.GetUserData()),speed,ToGlm(Vec3(at)),-ToGlm(towards)});
  }
  void OnContactAdded(const CharacterVirtual* character, const CharacterContact& contact, CharacterContactSettings&) override
  {
    if (!Begins(contact.mBodyB)) return;
    const auto normal=contact.mContactNormal;  // towards the character
    const float speed=(contact.mLinearVelocity-character->GetLinearVelocity()).Dot(normal);
    Add({BodyHit::kPlayer,OwnerOf(contact.mUserData),speed,ToGlm(Vec3(contact.mPosition)),ToGlm(normal)});
  }
  void OnContactPersisted(const CharacterVirtual*, const CharacterContact& contact, CharacterContactSettings&) override { Begins(contact.mBodyB); }
  void Forget() { Take(); before_.clear(); }
  std::vector<BodyHit> Take()
  {
    std::scoped_lock lock(mutex_);
    before_=std::exchange(touching_,{});
    auto all=std::exchange(hits_,{});
    // Worker threads add in any order. Boards must see the same one in every run.
    std::sort(all.begin(),all.end(),[](auto& a,auto& b){return std::tie(a.a,a.b)<std::tie(b.a,b.b);});
    return all;
  }

private:
  // A body that pushes the character clear within one step leaves and touches again in the next one. That is one touch:
  // a new one begins only after a whole step apart, as Jolt's own list of contacts does it for two bodies.
  bool Begins(BodyID body)
  {
    touching_.insert(body);
    return !before_.contains(body);
  }
  void Add(BodyHit hit)
  {
    if (hit.a==BodyHit::kLevel && hit.b==BodyHit::kLevel) return;
    if (!(hit.speed>0)) return;
    if (hit.a<hit.b) {std::swap(hit.a,hit.b);hit.normal=-hit.normal;}
    std::scoped_lock lock(mutex_);
    for (auto& known:hits_) if (known.a==hit.a && known.b==hit.b) {
      if (hit.speed>known.speed) known=hit;
      return;
    }
    hits_.push_back(hit);
  }
  std::mutex mutex_;
  std::vector<BodyHit> hits_;
  std::set<BodyID> touching_,before_;  // by the character, this step and the last
};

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
    glm::mat3 form;
    PrimitiveShape shape;
    glm::mat4 target;
    bool moving=false;
    uint64_t seen=0;
  };
  std::map<std::pair<LevelKey,uint64_t>,Box> boxes;
  uint64_t syncs=0;
  Touches touches;
  struct Prop {
    BodyID id;
    uint32_t instance=0;
    cave::Transform last;      // where the actor was shown
    RVec3 from,to;             // the last two steps. The actor is shown between them, like the player
    Quat turnFrom,turnTo;
    const MeshPart* settings=nullptr;  // of the actor, valid only within StepActors
    MeshPart applied;
    ActorState* owner=nullptr; // valid only within StepActors
    bool wet=false;
    glm::vec2 rest{0};         // where it is in the water at rest, for the waves it makes
    float deep=0,tall=0,wide=0,beats=0;
    WaterTrail trail;
  };
  std::vector<Prop> props;
  std::vector<WaterTouch> waterTouches;
  std::set<uint32_t> refused;  // actors that cannot be bodies: said once
  std::vector<MovingBox> kinematic;
  float remainder=0;
  struct Walker {
    Ref<CharacterVirtual> body;
    float radius = 0.35f, height = 1.8f;
    bool launch=false;    // the velocity was set by LaunchCharacter and has not been moved with yet
    bool launched=false;  // still carries speed from a launch
    uint32_t instance=0;  // of the actor, for people of the level
  };
  std::map<int,Walker> walkers;
  int lastWalker=0;
  CharacterVsCharacterCollisionSimple meet;
  std::set<uint64> walking;  // owner data of the actors who walk: their boxes are not in anybody's way
  Vec3 gravity{0, -9.81f, 0};
  Walker* Who(int who) { const auto it=walkers.find(who); return it==walkers.end()?nullptr:&it->second; }
  void Remove(int who)
  {
    if (auto* w=Who(who)) {
      meet.Remove(w->body);
      if (who) walking.erase(OwnerData(w->instance));
      walkers.erase(who);
    }
  }
};

// Everything but the boxes of the actors who walk by themselves.
// What stops a person: not the things whose collision is switched off.
class Touchable final : public ObjectLayerFilter {
public:
  bool ShouldCollide(ObjectLayer layer) const override { return layer!=Layers::GHOST; }
};

class NoWalkers final : public BodyFilter {
public:
  explicit NoWalkers(const std::set<uint64>& walking) : walking_(walking) {}
  bool ShouldCollideLocked(const Body& body) const override { return !body.GetUserData() || !walking_.contains(body.GetUserData()); }
private:
  const std::set<uint64>& walking_;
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
  impl_->system.SetContactListener(&impl_->touches);
  return true;
}

void Physics::Shutdown()
{
  if (!impl_) return;
  while (!impl_->walkers.empty()) impl_->Remove(impl_->walkers.begin()->first);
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
  impl_->touches.Forget();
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

// The turn of a part and what is left when that is taken out: a plain scale, or a skewed box where a turned part
// sits in an unevenly scaled one. The polar decomposition (Higham's Newton iteration) keeps the second one the same
// while the whole thing turns, so that its shape is built once.
struct Solid {
  glm::mat3 turn{1},form{1};
  bool Skewed() const { return form[1][0]!=0 || form[2][0]!=0 || form[2][1]!=0; }
};
static bool SplitTurn(const glm::mat3& matrix,Solid& out)
{
  glm::vec3 size;
  for (int k=0;k<3;++k) {
    size[k]=glm::length(matrix[k]);
    if (!(size[k]>=.002f && size[k]<=10000)) return false;
    out.turn[k]=matrix[k]/size[k];
  }
  const auto& t=out.turn;
  constexpr float square=1e-3f;  // of an angle, in radians: less moves no corner by a thousandth of the size
  if (std::max({std::abs(glm::dot(t[0],t[1])),std::abs(glm::dot(t[0],t[2])),std::abs(glm::dot(t[1],t[2]))})<square) {
    if (glm::determinant(out.turn)<0) out.turn[0]=-out.turn[0];  // every shape here is the same mirrored
    out.form=glm::mat3(size.x,0,0, 0,size.y,0, 0,0,size.z);
    return true;
  }
  const glm::dmat3 m(matrix);
  if (!(std::abs(glm::determinant(m))>1e-9)) return false;  // flat
  glm::dmat3 r=m;
  for (int i=0;i<40;++i) {
    const double even=std::pow(std::abs(glm::determinant(r)),-1./3);
    const auto next=.5*(even*r+glm::transpose(glm::inverse(r))/even);
    double change=0;
    for (int k=0;k<3;++k) change+=glm::distance(next[k],r[k]);
    r=next;
    if (change<1e-12) break;
  }
  if (glm::determinant(r)<0) r=-r;
  out.turn=glm::mat3(r);
  out.form=glm::mat3(glm::transpose(r)*m);
  return true;
}

// Squashed balls and cylinders keep the widest radius.
static RefConst<Shape> MakeSolid(PrimitiveShape shape,const Solid& solid)
{
  const auto half=glm::abs(glm::vec3(solid.form[0][0],solid.form[1][1],solid.form[2][2]))*.5f;
  if (shape==PrimitiveShape::Sphere) return new SphereShape(std::max({half.x,half.y,half.z}));
  if (shape==PrimitiveShape::Cylinder) return new CylinderShape(half.y,std::max(half.x,half.z),0);
  if (solid.Skewed()) {
    Vec3 corners[8];
    for (int k=0;k<8;++k) corners[k]=ToJolt(solid.form*glm::vec3(k&1?.5f:-.5f,k&2?.5f:-.5f,k&4?.5f:-.5f));
    const auto hull=ConvexHullShapeSettings(corners,8,0).Create();
    if (!hull.HasError()) return hull.Get().GetPtr();
  }
  return new BoxShape(ToJolt(half),0);
}

// Compounds are authored relative to the actor pivot, not the center of mass.
static BodyID CreateProp(BodyInterface& bodies,ActorState& actor,const MeshPart& settings)
{
  auto pose=actor.Pose();
  StaticCompoundShapeSettings compound;
  const auto& parts=actor.asset.components;
  for (int i=0;i<int(parts.size());++i) {
    auto* mesh=std::get_if<MeshPart>(&parts[i]);
    if (!mesh || !mesh->collisionBox) continue;
    auto shape=glm::scale(glm::mat4(1),pose.scale)*PartTransform(parts,i);
    Solid solid;
    if (!SplitTurn(glm::mat3(shape),solid) || !glm::all(glm::lessThan(glm::abs(glm::vec3(shape[3])),glm::vec3(100000)))) return {};
    compound.AddShape(ToJolt(glm::vec3(shape[3])),Orientation(solid.turn),MakeSolid(SolidShape(*mesh),solid));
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
  body.mUserData=OwnerData(actor.instance);
  return bodies.CreateAndAddBody(body,EActivation::Activate);
}

// A board may change these while the body rolls.
static bool SameBody(const MeshPart& a,const MeshPart& b)
{
  return a.massKg==b.massKg && a.friction==b.friction && a.restitution==b.restitution && a.gravityFactor==b.gravityFactor &&
         a.linearDamping==b.linearDamping && a.angularDamping==b.angularDamping && DegreesOfFreedom(a)==DegreesOfFreedom(b);
}
static void ChangeBody(PhysicsSystem& system,BodyID id,const MeshPart& settings)
{
  BodyLockWrite lock(system.GetBodyLockInterface(),id);
  if (!lock.Succeeded()) return;
  auto& body=lock.GetBody();
  body.SetFriction(std::clamp(settings.friction,0.f,1.f));
  body.SetRestitution(std::clamp(settings.restitution,0.f,1.f));
  auto& motion=*body.GetMotionProperties();
  motion.SetLinearDamping(std::clamp(settings.linearDamping,0.f,1.f));
  motion.SetAngularDamping(std::clamp(settings.angularDamping,0.f,1.f));
  motion.SetGravityFactor(std::clamp(settings.gravityFactor,-10.f,10.f));
  auto mass=body.GetShape()->GetMassProperties();
  mass.ScaleToMass(std::clamp(settings.massKg,.01f,10000.f));
  if (const auto freedom=DegreesOfFreedom(settings)) motion.SetMassProperties(static_cast<EAllowedDOFs>(freedom),mass);
}

std::vector<WaterTouch> Physics::TakeWaterTouches() { return std::exchange(impl_->waterTouches, {}); }

std::vector<WaterStir> Physics::TakeWaterStirs()
{
  std::vector<WaterStir> stirs;
  for (auto& prop:impl_->props)
    if (const auto stir=prop.trail.Follow(prop.rest,prop.wide,prop.deep,prop.tall,std::exchange(prop.beats,0.f))) stirs.push_back(*stir);
  return stirs;
}

// What lies in water is pushed up by the water it takes the place of. Light things float and lean with the waves, heavy
// ones sink.
void Physics::Float(const WaterField& water,float step)
{
  const auto ground=[this](glm::vec3 from,float down)->std::optional<float> {
    RayHit hit;
    if (!Raycast(from,{0,-1,0},down,hit,true)) return {};
    return hit.position.y;
  };
  for (auto& prop:impl_->props) {
    AABox box;
    Vec3 middle,speed;
    float mass=0,volume=0;
    {
      BodyLockRead lock(impl_->system.GetBodyLockInterface(),prop.id);
      if (!lock.Succeeded() || !lock.GetBody().IsDynamic()) continue;
      const auto& body=lock.GetBody();
      box=body.GetWorldSpaceBounds();
      middle=Vec3(body.GetCenterOfMassPosition());
      speed=body.GetLinearVelocity();
      const float less=body.GetMotionProperties()->GetInverseMass();
      mass=less>0?1/less:0;
      volume=body.GetShape()->GetVolume();
    }
    const glm::vec3 low(middle.GetX(),box.mMin.GetY(),middle.GetZ());
    const auto here=prop.owner && mass>0?water.At(low,ground):WaterHere{};
    if (prop.owner) prop.owner->going.water=here?here.depth:0;
    if (bool(here)!=prop.wet) {
      prop.wet=bool(here);
      if (prop.owner) impl_->waterTouches.push_back({int64_t(prop.instance),prop.wet,std::abs(speed.GetY()),{low.x,here?here.surface:low.y,low.z}});
    }
    prop.deep=here?here.depth:0;
    if (!here) continue;
    const auto size=box.GetExtent();
    prop.rest=here.rest;
    prop.tall=2*size.GetY();
    prop.wide=1.2f*std::sqrt(size.GetX()*size.GetZ());
    prop.beats=std::max(prop.beats,std::clamp((glm::distance(ToGlm(speed),here.flow)-.7f)/2.5f,0.f,1.f));
    // How the water leans over the size of the thing.
    const auto lean=[&](int axis) {
      const float reach=std::max(.7f*size[axis==0?0:2],.15f);
      glm::vec3 a=low,b=low;
      a[axis]-=reach;
      b[axis]+=reach;
      const auto left=water.At(a,ground,.5f),right=water.At(b,ground,.5f);
      return left.body==here.body && right.body==here.body?(left.surface-right.surface)/(2*reach):0.f;
    };
    const auto up=glm::normalize(glm::vec3(lean(0),1,lean(2)));
    impl_->system.GetBodyInterface().ActivateBody(prop.id);
    BodyLockWrite lock(impl_->system.GetBodyLockInterface(),prop.id);
    if (!lock.Succeeded()) continue;
    auto& body=lock.GetBody();
    const auto gravity=impl_->system.GetGravity()*body.GetMotionProperties()->GetGravityFactor();
    body.ApplyBuoyancyImpulse(RVec3(low.x,here.surface,low.z),ToJolt(up),1000*volume/mass,.5f,.05f,ToJolt(here.flow),gravity,step);
    // Slow bobbing and rolling dies away, too.
    const float part=std::clamp(here.depth/std::max(2*size.GetY(),.01f),0.f,1.f),calm=1-std::exp(-1.8f*part*step);
    body.SetLinearVelocity(body.GetLinearVelocity()+(ToJolt(here.flow)-body.GetLinearVelocity())*calm);
    body.SetAngularVelocity(body.GetAngularVelocity()*(1-calm));
  }
}

void Physics::StepActors(ActorWorld& world,float dt,const WaterField* water)
{
  auto& bodies=impl_->system.GetBodyInterface();
  auto& props=impl_->props;
  std::unordered_map<uint32_t,size_t> known;
  for (size_t i=0;i<props.size();++i) {
    props[i].owner=nullptr;
    known[props[i].instance]=i;
  }
  for (auto& actor:world.RuntimeTargets()) {
    actor.dynamicBody=false;
    if (!actor.alive || !actor.simulating || actor.holder!=-2 || actor.parented || actor.mobility!=Mobility::Movable) continue;
    auto pose=actor.Pose();
    const auto found=known.find(actor.instance);
    auto it=found==known.end() ? props.end() : props.begin()+ptrdiff_t(found->second);
    const MeshPart* settings=nullptr;
    for (auto& part:actor.asset.components) {
      settings=std::get_if<MeshPart>(&part);
      if (settings && settings->collisionBox) break;
      settings=nullptr;
    }
    auto refuse=[&](const char* why) {
      if (impl_->refused.insert(actor.instance).second) world.Report(actor.name+" does not move by physics: "+why);
    };
    if (it==props.end()) {
      if (!settings) {refuse("none of its parts has a collision box");continue;}
      if (!DegreesOfFreedom(*settings)) continue;
      auto id=CreateProp(bodies,actor,*settings);
      if (id.IsInvalid()) {refuse("a collision box is flat, larger than 10 km or too far away");continue;}
      Impl::Prop prop;
      prop.id=id;
      prop.instance=actor.instance;
      prop.last=pose;
      prop.applied=*settings;
      bodies.GetPositionAndRotation(id,prop.to,prop.turnTo);
      prop.from=prop.to;
      prop.turnFrom=prop.turnTo;
      props.push_back(std::move(prop));
      it=props.end()-1;
    }
    it->owner=&actor;
    actor.dynamicBody=true;
    if (settings && !SameBody(*settings,it->applied)) {
      ChangeBody(impl_->system,it->id,*settings);
      bodies.ActivateBody(it->id);
      it->applied=*settings;
    }
    if (pose.position!=it->last.position || pose.rotationDeg!=it->last.rotationDeg) {
      // Somebody put it elsewhere. It is there at once, not on its way.
      it->from=it->to=ToJolt(pose.position);
      it->turnFrom=it->turnTo=Orientation(RotationMatrix(pose.rotationDeg));
      bodies.SetPositionAndRotation(it->id,it->to,it->turnTo,EActivation::Activate);
    }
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
      if (water) Float(*water,step);
      impl_->system.Update(step,1,impl_->temp.get(),impl_->jobs.get());
      for (auto& prop:props) {
        prop.from=prop.to;
        prop.turnFrom=prop.turnTo;
        bodies.GetPositionAndRotation(prop.id,prop.to,prop.turnTo);
      }
    }
    impl_->remainder-=step;
  }
  // Fixed steps, shown in between (Fiedler, "Fix Your Timestep"): smooth at any frame rate, one step behind.
  const float part=std::clamp(impl_->remainder/step,0.f,1.f);
  for (auto& prop:props) {
    auto& actor=*prop.owner;
    actor.force={};
    actor.velocity=ToGlm(bodies.GetLinearVelocity(prop.id));
    const auto q=prop.turnFrom.SLERP(prop.turnTo,part);
    auto angles=RotationDegFromMatrix(glm::mat3_cast(glm::quat(q.GetW(),q.GetX(),q.GetY(),q.GetZ())));
    actor.base.rotationDeg+=angles-actor.Pose().rotationDeg;
    actor.base.position+=ToGlm(Vec3(prop.from+part*(prop.to-prop.from)))-actor.Pose().position;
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

void Physics::SyncBoxes(const std::vector<MovingBox>& boxes,float dt,bool integrate,bool afterPhysics)
{
  auto& known=impl_->boxes;
  auto& bodies=impl_->system.GetBodyInterface();
  const auto now=++impl_->syncs;
  for (const auto& moving:boxes) {
    const auto& world=moving.world;
    Solid solid;
    if (!SplitTurn(glm::mat3(world),solid) || !glm::all(glm::lessThan(glm::abs(glm::vec3(world[3])),glm::vec3(1000000)))) continue;
    const Quat orientation=Orientation(solid.turn);
    auto center=ToJolt(glm::vec3(world[3]));
    const auto name=std::pair(moving.owner,moving.part);
    const auto found=known.find(name);
    if (found==known.end()) {
      BodyCreationSettings body(MakeSolid(moving.shape,solid),center,orientation,
                                EMotionType::Kinematic,Layers::MOVING);
      body.mUserData=moving.owner.kind==LevelKind::Actor ? OwnerData(moving.owner.id) : 0;
      auto id=bodies.CreateAndAddBody(body,EActivation::DontActivate);
      if (id.IsInvalid()) break;
      known[name]={id,solid.form,moving.shape,world,false,now};
      continue;
    }
    auto& slot=found->second;
    if (slot.seen==now) continue;  // the same name twice
    slot.seen=now;
    if (world==slot.target) {
      // A second sync for simulated branches must not zero the ground
      // velocity of an unrelated platform that just moved.
      if (slot.moving && !afterPhysics) {
        bodies.SetLinearAndAngularVelocity(slot.id,Vec3::sZero(),Vec3::sZero());
        slot.moving=false;
      }
      continue;
    }
    slot.target=world;
    float change=0,largest=0;
    for (int k=0;k<3;++k) {
      change=std::max(change,glm::distance(slot.form[k],solid.form[k]));
      largest=std::max(largest,glm::length(solid.form[k]));
    }
    if (slot.shape!=moving.shape || change>largest*.00001f) {
      bodies.SetShape(slot.id,MakeSolid(moving.shape,solid),true,EActivation::DontActivate);
      slot.form=solid.form;
      slot.shape=moving.shape;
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
  std::erase_if(known,[&](auto& entry){
    if (entry.second.seen==now) return false;
    bodies.RemoveBody(entry.second.id);
    bodies.DestroyBody(entry.second.id);
    return true;
  });
}

std::vector<BodyHit> Physics::TakeHits() { return impl_ ? impl_->touches.Take() : std::vector<BodyHit>{}; }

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

static Ref<CharacterVirtual> MakeWalker(const PlayerDims& s, const glm::vec3& feet, PhysicsSystem& system)
{
  Ref<CharacterVirtualSettings> settings = new CharacterVirtualSettings();
  settings->mShape = CharacterCapsule(s.radius, s.height);
  settings->mMaxSlopeAngle = DegreesToRadians(s.maxSlopeDeg);
  settings->mSupportingVolume = Plane(Vec3::sAxisY(), -s.radius);  // only the bottom sphere supports
  return new CharacterVirtual(settings, RVec3(feet.x, feet.y, feet.z), Quat::sIdentity(), &system);
}

void Physics::CreateCharacter(const PlayerDims& s, const glm::vec3& feet)
{
  impl_->Remove(kPlayer);
  auto& w = impl_->walkers[kPlayer];
  w.body = MakeWalker(s, feet, impl_->system);
  w.radius = s.radius;
  w.height = s.height;
  w.body->SetListener(&impl_->touches);
  w.body->SetCharacterVsCharacterCollision(&impl_->meet);
  impl_->meet.Add(w.body);
}

int Physics::AddPerson(const PlayerDims& s, const glm::vec3& feet, uint32_t instance)
{
  const int who = ++impl_->lastWalker;
  auto& w = impl_->walkers[who];
  w.body = MakeWalker(s, feet, impl_->system);
  w.radius = s.radius;
  w.height = s.height;
  w.instance = instance;
  w.body->SetCharacterVsCharacterCollision(&impl_->meet);
  impl_->meet.Add(w.body);
  impl_->walking.insert(OwnerData(instance));
  return who;
}

void Physics::RemovePerson(int who) { if (impl_ && who != kPlayer) impl_->Remove(who); }

// As Jolt's CharacterVirtual sample crouches: swap the shape, refused when the
// new one would overlap something (no room to stand up).
bool Physics::SetCharacterHeight(float height, int who)
{
  auto* w = impl_->Who(who);
  if (!w) return false;
  if (std::abs(height - w->height) < 1e-4f) return true;
  RefConst<Shape> shape = CharacterCapsule(w->radius, height);
  if (!w->body->SetShape(shape, 1.5f * impl_->system.GetPhysicsSettings().mPenetrationSlop,
                         impl_->system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING), impl_->system.GetDefaultLayerFilter(Layers::MOVING),
                         NoWalkers(impl_->walking), {}, *impl_->temp))
    return false;
  w->height = height;
  return true;
}

float Physics::CharacterHeight(int who) const { const auto* w = impl_ ? impl_->Who(who) : nullptr; return w ? w->height : 0.0f; }

void Physics::TeleportCharacter(const glm::vec3& feet, int who)
{
  auto* w = impl_->Who(who);
  if (!w) return;
  w->body->SetPosition(RVec3(feet.x, feet.y, feet.z));
  w->body->SetLinearVelocity(Vec3::sZero());
  w->launch = w->launched = false;
}

void Physics::LaunchCharacter(const glm::vec3& velocity, int who)
{
  auto* w = impl_->Who(who);
  if (!w || !(glm::length(velocity) < 1000.0f)) return;
  const glm::vec3 current = CharacterVelocity(who);
  const float strength = glm::length(velocity);
  const glm::vec3 along = strength > 1e-4f ? velocity / strength : glm::vec3(0, 1, 0);
  w->body->SetLinearVelocity(ToJolt(velocity + current - along * glm::dot(current, along)));
  w->launch = w->launched = true;
}

constexpr float kLaunchSteer = 20.0f, kLaunchFriction = 20.0f;  // m/s2

void Physics::UpdateCharacter(float dt, const glm::vec3& wish, bool jump, const PlayerDims& s, float airControl, bool lateJump, const CharacterAir& air, int who)
{
  auto* w = impl_->Who(who);
  if (!w || dt <= 0.0f) return;
  CharacterVirtual* c = w->body;
  c->SetMaxSlopeAngle(DegreesToRadians(s.maxSlopeDeg));
  c->SetMass(std::max(air.massKg, 0.1f));
  c->SetMaxStrength(std::max(air.pushForce, 0.0f));
  c->UpdateGroundVelocity();
  const Vec3 down(0, -std::max(air.gravity, 0.0f), 0);
  const float height = air.jumpHeight >= 0.0f ? air.jumpHeight : s.jumpHeight;
  const float leap = std::sqrt(2.0f * -down.GetY() * std::max(height, 0.0f));  // the speed that gets this high

  // Velocity rule from Jolt's CharacterVirtual sample.
  const Vec3 current = c->GetLinearVelocity();
  const Vec3 desired = ToJolt(wish);
  const Vec3 across(1, 0, 1);
  const bool grounded = c->GetGroundState() == CharacterBase::EGroundState::OnGround;
  Vec3 velocity;
  const auto fall = [&] {
    velocity += down * dt * (velocity.GetY() < 0.0f ? std::max(air.fallFactor, 0.0f) : 1.0f);
    if (air.maxFall > 0.0f) velocity.SetY(std::max(velocity.GetY(), -air.maxFall));
  };
  if (std::exchange(w->launch, false)) {
    velocity = current;
    fall();
  } else if (w->launched && !grounded) {
    // Source and Quake steer in the air like this: a wish adds speed in its own direction up to the walking speed, and
    // takes away none of the speed there is.
    velocity = current;
    const float wished = desired.Length();
    if (wished > 1e-4f) {
      const Vec3 way = desired / wished;
      const float missing = wished - (current * across).Dot(way);
      if (missing > 0.0f) velocity += way * std::min(missing, kLaunchSteer * std::clamp(airControl, 0.0f, 1.0f) * dt);
    }
    fall();
  } else if (w->launched) {
    const Vec3 ground = c->GetGroundVelocity();
    const Vec3 gliding = (current - ground) * across, change = desired - gliding;
    const float most = kLaunchFriction * dt;
    const bool settled = change.Length() <= most;
    velocity = ground + (settled ? desired : gliding + change.Normalized() * most);
    w->launched = !settled;
    if (jump) velocity += Vec3(0, leap, 0);
    velocity += down * dt;
  } else if (grounded) {
    velocity = c->GetGroundVelocity() + desired;
    if (jump) velocity += Vec3(0, leap, 0);
    velocity += down * dt;
  } else {
    // Steer towards the wished velocity by airControl; keep the vertical.
    const float a = std::clamp(airControl, 0.0f, 1.0f);
    velocity = Vec3(current.GetX() + (desired.GetX() - current.GetX()) * a, current.GetY(),
                    current.GetZ() + (desired.GetZ() - current.GetZ()) * a);
    const bool steep = c->GetGroundState() == CharacterBase::EGroundState::OnSteepGround;
    const bool leaps = jump && lateJump && height > 0.0f;
    if (leaps) velocity.SetY(leap);
    else if (air.cutRise >= 0.0f) velocity.SetY(std::min(velocity.GetY(), air.cutRise));
    if (steep && !leaps && velocity.GetY() <= 0.0f) {
      // Too steep to stand: nobody walks up here, and how fast it goes down is a setting.
      const float hold = std::clamp(1.0f - air.slide, 0.0f, 1.0f);
      Vec3 out = c->GetGroundNormal();
      out.SetY(0);
      if (out.LengthSq() > 1e-8f) {
        out = out.Normalized();
        const float into = std::min(0.0f, velocity.Dot(out));
        velocity -= into * out * hold;
      }
      velocity = Vec3(velocity.GetX(), velocity.GetY() * (1.0f - hold), velocity.GetZ()) + down * dt * (1.0f - hold);
      if (air.maxFall > 0.0f) velocity.SetY(std::max(velocity.GetY(), -air.maxFall));
    } else {
      fall();
    }
  }
  c->SetLinearVelocity(velocity);

  const RVec3 before = c->GetPosition();
  const auto& broad = impl_->system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
  const auto& layer = impl_->system.GetDefaultLayerFilter(Layers::MOVING);
  const auto move = [&](float step) {
    CharacterVirtual::ExtendedUpdateSettings update;
    update.mWalkStairsStepUp = Vec3(0, step, 0);
    update.mStickToFloorStepDown = Vec3(0, -s.stepHeight, 0);
    c->ExtendedUpdate(dt, down, update, broad, layer, NoWalkers(impl_->walking), {}, *impl_->temp);
  };
  // Jolt's way up stairs: the body goes up by the whole step, on, and down again. That works at any speed, but the round
  // bottom also gets onto edges that are higher than a step. Then it goes on without stairs, as against a wall.
  move(s.stepHeight);
  if (grounded && s.stepHeight > 0.0f) {
    const CharacterContact* floor = nullptr;
    for (const auto& contact : c->GetActiveContacts())
      if (contact.mHadCollision && !contact.mWasDiscarded && (!floor || contact.mContactNormal.GetY() > floor->mContactNormal.GetY())) floor = &contact;
    if (floor && floor->mContactNormal.GetY() > 1e-3f &&
        float(floor->mPosition.GetY() - before.GetY()) + c->GetCharacterPadding() > s.stepHeight + 0.01f) {
      c->SetPosition(before);
      c->SetLinearVelocity(velocity);
      c->RefreshContacts(broad, layer, NoWalkers(impl_->walking), {}, *impl_->temp);
      move(0.0f);
    }
  }
  // A launch ends at what it hits: no pressing on into a wall or a ceiling.
  if (w->launched && c->GetGroundState() != CharacterBase::EGroundState::OnGround)
    c->SetLinearVelocity(Vec3(c->GetPosition() - before) / dt);
}

void Physics::SwimCharacter(float dt, const glm::vec3& velocity, const PlayerDims& s, const CharacterAir& air, int who)
{
  auto* w = impl_->Who(who);
  if (!w || dt <= 0.0f) return;
  CharacterVirtual* c = w->body;
  w->launch = w->launched = false;
  c->SetMaxSlopeAngle(DegreesToRadians(89.0f));
  c->SetMass(std::max(air.massKg, 0.1f));
  c->SetMaxStrength(std::max(air.pushForce, 0.0f));
  c->SetLinearVelocity(ToJolt(velocity));
  const auto& broad = impl_->system.GetDefaultBroadPhaseLayerFilter(Layers::MOVING);
  const auto& layer = impl_->system.GetDefaultLayerFilter(Layers::MOVING);
  c->Update(dt, Vec3::sZero(), broad, layer, NoWalkers(impl_->walking), {}, *impl_->temp);
  // Whether it stands is asked with the slopes it can stand on.
  c->SetMaxSlopeAngle(DegreesToRadians(s.maxSlopeDeg));
  c->RefreshContacts(broad, layer, NoWalkers(impl_->walking), {}, *impl_->temp);
}

glm::vec3 Physics::CharacterFeet(int who) const
{
  const auto* w = impl_ ? impl_->Who(who) : nullptr;
  return w ? ToGlm(Vec3(w->body->GetPosition())) : glm::vec3(0.0f);
}

bool Physics::CharacterOnGround(int who) const
{
  const auto* w = impl_ ? impl_->Who(who) : nullptr;
  return w && w->body->GetGroundState() == CharacterBase::EGroundState::OnGround;
}

bool Physics::CharacterOnSteepGround(int who) const
{
  const auto* w = impl_ ? impl_->Who(who) : nullptr;
  return w && w->body->GetGroundState() == CharacterBase::EGroundState::OnSteepGround;
}

glm::vec3 Physics::CharacterVelocity(int who) const
{
  const auto* w = impl_ ? impl_->Who(who) : nullptr;
  return w ? ToGlm(w->body->GetLinearVelocity()) : glm::vec3(0.0f);
}

glm::vec3 Physics::CharacterGroundVelocity(int who) const
{
  return CharacterOnGround(who) ? ToGlm(impl_->Who(who)->body->GetGroundVelocity()) : glm::vec3(0.0f);
}

bool Physics::WalkFloor(const glm::vec3& from, float down, float& height, glm::vec3& normal) const
{
  const RRayCast ray(RVec3(from.x, from.y, from.z), Vec3(0, -down, 0));
  RayCastResult result;
  if (!impl_->system.GetNarrowPhaseQuery().CastRay(ray, result, {}, Touchable(), NoWalkers(impl_->walking))) return false;
  height = from.y - down * result.mFraction;
  normal = {0, 1, 0};
  BodyLockRead lock(impl_->system.GetBodyLockInterface(), result.mBodyID);
  if (lock.Succeeded()) normal = ToGlm(lock.GetBody().GetWorldSpaceSurfaceNormal(result.mSubShapeID2, ray.GetPointOnRay(result.mFraction)));
  return result.mFraction > 0;
}

bool Physics::WalkRoom(const glm::vec3& feet, float radius, float height, float climb) const
{
  const float half = std::max(0.01f, 0.5f * (height - climb) - radius);
  const CapsuleShape body(half, radius);
  body.SetEmbedded();
  AnyHitCollisionCollector<CollideShapeCollector> any;
  impl_->system.GetNarrowPhaseQuery().CollideShape(&body, Vec3::sReplicate(1.0f), RMat44::sTranslation(RVec3(feet.x, feet.y + climb + half + radius, feet.z)), {},
                                                   RVec3::sZero(), any, {}, Touchable(), NoWalkers(impl_->walking));
  return !any.HadHit();
}

float Physics::SphereWay(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float radius) const
{
  if (!impl_ || !(maxDistance > 1e-4f) || !(glm::length(dir) > 1e-6f)) return 0.0f;
  // Thrown boxes and other simulated things do not push a camera around.
  class Solid final : public BodyFilter {
  public:
    bool ShouldCollideLocked(const Body& body) const override { return !body.IsDynamic() && !body.IsSensor(); }
  } solid;
  class Closest final : public CastShapeCollector {
  public:
    void AddHit(const ShapeCastResult& r) override
    {
      if (r.mFraction < fraction) { fraction = std::max(0.0f, r.mFraction); UpdateEarlyOutFraction(std::max(fraction, 1e-6f)); }
    }
    float fraction = 1.0f;
  } closest;
  SphereShape ball(radius);
  ball.SetEmbedded();
  const RShapeCast cast(&ball, Vec3::sReplicate(1.0f), RMat44::sTranslation(RVec3(origin.x, origin.y, origin.z)),
                        ToJolt(glm::normalize(dir) * maxDistance));
  ShapeCastSettings settings;
  settings.mBackFaceModeTriangles = EBackFaceMode::CollideWithBackFaces;
  impl_->system.GetNarrowPhaseQuery().CastShape(cast, settings, RVec3::sZero(), closest, {}, {}, solid);
  return closest.fraction * maxDistance;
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

bool Physics::Sweep(const glm::vec3& origin, const glm::vec3& dir, float maxDistance, float radius, RayHit& hit) const
{
  if (!(radius > 0.0f)) return Raycast(origin, dir, maxDistance, hit, true);
  const glm::vec3 way = glm::normalize(dir);
  const SphereShape ball(radius);
  ball.SetEmbedded();
  const RShapeCast cast = RShapeCast::sFromWorldTransform(&ball, Vec3::sReplicate(1.0f), RMat44::sTranslation(RVec3(origin.x, origin.y, origin.z)),
                                                          ToJolt(way * maxDistance));
  ShapeCastSettings settings;
  settings.mBackFaceModeTriangles = EBackFaceMode::CollideWithBackFaces;
  ClosestHitCollisionCollector<CastShapeCollector> closest;
  impl_->system.GetNarrowPhaseQuery().CastShape(cast, settings, RVec3::sZero(), closest, {},
                                                SpecifiedObjectLayerFilter(Layers::NON_MOVING));
  if (!closest.HadHit()) return false;
  hit.distance = closest.mHit.mFraction * maxDistance;
  hit.position = ToGlm(closest.mHit.mContactPointOn2);
  const Vec3 into = closest.mHit.mPenetrationAxis;
  hit.normal = into.LengthSq() > 1e-12f ? -ToGlm(into.Normalized()) : -way;
  return true;
}

float Physics::LowestPoint() const
{
  float lowest = 1e30f;
  if (!impl_) return lowest;
  const auto& bodies = impl_->system.GetBodyInterface();
  for (const auto& [key, body] : impl_->staticBodies)
    lowest = std::min(lowest, bodies.GetTransformedShape(body.id).GetWorldSpaceBounds().mMin.GetY());
  return lowest;
}

}  // namespace cave
