// GOG PC 1.03 new-game module ingestion. See NOTICE-reconstruction.txt.
// Native data-oriented port of the loading sequence, not the x86 heap layout.
// References below are swkotor1-reconstruction/src/derived at ac462c8c2cab.
#include "module.hpp"
#include "resources.hpp"

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace k1 {
namespace {
using Bytes = std::vector<std::uint8_t>;
using View = std::string_view;
using U32 = std::uint32_t;
namespace fs = std::filesystem;

void ensure(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

View view(const Bytes& b) {
    ensure(!b.empty(), "Empty PC module resource");
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}

// All address arithmetic takes place at host width. A view is relative to its
// own section, so a bad list index cannot walk into adjacent resource data.
View sub(View b, std::size_t offset, std::size_t size) {
    ensure(offset <= b.size() && size <= b.size()-offset, "Invalid RIM or GFF offset");
    return b.substr(offset, size);
}
U32 u32(View b, std::size_t offset) {
    const auto v = sub(b, offset, 4);
    U32 result = 0;
    for (unsigned i = 0; i < 4; ++i)
        result |= static_cast<U32>(static_cast<unsigned char>(v[i])) << (8*i);
    return result;
}
View field16(View data, std::size_t offset) {
    const auto name = sub(data, offset, 16);
    return name.substr(0, name.find('\0'));
}
std::string lower(View name) {
    std::string value(name);
    for (char& c : value)
        if ('A' <= c && c <= 'Z') c = static_cast<char>(c + ('a'-'A'));
    return value;
}

// An archive owns no data. The caller keeps both backing buffers alive until
// all selected resources have been converted into independent C++ objects.
class Rim {
    std::map<std::pair<std::string, U32>, View> entries_;
public:
    explicit Rim(const Bytes& bytes) {
        const auto b = view(bytes);
        ensure(sub(b, 0, 8) == "RIM V1.0", "Expected PC RIM V1.0");
        const std::size_t n = u32(b, 12), offset = u32(b, 16);
        ensure(offset >= 120 && n <= 65536, "Invalid RIM index");
        const auto table = sub(b, offset, n*32);
        for (std::size_t i = 0; i < n; ++i) {
            const auto pos = i*32;
            auto ref = lower(field16(table, pos));
            const auto type = u32(table, pos+16);
            const auto start = u32(table, pos+24), size = u32(table, pos+28);
            ensure(!ref.empty() && start >= offset+table.size() && size, "Invalid RIM entry");
            ensure(entries_.emplace(std::make_pair(ref, type), sub(b, start, size)).second,
                   "Duplicate RIM resource name and type");
        }
    }
    View get(const std::string& ref, U32 type, bool required = true) const {
        auto it = entries_.find({ref, type});
        if (it != entries_.end()) return it->second;
        if (required) throw std::runtime_error("Missing module resource: " + ref);
        return {};
    }
};

// Typed GFF V3.2 reads. 0866/0904 distinguish IFO and ARE even though they
// share a layout. 0891/0939 resolve a label before reading the field's type.
class Gff {
    View structs_, fields_, labels_, data_, indices_, lists_;
    struct Field { U32 type, value; };
    Field find(U32 record, View name, U32 expected, bool required = true) const {
        const auto row = sub(structs_, 12ull*record, 12);
        const std::size_t offset = u32(row, 4), count = u32(row, 8);
        ensure(count <= 2048, "Too many fields in GFF record");
        if (count > 1) {
            ensure(offset%4 == 0, "Unaligned GFF field index");
            sub(indices_, offset, 4*count);
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto id = count == 1 ? offset : u32(indices_, offset+4*i);
            const auto field = sub(fields_, 12*id, 12);
            if (field16(labels_, 16ull*u32(field, 4)) != name) continue;
            const auto type = u32(field, 0);
            ensure(type == expected, "Unexpected GFF field type");
            return {type, u32(field, 8)};
        }
        if (required) throw std::runtime_error("Missing GFF field: " + std::string(name));
        return {0xffffffffu, 0};
    }
public:
    Gff(View bytes, View signature) {
        ensure(sub(bytes, 0, 8) == signature, "Unexpected GFF signature");
        std::size_t end = 56;
        auto section = [&](std::size_t at, std::size_t stride) {
            const std::size_t pos = u32(bytes, at), n = u32(bytes, at+4);
            ensure(pos >= end, "Overlapping GFF sections");
            auto result = sub(bytes, pos, n*stride);
            end = pos + result.size();
            return result;
        };
        structs_ = section(8, 12);
        fields_ = section(16, 12);
        labels_ = section(24, 16);
        data_ = section(32, 1);
        indices_ = section(40, 1);
        lists_ = section(48, 1);
        ensure(kind(0) == 0xffffffffu, "Invalid GFF root");
    }
    U32 kind(U32 id) const { return u32(structs_, 12ull*id); }
    std::vector<U32> list(View name, bool required = false) const {
        const auto f = find(0, name, 15, required);
        if (f.type != 15) return {};
        const std::size_t at = f.value, n = u32(lists_, at);
        ensure(at%4 == 0 && n <= 8192, "Invalid GFF list");
        const auto payload = sub(lists_, at+4, 4*n);
        std::vector<U32> rows;
        rows.reserve(n);
        for (std::size_t i = 0; i < n; ++i) {
            const auto id = u32(payload, 4*i);
            ensure(id && id < structs_.size()/12, "Invalid GFF list record");
            rows.push_back(id);
        }
        return rows;
    }
    std::string ref(U32 row, View name, bool required = true) const {
        const auto f = find(row, name, 11, required);
        if (f.type != 11) return {};
        const auto n = static_cast<unsigned char>(sub(data_, f.value, 1)[0]);
        const auto value = sub(data_, f.value+1ull, n);
        ensure(n <= 16 && (!required || n) && value.find('\0') == View::npos,
               "Invalid GFF resource reference");
        return lower(value);
    }
    std::string text(U32 row, View name) const {
        const auto at = find(row, name, 10).value, n = u32(data_, at);
        ensure(n <= 1024, "Oversized module label");
        return std::string(sub(data_, at+4ull, n));
    }
    U32 localized(View name) const {
        const auto at = find(0, name, 12).value;
        const auto block = sub(data_, at+4ull, u32(data_, at));
        ensure(block.size() >= 8, "Invalid GFF localized name");
        return u32(block, 0); // 0xffffffff means no TLK entry
    }
    std::uint16_t word(View name) const {
        return static_cast<std::uint16_t>(find(0, name, 2).value);
    }
    float number(U32 row, View name) const {
        const auto bits = find(row, name, 8, false).value;
        float value;
        static_assert(sizeof(value) == sizeof(bits), "GFF requires 32-bit floats");
        std::memcpy(&value, &bits, sizeof(value));
        ensure(std::isfinite(value), "Nonfinite GFF position or orientation");
        return value;
    }
    bool uses_templates() const { return (find(0, "UseTemplates", 0).value & 255u) != 0; }
};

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

Module parse_module(const Bytes& area_rim, const Bytes& template_rim, const Resources* global) {
    const Rim archive(area_rim), templates(template_rim);
    const Gff ifo(archive.get("module", 2014), "IFO V3.2");
    // 0890 module_load_004c9050 selects Area_Name in Mod_Area_list[0].
    const auto areas = ifo.list("Mod_Area_list", true);
    ensure(!areas.empty(), "Empty module area list");
    Module result;
    result.area = ifo.ref(areas.front(), "Area_Name");
    ensure(result.area == ifo.ref(0, "Mod_Entry_Area"), "Module entry area mismatch");
    result.entry = {ifo.number(0, "Mod_Entry_X"), ifo.number(0, "Mod_Entry_Y"),
                    ifo.number(0, "Mod_Entry_Z"), ifo.number(0, "Mod_Entry_Dir_X"),
                    ifo.number(0, "Mod_Entry_Dir_Y"), 0};

    // 0901 area_load_0050e190 reads the properties and rooms before objects.
    const Gff area(archive.get(result.area, 2012), "ARE V3.2");
    result.name_ref = area.localized("Name");
    result.tag = area.text(0, "Tag");
    result.on_enter = area.ref(0, "OnEnter", false);
    for (auto room : area.list("Rooms"))
        result.rooms.push_back(lower(area.text(room, "RoomName")));

    const Gff git(archive.get(result.area, 2023), "GIT V3.2");
    result.doors = git.list("Door List").size();
    result.placeables = git.list("Placeable List").size();
    // 0959 area_creatures_00504a70, template path. Keep GIT instance order,
    // accept only type 4 and default an absent coordinate to zero. Stop at
    // authored transforms. Spawning into the world requires the walkmesh.
    const auto actors = git.list("Creature List");
    ensure(actors.empty() || git.uses_templates(), "Embedded save creatures unsupported");
    std::map<std::string, CreatureSpawn> loaded;
    for (auto record : actors) {
        if (git.kind(record) != 4) continue;
        const auto name = git.ref(record, "TemplateResRef");
        auto found = loaded.find(name);
        if (found == loaded.end()) {
            Bytes fallback;
            View raw = templates.get(name, 2027, false);
            if (raw.empty() && global) {
                fallback = global->read(name, 2027);
                raw = view(fallback);
            }
            if (raw.empty()) throw std::runtime_error("Missing creature template: " + name);
            const Gff utc(raw, "UTC V3.2");
            ensure(utc.ref(0, "TemplateResRef") == name, "Mismatched creature template");
            CreatureSpawn actor;
            actor.resref = name;
            actor.tag = utc.text(0, "Tag");
            actor.appearance = utc.word("Appearance_Type");
            actor.name_ref = utc.localized("FirstName");
            found = loaded.emplace(name, std::move(actor)).first;
        }
        result.creatures.push_back(found->second);
        result.creatures.back().pose = {
            git.number(record, "XPosition"), git.number(record, "YPosition"),
            git.number(record, "ZPosition"), git.number(record, "XOrientation"),
            git.number(record, "YOrientation"), git.number(record, "ZOrientation")
        };
    }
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
    return parse_module(read_file(area), read_file(templates), global);
}
} // namespace k1
