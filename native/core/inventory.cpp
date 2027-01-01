// SPDX-License-Identifier: GPL-3.0-or-later
#include "inventory.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace k1 {
namespace {
constexpr std::uint32_t right_hand=1u<<4, left_hand=1u<<5;
std::string folded(std::string s) {
    for(auto& c:s) if(c>='A' && c<='Z') c=static_cast<char>(c+'a'-'A');
    return s;
}
std::uint32_t mask_value(const std::string& value) {
    if(value.empty() || value=="****") return 0;
    const auto last=value.data()+value.size();
    auto start=value.data();
    const bool hex=value.size()>2 && value[0]=='0' && (value[1]=='x'||value[1]=='X');
    std::uint32_t v=0;
    auto parsed=std::from_chars(start+(hex?2:0),last,v,hex?16:10);
    if(parsed.ec!=std::errc{} || parsed.ptr!=last) throw std::runtime_error("Invalid equipment mask");
    return v;
}
bool has_feat(const std::vector<int>& feats,int id) {
    return id>=0 && std::find(feats.begin(),feats.end(),id)!=feats.end();
}
bool applies(const ItemTemplate& item,const ItemProperty& prop) {
    return prop.upgrade<0 || (prop.upgrade<32 && (item.upgrades & (1u<<prop.upgrade)));
}
int value_at(const TwoDA& table,int row,const char* key) {
    if(row<0 || static_cast<std::size_t>(row)>=table.rows())return 0;
    return table.integer(row,key,0);
}
bool two_handed(const BaseItem& base) {
    return base.wield==3 || base.wield==5 || base.wield==6 || base.size>=4;
}
void outfit_weapon(WeaponStats& w,const BaseItem& base,int type) {
    w.base_item=type;
    w.ranged=base.ranged;
    w.range=base.range;
    w.two_handed=two_handed(base);
    w.dice=base.dice;
    w.die=base.die;
    w.critical=base.critical;
    w.multiplier=base.multiplier;
}
void finalize(WeaponStats& w) {
    w.min_damage=w.dice+w.flat;
    w.max_damage=w.dice*w.die+w.flat;
    for(auto [count,die]:w.bonus_dice) {
        w.min_damage+=count;
        w.max_damage+=count*die;
    }
    w.min_damage=std::max(0,w.min_damage);
    w.max_damage=std::max(w.min_damage,w.max_damage);
}
bool container(const Entity* e) {
    return e && (e->kind==ObjectKind::Creature || e->kind==ObjectKind::Placeable ||
                 e->kind==ObjectKind::Store);
}
void unlink(Entity& from,Id item) {
    auto& bag=from.inventory;
    bag.erase(std::remove(bag.begin(),bag.end(),item),bag.end());
}
bool weapon_slot(std::uint32_t mask) {
    return mask==right_hand || mask==left_hand;
}
void award(Entity& e,int amount) {
    const int limit=std::numeric_limits<int>::max();
    e.credits=std::min(limit-std::max(0,amount),std::max(0,e.credits))+std::max(0,amount);
}
}

InventoryRules::InventoryRules(const Resources& db)
    :damage(db.table("iprp_damagecost")),monster(db.table("iprp_monstcost")),
     bonus(db.table("iprp_bonuscost")),melee(db.table("iprp_meleecost")),
     penalty(db.table("iprp_neg10cost")),small_penalty(db.table("iprp_neg5cost")) {
    const auto table=db.table("baseitems");
    bases.reserve(table.rows());
    for(std::size_t i=0;i<table.rows();++i) {
        auto num=[&](const char* key,int fallback=0){return table.integer(i,key,fallback);};
        BaseItem b;
        b.label=table.get(i,"label");
        b.item_class=table.get(i,"itemclass");
        b.body=table.get(i,"bodyvar");
        b.mask=mask_value(table.get(i,"equipableslots"));
        b.denied_subraces=mask_value(table.get(i,"denysubrace"));
        b.wield=num("weaponwield");
        b.size=num("weaponsize");
        b.armor=num("baseac");
        b.dex_cap=num("dexbonus",-1);
        b.race=num("droidorhuman");
        b.focus=num("focfeat",-1);
        b.specialization=num("specfeat",-1);
        b.dice=std::clamp(num("numdice"),0,100);
        b.die=std::clamp(num("dietoroll"),0,1000);
        b.critical=21-std::clamp(num("critthreat",1),1,20);
        b.multiplier=std::clamp(num("crithitmult",2),1,10);
        b.ranged=num("rangedweapon")!=0;
        if (b.ranged) b.range=static_cast<float>(num("maxattackrange",2));
        b.max_stack=std::max(1,num("stacking",1));
        for(int k=0;k<5;++k) {
            const int feat=table.integer(i,"reqfeat"+std::to_string(k),-1);
            if(feat>=0)b.required.push_back(feat);
        }
        bases.push_back(std::move(b));
    }
}

