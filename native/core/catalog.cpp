// Typed implementation of the GOG rules-input loaders.
// Ported from swkotor1-reconstruction. See NOTICE-reconstruction.txt.
#include "catalog.hpp"
#include <algorithm>
#include <stdexcept>

namespace k1 {
namespace {
Byte scalar(const TwoDA& t, std::size_t row, const std::string& key, int fallback=-1) {
    if (row >= t.rows()) return 0;
    const int n=t.integer(row,key,fallback);
    if (n<0 || n>255) throw std::runtime_error("Invalid byte in " + key);
    return static_cast<Byte>(n);
}
std::string title(const Resources& r, const TwoDA& t, std::size_t row) {
    int id=t.integer(row,"name");
    auto name=id<0 ? std::string{} : r.text(static_cast<std::uint32_t>(id));
    if (name.empty()) name=t.get(row,"label");
    if (name.size()>256) throw std::runtime_error("Invalid rule label");
    return name;
}
Ability key_ability(std::string name) {
    for (char& c:name) if (c>='a' && c<='z') c=char(c-'a'+'A');
    for (std::size_t i=0; i<ability_keys.size(); ++i)
        if (name==ability_keys[i]) return static_cast<Ability>(i);
    throw std::runtime_error("Unknown ability in skills.2da");
}
}
Rules load_rules(const Resources& db) {
    const auto classes=db.table("classes"), skills=db.table("skills"), gains=db.table("featgain");
    if (classes.rows()<3 || classes.rows()>255 || !skills.rows() || skills.rows()>255)
        throw std::runtime_error("Expected KOTOR I PC rule tables");
    Rules r;
    // 0073B690: the six choices are ordered in opposite directions.
    // The UI's gender and sound-set values are the GOG class-choice fields.
    r.choices={{{2,0,85},{1,0,85},{0,0,85},{0,1,83},{1,1,83},{2,1,83}}};
    // 00550590: the untrained, global, NPC and droid bits are independent.
    for (std::size_t i=0;i<skills.rows();++i) {
        r.skills.push_back({title(db,skills,i),key_ability(skills.get(i,"KeyAbility")),
            skills.integer(i,"Untrained",0)!=0, skills.integer(i,"AllClassesCanUse",0)!=0,
            skills.integer(i,"NPCCanUse",0)!=0,skills.integer(i,"DroidCanUse",0)!=0});
    }
    // 0054F2C0: store logical values, never put a native pointer in a PC DWORD.
    for (std::size_t i=0;i<classes.rows();++i) {
        Profession cls;
        cls.name=title(db,classes,i);
        cls.hit_die=scalar(classes,i,"HitDie");
        cls.skill_base=scalar(classes,i,"SkillPointBase");
        for (std::size_t a=0; a<ability_keys.size(); ++a)
            cls.recommended[a]=scalar(classes,i,ability_keys[a]);
        const auto prefix=classes.get(i,"SkillsTable");
        const auto feats=classes.get(i,"FeatGain");
        const auto attacks=db.table(classes.get(i,"AttackBonusTable"));
        const auto saves=db.table(classes.get(i,"SavingThrowTable"));
        if (!attacks.rows() || !saves.rows()) throw std::runtime_error("Empty progression table");
        // 005BCDA0, 005BD480. Index 0 in the file is character level 1.
        for (std::size_t j=0;j<cls.progression.size();++j) {
            cls.progression[j]={scalar(attacks,j,"BAB",0),scalar(saves,j,"FortSave",0),
                scalar(saves,j,"WillSave",0),scalar(saves,j,"RefSave",0)};
        }
        // 005BD6C0, 005BCF70
        for (std::size_t j=0;j<skills.rows();++j)
            cls.skills.push_back({true,skills.integer(j,prefix+"_Class",0)!=0,skills.integer(j,prefix+"_Reco")});
        for (std::size_t j=0;j<cls.feats.size();++j)
            cls.feats[j]={scalar(gains,j,feats+"_REG",0),scalar(gains,j,feats+"_BON",0)};
        r.classes.push_back(std::move(cls));
    }
    r.validate();
    return r;
}
} // namespace k1
