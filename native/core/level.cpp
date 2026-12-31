// Typed x64 port of src/derived/{0819-m15b-stats,0820-m15b-rules-leaves}.
// GOG addresses are cross-references, never executable entry points.
// See NOTICE-reconstruction.txt and the independent differential tests.
#include "level.hpp"
#include <stdexcept>
#include <algorithm>
#include <limits>

namespace k1 {
void Rules::validate() const {
    if (classes.empty() || classes.size() > 255 || skills.empty() || skills.size() > 255)
        throw std::runtime_error("Unsupported class or skill count");
    for (const auto& c : classes)
        if (c.skills.size() != skills.size()) throw std::runtime_error("Incomplete class skill list");
    for (const auto& s : skills)
        if (s.ability > Cha) throw std::runtime_error("Invalid skill ability");
    for (const auto& s : choices)
        if (s.profession >= classes.size()) throw std::runtime_error("Invalid starting class");
}
// 005BE430. The priority-zero fallback is order-dependent.
int Profession::recommended_skill(int priority) const {
    int counter = -1, result = -1;
    for (std::size_t i=0; i<skills.size(); ++i) {
        const auto& row = skills[i];
        if (!row.eligible) continue;
        if (row.priority == priority) return static_cast<int>(i);
        if (row.priority == 0 && counter != priority) {
            result = static_cast<int>(i);
            ++counter;
        }
    }
    return result;
}
// 005BCCB0, 005BCCD0, 005BCCF0, 005BCD10, 00648FE0.
Bonuses Profession::bonuses(unsigned level) const {
    return level && level <= progression.size() ? progression[level-1] : Bonuses{};
}
FeatGain Profession::feat_gain(unsigned level) const {
    return level && level <= feats.size() ? feats[level-1] : FeatGain{};
}
int as_signed(Byte v) { return v > 127 ? int(v)-256 : int(v); }
// 00647630. Input is unsigned. Integer division matches floor(score * 0.5).
int ability_mod(Byte v) { return v/2 - 5; }
int Character::modifier(Ability a) const {
    const auto v = ability_mod(current.at(a)) + (a == Dex ? dex_adjust : 0);
    return as_signed(static_cast<Byte>(v));
}
// 00648430
int Character::level() const {
    int n = 0;
    for (unsigned i=0; i<count; ++i) n += classes.at(i).level;
    return n;
}
// 00648A00. The first level halves only the class base. Later levels
// halve the *sum*. Make the advancing class the last slot.
void Character::advance(const Rules& r, std::size_t id) {
    const auto& cls = r.classes.at(id);
    if (id >= 255 || level() >= 20) throw std::invalid_argument("Invalid level advancement");
    if (count && classes[0].profession == id && count == 2)
        std::swap(classes[0],classes[1]);
    if (!count || classes.at(count-1).profession != id) {
        if (count == classes.size()) throw std::invalid_argument("Two class limit");
        classes.at(count) = {static_cast<Byte>(id),0};
        ++count;
    }
    ++classes.at(count-1).level;
    const int m = ability_mod(base[Int]);
    const int b = cls.skill_base;
    points = static_cast<std::uint16_t>(level()==1 ? 4*std::max(1, m+b/2)
                                                : points+std::max(1,(m+b)/2));
}
// 005BE010, 005BE070, 00647900
int Character::skill_cost(const Rules& r, std::size_t i) const {
    if (i >= r.skills.size()) return 0;
    bool enabled = r.skills[i].all_classes;
    for (unsigned j=0; j<count; ++j) {
        const auto& row = r.classes.at(classes.at(j).profession).skills.at(i);
        if (!row.eligible) continue;
        enabled = true;
        if (row.preferred) return 1;
    }
    return enabled ? 2 : 0;
}
int Character::skill_cap(const Rules& r, std::size_t i) const {
    const int cost=skill_cost(r,i);
    return cost ? (level()+3)/cost : 0;
}
// 006477E0, 00648830, 006488E0, 00649380. Recompute derived ranks so
// there is no stale secondary buffer after changing a score.
bool Character::usable(const Rules& r, std::size_t i) const {
    if (i >= r.skills.size() || i >= ranks.size()) return false;
    return r.skills[i].untrained ? count && skill_cost(r,i)!=0 : as_signed(ranks[i])>0;
}
int Character::skill_value(const Rules& r, std::size_t i) const {
    const auto& row=r.skills.at(i);
    const auto raw=ranks.at(i);
    if (!row.untrained && !raw) return 0;
    return as_signed(static_cast<Byte>(raw + modifier(row.ability)));
}
// 00648D50, 00648EB0. Reject invalid indexes and ranks below the floor
// instead of letting bad input wrap to 255.
bool Character::increase(const Rules& r, std::size_t i) {
    const int cost=skill_cost(r,i);
    if (!cost || i>=ranks.size() || points<cost || ranks[i]>=skill_cap(r,i)) return false;
    ++ranks[i];
    points=static_cast<std::uint16_t>(points-cost);
    return true;
}
bool Character::decrease(const Rules& r, std::size_t i, Byte floor) {
    const int cost=skill_cost(r,i);
    if (!cost || i>=ranks.size() || ranks[i]<=floor || points+cost>65535) return false;
    --ranks[i];
    points=static_cast<std::uint16_t>(points+cost);
    return true;
}
// 006491A0. Player creation ignores the NPC-specific recommendation filter.
void Character::recommend(const Rules& r, std::size_t id, bool ignore_flags) {
    const auto& cls=r.classes.at(id);
    for (int p=1; points && p<=static_cast<int>(r.skills.size()); ++p) {
        const int pick=cls.recommended_skill(p);
        if (pick < 0) continue;
        const auto i=static_cast<std::size_t>(pick);
        const auto& s=r.skills.at(i);
        if (!ignore_flags && (!s.npc || (race==5 && !s.droid))) continue;
        while (increase(r,i)) {}
    }
}
// 006479F0, 00648B30, 00648BE0, 00648C90. Store the signed saves as
// their original byte representations, including negative modifiers.
Bonuses Character::bonuses(const Rules& r) const {
    int attack=0, fort=modifier(Con), will=modifier(Wis), reflex=modifier(Dex);
    for (unsigned i=0; i<count; ++i) {
        const auto& slot=classes.at(i);
        const auto b=r.classes.at(slot.profession).bonuses(slot.level);
        attack+=b.attack; fort+=b.fortitude; will+=b.will; reflex+=b.reflex;
    }
    return {Byte(attack),Byte(fort),Byte(will),Byte(reflex)};
}
// 00647AE0
int Character::attacks(const Rules& r) const {
    int attack=0;
    for (unsigned i=0; i<count; ++i) {
        const auto& slot=classes.at(i);
        attack+=r.classes.at(slot.profession).bonuses(slot.level).attack;
    }
    return std::max(1,(attack+4)/5);
}
FeatGain Character::feat_gain(const Rules& r) const {
    if (!count) return {};
    const auto& slot=classes.at(count-1);
    return r.classes.at(slot.profession).feat_gain(slot.level);
}
Character new_character(const Rules& r, std::size_t id, const Scores& scores) {
    Character c;
    c.base=c.current=scores;
    c.ranks.resize(r.skills.size());
    c.advance(r,id);
    return c;
}
} // namespace k1
