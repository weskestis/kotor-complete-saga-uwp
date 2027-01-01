// GOG PC 1.03 new-game module ingestion. See NOTICE-reconstruction.txt.
// Native data-oriented port of the loading sequence, not the x86 heap layout.
// References below are swkotor1-reconstruction/src/derived at ac462c8c2cab.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace k1::archive {
using Bytes = std::vector<std::uint8_t>;
using View = std::string_view;
using U32 = std::uint32_t;
inline constexpr U32 absent = 0xffffffffu;

inline void ensure(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

inline View view(const Bytes& b) {
    ensure(!b.empty(), "Empty PC module resource");
    return {reinterpret_cast<const char*>(b.data()), b.size()};
}

// All address arithmetic takes place at host width. A view is relative to its
// own section, so a bad list index cannot walk into adjacent resource data.
inline View sub(View b, std::size_t offset, std::size_t size) {
    ensure(offset <= b.size() && size <= b.size()-offset, "Invalid RIM or GFF offset");
    return b.substr(offset, size);
}
inline U32 u32(View b, std::size_t offset) {
    const auto v = sub(b, offset, 4);
    U32 result = 0;
    for (unsigned i = 0; i < 4; ++i)
        result |= static_cast<U32>(static_cast<unsigned char>(v[i])) << (8*i);
    return result;
}
inline View field16(View data, std::size_t offset) {
    const auto name = sub(data, offset, 16);
    return name.substr(0, name.find('\0'));
}
inline std::string lower(View name) {
    std::string value(name);
    for (char& c : value)
        if ('A' <= c && c <= 'Z') c = static_cast<char>(c + ('a'-'A'));
    return value;
}

inline std::string english(const std::uint8_t* bytes, std::size_t length) {
    // English dialogue uses Windows-1252, including smart quotes.
    constexpr std::uint16_t cp1252[32] = {
        0x20ac,0xfffd,0x201a,0x0192,0x201e,0x2026,0x2020,0x2021,
        0x02c6,0x2030,0x0160,0x2039,0x0152,0xfffd,0x017d,0xfffd,
        0xfffd,0x2018,0x2019,0x201c,0x201d,0x2022,0x2013,0x2014,
        0x02dc,0x2122,0x0161,0x203a,0x0153,0xfffd,0x017e,0x0178
    };
    std::string out;
    out.reserve(length);
    for (std::size_t i=0; i<length; ++i) {
        std::uint16_t c = bytes[i];
        if (c >= 128 && c < 160) c = cp1252[c-128];
        if (c < 128) out.push_back(static_cast<char>(c));
        else {
            if (c >= 2048) {
                out.push_back(static_cast<char>(0xe0 | (c >> 12)));
                out.push_back(static_cast<char>(0x80 | ((c >> 6) & 63)));
            } else out.push_back(static_cast<char>(0xc0 | (c >> 6)));
            out.push_back(static_cast<char>(0x80 | (c & 63)));
        }
    }
    return out;
}

// Typed GFF V3.2 reads. 0866/0904 distinguish IFO and ARE even though they
// share a layout. 0891/0939 resolve a label before reading the field's type.
class Gff {
    View structs_, fields_, labels_, data_, indices_, lists_;
    struct Field { U32 type, value; };
    mutable U32 cached_ = absent;
    mutable std::map<View,Field,std::less<>> index_;
    void index(U32 record) const {
        ensure(record != absent,"Invalid GFF record");
        if (record==cached_) return;
        cached_=absent;
        index_.clear();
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
            auto label = field16(labels_, 16ull*u32(field, 4));
            index_.emplace(label,Field{u32(field,0),u32(field,8)});
        }
        cached_=record;
    }
    Field find(U32 record, View name, U32 expected, bool required = true) const {
        index(record);
        auto it = index_.find(name);
        if (it != index_.end()) {
            if (expected != absent && it->second.type != expected)
                throw std::runtime_error("Unexpected GFF field type: " + std::string(name));
            return it->second;
        }
        if (required) throw std::runtime_error("Missing GFF field: " + std::string(name));
        return {absent, 0};
    }
    static float fp(U32 bits) {
        float value;
        static_assert(sizeof(value) == sizeof(bits), "GFF requires 32-bit floats");
        std::memcpy(&value, &bits, sizeof(value));
        ensure(std::isfinite(value), "Nonfinite GFF number");
        return value;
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
    std::vector<U32> list(View name, bool required = false, U32 row = 0) const {
        const auto f = find(row, name, 15, required);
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
    std::string text(U32 row, View name, bool required = true) const {
        const auto f = find(row, name, 10, required);
        if(f.type!=10) return {};
        const auto at=f.value, n=u32(data_,at);
        ensure(n<=4096,"Oversized module label");
        auto bytes=sub(data_, at+4ull, n);
        return english(reinterpret_cast<const std::uint8_t*>(bytes.data()),bytes.size());
    }
    U32 localized(View name, U32 row=0, bool required=true, std::string* local=nullptr) const {
        const auto f=find(row,name,12,required);
        if(f.type!=12) return absent;
        const auto block = sub(data_, f.value+4ull, u32(data_, f.value));
        ensure(block.size()>=8,"Invalid GFF localized name");
        const auto count=u32(block,4);
        ensure(count<=256,"Invalid GFF localized count");
        std::size_t at=8;
        for(U32 i=0;i<count;++i) {
            const auto lang=u32(block,at), len=u32(block,at+4);
            ensure(len<=65536,"Oversized GFF string");
            auto part=sub(block,at+8,len);
            if(local && (lang==0 || (lang==1 && local->empty())))
                *local=english(reinterpret_cast<const std::uint8_t*>(part.data()),part.size());
            at+=8+len;
        }
        return u32(block,0);
    }
    std::uint16_t word(View name) const {
        return static_cast<std::uint16_t>(find(0, name, 2).value);
    }
    U32 field(U32 row, View name, U32 type, U32 fallback=0) const {
        const auto f=find(row,name,type,false);
        return f.type==type ? f.value : fallback;
    }
    bool has(U32 row,View name) const {return find(row,name,absent,false).type!=absent;}
    U32 child(View name,U32 row=0) const {
        const auto f=find(row,name,14,false);
        if(f.type==absent) return absent;
        ensure(f.value && f.value<structs_.size()/12,"Invalid GFF child");
        return f.value;
    }
    int integer(U32 row, View name, int fallback=0) const {
        const auto f=find(row,name,absent,false);
        switch(f.type) {
        case absent: return fallback;
        case 0: return f.value&0xffu;
        case 1: return static_cast<std::int8_t>(f.value);
        case 2: return f.value&0xffffu;
        case 3: return static_cast<std::int16_t>(f.value);
        case 4: case 5: return static_cast<std::int32_t>(f.value);
        default: throw std::runtime_error("Non-integer GFF field: "+std::string(name));
        }
    }
    float number(U32 row, View name, float fallback=0) const {
        const auto f=find(row,name,8,false);
        return f.type==8 ? fp(f.value) : fallback;
    }
    std::array<float,4> vector(U32 row, View name, bool quaternion) const {
        const auto f=find(row,name,quaternion ? 16u : 17u);
        const auto data=sub(data_,f.value,quaternion?16:12);
        return {fp(u32(data,0)),fp(u32(data,4)),fp(u32(data,8)),quaternion ? fp(u32(data,12)) : 0};
    }
    bool uses_templates() const { return (find(0, "UseTemplates", 0).value & 255u) != 0; }
};
} // namespace k1::archive
