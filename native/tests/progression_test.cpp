#include "campaign.hpp"
#include "progression.hpp"
#include "upgrade.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC advancement mismatch");
}
}
void test_progression_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    if(!db->has("global",2056) || !db->has("humanm",2036))return;
    auto rules=load_rules(*db);
    Advancement progress(*db);
    auto m=load_module(root,"end_m01aa",db.get());
    Chargen menu(*db,rules);
    Campaign g(db,m,menu.hero,rules.choices[menu.choice],menu.name,menu.appearance());
    auto& pc=*g.get(Campaign::player);
    menu.apply(pc);
    g.add_quest("END_ATTACK",1);
    auto journal=progress.journal(g);
    check(journal.size()==1 && !journal[0].complete && journal[0].stage==1);
    check(!journal[0].title.empty() && !journal[0].text.empty() && !journal[0].xp);
    g.add_quest("end_attack",99);
    check(progress.journal(g).at(0).complete);
    check(progress.quest_xp("tat18ac_dragonhunt")==500);
    check(progress.quest_xp("tat18ac_dragonhunt",60)==100);
    check(progress.quest_xp("tat18ac_dragonhunt",70)==400);
    check(progress.quest_xp("not_in_journal")==0 && progress.plot_xp("TAT_KOMAD",80)==400);
    {
        // Both empty and spoken replies can award XP before their next
        // entry, and staged animation must not pay a second time.
        Campaign scene(db,m,menu.hero,rules.choices[menu.choice],menu.name,menu.appearance());
        auto& player=*scene.get(Campaign::player);
        const int before=player.xp;
        auto& d=scene.talk.data;
        d.resref="test_award";
        d.entries.resize(1);d.replies.resize(1);
        auto& entry=d.entries.front();
        auto& reply=d.replies.front();
        entry.plot_index=47;entry.plot_xp=.1f;
        reply.plot_index=48;reply.plot_xp=1.4f;
        entry.links.push_back({0,{},false});
        reply.links.push_back({0,{},false});
        reply.delay=1;
        scene.stage_replies=true;
        scene.talk.owner=player.id;
        scene.talk.cursor.active=true;
        scene.talk.cursor.replies={0};
        scene.reply(0);
        check(scene.talk.cursor.answering() && player.xp==before+350);
        scene.reply(0);
        check(player.xp==before+460);
        scene.reply(0);scene.reply(0);
        check(player.xp==before+460 && scene.story.dialog_rewards.size()==2);
        ObjectSpawn actor;
        actor.kind=ObjectKind::Creature;
        actor.tag="second_speaker";
        scene.talk.owner=scene.add(actor);
        scene.reply(0);scene.reply(0);
        check(player.xp==before+920);
        // A different object id for the same authored speaker is a respawn.
        scene.talk.owner=scene.add(actor);
        scene.reply(0);scene.reply(0);
        check(player.xp==before+920);
        reply.quest="tat18ac_dragonhunt";reply.quest_entry=60;
        reply.plot_index=71;reply.plot_xp=.2f;
        entry.quest="dan_murder";entry.quest_entry=78;
        entry.plot_index=54;entry.plot_xp=.3f;
        scene.reply(0);scene.reply(0);
        // Two sources pointing at one plot award pay it once. Different
        // journal and dialogue plot rows each pay their own amount.
        check(player.xp==before+920+100+500+310);
        d.resref="other_branch";
        scene.reply(0);scene.reply(0);
        check(player.xp==before+1830);
    }
    g.add_quest("tat18ac_dragonhunt",60);
    journal=progress.journal(g);
    check(journal.size()==2 && journal[0].stage==60 && journal[1].complete);
    Entity enemy;
    enemy.challenge=2;
    check(progress.kill_xp(pc,enemy)==200);
    pc.xp=999;
    check(progress.next_xp(pc)==1000 && !progress.level_up(g,pc));
    progress.grant_xp(g,1);
    check(pc.xp==1000);
    auto first=progress.options(g,pc);
    check(first.hero.level()==2 && !first.feats.empty() && first.power_count==0);
    LevelChoice picks;
    picks.feats={999};
    check(!progress.level_up(g,pc,-1,picks) && pc.level()==1);
    picks.feats={first.feats.front().id};
    picks.auto_skills=false;
    check(progress.level_up(g,pc,-1,picks));
    check(pc.skill_points>0 && pc.level()==2 && pc.feats.back()==picks.feats.front());
    check(!progress.level_up(g,pc) && progress.next_xp(pc)==3000);
    check(!progress.grant_jedi(g,pc,2));
    auto saved=pc;
    for(int cls:{3,4,5}) {
        pc=saved;
        auto jedi=progress.options(g,pc,cls);
        check(jedi.hero.level()==3 && jedi.power_count==2 && !jedi.powers.empty());
        check(progress.grant_jedi(g,pc,cls) && !progress.grant_jedi(g,pc,cls));
        check(pc.classes.back().level==0 && progress.level_up(g,pc));
        check(pc.classes.back().powers.size()==2 && pc.max_force>=40 && pc.level()==3 && pc.xp==3000);
        check(std::find(pc.feats.begin(),pc.feats.end(),116)!=pc.feats.end());
        int score=pc.abilities[Wis];
        LevelChoice chosen;
        chosen.ability=Wis;
        pc.xp=190000;
        check(progress.level_up(g,pc,-1,chosen) && pc.abilities[Wis]==score+1);
        while(pc.level()<20) {
            auto level=pc.level();
            auto hp=pc.hp;
            check(progress.level_up(g,pc) && pc.level()==level+1 && pc.hp>hp);
        }
        check(progress.next_xp(pc)==-1 && !progress.level_up(g,pc));
        check(pc.classes.back().powers.size()>=19);
    }
    // The controller form previews mutations on a copy. Test a cancellation
    // followed by a manual first power and a second automatic level.
    pc=saved;
    check(progress.grant_jedi(g,pc,4) && progress.level_up(g,pc));
    pc.xp=190000;
    const auto original=pc;
    LevelScreen screen;
    ncs::Call show;
    show.name="ShowLevelUpGUI";
    check(screen.begin(g,show));
    auto select=[&](int ref) {
        auto label=db->text(ref);
        auto it=std::find_if(screen.options.begin(),screen.options.end(),
                              [&](const std::string& s){return s.substr(0,label.size())==label;});
        check(it!=screen.options.end() && screen.choose(g,static_cast<std::size_t>(it-screen.options.begin())));
    };
    select(209);
    check(screen.choose(g,Con));
    screen.cancel(g);
    check(!screen.active() && !screen.committed && pc.abilities==original.abilities && pc.level()==3);
    check(screen.begin(g,pc.id));
    select(209);
    check(screen.choose(g,Con));
    select(233);
    check(screen.choose(g,0));
    screen.cancel(g);
    select(755);
    check(screen.choose(g,0) && !screen.text.empty());
    select(1073);
    select(1073);
    check(pc.abilities==original.abilities);
    select(1073);
    check(screen.committed && !screen.active() && pc.level()==4 && pc.abilities[Con]==original.abilities[Con]+1);
    check(pc.classes.back().powers.size()==original.classes.back().powers.size()+1);
    check(screen.begin(g,pc.id));
    select(36812);
    check(screen.committed && !screen.active() && pc.level()==5);

    // All PC starts and all Jedi branches at a typical point of transition.
    // Exercise both alignment recommendations and prerequisite chains.
    for(std::size_t origin=0;origin<rules.choices.size();++origin) {
        menu.choose(origin);
        for(int cls:{3,4,5}) {
            Entity candidate;
            candidate.id=Campaign::player;
            menu.apply(candidate);
            candidate.xp=190000;
            candidate.alignment=origin%2?5:95;
            while(candidate.level()<8)check(progress.level_up(g,candidate));
            check(progress.grant_jedi(g,candidate,cls));
            auto plan=progress.options(g,candidate);
            auto offers=[&](int spell) {
                return std::any_of(plan.powers.begin(),plan.powers.end(),
                                   [&](const auto& opt){return opt.id==spell;});
            };
            check(offers(6) && !offers(14) && offers(23) && !offers(27) && !offers(26));
            LevelChoice illegal;
            illegal.powers={14,6};
            check(!progress.level_up(g,candidate,-1,illegal) && candidate.level()==8);
            LevelChoice persuade;
            persuade.powers={6,14};
            check(progress.level_up(g,candidate,-1,persuade));
            while(candidate.level()<20)check(progress.level_up(g,candidate));
            auto& powers=candidate.classes.back().powers;
            check(std::set<int>(powers.begin(),powers.end()).size()==powers.size());
            check(candidate.classes.back().level==12 && candidate.max_force>=40);
        }
    }

    // The authored UTCs cover the three non-Jedi classes, both droids
    // and all three Jedi classes. None may buy player-only persuasion.
    if(db->has("p_carth",2027)) {
        const auto xp=db->table("exptable");
        pc.xp=0;
        for(auto ref:{"p_carth","p_bastilla","p_mission","p_zaalbar","p_cand",
                      "p_juhani","p_hk47","p_t3m4","p_jolee"}) {
            auto id=g.add(g.module.spawn(ObjectKind::Creature,ref,db.get()));
            auto& ally=g.entities.at(id);
            g.story.party={pc.id,id};
            progress.recruit(g,ally);
            check(ally.xp==xp.integer(ally.level()-1,"xp") && ally.hp==ally.max_hp);
            if(ally.resref=="p_zaalbar")check(ally.hp==60);
            if(ally.resref=="p_jolee")check(ally.force==72);
            pc.xp=190000;
            progress.recruit(g,ally);
            check(ally.xp==pc.xp);
            LevelChoice invalid;
            invalid.skills={4};
            check(!progress.level_up(g,ally,-1,invalid));
            if(ally.race==5) {
                invalid.skills={7};
                check(!progress.level_up(g,ally,-1,invalid));
            }
            while(ally.level()<20) {
                auto plan=progress.options(g,ally);
                check(plan.hero.count==1);
                for(auto& power:plan.powers)check(power.id!=6 && power.id!=14);
                check(screen.begin(g,id));
                select(36812);
                check(screen.committed && !screen.active());
            }
            check(!screen.begin(g,id) && !progress.level_up(g,ally));
            auto knows=[&](int feat){return std::find(ally.feats.begin(),ally.feats.end(),feat)!=ally.feats.end();};
            if(ally.race==5)check(knows(78) && knows(79) && knows(80));
            if(ally.classes[0].id==4)check(g.gear.stats(g,ally).force_focus==4 && !knows(116));
            if(ally.classes[0].id==5)check(g.gear.stats(g,ally).immune(12) && g.gear.stats(g,ally).immune(6));
            pc.xp=0;
        }
        g.story.party={pc.id};
    }

    if(!std::filesystem::exists(root/"modules"/"danm13.rim"))return;
    Campaign training(db,load_module(root,"danm13",db.get()),menu.hero,rules.choices[menu.choice],menu.name,menu.appearance());
    training.code="danm13";
    auto& student=training.entities.at(Campaign::player);
    menu.apply(student);
    training.story.numbers["dan_path_state"]=1;
    UpgradeScreen bench;
    training.interface_command=[&](const ncs::Call& call) {
        if(call.name=="ShowUpgradeScreen")return bench.begin(training,call);
        return call.name=="ShowLevelUpGUI"?screen.begin(training,call):true;
    };
    training.begin();
    training.run("k_pdan_makejedi",student.id);
    for(int i=0;i<20 && !screen.active();++i)training.tick(.1f);
    check(screen.active() && student.level()==1 && student.classes.back().id==3);
    auto automatic=std::find(screen.options.begin(),screen.options.end(),db->text(36812));
    check(automatic!=screen.options.end() &&
          screen.choose(training,static_cast<std::size_t>(automatic-screen.options.begin())));
    check(student.level()==2 && student.classes.back().powers.size()==2 && screen.committed);
    training.run("k_pdan_saber12",student.id);
    const auto crystal=training.owned(student.id,"dan13_plotcrys");
    check(crystal!=0);
    training.run("k_pdan_saber16",student.id);
    for(int i=0;i<20 && !bench.active();++i)training.tick(.1f);
    const auto saber=bench.item();
    check(bench.active() && !training.get(crystal) && training.get(saber) &&
          training.get(saber)->resref=="g_w_lghtsbr01" && bench.choose(training,0));
    for(int i=0;i<10;++i)training.tick(.1f);
    check(!bench.active() && training.get(saber)->equipped==16 && training.faults.empty());

    if(!std::filesystem::exists(root/"modules"/"STUNT_00.rim") &&
       !std::filesystem::exists(root/"modules"/"stunt_00.rim"))return;
    // During the first vision, Carth and Bastila are staged in the enclave
    // without being party members. The same actors must come back from the
    // cutaway. Each then leaves the scene during a party-selection script.
    Campaign enclave(db,load_module(root,"danm13",db.get()),menu.hero,rules.choices[menu.choice],
                     menu.name,menu.appearance());
    enclave.code="danm13";
    enclave.story.numbers["k_kotor_master"]=10;
    enclave.story.numbers["k_current_planet"]=15;
    auto register_member=[&](int slot,const char* ref){
        auto src=enclave.module.spawn(ObjectKind::Creature,ref,db.get());
        src.active=false;
        auto id=enclave.add(std::move(src));
        enclave.story.available[slot]=id;
        return id;
    };
    auto bastila=register_member(0,"p_bastilla"),carth=register_member(2,"p_carth");
    std::vector<int> required;
    enclave.interface_command=[&](const ncs::Call& call) {
        if(call.name=="ShowPartySelectionGUI")required.push_back(call.args.at(1).i);
        return call.name!="GetLoadFromSaveGame";
    };
    enclave.begin();
    check(enclave.find("Carth")==carth && enclave.find("Bastila")==bastila);
    enclave.run("k_pdan_carthmv",carth);
    enclave.run("k_pdan_bastmv",bastila);
    check(!enclave.get(carth)->commandable && !enclave.get(bastila)->commandable);
    enclave.story.numbers["dan_jedi_plot"]=1;
    enclave.enter_module(load_module(root,"stunt_00",db.get()),"STUNT_00","");
    check(!enclave.find("Carth") && !enclave.find("Bastila") &&
          enclave.get(carth)->staged_area=="danm13" && enclave.get(bastila)->staged_area=="danm13");
    enclave.enter_module(load_module(root,"danm13",db.get()),"danm13","");
    check(enclave.find("Carth")==carth && enclave.find("Bastila")==bastila);
    enclave.run("k_pdan_addcarth",carth);
    enclave.run("k_pdan_addbast",enclave.find("dan13_vandar"));
    check(required==std::vector<int>({-1,0}) && !enclave.get(carth) && !enclave.get(bastila));
    for(auto slot:{0,2}) {
        auto restored=enclave.get(enclave.story.available.at(slot));
        check(restored && !restored->active && restored->slot==slot && restored->commandable);
    }
    enclave.run("k_pdan_vandar02",enclave.find("dan13_vandar"));
    enclave.run("k_pdan_vandar03",enclave.find("dan13_vandar"));
    check(enclave.story.flags.at("dan_juhani_joined") && enclave.story.numbers.at("k_kotor_master")==15 &&
          enclave.get(enclave.story.available.at(5))->resref=="p_juhani" && enclave.faults.empty());

    if(!std::filesystem::exists(root/"modules"/"kas_m24aa.rim"))return;
    // Jolee and the four Katarns are plot actors already fighting when
    // the player enters the forest. The cutscene releases the Katarns'
    // plot flags and waits for their death events to resume the dialog.
    Campaign forest(db,load_module(root,"kas_m24aa",db.get()),menu.hero,rules.choices[menu.choice],
                    menu.name,menu.appearance());
    forest.code="kas_m24aa";
    forest.story.flags["kas_talkchuundar"]=true;
    forest.begin();
    auto jolee=forest.find("Jolee");
    auto trigger=forest.get(forest.find("kas24_joleetrig"));
    check(forest.get(jolee) && trigger && !trigger->polygon.empty());
    for(int i=0;i<200;++i)forest.tick(.1f);
    check(forest.get(jolee)->hp>0 && !forest.story.numbers["kas_joleekatarn"]);
    auto& point=forest.entities.at(Campaign::player).pose;
    point={};
    float scale=1.f/static_cast<float>(trigger->polygon.size());
    for(const auto& vertex:trigger->polygon) {
        point.x+=scale*vertex.x;
        point.y+=scale*vertex.y;
        point.z+=scale*vertex.z;
    }
    bool lost_target=false;
    for(int i=0;i<900;++i) {
        forest.tick(.1f);
        if(!lost_target && forest.talk.paused && forest.story.numbers["kas_joleekatarn"]==1) {
            // The last attacker can also be the actor just killed, depending
            // on combat rolls. Perception cannot select a new one mid-scene.
            auto& actor=forest.entities.at(jolee);
            actor.last_enemy=actor.target=0;
            lost_target=true;
        }
        if(!forest.talk.cursor.active || forest.talk.paused)continue;
        if(forest.talk.responses.size()>1)break;
        forest.reply(0);
    }
    check(lost_target && forest.story.numbers["kas_joleekatarn"]==4 && forest.get(jolee)->hp>0 &&
          forest.talk.data.resref=="kas24_jolee_01" && !forest.talk.paused &&
          forest.talk.responses.size()>1 && forest.faults.empty());
}
