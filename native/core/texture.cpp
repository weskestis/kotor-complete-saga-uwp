// SPDX-License-Identifier: GPL-3.0-or-later
// PC ERF/TGA read paths adapted from src/TexturePack.cpp and
// src/TextureDecoder.cpp. Keep the native BC mip chains for D3D11.
#include "texture.hpp"
#include "resources.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace k1 {
namespace {
namespace fs = std::filesystem;
using Byte=std::uint8_t;
using Bytes=std::vector<Byte>;
using U=std::uint32_t;
using Size=std::size_t;
constexpr Size maxBytes=96*1024*1024;

void require(bool ok, const char* why) {
    if (!ok) throw std::runtime_error(why);
}
U u16(const Byte* p) {return U(p[0]) | (U(p[1])<<8);}
U u32(const Byte* p) {return u16(p) | (u16(p+2)<<16);}
std::string lower(std::string s) {
    for(auto& c:s) if(c>='A' && c<='Z') c=static_cast<char>(c+'a'-'A');
    return s;
}
std::string key(const Byte* p) {
    std::string s;
    for(unsigned i=0;i<16 && p[i];++i) s+=char(p[i]);
    return lower(s);
}
bool ref_ok(const std::string& name) {
    return !name.empty() && name.size()<=16 && name!="null" &&
           name.find_first_of("/\\:")==std::string::npos && name.find('\0')==std::string::npos;
}
std::map<std::string,fs::path> inventory(const fs::path& root, bool dirs=false) {
    std::map<std::string,fs::path> paths;
    for(const auto& file:fs::directory_iterator(root)) {
        auto status=file.symlink_status();
        if(!fs::is_regular_file(status) && !(dirs && fs::is_directory(status))) continue;
        const auto text=file.path().filename().generic_u8string();
        paths.emplace(lower(std::string(text.begin(),text.end())),file.path());
    }
    return paths;
}
Bytes load(std::ifstream& f, Size pos, Size n) {
    require(n && n<=maxBytes,"Invalid texture size");
    f.seekg(static_cast<std::streamoff>(pos));
    Bytes data(n);
    require(bool(f.read(reinterpret_cast<char*>(data.data()),static_cast<std::streamsize>(n))),
            "Truncated PC texture");
    return data;
}
Bytes loose(const fs::path& path) {
    std::ifstream in(path,std::ios::binary|std::ios::ate);
    const std::streamoff n=in.tellg();
    require(n>0 && Size(n)<=maxBytes,"Cannot read loose texture");
    return load(in,0,Size(n));
}
void dimensions(U w,U h) {
    require(w && h && w<=4096 && h<=4096,"Invalid texture dimensions");
}
unsigned mip_count(U w,U h) {
    U n=1;
    for(U largest=std::max(w,h);largest>1;largest>>=1) ++n;
    return n;
}

struct Animation { U x=1,y=1; bool cycle=false,bump=false; };
Animation txi(Texture& out,const Bytes& bytes,Size offset) {
    require(offset<=bytes.size() && bytes.size()-offset<=65536,"Invalid texture metadata range");
    Animation anim;
    std::istringstream text(lower(std::string(bytes.begin()+offset,bytes.end())));
    text.imbue(std::locale::classic());
    for(std::string line;std::getline(text,line);) {
        std::istringstream args(line);
        args.imbue(std::locale::classic());
        std::string field,value;
        if(!(args>>field>>value)) continue;
        if(field=="envmaptexture" || field=="bumpyshinytexture") {
            if(ref_ok(value)) out.environment=value;
            out.blend=Blend::Opaque;
        } else if(field=="bumpmaptexture") {
            if(ref_ok(value)) out.bump=value;
        } else if(field=="isbumpmap") {
            anim.bump=value=="1";
        } else if(field=="wateralpha" || field=="bumpmapscaling") {
            float f=0;
            auto parsed=std::from_chars(value.data(),value.data()+value.size(),f);
            if(parsed.ec!=std::errc{} || !std::isfinite(f)) continue;
            if(field=="wateralpha") out.waterAlpha=std::clamp(f,0.f,1.f);
            else out.bumpScale=std::clamp(f,0.f,16.f);
        } else if(field=="blending") {
            if(value=="additive") out.blend=Blend::Add;
            if(value=="punchthrough") out.blend=Blend::Cutout;
        } else if(field=="clamp") out.clamp=value=="3";
        else if(field=="decal") out.decal=value=="1";
        else if(field=="proceduretype") anim.cycle=value=="cycle";
        else if(field=="numx" || field=="numy" || field=="fps") {
            U num=0;
            auto result=std::from_chars(value.data(),value.data()+value.size(),num);
            if(result.ec!=std::errc{} || !num || num>120) continue;
            if(field=="numx") anim.x=num;
            else if(field=="numy") anim.y=num;
            else out.fps=num;
        }
    }
    return anim;
}

// PC water normals originate in a tiled grayscale TGA and a separate
// TXI. Differencing inside each tile keeps adjacent frames out of the
// gradient. The atlas starts at the lower left in TGA storage order.
void tile_frames(Texture& out,const Animation& anim) {
    if(!anim.cycle || out.format!=PixelFormat::RGBA || out.levels!=1 || out.slices!=1) return;
    require(anim.x*anim.y<=256 && !(out.width%anim.x) && !(out.height%anim.y),"Invalid TGA animation grid");
    const U w=out.width/anim.x,h=out.height/anim.y;
    Bytes frames(out.pixels.size());
    for(U slice=0;slice<anim.x*anim.y;++slice) {
        auto index=[&](U x,U y) {
            return 4*(x+(slice%anim.x)*w+(y+(slice/anim.x)*h)*out.width);
        };
        auto height=[&](U x,U y){return out.pixels[index(x,y)]/255.f;};
        for(U y=0;y<h;++y) for(U x=0;x<w;++x) {
            auto* p=frames.data()+4*((slice*h+y)*w+x);
            if(!anim.bump) {
                std::memcpy(p,out.pixels.data()+index(x,y),4);
                continue;
            }
            const auto dx=height((x+w-1)%w,y)-height((x+1)%w,y);
            const auto dy=height(x,(y+h-1)%h)-height(x,(y+1)%h);
            const auto mag=127.5f/std::sqrt(1+dx*dx+dy*dy);
            p[0]=Byte(128.f+dx*mag);p[1]=Byte(128.f+dy*mag);
            p[2]=Byte(127.5f+mag);p[3]=255;
        }
    }
    out.width=w;
    out.height=h;
    out.slices=anim.x*anim.y;
    out.pixels=std::move(frames);
}
} // namespace

