// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "resources.hpp"
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace k1 {
class MediaIndex {
public:
    explicit MediaIndex(const Resources&);
    std::filesystem::path movie(std::string ref) const;
    std::filesystem::path speech(std::string ref) const;
    std::filesystem::path music(std::string ref) const;
    std::filesystem::path music(int track,bool ambient=false) const;
    std::vector<std::uint8_t> sound(const Resources&,std::string ref) const;
    std::size_t voice_count() const {return voices_.size();}
    std::size_t movie_count() const {return movies_.size();}
private:
    using Table=std::map<std::string,std::filesystem::path>;
    Table voices_,songs_,sounds_,movies_;
    std::vector<std::string> music_,ambient_;
};
}
