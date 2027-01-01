// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "resources.hpp"
#include <array>
#include <cstdint>
#include <vector>

namespace k1 {
struct Entity;
class Campaign;

struct HitProperty {
    int subtype=0, dc=0, chance=100, rounds=0, parameter=0;
};
struct WeaponStats {
    int base_item = -1, attack = 0, min_damage = 1, max_damage = 3;
    int critical = 20, multiplier = 2, dice = 1, die = 3, flat = 0;
    int damage_type=1;
    bool ranged = false, two_handed = false, no_damage=false;
    float range = 2;
    std::vector<std::pair<int,int>> bonus_dice,critical_dice;
    std::vector<HitProperty> on_hit;
};
struct EquipmentStats {
    int armor = 0, dex_cap = -1, regeneration = 0, force_regeneration = 0;
    int deflection=0, force_focus=0, resistance=0, reduction=0;
    bool can_deflect=false, see_invisible=false, can_stealth=false;
    std::uint32_t casting_mask=0;
    std::array<int,6> abilities{};
    std::array<int,8> skills{};
    std::array<int,3> saves{};
    std::array<int,19> save_elements{};
    std::array<int,13> damage_percent{},damage_resist{};
    std::array<bool,33> immunities{};
    bool immune(int kind) const;
    int save_modifier(int reason) const;
    int resist(int amount,int damage_type) const;
    std::vector<int> feats;
    WeaponStats main, off;
    bool dual = false;
};
struct BaseItem {
    std::string label, item_class, body;
    std::uint32_t mask = 0, denied_subraces = 0;
    int wield = 0, size = 0, armor = 0, dex_cap = -1, race = 0, focus = -1, specialization = -1;
    int dice = 0, die = 0, critical = 20, multiplier = 2, max_stack = 1;
    int damage_type=1;
    bool ranged = false;
    float range = 2;
    std::vector<int> required;
};
class InventoryRules {
public:
    explicit InventoryRules(const Resources& db);
    const BaseItem& base(int type) const;
    // Equip slots are UTC bitmasks. NCS INVENTORY_SLOT_* is the bit index.
    bool allowed(const Entity& owner,const Entity& item) const;
    std::uint32_t slot(const Entity& owner,const Entity& item) const;
    bool allowed(const Campaign& game,const Entity& owner,const Entity& item,std::uint32_t replacing=0) const;
    std::uint32_t slot(const Campaign& game,const Entity& owner,const Entity& item,bool alternate=false) const;
    EquipmentStats stats(const Campaign& game,const Entity& owner,const Entity* target=nullptr) const;
private:
    std::vector<BaseItem> bases;
    TwoDA damage, monster, bonus, melee, penalty, small_penalty;
    TwoDA resist_,immune_,spell_resist_,hit_dc_,hit_duration_;
    bool allowed_with(const Entity&,const Entity&,const std::vector<int>& feats) const;
};
void grant_class_feats(const Resources& db,Entity& actor);
void stash(Campaign&,std::uint32_t companion);
// The buyer is the player when buying is true. Prices are per unit. A
// negative quote marks an unavailable transaction (quest items etc.).
int price(const Entity& store,const Entity& item,bool buying,int bonus=0);
bool trade(Campaign&,std::uint32_t store,std::uint32_t item,bool buying,int bonus=0);
int item_power(const Entity& item);
bool hostile_item(const Entity& item);
bool use_item(Campaign&,std::uint32_t user,std::uint32_t item,std::uint32_t target=0);
} // namespace k1
