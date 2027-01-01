// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.hpp"
#include "save_slots.hpp"
#include "campaign.hpp"
#include "appearance.hpp"
#include <chrono>
#include <fstream>
#include <iterator>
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

// Generate earlier wire formats independently of the loader. The slot has
// no cached modules yet, so all entity records are in the active area.
void test_legacy_saves(std::shared_ptr<const k1::Resources> db,const fs::path& slot) {
    using namespace k1;
    auto original=Campaign::restore(db,slot);
    const std::string scene="fixture_stage";
    const std::string marker="fixture_dialog_reward";
    for(auto& [id,e]:original->entities){
        e.staged_area=scene;
        e.surrendered=(id%2)!=0;
        e.animation_start=12345.625;
        e.animation_rate=1.75f;
        e.animation_loop=true;
        e.reset_at=345.625;
        e.last_damage=87;
        e.last_damage_type=2048;
        e.last_attack_action=13;
    }
    original->tutorials={13,24,31};
    original->selected_planet=0;
    original->peaceful=3.25f;
    original->button_mash_check=2;
    original->sound_variance={{Campaign::player,7.8125f}};
    original->story.dialog_rewards={marker};
    auto path=slot.parent_path()/"version3.k1save";
    original->save(path);
    std::ifstream input(path,std::ios::binary);
    std::string bytes(std::istreambuf_iterator<char>{input},{});
    auto put=[&](std::size_t at,std::uint32_t value){
        for(unsigned j=0;j<4;++j)bytes.at(at+j)=static_cast<char>(value>>(8*j));
    };
    auto write=[&](unsigned version,unsigned release){
        std::uint32_t crc=~0u;
        for(std::size_t i=20;i<bytes.size();++i){
            crc^=static_cast<unsigned char>(bytes[i]);
            for(int j=0;j<8;++j)crc=(crc>>1)^((crc&1u)?0xedb88320u:0u);
        }
        put(8,version);put(12,static_cast<std::uint32_t>(bytes.size()-20));put(16,~crc);
        auto dest=slot.parent_path()/("release"+std::to_string(release)+".k1save");
        std::ofstream(dest,std::ios::binary).write(bytes.data(),static_cast<std::streamsize>(bytes.size()));
        return dest;
    };
    auto load=[&](unsigned version,unsigned release){
        const auto dest=write(version,release);
        auto loaded=Campaign::restore(db,dest);
        require(loaded->story.dialog_rewards.empty() && loaded->story.quests==original->story.quests &&
                loaded->story.party==original->story.party && loaded->story.visited==original->story.visited &&
                loaded->entities.size()==original->entities.size() && loaded->pending()==original->pending() &&
                loaded->now==original->now && loaded->rng==original->rng,"Legacy campaign state lost");
        require(loaded->selected_planet==0 &&
                (release>=42?loaded->tutorials==original->tutorials:loaded->tutorials.empty()) &&
                (release>=41?loaded->sound_variance==original->sound_variance:loaded->sound_variance.empty()) &&
                loaded->automap.discovered(*loaded,loaded->module.map.wx2,loaded->module.map.wy2)==(release>=41) &&
                loaded->peaceful==(release>=44?3.25f:0.f) && loaded->button_mash_check==(release>=44?2:0),
                "Legacy campaign additions decoded incorrectly");
        for(const auto& [id,e]:original->entities){
            const auto& found=loaded->entities.at(id);
            require((version==1?found.staged_area.empty():found.staged_area==scene) &&
                    found.surrendered==(version==2 && e.surrendered) &&
                    found.animation_start==(release>=45?12345.625:0.) &&
                    found.animation_rate==(release>=45?1.75f:1.f) && found.animation_loop==(release>=45) &&
                    found.reset_at==(release>=41?345.625:0.) && found.last_damage==87 && found.last_attack_action==13 &&
                    found.last_damage_type==(release>=41?2048:7) &&
                    found.inventory==e.inventory && found.xp==e.xp && found.credits==e.credits &&
                    found.flags==e.flags,"Legacy entity state lost");
        }
        loaded->save(dest);
        std::ifstream backup(save_backup(dest),std::ios::binary);
        require(std::string(std::istreambuf_iterator<char>{backup},{})==bytes,"Legacy backup changed");
        require(Campaign::restore(db,dest)->story.quests==original->story.quests,"Legacy save upgrade failed");
    };
    auto at=bytes.find(marker);
    require(at!=bytes.npos && at>=8,"Missing test reward");
    bytes.erase(at-8,marker.size()+8); // set count, string length, value
    load(2,46);
    auto erase_records=[&](const std::string& key,std::size_t before,std::size_t count){
        std::size_t cursor=20;
        for(std::size_t i=0;i<original->entities.size();++i){
            auto pos=bytes.find(key,cursor);
            require(pos!=bytes.npos && pos>=before,"Missing legacy record field");
            cursor=pos-before;
            bytes.erase(cursor,count);
        }
        require(bytes.find(key)==bytes.npos,"Ambiguous legacy record field");
    };
    erase_records(scene,4,scene.size()+5); // string length, value, surrender flag
    load(1,45);
    // Remove the little-endian animation start, rate and loop flag.
    erase_records(std::string("\0\0\0\0\xd0\x1c\xc8\x40\0\0\xe0\x3f\x01",13),0,13);
    load(1,44);
    rejects([&]{Campaign::restore(db,write(2,90));}); // v1 layout under a v2 header
    bytes.resize(bytes.size()-1);
    rejects([&]{Campaign::restore(db,write(1,91));}); // partial recovery fields with a valid checksum
    bytes.resize(bytes.size()-7); // no recovery counters in 0.4.2 and 0.4.3
    load(1,42);
    const std::string tutorials("\x03\0\0\0\x0d\0\0\0\x18\0\0\0\x1f\0\0\0",16);
    at=bytes.find(tutorials);
    require(at!=bytes.npos,"Missing saved tutorials");
    bytes.erase(at,tutorials.size());
    // A zero planet index and a zero tutorial count share the same four
    // bytes. Decode the rest of the layout before accepting either form.
    bytes.insert(at,4,'\0');
    original->tutorials.clear();
    load(1,43);
    bytes.erase(at,4);
    load(1,41);
    bytes.push_back('\0');
    rejects([&]{Campaign::restore(db,write(1,92));}); // unexplained suffix
    bytes.pop_back();
    at=bytes.rfind(std::string("\0\0\xfa\x40",4)); // sound variance and fog tail
    require(at!=bytes.npos && at>=8,"Missing saved sound variance");
    bytes.resize(at-8);
    erase_records(std::string("\0\0\0\0\0\x9a\x75\x40",8),25,33); // encounter fields ending with reset_at
    erase_records(std::string("\0\x08\0\0\x0d\0\0\0",8),0,4); // damage type preceding attack action
    load(1,40);
}

