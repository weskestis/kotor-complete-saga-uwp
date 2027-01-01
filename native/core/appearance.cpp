// SPDX-License-Identifier: GPL-3.0-or-later
#include "appearance.hpp"
#include "animation.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <stdexcept>

namespace k1 {
namespace {
bool row(const TwoDA& t,int i) {
    return i>=0 && static_cast<std::size_t>(i)<t.rows();
}
std::string field(const TwoDA& table,int index,const std::string& column) {
    if(!row(table,index))return {};
    auto out=table.get(index,column);
    if(out=="****")return {};
    for(auto& c:out)if(c>='A' && c<='Z')c=static_cast<char>(c+'a'-'A');
    return out;
}
std::string padded(int value,std::size_t digits) {
    auto n=std::to_string(std::max(value,1));
    if(n.size()<digits)n.insert(0,digits-n.size(),'0');
    return n;
}
}

Appearance::Appearance(const Resources& db)
    :db_(db),actors_(db.table("appearance")),heads_(db.table("heads")),
     portraits_(db.table("portraits")),doors_(db.table("genericdoors")),
     tile_doors_(db.table("doortypes")),props_(db.table("placeables")),
     items_(db.table("baseitems")),textures_(db) {}

int Appearance::portraits(int gender) const {
    int count=0;
    for(std::size_t i=0;i<portraits_.rows();++i)
        if(portraits_.integer(i,"forpc",0)==1 && portraits_.integer(i,"sex")==gender)++count;
    return count;
}

int Appearance::player(int class_id,int gender,int face_index) const {
    // Reconstruction 0815 / 006DC670..006DCB84. Cycle the same ForPC rows
    // that the class chooser samples at random. Preserve their file order.
    const int total=portraits(gender);
    if(!total) throw std::runtime_error("No player portraits for this character");
    int index=(face_index%total+total)%total;
    const char* column=class_id==0?"appearance_l":class_id==2?"appearance_s":"appearancenumber";
    for(std::size_t i=0;i<portraits_.rows();++i) {
        if(portraits_.integer(i,"forpc",0)!=1 || portraits_.integer(i,"sex")!=gender)continue;
        if(index--!=0)continue;
        const auto a=portraits_.integer(i,column);
        if(row(actors_,a))return a;
        break;
    }
    throw std::runtime_error("Player portrait has no valid appearance");
}

bool Appearance::exists(const std::string& ref) const {
    return !ref.empty() && db_.has(ref,2002) && db_.has(ref,3008);
}

std::string Appearance::weapon(int type,int variation) const {
    if(!row(items_,type))return {};
    auto ref=field(items_,type,"itemclass")+"_"+padded(variation,3);
    if(exists(ref))return ref;
    auto fallback=field(items_,type,"defaultmodel");
    return exists(fallback)?fallback:std::string{};
}
std::string Appearance::skin(const std::string& root,int variation) const {
    if(root.empty())return {};
    auto ref=root+padded(variation,2);
    if(textures_.has(ref))return ref;
    if(variation>1 && textures_.has(root+"01"))return root+"01";
    if(textures_.has(root))return root;
    return {};
}

ModelSpec Appearance::model(const Campaign& game,const Entity& e) const {
    ModelSpec spec;
    int id=e.appearance;
    if(e.kind==ObjectKind::Trigger&&((e.trap&&e.trap_known)||
       (e.anim_time>0&&trap_motion::spent(e.animation)))){
        auto traps=db_.table("traps");
        if(row(traps,e.trap_type))spec.body=field(traps,e.trap_type,"model");
        if(!spec.body.empty()&&!exists(spec.body))spec.body.clear();
    } else if(e.kind==ObjectKind::Door) {
        if(id && row(tile_doors_,id) && tile_doors_.integer(id,"visiblemodel",1))
            spec.body=field(tile_doors_,id,"model");
        if(spec.body.empty() && row(doors_,e.generic_type) && doors_.integer(e.generic_type,"visiblemodel",1))
            spec.body=field(doors_,e.generic_type,"modelname");
    } else if(e.kind==ObjectKind::Placeable) {
        if(id)spec.body=field(props_,id,"modelname");
    } else if(e.kind==ObjectKind::Creature) {
        std::string variation="a";
        std::string mask;
        int tex=e.texture_variation;
        for(auto item_id:e.inventory) {
            auto held=game.get(item_id);
            if(!held || !held->equipped)continue;
            const auto& item=held->item;
            if(held->equipped==1 && field(items_,item.base_item,"itemclass")=="i_mask")
                mask=weapon(item.base_item,item.model_variation);
            if(held->equipped==2) {
                auto suffix=field(items_,item.base_item,"bodyvar");
                if(suffix.size()==1 && suffix[0]>='a' && suffix[0]<='j')variation=suffix;
                tex=item.texture_variation;
            }
            if(held->equipped==16)spec.rightHand=weapon(item.base_item,item.model_variation);
            if(held->equipped==32)spec.leftHand=weapon(item.base_item,item.model_variation);
            for(const auto& p:item.properties) {
                if(p.property!=59 || !row(actors_,p.subtype))continue;
                if(p.upgrade<0 || (p.upgrade<32 && (item.upgrades&(1u<<p.upgrade))))id=p.subtype;
            }
        }
        // Airlock scripts apply a disguise independently of equipment.
        // Keep the underlying loadout intact for the return transition.
        const int disguise=game.magic.disguise(e.id);
        if(row(actors_,disguise)) id=disguise;
        if(!row(actors_,id))return {};
        if(field(actors_,id,"modeltype")=="b") {
            spec.body=field(actors_,id,"model"+variation);
            if(!exists(spec.body)) {
                variation="a";
                spec.body=field(actors_,id,"modela");
            }
            if(!exists(spec.body))spec.body=field(actors_,id,"race");
            auto texture=field(actors_,id,"tex"+variation);
            if(variation=="a" && e.alignment<40) {
                const auto evil=field(actors_,id,"texaevil");
                if(!evil.empty())texture=evil;
            }
            spec.skin=skin(texture,tex);
            int head=actors_.integer(id,"normalhead");
            if(!row(heads_,head))head=actors_.integer(id,"backuphead");
            spec.head=field(heads_,head,"head");
            if(!exists(spec.head))spec.head.clear();
            if(!spec.head.empty()) {
                if(id==e.appearance) spec.mask=mask;
                const char* column=e.alignment<10?"headtexvvve":e.alignment<20?"headtexvve":
                    e.alignment<30?"headtexve":e.alignment<40?"headtexe":
                    e.alignment>80?"headtexvg":e.alignment>60?"headtexg":nullptr;
                if(column) {
                    auto face=field(heads_,head,column);
                    if(textures_.has(face))spec.face=face;
                }
            }
        } else {
            spec.body=field(actors_,id,"race");
            if(spec.body=="watersuit" || spec.body=="spacesuit01") {
                spec.rightHand.clear();spec.leftHand.clear();
            }
            const auto texture=field(actors_,id,"racetex");
            if(textures_.has(texture))spec.skin=texture;
        }
    } else if(e.kind==ObjectKind::Item && !e.owner) {
        spec.body=weapon(e.item.base_item,e.item.model_variation);
    }
    if(!exists(spec.body))return {};
    return spec;
}
} // namespace k1
