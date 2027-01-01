// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ncs.hpp"
#include <array>
#include <map>
#include <memory>
#include <vector>

namespace k1 {
class Campaign;
struct Entity;
struct Task;
struct Pose;
struct WeaponStats;
struct EffectStats {
    int critical_tier=0;
    int attack=0, armor=0, damage=0, attacks=0, deflection=0, resistance=0;
    int temporary_hp=0, temporary_force=0, concealment=0, miss_chance=0;
    std::array<int,6> abilities{};
    std::array<int,8> skills{};
    std::array<int,3> saves{};
    float speed=1;
    bool disabled=false, rooted=false, invisible=false, see_invisible=false;
    bool assured_hit=false, assured_deflection=false, poisoned=false;
};

struct CharacterStats {
    std::array<int,6> scores{};
    std::array<int,8> skills{};
    std::array<bool,8> usable{};
    std::array<int,3> saves{};
    int defense=0;
    EffectStats active;
};
class Effects {
public:
    using Id=ncs::Object;
    Effects();
    ~Effects();
    Effects(const Effects&)=delete;
    Effects& operator=(const Effects&)=delete;
    bool dispatch(Campaign& game,const ncs::Call& call,ncs::Value& result);
    void tick(Campaign& game,float seconds);
    // Call once at the start of the queued action, before generic movement.
    bool task(Campaign& game,const Task& task);
    EffectStats stats(Id target) const;
    CharacterStats examine(const Campaign& game,const Entity& actor) const;
    // An applied beam also carries its originating actor. Ongoing effects
    // are read from the same ledger used for expiry, dispels and saves.
    std::function<void(Id,int,float,Id)> visual;
    std::function<void(const Pose&,int,float)> visual_at;
    std::function<void(Id,Id,int,const Pose&)> casting;
    struct ActiveVisual {
        Id key=0,target=0,source=0;
        int effect=-1,shield=-1;
        const char* posture=nullptr;
    };
    void active_visuals(std::vector<ActiveVisual>& out) const;
    int disguise(Id target) const;
    // Returns damage remaining after immunities, resistance pools and temporary HP.
    int absorb(Id victim,int amount,int damage_type=7,int damage_power=0);
    void on_hit(Campaign& game,Id attacker,Id victim,const WeaponStats& weapon);
    void clear(Id target);
    bool spell_talent(Id handle) const;
    bool talent_in_range(const Campaign& game,Id handle,const Pose& from,const Pose& to) const;
    bool spell_in_range(const Campaign& game,int spell,const Pose& from,const Pose& to) const;
    bool equipment_allows(const Campaign& game,const Entity& caster,int spell) const;
    int cost(const Campaign& game,const Entity& caster,int spell) const;
    bool cast(Campaign& game,Id caster,Id target,int spell,bool cheat=false,Id location=0,int meta=0,Id item=0);
    std::size_t count(Id target) const;
    bool has_spell(Id target,int spell) const;
    ncs::Bytes serialize() const;
    void deserialize(const ncs::Bytes&,const ncs::Actions&);
private:
    struct State;
    std::unique_ptr<State> state_;
};
} // namespace k1
