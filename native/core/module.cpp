// GOG PC 1.03 module ingestion. See NOTICE-reconstruction.txt.
// References below are swkotor1-reconstruction/src/derived at ac462c8c2cab.
#include "module.hpp"
#include <algorithm>
#include "archive.hpp"
#include "resources.hpp"

namespace k1 {
namespace {
using namespace archive;
namespace fs = std::filesystem;

void index_rim(Module& m, const Bytes& source) {
    const auto b=view(source);
    ensure(sub(b,0,8)=="RIM V1.0","Expected PC RIM V1.0");
    const std::size_t n=u32(b,12), offset=u32(b,16);
    ensure(offset>=120 && n<=65536 && b.size()<=64*1024*1024,"Invalid RIM index");
    const auto table=sub(b,offset,n*32);
    std::size_t left=b.size()-offset-table.size();
    for (std::size_t i=0;i<n;++i) {
        const auto pos=i*32;
        auto ref=lower(field16(table,pos));
        const auto type=u32(table,pos+16);
        const auto start=u32(table,pos+24), size=u32(table,pos+28);
        ensure(!ref.empty() && type<=65535 && start>=offset+table.size() && size && size<=left,
               "Invalid RIM entry");
        left-=size;
        auto raw=sub(b,start,size);
        ensure(m.files.emplace(std::make_pair(ref,static_cast<std::uint16_t>(type)),
                               Bytes(raw.begin(),raw.end())).second,"Duplicate RIM resource");
    }
}

Pose facing(float x,float y,float z,float angle) {
    return {x,y,z,-std::sin(angle),std::cos(angle),0};
}

void items(const Gff& g,ObjectSpawn& o) {
    auto bag=g.list("ItemList");
    auto worn=g.list("Equip_ItemList");
    ensure(bag.size()<=512 && worn.size()<=64,"Oversized inventory");
    // UTCs omit the field for creature gear intended to disappear on
    // death. Lootable items explicitly set Dropable, including disguises.
    const int fallback=o.kind==ObjectKind::Creature?0:1;
    for (auto r:bag)
        o.items.push_back({g.ref(r,"InventoryRes"),0,g.integer(r,"Dropable",fallback)!=0,g.integer(r,"Infinite")!=0});
    for (auto r:worn)
        o.items.push_back({g.ref(r,"EquippedRes"),g.kind(r),g.integer(r,"Dropable",fallback)!=0,false});
}

void creature(const Gff& g,ObjectSpawn& o) {
    auto val=[&](View name,int fallback=0){return g.integer(0,name,fallback);};
    auto script=[&](View name){return g.ref(0,name,false);};
    o.name_ref=g.localized("FirstName",0,true,&o.local_name);
    o.last_name_ref=g.localized("LastName",0,false);
    o.appearance=g.word("Appearance_Type");
    o.gender=val("Gender");
    o.race=val("Race");
    o.subrace=val("SubraceIndex");
    o.portrait=val("PortraitId");
    o.faction=val("FactionID");
    o.alignment=val("GoodEvil",50);
    o.body_variation=val("BodyVariation");
    o.texture_variation=val("TextureVar");
    o.natural_ac=val("NaturalAC");
    o.walk_rate=val("WalkRate");
    o.perception_range=val("PerceptionRange",11);
    o.base_hp=val("HitPoints");
    o.max_hp=val("MaxHitPoints",o.base_hp);
    o.hp=val("CurrentHitPoints",o.base_hp);
    o.max_force=val("ForcePoints");
    o.force=val("CurrentForce",o.max_force);
    o.sound_set=val("SoundSetFile");
    o.challenge=g.number(0,"ChallengeRating");
    o.abilities={val("Str"),val("Dex"),val("Con"),val("Int"),val("Wis"),val("Cha")};
    o.save_bonus={val("FortBonus",val("fortbonus")),val("RefBonus",val("refbonus")),
                  val("WillBonus",val("willbonus"))};
    o.on_heartbeat=script("ScriptHeartbeat");
    o.on_notice=script("ScriptOnNotice");
    o.on_spell=script("ScriptSpellAt");
    o.on_attacked=script("ScriptAttacked");
    o.on_damaged=script("ScriptDamaged");
    o.on_disturbed=script("ScriptDisturbed");
    o.on_end_round=script("ScriptEndRound");
    o.on_end_dialogue=script("ScriptEndDialogu");
    o.on_dialogue=script("ScriptDialogue");
    o.on_spawn=script("ScriptSpawn");
    o.on_rest=script("ScriptRested");
    o.on_death=script("ScriptDeath");
    o.on_user=script("ScriptUserDefine");
    o.on_blocked=script("ScriptOnBlocked");
    auto skills=g.list("SkillList");
    // Three legacy templates retain a 20-entry skill vector. Only the eight
    // rows present in K1's skills.2da belong to this game's character sheet.
    ensure(skills.size()<=20,"Too many K1 skills");
    for (std::size_t i=0;i<std::min(skills.size(),o.skills.size());++i) o.skills[i]=g.integer(skills[i],"Rank");
    for (auto r:g.list("FeatList")) o.feats.push_back(g.integer(r,"Feat"));
    for (auto r:g.list("SpecAbilityList")) o.special_powers.push_back(g.integer(r,"Spell"));
    auto classes=g.list("ClassList");
    ensure(classes.size()<=8,"Too many K1 classes");
    for (auto r:classes) {
        SpawnClass c;
        c.id=g.integer(r,"Class");
        c.level=g.integer(r,"ClassLevel");
        for (auto spell:g.list("KnownList0",false,r)) c.powers.push_back(g.integer(spell,"Spell"));
        o.classes.push_back(std::move(c));
    }
    // 0968-creature_health, 0988-creature_stats_health. UTC stores the
    // current points *before* ability and class bonuses. Preserve the
    // authored deficit instead of starting every recruit already hurt.
    int levels=0,caster_levels=0;
    for(auto& c:o.classes) {
        ensure(c.level>=0 && c.level<=255,"Invalid creature level");
        levels+=c.level;
        if(c.id>=3 && c.id<=5)caster_levels+=c.level;
    }
    auto knows=[&](int id){return std::find(o.feats.begin(),o.feats.end(),id)!=o.feats.end();};
    auto modifier=[&](int slot){return std::clamp(o.abilities[slot],0,255)/2-5;};
    if(levels && o.base_hp>0 && o.base_hp<=32767) {
        int bonus=(knows(124)?2:knows(84)?1:0)+(knows(95)?2:0);
        int deficit=o.base_hp-std::clamp(o.hp,0,o.base_hp);
        o.max_hp=std::max(levels,o.base_hp+modifier(2)*levels)+bonus*levels;
        o.hp=std::max(0,o.max_hp-deficit);
    }
    if(caster_levels && o.max_force>=0 && o.max_force<=32767) {
        int deficit=o.max_force-std::clamp(o.force,0,o.max_force);
        o.max_force=std::max(caster_levels,o.max_force+caster_levels*(modifier(4)+modifier(5)))+
                    (knows(116)?40:0);
        o.force=std::max(0,o.max_force-deficit);
    }
    items(g,o);
}

ObjectSpawn decode_spawn(ObjectKind kind, const std::string& ref, const Gff& g, bool local) {
    using K=ObjectKind;
    ObjectSpawn o;
    o.kind=kind;
    o.resref=ref;
    // Loose KEY resources can be aliases of an original legacy template.
    auto stored=g.ref(0,kind==K::Store ? "ResRef" : "TemplateResRef");
    ensure(!local || stored==ref,"Mismatched object template");
    auto n=[&](View name,int fallback=0){return g.integer(0,name,fallback);};
    auto script=[&](View name){return g.ref(0,name,false);};
    o.tag=g.text(0,"Tag");
    o.plot=n("Plot")!=0;
    o.min_one_hp=n("Min1HP")!=0;
    o.party_interact=n("PartyInteract",1)!=0;
    o.conversation=script("Conversation");
    if (kind==K::Creature) {
        creature(g,o);
        return o;
    }
    const bool long_name=kind==K::Waypoint || kind==K::Trigger || kind==K::Encounter || kind==K::Item;
    o.name_ref=g.localized(long_name?"LocalizedName":"LocName",0,false,&o.local_name);
    o.appearance=n("Appearance");
    o.faction=n("Faction");
    o.type=n("Type");
    o.portrait=n("PortraitId");
    o.active=n("Active",1)!=0;
    o.on_heartbeat=script("OnHeartbeat");
    o.on_user=script("OnUserDefined");
    if (kind==K::Trigger || kind==K::Door || kind==K::Placeable) {
        o.trap=n("TrapFlag")!=0;
        o.trap_once=n("TrapOneShot")!=0;
        o.trap_detectable=n("TrapDetectable")!=0;
        o.trap_disarmable=n("TrapDisarmable")!=0;
        o.trap_type=n("TrapType");
        o.disarm_dc=n("DisarmDC");
        o.detect_dc=n("TrapDetectDC");
        o.key_name=g.text(0,"KeyName",false);
        o.remove_key=n("AutoRemoveKey")!=0;
        o.on_disarm=script("OnDisarm");
        o.on_trap=script("OnTrapTriggered");
        o.on_click=script("OnClick");
    }
    if (kind==K::Door || kind==K::Placeable) {
        o.generic_type=n("GenericType");
        o.animation_state=n("AnimationState");
        o.locked=n("Locked")!=0;
        o.lockable=n("Lockable")!=0;
        o.key_required=n("KeyRequired")!=0;
        o.open_dc=n("OpenLockDC");
        o.close_dc=n("CloseLockDC");
        o.is_static=n("Static")!=0;
        o.usable=n("Useable",kind==K::Door ? 1:0)!=0;
        o.has_inventory=n("HasInventory")!=0;
        o.computer=n("IsComputer")!=0;
        o.base_hp=o.max_hp=n("HP");
        o.hp=n("CurrentHP",o.max_hp);
        o.hardness=n("Hardness");
        o.save_bonus={n("Fort"),n("Ref"),n("Will")};
        o.on_open=script("OnOpen");
        o.on_closed=script("OnClosed");
        o.on_damaged=script("OnDamaged");
        o.on_death=script("OnDeath");
        o.on_lock=script("OnLock");
        o.on_unlock=script("OnUnlock");
        o.on_attacked=script("OnMeleeAttacked");
        o.on_spell=script("OnSpellCastAt");
        o.on_fail_to_open=script("OnFailToOpen");
        o.on_end_dialogue=script("OnEndDialogue");
        o.on_disturbed=script("OnInvDisturbed");
        o.on_used=script("OnUsed");
        items(g,o);
    } else if (kind==K::Trigger) {
        o.on_heartbeat=script("ScriptHeartbeat");
        o.on_enter=script("ScriptOnEnter");
        o.on_exit=script("ScriptOnExit");
        o.on_user=script("ScriptUserDefine");
    } else if (kind==K::Waypoint) {
        o.has_map_note=n("HasMapNote")!=0;
        o.map_note_enabled=n("MapNoteEnabled")!=0;
        o.map_note_ref=g.localized("MapNote",0,false);
    } else if (kind==K::Encounter) {
        o.max_creatures=n("MaxCreatures");
        o.recommended_creatures=n("RecCreatures");
        o.difficulty_index=n("DifficultyIndex",2);
        o.spawn_option=n("SpawnOption");
        o.respawns=n("Respawns");
        o.reset=n("Reset")!=0;
        o.reset_time=n("ResetTime");
        o.player_only=n("PlayerOnly")!=0;
        o.on_enter=script("OnEntered");
        o.on_exit=script("OnExit");
        o.on_exhausted=script("OnExhausted");
        for (auto r:g.list("CreatureList"))
            o.choices.push_back({g.ref(r,"ResRef"),g.number(r,"CR"),g.integer(r,"SingleSpawn")!=0});
    } else if (kind==K::Store) {
        o.on_open=script("OnOpenStore");
        o.mark_up=n("MarkUp");
        o.mark_down=n("MarkDown");
        o.buy_sell=n("BuySellFlag");
        items(g,o);
    } else if (kind==K::Sound) {
        o.volume=n("Volume");
        o.interval=n("Interval");
        o.interval_variation=n("IntervalVrtn");
        o.near_distance=g.number(0,"MinDistance");
        o.far_distance=g.number(0,"MaxDistance");
        o.looping=n("Looping")!=0;
        o.positional=n("Positional")!=0;
        o.continuous=n("Continuous")!=0;
        o.random=n("Random")!=0;
        for (auto r:g.list("Sounds")) o.sounds.push_back(g.ref(r,"Sound"));
    }
    return o;
}

struct ObjectType { ObjectKind kind; std::uint16_t type; View signature, list; U32 record; };
constexpr ObjectType object_types[]={
    {ObjectKind::Creature,2027,"UTC V3.2","Creature List",4},
    {ObjectKind::Door,2042,"UTD V3.2","Door List",8},
    {ObjectKind::Placeable,2044,"UTP V3.2","Placeable List",9},
    {ObjectKind::Trigger,2032,"UTT V3.2","TriggerList",1},
    {ObjectKind::Waypoint,2058,"UTW V3.2","WaypointList",5},
    {ObjectKind::Encounter,2040,"UTE V3.2","Encounter List",7},
    {ObjectKind::Item,2025,"UTI V3.2","List",0},
    {ObjectKind::Store,2051,"UTM V3.2","StoreList",11},
    {ObjectKind::Sound,2035,"UTS V3.2","SoundList",6}
};

void place(ObjectSpawn& o,const Gff& git,U32 r) {
    using K=ObjectKind;
    auto f=[&](View field){return git.number(r,field);};
    if (o.kind==K::Door || o.kind==K::Placeable) {
        o.bearing=f("Bearing");
        o.pose=facing(f("X"),f("Y"),f("Z"),o.bearing);
    } else {
        o.pose={f("XPosition"),f("YPosition"),f("ZPosition"),
                f("XOrientation"),f("YOrientation"),f("ZOrientation")};
        if (o.pose.dir_x || o.pose.dir_y) o.bearing=std::atan2(-o.pose.dir_x,o.pose.dir_y);
    }
    if (o.kind==K::Door || o.kind==K::Trigger || o.kind==K::Waypoint) {
        auto tag=git.text(r,"Tag",false);
        if (!tag.empty()) o.tag=std::move(tag);
        o.linked_to=git.text(r,"LinkedTo",false);
        o.linked_module=git.ref(r,"LinkedToModule",false);
        o.link_flags=git.integer(r,"LinkedToFlags");
        o.destination_ref=git.localized("TransitionDestin",r,false);
    }
    if (o.kind==K::Waypoint) {
        o.name_ref=git.localized("LocalizedName",r,false,&o.local_name);
        o.has_map_note=git.integer(r,"HasMapNote")!=0;
        o.map_note_enabled=git.integer(r,"MapNoteEnabled")!=0;
        o.map_note_ref=git.localized("MapNote",r,false);
    }
    if (o.kind==K::Trigger || o.kind==K::Encounter) {
        auto points=git.list("Geometry",false,r);
        ensure(points.size()<=512,"Too many trigger vertices");
        for (auto p:points) {
            const bool t=o.kind==K::Trigger;
            auto x=o.pose.x+git.number(p,t ? "PointX":"X");
            auto y=o.pose.y+git.number(p,t ? "PointY":"Y");
            auto z=o.pose.z+git.number(p,t ? "PointZ":"Z");
            ensure(std::isfinite(x)&&std::isfinite(y)&&std::isfinite(z),"Nonfinite trigger point");
            o.polygon.push_back({x,y,z});
        }
        for (auto p:git.list("SpawnPointList",false,r))
            o.spawn_points.push_back(facing(git.number(p,"X"),git.number(p,"Y"),git.number(p,"Z"),
                                            git.number(p,"Orientation")));
    }
}

void load_objects(Module& m,const Gff& git,const Resources* db) {
    // 0959 area_creatures_00504a70, then the other GIT lists. Repeated rows
    // sharing one template receive independent state and authored transforms.
    for (const auto& spec:object_types) {
        const auto rows=git.list(spec.list);
        ensure(rows.empty() || git.uses_templates(),"Embedded save objects unsupported");
        ensure(rows.size()<=1024 && m.objects.size()+rows.size()<=2048,"Oversized object list");
        std::map<std::string,ObjectSpawn> loaded;
        for (auto r:rows) {
            if (git.kind(r)!=spec.record) continue;
            auto ref=git.ref(r,spec.kind==ObjectKind::Store ? "ResRef":"TemplateResRef",false);
            if (ref.empty()) {
                ensure(spec.kind!=ObjectKind::Creature,"Missing creature reference");
                continue;
            }
            auto found=loaded.find(ref);
            if (found==loaded.end()) {
                if (!m.has(ref,spec.type,db) && spec.kind!=ObjectKind::Creature) {
                    // Early room-only installs omit shared templates.bif. Keep
                    // placement and transitions usable with a partial archive.
                    ObjectSpawn o;
                    o.kind=spec.kind;
                    o.resref=ref;
                    found=loaded.emplace(ref,std::move(o)).first;
                } else {
                    found=loaded.emplace(ref,m.spawn(spec.kind,ref,db)).first;
                }
            }
            auto& o=m.objects.emplace_back(found->second);
            place(o,git,r);
            if (o.kind==ObjectKind::Creature) m.creatures.push_back(o);
        }
    }
    for (auto r:git.list("CameraList")) {
        ModuleCamera camera;
        camera.id=git.integer(r,"CameraID");
        auto pos=git.vector(r,"Position",false);
        camera.pose={pos[0],pos[1],pos[2]};
        // CameraList stores the four raw floats in scalar-first order.
        // Normalize to the XYZW convention of the camera API. Treating
        // the yaw scalar as X turns a typical view toward the floor.
        const auto q=git.vector(r,"Orientation",true);
        camera.orientation={q[1],q[2],q[3],q[0]};
        camera.pitch=git.number(r,"Pitch");
        camera.height=git.number(r,"Height");
        camera.fov=git.number(r,"FieldOfView");
        m.cameras.push_back(camera);
    }
    auto props=git.child("AreaProperties");
    if (props!=absent) {
        m.music_day=git.integer(props,"MusicDay");
        m.music_night=git.integer(props,"MusicNight");
        m.music_battle=git.integer(props,"MusicBattle");
        m.ambient_day=git.integer(props,"AmbientSndDay");
        m.ambient_night=git.integer(props,"AmbientSndNight");
        m.ambient_day_volume=std::clamp(git.integer(props,"AmbientSndDayVol",127),0,127);
    }
}
void paths(Module& m,const Gff& g) {
    auto points=g.list("Path_Points"), links=g.list("Path_Conections");
    std::size_t total=0;
    for (auto r:points) {
        PathPoint pt;
        pt.x=g.number(r,"X");
        pt.y=g.number(r,"Y");
        const std::size_t first=g.field(r,"First_Conection",4), n=g.field(r,"Conections",4);
        ensure(!n || (first<=links.size() && n<=links.size()-first),"Bad PTH span");
        total+=n;
        ensure(total<=65536,"Too many PTH edges");
        for (std::size_t i=0;i<n;++i) {
            auto target=g.field(links[first+i],"Destination",4,absent);
            ensure(target<points.size(),"Bad PTH destination");
            pt.links.push_back(target);
        }
        m.path_points.push_back(std::move(pt));
    }
}

Bytes read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = in.tellg();
    ensure(length > 0 && length <= 64*1024*1024, "Missing or oversized module RIM");
    Bytes storage(static_cast<std::size_t>(length));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(storage.data()), static_cast<std::streamsize>(length));
    ensure(static_cast<bool>(in), "Cannot read module RIM");
    return storage;
}

