// SPDX-License-Identifier: GPL-3.0-or-later
#include "upgrade.hpp"
#include "archive.hpp"
#include "campaign.hpp"
#include <algorithm>

namespace k1 {
namespace {
using Id=ncs::Object;
using archive::lower;
using Mask=std::uint32_t;
Mask bit(int index) {return index>=0 && index<32?Mask(1)<<index:0;}
Mask supports(const Entity& item) {
    Mask mask=0;
    for(const auto& prop:item.item.properties)mask|=bit(prop.upgrade);
    return mask;
}
std::string display(const Campaign& g,const std::string& ref) {
    if(!g.module.has(ref,2025,g.db.get()))return {};
    auto item=g.module.item(ref,g.db.get());
    return item.name_ref==archive::absent?item.local_name:g.db->text(item.name_ref);
}
std::vector<Id> inventory(const Campaign& g) {
    std::vector<Id> result;
    for(Id id:g.story.party)if(auto owner=g.get(id))
        for(auto item:owner->inventory)if(auto e=g.get(item);e && e->kind==ObjectKind::Item &&
            e->owner==id && e->item.stack>0)result.push_back(item);
    return result;
}
Id locate(const Campaign& g,const std::string& ref) {
    for(auto id:inventory(g)) {
        auto e=g.get(id);
        if(e->item.resref!=ref || e->equipped)continue;
        // Upgrade.2da explicitly includes the plot-marked Wookiee amulet.
        // Its template (including Plot) is restored on removal. A script-
        // protected instance of a normally tradable part stays unavailable.
        if((!e->plot && !e->item.plot) ||
           (g.module.has(ref,2025,g.db.get()) && g.module.item(ref,g.db.get()).plot))return id;
    }
    return 0;
}
template<class T> const std::string& blade(const T& row,int base) {
    if(base==10)return row.short_ref;
    if(base==9)return row.double_ref;
    return row.long_ref;
}
}

bool UpgradeScreen::begin(Campaign& g,const ncs::Call& call) {
    if(open_ || call.name!="ShowUpgradeScreen")return false;
    clear();
    auto upgrade=g.db->table("upgrade"),types=g.db->table("upgradetypes"),crystals=g.db->table("upcrystals");
    if(upgrade.rows()>32 || crystals.rows()>256)return false;
    parts_.clear();
    colors_.clear();
    for(std::size_t i=0;i<upgrade.rows();++i) {
        auto ref=lower(upgrade.get(i,"template"));
        auto type=upgrade.integer(i,"upgradetype");
        if(type<0 || static_cast<std::size_t>(type)>=types.rows())return false;
        parts_.push_back({ref,display(g,ref),type});
    }
    for(std::size_t i=0;i<crystals.rows();++i) {
        auto ref=lower(crystals.get(i,"template"));
        colors_.push_back({ref,display(g,ref),lower(crystals.get(i,"shortmdlvar")),
                          lower(crystals.get(i,"longmdlvar")),lower(crystals.get(i,"doublemdlvar"))});
    }
    // The Dantooine training script passes the newly created saber explicitly.
    // A normal workbench supplies OBJECT_INVALID and lists the party's gear.
    auto e=call.args.empty()?nullptr:g.get(call.args.front().object);
    if(e && e->kind==ObjectKind::Item && g.party_member(e->owner) && supports(*e)) {
        select(*e);
        fixed_=true;
    }
    open_=true;
    refresh(g);
    return true;
}
void UpgradeScreen::select(const Entity& e) {
    target_=e.id;
    mask_=e.item.upgrades;
    initial_color_=color_=-1;
    if(e.item.base_item>=8 && e.item.base_item<=10) {
        for(std::size_t i=0;i<colors_.size();++i)
            if(blade(colors_[i],e.item.base_item)==e.item.resref) {
                initial_color_=color_=static_cast<int>(i);
                return;
            }
    }
}
void UpgradeScreen::clear() {
    title.clear();text.clear();options.clear();buttons_.clear();
    open_=fixed_=false;
    target_=0;
    initial_color_=color_=-1;
    mask_=0;
}
void UpgradeScreen::cancel(Campaign& g) {
    if(!target_ || fixed_)clear();
    else {target_=0;refresh(g);}
}
void UpgradeScreen::refresh(Campaign& g) {
    auto label=[&](int ref){return g.db->text(ref);};
    auto add=[&](std::string name,Action action,Id value=0) {
        options.push_back(std::move(name));
        buttons_.push_back({action,value});
    };
    buttons_.clear();options.clear();
    title=label(42025);
    auto e=g.get(target_);
    if(!e || !g.party_member(e->owner)) {
        if(fixed_) {clear();return;}
        target_=0;
        text=label(38084);
        for(auto id:inventory(g)) {
            auto item=g.get(id);
            if(!supports(*item))continue;
            add(item->name+(item->equipped?"  ("+label(32346)+")":""),Action::Select,id);
        }
        add(label(1582),Action::Back);
        return;
    }
    title=e->name;
    text=label(42026);
    if(color_>=0)text+="  "+colors_[color_].name;
    int filled=0;
    for(std::size_t i=0;i<parts_.size();++i)if(mask_&bit(static_cast<int>(i))) {
        text+="  "+parts_[i].name;
        if(!parts_[i].kind)++filled;
    }
    // A scripted workbench can supply an already colored starter blade.
    // Finishing the assembly must not require owning an optional crystal.
    if(fixed_ || mask_!=e->item.upgrades || color_!=initial_color_)add(label(42021),Action::Assemble);
    const auto allowed=supports(*e);
    for(std::size_t i=0;i<parts_.size();++i) {
        const auto& part=parts_[i];
        auto slot=bit(static_cast<int>(i));
        if(!(allowed&slot) || part.name.empty())continue;
        if(mask_&slot)add(label(38456)+"  "+part.name,Action::Detach,static_cast<Id>(i));
        else if((part.kind || filled<2) && ((e->item.upgrades&slot) || locate(g,part.ref)))
            add("+  "+part.name,Action::Attach,static_cast<Id>(i));
    }
    if(initial_color_>=0)for(std::size_t i=0;i<colors_.size();++i) {
        const auto& c=colors_[i];
        int index=static_cast<int>(i);
        if(index==color_ || c.name.empty() || !g.module.has(blade(c,e->item.base_item),2025,g.db.get()))continue;
        if(index==initial_color_ || locate(g,c.ref))add(label(36978)+"  "+c.name,Action::Color,static_cast<Id>(i));
    }
    add(label(1581),Action::Back);
}

bool UpgradeScreen::assemble(Campaign& g) {
    auto target=g.get(target_);
    if(!target || !g.party_member(target->owner) || target->kind!=ObjectKind::Item)return false;
    ItemTemplate next=target->item;
    std::vector<Id> consume;
    std::vector<std::string> give;
    // A color changes the whole saber template. The Yavin combinations have
    // their own property tables even for the same pair of power crystals.
    if(color_!=initial_color_) {
        if(color_<0 || initial_color_<0)return false;
        auto& new_color=colors_.at(color_);
        auto& old_color=colors_.at(initial_color_);
        auto replacement=blade(new_color,next.base_item);
        if(blade(old_color,next.base_item)!=next.resref || !g.module.has(replacement,2025,g.db.get()))return false;
        next=g.module.item(replacement,g.db.get());
        if(next.base_item!=target->item.base_item)return false;
        consume.push_back(locate(g,new_color.ref));
        give.push_back(old_color.ref);
    }
    next.upgrades=mask_;
    Mask allowed=0;
    for(auto& p:next.properties)allowed|=bit(p.upgrade);
    if(mask_&~allowed)return false;
    std::map<int,int> counts;
    for(std::size_t i=0;i<parts_.size();++i) {
        auto mask=bit(static_cast<int>(i));
        const auto& part=parts_[i];
        if((mask_&mask) && ++counts[part.kind]>(part.kind?1:2))return false;
        if(!((mask_^target->item.upgrades)&mask))continue;
        if(mask_&mask)consume.push_back(locate(g,part.ref));
        else give.push_back(part.ref);
    }
    // No changes until the entire proposed assembly can be satisfied.
    std::set<Id> used;
    for(Id id:consume)if(!id || !used.insert(id).second)return false;
    if(g.entities.size()+give.size()>65536)return false;
    for(const auto& ref:give)if(!g.module.has(ref,2025,g.db.get()))return false;
    for(Id id:consume)if(--g.entities.at(id).item.stack<=0)g.remove(id);
    auto& item=*target;
    item.item=std::move(next);
    item.resref=item.item.resref;
    item.tag=item.item.tag;
    item.name_ref=item.item.name_ref;
    item.local_name=item.item.local_name;
    item.name=item.name_ref==archive::absent?item.local_name:g.db->text(item.name_ref);
    auto owner=g.get(item.owner);
    if(item.equipped && owner && !g.gear.allowed(g,*owner,item))g.equip(owner->id,item.id,0);
    ++g.model_revision;
    for(auto& ref:give)g.add_item(Campaign::player,ref,1);
    return true;
}
bool UpgradeScreen::choose(Campaign& g,std::size_t index) {
    if(!active() || index>=buttons_.size())return false;
    const auto [action,value]=buttons_[index];
    switch(action) {
    case Action::Select:
        if(auto e=g.get(value);e && g.party_member(e->owner))select(*e);
        else return false;
        break;
    case Action::Attach:mask_|=bit(static_cast<int>(value));break;
    case Action::Detach:mask_&=~bit(static_cast<int>(value));break;
    case Action::Color:color_=static_cast<int>(value);break;
    case Action::Assemble:
        if(!assemble(g))return false;
        cancel(g);
        return true;
    case Action::Back:cancel(g);return true;
    }
    refresh(g);
    return true;
}
} // namespace k1
