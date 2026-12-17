// SPDX-License-Identifier: GPL-2.0-or-later
#include "launch.hpp"
#include <SDL.h>
#include <windows.h>
#include <bcrypt.h>
#include <array>
#pragma comment(lib,"bcrypt.lib")

extern "C" __declspec(dllimport) bool k1Locations(char*,char*,unsigned);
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
}
int k1Boot() {
    namespace fs=std::filesystem;
    char folder[1024]{},package[1024]{};
    std::ofstream log;
    try {
        if(!k1Locations(folder,package,1024))throw std::runtime_error("Xbox storage is unavailable.");
        const fs::path state(folder),installed(package);
        fs::create_directories(state/"KOTOR1");
        log.open(state/"K1-boot.log",std::ios::app);
        log<<"KOTOR I PC 0.2.0.0 / startup"<<std::endl;
        auto game=k1pc::locate(state);
        log<<"PC game folder "<<game.filename().string()<<std::endl;
        if(!digestMatches(game/"swkotor.exe","9c10e0450a6eeca417e036e3cde7474fed1f0a92aab018446d156944dea91435") ||
           !digestMatches(game/"Mss32.dll","858d6066bab4445f56c2d1713f16bfa742fb43a149c6afcb83460efe5bdec7da") ||
           !digestMatches(game/"binkw32.dll","2d0ae23a6175dc7b635c402a5e7e9542e923c0d1c376a8c5ef876ca0d5959d23"))
            throw std::runtime_error("Check that swkotor.exe, Mss32.dll and binkw32.dll match your original GOG 1.03 copy.");
        auto args=k1pc::launch(state,installed,game);
        std::vector<const char*> ptrs;
        for(auto& arg:args)ptrs.push_back(arg.c_str());
        ptrs.push_back(nullptr);
        log<<"Starting swkotor.exe through Boxedwine"<<std::endl;
        const int rc=boxedmain(static_cast<int>(args.size()),ptrs.data());
        log<<"Boxedwine returned "<<rc<<std::endl;
        return rc;
    } catch(const std::exception& ex) {
        log<<"Launch stopped. "<<ex.what()<<std::endl;
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"KOTOR I PC",ex.what(),nullptr);
        return 1;
    }
}
