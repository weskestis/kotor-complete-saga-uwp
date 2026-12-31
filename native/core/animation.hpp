// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "geometry.hpp"
#include <array>
#include <string_view>

namespace k1 {
struct Influence {
    std::array<std::uint16_t,4> nodes{};
    std::array<float,4> weights{1,0,0,0};
};

struct Bone {
    float m[3][4]={{1,0,0,0},{0,1,0,0},{0,0,1,0}};
    Position point(Position v) const {
        return {m[0][0]*v.x+m[0][1]*v.y+m[0][2]*v.z+m[0][3],
                m[1][0]*v.x+m[1][1]*v.y+m[1][2]*v.z+m[1][3],
                m[2][0]*v.x+m[2][1]*v.y+m[2][2]*v.z+m[2][3]};
    }
};

struct Playback {
    std::string clip,previous;
    float started=0,last=0,previousTime=0;
    bool loop=true,previousLoop=true;
    std::vector<Bone> absolute;
};

// Immutable parsed motions and bind weights can be shared between every
// occurrence of the same model. Each actor owns a separate Playback cursor.
class Motion {
public:
    virtual ~Motion()=default;
    virtual std::size_t count() const noexcept=0;
    virtual const std::vector<Influence>& influences() const noexcept=0;
    virtual float duration(std::string_view clip) const=0;
    virtual void sample(const Instance& pose,float clock,Playback& state,Bone* output) const=0;
};
std::shared_ptr<const Motion> load_motion(std::shared_ptr<AnimationCache>& cache,
    const Resources& db,const ModelSpec& spec);
} // namespace k1