fs::path locate(const fs::path& root, const std::string& name, bool directory) {
    fs::path result;
    for (const auto& item : fs::directory_iterator(root)) {
        const auto raw = item.path().filename().generic_u8string();
        if (lower(std::string(raw.begin(), raw.end())) != name) continue;
        const auto status = item.symlink_status();
        ensure(result.empty() && (directory ? fs::is_directory(status) : fs::is_regular_file(status)),
               "Ambiguous or invalid module path");
        result = item.path();
    }
    return result;
}
} // namespace

bool ObjectSpawn::contains(float x,float y) const {
    if (polygon.size()<3) return false;
    bool in=false;
    const auto* prev=&polygon.back();
    for (const auto& p:polygon) {
        if ((p.y>y)!=(prev->y>y)) {
            const double t=(static_cast<double>(y)-p.y)/(static_cast<double>(prev->y)-p.y);
            if (x<p.x+t*(static_cast<double>(prev->x)-p.x)) in=!in;
        }
        prev=&p;
    }
    return in;
}

const ObjectSpawn* Module::find(std::string name,std::size_t nth) const {
    name=lower(name);
    if (!name.empty()) for (const auto& o:objects)
        if (lower(o.tag)==name && !nth--) return &o;
    return nullptr;
}

bool Module::has(std::string ref,std::uint16_t type,const Resources* global) const {
    return files.count({lower(ref),type}) || (global && global->has(ref,type));
}

