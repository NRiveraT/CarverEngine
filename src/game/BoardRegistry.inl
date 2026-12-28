// Component properties use the same Boost.Describe metadata as the inspector.
// Paths are persistent keys. Labels and instance names are display-only.
namespace {
template<class T>
void RegisterFields(std::vector<BoardField>& fields, const std::string& owner,
                    const std::string& category, std::string prefix, std::function<T&(Component&)> get)
{
  boost::mp11::mp_for_each<boost::describe::describe_members<T,boost::describe::mod_public>>([&](auto d) {
    using V = std::remove_cvref_t<decltype(std::declval<T&>().*d.pointer)>;
    const auto path = prefix+d.name;
    auto member = [get,d](Component& c) -> V& { return get(c).*d.pointer; };
    constexpr bool scalar = std::is_same_v<V,float>;
    constexpr bool flag = std::is_same_v<V,bool>;
    constexpr bool color = std::is_same_v<V,Color3>;
    if constexpr (scalar || flag || color || std::is_same_v<V,glm::vec3>) {
      const Port type = scalar ? Port::Number : flag ? Port::Switch : Port::Vector;
      const auto key = owner+"."+path;
      std::string label = path == "animSpeed" ? "Animation Speed (m/s)" : path == "offset" ? "Position" : path == "rotationDeg" ? "Rotation" :
                          path == "tint" ? "Material tint" : path == "glow" ? "Glow colour" : path == "glowStrength" ? "Glow strength" :
                          path == "materialGlow" ? "Material glow" : path == "roughness" ? "Material roughness" :
                          path == "slideU" ? "Texture slide U" : path == "slideV" ? "Texture slide V" :
                          path == "startEnabled" ? "Enabled" : path == "startMoving" ? "Moving" : path;
      label[0] = char(std::toupper(static_cast<unsigned char>(label[0])));
      // Capsule dimensions require rebuilding a physics shape.
      const bool writable = !path.starts_with("capsule.");
      fields.push_back({key,owner,label,category,type,writable,
        [member,path](Component& c,BoardValue& value,bool write,unsigned mask) {
          auto& v = member(c);
          if constexpr (std::is_same_v<V,bool>) {
            if (write) v = value.number != 0;
            else value.number = v ? 1.f : 0.f;
          } else if constexpr (std::is_same_v<V,float>) {
            if (!write) value.number = v;
            else if (std::isfinite(value.number)) {
              float f = value.number;
              if (path == "intensity") f = std::clamp(f,0.f,100000.f);
              if (path == "range" || path == "seconds") f = std::max(.01f,f);
              if (path == "fovDeg") f = std::clamp(f,1.f,175.f);
              if (path == "spotAngleDeg") f = std::clamp(f,1.f,LightSettings::maxSpotAngle);
              if (path == "spotSoftness") f = std::clamp(f,0.f,1.f);
              if (path == "emitterRadius") f = std::clamp(f,0.f,LightSettings::maxEmitterRadius);
              v = f;
            }
          } else {
            auto& vec = [&]() -> glm::vec3& { if constexpr (std::is_same_v<V,Color3>) return v.rgb; else return v; }();
            if (!write) value.pose.position = vec;
            else for (int k=0;k<3;++k)
              if ((mask & (1u<<k)) && std::isfinite(value.pose.position[k])) vec[k] = value.pose.position[k];
          }
        }});
    } else if constexpr (kDescribedStruct<V> && !std::is_same_v<V,ActionRef>) {
      RegisterFields<V>(fields,owner,category,path+".",member);
    }
  });
}

template<class T>
void RegisterComponent(std::vector<BoardField>& fields)
{
  RegisterFields<T>(fields,T::kType,T::kLabel,"",[](Component& c)->T& { return std::get<T>(c); });
  if constexpr (requires(T v){ v.offset; v.rotationDeg; }) {
    fields.push_back({std::string(T::kType)+".transform",T::kType,"Transform",T::kLabel,Port::Pose,true,
      [](Component& c,BoardValue& value,bool write,unsigned mask) {
        auto& v = std::get<T>(c);
        for (int k=0;k<3;++k) {
          auto copy = [&](float& field,float& input,unsigned bit) {
            if (!write) input = field;
            else if ((mask & bit) && std::isfinite(input)) field = input;
          };
          copy(v.offset[k],value.pose.position[k],1u<<k);
          copy(v.rotationDeg[k],value.pose.rotationDeg[k],8u<<k);
          if constexpr (requires(T t){ t.scale; }) copy(v.scale[k],value.pose.scale[k],64u<<k);
        }
      }});
  }
}
} // namespace

