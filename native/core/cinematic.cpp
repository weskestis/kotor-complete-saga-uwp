// SPDX-License-Identifier: GPL-3.0-or-later
// PC DLG clip ordinals and camera conventions cross-checked with reone's
// animationutil and game cameras (GPL-3.0-or-later).
#include "cinematic.hpp"
#include "animation.hpp"
#include "archive.hpp"
#include "dialog.hpp"
#include "module.hpp"
#include "movement.hpp"
#include "materials.hpp"
#include "resources.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <utility>

namespace k1 {
namespace {
constexpr float radians=.01745329251994329577f;
std::string lowered(std::string s) {
    for(char& c:s) if(c>='A' && c<='Z') c=char(c+'a'-'A');
    return s;
}
std::string participantKey(std::string s) {
    // A small number of labels in the DLG stunt table insert spaces
    // between the words of the corresponding placed object's tag.
    s.erase(std::remove_if(s.begin(),s.end(),[](char c){return c==' ' || c=='\t';}),s.end());
    return lowered(std::move(s));
}

// The four ordinal ranges distinguish local/world placement and whether
// playback wraps. The on-disk clip numbers start at one in each range.
std::string cut(int id) {
    if(id<1000 || id>=1800) return {};
    const int number=(id-1000)%200+1;
    if(number>128) return {};
    std::string result="cut000";
    result[3]=char('0'+number/100);
    result[4]=char('0'+number/10%10);
    result[5]=char('0'+number%10);
    if((id/200)%2==0) result+='w';
    if(id>=1400) result+='l';
    return result;
}

// The semantic DLG rows have user-facing labels. The separate animation
// table supplies actual model names, including mods' replacements.
int animationRow(int id) {
    static constexpr std::pair<int,int> rows[]={
        {0,6},{1,92},{6,81},{28,33},{29,31},{30,18},{32,24},{33,24},{34,16},{35,19},
        {38,25},{39,27},{40,26},{41,29},{42,28},{44,17},{55,12},
        {52,7},{53,11},{54,10},{56,13},{57,14},{58,15},{59,40},{60,41},{70,37},
        {120,32},{121,44},{122,53},{123,54},{124,74},{125,43},
        {126,68},{127,38},{137,76},{139,79},{148,92},{149,6},
        {150,72},{154,370},{155,371},{163,384},{164,385}
    };
    if(id<10000) return id;
    for(const auto& row:rows) if(row.first==id-10000) return row.second;
    return -1;
}

void angle(RoomCamera& out,const Bone& m) {
    // Authored camera coordinates put +X right, +Y up, -Z ahead.
    const float x=-m.m[0][2],y=-m.m[1][2],z=-m.m[2][2];
    const float flat=std::hypot(x,y);
    out.pitch=std::atan2(z,flat);
    out.yaw=flat>1.e-6f ? std::atan2(x,y) : std::atan2(-m.m[1][0],m.m[0][0]);
    const float c=std::cos(out.yaw),s=std::sin(out.yaw);
    const float right=m.m[0][0]*c-m.m[1][0]*s;
    const float up=m.m[2][0]*std::cos(out.pitch)-(m.m[0][0]*s+m.m[1][0]*c)*std::sin(out.pitch);
    out.roll=std::atan2(up,right);
}
} // namespace

struct Cinematic::Lips {
    struct Key { float time; std::uint8_t shape; };
    struct Line { float length=0; std::vector<Key> keys; };
    std::filesystem::path root;
    std::map<std::string,Line> lines;

    static float seconds(archive::View bytes,std::size_t offset) {
        const auto bits=archive::u32(bytes,offset);
        float result=0;
        std::memcpy(&result,&bits,sizeof(result));
        archive::ensure(std::isfinite(result) && result>=0 && result<=3600,"Invalid LIP time");
        return result;
    }