Texture read_tpc(const Bytes& bytes) {
    require(bytes.size()>=128 && bytes.size()<=maxBytes,"Truncated or oversized PC TPC");
    Texture out;
    const auto* p=bytes.data();
    const U declared=u32(p), format=p[12];
    U w=u16(p+8),h=u16(p+10);
    out.cube=h==6*w;
    if(out.cube) { h=w; out.slices=6; }
    dimensions(w,h);
    out.levels=p[13];
    require(out.levels && out.levels<=mip_count(w,h),"Invalid TPC mip count");
    require(format==2 || format==4 || (!declared && format==1),"Unknown PC TPC encoding");
    const U channels=(format==2 ? 3 : format);
    if(declared) {
        require(!(w%4 || h%4) && declared<=bytes.size()-128,"Invalid BC texture payload");
        out.format=format==2 ? PixelFormat::BC1 : PixelFormat::BC3;
    }
    const U bits=u32(p+4);
    float average=0;
    std::memcpy(&average,&bits,4);
    if(format==4 && average<.9999f && !out.cube) out.blend=Blend::Alpha;

    // KOTOR stores cycle frames as separate full mip pyramids. Their
    // declared byte count covers all slices, unlike a regular TPC header.
    const Size top=Size(out.pitch(w))*out.rows(h);
    const bool cycle=declared && declared>top && out.levels==1 && !out.cube;
    if(cycle) {
        const auto anim=txi(out,bytes,128+declared);
        require(anim.cycle && anim.x*anim.y<=256 && !(w%anim.x) && !(h%anim.y),
                "Invalid PC texture animation layout");
        w/=anim.x; h/=anim.y;
        require(!(w%4 || h%4),"Unaligned PC animation frame");
        out.slices=anim.x*anim.y;
        out.levels=mip_count(w,h);
    } else if(declared) require(declared>=top,"Truncated BC texture base mip");
    out.width=w; out.height=h;
    Size packed=0,expanded=0;
    for(U i=0;i<out.levels;++i) {
        packed+=declared ? Size(out.pitch(w))*out.rows(h) : Size(w)*h*channels;
        expanded+=Size(w)*h*4;
        w=std::max(1u,w/2);
        h=std::max(1u,h/2);
    }
    packed*=out.slices;
    expanded*=out.slices;
    require(packed<=bytes.size()-128 && (!cycle || packed==declared),"Incomplete PC texture mip chain");
    if(!cycle) txi(out,bytes,128+packed);
    if(declared || channels==4) {
        out.pixels.assign(p+128,p+128+packed);
    } else {
        require(expanded<=maxBytes,"Oversized PC texture expansion");
        out.pixels.resize(expanded);
        p+=128;
        for(Size i=0;i<expanded;i+=4,p+=channels) {
            out.pixels[i]=p[0]; out.pixels[i+1]=p[channels==1 ? 0 : 1];
            out.pixels[i+2]=p[channels==1 ? 0 : 2]; out.pixels[i+3]=255;
        }
    }
    return out;
}

