// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "dialog.hpp"
#include "effects.hpp"
#include "level.hpp"
#include "catalog.hpp"
#include "inventory.hpp"
#include "progression.hpp"
#include "automap.hpp"
#include "module.hpp"
#include "ncs.hpp"
#include "resources.hpp"
#include <deque>
#include <memory>
#include <random>
#include <set>

namespace k1 {
using Id=ncs::Object;
struct Entity : ObjectSpawn {
    Id id=0, owner=0, target=0, last_user=0, last_enemy=0, killed_by=0;
    std::string name,staged_area;
    bool encounter=false, destroyable=true, raiseable=true, selectable_dead=false;
    Id encounter_id=0;
    int encounter_count=0;
    bool encounter_started=false, trap_known=false, stealth=false;
    double reset_at=0;
    bool drop=true, infinite=false;
    bool removed=false, open=false, commandable=true, dying=false, spawned=false;
    int skill_points=0;
    int xp=0, slot=0, credits=0, ai=0, animation=-1;
    float cooldown=0, anim_time=0;
    double animation_start=0;
    float animation_rate=1;
    bool animation_loop=false;
    std::uint32_t equipped=0;
    ItemTemplate item;
    std::vector<Id> inventory;
    std::map<int,int> flags,numbers;
    std::map<int,int> reputation;
    bool surrendered=false;
    int last_damage=0, last_damage_type=7, last_attack_action=0, last_attack_result=0;
    Id last_damager=0;
    bool non_equippable=false;
    int level() const;
};
struct Progression {
    std::map<std::string,int> flags,numbers,quests;
    std::map<std::string,std::string> strings;
    std::map<std::string,Pose> locations;
    std::map<int,Id> available;
    std::map<int,bool> selectable;
    std::vector<Id> party;
    std::set<std::string> visited;
    std::set<std::string> dialog_rewards;
};
struct Departure {
    std::string module, waypoint;
    std::vector<std::string> movies;
};
struct EventInfo {
    Id who=0, item=0;
    int number=0, var=-1;
    std::uint32_t power=0;
};
struct Task {
    Id owner=0;
    double at=0;
    std::string type;
    std::vector<ncs::Value> args;
    ncs::Continuation action;
    EventInfo event;
    bool started=false;
};
struct DialogueState {
    Id owner=0, speaker=0;
    Dialog data;
    Conversation cursor;
    bool paused=false;
    std::size_t selected=0;
    std::string caption, voice, by;
    std::vector<std::string> responses;
    std::uint64_t revision=0;
    const DialogNode& line() const {
        return cursor.answering()?data.replies.at(cursor.answer):data.entries.at(cursor.entry);
    }
};
struct ScriptDiagnostic {
    std::string script, error;
    int count=0;
};
class Campaign {
    friend class Effects;
    friend struct CampaignArchive;
public:
    static constexpr Id player=1, area=2, module_id=3;
    // A temporary protagonist keeps their own object handle. Ordinary
    // party leader changes leave the protagonist at the front of the list.
    Id main_pc() const {return story.party.empty()?player:story.party.front();}
    const std::shared_ptr<const Resources> db;
    Effects magic;
    InventoryRules gear{*db};
    Advancement growth{*db};
    Automap automap;
    Rules rules=load_rules(*db);
    ncs::Actions actions;
    Module module;
    std::string code;
    std::map<Id,Entity> entities;
    Progression story;
    DialogueState talk;
    std::deque<std::string> movies;
    std::string notification;
    Id leader=player, loot=0, focus=0, restore_leader=0;
    Departure transition;
    std::mt19937 rng{127};
    double now=0;
    float peaceful=0;
    bool solo=false, restricted=false;
    int party_ai=0;
    std::vector<std::string> queued_movies;
    double input_after=0;
    struct Fade {double at=0; float seconds=0, r=0, g=0, b=0; bool fade_out=false;};
    std::deque<Fade> fades;
    std::deque<std::string> sound_queue;
    int rumble=-1, return_string=0, return_query=0;
    int button_mash_check=0;
    int last_pazaak=0, selected_planet=-1, sub_screen=-1;
    std::vector<int> pazaak_deck;
    std::set<int> tutorials;
    int stealth_max=0, stealth_xp=0, stealth_decrement=0;
    bool stealth_enabled=false;
    std::map<int,bool> planet_available,planet_selectable;
    bool can_return=false;
    std::map<Id,bool> listening;
    std::map<Id,std::map<int,std::string>> patterns;
    std::uint64_t scripts_run=0, commands_run=0, model_revision=0;
    std::map<std::string,int> missing;
    std::map<std::string,ScriptDiagnostic> faults;
    std::function<void(const std::string&,const ncs::Call&)> observer;
    std::function<bool(const Pose&,const Pose&)> line_of_sight;
    std::function<void(Id,Id,int,bool,bool)> attack_event;
    std::function<float(Id,int,float,float)> animation_duration;
    std::function<bool(Entity&,const Pose&,float)> navigate;
    bool stationary(const Entity& e) const {return fixed_appearances.count(e.appearance)!=0;}
    bool advance(Entity& actor,const Pose& destination,float distance);
    std::map<Id,float> sound_variance;
    std::function<bool(const ncs::Call&)> interface_command;
    std::function<ncs::Value(const ncs::Call&)> minigame_command;
    void flush_interface();