    // Every localized MOD contains an ERF key table. Multiple modules can
    // share the same alien line, so store each spoken resource only once.
    void index(archive::View b,std::size_t& remaining) {
        using namespace archive;
        ensure(sub(b,0,8)=="MOD V1.0","Invalid speech archive");
        const std::size_t count=u32(b,16);
        ensure(count<=65536,"Oversized speech archive");
        const auto keys=sub(b,u32(b,24),24*count);
        const auto records=sub(b,u32(b,28),8*count);
        for(std::size_t i=0;i<count;++i) {
            if((u32(keys,24*i+20)&65535u)!=3004) continue;
            const auto name=lower(field16(keys,24*i));
            if(name.empty() || lines.count(name)) continue;
            const std::size_t id=u32(keys,24*i+16);
            ensure(id<count && lines.size()<65536,"Invalid LIP resource index");
            auto bytes=sub(b,u32(records,8*id),u32(records,8*id+4));
            ensure(sub(bytes,0,8)=="LIP V1.0","Invalid speech animation");
            const std::size_t n=u32(bytes,12);
            ensure(n<=65536 && n<=remaining && n<=(bytes.size()-16)/5,"Invalid LIP key count");
            remaining-=n;
            if(!n) continue;
            auto& line=lines[name];
            line.length=seconds(bytes,8);
            line.keys.reserve(n);
            float last=0;
            for(std::size_t j=0;j<n;++j) {
                auto t=seconds(bytes,16+5*j);
                auto shape=static_cast<std::uint8_t>(bytes[20+5*j]);
                ensure(shape<16 && t>=last && t<=line.length+.001f,"Invalid LIP key");
                line.keys.push_back({t,shape});
                last=t;
            }
        }
    }
    explicit Lips(const std::filesystem::path& base):root(base) {
        namespace fs=std::filesystem;
        std::size_t budget=64*1024*1024,remaining=2000000;
        for(const auto& dir:fs::directory_iterator(root)) {
            if(!fs::is_directory(dir.symlink_status()) || lowered(dir.path().filename().string())!="lips") continue;
            for(const auto& entry:fs::directory_iterator(dir)) {
                if(!fs::is_regular_file(entry.symlink_status()) || lowered(entry.path().extension().string())!=".mod") continue;
                std::ifstream in(entry.path(),std::ios::binary|std::ios::ate);
                const std::streamoff len=in.tellg();
                archive::ensure(len>=160 && len<=static_cast<std::streamoff>(budget),"Invalid speech file size");
                std::string bytes(static_cast<std::size_t>(len),'\0');
                budget-=bytes.size();
                in.seekg(0);
                archive::ensure(bool(in.read(bytes.data(),len)),"Cannot read speech index");
                index(bytes,remaining);
            }
        }
    }
};

void Cinematic::prepare(const Resources& db,const Dialog& dialog) {
    Cinematic next;
    next.computer_=dialog.type==1;
    next.hideHands_=dialog.unequip_items;
    next.hideHeadgear_=dialog.unequip_head;
    if(lips_ && lips_->root==db.root()) next.lips_=lips_;
    else next.lips_=std::make_shared<Lips>(db.root());
    std::size_t budget=128*1024*1024;
    next.track_=motion::load_hook(db,dialog.camera_model,"camerahook",budget);
    std::map<std::string,Stunt> loaded;
    for(const auto& pair:dialog.stunts) {
        const auto name=lowered(pair.second);
        auto entry=loaded.emplace(name,Stunt{});
        if(entry.second) entry.first->second=motion::load_hook(db,name,{},budget);
        next.models_[participantKey(pair.first)]=entry.first->second;
    }
    if(db.has("animations",2017)) {
        const auto table=db.table("animations");
        const auto add=[&](int id) {
            const int row=animationRow(id);
            if(row<0 || std::size_t(row)>=table.rows()) return;
            const std::string name=lowered(table.get(row,"name"));
            if(name.empty() || name=="****") return;
            next.actions_.emplace(id,Cue{name,table.integer(row,"looping",0)!=0});
        };
        for(int id=0;id<1000 && std::size_t(id)<table.rows();++id) add(id);
        for(int id=10000;id<10166;++id) add(id);
    }
    if(db.has("dialoganimations",2017)) {
        const auto table=db.table("dialoganimations");
        if(table.has("cu_pb_range")) for(std::size_t i=0;i<table.rows() && i<1000;++i) {
            const auto& value=table.get(i,"cu_pb_range");
            float reach=0;
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),reach);
            if(parsed.ec==std::errc{} && reach>0 && reach<5.f)
                next.pullBacks_.emplace(10000+static_cast<int>(i),reach);
        }
    }
    *this=std::move(next);
}