Texture read_tga(const Bytes& b) {
    require(b.size()>=18 && b.size()<=maxBytes,"Invalid PC TGA length");
    Texture out;
    const auto* p=b.data();
    const U type=p[2], depth=p[16], flags=p[17];
    const U w=u16(p+12), h=u16(p+14);
    dimensions(w,h);
    const bool gray=type==3 || type==11;
    const bool rle=type==10 || type==11;
    require(!p[1] && !(flags&0xc0) && (gray || type==2 || type==10),"Invalid PC TGA type");
    require(gray ? depth==8 : (depth==24 || depth==32),"Invalid PC TGA bit depth");
    Size pos=18+p[0];
    const U step=depth/8, count=w*h;
    const U need=rle ? ((count+127)/128)*(step+1) : count*step;
    require(pos<=b.size() && need<=b.size()-pos,"Truncated PC TGA");
    out.width=w; out.height=h;
    out.pixels.resize(Size(count)*4);
    U written=0;
    while(written<count) {
        bool repeat=false;
        U run=count;
        if(rle) {
            require(pos<b.size(),"Missing TGA packet");
            const Byte header=b[pos++];
            repeat=(header&0x80)!=0;
            run=1+(header&0x7f);
        }
        require(run<=count-written && (repeat ? step : run*step)<=b.size()-pos,"TGA packet overrun");
        for(U j=0;j<run;++j,++written) {
            const auto* pixel=p+pos;
            U x=written%w,y=written/w;
            if(flags&0x10) x=w-1-x;
            if(flags&0x20) y=h-1-y;
            const U base=4*(y*w+x);
            out.pixels[base]=gray ? pixel[0] : pixel[2];
            out.pixels[base+1]=gray ? pixel[0] : pixel[1];
            out.pixels[base+2]=pixel[0];
            out.pixels[base+3]=step==4 ? pixel[3] : 255;
            if(step==4 && (flags&15) && pixel[3]<255) out.blend=Blend::Alpha;
            if(!repeat || j+1==run) pos+=step;
        }
    }
    return out;
}

TextureSource::TextureSource(const Resources& db,bool gui) : db_(db) {
    auto paths=inventory(db.root(),true);
    if(paths.count("override")) overrides_=inventory(paths.at("override"));
    if(paths.count("texturepacks")) paths=inventory(paths.at("texturepacks"));
    for(const char* group: {"gui","tpa","tpb","tpc"}) {
        if(gui!=(std::string(group)=="gui")) continue;
        auto hit=paths.find(std::string("swpc_tex_")+group+".erf");
        if(hit==paths.end()) continue;
        file_.open(hit->second,std::ios::binary|std::ios::ate);
        const std::streamoff end=file_.tellg();
        require(end>=160,"Cannot open PC texture pack");
        const auto header=load(file_,0,160);
        require(std::memcmp(header.data(),"ERF V1.0",8)==0,"Unsupported PC texture pack");
        const Size n=u32(header.data()+16),keys=u32(header.data()+24),rows=u32(header.data()+28);
        require(n && n<=65536 && keys>=160 && rows>=160 && keys+24*n<=Size(end) &&
            rows+8*n<=Size(end) && (keys+24*n<=rows || rows+8*n<=keys),"Invalid texture pack index");
        const auto names=load(file_,keys,n*24), ranges=load(file_,rows,n*8);
        for(Size i=0;i<n;++i) {
            const auto* k=names.data()+i*24;
            const auto id=u32(k+16), type=u16(k+20);
            if(type!=3007 && type!=3) continue;
            require(id<n,"Invalid texture pack index entry");
            const auto* range=ranges.data()+id*8;
            const auto pos=u32(range),size=u32(range+4);
            require(size && size<=maxBytes && pos>=160 && Size(pos)+size<=Size(end) &&
                (Size(pos)+size<=keys || pos>=keys+24*n) && (Size(pos)+size<=rows || pos>=rows+8*n),
                "Invalid PC texture pack resource");
            index_.emplace(key(k),Entry{pos,size,type==3007});
        }
        break;
    }
}

bool TextureSource::has(std::string ref) const {
    ref=lower(std::move(ref));
    return ref_ok(ref) && (index_.count(ref) || overrides_.count(ref+".tpc") ||
                           overrides_.count(ref+".tga") || db_.has(ref,3));
}
Texture TextureSource::find(std::string ref) {
    ref=lower(std::move(ref));
    if(!ref_ok(ref)) return {};
    Texture out;
    if(const auto tga=overrides_.find(ref+".tga");tga!=overrides_.end()) {
        out=read_tga(loose(tga->second));
    } else if(const auto tpc=overrides_.find(ref+".tpc");tpc!=overrides_.end()) {
        out=read_tpc(loose(tpc->second));
    } else if(const auto hit=index_.find(ref);hit!=index_.end()) {
        const auto& e=hit->second;
        const auto bytes=load(file_,e.offset,e.size);
        out=e.tpc ? read_tpc(bytes) : read_tga(bytes);
    } else {
        // PC baked lightmaps live in the KEY-indexed BIFs as TGA. A few
        // stock meshes refer to nonexistent maps. Keep their base texture.
        Bytes bytes;
        try { bytes=db_.read(ref,3); }
        catch(const std::runtime_error& ex) {
            std::string reason(ex.what());
            if(reason.find("PC resource not found: ")==0 || reason.find("Missing PC file: ")==0)
                return {};
            throw;
        }
        out=read_tga(bytes);
    }
    if(db_.has(ref,2022)) {
        const auto animation=txi(out,db_.read(ref,2022),0);
        tile_frames(out,animation);
    }
    return out;
}
} // namespace k1
