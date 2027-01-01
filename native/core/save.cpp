// SPDX-License-Identifier: GPL-3.0-or-later
#include "save.hpp"
#include "campaign.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <type_traits>

namespace k1 {
namespace {
namespace fs=std::filesystem;
using Bytes=std::vector<std::uint8_t>;
using U32=std::uint32_t;
using U64=std::uint64_t;
constexpr std::size_t MiB=1024*1024, max_file=128*MiB, header=20;
constexpr char magic[]="K1XSAVE1";

void check(bool cond,const char* message) {
    if(!cond)throw std::runtime_error(message);
}
void put32(Bytes& data,std::size_t offset,U32 word) {
    for(int i=0;i<4;++i)data[offset+i]=static_cast<std::uint8_t>(word>>(i*8));
}
U32 word(const Bytes& data,std::size_t offset) {
    U32 value=0;
    for(int i=0;i<4;++i)value|=U32(data[offset+i])<<(i*8);
    return value;
}
U32 checksum(const Bytes& data) {
    // Integrity check for incomplete writes and accidental file corruption.
    static constexpr auto lookup=[](){
        std::array<U32,256> table{};
        for(U32 i=0;i<256;++i) {
            U32 x=i;
            for(int j=0;j<8;++j)x=(x>>1)^((x&1u)?0xedb88320u:0);
            table[i]=x;
        }
        return table;
    }();
    U32 crc=~0u;
    for(std::size_t i=header;i<data.size();++i)
        crc=lookup[(data[i]^crc)&255u]^(crc>>8);
    return ~crc;
}
Bytes read_file(const fs::path& path) {
    check(fs::is_regular_file(fs::symlink_status(path)),"Save slot unavailable");
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    const std::streamoff size=in.tellg();
    check(size>=std::streamoff(header) && size<=std::streamoff(max_file),"Invalid save length");
    Bytes data(static_cast<std::size_t>(size));
    in.seekg(0);
    check(bool(in.read(reinterpret_cast<char*>(data.data()),size)),"Cannot read save");
    check(std::memcmp(data.data(),magic,8)==0 && word(data,8)>=1 && word(data,8)<=native_save_version,
          "Incompatible native save");
    check(word(data,12)==data.size()-header && word(data,16)==checksum(data),"Damaged native save");
    return data;
}
bool regular_or_missing(const fs::path& path) {
    auto s=fs::symlink_status(path);
    return !fs::exists(s) || fs::is_regular_file(s);
}
void protect_newer(const fs::path& path) {
    // Version and signature precede both the length and the checksum.
    // Check them even when a future format exceeds our current size cap.
    if(!fs::is_regular_file(fs::symlink_status(path)))return;
    std::ifstream file(path,std::ios::binary);
    check(bool(file),"Cannot inspect existing save");
    Bytes prefix(12);
    if(!file.read(reinterpret_cast<char*>(prefix.data()),12)){
        check(file.eof(),"Cannot read existing save");
        return;
    }
    check(std::memcmp(prefix.data(),magic,8)!=0||word(prefix,8)<=native_save_version,
          "Newer save format. Update the game or choose another slot.");
}
void publish(const fs::path& dest,const Bytes& data,bool rotate) {
    auto tmp=dest;
    tmp+=".tmp";
    const auto backup=save_backup(dest);
    check(regular_or_missing(dest) && regular_or_missing(tmp) &&
          (!rotate||regular_or_missing(backup)),"Invalid save destination");
    // Discard the staging directory entry first to avoid changing hard links.
    fs::remove(tmp);
    try {
        std::ofstream out(tmp,std::ios::binary|std::ios::trunc);
        out.write(reinterpret_cast<const char*>(data.data()),static_cast<std::streamsize>(data.size()));
        out.close();
        check(bool(out),"Cannot finish writing save");
        check(read_file(tmp)==data,"Save verification failed");
        // Stage and verify before moving either existing generation. If
        // suspended between these renames, restore can still load .bak.
        if(rotate)fs::rename(dest,backup);
        fs::rename(tmp,dest);
    } catch(...) {
        std::error_code ec;
        fs::remove(tmp,ec);
        throw;
    }
}

template<class T> struct Sequence:std::false_type{};
template<class T> struct Sequence<std::vector<T>>:std::true_type{};
template<class T> struct Sequence<std::deque<T>>:std::true_type{};
template<class T> struct Array:std::false_type{};
template<class T,std::size_t N> struct Array<std::array<T,N>>:std::true_type{};
template<class T> struct Map:std::false_type{};
template<class K,class V> struct Map<std::map<K,V>>:std::true_type{};
template<class T> struct Set:std::false_type{};
template<class V> struct Set<std::set<V>>:std::true_type{};
template<class T> constexpr bool unsupported=false;

// All variable length sequences carry a fixed 32-bit element count. Validate
// both wire size and in-memory expansion before allocating. Never serialize
// compiler-specific object images, pointers or file paths from the host.
enum class Layout { Standard, BeforeAnimation, BeforeTutorials, BeforeStealth, BeforeEncounters };
template<bool reading> class Codec {
    using Buffer=std::conditional_t<reading,const Bytes,Bytes>;
    Buffer& data;
    std::size_t pos=header, budget=224*MiB;
    const ncs::Actions* actions=nullptr;
    const Layout layout;
    void check_room(std::size_t n) const {
        if constexpr(reading)check(n<=data.size()-pos,"Truncated native save");
        else check(n<=max_file-data.size(),"Save exceeds native slot capacity");
    }
    U32 count(std::size_t original,std::size_t limit,std::size_t cost) {
        U32 n=0;
        if constexpr(!reading) {
            check(original<=limit,"Too many saved values");
            n=static_cast<U32>(original);
        }
        field(n);
        check(n<=limit && n<=budget/cost,"Save allocation limit");
        budget-=n*cost;
        check_room(n);
        return n;
    }
    template<class T> void block(T& v,std::size_t max) {
        const auto n=count(v.size(),max,1);
        if constexpr(reading) {
            v.resize(n);
            if(n)std::memcpy(v.data(),data.data()+pos,n);
            pos+=n;
        } else if(n) {
            const auto* b=reinterpret_cast<const std::uint8_t*>(v.data());
            data.insert(data.end(),b,b+n);
        }
    }
    template<class Value> void field(Value& v) {
        using T=std::remove_cv_t<Value>;
        if constexpr(std::is_same_v<T,bool>) {
            std::uint8_t flag=v?1:0;
            field(flag);
            check(flag<2,"Invalid saved boolean");
            if constexpr(reading)v=flag!=0;
        } else if constexpr(std::is_integral_v<T> || std::is_enum_v<T> || std::is_floating_point_v<T>) {
            static_assert(sizeof(T)<=8);
            check_room(sizeof(T));
            if constexpr(reading) {
                U64 bits=0;
                for(std::size_t i=0;i<sizeof(T);++i)bits|=U64(data[pos++])<<(8*i);
                if constexpr(std::is_floating_point_v<T>) {
                    if constexpr(sizeof(T)==4) {
                        U32 small=static_cast<U32>(bits);
                        std::memcpy(&v,&small,4);
                    } else std::memcpy(&v,&bits,8);
                } else v=static_cast<T>(bits);
            } else {
                U64 bits=0;
                if constexpr(std::is_floating_point_v<T>) {
                    if constexpr(sizeof(T)==4) {
                        U32 small;
                        std::memcpy(&small,&v,4);
                        bits=small;
                    } else std::memcpy(&bits,&v,8);
                } else bits=static_cast<U64>(v);
                for(std::size_t i=0;i<sizeof(T);++i)data.push_back(static_cast<std::uint8_t>(bits>>(8*i)));
            }
            if constexpr(std::is_floating_point_v<T>)check(std::isfinite(v),"Invalid saved number");
        } else if constexpr(std::is_same_v<T,std::string>) {
            block(v,1024*1024);
        } else if constexpr(std::is_same_v<T,Bytes>) {
            block(v,16*MiB);
        } else if constexpr(Array<T>::value) {
            for(auto& item:v)field(item);
        } else if constexpr(Sequence<T>::value) {
            auto n=count(v.size(),65536,sizeof(typename T::value_type));
            if constexpr(reading)v.resize(n);
            for(auto& item:v)field(item);
        } else if constexpr(Map<T>::value || Set<T>::value) {
            const auto n=count(v.size(),65536,sizeof(typename T::value_type)+4*sizeof(void*));
            if constexpr(reading) {
                v.clear();
                for(U32 i=0;i<n;++i) {
                    typename T::key_type key{};
                    field(key);
                    if constexpr(Map<T>::value) {
                        auto pair=v.try_emplace(std::move(key));
                        check(pair.second,"Duplicate saved key");
                        field(pair.first->second);
                    } else check(v.insert(std::move(key)).second,"Duplicate saved element");
                }
            } else {
                for(const auto& pair:v) {
                    if constexpr(Map<T>::value)(*this)(pair.first,pair.second);
                    else field(pair);
                }
            }
        } else if constexpr(std::is_same_v<T,std::pair<Id,Id>>) {
            (*this)(v.first,v.second);
        } else if constexpr(std::is_same_v<T,std::mt19937>) {
            std::string state;
            if constexpr(!reading) {
                std::ostringstream s;
                s.imbue(std::locale::classic());
                s<<v;
                state=s.str();
            }
            block(state,16384);
            if constexpr(reading) {
                std::istringstream s(state);
                s.imbue(std::locale::classic());
                check(bool(s>>v),"Invalid saved random state");
                s>>std::ws;
                check(s.eof(),"Invalid suffix in random state");
            }
        } else if constexpr(std::is_same_v<T,ncs::Continuation> || std::is_same_v<T,Effects>) {
            Bytes raw;
            if constexpr(!reading) {
                if constexpr(std::is_same_v<T,Effects>)raw=v.serialize();
                else raw=ncs::serialize(v);
            }
            field(raw);
            if constexpr(reading) {
                check(actions!=nullptr,"Missing script metadata");
                if constexpr(std::is_same_v<T,Effects>)v.deserialize(raw,*actions);
                else v=ncs::deserialize(raw,*actions);
            }
        } else if constexpr(std::is_same_v<T,ncs::Value>) {
            (*this)(v.kind,v.i,v.f,v.s,v.object,v.v.x,v.v.y,v.v.z);
            check(v.kind==ncs::Kind::Void || (v.kind>=ncs::Kind::Int && v.kind<=ncs::Kind::Action) ||
                  v.kind==ncs::Kind::Vector,"Invalid saved script argument");
        } else if constexpr(std::is_same_v<T,Task>) {
            (*this)(v.owner,v.at,v.type,v.args,v.action,v.event.who,v.event.item,
                    v.event.number,v.event.var,v.event.power,v.started);
            check(v.args.size()<=256 && v.type.size()<=256,"Invalid saved command");
        } else if constexpr(std::is_same_v<T,Campaign::Fade>) {
            (*this)(v.at,v.seconds,v.r,v.g,v.b,v.fade_out);
        } else if constexpr(std::is_same_v<T,Pose>) {
            (*this)(v.x,v.y,v.z,v.dir_x,v.dir_y,v.dir_z);
            check(std::abs(v.x)<1e7f && std::abs(v.y)<1e7f && std::abs(v.z)<1e7f,
                  "Invalid saved position");
        } else if constexpr(std::is_same_v<T,SpawnClass>) {
            (*this)(v.id,v.level,v.powers);
            check(v.level>=0 && v.level<=255,"Invalid saved class");
        } else if constexpr(std::is_same_v<T,SpawnItem>) {
            (*this)(v.resref,v.slot,v.drop,v.infinite);
        } else if constexpr(std::is_same_v<T,EncounterChoice>) {
            (*this)(v.resref,v.rating,v.single);
        } else if constexpr(std::is_same_v<T,ItemProperty>) {
            (*this)(v.property,v.subtype,v.table,v.value,v.parameter,v.parameter_value,v.chance,v.upgrade);
        } else if constexpr(std::is_same_v<T,ItemTemplate>) {
            (*this)(v.resref,v.tag,v.local_name,v.name_ref,v.description_ref,v.identified_ref,
                    v.base_item,v.stack,v.charges,v.cost,v.add_cost,v.model_variation,v.body_variation,
                    v.texture_variation,v.plot,v.identified,v.upgrades,v.properties);
        } else if constexpr(std::is_same_v<T,Entity>) {
            (*this)(v.kind,v.resref,v.tag,v.conversation,v.pose,v.appearance,v.generic_type,v.name_ref,
                    v.last_name_ref,v.local_name,v.on_enter,v.on_exit,v.on_spawn,v.on_heartbeat,v.on_user,
                    v.on_dialogue,v.on_end_dialogue,v.on_click,v.on_used,v.on_open,v.on_closed,
                    v.on_fail_to_open,v.on_lock,v.on_unlock,v.on_damaged,v.on_death,v.on_attacked,
                    v.on_notice,v.on_blocked,v.on_disturbed,v.on_end_round,v.on_spell,v.on_rest,
                    v.on_disarm,v.on_trap,v.on_exhausted,v.linked_to,v.linked_module,v.key_name);
            (*this)(v.link_flags,v.open_dc,v.close_dc,v.animation_state,v.hardness,v.destination_ref,
                    v.map_note_ref,v.locked,v.lockable,v.key_required,v.remove_key,v.usable,v.has_inventory,
                    v.is_static,v.computer,v.has_map_note,v.map_note_enabled,v.trap,v.trap_once,
                    v.plot,v.min_one_hp,v.active,v.party_interact,v.hp,v.max_hp,v.base_hp,v.force,v.max_force,
                    v.faction,v.gender,v.race,v.subrace,v.portrait,v.sound_set,v.alignment,v.body_variation,
                    v.texture_variation,v.natural_ac,v.walk_rate,v.perception_range,v.type,v.trap_type,v.disarm_dc,v.detect_dc);
            (*this)(v.bearing,v.challenge,v.abilities,v.skills,v.save_bonus,v.feats,v.special_powers,
                    v.classes,v.items,v.polygon,v.spawn_points,v.choices,v.max_creatures,v.respawns,
                    v.reset_time,v.player_only,v.reset,v.sounds,v.volume,v.interval,v.interval_variation,
                    v.near_distance,v.far_distance,v.looping,v.positional,v.continuous,v.random,v.buy_sell,
                    v.mark_up,v.mark_down);
            if(layout!=Layout::BeforeEncounters){
                (*this)(v.trap_detectable,v.trap_disarmable,v.recommended_creatures,v.difficulty_index,
                        v.spawn_option,v.encounter_id);
                if(layout!=Layout::BeforeStealth)field(v.encounter_count);
                (*this)(v.encounter_started,v.trap_known);
                if(layout!=Layout::BeforeStealth)field(v.stealth);
                field(v.reset_at);
            }
            (*this)(v.id,v.owner,v.target,v.last_user,v.last_enemy,v.killed_by,v.name,v.encounter,
                    v.destroyable,v.raiseable,v.selectable_dead,v.drop,v.infinite,v.removed,v.open,
                    v.commandable,v.dying,v.spawned,v.xp,v.skill_points,v.slot,v.credits,v.ai,v.animation,v.cooldown,
                    v.anim_time);
            if(layout==Layout::Standard)(*this)(v.animation_start,v.animation_rate,v.animation_loop);
            (*this)(v.equipped,v.item,v.inventory,v.flags,v.numbers,v.reputation,v.last_damage);
            if(layout!=Layout::BeforeEncounters)field(v.last_damage_type);
            (*this)(v.last_attack_action,v.last_attack_result,v.last_damager,v.non_equippable);
            // Earlier saves lack both the scene location and surrender state.
            if(word(data,8)>=2) {
                block(v.staged_area,16);
                field(v.surrendered);
            }
            check(v.classes.size()<=8 && v.resref.size()<=16 && v.inventory.size()<=65536 &&
                  (v.equipped & (v.equipped-1u))==0,"Invalid saved entity");
        } else if constexpr(std::is_same_v<T,Progression>) {
            (*this)(v.flags,v.numbers,v.quests,v.strings,v.locations,v.available,
                    v.selectable,v.party,v.visited);
            if(word(data,8)>=3)field(v.dialog_rewards);
        } else static_assert(unsupported<T>,"Missing native save field codec");
    }
public:
    explicit Codec(Buffer& b,Layout format=Layout::Standard):data(b),layout(format){}
    bool has_tutorials() const {return layout==Layout::Standard||layout==Layout::BeforeAnimation;}
    bool has_sound_and_map() const {return layout!=Layout::BeforeEncounters;}
    bool has_interface_fields() const {
        // The earlier tutorial build ended exactly at the fog map.
        // Any partial trailer must go through the usual bounds checks.
        return layout==Layout::Standard||(layout==Layout::BeforeAnimation&&pos!=data.size());
    }
    void scripts(const ncs::Actions& a){actions=&a;}
    template<class... V> void operator()(V&... v){(field(v),...);}
    void finish() const {
        if constexpr(reading)check(pos==data.size(),"Unexpected trailing save data");
        else {
            put32(data,12,static_cast<U32>(data.size()-header));
            put32(data,16,checksum(data));
        }
    }
};
} // namespace

struct CampaignArchive {
    template<class C,class State> static void fields(C& f,State& g) {
        f.scripts(g.actions);
        f(g.entities,g.story,g.leader,g.now,g.rng,g.solo,g.party_ai,g.queued_movies,g.input_after,
          g.fades,g.return_string,g.return_query,g.can_return,g.listening,g.patterns,
          g.last_pazaak,g.pazaak_deck);
        if(f.has_tutorials())f(g.tutorials);
        f(g.selected_planet,g.stealth_max,g.stealth_xp,g.stealth_decrement,
          g.stealth_enabled,g.planet_available,g.planet_selectable,
          g.scripts_run,g.commands_run,g.model_revision,g.next_id,g.next_handle,g.locations,g.events,
          g.iterators,g.queues,g.timers,g.inside,g.persistent,g.shape,g.shape_index,
          g.spatial_cursor,g.perceived,g.next_notice,g.next_heartbeat,g.began,g.magic);
        if(f.has_sound_and_map())f(g.sound_variance,g.automap.fog_);
        if(f.has_interface_fields())f(g.peaceful,g.button_mash_check);
    }
    static void validate(const Campaign& g) {
        check(g.now>=0 && g.next_id>Campaign::module_id && g.next_handle &&
              g.get(Campaign::module_id) && g.get(Campaign::area),"Invalid saved world");
        check(g.get(Campaign::player) && g.get(Campaign::player)->kind==ObjectKind::Creature &&
              g.get(g.leader) && g.party_member(g.leader) && g.story.party.size()<=3,
              "Invalid party leader");
        std::set<Id> ids;
        for(auto member:g.story.party)
            check(g.get(member) && g.get(member)->kind==ObjectKind::Creature &&
                  ids.insert(member).second,"Invalid saved party");
        ids.clear();
        auto verify=[&](const std::map<Id,Entity>& entities) {
            std::set<Id> held;
            for(const auto& [id,e]:entities) {
                // Each cached module has its own local variables. Area and
                // module are the only handles reused across module tables.
                const bool local=id==Campaign::area || id==Campaign::module_id;
                check(id && e.id==id && id<g.next_id && (local||ids.insert(id).second),"Duplicate saved object");
                if(local)check(static_cast<int>(e.kind)==16 && !e.removed && !e.owner &&
                               e.inventory.empty(),"Invalid saved area or module");
                if(e.removed)continue;
                check(e.kind!=ObjectKind::Item || e.inventory.empty(),"Invalid nested inventory");
                for(auto item:e.inventory) {
                    auto hit=entities.find(item);
                    check(hit!=entities.end() && hit->second.kind==ObjectKind::Item &&
                          !hit->second.removed && hit->second.owner==id &&
                          held.insert(item).second,"Invalid saved item owner");
                }
            }
            for(const auto& [id,e]:entities)
                if(e.kind==ObjectKind::Item && !e.removed && e.owner)
                    check(held.count(id)!=0,"Orphaned saved item");
        };
        verify(g.entities);
        check(g.persistent.size()<=1024,"Saved module limit");
        for(const auto& pair:g.persistent) {
            check(!pair.first.empty() && pair.first.size()<=16 && pair.first!=g.code,
                  "Invalid saved module identifier");
            verify(pair.second);
        }
        check(g.timers.size()<=8192 && g.next_heartbeat>=0,"Invalid saved timer");
        check(g.pazaak_deck.empty() || g.pazaak_deck.size()==10,"Invalid Pazaak deck size");
        for(int card:g.pazaak_deck)check(card>=0 && card<18,"Invalid Pazaak card");
        check(g.automap.fog_.size()<=1024,"Too many areas with map data");
        for(const auto& [area,cells]:g.automap.fog_)
            check(!area.empty() && area.size()<=16 && cells.size()<=65536,"Invalid fog map");
        for(const auto& q:g.queues)check(q.second.size()<=256,"Invalid saved action queue");
    }
    static Bytes encode(const Campaign& g) {
        validate(g);
        Bytes data(header);
        std::memcpy(data.data(),magic,8);
        put32(data,8,native_save_version);
        Codec<false> out(data);
        out(g.code);
        fields(out,g);
        out.finish();
        return data;
    }
    static std::unique_ptr<Campaign> decode(std::shared_ptr<const Resources> db,const Bytes& data) {
        // Several development builds used v1. Earlier ones predate animation
        // timing, tutorials or stealth and encounter counters. Each attempt
        // starts with a fresh world and enforces the same validation limits.
        if(word(data,8)==1){
            for(Layout format:{Layout::Standard,Layout::BeforeAnimation,Layout::BeforeTutorials,
                               Layout::BeforeStealth}){
                try{return decode_layout(db,data,format);}catch(const std::runtime_error&){}
            }
            return decode_layout(db,data,Layout::BeforeEncounters);
        }
        return decode_layout(db,data,Layout::Standard);
    }
    static std::unique_ptr<Campaign> decode_layout(std::shared_ptr<const Resources> db,const Bytes& data,
                                                   Layout format) {
        Codec<true> in(data,format);
        std::string code;
        in(code);
        check(db && !code.empty() && code.size()<=16,"Invalid save installation");
        auto current=load_module(db->root(),code,db.get());
        auto g=std::make_unique<Campaign>(db,std::move(current),Character{},Start{0,0,0},"",0);
        g->code=std::move(code);
        fields(in,*g);
        in.finish();
        validate(*g);
        // The saved module already received its load/spawn/enter events.
        // Replaying them can duplicate party members, loot and journal entries.
        return g;
    }
};

fs::path save_backup(const fs::path& slot) {
    auto backup=slot;
    backup+=".bak";
    return backup;
}

bool Campaign::can_save() const {
    if(!began || depth || minigame_command || restricted || busy() || now<input_after || !conversations.empty())return false;
    const auto* pc=get(main_pc());
    if(!pc || pc->dying || pc->hp<=0)return false;
    for(const auto& [id,e]:entities) {
        // Some area scripts give invisible conversation placeables a
        // target. Only creatures can initiate a combat round.
        if(e.kind!=ObjectKind::Creature || e.removed || !e.active || !e.target || e.dying)continue;
        auto* enemy=get(e.target);
        if(enemy && enemy->active && !enemy->dying && (party_member(id)||party_member(e.target)))return false;
    }
    return true;
}

void Campaign::save(const fs::path& path) const {
    check(can_save(),"Cannot save during a sequence or combat");
    check(!path.empty() && regular_or_missing(path),"Invalid save slot");
    protect_newer(path);
    protect_newer(save_backup(path));
    bool rotate=false;
    if(fs::exists(path)) {
        // A matching checksum only proves that the payload is intact.
        // Confirm it can be resumed before it can displace a good backup.
        try {
            CampaignArchive::decode(db,read_file(path));
            rotate=true;
        }catch(const std::runtime_error&){
        }catch(const std::logic_error&){}
    }
    auto data=CampaignArchive::encode(*this);
    if(!path.parent_path().empty())fs::create_directories(path.parent_path());
    publish(path,data,rotate);
}

std::unique_ptr<Campaign> Campaign::restore(std::shared_ptr<const Resources> db,const fs::path& path) {
    protect_newer(path);
    try {
        return CampaignArchive::decode(db,read_file(path));
    } catch(const std::exception&) {
        auto backup=save_backup(path);
        if(!fs::exists(backup))throw;
        protect_newer(backup);
        auto restored=CampaignArchive::decode(std::move(db),read_file(backup));
        restored->notification="Recovered previous saved game";
        return restored;
    }
}
} // namespace k1
