// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextureLibrary.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace saga {
namespace fs = std::filesystem;
namespace {
constexpr std::size_t maxFiles=8192, maxTextures=131072;
std::string ascii(const fs::path& filename) {
    std::string out;
    for(auto c:filename.u8string())out.push_back(c>=32 && c<=126 ? c : '_');
    return out;
}
std::string lower(std::string value) {
    for(char& c:value) if(c>='A' && c<='Z') c=static_cast<char>(c-'A'+'a');
    return value;
}

// An in-memory ERF containing one RGB TPC. Exercises the actual read and
// decode path before the user transfers any files. No game data on disk.
TextureImage calibration() {
    constexpr unsigned n=1024, payload=200, tex=payload+128;
    std::string pack(tex+n*n*3,'\0');
    auto put=[&](std::size_t pos,unsigned value) {
        for(unsigned i=0;i<4;++i)pack[pos+i]=static_cast<char>((value>>(8*i))&255);
    };
    pack.replace(0,8,"ERF V1.0");
    put(16,1); put(20,160); put(24,160); put(28,184); put(40,0xffffffffu);
    pack.replace(160,8,"saga_rgb"); put(180,3007);
    put(184,payload); put(188,128+n*n*3);
    put(payload+8,n|(n<<16)); pack[payload+12]=2; pack[payload+13]=1;
    // Draw the orientation marks in top-down coordinates, then store the
    // RGB rows bottom-up as a PC TPC. Blend fractional circle and arrow edges.
    auto mix=[](unsigned a,unsigned b,float coverage) {
        if(coverage<=0)return a;
        if(coverage>=1)return b;
        unsigned result=0;
        for(unsigned shift=0;shift<24;shift+=8) {
            float from=static_cast<float>((a>>shift)&255);
            float to=static_cast<float>((b>>shift)&255);
            result|=static_cast<unsigned>(from+(to-from)*coverage+0.5f)<<shift;
        }
        return result;
    };
    for(unsigned row=0;row<n;++row)for(unsigned x=0;x<n;++x) {
        const float dx=std::abs(static_cast<float>(x)-511.5f);
        const float dy=static_cast<float>(row)-511.5f;
        const float radius=std::sqrt(dx*dx+dy*dy);
        const bool frame=x<16 || x>=n-16 || row<16 || row>=n-16;
        const bool line=(x+2)%128<4 || (row+2)%128<4;
        unsigned rgb=(((x/128)^(row/128))&1)?0x103342:0x0d2432;
        if(line)rgb=0x276071;
        if(frame)rgb=0x49f2b4;
        if(radius<334) {
            // Dark field inside the ring keeps the arrow legible at a distance.
            rgb=mix(rgb,0x49f2b4,333.5f-radius);
            rgb=mix(rgb,0x081c29,301.5f-radius);
            if(row<480)rgb=mix(rgb,0xf4fffd,dy+248.5f-dx);
            else if(dx<76 && row<704)rgb=0xf4fffd;
        }
        if(row>=64 && row<128 && x>=64 && x<352)
            rgb=x<160?0xff5b53:x<256?0x4dfb83:0x598cff;
        const auto p=tex+((n-1-row)*n+x)*3;
        pack[p]=char(rgb>>16); pack[p+1]=char(rgb>>8); pack[p+2]=char(rgb);
    }
    std::istringstream input(pack,std::ios::binary|std::ios::in);
    auto entries=readTextureIndex(input);
    if(entries.size()!=1)throw std::runtime_error("Internal ERF self-test failed");
    return decodeTexture(readTexture(input,entries.front()),true);
}
}

