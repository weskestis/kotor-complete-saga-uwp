// SPDX-License-Identifier: GPL-3.0-or-later
#include "animation.hpp"
#include "appearance.hpp"
#include "campaign.hpp"
#include "combat_view.hpp"
#include "cinematic.hpp"
#include "materials.hpp"
#include "walk.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {
void require(bool condition,const char* why) {
    if(!condition) throw std::runtime_error(why);
}
}
void test_combat_view_pc(const std::filesystem::path& root) {
    using namespace k1;
    auto db=std::make_shared<Resources>(root);
    const auto rules=load_rules(*db);
    const auto origin=rules.choices.front();
    auto hero=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign game(db,{},hero,origin,"Tester",0);
    const std::vector<Id> actors{Campaign::player,game.add({}),game.add({})};
    const std::vector<ModelSpec> specs{
        {"pmbam","","pmhc01","","w_lghtsbr_001"},
        {"pmbam","","pmhc01","","w_lghtsbr_002"},
        {"pmbam","","pmhc01","","w_blstrpstl_001"}};
    Geometry scene;
    append_models(scene,*db,{{specs[0],{}},{specs[1],{{0,1.6f,0},3.14159265f}},
                              {specs[2],{{0,-5,0}}}});
    CombatView combat;
    combat.prepare(*db,scene,specs,actors);
    require(combat.footstep(4,10,0)=="fs_metal_soft1" && combat.footstep(3,10,0)=="fs_metal_droid1" &&
            combat.footstep(4,3,4)=="fs_grass2" && combat.footstep(4,13,2)=="fs_puddle3" &&
            combat.footstep(4,-1,0).empty(),"Floor material and appearance select the footstep");
    auto heard=[&](const char* ref) {
        return std::count(game.sound_queue.begin(),game.sound_queue.end(),ref);
    };
    require(scene.textures.count("w_lsabreblue01") && scene.textures.count("w_lsabrered01") &&
            scene.textures.count("fx_laser_01"),"Weapon and projectile textures");
    {
        Campaign trial(db,{},hero,origin,"Tester",0);
        auto& user=trial.entities.at(trial.leader);
        user.skills[6]=user.skills[1]=8;
        auto rig=scene.rigs.front().motion.get();
        trial.animation_duration=[&](Id,int id,float speed,float requested){
            return script_duration(rig,id,speed,requested);
        };
        const auto action=[&](ObjectKind kind,const char* clip){
            ObjectSpawn lock;
            lock.kind=kind;lock.pose=user.pose;
            lock.locked=kind!=ObjectKind::Trigger;
            lock.trap=lock.trap_disarmable=!lock.locked;
            auto id=trial.add(lock);
            auto& item=trial.entities.at(id);
            item.trap_known=lock.trap;
            user.anim_time=0;
            require(lock.trap?trial.interact(id):trial.unlock(id),"Execute skill interaction");
            Instance pose;
            require(!item.locked&&!item.trap&&user.anim_time==rig->duration(clip)&&
                    script_animation(rig,user.animation,user.animation_rate,.1f,pose)&&
                    pose.clip==clip&&!pose.loop,"Skill takes effect immediately with original hand animation");
            item.locked=true;user.animation=104;user.anim_time=.7f;
            require(trial.unlock(id)&&user.animation==104&&user.anim_time==.7f,
                    "A security check cannot interrupt a running script animation");
        };
        action(ObjectKind::Door,"unlockdr");
        action(ObjectKind::Placeable,"unlockcntr");
        action(ObjectKind::Trigger,"disablemine");
    }
    const auto reset=scene.instances;
    auto frame=[&](double time) {
        game.now=time;
        std::copy(reset.begin(),reset.end(),scene.instances.begin());
        for(auto& i:scene.instances) i.clip="pause1";
        combat.pose(game,scene,actors,specs);
    };
    auto& p=scene.instances[0];
    auto& victim=scene.instances[1];
    auto& gun=scene.instances[2];
    {
        const auto& rig=*scene.rigs.front().motion;
        MotionState cursor;
        std::vector<Bone> bones(rig.count());
        Instance idle;
        idle.clip="listen";idle.clipTime=.4f;
        rig.sample(idle,.4f,cursor,bones.data());
        Bone before,after;
        require(rig.anchor_transform("headturn",cursor,before),"Dialogue head pivot");
        idle.headPitch=Cinematic::gaze(1.5f,-.75f);
        rig.sample(idle,.4f,cursor,bones.data());
        require(rig.anchor_transform("headturn",cursor,after),"Dialogue head transform");
        const auto c=std::cos(idle.headPitch),s=std::sin(idle.headPitch);
        for(int k=0;k<3;++k) {
            require(std::abs(after.m[k][3]-before.m[k][3])<1.e-5f &&
                    std::abs(after.m[2][k]-s*before.m[1][k]-c*before.m[2][k])<1.e-5f,
                    "Vertical gaze pivots at the neck");
        }
        Cinematic shot;
        DialogNode reply;
        reply.text="Answer";reply.voice="unused_reply";
        shot.prepare(*db,{});
        shot.begin(reply,{},true);
        shot.set_voice("",0,0);
        idle={};
        shot.perform("PLAYER",false,true,false,.2f,.2f,idle,&rig);
        require(idle.clip=="listen" && !idle.speech.weight,"Silent reply ignores placeholder voice");
        if(std::filesystem::exists(root/"modules"/"tat_m18aa_s.rim") &&
           std::filesystem::exists(root/"lips")) {
            const auto area=load_module(root,"tat_m18aa",db.get());
            const auto dialog=load_dialog(area,*db,"tat18_tusken");
            const auto& line=dialog.entries.front();
            const auto sound=db->sound(line.text_ref);
            require(sound!=line.voice && !sound.empty(),"TLK speech alias");
            shot.begin(line,area);
            shot.set_voice(sound,4.f,0);
            require(shot.speak(.22f,idle) && idle.speech.first==4 && idle.speech.second==7,
                    "Played TLK sound selects the corresponding LIP resource");
        }
    }
    auto bladeLength=[&]() {
        const auto& rig=scene.rigs.front();
        MotionState cursor;
        std::vector<Bone> palette(rig.motion->count());
        rig.motion->sample(p,0,cursor,palette.data());
        float largest=0;
        for(const auto& section:scene.sections) {
            if(section.object!=0 || section.base!="w_lsabreblue01") continue;
            Position start;
            for(unsigned j=0;j<section.count;++j) {
                const auto index=scene.indices.at(section.start+j);
                const auto& link=rig.motion->influences().at(index-rig.first);
                auto point=palette.at(link.nodes[0]).point(scene.vertices.at(index));
                if(j==0) start=point;
                const auto delta=materials::sub(point,start);
                largest=std::max(largest,std::sqrt(materials::dot(delta,delta)));
            }
        }
        return largest;
    };
    frame(0);
    require(p.clipTime>=0 && victim.clipTime>=0 && p.clipTime!=victim.clipTime,
            "Idle characters have independent blink phases");
    const auto phaseBefore=p.clipTime;
    combat.prepare(*db,scene,specs,actors);
    frame(0);
    require(p.clipTime==phaseBefore,"Idle motion survives an equipment refresh");
    auto& heroActor=game.entities.at(actors[0]);
    const auto hp=heroActor.hp;
    heroActor.hp=1;
    frame(.2);
    require(p.clip=="pauseinj","Wounded character idle");
    heroActor.hp=hp;
    frame(0);
    require(p.weaponClip=="off" && bladeLength()<.001f,"Idle lightsaber blade");
    game.entities.at(actors[0]).target=actors[1];
    combat.strike(actors[0],actors[1],1,false,false,1);
    frame(1.1);
    require(p.weaponClip=="powerup" && p.clip=="c2a1" && !p.loop && bladeLength()<.3f,"Melee attack and activation");
    require(victim.clip=="c2d1" && victim.clipTime==p.clipTime && victim.weaponClip=="powerup",
            "Defender starts the paired reaction at the same time");
    frame(1.32);
    require(!p.bursts.empty() && heard("cb_ls_clash1")==1,"Defender's first authored contact");
    combat.prepare(*db,scene,specs,actors);
    frame(2.28);
    require(heard("cb_ls_powerup")==2 && heard("cb_ls_swingshrt1")==1 && heard("cb_ls_hitsoft1")==1 &&
            heard("cb_ls_clash1")==2,
            "Saber cues survive equipment refresh");
    require(p.weaponClip=="powered" && p.bursts.size()>=2 && victim.clip=="c2d1" &&
            bladeLength()>.95f,"Timed melee hit");
    combat.strike(actors[0],actors[1],4,false,false,4);
    frame(4.94);
    require(p.clip=="c2a2" && p.bursts.empty() && victim.clip=="c2p2","Melee variant and parry");
    game.entities.at(actors[0]).target=0;
    frame(6.25);
    require(p.weaponClip=="powerdown","Blade deactivation");
    combat.strike(actors[2],actors[1],1,true,false,7);
    frame(7.31);
    require(p.weaponClip=="off" && gun.clip=="b5a1" && gun.bursts.size()==2,"Ranged attack");
    const auto& bolt=gun.bursts.back();
    require(bolt.texture=="fx_laser_01" && bolt.start.y<bolt.end.y &&
            bolt.color.x>bolt.color.z && bolt.size>0,"PC ammunition model");
    materials::Particles particles;
    particles.draw(scene.emitters,scene.instances,{1,-8,1},{1,0,0},{0,0,1},{0,1,0},1);
    require(particles.vertices.size()>=12 && particles.draws.size()>=2,"Ranged sprite geometry");
    for(auto& v:particles.vertices)
        require(std::isfinite(v.position.x+v.position.y+v.position.z),"Invalid projectile vertex");
    combat.visual(actors[1],1019,0,8);
    frame(8.14);
    require(heard("cb_ls_powerdown")==2 && heard("cb_sh_blast1")==1 && heard("cb_ht_blastleth1")==1 &&
            heard("v_imp_heal")==1,"Ranged and spell sounds trigger once");
    require(!victim.bursts.empty() && victim.bursts.front().texture=="fx_white","Healing effect");
    frame(12);
    require(victim.bursts.empty() && gun.bursts.empty() && p.bursts.empty(),"Expired effects");
    combat.visual(actors[1],1021,0,12,actors[0]);
    frame(12.17);
    require(victim.bursts.size()>=10 && victim.bursts.front().texture=="fx_lightning" &&
            victim.field.texture=="fx_tex_07" && scene.textures.count("fx_lightning"),
            "Force lightning visual using the script constant");
    using V=ncs::Value;
    const auto call=[&](std::string_view name,std::vector<V> args) {
        const auto id=game.actions.find(name);
        require(id>=0,"Missing scripted visual test command");
        const auto& meta=game.actions.at(static_cast<std::size_t>(id));
        ncs::Call c;
        c.id=static_cast<std::uint16_t>(id);c.name=meta.name;c.result=meta.result;
        c.self=actors[0];c.args=std::move(args);c.supplied=c.args.size();
        return game.dispatch(c);
    };
    {
        int events=0;
        game.magic.visual=[&](Id target,int visual,float duration,Id source){
            require(target==actors[2]&&duration==0&&visual==4036+events&&source==actors[events],
                    "Wrong Force failure cue or caster");
            ++events;
            combat.visual(target,visual,duration,12.18,source);
        };
        for(auto fx:{call("EffectForceFizzle",{}),call("EffectForceResisted",{V::obj(actors[1])})})
            call("ApplyEffectToObject",{V::integer(0),fx,V::obj(actors[2]),V::real(0.f)});
        game.magic.visual={};
        frame(12.21);
        require(events==2&&gun.field.texture=="fx_tex_04","Force failure visual missing");
    }
    const auto beam=call("EffectBeam",{V::integer(2038),V::obj(actors[2]),V::integer(0),V::integer(0)});
    call("ApplyEffectToObject",{V::integer(1),beam,V::obj(actors[0]),V::real(.5f)});
    frame(12.26);
    require(!p.bursts.empty() && p.bursts.front().texture=="fx_lightning" &&
            p.bursts.front().start.y<-3,"Beam starts at its scripted effector");
    game.magic.tick(game,.6f);
    const auto shield=call("EffectForceShield",{V::integer(6)});
    call("ApplyEffectToObject",{V::integer(1),shield,V::obj(actors[0]),V::real(4.f)});
    frame(12.9);
    require(p.bursts.empty() && p.field.texture=="fx_tex_13" && p.field.color.z>p.field.color.x &&
            scene.textures.count(p.field.texture),"Shield remains after beam expiration");
    game.magic.clear(actors[0]);
    frame(12.95);
    require(p.field.texture.empty(),"Dispel removed the active field");
    combat.lightsaber(actors[0],true);
    frame(13);
    require(p.weaponClip=="powered" && bladeLength()>.95f,"Scripted activation without transition");
    combat.lightsaber(actors[0],true,false,true);
    frame(14);
    require(p.weaponClip=="powerdown","Scripted blade transition");
    game.entities.at(actors[0]).target=actors[1];
    frame(15);
    require(p.weaponClip=="off" && bladeLength()<.001f,"Scripted blade remains off in combat");
    combat.lightsaber(actors[0],false);
    frame(16);
    require(p.weaponClip=="powered","Release scripted blade control");
    game.entities.at(actors[0]).target=0;
    game.entities.at(actors[0]).hp=game.entities.at(actors[0]).max_hp;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clip=="runss" && p.clipTime==0,"Armed running cycle");
    p.origin.y+=.4f;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clip=="runss" && p.clipTime>0 && p.clipTime<.3f,"Stride follows movement distance");
    const auto phase=p.clipTime;
    p.clip="run";
    combat.pose(game,scene,actors,specs);
    require(p.clipTime==phase,"No locomotion advance while stopped");
    combat.strike(actors[2],actors[1],9,true,false,17);
    combat.strike(actors[1],actors[2],1,true,false,17);
    frame(17.52);
    require(!gun.bursts.empty() && gun.bursts.front().texture=="fx_laser_01" &&
            gun.bursts.front().end.y<gun.bursts.front().start.y && victim.bursts.empty(),
            "A reflected shot travels back along the original line of fire");
    frame(17.71);
    require(heard("cb_sh_blast1")==2 && heard("cb_ht_blastleth1")==2 &&
            heard("cb_pa_saber1")==1,"Reflection reuses the projectile and does not fire again");
    game.entities.at(actors[0]).stealth=true;
    frame(18.5);
    require(p.clip=="pausestl" && p.field.opacity<.5f && p.field.texture=="fx_tex_stealth",
            "Stealth changes the resting pose and skin layer");
    game.entities.at(actors[0]).stealth=false;
    game.magic.casting=[&](Id source,Id destination,int spell,const Pose& at){
        combat.cast(source,destination,spell,{at.x,at.y,at.z},game.now);
    };
    Task fake;
    fake.owner=actors[0];fake.type="ActionCastFakeSpellAtObject";
    fake.args={V::integer(49),V::obj(actors[2])};
    game.now=20;
    require(game.magic.task(game,fake),"Fake casting task");
    frame(20.24);
    require(p.clip=="throwsab" && p.thrown.progress<0,"Prepare saber throw");
    frame(21.53);
    require(p.clip=="throwsablp" && std::abs(p.thrown.progress-.5f)<.001f &&
            p.weaponClip=="powered","Saber throw timing from the PC spell table");
    const auto& castingRig=*scene.rigs.front().motion;
    MotionState flight;
    std::vector<Bone> matrices(castingRig.count());
    castingRig.sample(p,0,flight,matrices.data());
    Position hilt;
    require(castingRig.anchor("rightweapon",flight,hilt) && std::abs(hilt.y-5.f)<.01f,
            "Thrown hilt detaches from the right hand and reaches the target");
    for(const auto& section:scene.sections)if(!section.object && section.base=="w_lsabreblue01")
        require(flight.modifiers.empty() || flight.modifiers.at(section.joint.node).opacity!=0,
                "The travelling saber remains visible throughout its flight");
    frame(22.7);
    require(p.clip=="catchsab" && p.thrown.progress<0 && heard("v_useforce")==1,
            "Saber throw ends with a catch");
    auto stun=call("EffectStunned",{});
    call("ApplyEffectToObject",{V::integer(1),stun,V::obj(actors[0]),V::real(1.5f)});
    frame(23.5);
    require(p.clip=="spasm","Stun applies its original incapacitation animation");
    game.magic.clear(actors[0]);
    frame(24);
    require(p.clip!="spasm" && p.field.texture.empty(),"Dispel removes the effect pose");
    {
        const auto& markers=castingRig.events("runss");
        require(!markers.empty() && markers[0].name=="snd_footstep" && markers[0].at>0,
                "Inherited PC animation events");
        const auto floor=load_walk(*db);
        auto& owner=game.entities.at(actors[0]);
        owner.pose.x=15.4248f;owner.pose.y=20.1215f;owner.pose.z=-1.275f;
        owner.appearance=138;
        game.sound_queue.clear();
        p.origin={owner.pose.x,owner.pose.y,owner.pose.z};
        auto step=[&](float dx) {
            p.clip="run";p.origin.x+=dx;
            combat.pose(game,scene,actors,specs,&floor);
        };
        step(0);step(.4f);
        require(!heard("fs_metal_soft1"),"No footsteps before contact");
        step(.8f);step(0);
        require(heard("fs_metal_soft1")==1,"One footstep as the marker passes");
    }
    {
        Appearance look(*db);
        const auto revision=game.model_revision;
        auto disguise=call("EffectDisguise",{V::integer(279)});
        call("ApplyEffectToObject",{V::integer(1),disguise,V::obj(actors[0]),V::real(.7f)});
        auto suit=look.model(game,game.entities.at(actors[0]));
        require(suit.body=="spacesuit01" && suit.head.empty() && game.model_revision>revision,
                "Leviathan space suit overrides the equipped body");
        game.magic.tick(game,1);
        require(game.magic.disguise(actors[0])==-1 && game.model_revision>revision+1,
                "Expired disguises trigger a model refresh");
        Campaign dive(db,load_module(root,"manm28aa",db.get()),hero,origin,"Diver",138);
        dive.code="manm28aa";
        dive.run("k_pman_airlock11",Campaign::player);
        require(dive.magic.disguise(dive.player)==181,"Manaan airlock applies the dive suit");
        dive.enter_module(load_module(root,"manm28ab",db.get()),"manm28ab","from28aw");
        const auto& swimmer=dive.entities.at(dive.player);
        const auto wetsuit=look.model(dive,swimmer);
        require(swimmer.active && !swimmer.removed && wetsuit.body=="watersuit" && wetsuit.head.empty(),
                "Manaan suit remains visible across the airlock transition");
    }
    // The long turquoise blade uses only the specialized blade node type.
    Geometry blades;
    append_model(blades,*db,{"pmbam","","pmhc01","","w_lghtsbr_008"},{});
    unsigned planes=0;
    for(const auto& section:blades.sections) if(section.base=="w_lsabreturq01") ++planes;
    require(planes==4 && blades.textures.count("w_lsabreturq01"),"Alternate blade model");
    const auto testBlade=[&](Geometry& mesh,std::size_t expected) {
        materials::WeaponEffects energy;
        energy.load(mesh);
        require(energy.count()==expected,"One trail per blade, independent of crossed planes");
        auto& pose=mesh.instances.front();
        pose.clip="c2a1";pose.weaponClip="powered";
        auto& motion=*mesh.rigs.front().motion;
        MotionState playback;
        std::vector<Bone> rows(motion.count());
        materials::Particles stream;
        unsigned moving=0;
        for(unsigned i=0;i<90;++i) {
            const float time=i/60.f;
            pose.clipTime=time;
            motion.sample(pose,time,playback,rows.data());
            auto lit=energy.sample(mesh.instances,{1},{1},rows,{0,-4,1},time);
            require(lit[0].strength>.45f && lit[0].inverseRadius2>0,"Blade glow follows active joints");
            stream.vertices.clear();stream.draws.clear();
            energy.trails(stream);
            if(!stream.vertices.empty()) {
                ++moving;
                require(stream.draws.size()<=expected && stream.vertices.size()<=expected*42 &&
                        stream.draws.front().additive,"Bounded additive blade trail");
            }
        }
        require(moving>12,"Swing produces a moving blade trail");
        pose.hideHands=true;
        auto hidden=energy.sample(mesh.instances,{1},{1},rows,{0,-4,1},1.49f);
        stream.vertices.clear();stream.draws.clear();energy.trails(stream);
        require(!hidden[0].strength && stream.vertices.empty(),"Put-away blade has no light or trail");
        pose.hideHands=false;
        pose.weaponClip="off";
        auto dark=energy.sample(mesh.instances,{1},{1},rows,{0,-4,1},1.5f);
        stream.vertices.clear();stream.draws.clear();energy.trails(stream);
        require(!dark[0].strength && stream.vertices.empty(),"No blade light or trail after power down");
    };
    testBlade(blades,1);
    Geometry staff;
    append_model(staff,*db,{"pmbam","","pmhc01","","w_dblsbr_005"},{});
    testBlade(staff,2);
    {
        Campaign exchange(db,{},hero,origin,"Tester",0);
        auto& talk=exchange.talk;
        talk.owner=talk.speaker=exchange.add({});
        talk.data.entries.resize(2);talk.data.replies.resize(1);
        talk.cursor={true,0,{0}};
        auto& option=talk.data.replies[0];
        option.animations={{"PLAYER",10126}};
        option.text="Chosen line";
        option.links.push_back({1,""});
        exchange.stage_replies=true;
        exchange.reply(0);
        require(talk.cursor.answering() && &talk.line()==&option && talk.speaker==exchange.main_pc() &&
                talk.caption==option.text && talk.responses.empty(),"Selected reply changes speaker and caption");
        exchange.reply(0);
        require(!talk.cursor.answering() && talk.cursor.entry==1 && talk.speaker==talk.owner,
                "NPC resumes on completion of chosen line");
    }
}
