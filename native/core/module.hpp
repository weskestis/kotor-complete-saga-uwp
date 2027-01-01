#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace k1 {

class Resources;

struct Pose {
    float x = 0, y = 0, z = 0;
    float dir_x = 0, dir_y = 0, dir_z = 0;
};

// Numeric values are the OBJECT_TYPE_* masks used by the PC script engine.
enum class ObjectKind : std::uint16_t {
    Creature=1, Item=2, Trigger=4, Door=8, Waypoint=32, Placeable=64,
    Store=128, Encounter=256, Sound=512
};

struct SpawnItem {
    std::string resref;
    std::uint32_t slot = 0; // equipment slot bitmask, zero in inventory
    bool drop = true, infinite = false;
};
struct SpawnClass {
    int id = 0, level = 0;
    std::vector<int> powers;
};
struct EncounterChoice {
    std::string resref;
    float rating = 0;
    bool single = false;
};

struct ObjectSpawn {
    ObjectKind kind = ObjectKind::Creature;
    std::string resref, tag, conversation;
    Pose pose;
    int appearance = 0, generic_type = 0;
    std::uint32_t name_ref = 0xffffffffu, last_name_ref = 0xffffffffu;
    std::string local_name;
    std::string on_enter, on_exit, on_spawn, on_heartbeat, on_user, on_dialogue,
        on_end_dialogue, on_click, on_used, on_open, on_closed, on_fail_to_open,
        on_lock, on_unlock, on_damaged, on_death, on_attacked, on_notice, on_blocked,
        on_disturbed, on_end_round, on_spell, on_rest, on_disarm, on_trap, on_exhausted;
    std::string linked_to, linked_module, key_name;
    int link_flags = 0, open_dc = 0, close_dc = 0, animation_state = 0, hardness = 0;
    std::uint32_t destination_ref = 0xffffffffu, map_note_ref = 0xffffffffu;
    bool locked = false, lockable = false, key_required = false, remove_key = false,
        usable = false, has_inventory = false, is_static = false, computer = false,
        has_map_note = false, map_note_enabled = false, trap = false, trap_once = false,
        plot = false, min_one_hp = false, active = true, party_interact = true;
    int hp = 0, max_hp = 0, base_hp = 0, force = 0, max_force = 0, faction = 0,
        gender = 0, race = 0, subrace = 0, portrait = 0, sound_set = 0, alignment = 50,
        body_variation = 0, texture_variation = 0, natural_ac = 0, walk_rate = 0,
        type = 0, trap_type = 0, disarm_dc = 0, detect_dc = 0;
    float bearing = 0, challenge = 0;
    int perception_range = 11;
    bool trap_detectable=false, trap_disarmable=false;
    int recommended_creatures=0, difficulty_index=2, spawn_option=0;
    std::array<int,6> abilities{};
    std::array<int,8> skills{};
    std::array<int,3> save_bonus{};
    std::vector<int> feats, special_powers;
    std::vector<SpawnClass> classes;
    std::vector<SpawnItem> items;
    std::vector<Pose> polygon, spawn_points; // absolute world coordinates
    std::vector<EncounterChoice> choices;
    int max_creatures = 0, respawns = 0, reset_time = 0;
    bool player_only = false, reset = false;
    std::vector<std::string> sounds;
    int volume = 0, interval = 0, interval_variation = 0;
    float near_distance = 0, far_distance = 0;
    bool looping = false, positional = false, continuous = false, random = false;
    int buy_sell = 0, mark_up = 0, mark_down = 0;
    bool contains(float x, float y) const;
};

struct ItemProperty {
    int property = 0, subtype = 0, table = 0, value = 0, parameter = 0,
        parameter_value = 0, chance = 100, upgrade = -1;
};
struct ItemTemplate {
    std::string resref, tag, local_name;
    std::uint32_t name_ref = 0xffffffffu, description_ref = 0xffffffffu, identified_ref = 0xffffffffu;
    int base_item = 0, stack = 1, charges = 0, cost = 0, add_cost = 0,
        model_variation = 0, body_variation = 0, texture_variation = 0;
    bool plot = false, identified = false;
    std::uint32_t upgrades = 0;
    std::vector<ItemProperty> properties;
};

using CreatureSpawn = ObjectSpawn;
struct ModuleCamera {
    int id = 0;
    Pose pose;
    std::array<float,4> orientation{}; // XYZW
    float pitch = 0, height = 0, fov = 0;
};
struct PathPoint {
    float x = 0, y = 0;
    std::vector<std::size_t> links;
};
struct AreaMap {
    int resolution=0, axis=0, zoom=1;
    float wx1=0,wy1=0,wx2=0,wy2=0;
    float mx1=0,my1=0,mx2=0,my2=0;
};

// Every loaded module owns its original script, dialogue and template bytes.
// Instances in objects are distinct even when they use the same template.
struct Module {
    AreaMap map;
    std::string area, tag, on_enter;
    std::uint32_t name_ref = 0xffffffffu;
    Pose entry;
    std::vector<std::string> rooms;
    std::vector<CreatureSpawn> creatures;
    std::size_t doors = 0, placeables = 0;
    std::vector<ObjectSpawn> objects;
    std::vector<ModuleCamera> cameras;
    std::vector<PathPoint> path_points;
    std::string on_exit, on_heartbeat, on_user, on_load, on_start, on_client_enter,
        on_client_leave, on_acquire, on_unacquire, on_activate, on_player_death,
        on_player_dying, on_player_level, on_module_heartbeat, on_module_user, vo_id;
    unsigned minutes_per_hour = 2;
    int music_day = 0, music_night = 0, music_battle = 0, ambient_day = 0, ambient_night = 0;
    bool unescapable = false, no_hang_back = false;
    int ambient_day_volume = 127;
    std::map<std::pair<std::string,std::uint16_t>,std::vector<std::uint8_t>> files;
    bool has(std::string ref, std::uint16_t type, const Resources* global = nullptr) const;
    std::vector<std::uint8_t> read(std::string ref, std::uint16_t type,
                                   const Resources* global = nullptr) const;
    ObjectSpawn spawn(ObjectKind kind, std::string ref, const Resources* global = nullptr) const;
    std::optional<ObjectSpawn> script_spawn(ObjectKind kind, const std::string& ref,
                                            const Resources* global = nullptr) const;
    ItemTemplate item(std::string ref, const Resources* global = nullptr) const;
    const ObjectSpawn* find(std::string tag, std::size_t nth = 0) const;
};

Module load_module(const std::filesystem::path& root, std::string module_id = "end_m01aa",
                   const Resources* global = nullptr);
Module parse_module(const std::vector<std::uint8_t>& area_rim,
                    const std::vector<std::uint8_t>& template_rim,
                    const Resources* global = nullptr);

} // namespace k1
