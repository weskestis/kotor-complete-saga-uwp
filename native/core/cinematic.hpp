// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <map>
#include <memory>
#include <string>

namespace k1 {
class Resources;
struct Dialog;
struct DialogNode;
struct Instance;
struct Module;
namespace motion { struct Library; }

// Radians in the PC layout's Z-up coordinates. Yaw turns from +Y toward
// +X. Positive pitch looks up. Vertical field of view is in degrees.
struct RoomCamera {
    float x=0,y=0,z=0,yaw=0,pitch=0,roll=0,fov=67;
    // Outdoor sky and space meshes extend beyond 2 km. Minigames set
    // their own near and far ranges from the ARE camera parameters.
    float near_clip=.05f,far_clip=4096.f;
    int effect=-1; // Index in videoeffects.2da, negative disables the filter.
};

class Cinematic {
public:
    void prepare(const Resources& db,const Dialog& dialog);
    void begin(const DialogNode& node,const Module& area);
    float duration() const noexcept { return length_; }
    bool camera(float elapsed,RoomCamera& out) const;
    // Apply to a fresh copy of the character's normal transform each frame.
    // Keys are case-insensitive DLG tags, including PLAYER.
    bool actor(std::string participant,float elapsed,Instance& out) const;
    bool speak(float elapsed,Instance& speaker) const;

private:
    using Stunt=std::shared_ptr<const motion::Library>;
    struct Cue {
        std::string clip;
        bool loop=false,world=false;
        Stunt model{};
    };
    Stunt track_;
    std::map<std::string,Stunt> models_;
    std::map<std::string,Cue> actors_;
    std::map<int,Cue> actions_;
    struct Lips;
    std::shared_ptr<const Lips> lips_;
    std::string voice_;
    RoomCamera view_{};
    Cue shot_;
    float length_=0;
    bool placed_=false;
};
} // namespace k1
