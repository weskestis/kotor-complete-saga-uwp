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
    g.get(Campaign::area)->flags[97]=1;
    g.get(Campaign::module_id)->numbers[73]=27;
    g.enter_module(std::move(next),"end_m01ab","");
    require(!g.get(Campaign::area)->flags.count(97) && !g.get(Campaign::module_id)->numbers.count(73),
            "Previous area or module local variables leaked across a transition");
    g.get(Campaign::module_id)->numbers[73]=45;
    for(int i=0;i<600&&!g.can_save();++i){
        g.movies.clear();
        g.tick(.1f);
        if(g.talk.cursor.active&&!g.talk.paused)g.reply(0);
    }
    require(g.can_save(),"No save point in second module");
    // Simulate the state of a late-game party using original recruit UTCs,
    // including a stowed companion, a partially consumed pool and a timed
    // modifier. Verify this independently of the opening controller test.
    auto add_member=[&](const char* ref,int slot,bool active) {
        auto src=g.module.spawn(ObjectKind::Creature,ref,g.db.get());
        src.active=active;
        auto id=g.add(std::move(src));
        auto& ally=g.entities.at(id);
        ally.slot=slot;
        ally.xp=190000;
        ally.faction=0;
        ally.pose=player.pose;
        g.story.available[slot]=id;
        g.story.selectable[slot]=active;
        while(ally.level()<20)require(g.growth.level_up(g,ally),"Cannot prepare saved companion");
        return id;
    };
    Id jolee=add_member("p_jolee",4,true),hk=add_member("p_hk47",3,true),t3=add_member("p_t3m4",7,false);
    g.get(t3)->staged_area="end_m01aa";
    g.get(t3)->surrendered=true;
    g.story.party={Campaign::player,hk,jolee};
    g.leader=jolee;
    auto& knight=g.entities.at(jolee);
    auto& robot=g.entities.at(hk);
    robot.stealth=true;
    robot.animation_start=1.5;
    robot.animation_rate=.75f;
    robot.animation_loop=true;
    robot.flags[8]=1;
    robot.numbers[15]=70;
    robot.reputation[3]=25;
    knight.skill_points=5;
    auto blade=g.owned(jolee,"g_w_lghtsbr03");
    require(blade && g.entities.at(blade).equipped==16,"Missing saved Jedi weapon");
    g.entities.at(blade).item.upgrades=3;
    g.story.flags["dan_juhani_fight"]=0;
    g.story.numbers["k_kotor_master"]=15;
    g.planet_available[4]=true;
    g.planet_selectable[4]=true;
    g.button_mash_check=2;
    g.peaceful=3.25f;
    g.automap.reveal(g,g.module.map.wx2,g.module.map.wy2,3);
    using V=ncs::Value;
    auto cmd=[&](const std::string& name,std::vector<V> args) {
        ncs::Call call;
        call.id=static_cast<std::uint16_t>(g.actions.find(name));
        call.self=jolee;
        call.name=name;
        call.result=g.actions.at(call.id).result;
        call.args=std::move(args);
        call.supplied=call.args.size();
        return g.dispatch(call);
    };
    auto vital=cmd("EffectTemporaryHitpoints",{V::integer(12)});
    auto boost=cmd("EffectAbilityIncrease",{V::integer(Wis),V::integer(3)});
    for(auto effect:{vital,boost})
        cmd("ApplyEffectToObject",{V::integer(1),effect,V::obj(jolee),V::real(5.f)});
    require(g.magic.absorb(jolee,5)==0 && g.magic.stats(jolee).temporary_hp==7,"Temporary pool setup");
    g.magic.tick(g,2.f);
    g.save(slot);
    restored=Campaign::restore(db,slot);
    require(restored->code=="end_m01ab","Wrong restored area");
    require(restored->get(Campaign::module_id)->numbers.at(73)==45,"Active module locals changed");
    require(restored->leader==jolee && restored->story.party==g.story.party &&
            restored->story.available==g.story.available && restored->story.selectable==g.story.selectable &&
            restored->story.flags==g.story.flags && restored->story.numbers==g.story.numbers &&
            restored->planet_available==g.planet_available && restored->planet_selectable==g.planet_selectable &&
            restored->button_mash_check==2 && restored->peaceful==3.25f &&
            restored->automap.discovered(*restored,g.module.map.wx2,g.module.map.wy2),
            "Late party, global or discovery state changed");
    auto& loaded=restored->entities.at(jolee);
    require(loaded.level()==20 && loaded.feats==knight.feats && loaded.skill_points==5 &&
            loaded.classes[0].powers==knight.classes[0].powers && loaded.inventory==knight.inventory &&
            restored->entities.at(blade).item.upgrades==3 && restored->get(hk)->stealth &&
            restored->get(hk)->reputation==robot.reputation && !restored->get(t3)->active &&
            restored->get(t3)->staged_area=="end_m01aa" && restored->get(t3)->surrendered &&
            restored->get(hk)->animation_start==1.5 && restored->get(hk)->animation_rate==.75f &&
            restored->get(hk)->animation_loop,
            "Saved recruit equipment or level data changed");
    require(restored->magic.serialize()==g.magic.serialize() &&
            restored->magic.stats(jolee).temporary_hp==7 && restored->magic.stats(jolee).abilities[Wis]==3,
            "Restored temporary effect mismatch");
    // The Leviathan rescue invokes SwitchPlayerCharacter, which differs
    // from selecting a companion as leader of the usual party.
    {
        auto rescue=Campaign::restore(db,slot);
        const auto rescue_slot=dir.root/"rescue.k1save";
        auto switch_pc=[](Campaign& game,int slot) {
            ncs::Call call;
            call.self=Campaign::module_id;
            call.name="SwitchPlayerCharacter";
            call.id=static_cast<std::uint16_t>(game.actions.find(call.name));
            call.result=game.actions.at(call.id).result;
            call.args={V::integer(slot)};
            call.supplied=call.args.size();
            return game.dispatch(call).i!=0;
        };
        rescue->story.party={Campaign::player};
        rescue->leader=Campaign::player;
        rescue->get(jolee)->active=false;
        rescue->get(hk)->active=false;
        require(switch_pc(*rescue,4) && rescue->main_pc()==jolee &&
                rescue->leader==jolee && !rescue->party_member(Campaign::player),
                "Cannot take control of the rescuer");
        const auto xp=rescue->get(Campaign::player)->xp;
        rescue->growth.grant_xp(*rescue,50);
        auto reward=rescue->add_item(rescue->main_pc(),"g_w_shortswrd01");
        require(reward && rescue->get(reward)->owner==jolee,"Missing rescuer's loot");
        rescue->save(rescue_slot);
        rescue=Campaign::restore(db,rescue_slot);
        require(rescue->main_pc()==jolee && rescue->leader==jolee &&
                rescue->get(reward)->owner==jolee && rescue->get(blade)->owner==jolee &&
                rescue->get(Campaign::player)->xp==xp+50 && !rescue->get(Campaign::player)->active,
                "Rescuer, inventory or XP changed while loading");
        require(switch_pc(*rescue,-1) && rescue->main_pc()==Campaign::player &&
                rescue->leader==Campaign::player && rescue->get(Campaign::player)->active &&
                rescue->get(reward)->owner==Campaign::player && rescue->get(blade)->owner==jolee &&
                rescue->story.available.at(4)==jolee,"Failed to restore the imprisoned player");
    }
    restored->magic.tick(*restored,2.9f);
    require(restored->magic.stats(jolee).temporary_hp==7,"Temporary effect expired early");
    restored->magic.tick(*restored,.2f);
    require(!restored->magic.stats(jolee).temporary_hp && !restored->magic.stats(jolee).abilities[Wis],
            "Temporary effect did not expire");
    restored->enter_module(load_module(root,"end_m01aa",db.get()),"end_m01aa","");
    require(restored->get(Campaign::area)->flags.at(97)==1 &&
            restored->get(Campaign::module_id)->numbers.at(73)==27,
            "Cached area or module locals lost across save and re-entry");
    require(restored->get(t3)->active && restored->get(t3)->staged_area.empty() &&
            restored->find(restored->get(t3)->tag)==t3,"Stored scene actor did not return");
    require(restored->get(locker) && restored->get(locker)->open &&
            restored->get(sword) && restored->get(sword)->owner==Campaign::player &&
            !restored->owned(locker,"g_w_shortswrd01"),"Area cache lost container state or duplicated loot");
    require(restored->automap.discovered(*restored,restored->module.map.wx2,restored->module.map.wy2) &&
            restored->get(t3) && restored->get(hk) && restored->get(jolee) &&
            restored->get(blade) && restored->get(blade)->owner==jolee,
            "Cached area re-entry lost exploration or party equipment");
}