    Campaign(std::shared_ptr<const Resources> db, Module first, const Character& hero,
             const Start& origin, std::string name, int appearance);
    Campaign(const Campaign&)=delete;
    Campaign& operator=(const Campaign&)=delete;
    void begin();
    bool can_save() const;
    void save(const std::filesystem::path& path) const;
    static std::unique_ptr<Campaign> restore(std::shared_ptr<const Resources> db,const std::filesystem::path& path);
    void tick(float seconds);
    Entity* get(Id);
    const Entity* get(Id) const;
    Id dialog_actor(const std::string& name) const;
    Id find(const std::string& tag, int occurrence=0, int mask=-1) const;
    bool party_member(Id id) const;
    int reputation(const Entity* source,const Entity* target) const;
    std::string expand(const std::string& text) const;
    Id add(ObjectSpawn spawn);
    Id add_item(Id owner, const std::string& ref, int stack=0, std::uint32_t slot=0);
    Id owned(Id owner,const std::string& tag) const;
    void transfer(Id item,Id new_owner);
    void transfer(Id item,Id new_owner,bool scripted);
    bool deposit(Id item,Id destination);
    void remove(Id id);
    void equip(Id owner,Id item,std::uint32_t slot);
    bool interact(Id id);
    bool open_object(Id id,bool open=true);
    bool unlock(Id id);
    bool bashable(Id id) const;
    bool bash(Id id);
    void move_to(float x,float y,float z,float yaw);
    Id nearest_usable(float radius=3.2f) const;
    // Gameplay preference, applied by the host even after a slot restore.
    int difficulty=1;
    int adjusted_damage(Id victim,int amount) const;
    int base_attack(const Entity& actor) const;
    void damage(Id victim,int amount,Id by,int type=7);
    void attack(Id source,Id target);
    void add_quest(const std::string& category,int value,bool force=false);
    void start_talk(Id owner,std::string ref);
    bool stage_replies=false;
    void reply(std::size_t choice);
    int run(const std::string& script,Id self, EventInfo event={});
    std::size_t pending() const;
    ncs::Value dispatch(const ncs::Call& call);
    void enter_module(Module next,std::string name,std::string waypoint);
    bool busy() const {return talk.cursor.active || !movies.empty() || !transition.module.empty();}
private:
    Id next_id=4, next_handle=1;
    std::map<Id,Pose> locations;
    std::map<Id,int> events;
    std::map<Id,std::size_t> iterators;
    std::deque<ncs::Call> interface_queue;
    std::map<std::pair<Id,Id>,Id> spatial_cursor;
    std::set<int> fixed_appearances;
    const TwoDA factions=db->table("repute");
    const TwoDA ranges=db->table("ranges");
    std::map<std::pair<Id,Id>,int> perceived;
    double next_notice=0;
    std::map<Id,std::deque<Task>> queues;
    std::deque<Task> timers;
    std::set<Id> inside;
    std::map<std::string,std::map<Id,Entity>> persistent;
    std::vector<Id> shape;
    std::size_t shape_index=0;
    std::string running;
    std::deque<std::pair<Id,std::string>> conversations;
    EventInfo context;
    double next_heartbeat=0;
    int depth=0;
    bool began=false;
    ncs::VM vm{actions};
    void populate();
    int execute(std::string script,Id self, EventInfo event, ncs::Continuation resume={},
                std::vector<Id>* timer_removals=nullptr);
    DialogCallbacks callbacks();
    void present();
    void process_talk();
    bool task_step(Task& task,float dt,std::vector<Id>* timer_removals=nullptr);
    void play_animation(Entity& actor,int id,float rate,float seconds);
    int current_action(Id id) const;
    int perception(const Entity* source,const Entity* target) const;
    void perceive();
    void surrender(Id id,bool retain_buffs=false);
    void speak(std::string words,int ref=-1);
    void signal_speech(Id speaker,const std::string& words,int volume);
    void companions(float dt,bool assess);
    void regions(const Pose* previous=nullptr);
    void encounters();
    void start_encounter(Entity& region,Entity& party_leader);
    void trigger_trap(Entity& trap,Entity& subject);
    void detect_traps();
    bool disarm(Entity& trap,Entity& subject,bool recover=false);
    bool unlock_by(Id id,Id user);
    bool open_for(Id id,Id user,bool open=true);
    void schedule(const ncs::Call& call);
    void tick_tasks(float dt);
    void tick_combat(float dt);
    void report(const std::string& text);
};
}