const std::vector<BoardField>& BoardFields()
{
  static const auto fields = [] {
    std::vector<BoardField> list;
    boost::mp11::mp_for_each<boost::mp11::mp_iota_c<std::variant_size_v<Component>>>([&](auto index) {
      RegisterComponent<std::variant_alternative_t<index,Component>>(list);
    });
    list.push_back({"PlayerCamera.offset","PlayerCamera","Position","Player Camera",Port::Vector,true,
      [](Component& c,BoardValue& v,bool write,unsigned mask){
        auto& cam=std::get<PlayerCamera>(c);
        if (!write) {v.pose.position=cam.Position();return;}
        float* axes[]={&cam.offsetX,&cam.eyeHeight,&cam.offsetZ};
        for (int k=0;k<3;++k)
          if ((mask&(1u<<k)) && std::isfinite(v.pose.position[k])) *axes[k]=v.pose.position[k];
      }});
    // How the actor really goes over the ground. The player tells it with its movement, everybody else with the mesh.
    const auto going=[&](auto type,const char* label) {
      using T=typename decltype(type)::type;
      const auto add=[&](const char* key,const char* name,Port port,auto field) {
        list.push_back({std::string(T::kType)+"."+key,T::kType,name,label,port,false,
          [field](Component& c,BoardValue& v,bool,unsigned){v.number=float(std::get<T>(c).*field);}});
      };
      add("groundSpeed","Ground Speed",Port::Number,&T::groundSpeed);
      add("verticalSpeed","Vertical Speed",Port::Number,&T::verticalSpeed);
      add("onGround","On the Ground",Port::Switch,&T::onGround);
      add("falling","Falling",Port::Switch,&T::falling);
      add("airSeconds","Seconds in the Air",Port::Number,&T::airSeconds);
      add("landed","Just Landed",Port::Switch,&T::landed);
    };
    going(std::type_identity<CharacterMovement>{},"Character Movement");
    going(std::type_identity<MeshPart>{},"Mesh");
    list.push_back({"CharacterMovement.waterDepth","CharacterMovement","Water Depth","Character Movement",Port::Number,false,
      [](Component& c,BoardValue& v,bool,unsigned){v.number=std::get<CharacterMovement>(c).waterDepth;}});
    list.push_back({"CharacterMovement.swimming","CharacterMovement","Swimming","Character Movement",Port::Switch,false,
      [](Component& c,BoardValue& v,bool,unsigned){v.number=std::get<CharacterMovement>(c).swimming;}});
    list.push_back({"CharacterMovement.velocity","CharacterMovement","Velocity","Character Movement",Port::Vector,false,
      [](Component& c,BoardValue& v,bool,unsigned){v.pose.position=std::get<CharacterMovement>(c).velocity;}});
    list.push_back({"CharacterMovement.currentHealth","CharacterMovement","Health","Character Movement",Port::Number,false,
      [](Component& c,BoardValue& v,bool,unsigned){v.number=std::get<CharacterMovement>(c).currentHealth;}});
    list.push_back({"MeshPart.markerReached","MeshPart","Animation Marker","Mesh",Port::Switch,false,
      [](Component& c,BoardValue& v,bool,unsigned){v.number=std::get<MeshPart>(c).markerReached;}});
    list.push_back({"MeshPart.restart","MeshPart","Restart Animation","Mesh",Port::Switch,true,
      [](Component& c,BoardValue& v,bool write,unsigned){if(write) std::get<MeshPart>(c).restart=v.number!=0;}});
    return list;
  }();
  return fields;
}

