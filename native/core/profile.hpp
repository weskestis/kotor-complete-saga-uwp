// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "media_index.hpp"
#include <array>
#include <set>
namespace k1 {
struct MovieEntry {
    std::string ref,title,description;
    int order=0;
    bool available=false;
};
class Profile {
public:
    // Append new preferences so older unlock lists remain readable.
    enum Option {Music,Speech,Effects,Video,Turn,Tilt,Invert,Rumble,Challenge,
                 Resolution,FrameLimit,VSync,FrameCounter,AspectRatio,SafeArea,Count};
    int value(Option n) const {return levels.at(n);}
    float scale(Option n) const {return .1f*value(n);}
    void adjust(Option n,int direction);
    void defaults();
    void load(const std::filesystem::path& file);
    bool save(const std::filesystem::path& file) const;
    void catalog(const Resources& db,const MediaIndex& media);
    bool unlock(std::string ref);
    std::vector<MovieEntry> movies;
private:
    std::array<int,Count> levels={{10,10,10,10,10,10,0,1,1,1,0,1,0,0,0}};
    std::set<std::string> seen;
};
}
