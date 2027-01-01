// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui.hpp"
#include "archive.hpp"
#include "campaign.hpp"
#include "texture.hpp"
#include <algorithm>
#include <cmath>
#include <sstream>

namespace k1 {
namespace {
using archive::Gff;
using archive::U32;
using archive::absent;
using archive::lower;
std::array<float,3> tint(const Gff& g,U32 row) {
    if(!g.has(row,"COLOR"))return {{1,1,1}};
    auto v=g.vector(row,"COLOR",false);
    return {{v[0],v[1],v[2]}};
}
GuiBorder border(const Gff& g,U32 row) {
    if(row==absent)return {};
    return {g.ref(row,"CORNER",false),g.ref(row,"EDGE",false),g.ref(row,"FILL",false),
            g.integer(row,"FILLSTYLE"),g.integer(row,"DIMENSION"),g.integer(row,"INNEROFFSET"),
            tint(g,row),g.integer(row,"PULSING")!=0};
}
GuiControl control(const Resources& db,const Gff& g,U32 row,int depth=0) {
    archive::ensure(depth<4,"Invalid nested GUI control");
    GuiControl c;
    c.type=g.integer(row,"CONTROLTYPE");
    c.id=g.integer(row,"ID",-1);
    c.tag=g.text(row,"TAG",false);
    c.parent=g.text(row,"Obj_Parent",false);
    c.parent_id=g.integer(row,"Obj_ParentID",-1);
    c.layer=g.integer(row,"Obj_Layer");
    c.color=tint(g,row);
    auto bounds=g.child("EXTENT",row);
    if(bounds!=absent)c.rect={float(g.integer(bounds,"LEFT")),float(g.integer(bounds,"TOP")),
                              float(g.integer(bounds,"WIDTH")),float(g.integer(bounds,"HEIGHT"))};
    c.border=border(g,g.child("BORDER",row));
    c.highlight=border(g,g.child("HILIGHT",row));
    c.selected=border(g,g.child("SELECTED",row));
    c.highlight_selected=border(g,g.child("HILIGHTSELECTED",row));
    c.progress=border(g,g.child("PROGRESS",row));
    if(auto t=g.child("TEXT",row);t!=absent) {
        c.text_color=tint(g,t);
        c.font=g.ref(t,"FONT",false);
        c.alignment=g.integer(t,"ALIGNMENT");
        c.pulse=g.integer(t,"PULSING")!=0;
        auto ref=g.field(t,"STRREF",4,absent);
        c.text=ref==absent?g.text(t,"TEXT",false):db.text(ref);
    }
    if(auto r=g.child("MOVETO",row);r!=absent)
        c.move={{g.integer(r,"LEFT",-1),g.integer(r,"RIGHT",-1),g.integer(r,"UP",-1),g.integer(r,"DOWN",-1)}};
    for(auto sub:{"PROTOITEM","SCROLLBAR"})
        if(auto r=g.child(sub,row);r!=absent)c.children.push_back(control(db,g,r,depth+1));
    if(auto r=g.child("THUMB",row);r!=absent)c.thumb=g.ref(r,"IMAGE",false);
    if(auto r=g.child("DIR",row);r!=absent)c.direction=g.ref(r,"IMAGE",false);
    c.value=g.integer(row,"CURVALUE");
    c.maximum=g.integer(row,"MAXVALUE");
    c.padding=g.integer(row,"PADDING");
    c.loop=g.integer(row,"LOOPING")!=0;
    c.checked=g.integer(row,"ISSELECTED")!=0;
    c.from_left=g.integer(row,"STARTFROMLEFT")!=0;
    return c;
}
std::string indexed(std::string prefix,int index) {
    if(index<1 || index>999)return {};
    auto suffix=std::to_string(index);
    suffix.insert(0,3-suffix.size(),'0');
    return lower(prefix)+"_"+suffix;
}
bool allowed(const Campaign& g) {
    if(g.module.unescapable || g.busy() || g.restricted || g.now<g.input_after || g.minigame_command)
        return false;
    for(auto id:g.story.party)if(auto e=g.get(id);e && e->target)return false;
    for(auto& [id,e]:g.entities)if(!e.removed && e.active && !e.dying && e.target && g.party_member(e.target))
        return false;
    return true;
}
}

GuiLayout::GuiLayout(const Resources& db,std::string resref) {
    auto data=db.read(std::move(resref),2047);
    Gff g(archive::view(data),"GUI V3.2");
    root=control(db,g,0);
    for(auto row:g.list("CONTROLS",true))controls.push_back(control(db,g,row));
}
const GuiControl* GuiLayout::find(std::string tag) const {
    auto key=lower(tag);
    for(auto& c:controls)if(lower(c.tag)==key)return &c;
    return nullptr;
}
const GuiControl* GuiLayout::find(int id) const {
    if(id<0)return nullptr;
    for(auto& c:controls)if(c.id==id)return &c;
    return nullptr;
}
GuiRect GuiLayout::fit(const GuiControl& c,float width,float height) const {
    if(width<=0 || height<=0 || root.rect.width<=0 || root.rect.height<=0)return {};
    // Control rectangles are already absolute within the GUI, including
    // controls belonging to a parent button. Avoid translating them twice.
    auto scale=std::min(width/root.rect.width,height/root.rect.height);
    return {(width-root.rect.width*scale)*.5f+(c.rect.left-root.rect.left)*scale,
            (height-root.rect.height*scale)*.5f+(c.rect.top-root.rect.top)*scale,
            c.rect.width*scale,c.rect.height*scale};
}

GuiIcons::GuiIcons(const Resources& db):items_(db.table("baseitems")),portraits_(db.table("portraits")) {
    if(db.has("maininterface",2047)){
        const GuiLayout hud(db,"maininterface");
        if(auto frame=hud.find("LBL_INDICATE"))target_=frame->border.fill;
        auto first=hud.find("PB_VIT1"),last=hud.find("PB_VIT3");
        if(first&&last)for(std::size_t i=0;i<slots_.size();++i){
            auto part=[&](const char* tag,bool progress=false){
                HudImage image;
                if(auto source=hud.find(tag+std::to_string(i+1))){
                    image.rect=source->rect;
                    image.rect.left-=first->rect.left;
                    image.rect.top-=last->rect.top;
                    image.texture=(progress?source->progress:source->border).fill;
                }
                return image;
            };
            slots_[i]={part("LBL_BACK"),part("LBL_CHAR"),part("PB_VIT"),part("PB_VIT",true),
                       part("PB_FORCE"),part("PB_FORCE",true),part("LBL_LEVELUP"),
                       part("LBL_DEBILATATED"),part("LBL_DISABLE"),part("LBL_CMBTEFCTINC"),
                       part("LBL_CMBTEFCTRED")};
            // Keep the face identifiable even while level-up is available.
            auto& badge=slots_[i].level.rect;
            badge.width*=.42f;badge.height*=.42f;
        }
    }
    if(!db.has("itempropdef",2017) || !db.has("iprp_costtable",2017))return;
    // CostValue and Subtype are table indices, not the numeric bonuses.
    // Cache the localized names once rather than re-reading a 2DA per frame.
    auto labels=[&](std::string key) {
        std::vector<std::string> names;
        key=lower(key);
        if(key.empty() || !db.has(key,2017))return names;
        const auto rows=db.table(key);
        if(!rows.has("name"))return names;
        for(std::size_t i=0;i<rows.rows();++i) {
            int ref=rows.integer(i,"name",-1);
            names.push_back(ref>0?db.text(ref):std::string{});
        }
        return names;
    };
    auto props=db.table("itempropdef"),costs=db.table("iprp_costtable");
    for(std::size_t i=0;i<props.rows();++i) {
        const auto ref=props.integer(i,"name",-1);
        property_names_.push_back(ref>0?db.text(ref):std::string{});
        types_[static_cast<int>(i)]=labels(props.get(i,"subtyperesref"));
    }
    for(std::size_t i=1;i<costs.rows();++i)
        costs_[static_cast<int>(i)]=labels(costs.get(i,"name"));
}
std::string GuiIcons::item(TextureSource& gui,const Entity& e) const {
    const auto& it=e.item;
    if(e.kind!=ObjectKind::Item || it.base_item<0 || static_cast<std::size_t>(it.base_item)>=items_.rows())
        return {};
    auto prefix="i"+items_.get(it.base_item,"itemclass");
    for(int variation:{it.model_variation,it.texture_variation,1}) {
        auto ref=indexed(prefix,variation);
        if(!ref.empty() && gui.has(ref))return ref;
    }
    auto standard=lower(items_.get(it.base_item,"defaulticon"));
    return !standard.empty() && gui.has(standard)?standard:std::string{};
}
std::string GuiIcons::portrait(TextureSource& gui,const Entity& e) const {
    if(e.kind!=ObjectKind::Creature)return {};
    auto row=static_cast<std::size_t>(e.portrait);
    // A character imported without a portrait ID can still carry a valid
    // player head in the small, medium or large appearance column.
    if(row>=portraits_.rows()||portraits_.get(row,"baseresref").empty()){
        if(e.appearance<=0)return {};
        for(row=0;row<portraits_.rows();++row){
            if(portraits_.integer(row,"forpc",0)!=1)continue;
            if(e.appearance==portraits_.integer(row,"appearance_s")||
               e.appearance==portraits_.integer(row,"appearance_l")||
               e.appearance==portraits_.integer(row,"appearancenumber"))break;
        }
        if(row==portraits_.rows())return {};
    }
    auto variation=e.alignment<10?"baseresrefvvve":e.alignment<20?"baseresrefvve":
                   e.alignment<30?"baseresrefve":e.alignment<40?"baseresrefe":"baseresref";
    for(auto key:{variation,"baseresref"}) {
        auto ref=lower(portraits_.get(row,key));
        if(!ref.empty() && gui.has(ref))return ref;
    }
    return {};
}

std::vector<HudImage> GuiIcons::party(TextureSource& gui,const Campaign& game) const {
    std::vector<HudImage> out;
    if(slots_.front().back.texture.empty())return out;
    out.reserve(10*slots_.size());
    std::size_t index=0;
    auto show=[&](Id id){
        auto actor=game.get(id);
        if(!actor||actor->removed||!actor->active||index>=slots_.size())return;
        auto portraitRef=portrait(gui,*actor);
        if(portraitRef.empty())return;
        const auto& slot=slots_[index++];
        auto draw=[&](const HudImage& image,float fill=1.f){
            if(fill<=0||image.texture.empty())return;
            out.push_back(image);out.back().fill=std::min(fill,1.f);
        };
        draw(slot.back);
        auto face=slot.face;
        face.texture=std::move(portraitRef);
        face.opacity=actor->dying?.45f:1.f;
        draw(face);
        draw(slot.hp);draw(slot.life,float(actor->hp)/std::max(1,actor->max_hp));
        draw(slot.fp);
        if(actor->max_force>0)draw(slot.force,float(actor->force)/actor->max_force);
        if(actor->dying||actor->hp<=0){draw(slot.down);return;}
        const auto fx=game.magic.stats(id);
        if(fx.disabled){draw(slot.disabled);return;}
        if(fx.armor>0||fx.attack>0||fx.attacks>0||fx.damage>0||fx.speed>1)draw(slot.bonus);
        if(fx.poisoned||fx.rooted||fx.armor<0||fx.attack<0||fx.damage<0||fx.speed<1)draw(slot.penalty);
        int goal=game.growth.next_xp(*actor);
        if(goal>=0&&actor->xp>=goal)draw(slot.level);
    };
    show(game.leader);
    for(auto id:game.story.party)if(id!=game.leader)show(id);
    return out;
}

std::string GuiIcons::describe(const Campaign& game,const Entity& owner,const Entity& e) const {
    if(e.kind!=ObjectKind::Item)return {};
    const auto& item=e.item;
    const auto& base=game.gear.base(item.base_item);
    auto lookup=[](const auto& table,int id,int index)->std::string {
        auto names=table.find(id);
        if(names==table.end() || index<0 || static_cast<std::size_t>(index)>=names->second.size())return {};
        return names->second[index];
    };
    auto active=[&](const ItemProperty& p) {
        return p.upgrade<0 || (p.upgrade<32 && (item.upgrades&(1u<<p.upgrade)));
    };
    std::string header,stats;
    auto add=[](std::string& line,std::string field) {
        if(field.empty())return;
        if(!line.empty())line+="   /   ";
        line+=field;
    };
    if(base.mask && !game.gear.allowed(game,owner,e)) {
        add(header,owner.name+" cannot equip");
        if(e.non_equippable)add(header,"Locked");
        else if(base.race==2 && owner.race!=5)add(header,"Droids only");
        else if(base.race==1 && owner.race==5)add(header,"Organic only");
        else {
            auto feats=game.gear.stats(game,owner).feats;
            feats.insert(feats.end(),owner.feats.begin(),owner.feats.end());
            for(auto id:base.required)if(std::find(feats.begin(),feats.end(),id)==feats.end())
                add(header,lookup(types_,57,id));
        }
    }
    if(base.dice && base.die) {
        int critical=base.critical;
        for(auto& p:item.properties)if(p.property==28 && active(p))critical=std::max(1,2*critical-21);
        add(header,std::to_string(base.dice)+"d"+std::to_string(base.die)+" damage");
        add(header,"Critical "+std::to_string(critical)+(critical<20?"-20":"")+" x"+std::to_string(base.multiplier));
        if(base.ranged)add(header,std::to_string(static_cast<int>(base.range))+" m");
    }
    if(base.armor)add(header,"Defense "+std::to_string(base.armor));
    if(base.dex_cap>=0)add(header,"Max DEX +"+std::to_string(base.dex_cap));
    if(item.charges>0)add(header,std::to_string(item.charges)+" charges");
    if(item.plot || e.plot)add(header,"Quest item");
    for(const auto& p:item.properties) {
        const auto id=p.property;
        if(!active(p) || id<0 || static_cast<std::size_t>(id)>=property_names_.size())continue;
        std::string label=property_names_[id],type=lookup(types_,id,p.subtype);
        if(id==10 || id==46 || id==59 || label.empty())continue;
        auto value=lookup(costs_,p.table,p.value);
        if((id==0 || id==19 || id==36 || id==21 || id==27 || id==34) && !type.empty()) {
            label=std::move(type);
            type.clear();
            if(id==27 || id==34)label+=" saves";
        }
        if(!type.empty())label+=" "+type;
        if(!value.empty())label+=" "+value;
        add(stats,std::move(label));
    }
    auto text=game.db->text(item.identified_ref);
    if(text.empty())text=game.db->text(item.description_ref);
    if(!stats.empty())header+=(header.empty()?"":"\n")+stats;
    if(!text.empty())header+=(header.empty()?"":"\n\n")+game.expand(text);
    return header;
}

bool Credits::begin(const Resources& db,const ncs::Call& call) {
    if(call.name!="StartCreditSequence")return false;
    transparent=!call.args.empty() && call.args.front().i!=0;
    lines_.clear();
    offset_=0;
    const auto table=db.table("credits");
    float y=1;
    for(std::size_t i=0;i<table.rows();++i) {
        std::istringstream block(db.text(table.integer(i,"name")));
        std::string row;
        bool heading=true;
        while(std::getline(block,row)) {
            if(!row.empty() && row.back()=='\r')row.pop_back();
            if(row.empty()) {
                y+=.023f;
                heading=true;
            } else {
                lines_.push_back({row,y,heading});
                y+=heading?.052f:.041f;
                heading=false;
            }
        }
        y+=.045f;
    }
    running_=!lines_.empty();
    return running_;
}
void Credits::tick(float seconds) {
    if(!running_ || !std::isfinite(seconds) || seconds<=0)return;
    // The PC credits cue lasts 376.869 s. Scale the scroll distance to the
    // localized list so that all names pass before the music ends.
    constexpr float duration=376.869f;
    float distance=lines_.back().y+.1f;
    offset_+=seconds*(distance/duration);
    if(offset_>=distance)running_=false;
}
std::vector<CreditLine> Credits::visible() const {
    std::vector<CreditLine> result;
    if(!running_)return result;
    for(auto& line:lines_) {
        if(line.y-offset_>1.05f)break;
        if(line.y-offset_>=-.06f)result.push_back({line.text,line.y-offset_,line.heading});
    }
    return result;
}

bool ReturnToBase::begin(Campaign& game) {
    open_=false;
    title=game.db->text(38550);
    text.clear();
    options.clear();
    area_=game.code;
    if(!allowed(game) || !game.module.has("k_sup_guiopen",2010,game.db.get()) ||
       !game.module.has("k_sup_gohawk",2010,game.db.get()))return false;
    game.can_return=false;
    game.run("k_sup_guiopen",game.main_pc(),{game.main_pc()});
    if(game.return_string>0)title=game.db->text(game.return_string);
    if(!game.can_return || game.return_query<=0)return false;
    text=game.expand(game.db->text(game.return_query));
    options={title,game.db->text(1581)};
    open_=true;
    return true;
}
void ReturnToBase::cancel(Campaign&) {
    open_=false;
    options.clear();
}
bool ReturnToBase::choose(Campaign& game,std::size_t index) {
    if(!open_ || index>=options.size())return false;
    cancel(game);
    if(index==1)return true;
    if(!allowed(game) || !game.can_return || game.code!=area_)return false;
    // This script owns the saved waypoint, party healing, ambush checks and
    // destination. A direct jump would skip its plot and transit validation.
    game.run("k_sup_gohawk",game.main_pc(),{game.main_pc()});
    return true;
}

bool Tutorial::begin(Campaign& game,const ncs::Call& call) {
    if(active() || call.name!="ShowTutorialWindow" || call.args.empty())return false;
    int id=call.args.front().i;
    if(id<0 || id>2 || game.tutorials.count(id))return false;
    pages_.clear();
    page_=0;
    // NWScript's three TUTORIAL_WINDOW_* IDs are distinct from table row
    // numbers. Adapt the two PC-only keyboard/mouse messages for the pad.
    if(id==0) {
        title="Swoop racing";
        pages_.push_back("Press A when the race starts. Steer with the left stick. Press A again when the shift indicator lights up.");
        pages_.push_back("Ride over acceleration pads to build speed. Steer around obstacles to keep your time down.");
    } else if(id==1) {
        title="Rapid transit";
        auto data=game.db->table("tutorial");
        for(std::size_t row=0;row<data.rows();++row)if(lower(data.get(row,"label"))=="return_to_base") {
            for(int i=0;i<3;++i) {
                auto ref=data.integer(row,"message"+std::to_string(i));
                if(ref>=0)pages_.push_back(game.expand(game.db->text(ref)));
            }
            break;
        }
        if(pages_.empty())return false;
        pages_[0]="Press the left stick to open the map. "+pages_[0];
    } else {
        title="Exploration";
        pages_.push_back("Move with the left stick and look around with the right stick. Use LB and RB to switch targets. Press A to interact, or X to use Security.");
        pages_.push_back("Press Y for inventory and equipment. Press the left stick for the map or the right stick for abilities.");
        pages_.push_back("D-pad up opens the party screen. Press X there to level up. D-pad down opens the journal. Press left or right to take control of another party member.");
    }
    game.tutorials.insert(id);
    refresh(game);
    return true;
}
void Tutorial::refresh(const Campaign& game) {
    text=pages_.at(page_);
    options={game.db->text(page_+1==pages_.size()?1580:38623)};
}
bool Tutorial::choose(Campaign& game,std::size_t index) {
    if(!active() || index)return false;
    ++page_;
    if(active())refresh(game);
    else cancel(game);
    return true;
}
void Tutorial::cancel(Campaign&) {
    pages_.clear();
    options.clear();
    page_=0;
}
} // namespace k1