Bytes Module::read(std::string ref,std::uint16_t type,const Resources* global) const {
    ref=lower(ref);
    auto it=files.find({ref,type});
    if (it!=files.end()) return it->second;
    if (global) return global->read(ref,type);
    throw std::runtime_error("Missing module resource: "+ref);
}

ObjectSpawn Module::spawn(ObjectKind kind,std::string ref,const Resources* global) const {
    ref=lower(ref);
    for (const auto& spec:object_types) if (spec.kind==kind) {
        auto bytes=read(ref,spec.type,global);
        return decode_spawn(kind,ref,Gff(view(bytes),spec.signature),has(ref,spec.type));
    }
    throw std::runtime_error("Invalid spawn type");
}

std::optional<ObjectSpawn> Module::script_spawn(ObjectKind kind,const std::string& ref,
                                                 const Resources* global) const {
    // Stock scripts such as k_sup_gohawk reference an actual UTW whose
    // tag differs from its resource name. Resolve such templates first.
    for (const auto& spec:object_types)
        if (spec.kind==kind && has(ref,spec.type,global)) return spawn(kind,ref,global);
    // nwscript.nss also allows a bare waypoint tag as the template.
    if (kind==ObjectKind::Waypoint) {
        ObjectSpawn marker;
        marker.kind=kind;
        marker.tag=ref;
        return marker;
    }
    // Absent templates produce OBJECT_INVALID. Invalid data in an existing
    // resource still reaches the normal parser and its diagnostics.
    return std::nullopt;
}

