#include "session.hpp"
#include <stdexcept>
namespace k1 {
void Session::choose(std::size_t slot) {
    const auto id=rules.choices.at(slot).profession;
    hero=new_character(rules,id,rules.classes.at(id).recommended);
    choice=slot;
    selected=0;
}
void Session::reset_skills() { choose(choice); }
Session load_session(const std::filesystem::path& root) {
    Resources db(root);
    Session s;
    s.keys=db.count();
    s.rules=load_rules(db);
    s.area=load_module(root,"end_m01aa",&db);
    s.geometry=load_geometry(db,"m01aa");
    s.walk=load_walk(db,"m01aa");
    if(s.geometry.indices.empty() || s.geometry.rooms!=s.area.rooms.size())
        throw std::runtime_error("Endar Spire layout does not match area");
    s.choose(2);
    return s;
}
}
