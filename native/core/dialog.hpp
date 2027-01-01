#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace k1 {
class Resources;
struct Module;

struct DialogLink {
    std::size_t index = 0;
    std::string active; // predicate resref
    bool child = false;
};
struct DialogNode {
    std::string text, speaker, listener, voice, sound, script, quest;
    std::uint32_t text_ref = 0xffffffffu, delay = 0xffffffffu, wait_flags = 0;
    int quest_entry = 0, plot_index = -1, camera_id = -1, camera_angle = 0,
        camera_animation = -1, fade_type = 0;
    float plot_xp = 1, fov = 0, fade_delay = 0, fade_length = 0;
    std::vector<std::pair<std::string,int>> animations;
    std::vector<DialogLink> links;
    float cam_height=0,target_height=0;
    int camera_effect=-1;
    std::uint32_t fade_color=0;
};
float dialog_fade(const DialogNode&,float elapsed);
struct Dialog {
    std::string resref, on_end, on_abort, camera_model, vo_id, ambient;
    bool skippable = false, animated_cut = false, unequip_items = false, unequip_head = false;
    int type = 0, computer_type = 0, entry_delay = 0, reply_delay = 0;
    std::vector<std::pair<std::string,std::string>> stunts;
    std::vector<DialogLink> starts;
    std::vector<DialogNode> entries, replies;
};
Dialog parse_dialog(const std::vector<std::uint8_t>& bytes, const Resources* db = nullptr);
Dialog load_dialog(const Module& module, const Resources& db, const std::string& ref);

struct DialogCallbacks {
    std::function<bool(const std::string&)> condition;
    std::function<void(const std::string&)> action;
    std::function<void(const DialogNode&)> visit; // journal, plot, camera, voice
    std::function<bool(const std::string&)> speaker{}; // availability of optional participants
};
// Entry is an index into Dialog::entries. Each replies element indexes
// Dialog::replies. A single empty reply is a continuation. If there are no
// replies, advance(d,0,cb) ends the conversation after the final spoken line.
struct Conversation {
    bool active = false;
    std::size_t entry = 0;
    std::vector<std::size_t> replies;
    static constexpr std::size_t no_reply=static_cast<std::size_t>(-1);
    std::size_t answer=no_reply;
    bool answering() const {return active && answer!=no_reply;}
    bool start(const Dialog& d, const DialogCallbacks& cb);
    // The presentation host can pause between a chosen reply's action
    // and its outgoing links. Simulators traverse both in one call.
    bool advance(const Dialog& d, std::size_t choice, const DialogCallbacks& cb, bool stage=false);
    void abort(const Dialog& d, const DialogCallbacks& cb);
};
} // namespace k1