const BaseItem& InventoryRules::base(int type) const {
    static const BaseItem empty;
    return type>=0 && static_cast<std::size_t>(type)<bases.size() ? bases[type]:empty;
}

void grant_class_feats(const Resources& db,Entity& actor) {
    auto classes=db.table("classes");
    auto feats=db.table("feat");
    for(const auto& c:actor.classes) {
        if(c.id<0 || static_cast<std::size_t>(c.id)>=classes.rows()) continue;
        auto column=classes.get(c.id,"featstable")+"_granted";
        if(!feats.has(column))continue;
        for(std::size_t i=0;i<feats.rows();++i) {
            const int level=feats.integer(i,column,-1);
            if(level>=1 && level<=c.level && !has_feat(actor.feats,static_cast<int>(i)))
                actor.feats.push_back(static_cast<int>(i));
        }
    }
}

bool InventoryRules::allowed(const Entity& owner,const Entity& item) const {
    if(owner.kind!=ObjectKind::Creature || item.kind!=ObjectKind::Item ||
       owner.removed || item.non_equippable || item.removed || item.item.stack<=0)return false;
    const auto& b=base(item.item.base_item);
    if(!b.mask || (b.race==1 && owner.race==5) || (b.race==2 && owner.race!=5))return false;
    if(owner.subrace>=0 && owner.subrace<32 && (b.denied_subraces & (1u<<owner.subrace)))return false;
    for(int f:b.required)if(!has_feat(owner.feats,f))return false;
    const int align=owner.alignment>=60?2:owner.alignment<=40?3:1;
    for(const auto& prop:item.item.properties) {
        if(!applies(item.item,prop))continue;
        if(prop.property==43 && prop.subtype && prop.subtype!=align)return false;
        if(prop.property==44 && std::none_of(owner.classes.begin(),owner.classes.end(),
           [&](const SpawnClass& c){return c.id==prop.subtype;}))return false;
        if(prop.property==45 && prop.subtype!=owner.race)return false;
        if(prop.property==57 && !has_feat(owner.feats,prop.subtype))return false;
    }
    return true;
}

std::uint32_t InventoryRules::slot(const Entity& owner,const Entity& item) const {
    if(!allowed(owner,item))return 0;
    const auto mask=base(item.item.base_item).mask;
    if(item.owner==owner.id && (item.equipped&mask))return item.equipped;
    return mask&(~mask+1u);
}