const BoardField* FieldFor(const BehaviorNode& n)
{
  if (n.op == Operation::ReadField || n.op == Operation::WriteField)
    for (const auto& f : BoardFields()) if (f.key == n.binding) return &f;
  return nullptr;
}

static int ResolvePart(const ActorAsset& asset,const BehaviorNode& n)
{
  if (!n.componentId) return -1;
  int result = -1;
  for (int i=0;i<int(asset.components.size());++i)
    if (ComponentId(asset.components[i]) == n.componentId) {
      if (result >= 0) return -1;
      result = i;
    }
  return result;
}

std::string NodeTitle(const BehaviorNode& n)
{
  if (n.op>=Operation::Entry && !n.target.empty())
    return std::string(DescribeCard(n).label)+" "+n.target;
  if (n.op==Operation::GetVariable || n.op==Operation::SetVariable) return std::string(n.op==Operation::GetVariable ? "Get " : "Set ")+n.target;
  if (const auto* f = FieldFor(n)) return std::string(n.op == Operation::ReadField ? "Get Component " : "Set Component ")+f->label;
  if (n.op==Operation::ApplyPose) return "Set Actor Local Pose";
  if (n.op==Operation::Function) {
    auto title=n.binding;
    for (auto space:{" local "," world "}) {
      auto at=title.find(space);
      if (at==std::string::npos) continue;
      title.insert(at," Actor");
      break;
    }
    return title;
  }
  if (n.op == Operation::Reference) return "Component reference";
  return DescribeCard(n).label;
}

ActorAsset MakeLightRig()
{
  auto asset = MakeObjectActor("Four Lights");
  auto& board = asset.logic.behaviors.emplace_back();
  board.name = "Light rig";
  board.nodes.emplace_back().op = Operation::BeginPlay;
  board.nodes.front().x = 20;
  board.nodes.front().y = 20;
  for (int i=0; i<4; ++i) {
    LightComponent lamp;
    lamp.name = std::string(i<2 ? "Front " : "Rear ")+(i%2 ? "right" : "left");
    lamp.offset = {i%2 ? 1.f : -1.f, .4f, i<2 ? -1.f : 1.f};
    lamp.rotationDeg = {-80,0,0};
    lamp.toggleAction.name.clear();
    asset.components.push_back(lamp);
    const int source = int(board.nodes.size());
    auto& number = board.nodes.emplace_back();
    number.op = Operation::Number;
    number.value = 50.f*(i+1);
    number.x = 270; number.y = 20.f+165*i;
    auto& setter = board.nodes.emplace_back();
    setter.op = Operation::WriteField;
    setter.binding = "PlayerLight.intensity";
    setter.componentId = lamp.componentId;
    setter.target = lamp.name;
    setter.x = 535; setter.y = 20.f+165*i;
    board.wires.push_back({source,source+1});
    board.wires.push_back({0,source+1,2});
  }
  return asset;
}

