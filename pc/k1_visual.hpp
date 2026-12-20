// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <filesystem>
#include <fstream>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace k1video {
// Preference changes are infrequent. Serialize controller writes and graphics
// fallback, while keeping per-frame reads independent of file I/O.
inline std::mutex changes;
inline std::filesystem::path preference;
inline std::atomic<bool> enhanced{true};
inline std::atomic<unsigned> revision{0};
inline void start(const std::filesystem::path& state) {
    std::lock_guard<std::mutex> lock(changes);
    preference=state/"K1-graphics.txt";
    std::error_code error;
    const bool missing=!std::filesystem::exists(preference,error)&&!error;
    // First run retains Remastered. An interrupted, unreadable or invalid
    // setting must not reactivate a pass that may have failed last time.
    bool enabled=missing;
    if(!missing) {
        std::ifstream input(preference,std::ios::binary);
        char bytes[16]{};
        if(input.read(bytes,sizeof bytes).eof()&&!input.bad()) {
            const std::string_view value(bytes,static_cast<size_t>(input.gcount()));
            enabled=value=="Remastered"||value=="Remastered\n"||value=="Remastered\r\n";
        }
    }
    enhanced.store(enabled);
}
inline void saveMode(bool enabled) noexcept {
    if(preference.empty())return;
    try {
        std::ofstream(preference)<<(enabled?"Remastered":"Classic")<<"\n";
    } catch(...) {
        // Graphics can still switch with low memory or unavailable storage.
    }
}
inline void toggle() {
    std::lock_guard<std::mutex> lock(changes);
    bool next=!enhanced.load();
    enhanced.store(next);
    revision.fetch_add(1);
    saveMode(next);
}
inline bool fallback(unsigned failedRevision) {
    std::lock_guard<std::mutex> lock(changes);
    // A late result from an earlier frame cannot override a new selection.
    if(revision.load()!=failedRevision||!enhanced.load())return false;
    enhanced.store(false);
    saveMode(false);
    return true;
}
// Minimal fixed glyphs for a transient status indicator on a controller change.
// The native game frame has its origin at bottom left.
inline void badge(unsigned char* pixels,int width,int height,bool on) {
    if (width<320 || height<200)return;
    const int s=width>=900?3:2;
    const char* title=on?"REMASTERED":"CLASSIC";
    const char* alphabet="ACDEILMRST";
    constexpr unsigned char font[][7]={{14,17,17,31,17,17,17},{15,16,16,16,16,16,15},
        {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,4,4,4,4,4,31},
        {16,16,16,16,16,16,31},{17,27,21,21,17,17,17},{30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30},{31,4,4,4,4,4,4}};
    const int n=on?10:7;
    auto put=[&](int x,int y,int r,int g,int b) {
        unsigned char* p=pixels+4*((height-1-height/12-y)*width+width/15+x);
        p[0]=(unsigned char)r;p[1]=(unsigned char)g;p[2]=(unsigned char)b;p[3]=255;
    };
    for(int y=0;y<13*s;y++)for(int x=0;x<(n*6+8)*s;x++) {
        if(x<s)put(x,y,230,186,104);else put(x,y,10,26,41);
    }
    for(int i=0;i<n;++i) {
        int f=0;while(alphabet[f]&&alphabet[f]!=title[i])++f;
        if(!alphabet[f])continue;
        for(int y=0;y<7*s;++y)for(int x=0;x<5*s;++x)
            if(font[f][y/s]&(16>>(x/s)))put((4+6*i)*s+x,3*s+y,209,236,251);
    }
}
}
