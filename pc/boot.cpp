// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "launch.hpp"
#include "k1_import.hpp"
#include "k1_serum.hpp"
#include "k1_boarding.hpp"
#include "k1_quests.hpp"
#include "k1_movie.hpp"
#include "k1_save_recovery.hpp"
#include "k1_visual.hpp"
#include <thread>
#include <chrono>
#include <SDL.h>
#include <windows.h>
#include <bcrypt.h>
#include <array>
#pragma comment(lib,"bcrypt.lib")

extern "C" __declspec(dllimport) bool k1Locations(char*,char*,unsigned);
extern "C" __declspec(dllimport) void k1Progress(int,const char*) noexcept;
int boxedmain(int argc,const char** argv);

namespace {
bool digestMatches(const std::filesystem::path& p,const char* sha) {
    std::ifstream stream(p,std::ios::binary | std::ios::ate);
    if(!stream || stream.tellg()<1 || stream.tellg()>8*1024*1024)return false;
    std::vector<unsigned char> bytes(static_cast<size_t>(stream.tellg()));
    if(!stream.seekg(0).read(reinterpret_cast<char*>(bytes.data()),bytes.size()))return false;
    std::array<unsigned char,32> digest{};
    BCRYPT_ALG_HANDLE provider{};
    if(BCryptOpenAlgorithmProvider(&provider,BCRYPT_SHA256_ALGORITHM,nullptr,0)<0)return false;
    auto status=BCryptHash(provider,nullptr,0,bytes.data(),static_cast<ULONG>(bytes.size()),digest.data(),32);
    BCryptCloseAlgorithmProvider(provider,0);
    if(status<0)return false;
    constexpr auto hex="0123456789abcdef";
    for(auto b:digest)
        if(*sha++!=hex[b>>4] || *sha++!=hex[b&15])return false;
    return true;
}
bool approvedGame(const std::filesystem::path& game) {
    return digestMatches(game/"swkotor.exe","9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435") &&
           digestMatches(game/"Mss32.dll","858d6066bab4445f56c2d1713f16bfa742fb43a149c6afcb83460efe5bdec7da") &&
           digestMatches(game/"binkw32.dll","2d0ae23a6175dc7b635c402a5e7e9542e923c0d1c376a8c5ef876ca0d5959d23");
}
}
int k1Boot() {
    namespace fs=std::filesystem;
    char folder[1024]{},package[1024]{};
    std::ofstream log;
    try {
        // Let B/View reach the game's Escape binding without also asking
        // the WinRT shell to navigate away from the app.
        SDL_SetHint(SDL_HINT_WINRT_HANDLE_BACK_BUTTON,"1");
        if(!k1Locations(folder,package,1024))throw std::runtime_error("Xbox storage is unavailable.");
        const fs::path state(folder),installed(package);
        log.open(state/"K1-boot.log",std::ios::app);
        log<<"KOTOR I 0.2.5.0 / startup"<<std::endl;
        k1Progress(-3,"Checking the installed copy of Knights of the Old Republic.");
        k1pc::importIfPresent(state,installed,log,[](int pct,const std::string& status){
            k1Progress(pct,status.c_str());
        });
        k1video::start(state);
        log<<"Graphics: "<<(k1video::enhanced.load()?"Remastered":"Classic")<<std::endl;
        k1Progress(-3,"Hold the left stick button and click the right stick to switch graphics modes.");
        auto game=k1pc::locate(state,approvedGame);
        log<<"PC game folder "<<game.filename().string()<<std::endl;
        k1pc::repairSerumHook(game,log,digestMatches);
        k1pc::repairBoardingCutscene(game,log,digestMatches);
        k1pc::repairQuestChecks(game,log,digestMatches);
        k1pc::repairTravelMovie(game,log,digestMatches);
        k1save::recover(state,game,log);
        auto args=k1pc::launch(state,installed,game);
        std::vector<const char*> ptrs;
        for(auto& arg:args)ptrs.push_back(arg.c_str());
        ptrs.push_back(nullptr);
        log<<"Starting swkotor.exe through Boxedwine"<<std::endl;
        k1Progress(-1,"");
        const int rc=boxedmain(static_cast<int>(args.size()),ptrs.data());
        log<<"Boxedwine returned "<<rc<<std::endl;
        if(rc!=0)throw std::runtime_error(
            "The game runtime could not start (code "+std::to_string(rc)+"). "
            "Check LocalState / K1-session.log for details.");
        return rc;
    } catch(const std::exception& ex) {
        log<<"Launch stopped. "<<ex.what()<<std::endl;
        for (int i=0;i<300;++i) {
            k1Progress(-2,ex.what());
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        k1Progress(-1,"");
        return 1;
    }
}
