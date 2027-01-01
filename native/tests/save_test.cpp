// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.hpp"
#include "campaign.hpp"
#include "appearance.hpp"
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace {
namespace fs=std::filesystem;
void require(bool flag,const char* message) {
    if(!flag)throw std::runtime_error(message);
}
template<class F> void rejects(F&& test) {
    try {test();}
    catch(const std::exception&){return;}
    throw std::runtime_error("Bad native save accepted");
}
struct Sandbox {
    fs::path root=fs::temp_directory_path()/("k1-save-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Sandbox(){require(fs::create_directory(root),"Cannot create temporary save directory");}
    ~Sandbox(){std::error_code ec;fs::remove_all(root,ec);}
};
}

void test_save_pc(const fs::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    const auto rules=load_rules(*db);
    const auto start=rules.choices.at(2);
    auto pc=new_character(rules,start.profession,rules.classes.at(start.profession).recommended);
    pc.recommend(rules,start.profession,true);
    Appearance appearance(*db);
    Campaign g(db,load_module(root,"end_m01aa",db.get()),pc,start,
               "Save test",appearance.player(start.profession,start.gender));
    Sandbox dir;
    const auto slot=dir.root/"slots"/"one.k1save";
    g.begin();
    require(!g.movies.empty() && !g.can_save(),"Opening movie must block saving");
    rejects([&]{g.save(slot);});
    g.movies.clear();
    bool saw_conversation=false;
    for(int i=0;i<600;++i) {
        g.tick(.1f);
        if(g.talk.cursor.active) {
            saw_conversation=true;
            require(!g.can_save(),"Dialog must block saving");
            if(!g.talk.paused)g.reply(0);
        } else if(saw_conversation && g.can_save())break;
    }
    require(saw_conversation && g.can_save(),"No free movement after opening conversation");
    auto& player=g.entities.at(Campaign::player);
    const auto locker=g.find("end_locker01");
    const auto sword=g.owned(locker,"g_w_shortswrd01");
    require(locker && sword,"Missing test container");
    g.transfer(sword,Campaign::player);
    g.equip(Campaign::player,sword,16);
    require(g.get(sword)->equipped==16,"Test sword did not equip");
    g.story.quests["roundtrip"]=7;
    g.story.strings["saved"]="Token";
    g.story.locations["position"]=player.pose;
    player.flags[47]=1;
    g.pazaak_deck={0,0,1,1,2,2,3,3,4,4};
    g.tutorials={1,2};
    g.automap.reveal(g,g.module.map.wx2,g.module.map.wy2,3);
    g.sound_variance[player.id]=1.25f;
    player.credits=21;
    g.entities.at(locker).open=true;
    g.save(slot);
    auto restored=Campaign::restore(db,slot);
    require(restored->story.numbers==g.story.numbers && restored->story.quests==g.story.quests &&
            restored->story.strings==g.story.strings && restored->story.party==g.story.party &&
            restored->story.visited==g.story.visited && restored->code==g.code &&
            restored->entities.size()==g.entities.size() && restored->pending()==g.pending() &&
            restored->rng==g.rng && restored->now==g.now && restored->scripts_run==g.scripts_run &&
            restored->pazaak_deck==g.pazaak_deck && restored->tutorials==g.tutorials &&
            restored->sound_variance==g.sound_variance &&
            restored->automap.discovered(*restored,g.module.map.wx2,g.module.map.wy2),
            "Saved campaign state changed");
    auto& saved=restored->entities.at(Campaign::player);
    require(saved.flags==player.flags && saved.credits==21 && saved.pose.x==player.pose.x &&
            saved.inventory==player.inventory && saved.skills==player.skills &&
            restored->entities.at(sword).equipped==16 && restored->entities.at(locker).open,
            "Saved character, equipment or container state changed");
    const auto before=restored->scripts_run;
    restored->begin();
    require(restored->scripts_run==before,"Load fired the module's entry scripts twice");
    for(int i=0;i<80;++i){g.tick(.1f);restored->tick(.1f);}
    require(g.scripts_run==restored->scripts_run && g.commands_run==restored->commands_run &&
            g.pending()==restored->pending() && g.rng==restored->rng,
            "Resumed script timeline diverged");
    require(g.can_save(),"Save unexpectedly disabled after simulation");
    player.target=locker;
    require(!g.can_save(),"Combat must block saving");
    rejects([&]{g.save(slot);});
    player.target=0;
    player.credits=73;
    g.save(slot);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==73,"Slot replacement failed");
    const auto backup=save_backup(slot);
    require(fs::exists(backup),"Missing previous generation");
    fs::resize_file(slot,11);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==21,"Backup recovery failed");
    fs::remove(backup);
    rejects([&]{Campaign::restore(db,slot);});
    g.save(slot);
    {
        std::fstream f(slot,std::ios::in|std::ios::out|std::ios::binary);
        f.seekg(30);
        const auto b=f.get();
        f.seekp(30);
        f.put(static_cast<char>(b^1));
    }
    rejects([&]{Campaign::restore(db,slot);});
    // Cache a real edited module, persist a second area and visit the first
    // again. This exercises ownership transfer across module boundaries.
    if(!fs::exists(root/"modules"/"end_m01ab.rim"))return;
    auto next=load_module(root,"end_m01ab",db.get());
    g.enter_module(std::move(next),"end_m01ab","");
    for(int i=0;i<600&&!g.can_save();++i){
        g.movies.clear();
        g.tick(.1f);
        if(g.talk.cursor.active&&!g.talk.paused)g.reply(0);
    }
    require(g.can_save(),"No save point in second module");
    g.save(slot);
    restored=Campaign::restore(db,slot);
    require(restored->code=="end_m01ab","Wrong restored area");
    restored->enter_module(load_module(root,"end_m01aa",db.get()),"end_m01aa","");
    require(restored->get(locker) && restored->get(locker)->open &&
            restored->get(sword) && restored->get(sword)->owner==Campaign::player &&
            !restored->owned(locker,"g_w_shortswrd01"),"Area cache lost container state or duplicated loot");
}