// A queued location and a delayed action own different engine values.
// Keep them suspended across several collections and an on-disk restore.
void test_saved_handles(std::shared_ptr<const k1::Resources> db,const fs::path& slot) {
    using namespace k1;
    using V=ncs::Value;
    auto world=Campaign::restore(db,slot);
    const auto actor=Campaign::player;
    auto make=[&](const char* name,std::vector<V> args) {
        ncs::Call c;
        c.id=static_cast<std::uint16_t>(world->actions.find(name));
        c.self=actor;c.name=name;c.args=std::move(args);
        c.result=world->actions.at(c.id).result;c.supplied=c.args.size();
        return c;
    };
    auto& pc=*world->get(actor);
    pc.on_spell.clear();
    pc.pose.x=12;
    auto location=make("GetLocation",{V::obj(actor)});
    world->dispatch(make("ActionJumpToLocation",{world->dispatch(location)}));
    pc.pose.x=17;

    // The NCS program suspends for one second and then jumps to the
    // captured location, signals SpellCastAt, and adds temporary HP.
    ncs::Bytes code={'N','C','S',' ','V','1','.','0','B',0,0,0,0};
    auto emit=[&](std::initializer_list<std::uint8_t> bytes) {
        code.insert(code.end(),bytes.begin(),bytes.end());
    };
    auto call=[&](const char* name,std::uint8_t count) {
        auto index=world->actions.find(name);
        require(index>=0,"Missing suspended action command");
        emit({5,0,static_cast<std::uint8_t>(index>>8),static_cast<std::uint8_t>(index),count});
    };
    emit({4,4,0,0,0,0, 4,6,0,0,0,0, 4,3,0,0,0,7});
    call("EffectTemporaryHitpoints",1);
    emit({4,3,0,0,0,2, 4,3,0,0,0,1, 4,3,0,0,0,17, 4,6,0,0,0,0});
    call("EventSpellCastAt",3);
    emit({4,6,0,0,0,0, 4,6,0,0,0,0});
    call("GetLocation",1);
    emit({44,16,0,0,0,0,0,0,0,28, 29,0,0,0,0,23}); // Save seven words, skip callback.
    call("JumpToLocation",1);
    call("SignalEvent",2);
    call("ApplyEffectToObject",4);
    emit({32,0, 4,4,63,128,0,0});
    call("DelayCommand",2);
    emit({27,0,255,255,255,228, 32,0});
    require(code.size()<256,"Test program size");
    code[12]=static_cast<std::uint8_t>(code.size());
    ncs::VM(world->actions).run(code,actor,[&](const ncs::Call& c){return world->dispatch(c);});
    pc.pose.x=19;
    const auto heal=make("EffectHeal",{V::integer(1)});
    const auto event=make("EventUserDefined",{V::integer(77)});
    const auto spell=make("EventSpellCastAt",{V::obj(actor),V::integer(23),V::integer(1)});
    // More temporaries of each kind than a saved table can hold.
    for(int batch=0;batch<65;++batch) {
        for(int i=0;i<1024;++i) {
            world->dispatch(heal);
            world->dispatch(location);
            world->dispatch(event);
            world->dispatch(spell);
        }
        world->magic.tick(*world,.001f);
    }
    auto path=slot.parent_path()/"handles.k1save";
    world->save(path);
    require(fs::file_size(path)<fs::file_size(slot)+128*1024,"Dead engine values bloated the save");
    world=Campaign::restore(db,path);
    world->tick(.1f);
    require(world->get(actor)->pose.x==12,"Lost queued location");
    for(int i=0;i<10;++i)world->tick(.1f);
    require(world->get(actor)->pose.x==17 && world->magic.stats(actor).temporary_hp==7 &&
            world->dispatch(make("GetLastSpell",{})).i==17,"Lost suspended effect, event or location");
}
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
    if(fs::exists(root/"modules"/"tar_m09aa.rim") && fs::exists(root/"modules"/"tar_m02ae.rim")){
        // The droid's spawn script installs a permanent shield. Leaving
        // the base and saving elsewhere must not bypass that encounter.
        auto base=load_module(root,"tar_m09aa",db.get());
        Campaign visit(db,base,pc,start,"Shield test",appearance.player(start.profession,start.gender));
        visit.code="tar_m09aa";
        visit.begin();
        auto droid=visit.find("tar09_shielddrd");
        require(droid && visit.magic.count(droid)==2 && visit.magic.absorb(droid,5,4096)==0,
                "Missing Taris droid shield");
        using V=ncs::Value;
        auto cmd=[&](const char* name,std::vector<V> args){
            ncs::Call c;
            c.id=static_cast<std::uint16_t>(visit.actions.find(name));
            c.self=droid;c.name=name;c.args=std::move(args);
            c.result=visit.actions.at(c.id).result;c.supplied=c.args.size();
            return visit.dispatch(c);
        };
        auto bonus=cmd("EffectTemporaryHitpoints",{V::integer(8)});
        cmd("ApplyEffectToObject",{V::integer(1),bonus,V::obj(droid),V::real(.5f)});
        require(visit.magic.stats(droid).temporary_hp==8,"Temporary NPC bonus missing");
        // Repeated scene changes retire temporary creature copies and
        // their equipment. A live actor with the same tag must survive.
        ObjectSpawn sample;
        sample.kind=ObjectKind::Creature;
        sample.tag="test_listener";sample.faction=5;
        sample.hp=sample.max_hp=10;
        sample.pose={3550,2900};
        auto old=visit.add(sample);
        auto old_item=visit.add_item(old,"g_w_shortswrd01");
        auto live=visit.add(sample);
        auto live_item=visit.add_item(live,"g_w_shortswrd01");
        require(old_item&&live_item,"Test listener did not receive a weapon");
        for(auto id:{old,live}){
            visit.listening[id]=true;
            visit.patterns[id][17]="test_pattern";
        }
        visit.get(live)->reputation[3]=27;
        visit.get(live)->last_user=old;
        visit.remove(old);
        visit.enter_module(load_module(root,"tar_m02ae",db.get()),"tar_m02ae","");
        visit.magic.tick(visit,.25f);
        require(!visit.get(droid)&&visit.magic.count(droid)==3,"Cached NPC lost its effects");
        const auto other=dir.root/"cached.k1save";
        visit.save(other);
        auto reloaded=Campaign::restore(db,other);
        reloaded->magic.tick(*reloaded,.5f);
        reloaded->enter_module(std::move(base),"tar_m09aa","");
        require(!reloaded->entities.count(old)&&!reloaded->entities.count(old_item)&&
                !reloaded->patterns.count(old)&&!reloaded->listening.count(old),
                "Deleted scene records survived save and re-entry");
        auto actor=reloaded->get(live);
        require(actor&&actor->last_user==old&&!reloaded->get(actor->last_user)&&
                actor->faction==5&&actor->reputation.at(3)==27&&
                reloaded->find(sample.tag)==live&&reloaded->owned(live,"g_w_shortswrd01")==live_item&&
                reloaded->get(live_item)->owner==live&&reloaded->listening.at(live)&&
                reloaded->patterns.at(live).at(17)=="test_pattern","Surviving object identity changed");
        sample.pose.x=3500;
        auto witness=reloaded->add(sample);
        require(witness>live_item,"Recycled a retired handle");
        ncs::Call jump;
        jump.name="ActionJumpToObject";jump.self=witness;
        jump.id=static_cast<std::uint16_t>(reloaded->actions.find(jump.name));
        jump.args={V::obj(live),V::integer(1)};
        reloaded->dispatch(jump);
        auto queued=dir.root/"reentry.k1save";
        reloaded->save(queued);
        reloaded=Campaign::restore(db,queued);
        reloaded->tick(.25f);
        require(reloaded->get(witness)&&reloaded->get(witness)->pose.x==3550,
                "Queued action lost the original scene actor");
        require(reloaded->get(droid)&&reloaded->magic.count(droid)==2&&
                !reloaded->magic.stats(droid).temporary_hp&&reloaded->magic.absorb(droid,5,4096)==0,
                "Cached shield or temporary expiry changed after restore");
        reloaded->remove(droid);
        reloaded->magic.tick(*reloaded,.25f);
        require(!reloaded->magic.count(droid),"Deleted NPC retained its effects");
    }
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
    g.story.dialog_rewards.insert("q:roundtrip:7:12");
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
    {
        auto folder=dir.root/"picker";
        SaveSlots picker;
        require(!SaveSlots::any(folder)&&!picker.newest(db,folder),"Empty continue menu");
        auto manual=SaveSlots::path(folder,3),automatic=SaveSlots::path(folder,0);
        g.save(manual);
        require(SaveSlots::any(folder)&&picker.newest(db,folder)==3&&picker.inspect(db,folder,3).usable&&
                picker.inspect(db,folder,3).label.find("Save test")!=std::string::npos,
                "Native slot details");
        g.save(automatic);
        fs::last_write_time(manual,fs::last_write_time(automatic)-std::chrono::seconds(5));
        require(picker.newest(db,folder)==0,"Continue skipped newer autosave");
        fs::rename(automatic,save_backup(automatic));
        require(picker.newest(db,folder)==0&&picker.inspect(db,folder,0).usable&&
                picker.inspect(db,folder,0).label.find("Backup")!=std::string::npos,"Backup preview");
        fs::last_write_time(save_backup(automatic),fs::last_write_time(manual)-std::chrono::seconds(10));
        std::ofstream(automatic)<<"partial";
        require(picker.newest(db,folder)==3,"Interrupted autosave hid a newer manual save");
        std::ofstream(manual,std::ios::trunc)<<"incomplete";
        require(picker.newest(db,folder)==0,"Continue should use the only intact backup");
        picker.clear();
        require(picker.inspect(db,folder,3).present&&!picker.inspect(db,folder,3).usable&&
                !picker.inspect(db,folder,4).present,"Unavailable save mistaken for empty");
    }
    test_legacy_saves(db,slot);
    test_saved_handles(db,slot);
    auto restored=Campaign::restore(db,slot);
    require(restored->story.numbers==g.story.numbers && restored->story.quests==g.story.quests &&
            restored->story.dialog_rewards==g.story.dialog_rewards &&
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
    g.get(locker)->target=Campaign::player;
    require(g.can_save(),"Noncombat placeable target blocked saving");
    g.get(locker)->target=0;
    player.target=locker;
    require(!g.can_save(),"Combat must block saving");
    rejects([&]{g.save(slot);});
    player.target=0;
    player.credits=73;
    g.save(slot);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==73,"Slot replacement failed");
    const auto backup=save_backup(slot);
    require(fs::exists(backup),"Missing previous generation");
    auto set_version=[](const fs::path& path,std::uint32_t version){
        std::fstream file(path,std::ios::in|std::ios::out|std::ios::binary);
        file.seekp(8);
        for(unsigned i=0;i<4;++i)file.put(static_cast<char>(version>>(8*i)));
        require(bool(file),"Cannot set test format version");
    };
    set_version(slot,native_save_version+1);
    rejects([&]{g.save(slot);});
    rejects([&]{Campaign::restore(db,slot);});
    set_version(slot,native_save_version);
    set_version(backup,native_save_version+1);
    rejects([&]{g.save(slot);});
    set_version(backup,native_save_version);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==73&&
            Campaign::restore(db,backup)->get(Campaign::player)->credits==21,"Newer generation overwritten");
    // The header version is outside the checksum. A mismatched schema
    // keeps its valid checksum but must not displace a playable backup.
    set_version(slot,2);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==21,"Schema recovery failed");
    g.save(slot);
    require(Campaign::restore(db,backup)->get(Campaign::player)->credits==21,"Unplayable backup rotated");
    fs::remove(slot);
    require(Campaign::restore(db,slot)->get(Campaign::player)->credits==21,"Interrupted rotation recovery failed");
    g.save(slot);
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
    g.fades.push_back({g.now,0,0,0,0,true});
    g.fades.push_back({g.now+50,0,0,0,0,true});
    g.enter_module(std::move(next),"end_m01ab","");
    require(g.fades.size()==1&&!g.fades.front().fade_out&&g.fades.front().at<=g.now&&
            g.fades.front().seconds<1,"Previous area left the screen black");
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