Preview TextureLibrary::scan(const fs::path& root,unsigned game) {
    if(game!=1 && game!=2) throw std::invalid_argument("Unknown game folder");
    sources_.clear(); count_=index_=0; game_=game; warning_.clear();
    auto warn=[this](const std::string& message) {
        if(warning_.empty())warning_=message;
    };
    for(const auto* name:{"KOTOR1","KOTOR2"}) {
        std::error_code ec; fs::create_directories(root/name,ec);
        if(ec) warn(std::string("Cannot create ")+name+" folder");
    }
    const auto folder=root/(game==1?"KOTOR1":"KOTOR2");
    std::vector<fs::path> files,subdirs;
    std::size_t visited=0;
    auto collect=[&](const fs::path& dir,bool topLevel) {
        std::error_code ec;
        fs::directory_iterator it(dir,ec),end;
        for(;!ec && it!=end;it.increment(ec)) {
            if(++visited>maxFiles){warn("Too many files. Scan limited to 8192.");break;}
            const auto& path=it->path();
            const auto status=it->symlink_status(ec);
            if(ec)break;
            if(topLevel && fs::is_directory(status)) {
                const auto name=lower(ascii(path.filename()));
                if(name=="override" || name=="texturepacks")subdirs.push_back(path);
            } else if(fs::is_regular_file(status)) {
                const auto ext=lower(ascii(path.extension()));
                if(ext==".tpc" || ext==".tga" || ext==".erf")files.push_back(path);
            }
        }
        if(ec)warn("Folder unavailable. Check Device Portal.");
    };
    collect(folder,true);
    for(const auto& dir:subdirs)collect(dir,false);
    // Loose files first for small phone uploads, then packs in name order.
    std::sort(files.begin(),files.end(),[](const fs::path& a,const fs::path& b){
        bool ea=lower(ascii(a.extension()))==".erf",eb=lower(ascii(b.extension()))==".erf";
        return ea==eb?a<b:!ea;
    });
    for(const auto& path:files) {
        if(count_>=maxTextures){warn("Texture index full. Remove a pack.");break;}
        try {
            std::vector<TextureEntry> entries;
            auto ext=lower(ascii(path.extension()));
            if(ext==".erf") {
                std::ifstream stream(path,std::ios::binary);
                if(!stream)throw std::runtime_error("Cannot open pack");
                entries=readTextureIndex(stream);
                if(entries.empty()){warn("No textures in "+ascii(path.filename()));continue;}
            } else {
                auto size=fs::file_size(path);
                if(size==0 || size>96u*1024*1024)throw std::runtime_error("Check texture size");
                entries.push_back({ascii(path.stem()),ext==".tpc",0,static_cast<std::uint32_t>(size)});
            }
            if(entries.size()>maxTextures-count_){
                entries.resize(maxTextures-count_);
                warn("Texture index full. Remove a pack.");
            }
            sources_.push_back({path,std::move(entries)});
            count_+=sources_.back().entries.size();
        } catch(const std::exception& e) {
            warn(ascii(path.filename())+": "+e.what());
        }
    }
    return move(0);
}

Preview TextureLibrary::load() const {
    Preview p;
    p.game=game_; p.count=count_; p.index=index_; p.warning=warning_;
    if(!count_) {
        p.name="Alignment chart"; p.source="Built-in ERF / TPC";
        p.calibration=true; p.image=calibration(); return p;
    }
    auto offset=index_;
    for(const auto& file:sources_) {
        if(offset>=file.entries.size()){offset-=file.entries.size();continue;}
        const auto& entry=file.entries[offset];
        p.source=ascii(file.path.filename());
        p.name=entry.name+(entry.tpc?".tpc":".tga");
        std::ifstream stream(file.path,std::ios::binary);
        if(!stream)throw std::runtime_error("File moved. Press A to rescan.");
        p.image=decodeTexture(readTexture(stream,entry),entry.tpc);
        return p;
    }
    throw std::logic_error("Invalid texture index");
}

Preview TextureLibrary::move(int step) {
    if(!count_)return load();
    const auto n=static_cast<long long>(count_);
    index_=static_cast<std::size_t>(((static_cast<long long>(index_)+step)%n+n)%n);
    // Skip unsupported variants (e.g. cube maps), bounding the work per press.
    std::string skipped;
    for(std::size_t i=0;i<count_ && i<8;++i) {
        if(i)index_=(index_+(step<0?count_-1:1))%count_;
        try {
            auto result=load();
            if(!skipped.empty())result.warning="Skipped "+std::to_string(i)+": "+skipped;
            return result;
        } catch(const std::exception& e) {skipped=e.what();}
    }
    Preview result;
    result.game=game_;result.index=index_;result.count=count_;
    result.warning="Cannot decode: "+skipped;
    result.name="Try next texture";result.source="D-pad to browse";
    return result;
}
}