void Cinematic::begin(const DialogNode& node,const Module& area,bool reply) {
    const bool answer=reply && !node.text.empty();
    auto name=cut(node.camera_animation);
    // Some silent links in stunt dialogues request an animated camera
    // without naming a shot. Hold the outgoing lens through the link.
    const bool holdView=node.camera_angle==5 || (reply && !answer &&
        (!node.camera_angle || (node.camera_angle==4 && name.empty())));
    if(holdView && shot_.model && camera(length_,view_)) placed_=true;
    length_=0;
    answering_=reply;
    waitActors_=(node.wait_flags&4)!=0 || (reply && node.delay==0xffffffffu);
    responseAt_=-1;
    hold_=false;
    pairChanged_=true;
    if(hideHands_ || hideHeadgear_) {
        participants_.insert("player");
        participants_.insert(node.speaker.empty()?"owner":participantKey(node.speaker));
        if(!node.listener.empty()) participants_.insert(participantKey(node.listener));
        for(const auto& pair:node.animations) participants_.insert(participantKey(pair.first));
    }
    playbackKnown_=false;
    voiceSeconds_=voiceLevel_=0;
    decoded_.clear();
    hasCaption_=node.text.find_first_not_of(" \r\n\t")!=std::string::npos;
    voice_=lowered(node.sound);
    if(voice_.empty() || !lips_ || !lips_->lines.count(voice_)) voice_=lowered(node.voice);
    actors_.clear();
    shot_={};
    if(!holdView) {
        placed_=false;
        // A zero angle lets the conversation choose its own coverage.
        // Start over the listener's shoulder and alternate shot sizes.
        static constexpr int automatic[]={2,1,2,3,1,2,1,3};
        angle_=node.camera_angle ? node.camera_angle : answer ? 1 : automatic[sequence_%8];
        ++sequence_;
        const auto actor=answer?"player":participantKey(node.speaker.empty()?"owner":node.speaker);
        const auto listener=participantKey(node.listener.empty()?(answer?"owner":"player"):node.listener);
        side_=actor<listener ? 1.f : -1.f;
        cameraHeight_=std::clamp(node.cam_height,-3.f,3.f);
        targetHeight_=std::clamp(node.target_height,-3.f,3.f);
        pullBack_=0;
        for(const auto& gesture:node.animations) {
            if(participantKey(gesture.first)!=actor) continue;
            auto reach=pullBacks_.find(gesture.second);
            if(reach!=pullBacks_.end()) pullBack_=reach->second;
        }
    }
    if(!name.empty() && track_) {
        const auto time=motion::duration(track_,name);
        if(time>=0) {
            placed_=false;
            shot_={std::move(name),node.camera_animation>=1400,true,track_};
            if(!shot_.loop) length_=time;
            view_={};
            if(node.fov>0) view_.fov=node.fov;
        }
    }
    if(!shot_.model && node.camera_angle==6) {
        for(const auto& c:area.cameras) {
            if(c.id!=node.camera_id) continue;
            view_={c.pose.x,c.pose.y,c.pose.z+c.height};
            view_.inset=true;
            if(c.fov>0) view_.fov=c.fov;
            // Fixed security feeds can start inside the monitor housing.
            // Clip the near panel (about 10 cm from the Endar lens).
            if(node.camera_effect==0) view_.near_clip=.2f;
            angle(view_,motion::placed_camera(c.orientation,c.pitch*radians));
            placed_=true;
            break;
        }
    }
    // A DLG may be shared between areas, only one of which contains its
    // camera ID. Frame two live participants if the authored lens is absent.
    if(!shot_.model && !placed_ && (angle_==4 || angle_==6)) angle_=2;
    for(const auto& pair:node.animations) {
        auto tag=participantKey(pair.first);
        const int id=pair.second;
        auto clip=cut(id);
        if(clip.empty()) {
            if(auto action=actions_.find(id);action!=actions_.end()) actors_[tag]=action->second;
            continue;
        }
        Cue cue{std::move(clip),id>=1400,(id/200)%2==0};
        if(auto model=models_.find(tag);model!=models_.end()) {
            const auto time=motion::duration(model->second,cue.clip);
            if(time<0) continue;
            cue.model=model->second;
            if(!cue.loop && ((node.wait_flags&4) || !shot_.model)) length_=std::max(length_,time);
        }
        actors_[tag]=std::move(cue);
    }
    if(reply) {
        if(node.delay!=0xffffffffu) length_=std::max(length_,static_cast<float>(node.delay));
        if(node.fade_type) length_=std::max(length_,node.fade_delay+node.fade_length);
        if(!node.animations.empty() && node.delay==0xffffffffu) {
            // Silent replies with a looping pose still need a finite hold.
            const float words=static_cast<float>(node.text.size())*.035f;
            length_=std::max(length_,answer?std::clamp(words,.8f,2.f):.35f);
        }
    }
}