EquipmentStats InventoryRules::stats(const Campaign& game,const Entity& owner) const {
    EquipmentStats s;
    for(auto id:owner.inventory) {
        const auto* e=game.get(id);
        if(!e || !e->equipped || e->owner!=owner.id)continue;
        const auto& item=e->item;
        const auto& b=base(item.base_item);
        WeaponStats* hand=nullptr;
        if(e->equipped==right_hand || e->equipped==(1u<<15) ||
           (e->equipped==(1u<<16) && s.main.base_item<0)) hand=&s.main;
        if(e->equipped==left_hand || e->equipped==(1u<<14))hand=&s.off;
        if(hand)outfit_weapon(*hand,b,item.base_item);
        s.armor+=b.armor;
        if(b.dex_cap>=0 && (s.dex_cap<0 || b.dex_cap<s.dex_cap))s.dex_cap=b.dex_cap;
        for(const auto& p:item.properties) {
            if(!applies(item,p))continue;
            int value=0;
            if(p.table==1)value=value_at(bonus,p.value,"value");
            if(p.table==2)value=value_at(melee,p.value,"value");
            if(p.table==20)value=value_at(small_penalty,p.value,"value");
            if(p.table==21)value=value_at(penalty,p.value,"value");
            const auto index=static_cast<std::size_t>(p.subtype);
            switch(p.property) {
            case 0: case 19:
                if(index<s.abilities.size())s.abilities[index]+=value;
                break;
            case 1: case 20: s.armor+=value;break;
            case 5:
                if(hand) {hand->attack+=value;hand->flat+=value;}
                break;
            case 9: s.feats.push_back(p.subtype);break;
            case 11:
                if(hand) {
                    const int n=value_at(damage,p.value,"numdice");
                    const int die=value_at(damage,p.value,"die");
                    if(n>0 && n<=100 && die>0 && die<=1000)hand->bonus_dice.emplace_back(n,die);
                    else if(p.value>=1 && p.value<=5)hand->flat+=p.value;
                }
                break;
            case 21: case 36:
                if(index<s.skills.size())s.skills[index]+=value;
                break;
            case 26: case 33:
                if(!index)for(auto& v:s.saves)v+=value;
                else if(index<=s.saves.size())s.saves[index-1]+=value;
                break;
            case 28: if(hand)hand->critical=std::max(1,2*hand->critical-21);break;
            case 35: s.regeneration+=value;break;
            case 38: case 8: case 41:
                if(hand)hand->attack+=value;
                else {s.main.attack+=value;s.off.attack+=value;}
                break;
            case 51:
                if(hand) {
                    hand->dice=std::clamp(value_at(monster,p.value,"numdice"),0,100);
                    hand->die=std::clamp(value_at(monster,p.value,"die"),0,1000);
                }
                break;
            case 54: s.force_regeneration+=value;break;
            default: break;
            }
        }
    }
    auto trained=[&](int id){return has_feat(owner.feats,id)||has_feat(s.feats,id);};
    // Successors replace the previous tier. Keep these separate from base
    // ranks so changing an item-granted feat never alters a creature sheet.
    auto tier=[&](int first,int second,int third) {
        return trained(third)?3:trained(second)?2:trained(first)?1:0;
    };
    for(int skill:{1,2})s.skills[skill]+=tier(7,117,118);
    for(int skill:{3,4,7})s.skills[skill]+=tier(10,121,122);
    for(int skill:{0,5,6})s.skills[skill]+=tier(12,119,120);
    for(auto& save:s.saves)save+=tier(13,21,22);
    s.armor+=2*tier(104,105,106);
    s.armor+=2*tier(107,108,109);
    for(auto hand:{&s.main,&s.off}) {
        const auto& b=base(hand->base_item);
        if(trained(b.focus))++hand->attack;
        if(trained(b.specialization))hand->flat+=2;
        finalize(*hand);
    }
    if(base(s.main.base_item).wield==3)s.off=s.main;
    s.dual=s.off.base_item>=0;
    if(s.dual) {
        const int level=trained(85)?3:trained(9)?2:trained(3)?1:0;
        const bool balanced=base(s.off.base_item).size<=2 || base(s.main.base_item).wield==3;
        s.main.attack+=-6+std::min(4,level*2)+(balanced?2:0);
        s.off.attack+=-10+level*2+(level?2:0);
    } else if(!s.main.two_handed) {
        const int dueling=trained(115)?3:trained(114)?2:trained(113)?1:0;
        s.main.attack+=dueling;
        s.armor+=dueling;
    }
    return s;
}

