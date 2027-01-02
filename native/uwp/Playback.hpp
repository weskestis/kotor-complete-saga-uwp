// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <memory>
#include "ncs.hpp"
#include <string>
#include "../media/Decoder.hpp"
namespace k1 {
struct Session;
class Profile;
class Playback {
    struct Impl;
    std::unique_ptr<Impl> p;
public:
    Playback();
    ~Playback();
    Playback(const Playback&)=delete;
    Playback& operator=(const Playback&)=delete;
    void tick(Session& session,float seconds,bool skip=false);
    void cue(Session& session,const std::string& ref);
    bool command(const ncs::Call& c);
    void stop();
    void settings(const Profile& preferences);
    bool replay(Session& session,const std::string& ref,float dt,bool skip);
    void title(Session& session);
    void pause(bool paused);
    bool speaking() const;
    double speech_length() const;
    const std::string& speech_ref() const;
    float speech_level() const;
    float speech_time(float fallback) const;
    const media::Picture* picture() const;
    std::uint64_t picture_revision() const;
    const std::string& warning() const;
};
}
