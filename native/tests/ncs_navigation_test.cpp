// SPDX-License-Identifier: GPL-3.0-or-later
#include "campaign.hpp"
#include "control.hpp"
#include "navigation.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

void test_navigation_pc(const std::filesystem::path& root){
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices.front();
    auto hero=new_character(rules,origin.profession,rules.classes.at(origin.profession).recommended);
    // Isolate navigation from the opening cinematic and story triggers.
    auto data=load_module(root,"end_m01aa",db.get());
    Module floor;floor.area=data.area;floor.entry=data.entry;floor.path_points=data.path_points;
    Campaign game(db,std::move(floor),hero,origin,"Test",130);
    game.begin();
    auto walk=load_walk(*db,data.area);
    auto geometry=load_geometry(*db,data.area);
    Movement world;world.rebuild(geometry,db.get());
    Navigation paths;paths.attach(game,walk,world);
    auto check=[](bool ok,const char* message){if(!ok)throw std::runtime_error(message);};
    {
        const auto tomb=load_module(root,"korr_m38ab",db.get());
        const auto corridor=load_walk(*db,tomb.area);
        Position feet{78.f,75.f,.75f};
        check(corridor.snap(feet)&&corridor.move(feet,5,0)&&feet.x>82.9f&&
              corridor.move(feet,-5,0)&&feet.x<78.1f,"Tomb corridor interior seam blocked passage");
    }
    if(std::filesystem::exists(root/"modules"/"unk_m41aa.rim")){
        // The reunion prepares three replies while Carth is still walking.
        // Drive its real trigger and dialogue without other beach encounters.
        auto beach=load_module(root,"unk_m41aa",db.get());
        std::erase_if(beach.objects,[](const ObjectSpawn& e){
            return e.kind!=ObjectKind::Waypoint&&e.tag!="unk41_fincs";
        });
        beach.on_load=beach.on_enter=beach.on_client_enter=beach.on_start="";
        Session s;s.database=db;s.rules=rules;s.appearance=std::make_unique<Appearance>(*db);
        s.game=std::make_unique<Campaign>(db,std::move(beach),hero,origin,"Test",130);
        auto& scene=*s.game;
        scene.code="unk_m41aa";scene.story.numbers["g_finalchoice"]=2;
        ObjectSpawn npc;npc.hp=npc.max_hp=100;npc.tag="carth";
        npc.pose=scene.entities.at(scene.find("carthstart")).pose;
        scene.add(npc);
        for(auto tag:{"jolee","juhani"}){
            npc.tag=tag;scene.story.party.push_back(scene.add(npc));
        }
        scene.begin();
        scene.run("k_punk_fincs_en",scene.find("unk41_fincs"),{scene.player});
        s.refresh(true);
        Control pad(s);
        auto& talk=scene.talk;
        for(int i=0;i<400&&talk.cursor.entry!=38;++i){
            Buttons b;b.a=talk.cursor.active&&!talk.paused;pad.step(b,.05f);
        }
        check(talk.paused&&talk.cursor.entry==38&&talk.responses.size()==3&&talk.cursor.replies.front()==56,
              "Missing pending reunion replies");
        const auto line=talk.revision;
        for(int i=0;i<80;++i)pad.step({},.05f);
        Buttons early;early.down=early.a=true;pad.step(early,.05f);
        check(talk.paused&&!talk.selected&&talk.revision==line,"Input changed a hidden reunion reply");
        for(int i=0;i<200&&talk.paused;++i)pad.step({},.05f);
        check(!talk.paused&&talk.revision==line,"Reunion restarted or failed to resume");
        Buttons choose;choose.a=true;pad.step(choose,.05f);
        check(talk.cursor.entry==43&&scene.faults.empty(),"First available reply did not advance the reunion");
    }
    if(std::filesystem::exists(root/"modules"/"unk_m43aa.rim")){
        // Enter the settlement after accepting the prisoner's rescue.
        // The original dialogue queues the speaker's lever interaction
        // between a pause and resume. No player click should be needed.
        Campaign village(db,load_module(root,"unk_m43aa",db.get()),hero,origin,"Test",130);
        village.code="unk_m43aa";
        village.story.flags["unk_blackhostile"]=true;
        village.story.flags["unk_one_spoke"]=true;
        village.story.numbers["unk_prisoner"]=1;
        village.begin();
        const auto boss=village.find("unk43_theone");
        auto* lever=village.get(village.find("unk43_ranclever"));
        check(boss&&lever&&!lever->last_user,"Missing Rakata encounter objects");
        village.get(village.leader)->pose={68,137,40.68f};
        village.move_to(65,137,40.68f,0);
        bool approached=false;
        for(int step=0;step<300;++step){
            village.tick(.1f);
            if(village.talk.cursor.active){
                if(village.talk.cursor.entry==2&&village.talk.paused&&!lever->last_user)approached=true;
                if(!village.talk.paused)village.reply(0);
            }
            if(lever->last_user&&!village.talk.cursor.active)break;
        }
        check(approached&&!village.busy()&&lever->last_user==boss&&!village.loot&&village.faults.empty(),
              "Rakata lever interaction skipped or stalled");
        for(int n=0;n<4;++n){
            auto gate=village.get(village.find("unk43_cagegate",n));
            check(gate&&gate->open,"Rakata battle left a cage shut");
        }
    }
    auto node=[&](std::size_t i){
        auto& mark=data.path_points.at(i);
        Position p{mark.x,mark.y,data.entry.z};
        check(walk.snap(p),"Path point not on walkmesh");
        return Pose{p.x,p.y,p.z};
    };
    auto d=[](const Pose& a,const Pose& b){return std::hypot(a.x-b.x,a.y-b.y);};
    auto& pc=*game.get(game.player);
    pc.pose=node(0);
    auto goal=node(5);
    for(unsigned i=0;i<1400&&d(pc.pose,goal)>.15f;++i){
        auto before=pc.pose;
        game.now+=.05;
        game.advance(pc,goal,.17f);
        check(d(before,pc.pose)<.2f,"NPC skipped a navigation segment");
        Position p{pc.pose.x,pc.pose.y,pc.pose.z};
        check(walk.snap(p)&&std::abs(p.z-pc.pose.z)<.01f,"NPC left walkable floor");
    }
    check(d(pc.pose,goal)<.15f,"PC PTH did not route through connected rooms");
    pc.pose=node(22);auto bridge_exit=node(47);
    float far_y=pc.pose.y;
    for(int i=0;i<360&&d(pc.pose,bridge_exit)>.15f;++i){
        game.now+=.05;
        game.advance(pc,bridge_exit,.17f);
        far_y=std::max(far_y,pc.pose.y);
    }
    check(far_y>148&&d(pc.pose,bridge_exit)<.15f,"Route across bridge did not go around railing");
    auto start=node(8);
    pc.pose=node(7);
    Blocker box;
    box.origin={(start.x+pc.pose.x)/2,(start.y+pc.pose.y)/2,start.z};
    box.halfWidth=box.halfDepth=.45f;
    world.blockers.push_back(box);
    ObjectSpawn ally;ally.pose=start;ally.max_hp=ally.hp=50;
    auto companion=game.add(ally);
    game.story.party.push_back(companion);
    auto& npc=*game.get(companion);
    game.solo=true;
    for(int i=0;i<20;++i)game.tick(.05f);
    check(d(npc.pose,start)==0,"Companion ignored solo mode");
    game.solo=false;
    float offset=0;
    for(int i=0;i<100&&d(npc.pose,pc.pose)>1.7f;++i){
        game.tick(.05f);
        auto ax=std::abs(npc.pose.x-box.origin.x),ay=std::abs(npc.pose.y-box.origin.y);
        check(ax>=.45f||ay>=.45f,"Companion passed through dynamic blocker");
        offset=std::max(offset,ax);
    }
    check(offset>.45f&&d(npc.pose,pc.pose)<=1.7f,"Companion failed detour");
    using V=ncs::Value;
    auto call=[&](std::string_view name,std::vector<V> args){
        auto id=game.actions.find(name);check(id>=0,"Missing PC declaration");
        ncs::Call command;
        command.self=pc.id;command.name=name;command.result=game.actions.at(id).result;
        command.id=static_cast<std::uint16_t>(id);command.args=std::move(args);
        return game.dispatch(command);
    };
    auto subject=V::obj(companion),observer=V::obj(pc.id);
    {
        auto route=std::move(game.navigate);
        auto start_pc=pc.pose,start_npc=npc.pose;
        game.solo=true;
        pc.pose={190,177,5.31f};
        npc.pose={193,189,5.32f};
        call("ActionMoveAwayFromObject",{subject,V::integer(1),V::real(20)});
        for(int i=0;i<48;++i)game.tick(.05f);
        const auto gap=call("GetDistanceBetween",{observer,subject}).f;
        check(gap>=19.99f&&gap<=20.f,"Flee range outside AI distance check");
        pc.pose=start_pc;npc.pose=start_npc;game.solo=false;
        game.navigate=std::move(route);
    }
    call("SetButtonMashCheck",{V::integer(1)});
    check(call("GetButtonMashCheck",{}).i==1,"Tutorial button state");
    call("SetButtonMashCheck",{V::integer(0)});
    call("PlayRumblePattern",{V::integer(2)});
    check(game.rumble==2,"Rumble start");
    call("StopRumblePattern",{V::integer(2)});
    check(game.rumble==-2,"Rumble stop");
    game.animation_duration=[&](Id id,int,float rate,float requested){
        check(id==pc.id&&rate==2.f,"Animation timing arguments");
        return requested<0?-1.f:1.5f/rate;
    };
    call("PlayAnimation",{V::integer(9),V::real(2),V::real(-1)});
    check(pc.animation_loop&&pc.animation_start==game.now&&pc.animation_rate==2,"Looping script animation");
    call("ActionPlayAnimation",{V::integer(16),V::real(2),V::real(0)});
    game.tick(0);
    check(!pc.animation_loop&&pc.animation==16&&pc.anim_time==.75f,"One-shot script animation");
    game.tick(.25f);game.tick(.25f);game.tick(.25f);
    check(pc.anim_time==0,"One-shot did not finish");
    game.animation_duration={};
    npc.faction=5;
    check(call("GetIsNeutral",{subject,observer}).i==1,"Neutral faction");
    const auto previous_enemy=pc.last_enemy;
    pc.last_enemy=pc.id;
    check(!call("GetLastHostileActor",{observer}).object,"Self damage blocked conversation");
    check(call("GetLastAttacker",{observer}).object==pc.id,"Self damage history lost");
    pc.last_enemy=companion;
    check(!call("GetLastHostileActor",{observer}).object,"Friendly splash blocked conversation");
    check(call("GetLastAttacker",{observer}).object==companion,"Party damage history lost");
    call("AdjustReputation",{subject,observer,V::integer(-50)});
    check(call("GetIsEnemy",{subject,observer}).i==1,"Changed reputation");
    check(call("GetLastHostileActor",{observer}).object==companion,"Hostile actor was hidden");
    pc.last_enemy=previous_enemy;
    game.leader=companion;
    check(call("GetIsPC",{subject}).i,"Controlled companion");
    game.leader=pc.id;
    call("ChangeToStandardFaction",{subject,V::integer(1)});
    ncs::Call cease;
    cease.name="SurrenderRetainBuffs";cease.self=companion;
    game.dispatch(cease);
    check(game.reputation(&pc,&npc)==50&&game.reputation(&npc,&pc)==50&&pc.reputation.empty(),
          "Truce changed an unrelated faction");
    const auto saved_party=game.story.party;
    game.story.party={pc.id};
    pc.last_enemy=companion;
    check(!call("GetLastHostileActor",{observer}).object,
          "Surrendered opponent blocked conversation");
    check(call("GetLastAttacker",{observer}).object==companion,
          "Surrender discarded the attacker");
    call("ChangeToStandardFaction",{subject,V::integer(1)});
    check(call("GetLastHostileActor",{observer}).object==companion,
          "Resumed hostility hidden");
    game.story.party=saved_party;
    pc.last_enemy=previous_enemy;
    check(game.reputation(&pc,&npc)==0&&game.reputation(&npc,&pc)==0,"Resumed combat after surrender");
    game.line_of_sight=[](const Pose&,const Pose&){return false;};
    check(!call("GetObjectSeen",{subject,observer}).i&&call("GetObjectHeard",{subject,observer}).i,
          "Sight and hearing should differ behind a wall");
    game.line_of_sight={};npc.pose=goal;
    check(!call("GetObjectSeen",{subject,observer}).i&&!call("GetObjectHeard",{subject,observer}).i,
          "Perception should have bounded range without a renderer");
    // A paused dialogue can release hit-point protection between a queued
    // cinematic attack and its actual impact.
    game.talk.cursor.active=game.talk.paused=true;
    npc.hp=10;npc.min_one_hp=true;
    call("CutsceneAttack",{subject,V::integer(239),V::integer(1),V::integer(40)});
    game.tick(.1f);game.tick(.25f);
    check(npc.hp==10,"Premature cinematic impact");
    npc.min_one_hp=false;game.tick(.25f);
    check(npc.dying&&npc.killed_by==pc.id,"Cinematic attack during pause");
    check(!call("GetIsDead",{subject}).i,"Incapacitated party member counted as dead");
    game.talk.cursor.active=game.talk.paused=false;
    auto sentry=ally;sentry.tag="GuardSubject";sentry.faction=1;
    auto guard_id=game.add(sentry);
    auto guard=game.get(guard_id);
    auto guard_value=V::obj(guard_id);
    guard->target=companion;npc.target=guard_id;
    call("AdjustReputation",{observer,guard_value,V::integer(50)});
    check(game.reputation(&npc,guard)==50&&game.reputation(guard,&npc)==50&&!npc.target&&!guard->target,
          "Friendly reputation not applied across the party");
    {
        auto neutral=std::vector<V>{V::integer(3),V::integer(2),observer,V::integer(1)};
        auto before=guard->pose;
        auto start=pc.pose;pc.pose={0,0,0};
        guard->pose=pc.pose;guard->pose.x+=21.f;
        check(call("GetNearestCreature",neutral).object==guard_id,"Ordinary neutral lookup truncated");
        pc.flags[60]=1;
        check(!call("GetNearestCreature",neutral).object,"Flee scan repeated a distant neutral");
        guard->pose.x-=1.f;
        check(call("GetNearestCreature",neutral).object==guard_id,"Flee scan lost the boundary");
        pc.flags.erase(60);
        guard->pose=before;pc.pose=start;
    }
    call("AdjustReputation",{observer,guard_value,V::integer(-50)});
    check(game.reputation(&npc,guard)==0&&game.reputation(guard,&npc)==0,"Reputation adjustment reversal");
    guard->dying=true;guard->anim_time=0;
    auto by_tag=std::vector<V>{V::string("guardsubject"),V::integer(0)};
    check(!call("GetObjectByTag",by_tag).object,"Expired creature still registered by tag");
    guard->destroyable=false;
    check(call("GetObjectByTag",by_tag).object==guard_id,"Persistent corpse lost its tag");
    auto enemy_filter=std::vector<V>{V::integer(3),V::integer(1),observer,V::integer(1)};
    check(!call("GetNearestCreature",enemy_filter).object,"Defeated guard blocked nearest enemy search");
    enemy_filter.insert(enemy_filter.end(),{V::integer(4),V::integer(0)});
    check(call("GetNearestCreature",enemy_filter).object!=0,"Explicit dead creature search");
    guard->removed=true;
    pc.reputation.clear();
    game.story.party={pc.id};
    pc.hp=pc.max_hp=100;
    auto point=node(7);
    auto region=[&](ObjectKind kind) {
        ObjectSpawn def;def.kind=kind;def.pose=point;
        for(auto xy:{std::pair{-1,-1},{1,-1},{1,1},{-1,1}})def.polygon.push_back({point.x+xy.first,point.y+xy.second,point.z});
        return def;
    };
    auto trap=region(ObjectKind::Trigger);
    trap.trap=trap.trap_once=trap.trap_detectable=trap.trap_disarmable=true;
    trap.trap_type=3;trap.faction=13;
    auto mine=game.add(trap);
    game.move_to(point.x,point.y,point.z,0);
    check(!game.get(mine)->trap&&pc.hp<100&&pc.hp>=82,"Fragmentation trap script");
    game.move_to(start.x,start.y,start.z,0);
    auto second_mine=game.add(trap);
    pc.skills[1]=30;
    game.tick(.25f);game.tick(.25f);game.tick(.25f);
    check(game.get(second_mine)->trap_known&&game.interact(second_mine)&&!game.get(second_mine)->trap,
          "Mine detection and disarm");
    auto encounter=region(ObjectKind::Encounter);
    encounter.choices.push_back({"g_kinrath01",6,false});
    encounter.max_creatures=encounter.recommended_creatures=2;
    encounter.spawn_points={start};
    auto zone=game.add(encounter);
    game.move_to(point.x,point.y,point.z,0);
    std::vector<Id> spawned;
    for(auto& [id,e]:game.entities)if(e.encounter_id==zone&&e.encounter)spawned.push_back(id);
    check(spawned.size()==2,"Encounter spawn roster");
    bool attacking=false;
    for(int step=0;step<40&&!attacking;++step){
        game.tick(.2f);
        for(auto id:spawned)if(auto e=game.get(id);e&&e->target==pc.id)attacking=true;
    }
    check(attacking,"Encounter AI failed to engage the party");
    for(auto id:spawned)game.remove(id);
    game.tick(.25f);game.tick(.25f);game.tick(.25f);
    check(!game.get(zone)->active,"Encounter exhaustion");
    game.notification="Test";
    call("AurPostString",{V::string("Developer overlay"),V::integer(1),V::integer(1),V::real(5)});
    check(game.notification=="Test","Developer overlay displaced a game notification");
    int flashes=0;
    game.magic.visual_at=[&](const Pose& p,int id,float duration){
        if(id==23&&duration==0&&d(p,pc.pose)<.001f)++flashes;
    };
    call("PlayVisualAreaEffect",{V::integer(23),call("GetLocation",{observer})});
    call("PlayVisualAreaEffect",{V::integer(23),V::handle(ncs::Kind::Location,0)});
    check(flashes==1,"Script visual at location");
    // A jump onto an entry trigger must fire it just once without the
    // player taking a step, even when standing on the return portal.
    game.move_to(point.x-2,point.y,point.z,0);
    auto portal=region(ObjectKind::Trigger);
    portal.linked_module="end_m01ab";
    game.add(portal);
    auto arrival_mine=game.add(trap);
    ObjectSpawn destination;destination.kind=ObjectKind::Waypoint;destination.pose=point;
    call("NoClicksFor",{V::real(.125f)});
    call("ActionJumpToObject",{V::obj(game.add(destination)),V::integer(1)});
    game.tick(.05f);game.tick(.05f);
    check(game.get(arrival_mine)->trap&&d(pc.pose,point)<.001f,"Trigger fired during staged jump");
    game.tick(.05f);
    check(!game.get(arrival_mine)->trap&&game.transition.module.empty(),"Arrival trigger or return portal");
    game.move_to(point.x+.1f,point.y,point.z,0);
    game.move_to(point.x+2,point.y,point.z,0);
    check(game.transition.module.empty(),"Portal bounced back on arrival");
    game.move_to(point.x,point.y,point.z,0);
    check(game.transition.module=="end_m01ab","Return portal did not rearm");
    game.transition={};
    ObjectSpawn door;door.kind=ObjectKind::Door;door.locked=door.key_required=true;
    auto gate=game.add(door);
    check(!game.open_object(gate),"A user cannot operate the locked gate directly");
    for(auto name:{"ActionOpenDoor","ActionCloseDoor","ActionUnlockObject"}){
        ncs::Call command;
        command.self=gate;command.name=name;
        command.id=static_cast<std::uint16_t>(game.actions.find(name));
        command.args={V::obj(gate)};
        game.dispatch(command);game.tick(.05f);
        check(game.get(gate)->open==(command.name=="ActionOpenDoor"),"Scripted gate movement");
        check(game.get(gate)->locked==(command.name!="ActionUnlockObject"),"Scripted gate lock");
    }
    check(game.faults.empty()&&game.missing.empty(),"Navigation host errors");
    // A Manaan dialogue action issues ActionAttack on its hidden speaker.
    // Keeping that placeable in combat would block saves after the fight.
    {
        auto station=load_module(root,"manm28aa",db.get());
        auto speaker=station.find("man_bandon_talker");
        check(speaker&&speaker->kind==ObjectKind::Placeable,"Station dialogue speaker");
        Module room;room.area=station.area;room.entry=speaker->pose;
        Campaign battle(db,std::move(room),hero,origin,"Test",130);
        battle.begin();
        ncs::Call action;
        action.self=battle.add(*speaker);
        action.name="ActionAttack";
        action.id=static_cast<std::uint16_t>(battle.actions.find(action.name));
        action.args={V::obj(battle.player),V::integer(0)};
        battle.dispatch(action);
        battle.tick(.05f);
        check(!battle.get(action.self)->target&&!battle.get(battle.player)->target,
              "Non-creature speaker became a combatant");
    }
    // A long walkway spans several AI replanning intervals with no
    // intermediate path nodes. Do not turn back to the nearest node.
    data=load_module(root,"tar_m02ac",db.get());
    game.module.path_points=data.path_points;
    walk=load_walk(*db,data.area);
    world.rebuild(load_geometry(*db,data.area),db.get());
    paths.attach(game,walk,world);
    pc.pose=node(20);goal=node(48);
    for(int i=0;i<1100&&d(pc.pose,goal)>.15f;++i){
        game.now+=.05;
        game.advance(pc,goal,.17f);
    }
    check(d(pc.pose,goal)<.15f,"Upper City walkway route");
    // The initial apartment raid is a trigger-owned command targeting an
    // invisible conversation holder. No player movement is needed.
    auto apartment=load_module(root,"tar_m02aa",db.get());
    auto entrance=apartment.find("tar02_sw02af");
    check(entrance!=nullptr,"Apartment entrance");
    apartment.entry=entrance->pose;
    Campaign visit(db,std::move(apartment),hero,origin,"Test",130);
    visit.code="tar_m02aa";
    visit.begin();
    for(int i=0;i<20&&!visit.talk.cursor.active;++i)visit.tick(.05f);
    check(visit.talk.cursor.active&&visit.talk.data.resref=="tar02_preraid","Apartment arrival scene");
    // Actors placed on the actual Manaan arrival marker must be able to
    // walk even though its height differs from the floor by fifty metres.
    {
        auto town=load_module(root,"manm26ae",db.get());
        auto ground=load_walk(*db,town.area);
        auto waypoint=town.find("from26c");
        check(waypoint&&waypoint->kind==ObjectKind::Waypoint,"Ahto arrival marker");
        auto from=waypoint->pose;
        Position feet{from.x,from.y,from.z};
        check(ground.snap(feet)&&feet.z-from.z>49,"Ahto marker height");
        Campaign city(db,std::move(town),hero,origin,"Test",130);
        Movement clear;
        Navigation nav;
        nav.attach(city,ground,clear);
        ObjectSpawn walker;walker.pose=from;
        auto& actor=*city.get(city.add(walker));
        Pose to=from;to.x+=2;to.z=feet.z;
        actor.pose.z-=1;
        check(!city.advance(actor,to,.16f),"Off-stage actor jumped to nearest floor");
        actor.pose=from;
        check(city.advance(actor,to,.16f)&&std::abs(actor.pose.z-feet.z)<.01f&&
              actor.pose.x>from.x,"Walker stranded at arrival marker");
    }
    // This trigger's authored Z is 7.5 m above the only floor. Crossing
    // its footprint on the actual walkmesh must run the map script.
    {
        auto ruins=load_module(root,"danm15",db.get());
        auto ground=load_walk(*db,ruins.area);
        auto zone=ruins.find("dan15_trig05");
        Position feet{147,184,0};
        check(zone&&ground.snap(feet)&&zone->contains(feet.x,feet.y)&&
              zone->pose.z-feet.z>7,"Ruins trigger geometry");
        Campaign tomb(db,std::move(ruins),hero,origin,"Test",130);
        tomb.code="danm15";
        tomb.begin();
        tomb.move_to(feet.x,feet.y,feet.z,0);
        check(tomb.story.quests["dan_ruins"]==20&&tomb.story.numbers["dan_bastila_zone"]==4,
              "Ruins map trigger above walkmesh");
    }
    // A race announcer has both a personal dialogue and a post-race
    // sequence owned by the stage. The latter takes priority on the stage.
    Campaign race(db,load_module(root,"tar_m03af",db.get()),hero,origin,"Test",130);
    auto announcer=race.find("RaceAnnoun031"),stage=race.find("converse");
    check(announcer&&stage,"Announcement objects");
    ncs::Call speech;
    speech.name="ActionStartConversation";
    speech.id=static_cast<std::uint16_t>(race.actions.find(speech.name));
    speech.self=announcer;speech.args={V::obj(stage),V::string("")};
    race.dispatch(speech);race.begin();
    check(race.talk.owner==stage&&race.talk.data.resref=="tar03_brejik031","Staged announcement dialogue");
    ObjectSpawn friend_actor;friend_actor.kind=ObjectKind::Creature;
    auto ally_id=race.add(friend_actor);
    race.story.available[6]=ally_id;race.story.party.push_back(ally_id);
    ncs::Call dismiss;
    dismiss.name="RemovePartyMember";dismiss.self=ally_id;dismiss.result=ncs::Kind::Int;
    dismiss.args={V::integer(6)};
    check(race.dispatch(dismiss).i&&race.get(ally_id)->active&&!race.party_member(ally_id),
          "Scripted departure lost the on-stage actor");
    race.talk.cursor.active=false;
    race.story.party.push_back(ally_id);
    dismiss.self=Campaign::area;
    check(race.dispatch(dismiss).i&&!race.get(ally_id)->active&&!race.party_member(ally_id)&&
          race.story.available.at(6)==ally_id,"Dismissal preserves available companion off stage");
    dismiss.name="AddAvailableNPCByTemplate";
    dismiss.args.push_back(V::string("p_mission"));
    check(!race.dispatch(dismiss).i&&race.story.available.at(6)==ally_id,"Duplicate companion registration");
    // A rescue script can temporarily hand the protagonist role to a
    // stored, inactive companion. The ordinary leader switch cannot.
    dismiss.name="SetPartyLeader";dismiss.args={V::integer(6)};
    check(!race.dispatch(dismiss).i&&race.main_pc()==Campaign::player,"Leader switched off stage");
    dismiss.name="SwitchPlayerCharacter";
    check(race.dispatch(dismiss).i&&race.main_pc()==ally_id&&race.leader==ally_id&&
          !race.get(Campaign::player)->active&&race.get(ally_id)->active,"Rescuer did not take control");
    ncs::Call inspect;
    inspect.name="GetFirstPC";inspect.self=Campaign::area;inspect.result=ncs::Kind::Object;
    check(race.dispatch(inspect).object==ally_id,"Rescuer not visible to scripts");
    const auto recovered=race.add_item(ally_id,"g_i_medeqpmnt01");
    check(recovered&&race.get(recovered)->owner==ally_id,"Rescuer inventory");
    race.get(recovered)->plot=true;
    dismiss.args={V::integer(-1)};
    check(race.dispatch(dismiss).i&&race.main_pc()==Campaign::player&&race.leader==Campaign::player&&
          !race.get(ally_id)->active&&race.get(Campaign::player)->active&&
          race.get(recovered)->owner==Campaign::player,"Release did not restore protagonist and inventory");
    // The scripted Sith enter a late-game speaker volume during the
    // opening duel. They must not queue the player's return dialogue.
    Campaign forge(db,load_module(root,"sta_m45aa",db.get()),hero,origin,"Test",130);
    auto crossing=forge.find("k45_init_carth"),sith=forge.find("sta45a_Sith01");
    check(crossing&&sith&&forge.find("sta_invis_bastila"),"Forge speaker trigger inputs");
    auto& script=forge.get(crossing)->on_enter;
    forge.talk.cursor.active=forge.talk.paused=true;
    forge.run(script,crossing,{sith});
    check(forge.faults.empty()&&!forge.pending(),"NPC interrupted an active conversation");
    forge.talk={};
    ncs::Call pursuit;
    pursuit.name="ActionMoveToObject";pursuit.self=sith;
    pursuit.id=static_cast<std::uint16_t>(forge.actions.find(pursuit.name));
    pursuit.args={V::obj(forge.leader),V::integer(1),V::real(13.f)};
    for(int turn=0;turn<300;++turn){
        forge.now+=6;forge.dispatch(pursuit);
    }
    check(forge.pending()==1,"Renewed pursuit built up behind a closed door");
    pursuit.args[2]=V::real(1.5f);
    forge.dispatch(pursuit);
    check(forge.pending()==2,"Distinct scripted movement must follow a chase");
    ncs::Call clear;
    clear.name="ClearAllActions";clear.self=sith;
    clear.id=static_cast<std::uint16_t>(forge.actions.find(clear.name));
    forge.dispatch(clear);
    check(!forge.pending(),"Clearing movement commands");
    forge.run(script,crossing,{sith});
    check(forge.faults.empty()&&forge.pending(),"Idle speaker lost its conversation");
    // These turrets are ordinary ranged creatures with a stationary model.
    Campaign deck(db,load_module(root,"sta_m45ab",db.get()),hero,origin,"Test",130);
    auto turret=deck.get(deck.find("sta_turret16"));
    check(turret&&turret->walk_rate!=1&&deck.stationary(*turret),"Fixed platform appearance");
    auto base=turret->pose;
    auto turretGoal=base;turretGoal.x+=10;
    check(!deck.advance(*turret,turretGoal,1)&&d(turret->pose,base)==0,
          "Gun platform moved toward a covered target");
    check(!deck.stationary(*deck.get(deck.leader)),"Player movement blocked by turret check");
    // The remote camera controller queues a resume after Malak's lightning.
    // A spell cylinder accidentally starting at the world origin kills that
    // controller, leaving the conversation permanently paused.
    {
        Campaign scene(db,load_module(root,"sta_m45ac",db.get()),hero,origin,"Test",130);
        scene.code="sta_m45ac";
        scene.begin();
        auto camera=scene.find("sta45c_cutscene2"),target=scene.find("sta_jedivic1");
        check(camera&&target,"Missing command center actors");
        const int before=scene.get(camera)->hp;
        scene.talk.owner=camera;
        scene.talk.cursor.active=true;
        scene.run("k_psta_malaklght",camera,{});
        bool paused=false;
        for(int step=0;step<205;++step){
            scene.tick(.05f);
            paused|=scene.talk.paused;
        }
        check(paused&&!scene.talk.paused&&scene.faults.empty()&&scene.get(camera)&&
              scene.get(camera)->hp==before&&(!scene.get(target)||scene.get(target)->dying),
              "Lightning interrupted the command center conversation");
    }
    // A companion can lead the transition from Deck 2. The command
    // center's area script still needs the protagonist as the entering PC.
    for(const int choice:{1,2}){
        Campaign throne(db,Module{},hero,origin,"Test",130);
        throne.code="sta_m45ab";
        throne.story.numbers["g_finalchoice"]=choice;
        auto droid=throne.add(throne.module.spawn(ObjectKind::Creature,"p_t3m4",db.get()));
        throne.story.party.push_back(droid);
        throne.leader=droid;
        throne.input_after=1.1; // Hold the elevator scene during the delayed spawns.
        throne.enter_module(load_module(root,"sta_m45ac",db.get()),"sta_m45ac","STA45C_WAY_45B");
        check(throne.leader==droid,"Area arrival forced an unexpected party leader");
        for(int step=0;step<10;++step)throne.tick(.1f);
        check(throne.story.flags["sta_bastsith"]&&throne.faults.empty(),
              "Companion-led transition missed the command center arrival");
        for(const auto tag:{"sta_sith1","sta_sith2","sta_sith3"})
            check(bool(throne.find(tag))==(choice==1),"Wrong command center Sith contingent");
        check(bool(throne.find("sta_bastila"))==(choice==2),"Wrong command center Bastila branch");
        if(choice==1){
            auto gate=throne.get(throne.find("k45_door_bast2"));
            auto entry=throne.get(throne.find("k45_init_sith"));
            check(gate&&entry,"Missing Sith chamber trigger or gate");
            throne.run(entry->on_enter,entry->id,{droid});
            check(gate->locked,"The Sith challenge did not seal the second door");
            for(const auto tag:{"sta_sith1","sta_sith2","sta_sith3"})
                throne.damage(throne.find(tag),10000,droid);
            check(!gate->locked&&throne.story.numbers["sta_sith_dead"]==3&&throne.faults.empty(),
                  "The three death scripts did not release the Sith chamber");
        }
    }
}