bool Cinematic::response(const Dialog& dialog,const Conversation& cursor,const Module& area,
                         float elapsed,float voiceDuration,bool blocked) {
    if(responseAt_>=0) return true;
    if(hold_ || blocked || computer_ || dialog.animated_cut || shot_.model ||
       !cursor.active || cursor.entry>=dialog.entries.size() || cursor.replies.empty()) return false;
    const auto& line=dialog.entries[cursor.entry];
    // Give silent subtitles the same reading time as the advancing script.
    // Under load the mixer can be ahead of game time, so wait for both.
    float until=voiceDuration>0 ? voiceDuration+.12f :
        line.text.empty() ? .35f : std::clamp(static_cast<float>(line.text.size())*.051f,1.65f,15.f);
    if(line.delay!=0xffffffffu) until=std::max(until,static_cast<float>(line.delay));
    if(line.wait_flags&8) until=std::max(until,line.fade_delay+line.fade_length);
    if(elapsed<std::max(length_,until)) return false;
    // A single view must work for the whole list. Highlighting another
    // answer must not restart a gesture, cut a shot or imply a decision.
    hold_=true;
    const DialogNode* first=nullptr;
    for(auto choice:cursor.replies) {
        if(choice>=dialog.replies.size()) return false;
        const auto& reply=dialog.replies[choice];
        if(reply.text.find_first_not_of(" \t\r\n")==std::string::npos) return false;
        if(!reply.camera_angle) continue;
        if(reply.camera_angle==4 || reply.camera_angle==5) return false;
        if(first && (first->camera_angle!=reply.camera_angle || first->camera_id!=reply.camera_id))
            return false;
        first=&reply;
    }
    if(placed_ && !first) return false;
    DialogNode view;
    view.speaker="player";
    view.listener=line.speaker.empty() ? "owner" : line.speaker;
    view.camera_angle=first?first->camera_angle:1;
    if(first) {
        view.camera_id=first->camera_id;
        view.cam_height=first->cam_height;
        view.target_height=first->target_height;
        if(view.camera_angle==6 && std::none_of(area.cameras.begin(),area.cameras.end(),
            [&](const auto& c){return c.id==view.camera_id;})) return false;
    }
    // NPCs such as a kneeling or prone speaker can keep an authored
    // looping pose through the choice. Never act out the player's answer
    // before it is chosen, or play a gesture unique to one branch.
    for(const auto& gesture:dialog.replies[cursor.replies.front()].animations) {
        if(participantKey(gesture.first)=="player") continue;
        const auto cue=actions_.find(gesture.second);
        if(cue==actions_.end() || !cue->second.loop) continue;
        const bool common=std::all_of(cursor.replies.begin(),cursor.replies.end(),[&](const auto i){
            const auto& gestures=dialog.replies[i].animations;
            return std::find(gestures.begin(),gestures.end(),gesture)!=gestures.end();
        });
        if(common) view.animations.push_back(gesture);
    }
    begin(view,area);
    responseAt_=elapsed;
    return true;
}

