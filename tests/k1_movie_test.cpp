// SPDX-License-Identifier: GPL-2.0-or-later
#include "../pc/k1_movie.hpp"
#include <cassert>
#include <fstream>
#include <iostream>
#include <sstream>
namespace fs=std::filesystem;

static std::string contents(const fs::path& p) {
    std::ifstream in(p,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),std::istreambuf_iterator<char>()};
}

int main(int argc,char** argv) {
    assert(argc==2);
    const fs::path root(argv[1]);
    assert(fs::create_directory(root));
    const auto src=root/"movies/05_9.bik", dst=root/"movies/5_9.bik";
    const auto scripts=root/"data/scripts.bif";
    fs::create_directory(root/"movies"); fs::create_directory(root/"data");
    std::ostringstream log;
    auto valid=[](const fs::path& p,const char* digest) {
        const bool script=p.filename()=="scripts.bif";
        return std::string(digest)==(script?
          "36b887e373bb47e039f8c20ec57196edf6e3a3333a9b230689279c08de42346c":
          "8e3a51edb2c524feae18c38029a5b4f7d5b4db6760710a12a4c1d3fa4e82ec09")
            && contents(p)==(script?"stock scripts":"stock movie");
    };
    auto run=[&]{return k1pc::repairTravelMovie(root,log,valid);};
    assert(!run());
    std::ofstream(src)<<"stock movie";
    std::ofstream(scripts)<<"custom scripts";
    assert(!run() && !fs::exists(dst));
    std::ofstream(scripts)<<"stock scripts";
    std::ofstream(src)<<"foreign data";
    assert(!run() && !fs::exists(dst));
    std::ofstream(src)<<"stock movie";
    fs::path alt=root/"movies/5_9.BIK";
    std::ofstream(alt)<<"custom movie";
    assert(!run() && contents(alt)=="custom movie");
    fs::remove(alt);
    assert(!k1pc::repairTravelMovie(root,log,[&](const fs::path& p,const char* hash) {
        if (p.filename()=="5_9.bik") return false;
        return valid(p,hash);
    }));
    assert(!fs::exists(dst));
    assert(!k1pc::repairTravelMovie(root,log,[&](const fs::path& p,const char* hash) {
        if (p.filename()=="5_9.bik") std::ofstream(dst)<<"new custom movie";
        return valid(p,hash);
    }));
    assert(contents(dst)=="new custom movie");
    fs::remove(dst);
    assert(run() && contents(dst)=="stock movie");
    assert(!run() && !fs::equivalent(src,dst) && contents(src)=="stock movie");
    assert(std::distance(fs::directory_iterator(root),fs::directory_iterator{})==2);
    std::cout<<"Travel movie alias, modified inputs, conflicting writes and retry passed\n";
}
