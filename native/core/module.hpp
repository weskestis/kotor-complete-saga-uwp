#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace k1 {

class Resources;

struct Pose {
    float x = 0, y = 0, z = 0;
    float dir_x = 0, dir_y = 0, dir_z = 0;
};

struct CreatureSpawn {
    std::string resref, tag;
    Pose pose;
    std::uint16_t appearance = 0;
    std::uint32_t name_ref = 0xffffffffu;
};

// Immutable input for a new area. Positions are as authored, before walkmesh
// correction or scripts. Repeated instances of the same UTC are distinct.
struct Module {
    std::string area, tag, on_enter;
    std::uint32_t name_ref = 0xffffffffu;
    Pose entry;
    std::vector<std::string> rooms;
    std::vector<CreatureSpawn> creatures;
    std::size_t doors = 0, placeables = 0;
};

// Read the matched module and template RIMs from modules/ or a flat data set.
// Missing local creature templates may resolve in the global resource index.
Module load_module(const std::filesystem::path& root, std::string module_id = "end_m01aa",
                   const Resources* global = nullptr);
Module parse_module(const std::vector<std::uint8_t>& area_rim,
                    const std::vector<std::uint8_t>& template_rim,
                    const Resources* global = nullptr);

} // namespace k1