// Local motion is an offset from placement. Angles follow the engine's
// Euler Y-X-Z convention in degrees. TRS composition cannot encode shear.
static glm::vec3 Unit(glm::vec3 v)
{
  float len = glm::length(v);
  return len > 1e-6f ? v/len : glm::vec3(0);
}
static glm::vec3 Aim(glm::vec3 dir)
{
  const auto d = Unit(dir);
  if (glm::dot(d,d) == 0) return {};
  return glm::degrees(glm::vec3(std::asin(glm::clamp(d.y,-1.f,1.f)),std::atan2(-d.x,-d.z),0));
}
static Transform Blend(const Transform& a,const Transform& b,float t)
{
  const auto rot = glm::slerp(glm::quat_cast(RotationMatrix(a.rotationDeg)),glm::quat_cast(RotationMatrix(b.rotationDeg)),t);
  return {glm::mix(a.position,b.position,t),RotationDegFromMatrix(glm::mat3_cast(rot)),glm::mix(a.scale,b.scale,t)};
}
static Transform Channel(glm::vec3 v,int shift)
{
  Transform t;
  if (shift == 0) t.position = v;
  if (shift == 3) t.rotationDeg = v;
  if (shift == 6) t.scale = v;
  return t;
}
static void Transfer(Transform&,const Transform&,unsigned);
static void Accumulate(Transform& dst,Transform delta,unsigned mask)
{
  delta.position += dst.position;
  delta.rotationDeg += dst.rotationDeg;
  delta.scale += dst.scale;
  Transfer(dst,delta,mask);
}
struct MathArgs {
  const BoardValue& a;
  const BoardValue& b;
  const BoardValue& c;
  BoardValue& result;
  Transform& pose;
  unsigned mask;
  const glm::vec3& x = a.pose.position;
  const glm::vec3& y = b.pose.position;
  const glm::vec3& z = c.pose.position;
};
struct FunctionSpec {
  const char* label;
  Port first, second, third, output;
  bool world;
  void (*apply)(MathArgs);
};
static const FunctionSpec functions[] = {
  {"Add",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.a.number + v.b.number; }},
  {"Subtract",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.a.number - v.b.number; }},
  {"Multiply",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.a.number * v.b.number; }},
  {"Divide",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::abs(v.b.number) > 1e-6f ? v.a.number / v.b.number : 0.f; }},
  {"Minimum",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::min(v.a.number,v.b.number); }},
  {"Maximum",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::max(v.a.number,v.b.number); }},
  {"Clamp",Port::Number,Port::Number,Port::Number,Port::Number,false,
   [](MathArgs v) { v.result.number = std::min(std::max(v.a.number,v.b.number),std::max(v.b.number,v.c.number)); }},
  {"Mix",Port::Number,Port::Number,Port::Number,Port::Number,false,
   [](MathArgs v) { v.result.number = glm::mix(v.a.number,v.b.number,v.c.number); }},
  {"Sine",Port::Number,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::sin(glm::radians(v.a.number)); }},
  {"Cosine",Port::Number,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::cos(glm::radians(v.a.number)); }},
  {"Absolute",Port::Number,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::abs(v.a.number); }},
  {"Remainder",Port::Number,Port::Number,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.b.number != 0 ? v.a.number-v.b.number*std::floor(v.a.number/v.b.number) : 0.f; }},
  {"Round down",Port::Number,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::floor(v.a.number); }},
  {"Round",Port::Number,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = std::round(v.a.number); }},
  {"Greater than",Port::Number,Port::Number,Port::None,Port::Switch,false,
   [](MathArgs v) { v.result.number = v.a.number > v.b.number; }},
  {"Equal",Port::Number,Port::Number,Port::None,Port::Switch,false,
   [](MathArgs v) { v.result.number = v.a.number == v.b.number; }},
  {"And",Port::Switch,Port::Switch,Port::None,Port::Switch,false,
   [](MathArgs v) { v.result.number = v.a.number != 0 && v.b.number != 0; }},
  {"Or",Port::Switch,Port::Switch,Port::None,Port::Switch,false,
   [](MathArgs v) { v.result.number = v.a.number != 0 || v.b.number != 0; }},
  {"Make vector",Port::Number,Port::Number,Port::Number,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = {v.a.number,v.b.number,v.c.number}; }},
  {"Vector X",Port::Vector,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.x.x; }},
  {"Vector Y",Port::Vector,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.x.y; }},
  {"Vector Z",Port::Vector,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = v.x.z; }},
  {"Add vectors",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x+v.y; }},
  {"Subtract vectors",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x-v.y; }},
  {"Multiply vectors",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x*v.y; }},
  {"Divide vectors",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = SafeDivide(v.x,v.y); }},
  {"Scale vector",Port::Vector,Port::Number,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x*v.b.number; }},
  {"Length",Port::Vector,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = glm::length(v.x); }},
  {"Length squared",Port::Vector,Port::None,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = glm::dot(v.x,v.x); }},
  {"Normalize",Port::Vector,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = Unit(v.x); }},
  {"Dot product",Port::Vector,Port::Vector,Port::None,Port::Number,false,
   [](MathArgs v) { v.result.number = glm::dot(v.x,v.y); }},
  {"Cross product",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::cross(v.x,v.y); }},
  {"Lerp vector",Port::Vector,Port::Vector,Port::Number,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::mix(v.x,v.y,v.c.number); }},
  {"Project on axis",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = Unit(v.y)*glm::dot(v.x,Unit(v.y)); }},
  {"Project on plane",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x-Unit(v.y)*glm::dot(v.x,Unit(v.y)); }},
  {"Project point on plane",Port::Vector,Port::Vector,Port::Vector,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x-Unit(v.z)*glm::dot(v.x-v.y,Unit(v.z)); }},
  {"Reflect vector",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::reflect(v.x,Unit(v.y)); }},
  {"Rotate vector",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationMatrix(v.y)*v.x; }},
  {"Unrotate vector",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::transpose(RotationMatrix(v.y))*v.x; }},
  {"Rotate around pivot",Port::Vector,Port::Vector,Port::Vector,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.y+RotationMatrix(v.z)*(v.x-v.y); }},
  {"Rotate around axis",Port::Vector,Port::Vector,Port::Number,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::dot(v.y,v.y)>1e-12f ? glm::mat3(glm::rotate(glm::mat4(1),glm::radians(v.c.number),Unit(v.y)))*v.x : v.x; }},
  {"Look at rotation",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = Aim(v.y-v.x); }},
  {"Forward vector",Port::Vector,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = -RotationMatrix(v.x)[2]; }},
  {"Right vector",Port::Vector,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationMatrix(v.x)[0]; }},
  {"Up vector",Port::Vector,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationMatrix(v.x)[1]; }},
  {"Compose rotations",Port::Vector,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationDegFromMatrix(RotationMatrix(v.x)*RotationMatrix(v.y)); }},
  {"Inverse rotation",Port::Vector,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationDegFromMatrix(glm::transpose(RotationMatrix(v.x))); }},
  {"Make transform",Port::Vector,Port::Vector,Port::Vector,Port::Pose,false,
   [](MathArgs v) { v.result.pose = Transform{v.x,v.y,v.z}; }},
  {"Break position",Port::Pose,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x; }},
  {"Break rotation",Port::Pose,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.a.pose.rotationDeg; }},
  {"Break scale",Port::Pose,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.a.pose.scale; }},
  {"Transform point",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.x+RotationMatrix(v.a.pose.rotationDeg)*(v.a.pose.scale*v.y); }},
  {"Inverse transform point",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = SafeDivide(glm::transpose(RotationMatrix(v.a.pose.rotationDeg))*(v.y-v.x),v.a.pose.scale); }},
  {"Transform direction",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationMatrix(v.a.pose.rotationDeg)*v.y; }},
  {"Inverse transform direction",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = glm::transpose(RotationMatrix(v.a.pose.rotationDeg))*v.y; }},
  {"Transform vector",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = RotationMatrix(v.a.pose.rotationDeg)*(v.a.pose.scale*v.y); }},
  {"Inverse transform vector",Port::Pose,Port::Vector,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = SafeDivide(glm::transpose(RotationMatrix(v.a.pose.rotationDeg))*v.y,v.a.pose.scale); }},
  {"Compose transforms",Port::Pose,Port::Pose,Port::None,Port::Pose,false,
   [](MathArgs v) { v.result.pose = Compose(v.a.pose,v.b.pose); }},
  {"Relative transform",Port::Pose,Port::Pose,Port::None,Port::Pose,false,
   [](MathArgs v) { v.result.pose = Relative(v.a.pose,v.b.pose); }},
  {"Blend transforms",Port::Pose,Port::Pose,Port::Number,Port::Pose,false,
   [](MathArgs v) { v.result.pose = Blend(v.a.pose,v.b.pose,v.c.number); }},
  {"Get local position",Port::None,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.pose.position; }},
  {"Set local position",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,0),(v.mask & 7u) << 0); }},
  {"Add local position",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,0),(v.mask & 7u) << 0); }},
  {"Get local rotation",Port::None,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.pose.rotationDeg; }},
  {"Set local rotation",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,3),(v.mask & 7u) << 3); }},
  {"Add local rotation",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,3),(v.mask & 7u) << 3); }},
  {"Get local scale",Port::None,Port::None,Port::None,Port::Vector,false,
   [](MathArgs v) { v.result.pose.position = v.pose.scale; }},
  {"Set local scale",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,6),(v.mask & 7u) << 6); }},
  {"Add local scale",Port::Vector,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,6),(v.mask & 7u) << 6); }},
  {"Get local transform",Port::None,Port::None,Port::None,Port::Pose,false,
   [](MathArgs v) { v.result.pose = v.pose; }},
  {"Set local transform",Port::Pose,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Transfer(v.pose,v.a.pose,v.mask); }},
  {"Add local transform",Port::Pose,Port::None,Port::None,Port::None,false,
   [](MathArgs v) { Accumulate(v.pose,v.a.pose,v.mask); }},
  {"Get world position",Port::None,Port::None,Port::None,Port::Vector,true,
   [](MathArgs v) { v.result.pose.position = v.pose.position; }},
  {"Set world position",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,0),(v.mask & 7u) << 0); }},
  {"Add world position",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,0),(v.mask & 7u) << 0); }},
  {"Get world rotation",Port::None,Port::None,Port::None,Port::Vector,true,
   [](MathArgs v) { v.result.pose.position = v.pose.rotationDeg; }},
  {"Set world rotation",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,3),(v.mask & 7u) << 3); }},
  {"Add world rotation",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,3),(v.mask & 7u) << 3); }},
  {"Get world scale",Port::None,Port::None,Port::None,Port::Vector,true,
   [](MathArgs v) { v.result.pose.position = v.pose.scale; }},
  {"Set world scale",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Transfer(v.pose,Channel(v.x,6),(v.mask & 7u) << 6); }},
  {"Add world scale",Port::Vector,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Accumulate(v.pose,Channel(v.x,6),(v.mask & 7u) << 6); }},
  {"Get world transform",Port::None,Port::None,Port::None,Port::Pose,true,
   [](MathArgs v) { v.result.pose = v.pose; }},
  {"Set world transform",Port::Pose,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Transfer(v.pose,v.a.pose,v.mask); }},
  {"Add world transform",Port::Pose,Port::None,Port::None,Port::None,true,
   [](MathArgs v) { Accumulate(v.pose,v.a.pose,v.mask); }},
  {"Orbit actor",Port::Vector,Port::Vector,Port::None,Port::None,true,
   [](MathArgs v) { v.pose.position = v.x+RotationMatrix(v.y)*(v.pose.position-v.x); v.pose.rotationDeg = RotationDegFromMatrix(RotationMatrix(v.y)*RotationMatrix(v.pose.rotationDeg)); }},
};
static const FunctionSpec* FunctionFor(const BehaviorNode& node)
{
  if (node.op == Operation::Function)
    for (const auto& fn : functions) if (node.binding == fn.label) return &fn;
  return nullptr;
}

