// SPDX-License-Identifier: GPL-3.0-or-later
#include "TextureLibrary.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <chrono>
#include <fstream>
#include <iostream>
using namespace saga;
namespace fs=std::filesystem;
static void save(const fs::path& file,const std::string& data) {
    std::ofstream out(file,std::ios::binary);
    out.write(data.data(),data.size());
    assert(out);
}
int main(){
    const auto root=fs::temp_directory_path()/("saga-test-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    assert(fs::create_directory(root));
    TextureLibrary lib;
    auto chart=lib.scan(root,1);
    assert(fs::is_directory(root/"KOTOR1") && fs::is_directory(root/"KOTOR2"));
    assert(chart.calibration && chart.count==0 && chart.warning.empty());
    assert(chart.image.width==128 && chart.image.height==128);
    auto pixel=chart.image.rgba.data()+4*(10*128+10);
    assert(pixel[0]==255 && pixel[1]==91 && pixel[2]==83 && pixel[3]==255);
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
    fs::remove_all(root);
    std::cout<<"ERF calibration, upload folders, mixed inputs, safe browsing and rescan passed\n";
}