bool Cinematic::camera(float elapsed,RoomCamera& out) const {
    if(placed_) { out=view_;return true; }
    Bone sampled;
    if(!motion::sample_hook(shot_.model,shot_.clip,elapsed,shot_.loop,sampled)) return false;
    out=view_;
    out.x=sampled.m[0][3];out.y=sampled.m[1][3];out.z=sampled.m[2][3];
    angle(out,sampled);
    return true;
}

float Cinematic::gaze(float distance,float eyeDifference) noexcept {
    if(!std::isfinite(distance) || !std::isfinite(eyeDifference) || distance<.25f) return 0;
    // Reserve some of the angle for eye movement. Looking down at a droid
    // must not tip the chin through the chest or tilt the whole torso.
    return std::clamp(.70f*std::atan2(eyeDifference,distance),-22.f*radians,17.f*radians);
}

bool Cinematic::conversation(const Movement& movement,Position speakerFeet,float speakerHeight,
                             float speakerYaw,Position listenerFeet,float listenerHeight,RoomCamera& out) const {
    using namespace materials;
    if(placed_ || shot_.model || computer_ || angle_<1 || angle_>3) return false;
    const auto delta=sub(listenerFeet,speakerFeet);
    const auto separation=std::hypot(delta.x,delta.y);
    if(separation<.3f || separation>12.f || !std::isfinite(separation) || !std::isfinite(speakerYaw)) return false;
    const float height=std::clamp(speakerHeight,.45f,4.f);
    const float other=std::clamp(listenerHeight,.45f,4.f);
    const auto speaker=add(speakerFeet,{0,0,height*.87f});
    const auto listener=add(listenerFeet,{0,0,other*.87f});
    const Position axis{delta.x/separation,delta.y/separation,0},across{axis.y,-axis.x,0};
    const Position facing{std::sin(speakerYaw),std::cos(speakerYaw),0};
    const bool pair=angle_==3 && separation<5.f;
    const bool shoulder=angle_==2 && separation>.7f && separation<3.6f;
    const float pull=pair || shoulder ? 0.f : pullBack_;
    Position target=pair ? sub(mix(speaker,listener,.5f),{0,0,.2f*height}) :
        add(speaker,add(mul(axis,shoulder?.2f:.08f),{0,0,shoulder?-.08f:0.f}));
    target.z+=targetHeight_-.17f*pull;
    Position best{};
    float score=-1;
    for(float side:{side_,-side_}) {
        Position desired;
        if(pair) {
            const float reach=std::max(.78f*height,.84f*separation+.38f);
            desired=add(target,add(mul(across,side*reach),{0,0,.18f*height}));
        } else if(shoulder) {
            desired=add(listener,add(mul(axis,.28f),mul(across,side*std::clamp(.34f*other,.39f,.84f))));
            desired.z=.66f*listener.z+.34f*speaker.z+.035f*other;
        } else {
            const float reach=std::clamp(.4f*height,.46f,1.6f)+pull;
            const auto lateral=Position{facing.y,-facing.x,0};
            desired=add(speaker,add(mul(facing,.86f*reach),mul(lateral,.5f*side*reach)));
            desired.z+=.035f*height;
        }
        desired.z+=cameraHeight_;
        const auto eye=movement.camera(target,desired,.12f);
        const auto ray=sub(eye,target),intended=sub(desired,target);
        const auto separationFromListener=std::hypot(eye.x-listener.x,eye.y-listener.y);
        if(separationFromListener<.28f || dot(ray,ray)<.16f) continue;
        if(!movement.visible(eye,speaker) || (pair && !movement.visible(eye,listener))) continue;
        const float quality=dot(ray,ray)/std::max(.01f,dot(intended,intended));
        if(quality>score) {score=quality;best=eye;}
        if(quality>.95f) break;
    }
    if(score<(pair?.72f:.36f)) {
        // In a corridor a wall may truncate both sides of a two-shot or
        // both shoulder positions. Try a close-up between the participants
        // before giving up and handing the shot to the gameplay camera.
        if(!pair && !shoulder) return false;
        target=add(speaker,add(mul(axis,.06f),{0,0,targetHeight_}));
        const float reach=std::min(separation-.21f,std::clamp(height*.42f,.52f,1.45f));
        if(reach<.46f)return false;
        bool recovered=false;
        for(float side:{side_,-side_,0.f}) {
            Position desired=add(speaker,add(mul(axis,reach),mul(across,side*.32f*reach)));
            desired.z+=cameraHeight_+.035f*height;
            const auto eye=movement.camera(target,desired,.12f);
            const auto ray=sub(eye,target);
            if(dot(ray,ray)<.16f || std::hypot(eye.x-listener.x,eye.y-listener.y)<.28f ||
               !movement.visible(eye,speaker)) continue;
            best=eye;recovered=true;break;
        }
        if(!recovered) return false;
    }
    const auto aim=sub(target,best);
    out={best.x,best.y,best.z,std::atan2(aim.x,aim.y),std::atan2(aim.z,std::hypot(aim.x,aim.y)),0,55};
    return true;
}

