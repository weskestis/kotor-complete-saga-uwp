// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextureLibrary.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
using namespace saga;
namespace fs=std::filesystem;
static void save(const fs::path& file,const std::string& data) {
    std::ofstream out(file,std::ios::binary);
    out.write(data.data(),data.size());
    assert(out);
}

static void checkReadOnly(const fs::path& root,const std::string& red,
                          const std::string& blue,const std::string& pack) {
    TextureLibrary lib;
    bool connected=true;
    unsigned opens=0;
    std::weak_ptr<int> lifetime;
    {
        const auto device=std::make_shared<int>(1);
        lifetime=device;
        GameFiles files;
        auto add=[&](const char* name,const std::string& data) {
            files.files.push_back({name,[device,data,&connected,&opens] {
                ++opens;
                if(!connected || !*device)throw std::runtime_error("USB disconnected");
                return std::make_unique<std::istringstream>(data,std::ios::in|std::ios::binary);
            }});
        };
        add("tExturePacks/usb.ERF",pack+red);
        add("Blue.TGA",blue);
        add("OvErride/override.tGa",blue);
        add("rOoMs/room.TgA",blue);
        add("dAtA/ignored.erf",pack+red);
        add("Rooms/extra/ignored.tga",red);
        add("Other/ignored.tga",red);
        add("model.mdl",red);
        const auto first=lib.scan(files,2);
        assert(first.game==2 && first.count==4 && first.index==0 && first.warning.empty());
        assert(first.image.rgba[2]==255);
        assert(opens==2); // ERF index + selected loose file, no other USB opens.
    }
    assert(!lifetime.expired());
    std::set<std::string> sources;
    for(int i=0;i<4;++i) {
        const auto image=lib.move(1);
        assert(image.game==2 && image.count==4 && image.warning.empty());
        sources.insert(image.source);
        if(image.source=="usb.ERF")assert(image.name=="red.tga" && image.image.rgba[0]==255);
        else assert(image.image.rgba[2]==255);
    }
    assert(sources==std::set<std::string>({"Blue.TGA","override.tGa","room.TgA","usb.ERF"}));
    connected=false;
    const auto lost=lib.move(1);
    assert(lost.image.rgba.empty() && lost.warning.find("USB disconnected")!=std::string::npos);
    assert(!fs::exists(root)); // A virtual source never creates local import folders.
    const auto before=opens;
    const auto local=lib.scan(root,1);
    assert(lifetime.expired() && local.game==1 && local.calibration && local.warning.empty());
    assert(lib.move(-1).calibration && opens==before);
    fs::remove_all(root);

    // A stale ERF index must not permit a read beyond a replaced file.
    GameFiles changed;
    changed.files.push_back({"usb.erf",[&] {
        return std::make_unique<std::istringstream>(connected?pack+red:pack);
    }});
    connected=true;
    assert(lib.scan(changed,2).image.rgba[0]==255);
    connected=false;
    const auto truncated=lib.move(1);
    assert(truncated.image.rgba.empty() && !truncated.warning.empty());
    assert(lib.scan(GameFiles{},1).calibration);
    assert(lib.move(1).count==0);
}

int main(){
    const auto root=fs::temp_directory_path()/("saga-test-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    TextureLibrary lib;
    auto chart=lib.scan(root,1);
    assert(fs::is_directory(root/"KOTOR1") && fs::is_directory(root/"KOTOR2"));
    assert(chart.calibration && chart.count==0 && chart.warning.empty());
    assert(chart.image.width==1024 && chart.image.height==1024);
    assert(chart.image.rgba.size()==1024*1024*4);
    auto color=[&](unsigned x,unsigned y) {
        const auto* px=chart.image.rgba.data()+4*(y*chart.image.width+x);
        assert(px[3]==255);
        return (px[0]<<16)|(px[1]<<8)|px[2];
    };
    // RGB order and top-left placement after the TPC row inversion.
    assert(color(96,96)==0xff5b53 && color(192,96)==0x4dfb83 && color(288,96)==0x598cff);
    assert(color(96,927)!=color(96,96));
    // Ring, upright arrowhead, narrower shaft and clear space beneath it.
    assert(color(512,192)==0x49f2b4 && color(512,831)==0x49f2b4);
    assert(color(512,300)==0xf4fffd && color(512,680)==0xf4fffd);
    assert(color(380,440)==0xf4fffd && color(380,583)==0x081c29);
    assert(color(512,728)==0x081c29);
    assert(color(415,360)!=0xf4fffd && color(415,360)!=0x081c29);
    std::string red(21,0);
    red[2]=2; red[12]=red[14]=1; red[16]=24; red[20]=char(255);
    fs::create_directory(root/"KOTOR1"/"Override");
    save(root/"KOTOR1"/"Override"/"red.TgA",red);
    save(root/"KOTOR1"/"a.erf","bad upload");
    save(root/"KOTOR1"/"bad.tpc","invalid");
    auto one=lib.scan(root,1);
    assert(one.count==2 && one.name=="red.tga" && !one.calibration);
    assert(one.image.rgba[0]==255 && !one.warning.empty());
    auto two=lib.scan(root,2);
    assert(two.game==2 && two.calibration && two.warning.empty());
    fs::create_directory(root/"KOTOR2"/"TeXtURePaCks");
    // Share only the binary layout with the production calibration. TGA in an ERF.
    std::string pack(192,0);
    pack.replace(0,8,"ERF V1.0"); pack[16]=1; pack[24]=char(160); pack[28]=char(184);
    pack.replace(160,3,"red"); pack[180]=3; pack[184]=char(192);pack[188]=21;
    save(root/"KOTOR2"/"TeXtURePaCks"/"test.ERF",pack+red);
    auto blue=red;blue[20]=0;blue[18]=char(255);
    save(root/"KOTOR2"/"blue.tga",blue);
    two=lib.scan(root,2);
    assert(two.count==2 && two.index==0 && two.image.rgba[2]==255);
    two=lib.move(-1);
    assert(two.index==1 && two.name=="red.tga" && two.source=="test.ERF" && two.image.rgba[0]==255);
    assert(lib.move(25).index==0 && lib.move(-25).index==1);
    fs::remove_all(root/"KOTOR2");
    auto gone=lib.move(1);
    assert(!gone.warning.empty() && gone.image.rgba.empty());
    assert(lib.scan(root,2).calibration);
    fs::create_directory(root/"KOTOR2"/"RoOmS");
    fs::create_directory(root/"KOTOR2"/"data");
    save(root/"KOTOR2"/"RoOmS"/"ground.tga",blue);
    save(root/"KOTOR2"/"data"/"ignored.tga",red);
    const auto room=lib.scan(root,2);
    assert(room.count==1 && room.name=="ground.tga" && room.image.rgba[2]==255);
    fs::remove_all(root/"KOTOR2");
    save(root/"KOTOR2","wrong file type");
    const auto blocked=lib.scan(root,2);
    assert(blocked.calibration && !blocked.warning.empty() && lib.move(1).count==0);
    fs::remove_all(root);
    checkReadOnly(root,red,blue,pack);
    std::cout<<"ERF calibration, local and read-only inputs, disconnect and rescan passed\n";
}
