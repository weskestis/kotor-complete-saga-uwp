// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "ncs.hpp"
#include <string>
#include "../media/Decoder.hpp"
namespace k1 {
struct Session;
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
    void pause(bool paused);
    bool speaking() const;
    double speech_length() const;
    const media::Picture* picture() const;
    const std::string& warning() const;
};
}