namespace {
// Only combine matching retail templates. Changing the count must not
// discard instance properties, upgrades, charges or scripted state.
Id stack_inventory(Campaign& game,Entity& e){
    if(!game.party_member(e.owner)||e.equipped||e.removed||e.item.upgrades||e.infinite||
       !e.flags.empty()||!e.numbers.empty())return e.id;
    const auto limit=game.gear.base(e.item.base_item).max_stack;
    if(limit<=1)return e.id;
    auto container=game.get(e.owner);
    if(!container)return e.id;
    for(auto id:container->inventory){
        auto held=game.get(id);
        if(!held||held==&e||held->equipped||held->item.upgrades||held->infinite||
           held->item.stack>=limit||held->item.charges!=e.item.charges||
           held->item.identified!=e.item.identified||held->item.base_item!=e.item.base_item||
           held->resref!=e.resref||held->tag!=e.tag||held->plot!=e.plot||
           !held->flags.empty()||!held->numbers.empty())continue;
        int transfer=std::min(e.item.stack,limit-held->item.stack);
        held->item.stack+=transfer;e.item.stack-=transfer;
        if(e.item.stack<=0){
            game.remove(e.id);
            return id;
        }
    }
    return e.id;
}
}
Id Campaign::add_item(Id owner,const std::string& ref,int stack,std::uint32_t slot) {
    auto* holder=get(owner);
    if(!container(holder) || ref.empty() || !module.has(ref,2025,db.get()))return 0;
    auto t=module.item(ref,db.get());
    t.stack=std::max(1,stack>0?stack:t.stack);
    if(t.base_item==57 && party_member(owner)){
        award(entities.at(player),t.stack);
        return 0;
    }
    if(entities.size()>=65536 || !next_id)throw std::runtime_error("Area item limit");
    Entity obj;
    obj.id=next_id++;
    obj.owner=owner;
    obj.kind=ObjectKind::Item;
    obj.resref=t.resref;
    obj.tag=t.tag;
    obj.name_ref=t.name_ref;
    obj.local_name=t.local_name;
    obj.name=t.name_ref==0xffffffffu?t.local_name:db->text(t.name_ref);
    if(obj.name.empty())obj.name=t.tag;
    obj.pose=holder->pose;
    obj.plot=t.plot;
    obj.item=std::move(t);
    // A template can start dressed in unique equipment even if the normal
    // character screen would not offer that item. Preserve authored slots.
    obj.equipped=slot;
    const Id id=obj.id;
    entities.emplace(id,std::move(obj));
    holder->inventory.push_back(id);
    if(slot)++model_revision;
    auto result=stack_inventory(*this,entities.at(id));
    if(began && party_member(owner) && !module.on_acquire.empty())
        run(module.on_acquire,module_id,{0,result});
    return result;
}

Id Campaign::owned(Id owner,const std::string& tag) const {
    if(tag.empty())return 0;
    const auto query=folded(tag);
    auto check=[&](Id who)->Id {
        if(auto* h=get(who))for(auto id:h->inventory)
            if(auto item=get(id);item && item->owner==who && folded(item->tag)==query)return id;
        return 0;
    };
    if(auto id=check(owner))return id;
    if(party_member(owner))for(auto member:story.party) {
        if(member==owner)continue;
        if(auto id=check(member))return id;
    }
    return 0;
}

void Campaign::transfer(Id item,Id new_owner) {
    auto* e=get(item);
    auto* dest=get(new_owner);
    if(!e || e->kind!=ObjectKind::Item || !container(dest) || e->owner==new_owner)return;
    const Id old=e->owner;
    const bool was_party=party_member(old), now_party=party_member(new_owner);
    if(was_party && !now_party && (e->plot || e->item.plot))return;
    if(auto owner=get(old))unlink(*owner,item);
    e->owner=new_owner;
    e->pose=dest->pose;
    e->equipped=0;
    if(now_party && e->item.base_item==57) {
        award(entities.at(player),e->item.stack);
        e->removed=true;
    } else dest->inventory.push_back(item);
    ++model_revision;
    if(began) {
        if(auto source=get(old))run(source->on_disturbed,old,{new_owner,item,1});
        run(dest->on_disturbed,new_owner,{old,item,0});
    }
    if(now_party&&!was_party&&!e->removed)item=stack_inventory(*this,*e);
    if(began && !was_party && now_party)run(module.on_acquire,module_id,{old,item});
    if(began && was_party && !now_party)run(module.on_unacquire,module_id,{old,item});
}

