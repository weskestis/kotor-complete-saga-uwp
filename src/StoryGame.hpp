// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "StoryHud.hpp"
#include "RoomLoader.hpp"
#include "RoomWalk.hpp"
#include <memory>

namespace saga {
struct StoryInput {
    float x{},y{},lookX{},lookY{};
    bool sprint{},guide{},use{},back{},heal{},menu{},special{},cycle{};
    int change{};
};

// The campaign advances on the simulation thread. Only prepareStory reads
// game resources. Save files are always kept separately in LocalState.
class StoryGame {
public:
    static std::shared_ptr<StoryGame> prepare(const GameFiles&, RoomLoad&,
                                              const std::filesystem::path& localState);
    void enter(RoomWalker&);
    void tick(RoomWalker&,float dt,StoryInput);
    const StoryHud& hud() const;
    const std::vector<ActorState>& actors() const;
    const std::string& voice() const;
    bool combat() const;
    bool taris() const;
    bool quit() const;
    std::string takeEffect();
    std::string takeMovie();
private:
    struct Impl;
    std::shared_ptr<Impl> p_;
};
}
