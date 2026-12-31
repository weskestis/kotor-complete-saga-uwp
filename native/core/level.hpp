#pragma once
// Native port of the GOG 1.03 reconstruction. See NOTICE-reconstruction.txt.
#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace k1 {
static_assert(sizeof(void*) == 8, "The native engine requires a 64-bit target");
using Byte = std::uint8_t;
using Scores = std::array<Byte, 6>;
enum Ability : Byte { Str, Dex, Con, Int, Wis, Cha };
constexpr std::array<const char*, 6> ability_names{{"Strength","Dexterity","Constitution","Intelligence","Wisdom","Charisma"}};
constexpr std::array<const char*, 6> ability_keys{{"STR","DEX","CON","INT","WIS","CHA"}};

struct Skill {
    std::string name;
    Ability ability = Str;
    bool untrained = false;
    bool all_classes = false;
    bool npc = false;
    bool droid = false;
};
struct ClassSkill {
    bool eligible = false;
    bool preferred = false; // one point per rank
    int priority = -1;
};
struct Bonuses {
    Byte attack = 0, fortitude = 0, will = 0, reflex = 0;
};
struct FeatGain { Byte regular = 0, bonus = 0; };
struct Profession {
    std::string name;
    Scores recommended{};
    Byte skill_base = 0, hit_die = 0;
    std::array<Bonuses,60> progression{};
    std::array<FeatGain,20> feats{};
    std::vector<ClassSkill> skills;
    int recommended_skill(int priority) const;
    Bonuses bonuses(unsigned level) const;
    FeatGain feat_gain(unsigned level) const;
};
struct Start { Byte profession, gender; std::uint16_t sound; };
struct Rules {
    std::vector<Profession> classes;
    std::vector<Skill> skills;
    std::array<Start,6> choices{};
    void validate() const;
};
struct Training { Byte profession, level; };
struct Character {
    std::array<Training,2> classes{};
    Byte count = 0;
    Byte dex_adjust = 0;
    std::uint16_t race = 6;
    Scores base{}, current{};
    std::uint16_t points = 0;
    std::vector<Byte> ranks;

    int level() const;
    void advance(const Rules&, std::size_t profession);
    int modifier(Ability ability) const;
    int skill_cost(const Rules&, std::size_t skill) const;
    int skill_cap(const Rules&, std::size_t skill) const;
    int skill_value(const Rules&, std::size_t skill) const;
    bool usable(const Rules&, std::size_t skill) const;
    bool increase(const Rules&, std::size_t skill);
    bool decrease(const Rules&, std::size_t skill, Byte floor = 0);
    void recommend(const Rules&, std::size_t profession, bool ignore_flags = false);
    Bonuses bonuses(const Rules&) const;
    int attacks(const Rules&) const;
    FeatGain feat_gain(const Rules&) const;
};
int ability_mod(Byte score);
int as_signed(Byte value);
Character new_character(const Rules&, std::size_t profession, const Scores&);
} // namespace k1