bool Cinematic::actor(std::string participant,float elapsed,Instance& out,const Motion* rig) const {
    auto found=actors_.find(participantKey(std::move(participant)));
    if(found==actors_.end()) return false;
    const auto& cue=found->second;
    // A few cutscene actors use clips embedded in their own model. If a
    // replacement rig lacks the clip, keep its placed pose in the scene.
    if(cue.world && !cue.model && rig && rig->duration(cue.clip)<0) return false;
    out.clip=cue.clip;
    out.clipTime=std::max(0.f,elapsed);
    out.loop=cue.loop;
    out.stunt=cue.model;
    if(cue.world) {
        out.origin={};
        out.yaw=out.pitch=out.roll=0;
        out.lift=0;
    }
    return true;
}
std::uint32_t Cinematic::listener(std::uint32_t speaker,std::uint32_t explicitListener,
                                  std::uint32_t leader,std::uint32_t owner) {
    if(!pairChanged_) return previousListener_;
    pairChanged_=false;
    auto result=explicitListener;
    if(!result && previousSpeaker_ && previousSpeaker_!=speaker) result=previousSpeaker_;
    if(!result && previousSpeaker_==speaker) result=previousListener_;
    if(!result || result==speaker) result=leader;
    if(result==speaker) result=owner;
    if(result==speaker) result=0;
    previousSpeaker_=speaker;previousListener_=result;
    return result;
}

void Cinematic::set_voice(const std::string& decoded,float seconds,float level) {
    if(responseAt_>=0) return;
    playbackKnown_=true;
    voiceSeconds_=std::isfinite(seconds)?std::max(0.f,seconds):0.f;
    voiceLevel_=std::isfinite(level)?std::clamp(level,0.f,1.f):0.f;
    // A missing DLG resource can fall through to the TLK sound. Use the
    // chosen resource for both audio and pose. Keep the original animation
    // if no audio device is available, even when dialogue is muted.
    if(decoded_!=decoded) {
        decoded_=decoded;
        voice_=lowered(decoded);
    }
}

