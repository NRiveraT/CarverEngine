// Included by ActorBoard.cpp, inside namespace cave. What the board editor says about the nodes that make a game:
// the player's fate, hits, tags, loops and lists.
static const char* GamePinLabel(const BehaviorNode& n,int pin)
{
  auto pick=[&](const char* a,const char* b,const char* c="") {return pin==0?a:pin==1?b:pin==3?c:nullptr;};
  switch (n.op) {
    case Operation::TeleportPlayer: return pick(n.binding=="Actor"?"Actor":"Position","");
    case Operation::LaunchPlayer: return pick("m/s","");
    case Operation::SetCheckpoint: return pick("Position","");
    case Operation::DamagePlayer: return pick("Amount","");
    case Operation::ActorVelocity:
    case Operation::HasTag: return pick("Actor","");
    case Operation::Random: return pick("Lowest","Highest");
    case Operation::Repeat: return pick("Times","");
    case Operation::ListAdd:
    case Operation::ListFind: return pick("Item","");
    case Operation::ListSet: return pick("Item","Index");
    case Operation::ListGet:
    case Operation::ListRemove: return pick("Index","");
    case Operation::LineTrace: return pin==3 ? "Radius" : nullptr;
    case Operation::Function:
      if (n.binding=="Clamp") return pick("Value","Lowest","Highest");
      if (n.binding=="Mix") return pick("A","B","Part");
      if (n.binding=="Remainder") return pick("Value","Divisor");
      if (n.binding=="Sine" || n.binding=="Cosine") return pick("Degrees","");
      return nullptr;
    default: return nullptr;
  }
}

// Outputs that carry a value, besides the first.
static int MoreOutputs(const BehaviorNode& n)
{
  int k=0;
  while (k<6 && OutputPort(n,k+1)!=Port::None) ++k;
  return k;
}

static const char* GameOutputLabel(const BehaviorNode& n,int signal)
{
  if (n.op==Operation::Hit) return hitOutputs[std::clamp(signal,0,3)];
  if (n.op==Operation::ForEach) return signal?"Index":"Item";
  if (n.op==Operation::Repeat || n.op==Operation::ListFind) return "Index";
  return nullptr;
}

static void GameNodeDetails(const App& app,const ActorAsset& actor,BehaviorNode& n,const std::function<void()>& unplug)
{
  auto choose=[&](const char* title,std::initializer_list<std::pair<const char*,const char*>> modes) {
    const char* now=modes.begin()->second;
    for (auto& [key,text]:modes) if (n.binding==key) now=text;
    ImGui::TextUnformatted(title);
    ImGui::SetNextItemWidth(-1);
    if (!ImGui::BeginCombo("##gameMode",now)) return;
    for (auto& [key,text]:modes) if (ImGui::Selectable(text,n.binding==key) && n.binding!=key) {
      const auto before=InputPort(n,0);
      n.binding=key;
      if (InputPort(n,0)!=before) unplug();
    }
    ImGui::EndCombo();
  };
  const bool player=actor.kind==ActorKind::Player;
  switch (n.op) {
    case Operation::TeleportPlayer:
      choose("To",{{"","A position"},{"Actor","An actor"}});
      ImGui::TextWrapped("%s",n.binding=="Actor" ? "The player stands where the actor is and looks where it points." : "World position of the player's feet.");
      break;
    case Operation::LaunchPlayer:
      choose("Direction",{{"",player?"Where the player looks":"Along this actor"},{"World","World axes"}});
      ImGui::TextWrapped("Metres per second: X right, Y up, -Z ahead. The player keeps running across the launch. "
                         "8 up throws about 3 m high.");
      break;
    case Operation::SetCheckpoint:
      choose("Where",{{"",player?"Where the player stands":"At this actor"},{"Player","Where the player stands"},{"Position","A position"}});
      ImGui::TextWrapped("After a fall or without health the player comes back here.");
      break;
    case Operation::RespawnPlayer: ImGui::TextWrapped("Back to the last checkpoint, with full health."); break;
    case Operation::DamagePlayer:
      ImGui::TextWrapped("Takes health (player, Character Movement, Health). At zero the player comes back at the checkpoint. A negative amount heals.");
      break;
    case Operation::RestartLevel: ImGui::TextWrapped("Everything as it was when Play began."); break;
    case Operation::PlayerRespawned: ImGui::TextWrapped("The player just came back at a checkpoint. Reset doors and traps here."); break;
    case Operation::EnterWater:
    case Operation::LeaveWater:
      if (!player) choose("Who",{{"","This actor"},{"Player","The player"}});
      ImGui::TextWrapped("%s",n.op==Operation::EnterWater ? "Runs once when the feet or the lower side get into water." : "Runs once when nothing is in the water any more.");
      break;
    case Operation::WaterDepth: ImGui::TextWrapped("Metres of water above this place, waves included. 0: the place is not in water."); break;
    case Operation::Hit:
      ImGui::TextUnformatted("Ignore slower than (m/s)");
      ImGui::SetNextItemWidth(-1);
      ImGui::DragFloat("##speed",&n.value,.05f,0,1000,"%.2f",ImGuiSliderFlags_AlwaysClamp);
      ImGui::TextWrapped("%s",player ? "Something hit the player, or the player landed. Speed is how fast they met." :
                         "Something hit a collision box of this actor. Speed is how fast they met. Actor is empty when it was the level.");
      break;
    case Operation::HasTag:
    case Operation::CountTagged:
    case Operation::NearestTagged:
      ImGui::TextUnformatted("Tag");
      TagPicker(app,"tag",n.target);
      if (n.op==Operation::NearestTagged) {
        ImGui::TextUnformatted("Within metres (0: any distance)");
        ImGui::SetNextItemWidth(-1);
        ImGui::DragFloat("##within",&n.value,.1f,0,100000,"%.1f",ImGuiSliderFlags_AlwaysClamp);
      }
      ImGui::TextWrapped("Give actors tags in level Details or in the actor's own Details.");
      break;
    case Operation::ListTagged:
      ImGui::TextUnformatted("Tag");
      TagPicker(app,"tag",n.findName);
      ImGui::TextWrapped("Replaces what is in the list with every actor that has the tag.");
      break;
    case Operation::Random: ImGui::TextWrapped("A new number every time it is used. Round down turns 0 to 6 into a whole number from 0 to 5."); break;
    case Operation::Repeat:
    case Operation::ForEach: ImGui::TextWrapped("Each runs once per pass, all in the same step. Done runs after the last one."); break;
    case Operation::ListGet:
    case Operation::ListSet:
    case Operation::ListRemove: ImGui::TextWrapped("The first item has index 0. Nothing happens when there is no such item."); break;
    default: break;
  }
}
