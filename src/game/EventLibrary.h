#pragma once
#include "Gameplay.h"
#include <engine/Paths.h>
#include <engine/core/Files.h>
#include <fstream>
#include <map>
#include <set>

namespace cave {
// Port numbers are stable. Renames retain wires. Appending a field never
// renumbers existing fields. Incompatible wires surface in CheckBehavior.
struct EventDefinition {
  std::string name;
  std::vector<EventField> fields;
};
BOOST_DESCRIBE_STRUCT(EventDefinition, (), (name,fields))

struct EventLibrary {
  std::filesystem::path directory;
  std::map<std::string,EventDefinition> entries;
  static bool Safe(const std::string& id) {
    return !id.empty() && id.size()<=24 && id.find_first_not_of("0123456789")==std::string::npos;
  }
  static std::string Check(const EventDefinition& d) {
    if (d.name.empty() || d.name.size()>64 || d.name.find('#')!=std::string::npos)
      return "Enter a name up to 64 characters";
    if (d.fields.empty() || d.fields.size()>7) return "Choose 1 to 7 fields";
    std::set<std::string> names;
    for (auto& f:d.fields) {
      if (f.name.empty() || f.name.size()>40 || !names.insert(f.name).second)
        return "Enter distinct field names";
      if (f.type==Port::None || f.type==Port::Exec || (f.type==Port::ComponentRef && &f==&d.fields.front()))
        return "Use a value or actor for the first pin";
    }
    return {};
  }
  explicit EventLibrary(std::filesystem::path path=ProjectRoot()/"assets"/"events"):directory(path) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(directory,ec),end; !ec && it!=end && entries.size()<256; it.increment(ec)) {
      auto file=it->path();
      auto id=file.stem().string();
      if (file.extension()!=".event" || !Safe(id) || it->file_size(ec)>32768) continue;
      try {
        auto d=json::parse(std::ifstream(file)).get<EventDefinition>();
        if (Check(d).empty()) entries.emplace(id,std::move(d));
      } catch (const std::exception&) {}
    }
  }
  std::string Save(const std::string& id,const EventDefinition& d) {
    if (auto issue=Check(d);!issue.empty()) return issue;
    if (!Safe(id) || (!entries.contains(id) && entries.size()>=256)) return "Invalid event ID or event budget reached";
    for (auto& [key,other]:entries) if (key!=id && other.name==d.name) return "Name already used";
    try {
      std::filesystem::create_directories(directory);
      auto data=json(d).dump(2);
      if (data.size()>32768 || !WriteFileAtomic((directory/(id+".event")).string(),data)) return "Cannot write event";
      entries[id]=d;
      return {};
    } catch (const std::exception& e) {return e.what();}
  }
  static void Apply(BehaviorNode& n,const std::string& id,const EventDefinition& d) {
    n.binding="event/"+id;
    n.target=d.name;
    n.payloadName=d.fields.front().name;
    if (n.type!=d.fields.front().type) n.first=d.fields.front().fallback;
    n.type=d.fields.front().type;
    auto old=std::move(n.eventFields);
    n.eventFields.assign(d.fields.begin()+1,d.fields.end());
    for (size_t i=0;i<old.size() && i<n.eventFields.size();++i)
      if (n.eventFields[i].type==old[i].type) n.eventFields[i].fallback=old[i].fallback;
  }
  void Sync(ActorAsset& a) const {
    for (auto& b:a.logic.behaviors) for (auto& n:b.nodes)
      if ((n.op==Operation::Listen || n.op==Operation::Emit) && n.binding.starts_with("event/")) {
        auto id=n.binding.substr(6);
        if (entries.contains(id)) Apply(n,id,entries.at(id));
      }
  }
};
inline EventLibrary& Events() {static EventLibrary library;return library;}
}
