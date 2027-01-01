// The PC dialogue format is a directed graph with two node tables.
// Child links can share nodes, point backwards or form cycles. Advance a
// single player decision per call and keep the data graph immutable.
#include "dialog.hpp"
#include "archive.hpp"
#include "module.hpp"
#include "resources.hpp"
#include <algorithm>
#include <cmath>

namespace k1 {
namespace {
using namespace archive;
std::vector<DialogLink> parse_links(const Gff& g, U32 row, View key, std::size_t bound) {
    const auto children = g.list(key,false,row);
    ensure(children.size()<=1024,"Oversized dialog link list");
    std::vector<DialogLink> links;
    links.reserve(children.size());
    for (auto child : children) {
        const auto index=g.field(child,"Index",4,absent);
        ensure(index<bound,"Invalid dialog link");
        links.push_back({index,g.ref(child,"Active",false),g.integer(child,"IsChild")!=0});
    }
    return links;
}

DialogNode parse_node(const Gff& g, const Resources* db, U32 row, bool entry,
                      std::size_t bound, std::size_t& budget) {
    DialogNode n;
    n.text_ref=g.localized("Text",row,true,&n.text);
    if (db && n.text_ref!=absent) n.text=db->text(n.text_ref);
    ensure(n.text.size()<=65536,"Oversized dialogue line");
    n.speaker=g.text(row,"Speaker",false);
    n.listener=g.text(row,"Listener",false);
    n.voice=g.ref(row,"VO_ResRef",false);
    n.sound=g.ref(row,"Sound",false);
    if (n.voice.empty() && db && n.text_ref!=absent) n.voice=db->sound(n.text_ref);
    n.script=g.ref(row,"Script",false);
    n.quest=g.text(row,"Quest",false);
    n.quest_entry=g.integer(row,"QuestEntry");
    n.plot_index=g.integer(row,"PlotIndex",-1);
    n.plot_xp=g.number(row,"PlotXPPercentage",1);
    n.delay=g.field(row,"Delay",4,absent);
    n.wait_flags=g.field(row,"WaitFlags",4);
    n.camera_id=g.integer(row,"CameraID",-1);
    n.camera_angle=g.integer(row,"CameraAngle");
    n.camera_animation=g.integer(row,"CameraAnimation",-1);
    n.fade_type=g.integer(row,"FadeType");
    n.fade_delay=g.number(row,"FadeDelay");
    n.fade_length=g.number(row,"FadeLength");
    if(n.fade_type && g.has(row,"FadeColor")) {
        const auto color=g.vector(row,"FadeColor",false);
        for(unsigned k=0;k<3;++k)
            n.fade_color=(n.fade_color<<8)|static_cast<std::uint32_t>(
                std::lround(255.f*std::clamp(color[k],0.f,1.f)));
    }
    n.fov=g.number(row,"CamFieldOfView");
    n.cam_height=g.number(row,"CamHeightOffset");
    n.target_height=g.number(row,"TarHeightOffset");
    n.camera_effect=g.integer(row,"CamVidEffect",-1);
    const auto actors=g.list("AnimList",false,row);
    ensure(actors.size()<=128,"Oversized dialogue animation");
    std::size_t used=n.text.size()+n.speaker.size()+n.listener.size()+n.quest.size();
    for (auto a : actors) {
        n.animations.emplace_back(g.text(a,"Participant",false),g.integer(a,"Animation"));
        used+=n.animations.back().first.size();
    }
    n.links=parse_links(g,row,entry ? "RepliesList" : "EntriesList",bound);
    used+=n.links.size()*sizeof(DialogLink)+n.animations.size()*sizeof(n.animations.front());
    ensure(used<=budget,"Oversized dialogue graph");
    budget-=used;
    return n;
}

bool enabled(const DialogLink& link, const DialogCallbacks& cb) {
    // A missing predicate handler must never make a gated reply selectable.
    return link.active.empty() || (cb.condition && cb.condition(link.active));
}
void run_script(const std::string& script, const DialogCallbacks& cb) {
    if (!script.empty() && cb.action) cb.action(script);
}
void play(const DialogNode& node, const DialogCallbacks& cb) {
    if (cb.visit) cb.visit(node);
    run_script(node.script,cb);
}
bool enter(Conversation& c, const Dialog& d, const std::vector<DialogLink>& links,
           const DialogCallbacks& cb) {
    for (const auto& link : links) {
        const auto& n=d.entries.at(link.index);
        // A set of alternatives may encode companion interjections solely
        // by speaker tag, with no explicit conditional script. A single
        // entry can also be a disembodied voice or a scripted cutaway.
        if (&link!=&links.back() && !n.speaker.empty() && cb.speaker && !cb.speaker(n.speaker))continue;
        if (!enabled(link,cb)) continue;
        c.entry=link.index;
        c.active=true;
        play(n,cb);
        for (const auto& reply:n.links) {
            if (enabled(reply,cb)) c.replies.push_back(reply.index);
        }
        return true;
    }
    return false;
}
} // namespace

float dialog_fade(const DialogNode& line,float elapsed) {
    // 1/2 are cuts to/from the authored color, 3/4 are timed
    // reveals/obscures. The delay holds the initial opacity.
    if(line.fade_type<1 || line.fade_type>4) return 0;
    const float age=elapsed-line.fade_delay;
    const float progress=age<0 ? 0.f : line.fade_type<=2 || line.fade_length<=0 ?
        1.f : std::min(1.f,age/line.fade_length);
    return line.fade_type==1 || line.fade_type==4 ? progress : 1.f-progress;
}

Dialog parse_dialog(const std::vector<std::uint8_t>& bytes,const Resources* db) {
    const Gff g(view(bytes),"DLG V3.2");
    Dialog d;
    d.on_end=g.ref(0,"EndConversation",false);
    d.on_abort=g.ref(0,"EndConverAbort",false);
    d.camera_model=g.ref(0,"CameraModel",false);
    d.ambient=g.ref(0,"AmbientTrack",false);
    d.vo_id=g.text(0,"VO_ID",false);
    d.skippable=g.integer(0,"Skippable")!=0;
    d.animated_cut=g.integer(0,"AnimatedCut")!=0;
    d.unequip_items=g.integer(0,"UnequipItems")!=0;
    d.unequip_head=g.integer(0,"UnequipHItem")!=0;
    d.type=g.integer(0,"ConversationType");
    d.computer_type=g.integer(0,"ComputerType");
    d.entry_delay=g.integer(0,"DelayEntry");
    d.reply_delay=g.integer(0,"DelayReply");
    auto stunts=g.list("StuntList");
    ensure(stunts.size()<=128,"Oversized stunt list");
    for (auto r:stunts)
        d.stunts.emplace_back(g.text(r,"Participant",false),g.ref(r,"StuntModel",false));
    auto entries=g.list("EntryList",true);
    auto replies=g.list("ReplyList");
    d.starts=parse_links(g,0,"StartingList",entries.size());
    ensure(entries.size()+replies.size()<=4096,"Oversized dialog");
    d.entries.reserve(entries.size());
    d.replies.reserve(replies.size());
    std::size_t budget=8*1024*1024;
    for (auto row:entries)
        d.entries.push_back(parse_node(g,db,row,true,replies.size(),budget));
    for (auto row:replies)
        d.replies.push_back(parse_node(g,db,row,false,entries.size(),budget));
    return d;
}

Dialog load_dialog(const Module& module,const Resources& db,const std::string& ref) {
    auto d=parse_dialog(module.read(ref,2029,&db),&db);
    d.resref=archive::lower(ref);
    return d;
}

bool Conversation::start(const Dialog& d,const DialogCallbacks& cb) {
    if (active) throw std::logic_error("Previous dialog is active");
    replies.clear();
    answer=no_reply;
    return enter(*this,d,d.starts,cb);
}

bool Conversation::advance(const Dialog& d,std::size_t choice,const DialogCallbacks& cb,bool stage) {
    if (!active) return false;
    if (choice && choice>=replies.size()) throw std::out_of_range("Invalid dialog choice");
    if (!replies.empty()) {
        answer=replies.at(choice);
        const auto& reply=d.replies.at(answer);
        replies.clear();
        play(reply,cb);
        if(!active) return false;
        if(stage) {
            const bool pause=reply.delay!=0xffffffffu && reply.delay>0;
            const bool gesture=std::any_of(reply.animations.begin(),reply.animations.end(),
                [](const auto& cue){return archive::lower(cue.first)=="player";});
            if(pause || reply.fade_type || !reply.sound.empty() || (reply.wait_flags&12) ||
               gesture || (reply.text.empty() && !reply.animations.empty())) return true;
        }
    }
    if(answering()) {
        const auto& reply=d.replies.at(answer);
        answer=no_reply;
        if (enter(*this,d,reply.links,cb)) return true;
    }
    active=false;
    run_script(d.on_end,cb);
    return false;
}

void Conversation::abort(const Dialog& d,const DialogCallbacks& cb) {
    if (!active) return;
    active=false;
    answer=no_reply;
    replies.clear();
    run_script(d.on_abort,cb);
}
} // namespace k1
