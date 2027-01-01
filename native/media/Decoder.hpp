// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace k1::media {
using Data=std::vector<std::uint8_t>;
struct Sound {
    unsigned rate=0, channels=0;
    std::vector<std::int16_t> samples;
    double seconds() const {return rate&&channels?double(samples.size())/(rate*channels):0;}
};
struct Picture {
    unsigned width=0,height=0;
    double at=0;
    Data bgra;
};
Sound decode_sound(Data bytes);
Sound decode_sound(const std::filesystem::path& path);
// Read long music/ambient tracks incrementally from the original game file.
class MusicStream {
public:
    explicit MusicStream(const std::filesystem::path& path);
    ~MusicStream();
    MusicStream(const MusicStream&)=delete;
    MusicStream& operator=(const MusicStream&)=delete;
    bool next(Sound& out);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
class Movie {
public:
    explicit Movie(const std::filesystem::path& path);
    ~Movie();
    Movie(const Movie&)=delete;
    Movie& operator=(const Movie&)=delete;
    // Decode in order. Submit the audio chunks to the same clock as the image.
    bool next(Picture& frame, const std::function<void(Sound)>& audio);
    double duration() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