ItemTemplate Module::item(std::string ref,const Resources* global) const {
    ref=lower(ref);
    auto bytes=read(ref,2025,global);
    const Gff g(view(bytes),"UTI V3.2");
    ItemTemplate t;
    t.resref=ref;
    t.tag=g.text(0,"Tag");
    t.name_ref=g.localized("LocalizedName",0,false,&t.local_name);
    t.description_ref=g.localized("Description",0,false);
    t.identified_ref=g.localized("DescIdentified",0,false);
    t.base_item=g.integer(0,"BaseItem");
    t.stack=g.integer(0,"StackSize",1);
    t.charges=g.integer(0,"Charges");
    t.cost=g.integer(0,"Cost");
    t.add_cost=g.integer(0,"AddCost");
    t.model_variation=g.integer(0,"ModelVariation");
    t.body_variation=g.integer(0,"BodyVariation");
    t.texture_variation=g.integer(0,"TextureVar");
    t.plot=g.integer(0,"Plot")!=0;
    t.identified=g.integer(0,"Identified")!=0;
    for (auto r:g.list("PropertiesList"))
        t.properties.push_back({g.integer(r,"PropertyName"),g.integer(r,"Subtype"),g.integer(r,"CostTable"),
                                g.integer(r,"CostValue"),g.integer(r,"Param1"),g.integer(r,"Param1Value"),
                                g.integer(r,"ChanceAppear",100),g.integer(r,"UpgradeType",-1)});
    return t;
}