std::vector<BehaviorNode> NodePalette(const ActorAsset& actor, bool contextual, Port from, const std::string& fromClass)
{
  std::vector<BehaviorNode> palette;
  auto offer = [&](BehaviorNode n) {
    if (contextual && from != Port::None) {
      bool accepts = false;
      for (int pin=0;pin<BehaviorNode::pinCount;++pin) accepts |= InputPort(n,pin) == from;
      if (!accepts) return;
      if (from == Port::ComponentRef && n.op!=Operation::Attach && n.op!=Operation::ComponentWorld && !fromClass.empty() &&
          (n.op==Operation::SetVariable ? n.binding!=fromClass : !FieldFor(n) || FieldFor(n)->owner!=fromClass)) return;
    }
    palette.push_back(std::move(n));
  };
  for (int i=0;i<=int(Operation::Print);++i) {
    BehaviorNode n;
    n.op = Operation((i+int(Operation::BeginPlay))%(int(Operation::Print)+1));
    if (n.op == Operation::Nearby || n.op == Operation::Intensity) continue;
    if (n.op == Operation::Output && from==Port::ActorRef) continue;
    if (n.op == Operation::Output && from != Port::None && from != Port::Exec && from != Port::ComponentRef) n.type = from;
    offer(n);
  }
  for (auto& graph:actor.logic.behaviors) for (auto& source:graph.nodes) {
    if (source.target.empty() || (source.op!=Operation::Entry && source.op!=Operation::Listen)) continue;
    BehaviorNode n;
    n.op=source.op==Operation::Listen?Operation::Emit:graph.inlineOnly?Operation::InlineFragment:Operation::Call;
    if (source.binding.starts_with("event/")) continue;
    n.target=source.target;n.type=source.type;
    n.eventFields=source.eventFields;
    n.payloadName=source.payloadName;
    offer(n);
  }
  for (const auto& name:ActionNames(actor)) {
    BehaviorNode n;n.op=Operation::InputAction;n.target=name;offer(n);
  }
  for (auto setting:{"Collision","Simulation"}) {
    BehaviorNode n;n.op=Operation::BodySwitch;n.binding=setting;offer(n);
  }
  for (auto op : {Operation::PlayMove,Operation::StopMove,Operation::MoveTime,Operation::SetStateValue,Operation::SendSignal,Operation::OnMark}) {
    BehaviorNode n;
    n.op=op;
    n.value=.15f;
    if (op==Operation::PlayMove) n.first.number=1; // speed
    offer(n);
  }
  for (auto op : {Operation::InputAction,Operation::Branch,Operation::FindComponent,Operation::ComponentWorld,
       Operation::Attach,Operation::AttachActor,Operation::Detach,
       Operation::ParentActor,Operation::RootActor,Operation::ChildActor,Operation::ChildCount,
       Operation::GetRelative,Operation::SetRelative,Operation::LineTrace,Operation::TraceActor,Operation::TracePoint,Operation::TraceNormal,Operation::AddImpulse,Operation::AddForce,Operation::Entry,Operation::Return,Operation::Call,Operation::Listen,Operation::Emit,Operation::InlineFragment,Operation::SpawnActor,Operation::DestroyActor,Operation::ActorValid,Operation::SelfActor,Operation::FindActor,Operation::Tween,Operation::OverlapBegin,Operation::OverlapEnd,Operation::Interact,Operation::InteractEnd,Operation::FilterActor,Operation::ActorPosition}) {
    BehaviorNode n;
    n.op=op;
    if (contextual && actor.kind==ActorKind::Player &&
        (op==Operation::Attach || op==Operation::AttachActor || op==Operation::Detach || op==Operation::SetRelative)) continue;
    if (op==Operation::Attach || op==Operation::AttachActor) n.binding="Keep World";
    if (op==Operation::FilterActor) n.binding="Any";
    if (VolumeEvent(op)) {
      for (const auto& c:actor.components) {
        const auto* part=std::get_if<MeshPart>(&c);
        if (!part || !part->triggerBox) continue;
        if (n.componentId) { n.componentId=0; n.target.clear(); break; }
        n.componentId=part->componentId;
        n.target=part->name;
      }
    }
    offer(n);
  }
  for (auto op : {Operation::EnterWater,Operation::LeaveWater}) for (const char* who:{"","Player"}) {
    if (*who && actor.kind==ActorKind::Player) continue;
    BehaviorNode n;n.op=op;n.binding=who;offer(n);
  }
  for (auto op : {Operation::WaterDepth,Operation::Hit,Operation::PlayerRespawned,Operation::TeleportPlayer,Operation::LaunchPlayer,Operation::SetCheckpoint,
       Operation::RespawnPlayer,Operation::DamagePlayer,Operation::RestartLevel,Operation::PlayerActor,Operation::ActorVelocity,
       Operation::HasTag,Operation::CountTagged,Operation::NearestTagged,Operation::Random,Operation::Repeat}) {
    BehaviorNode n;
    n.op=op;
    if (op==Operation::LaunchPlayer) n.first.pose.position={0,8,0};
    if (op==Operation::DamagePlayer) n.first.number=10;
    if (op==Operation::Random) n.second.number=1;
    if (op==Operation::Repeat) n.first.number=10;
    if (op==Operation::NearestTagged) n.value=0;
    offer(n);
    if (op==Operation::TeleportPlayer) { n.binding="Actor"; offer(n); }
    if (op==Operation::SetCheckpoint) { n.binding="Position"; offer(n); }
  }
  for (const auto& v:actor.logic.variables) {
    BehaviorNode n;
    n.componentId=v.id;
    n.target=v.name;
    n.type=v.type;
    n.binding=v.owner;
    if (v.list) {
      for (auto op : {Operation::ListAdd,Operation::ListGet,Operation::ListSet,Operation::ListRemove,Operation::ListClear,
           Operation::ListCount,Operation::ListFind,Operation::ForEach,Operation::ListTagged}) {
        if (op==Operation::ListTagged && v.type!=Port::ActorRef) continue;
        n.op=op;
        offer(n);
      }
      continue;
    }
    n.first=v.initial;
    n.op=Operation::GetVariable;
    offer(n);
    n.op=Operation::SetVariable;
    offer(n);
  }
  BehaviorNode target;
  target.op = Operation::TargetTransform;
  offer(target);
  for (const auto& fn : functions) {
    if (contextual && actor.kind == ActorKind::Player && fn.world && fn.output == Port::None) continue;
    BehaviorNode n;
    n.op = Operation::Function;
    n.binding = fn.label;
    if (n.binding == "Make transform") n.third.pose.position = glm::vec3(1);
    if (n.binding == "Set local scale" || n.binding == "Set world scale")
      n.first.pose.position = glm::vec3(1);
    offer(n);
  }
  std::string last;
  for (const auto& f : BoardFields()) {
    const Component* only = nullptr;
    int matches = 0;
    for (const auto& c : actor.components)
      if (f.owner == ComponentType(c)) { only = &c; ++matches; }
    if (!matches && contextual && !(from==Port::ComponentRef && fromClass==f.owner)) continue;
    BehaviorNode n;
    if (matches == 1) {
      n.componentId = ComponentId(*only);
      n.target = ComponentName(*only);
    }
    if (last != f.owner) {
      last = f.owner;
      n.op = Operation::Reference;
      n.binding = f.owner;
      offer(n);
    }
    n.binding = f.key;
    n.type = f.type;
    n.op = Operation::ReadField;
    offer(n);
    if (f.writable) {
      n.op = Operation::WriteField;
      offer(n);
    }
  }
  return palette;
}
