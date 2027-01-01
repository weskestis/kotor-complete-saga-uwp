// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>

namespace k1 {
class Resources;
class Motion;
class Movement;
struct Position;
struct Dialog;
struct DialogNode;
struct Conversation;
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
    float offsetX=0; // Normalized horizontal lens shift for UI previews.
    bool inset=false; // Fixed dialogue camera embedded in room architecture.
};

class Cinematic {
public:
    void prepare(const Resources& db,const Dialog& dialog);
    void begin(const DialogNode& node,const Module& area,bool reply=false);
    // Once the line finishes, frame the player while choices remain on
    // screen. This never selects a response or executes a reply script.
    bool response(const Dialog&,const Conversation&,const Module&,float elapsed,
                  float voiceDuration,bool blocked);
    float duration() const noexcept { return length_; }
    bool camera(float elapsed,RoomCamera& out) const;
    // Call when no animated or placed camera is active, with model heights
    // in metres. A return of false leaves the fallback camera untouched.
    bool conversation(const Movement& movement,Position speakerFeet,float speakerHeight,float speakerYaw,
                      Position listenerFeet,float listenerHeight,RoomCamera& out) const;
    // Apply to a fresh copy of the character's normal transform each frame.
    // Keys are case-insensitive DLG tags, including PLAYER.
    bool actor(std::string participant,float elapsed,Instance& out,const Motion* rig=nullptr) const;
    bool speak(float elapsed,Instance& speaker) const;
    // The media lookup may use a different resource from the DLG sound.
    // Sample the original PCM before applying the user's volume control.
    void set_voice(const std::string& decoded,float seconds,float level);
    static float gaze(float distance,float eyeDifference) noexcept;
    std::uint32_t listener(std::uint32_t speaker,std::uint32_t explicitListener,
                           std::uint32_t leader,std::uint32_t owner);
    void perform(std::string participant,bool owner,bool speaking,bool listening,
                 float elapsed,float speechTime,Instance& out,const Motion* rig);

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
    std::map<int,float> pullBacks_;
    struct Lips;
    std::shared_ptr<const Lips> lips_;
    std::string voice_;
    std::string decoded_;
    float voiceSeconds_=0,voiceLevel_=0;
    bool hasCaption_=false,playbackKnown_=false;
    RoomCamera view_{};
    Cue shot_;
    float length_=0;
    bool placed_=false;
    unsigned sequence_=0;
    int angle_=2;
    float side_=1;
    float cameraHeight_=0,targetHeight_=0,pullBack_=0;
    std::uint32_t previousSpeaker_=0,previousListener_=0;
    bool computer_=false,pairChanged_=false;
    bool answering_=false,waitActors_=false;
    bool hideHands_=false,hideHeadgear_=false;
    std::set<std::string> participants_;
    float responseAt_=-1;
    bool hold_=false;
};
} // namespace k1