Module parse_module(const Bytes& area_rim,const Bytes& template_rim,const Resources* global) {
    Module result;
    index_rim(result,area_rim);
    index_rim(result,template_rim);
    auto resource=[&](const std::string& ref,std::uint16_t type) {
        auto it=result.files.find({ref,type});
        if (it==result.files.end()) throw std::runtime_error("Missing module resource: "+ref);
        return view(it->second);
    };
    const Gff ifo(resource("module",2014),"IFO V3.2");
    // 0890 module_load_004c9050 selects Area_Name in Mod_Area_list[0].
    const auto areas = ifo.list("Mod_Area_list", true);
    ensure(!areas.empty(), "Empty module area list");
    result.area = ifo.ref(areas.front(), "Area_Name");
    ensure(result.area == ifo.ref(0, "Mod_Entry_Area"), "Module entry area mismatch");
    result.entry = {ifo.number(0, "Mod_Entry_X"), ifo.number(0, "Mod_Entry_Y"),
                    ifo.number(0, "Mod_Entry_Z"), ifo.number(0, "Mod_Entry_Dir_X"),
                    ifo.number(0, "Mod_Entry_Dir_Y"), 0};
    result.vo_id=ifo.text(0,"Mod_VO_ID",false);
    result.minutes_per_hour=ifo.field(0,"Mod_MinPerHour",0,2)&255u;
    result.on_load=ifo.ref(0,"Mod_OnModLoad",false);
    result.on_start=ifo.ref(0,"Mod_OnModStart",false);
    result.on_client_enter=ifo.ref(0,"Mod_OnClientEntr",false);
    result.on_client_leave=ifo.ref(0,"Mod_OnClientLeav",false);
    result.on_acquire=ifo.ref(0,"Mod_OnAcquirItem",false);
    result.on_unacquire=ifo.ref(0,"Mod_OnUnAqreItem",false);
    result.on_activate=ifo.ref(0,"Mod_OnActvtItem",false);
    result.on_player_death=ifo.ref(0,"Mod_OnPlrDeath",false);
    result.on_player_dying=ifo.ref(0,"Mod_OnPlrDying",false);
    result.on_player_level=ifo.ref(0,"Mod_OnPlrLvlUp",false);
    result.on_module_heartbeat=ifo.ref(0,"Mod_OnHeartbeat",false);
    result.on_module_user=ifo.ref(0,"Mod_OnUsrDefined",false);

    // 0901 area_load_0050e190 reads the properties and rooms before objects.
    const Gff area(resource(result.area, 2012), "ARE V3.2");
    if(auto row=area.child("Map");row!=absent) {
        result.map={area.integer(row,"MapResX"),area.integer(row,"NorthAxis"),area.integer(row,"MapZoom",1),
            area.number(row,"WorldPt1X"),area.number(row,"WorldPt1Y"),area.number(row,"WorldPt2X"),area.number(row,"WorldPt2Y"),
            area.number(row,"MapPt1X"),area.number(row,"MapPt1Y"),area.number(row,"MapPt2X"),area.number(row,"MapPt2Y")};
    }
    result.name_ref = area.localized("Name");
    result.tag = area.text(0, "Tag");
    result.on_enter = area.ref(0, "OnEnter", false);
    result.on_exit=area.ref(0,"OnExit",false);
    result.on_heartbeat=area.ref(0,"OnHeartbeat",false);
    result.on_user=area.ref(0,"OnUserDefined",false);
    result.unescapable=area.integer(0,"Unescapable")!=0;
    result.no_hang_back=area.integer(0,"NoHangBack")!=0;
    for (auto room : area.list("Rooms"))
        result.rooms.push_back(lower(area.text(room, "RoomName")));

    const Gff git(resource(result.area, 2023), "GIT V3.2");
    result.doors = git.list("Door List").size();
    result.placeables = git.list("Placeable List").size();
    load_objects(result,git,global);
    if (result.has(result.area,3003))
        paths(result,Gff(resource(result.area,3003),"PTH V3.2"));
    return result;
}

