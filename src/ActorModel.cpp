// SPDX-License-Identifier: GPL-3.0-or-later
#include "ActorModel.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace saga {
namespace {
using Bytes=std::vector<std::uint8_t>;
using Models=std::map<std::string,std::vector<RoomPart>>;
constexpr std::size_t MiB=1024*1024;

void require(bool condition) {
    if(!condition)throw std::runtime_error("Invalid or incomplete actor pack.");
}

std::string fold(std::string name) {
    for(auto& c:name)if(c>='A' && c<='Z')c=static_cast<char>(c+32);
    return name;
}

Bytes read(const GameFile& file,std::size_t cap) {
    auto stream=file.open?file.open():nullptr;
    if(!stream || !stream->seekg(0,std::ios::end))
        throw std::runtime_error("Actor data unavailable.");
    const std::streamoff size=stream->tellg();
    require(size>0 && static_cast<std::uint64_t>(size)<=cap);
    Bytes bytes(static_cast<std::size_t>(size));
    if(!stream->seekg(0).read(reinterpret_cast<char*>(bytes.data()),size))
        throw std::runtime_error("Actor data changed. Rescan the game folder.");
    return bytes;
}

// ACT1 stores a base pose and optional uniform samples of the original
// skinned animation. All integers, floats and R16G16B16A16 data are little
// endian. The desktop preview and Xbox target share this representation.
struct Reader {
    const Bytes& bytes;
    std::size_t position{};
    const std::uint8_t* take(std::size_t count) {
        require(count<=bytes.size()-position);
        auto result=bytes.data()+position;
        position+=count;
        return result;
    }
    std::uint32_t word() {
        std::uint32_t result;
        std::memcpy(&result,take(4),4);
        return result;
    }
    float number(float maximum) {
        float result;
        static_assert(sizeof(result)==4,"Expected 32-bit floats");
        std::memcpy(&result,take(4),4);
        require(std::isfinite(result) && std::abs(result)<=maximum);
        return result;
    }
    std::string name() {
        const auto p=take(32);
        std::string result;
        for(unsigned i=0;i<32 && p[i];++i) {
            const auto c=p[i];
            require((c>='a' && c<='z') || (c>='0' && c<='9') || c=='_');
            result.push_back(static_cast<char>(c));
        }
        require(!result.empty() && result.size()<32);
        return result;
    }
    RoomPart mesh() {
        RoomPart part;
        part.texture=name();
        const auto nv=word(),ni=word(),frames=word();
        const auto duration=number(120);
        require(nv>=3 && nv<=65535 && ni && ni%3==0 && ni<=393216);
        require((frames==0 && duration==0) || (frames>=2 && frames<=120 && duration>=.1f));
        part.vertices.reserve(nv);
        for(std::uint32_t i=0;i<nv;++i) {
            RoomVertex v;
            v.position={number(32),number(32),number(32)};
            v.normal={number(1.01f),number(1.01f),number(1.01f)};
            v.u=number(1024);v.v=number(1024);
            part.vertices.push_back(v);
        }
        part.indices.reserve(ni);
        for(std::uint32_t i=0;i<ni;++i) {
            auto index=word();
            require(index<nv);
            part.indices.push_back(index);
        }
        if(frames) {
            auto motion=std::make_shared<ActorMotion>();
            motion->frames=frames;
            motion->duration=duration;
            const std::size_t count=std::size_t(nv)*frames*8;
            const auto* start=take(count*2);
            motion->samples.resize(count);
            std::memcpy(motion->samples.data(),start,count*2);
            part.motion=std::move(motion);
        }
        return part;
    }
    Models decode() {
        require(std::memcmp(take(4),"ACT1",4)==0);
        Models models;
        const auto count=word();
        require(count && count<=256);
        for(std::uint32_t i=0;i<count;++i) {
            auto& model=models[name()];
            const auto parts=word();
            require(model.empty() && parts && parts<=32);
            for(std::uint32_t j=0;j<parts;++j)model.push_back(mesh());
        }
        require(position==bytes.size());
        return models;
    }
};

void place(RoomPart& part,const ActorPose& pose,int actor) {
    require(std::isfinite(pose.yaw) && std::abs(pose.position.x)<=100000 &&
            std::abs(pose.position.y)<=100000 && std::abs(pose.position.z)<=100000);
    part.actor=actor;part.pivot=pose.position;part.yaw=pose.yaw;
    const float c=std::cos(pose.yaw),s=std::sin(pose.yaw);
    auto rotate=[&](Vec3 v){return Vec3{c*v.x+s*v.y,c*v.y-s*v.x,v.z};};
    for(auto& v:part.vertices) {
        auto p=rotate(v.position);
        v.position={p.x+pose.position.x,p.y+pose.position.y,p.z+pose.position.z};
        v.normal=rotate(v.normal);
    }
}
}

void appendActors(Room& room,const GameFiles& files,const std::vector<ActorPose>& poses) {
    if(poses.empty())return;
    require(poses.size()<=1024 && files.files.size()<=32768);
    const GameFile* pack=nullptr;
    std::map<std::string,const GameFile*> images;
    for(const auto& file:files.files) {
        const auto dir=fold(file.path.parent_path().u8string());
        const auto name=fold(file.path.filename().u8string());
        if((dir=="data" || dir.empty()) && name=="actors.kact")pack=&file;
        if(dir=="texturepacks")images.emplace(name,&file);
    }
    if(!pack)throw std::runtime_error("Actor pack missing. Upload the complete story ZIP.");
    const auto models=Reader{read(*pack,48*MiB)}.decode();
    Room temporary;
    std::size_t vertices=1000000,indices=4000000,memory=64*MiB,io=64*MiB;
    for(std::size_t i=0;i<poses.size();++i) {
        const auto& pose=poses[i];
        if(pose.model.empty())continue;
        auto found=models.find(pose.model);
        if(found==models.end())throw std::runtime_error("Actor model missing. Update the story ZIP.");
        for(const auto& source:found->second) {
            require(temporary.parts.size()<4096 && source.vertices.size()<=vertices &&
                    source.indices.size()<=indices);
            vertices-=source.vertices.size();
            indices-=source.indices.size();
            temporary.parts.push_back(source);
            place(temporary.parts.back(),pose,static_cast<int>(i));
            const auto& key=source.texture;
            if(room.textures.count(key) || temporary.textures.count(key))continue;
            auto image=images.find(key+".tpc");
            const bool tpc=image!=images.end();
            if(!tpc)image=images.find(key+".tga");
            if(image==images.end())throw std::runtime_error("Missing actor texture.");
            auto data=read(*image->second,(std::min)(io,16*MiB));
            io-=data.size();
            auto decoded=decodeTexture(data,tpc);
            require(decoded.rgba.size()<=memory);
            memory-=decoded.rgba.size();
            temporary.textures.emplace(key,std::move(decoded));
        }
    }
    room.parts.insert(room.parts.end(),std::make_move_iterator(temporary.parts.begin()),
                      std::make_move_iterator(temporary.parts.end()));
    room.textures.merge(temporary.textures);
}
}