void Cinematic::perform(std::string participant,bool owner,bool speaking,bool listening,
                        float elapsed,float speechTime,Instance& out,const Motion* rig) {
    // UnequipItems affects the hand slots. UnequipHItem is the separate
    // head slot flag. Both are presentation-only for this conversation.
    const bool participating=(hideHands_ || hideHeadgear_) &&
        (speaking || listening || (owner && participants_.count("owner")) ||
         (!participant.empty() && participants_.count(participantKey(participant))));
    out.hideHands=participating && hideHands_;
    out.hideHeadgear=participating && hideHeadgear_;
    bool directed=actor(std::move(participant),elapsed,out,rig);
    if(owner) directed=actor("owner",elapsed,out,rig)||directed;
    // A local one-shot's duration is known only on the participant's
    // real rig. Complete its motion before taking the outgoing link.
    if(waitActors_ && directed && !out.loop && !out.stunt && rig)
        length_=std::max(length_,rig->duration(out.clip));
    // Many PC responses have a placeholder VO name with no actual line.
    // Don't mime a monologue for those or for a nonverbal sound cue.
    const bool silent=speaking && playbackKnown_ && decoded_.empty() &&
        (voiceSeconds_>0 || !lips_ || !lips_->lines.count(voice_));
    if(responseAt_>=0 || (answering_ && voice_.empty()) || silent) {
        // Party replies are silent. Keep both faces alive while the
        // player reads instead of playing a speaking loop.
        listening=listening || speaking;
        speaking=false;
        if(responseAt_>=0) elapsed=std::max(0.f,elapsed-responseAt_);
    }
    if(!speaking) out.speech={};
    const bool voiced=speaking && speak(speechTime,out);
    if(!rig || directed || out.stunt || computer_ || (!speaking && !listening)) return;
    const bool injured=out.clip=="pauseinj" || out.clip=="talkinj" || out.clip=="listeninj";
    if(!injured && out.clip!="pause1" && out.clip!="tlknorm" && out.clip!="listen" && !out.clip.empty()) return;
    bool finished=voiceSeconds_>0 && speechTime>=voiceSeconds_;
    if(speaking && !voiced && !finished && lips_) {
        const auto line=lips_->lines.find(voice_);
        finished=line!=lips_->lines.end() && speechTime>=line->second.length;
    }
    const char* gesture=speaking && !finished ? "tlknorm" : "listen";
    if(injured) gesture=speaking && !finished ? "talkinj" : "listeninj";
    if(rig->duration(gesture)<0)return;
    out.clip=gesture;
    out.clipTime=std::max(0.f,elapsed);
    out.loop=true;
}
bool Cinematic::speak(float elapsed,Instance& speaker) const {
    speaker.speech={};
    if(!lips_ || voice_.empty() || !std::isfinite(elapsed)) return false;
    const float t=std::max(0.f,elapsed);
    if(voiceSeconds_>0 && (decoded_.empty() || t>=voiceSeconds_)) return false;
    const auto line=lips_->lines.find(voice_);
    if(line==lips_->lines.end()) {
        // A mod or incomplete localization may omit an authored track.
        // Interpolate a small jaw motion between the actual model's neutral
        // and open poses. Never use sound level to override authored keys.
        if(!hasCaption_ || decoded_.empty() || voiceSeconds_<=0) return false;
        speaker.speech={0,3,voiceLevel_,1};
        return true;
    }
    const auto& frames=line->second.keys;
    const float fade=std::max(0.f,t-line->second.length);
    if(fade>=.5f) return false;
    const auto after=std::upper_bound(frames.begin(),frames.end(),t,[](float time,const Lips::Key& v){
        return time<v.time;
    });
    const auto& a=after==frames.begin()?frames.front():*(after-1);
    const auto& b=after==frames.end()?frames.back():*after;
    const float share=b.time>a.time ? (t-a.time)/(b.time-a.time) : 0;
    const float release=voiceSeconds_>0 ? std::min(1.f,(voiceSeconds_-t)/.04f) : 1.f;
    speaker.speech={a.shape,b.shape,share,(1.f-2*fade)*release};
    return true;
}
} // namespace k1