Module load_module(const fs::path& root, std::string id, const Resources* global) {
    id = lower(id);
    ensure(!id.empty() && id.size() <= 16 &&
           id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos,
           "Invalid PC module identifier");
    const auto dir = locate(root, "modules", true);
    const auto& folder = dir.empty() ? root : dir;
    auto area = locate(folder, id + ".rim", false);
    auto templates = locate(folder, id + "_s.rim", false);
    if (area.empty() && templates.empty() && !dir.empty()) {
        area = locate(root, id + ".rim", false);
        templates = locate(root, id + "_s.rim", false);
    }
    if (area.empty() || templates.empty()) throw std::runtime_error("Missing RIM pair: " + id);
    auto result=parse_module(read_file(area), read_file(templates), global);
    // On the English PC release a dialogue in the first section references a
    // script shipped only in the second section. Keep overrides authoritative.
    if(id=="end_m01aa"&&!result.has("k_pend_carth11",2010,global)){
        auto sibling=locate(folder,"end_m01ab_s.rim",false);
        // The next area can be a complete flat pair even if this area
        // lives under modules/. Apply the same precedence as load_module.
        if(sibling.empty() && !dir.empty() && locate(folder,"end_m01ab.rim",false).empty())
            sibling=locate(root,"end_m01ab_s.rim",false);
        if(!sibling.empty()){
            Module shared;
            index_rim(shared,read_file(sibling));
            auto script=shared.files.extract({"k_pend_carth11",2010});
            if(!script.empty())result.files.insert(std::move(script));
        }
    }
    return result;
}
} // namespace k1