void Campaign::equip(Id owner,Id item,std::uint32_t slot) {
    auto* e=get(item);
    auto* h=get(owner);
    if(!h || !e || e->kind!=ObjectKind::Item || h->kind!=ObjectKind::Creature)return;
    if(slot==0) {
        if(e->owner==owner && e->equipped) {e->equipped=0;++model_revision;}
        return;
    }
    const auto& b=gear.base(e->item.base_item);
    if((slot&(slot-1u)) || !(b.mask&slot) || !gear.allowed(*h,*e))return;
    if(owner!=e->owner) {
        if(!party_member(owner) || !party_member(e->owner))return;
    }
    // Never mix melee and ranged weapons or equip a sidearm with a two-hander.
    if(slot==left_hand) {
        const Entity* main=nullptr;
        for(auto id:h->inventory) {
            auto* held=get(id);
            if(held && held->equipped==right_hand && id!=item)main=held;
        }
        if(!main || two_handed(gear.base(main->item.base_item)) ||
           b.ranged!=gear.base(main->item.base_item).ranged)return;
    }
    if(owner!=e->owner)transfer(item,owner);
    for(auto id:h->inventory) {
        auto* held=get(id);
        if(!held || !held->equipped || held==e)continue;
        if(held->equipped==slot || (weapon_slot(slot) && weapon_slot(held->equipped) &&
            (two_handed(b) || gear.base(held->item.base_item).ranged!=b.ranged)))held->equipped=0;
    }
    e->equipped=slot;
    ++model_revision;
}

void Campaign::remove(Id id) {
    if(id<=module_id)return;
    auto* e=get(id);
    if(!e)return;
    const Id owner=e->owner;
    if(auto* parent=get(owner))unlink(*parent,id);
    e->removed=true;
    e->equipped=0;
    e->active=false;
    if(loot==id)loot=0;
    if(focus==id)focus=0;
    if(leader==id)leader=player;
    auto& party=story.party;
    party.erase(std::remove(party.begin(),party.end(),id),party.end());
    for(auto it=story.available.begin();it!=story.available.end();) {
        if(it->second==id)it=story.available.erase(it);else ++it;
    }
    auto remaining=std::move(e->inventory);
    for(auto child:remaining)if(auto* held=get(child)) {
        if(held->plot || held->item.plot)transfer(child,player);
        else remove(child);
    }
    ++model_revision;
}

int price(const Entity& store,const Entity& item,bool buying,int bonus) {
    if(store.kind!=ObjectKind::Store || store.removed || item.kind!=ObjectKind::Item ||
       item.removed || item.item.stack<1 || item.item.base_item==57 ||
       !(store.buy_sell&(buying?1:2)))return -1;
    if(!buying && (item.plot || item.item.plot || item.equipped || item.infinite || item.non_equippable))
        return -1;
    // UTM MarkUp/MarkDown are percentages of the final UTI Cost. AddCost
    // is an input to the toolset price calculation already included in Cost.
    auto factor=std::clamp<std::int64_t>(std::int64_t(buying?store.mark_up:store.mark_down)+bonus,0,10000);
    if(item.item.cost<=0 || !factor)return -1;
    return static_cast<int>(std::clamp<std::int64_t>(factor*item.item.cost/100,1,2147483647));
}
bool trade(Campaign& game,Id store_id,Id item_id,bool buying,int bonus) {
    auto store=game.get(store_id),stock=game.get(item_id),buyer=game.get(Campaign::player);
    if(!store || !stock || !buyer || (buying?stock->owner!=store_id:!game.party_member(stock->owner)))
        return false;
    const int quote=price(*store,*stock,buying,bonus);
    if(quote<0 || (buying?buyer->credits<quote:buyer->credits>2147483647-quote))return false;
    Id sold=item_id;
    if(stock->infinite || stock->item.stack>1) {
        // Copy the instance rather than the template. Items in a shop may
        // have come from another module and retain upgrades and charges.
        Entity one=*stock;
        one.item.stack=1;
        one.infinite=false;
        const Id id=game.add(ObjectSpawn{});
        auto created=game.get(id);
        if(!created)return false;
        one.id=id;
        *created=std::move(one);
        sold=id;
        if(!stock->infinite)--stock->item.stack;
    }
    buyer->credits+=buying?-quote:quote;
    game.transfer(sold,buying?Campaign::player:store_id);
    return true;
}

