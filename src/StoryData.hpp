// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Room.hpp"
#include "GameFiles.hpp"
#include <map>
#include <string>
#include <vector>
#include <utility>

namespace saga {
struct StoryObject {
    // IDs follow the original module index e.g. ac1 = A creature list index 1,
    // ad5 door, ap0 placeable, at0 trigger, aw0 waypoint (b for module B).
    std::string id, kind, tag, resref, name, model, dialogue, destination, script;
    Vec3 pos{};
    float yaw{};
    int hp{}, appearance{};
    bool locked{};
    std::map<std::string,int> loot; // item resref -> count
    std::vector<Vec3> polygon; // triggers in world space
};
struct StoryChoice {
    std::string text, script;
    int next{-1}; // -1 ends the dialogue
    std::string visibility;
    std::vector<std::pair<std::string,int>> branches;
};
struct StoryLine {
    std::string speaker, text, voice, script;
    std::vector<StoryChoice> choices; // empty -> continue to exit
};
struct StoryData {
    std::map<std::string,StoryObject> objects;
    std::map<std::string,std::string> items;
    // conversation -> entry number -> line
    std::map<std::string,std::map<int,StoryLine>> dialogues;
    // Resolve conditional links and macros for "soldier", "scout" or "scoundrel".
    // Caller keeps track of the conversation, index and current StoryLine.
    StoryLine line(const std::string& conversation,int index,
                   const std::string& profession="soldier",int parts=0,int spikes=0,
                   bool shields=false,bool patrol=false,
                   const std::string& playerName="") const;
};
// Missing campaign returns empty data so old room-only packs can still load.
// Duplicate, malformed, truncated or oversized campaign data throws.
StoryData loadStoryData(const GameFiles& files);
}
