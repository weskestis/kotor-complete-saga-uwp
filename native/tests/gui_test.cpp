// SPDX-License-Identifier: GPL-3.0-or-later
#include "gui.hpp"
#include "campaign.hpp"
#include "texture.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool condition) {
    if(!condition)throw std::runtime_error("PC interface data mismatch");
}
}
void test_gui_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    if(!db->has("mainmenu",2047))return;
    std::size_t controls=0;
    for(const auto& name:db->names(2047)) {
        GuiLayout gui(*db,name);
        controls+=gui.controls.size();
        check(gui.root.type==2);
    }
    check(controls==2099);
    GuiLayout main(*db,"mainmenu"),map(*db,"map"),list(*db,"credits");
    auto load=main.find("btn_loadgame");
    check(load && load->type==6 && main.find(load->id)==load && main.find(load->move[3]));
    auto panel=map.find("LBL_Map");
    check(panel && panel->rect.width==440 && panel->rect.height==256);
    auto fitted=map.fit(*panel,1920,1080);
    check(fitted.left==453.75f && fitted.top==265.5f && fitted.width==990);
    check(list.find("LB_CREDITS") && list.find("LB_CREDITS")->children.size()==2);
    Credits credits;
    ncs::Call call;
    call.name="StartCreditSequence";
    call.args={ncs::Value::integer(1)};
    check(credits.begin(*db,call) && credits.active() && credits.transparent);
    check(credits.visible().front().text==db->text(47937));
    int count=0,elapsed=0;
    for(;elapsed<500 && credits.active();++elapsed) {
        credits.tick(1);
        for(auto& row:credits.visible()) {
            check(!row.text.empty() && row.y>=-.06f && row.y<=1.05f);
            ++count;
        }
    }
    check(count>1500 && elapsed==377 && !credits.active() && credits.visible().empty());
    auto rules=load_rules(*db);
    TextureSource gui(*db,true);
    GuiIcons icons(*db);
    if(gui.has("iw_blstrpstl_001") && db->has("g_w_blstrpstl001",2025)) {
        int total=0,found=0;
        Entity item;
        item.kind=ObjectKind::Item;
        Module m;
        for(auto& ref:db->names(2025)) {
            item.item=m.item(ref,db.get());
            ++total;
            auto image=icons.item(gui,item);
            if(!image.empty()) {++found;check(gui.has(image));}
            if(ref=="g_w_blstrpstl001")check(image=="iw_blstrpstl_001");
        }
        check(total>=550 && found>=530);
        Entity actor;
        actor.portrait=14;
        check(icons.portrait(gui,actor)=="po_pcarth");
    }
    if(!std::filesystem::exists(root/"modules"/"tar_m02ab.rim"))return;
    auto start=rules.choices[2];
    auto hero=new_character(rules,start.profession,rules.classes[start.profession].recommended);
    if(gui.has("lbl_miport")&&db->has("maininterface",2047)){
        Campaign team(db,{},hero,start,"Test",93);
        auto& leader=team.entities.at(team.leader);
        check(icons.portrait(gui,leader)=="po_pfha1");
        leader.alignment=5;
        check(icons.portrait(gui,leader)=="po_pfha1d");
        leader.hp=5;leader.max_hp=10;leader.max_force=40;leader.force=10;
        leader.xp=team.growth.next_xp(leader);
        auto pilot=team.add({}),droid=team.add({});
        team.entities.at(pilot).portrait=14;
        team.entities.at(pilot).hp=6;
        team.entities.at(droid).portrait=13;
        team.entities.at(droid).alignment=0;
        team.entities.at(droid).dying=true;
        team.story.party={team.player,pilot,droid};
        auto images=icons.party(gui,team);
        auto find=[&](const std::string& key)->HudImage{
            for(auto& image:images)if(image.texture==key)return image;
            throw std::runtime_error("Missing party HUD texture "+key);
        };
        check(icons.target_frame()=="lbl_miindic01f" && find("po_pfha1d").rect.width==58 &&
              find("po_pcarth").rect.width==32 && find("po_pt3m3").opacity<1 &&
              find("lbl_health").fill==.5f && find("lbl_force").fill==.25f &&
              find("lbl_levelup").rect.width<30 && find("lbl_midebil").rect.width==32);
        for(const auto& image:images){
            const auto& r=image.rect;
            check(gui.has(image.texture)&&r.left>=0&&r.top>=0&&r.left+r.width<=122&&r.top+r.height<=136);
        }
        team.leader=pilot;
        images=icons.party(gui,team);
        check(find("po_pcarth").rect.width==58&&find("po_pfha1d").rect.width==32);
    }
    Campaign g(db,load_module(root,"tar_m02ab",db.get()),hero,start,"Test",93);
    g.code="tar_m02ab";
    g.story.numbers["k_current_planet"]=10;
    auto& pc=g.entities.at(Campaign::player);
    Entity sample;
    sample.kind=ObjectKind::Item;
    for(auto& ref:db->names(2025)) {
        sample.item=g.module.item(ref,db.get());
        auto detail=icons.describe(g,pc,sample);
        if(ref=="g_i_frarmbnds01")check(detail.find("5 charges")!=std::string::npos);
        if(ref=="g_w_lghtsbr01") {
            check(detail.find("cannot equip")!=std::string::npos && detail.find("2d8")!=std::string::npos);
            auto original=detail;
            sample.item.upgrades=3;
            check(icons.describe(g,pc,sample)!=original);
        }
    }
    Tutorial tutorial;
    call.name="ShowTutorialWindow";
    for(int i=0;i<3;++i) {
        call.args={ncs::Value::integer(i)};
        check(tutorial.begin(g,call));
        int pages=0;
        while(tutorial.active()) {
            check(!tutorial.text.empty() && !tutorial.options.empty() && tutorial.text.find("mouse")==std::string::npos);
            check(tutorial.choose(g,0) && ++pages<=3);
        }
        check(pages>=2 && !tutorial.begin(g,call));
    }
    pc.hp=2;
    ReturnToBase transit;
    check(transit.begin(g) && transit.title==db->text(32228) && transit.text==db->text(42465));
    check(transit.choose(g,1) && !transit.active() && g.transition.module.empty());
    check(transit.begin(g) && transit.choose(g,0));
    check(pc.hp==pc.max_hp && g.transition.module=="tar_m02aa" && g.transition.waypoint=="tar02_sw02af");
    check(g.story.strings.at("k_last_module")==g.code && g.find("K_LAST_LOCATION") && g.faults.empty());
    // Use the next area's original validation and stock return waypoint.
    Campaign back(db,load_module(root,"tar_m02aa",db.get()),hero,start,"Test",93);
    back.code="tar_m02aa";
    back.story.numbers=g.story.numbers;
    back.story.strings=g.story.strings;
    check(transit.begin(back) && transit.title==db->text(32227));
    check(transit.choose(back,0) && back.transition.module=="tar_m02ab" &&
          back.transition.waypoint=="K_LAST_LOCATION" && back.faults.empty());
}