namespace {
const ItemProperty* cast_property(const Entity& e) {
    if(e.removed || e.kind!=ObjectKind::Item || e.item.stack<=0)return nullptr;
    for(const auto& p:e.item.properties) {
        if(p.property!=10 || !applies(e.item,p) || p.subtype<0)continue;
        // K1 UTI cost table 3. 1 = single use, 6 = one charge, 13 = unlimited.
        if(p.table==3 && (p.value==1 || (p.value==6 && e.item.charges>0) || p.value==13))return &p;
    }
    return nullptr;
}
bool deploy(Campaign& game,Entity& actor,Entity& kit) {
    if(kit.item.stack<1 || kit.kind!=ObjectKind::Item || kit.plot || kit.item.plot)return false;
    auto prop=std::find_if(kit.item.properties.begin(),kit.item.properties.end(),
                           [](const auto& p){return p.property==46;});
    if(prop==kit.item.properties.end() || prop->subtype<0)return false;
    auto traps=game.db->table("traps");
    int type=prop->subtype;
    if(static_cast<std::size_t>(type)>=traps.rows() || folded(traps.get(type,"resref"))!=kit.item.resref)
        return false;
    auto ref=std::to_string(type+1);
    ref.insert(0,3-std::min<std::size_t>(3,ref.size()),'0');
    ref="g_t_trap"+ref;
    if(!game.module.has(ref,2032,game.db.get()))return false;
    auto trap=game.module.spawn(ObjectKind::Trigger,ref,game.db.get());
    if(!trap.trap || trap.trap_type!=type)return false;
    auto equipment=game.gear.stats(game,actor);
    auto effects=game.magic.stats(actor.id);
    const int skill=actor.skills[1]+equipment.skills[1]+effects.skills[1];
    if(skill<=0)return false;
    int intelligence=actor.abilities[Int]+equipment.abilities[Int]+effects.abilities[Int];
    int score=skill+ability_mod(static_cast<Byte>(std::clamp(intelligence,0,255)));
    const int roll=actor.target?std::uniform_int_distribution<int>(1,20)(game.rng):20;
    if(roll+score<traps.integer(type,"setdc",255))return false;
    trap.pose=actor.pose;
    trap.faction=actor.faction;
    trap.name_ref=static_cast<std::uint32_t>(traps.integer(type,"trapname"));
    for(int i=0;i<8;++i) {
        const float angle=i*.7853981634f;
        trap.polygon.push_back({trap.pose.x+1.2f*std::cos(angle),trap.pose.y+1.2f*std::sin(angle),trap.pose.z});
    }
    const Id placed=game.add(std::move(trap));
    auto& e=game.entities.at(placed);
    e.last_user=actor.id;
    e.trap_known=true;
    e.spawned=true;
    if(!kit.infinite && --kit.item.stack<=0)game.remove(kit.id);
    return true;
}
}
int item_power(const Entity& item) {
    auto p=cast_property(item);
    return p?p->subtype:-1;
}
bool hostile_item(const Entity& item) {
    const int spell=item_power(item);
    return (spell>=87 && spell<=95) || (spell>=116 && spell<=125);
}
bool use_item(Campaign& game,Id user_id,Id item_id,Id target_id) {
    auto user=game.get(user_id),item=game.get(item_id);
    if(!user || !item || user->kind!=ObjectKind::Creature || user->dying ||
       game.magic.stats(user_id).disabled)return false;
    if(item->owner!=user_id && !(game.party_member(item->owner) && game.party_member(user_id)))return false;
    if(item->item.base_item==58)return deploy(game,*user,*item);
    auto property=cast_property(*item);
    if(!property)return false;
    const int kind=property->value,spell=property->subtype;
    if(kind!=1 && (!item->equipped || item->owner!=user_id))return false;
    if(!target_id)target_id=user_id;
    auto target=game.get(target_id);
    if(!target || target->dying || (hostile_item(*item) && target_id==user_id))return false;
    if(hostile_item(*item)) {
        auto spells=game.db->table("spells");
        auto ranges=game.db->table("ranges");
        auto range=folded(spells.get(spell,"range"));
        auto limit=ranges.integer(range=="l"?4:range=="m"?3:2,"primaryrange",10);
        if(std::hypot(target->pose.x-user->pose.x,target->pose.y-user->pose.y)>limit ||
           (game.line_of_sight && !game.line_of_sight(user->pose,target->pose)))return false;
    }
    if((spell==84 || spell==127 || spell==128) && target->race!=5)return false;
    if(spell>=64 && spell<=67 && target->race==5)return false;
    if(!game.magic.cast(game,user_id,target_id,spell,true,0,0,item_id))return false;
    item=game.get(item_id);
    if(!item || item->infinite || kind==13)return true;
    if(kind==6 && --item->item.charges>0)return true;
    if(--item->item.stack<=0)game.remove(item_id);
    return true;
}
} // namespace k1
