// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "appearance.hpp"
#include "campaign.hpp"
#include "combat_view.hpp"
#include "catalog.hpp"
#include "geometry.hpp"
#include "media_index.hpp"
#include "movement.hpp"
#include "minigame.hpp"
#include "navigation.hpp"
#include "module.hpp"
#include "walk.hpp"
namespace k1 {
struct Session {
    std::shared_ptr<const Resources> database;
    Rules rules;
    Module area;
    Geometry geometry;
    WalkMesh walk;
    Movement movement;
    Navigation navigator;
    Minigame mini;
    CombatView combat;
    std::unique_ptr<Campaign> game;
    std::unique_ptr<Appearance> appearance;
    std::unique_ptr<MediaIndex> media;
    std::size_t keys=0, choice=0, selected=0;
    std::uint64_t revision=0, drawn=0;
    std::vector<Id> actors;
    std::vector<ModelSpec> specs;
    std::string location, layout;
    std::map<std::string,int> room_clips;
    std::map<Id,std::pair<std::string,std::string>> head_overrides;
    Character hero;
    bool full() const {return appearance!=nullptr;}
    void choose(std::size_t slot);
    void reset_skills();
    void start(std::string name,int visual,const std::function<void(Entity&)>& setup={});
    void resume(const std::filesystem::path& path);
    void travel();
    void refresh(bool change_area=false);
    void pose(float dt);
};
Session load_session(const std::filesystem::path& root);
} // namespace k1
