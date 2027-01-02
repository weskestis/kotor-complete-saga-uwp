// SPDX-License-Identifier: GPL-3.0-or-later
#include "Playback.hpp"
#include "profile.hpp"
#include "session.hpp"
#include "voice_level.hpp"
#include <Windows.h>
#include <xaudio2.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <stdexcept>

namespace k1 {
namespace {
void check(HRESULT h){if(FAILED(h))throw std::runtime_error("Xbox audio device unavailable");}
using media::Sound;
using Clip=std::shared_ptr<const Sound>;

// Each queued source buffer owns its samples until XAudio2 consumes it.
// An eviction can therefore never free a cue the mixer is still reading.
class CueCache {
    struct Entry {std::string key;Clip pcm;};
    std::list<Entry> recent;
    std::map<std::string,std::list<Entry>::iterator> byName;
    std::weak_ptr<const Resources> source;
    std::size_t bytes=0;
    static constexpr std::size_t limit=12*1024*1024;
    static std::size_t size(const Clip& pcm){return pcm->samples.capacity()*sizeof(std::int16_t);}
public:
    void clear(){
        byName.clear();recent.clear();source.reset();bytes=0;
    }
    Clip get(Session& session,const std::string& ref){
        if(source.lock()!=session.database){clear();source=session.database;}
        if(auto i=byName.find(ref);i!=byName.end()){
            recent.splice(recent.begin(),recent,i->second);
            return i->second->pcm;
        }
        auto raw=session.media->sound(*session.database,ref);
        if(raw.empty())return {};
        auto pcm=std::make_shared<const Sound>(media::decode_sound(std::move(raw)));
        const auto weight=size(pcm);
        if(weight>limit/4)return pcm;
        while(!recent.empty()&&(bytes+weight>limit||recent.size()>=256)){
            const auto& oldest=recent.back();
            byName.erase(oldest.key);bytes-=size(oldest.pcm);recent.pop_back();
        }
        recent.push_front({ref,pcm});bytes+=weight;
        byName.emplace(ref,recent.begin());
        return pcm;
    }
};

class Track {
    IXAudio2SourceVoice* voice=nullptr;
    std::deque<Clip> buffers;
    unsigned hz=0,nch=0;
public:
    Track()=default;
    Track(const Track&)=delete;
    Track& operator=(const Track&)=delete;
    ~Track(){clear();}
    void clear(){
        if(voice){voice->DestroyVoice();voice=nullptr;}
        buffers.clear();
    }
    void collect() {
        if(!voice)return;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
        while(buffers.size()>state.BuffersQueued)buffers.pop_front();
    }
    std::size_t queued() const{return buffers.size();}
    bool active() const {
        if(!voice)return false;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued>0;
    }
    double position() const {
        if(!voice||!hz)return -1;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state,0);
        return double(state.SamplesPlayed)/hz;
    }
    float level() const {
        if(buffers.empty() || !active())return 0;
        return voice_level(buffers.front()->samples,hz,nch,position());
    }
    void pitch(float factor){if(voice)voice->SetFrequencyRatio(std::clamp(factor,.05f,4.f));}
    void volume(float gain){if(voice)voice->SetVolume(gain);}
    void submit(IXAudio2* engine,Sound pcm,float gain,bool loop=false) {
        submit(engine,std::make_shared<const Sound>(std::move(pcm)),gain,loop);
    }
    void submit(IXAudio2* engine,Clip pcm,float gain,bool loop=false) {
        if(!engine||!pcm||!pcm->channels||pcm->samples.empty())return;
        collect();
        if(voice&&(hz!=pcm->rate||nch!=pcm->channels))clear();
        if(!voice){
            hz=pcm->rate;nch=pcm->channels;
            WAVEFORMATEX f{};
            f.wFormatTag=WAVE_FORMAT_PCM;f.nChannels=static_cast<WORD>(nch);
            f.nSamplesPerSec=hz;f.wBitsPerSample=16;
            f.nBlockAlign=static_cast<WORD>(2*nch);f.nAvgBytesPerSec=f.nSamplesPerSec*f.nBlockAlign;
            check(engine->CreateSourceVoice(&voice,&f,0,4.f));
            check(voice->SetVolume(gain));check(voice->Start());
        }
        if(buffers.size()>=XAUDIO2_MAX_QUEUED_BUFFERS)throw std::runtime_error("Audio queue full");
        buffers.push_back(std::move(pcm));
        const auto& sample=buffers.back()->samples;
        XAUDIO2_BUFFER b{};
        b.AudioBytes=static_cast<UINT32>(sample.size()*sizeof(std::int16_t));
        b.pAudioData=reinterpret_cast<const BYTE*>(sample.data());
        if(loop)b.LoopCount=XAUDIO2_LOOP_INFINITE;
        if(FAILED(voice->SubmitSourceBuffer(&b))){buffers.pop_back();throw std::runtime_error("Cannot queue audio");}
    }
};
// Refill on the game thread. The mixer owns the clock and Track keeps each
// chunk alive until playback has passed it. Queue the start of the next
// loop before the tail of the current one finishes.
class MusicTrack {
    Track voice;
    std::filesystem::path path;
    std::unique_ptr<media::MusicStream> stream;
    bool loop=false,started=false;
public:
    void clear(){
        voice.clear();stream.reset();path.clear();loop=started=false;
    }
    void volume(float gain){voice.volume(gain);}
    bool active() const{return stream||voice.active();}
    const std::filesystem::path& current() const{return path;}
    void play(IXAudio2* engine,const std::filesystem::path& file,float gain,bool repeat){
        try{
            if(file!=path||repeat!=loop){
                voice.clear();stream.reset();path=file;loop=repeat;started=false;
                if(!path.empty())stream=std::make_unique<media::MusicStream>(path);
            }
            voice.collect();
            voice.volume(gain);
            for(unsigned i=0;stream&&voice.queued()<6&&i<6;++i){
                Sound chunk;
                if(!stream->next(chunk)){
                    stream.reset();
                    if(!started)throw std::runtime_error("Empty PC music");
                    if(!loop)break;
                    stream=std::make_unique<media::MusicStream>(path);
                    started=false;
                    if(!stream->next(chunk))throw std::runtime_error("Empty PC music loop");
                }
                voice.submit(engine,std::move(chunk),gain);
                started=true;
            }
        }catch(...){
            // Keep the selection so that a damaged cue does not cause a
            // fresh open, error and retry on every frame.
            stream.reset();voice.clear();throw;
        }
    }
};
}
struct Playback::Impl {
    Microsoft::WRL::ComPtr<IXAudio2> engine;
    IXAudio2MasteringVoice* master=nullptr;
    MusicTrack track,ambient;
    Track voice,movie_audio;
    std::array<Track,10> fx;
    CueCache cues;
    std::size_t next_fx=0;
    std::map<Id,std::unique_ptr<Track>> loops;
    bool battle_override=false,background=true,environment=true,dialogCue=false;
    bool credits=false,carry_score=false;
    float volume=1,music_gain=1,effects_gain=1,speech_gain=1,video_gain=1,ambient_scale=1;
    std::string warning,area;
    std::unique_ptr<media::Movie> film;
    media::Picture image;
    // Monotonic across clips, even if two first frames share a timestamp.
    std::uint64_t imageRevision=0;
    std::deque<media::Picture> waiting;
    using Clock=std::chrono::steady_clock;
    Clock::time_point last{};
    double time=0, speech=0, silent_speech=-1;
    std::string spoken_ref;
    bool eof=false,paused=false,silent_movie=false;
    std::uint64_t line=0;
    Impl(){open_device();}
    void open_device(){
        if(FAILED(XAudio2Create(engine.GetAddressOf(),0,XAUDIO2_DEFAULT_PROCESSOR))||
           FAILED(engine->CreateMasteringVoice(&master))) {
            master=nullptr;engine.Reset();warning="No Xbox audio device";
        }
    }
    void close_device(){
        // Source voices must release their sends before the mastering voice.
        movie_audio.clear();voice.clear();track.clear();ambient.clear();loops.clear();
        for(auto& f:fx)f.clear();
        if(master){master->DestroyVoice();master=nullptr;}
        engine.Reset();
    }
    void resume(){
        if(!engine){open_device();return;}
        if(!FAILED(engine->StartEngine()))return;
        // A failed mixer can leave buffers queued forever. Keep the decoder
        // and presentation clocks, finishing the current film and line
        // silently even if the device comes back on the next resume.
        if(film){time=std::max(time,movie_audio.position());silent_movie=true;}
        if(speech>0&&voice.position()>=0)
            silent_speech=voice.active()?voice.position():speech;
        close_device();
        warning="Xbox audio unavailable after resume";
    }
    ~Impl(){
        close_device();
    }
    void end_movie() {
        movie_audio.clear();film.reset();time=0;eof=false;image={};waiting.clear();
        track.volume(.35f*music_gain*volume);ambient.volume(environment?.36f*effects_gain*ambient_scale:0.f);
    }
    void stop() {
        end_movie();voice.clear();track.clear();ambient.clear();for(auto& f:fx)f.clear();
        cues.clear();
        area.clear();line=0;speech=0;silent_speech=-1;spoken_ref.clear();credits=carry_score=false;
        loops.clear();battle_override=false;dialogCue=false;background=environment=true;volume=1;
    }
    bool advance(const std::filesystem::path& name,float dt){
        if(!film){
            loops.clear();
            film=std::make_unique<media::Movie>(name);silent_movie=!engine;
            voice.clear();speech=0;silent_speech=-1;spoken_ref.clear();
            track.volume(0);ambient.volume(0);
            for(auto& f:fx)f.clear();
        }else{
            // The game loop caps dt for simulation stability. The mixer
            // continues to consume PCM at the device rate during long frames.
            const auto played=movie_audio.position();
            const auto elapsed=std::chrono::duration<double>(Clock::now()-last).count();
            if(played>=0 && (!eof||movie_audio.active()))time=std::max(time,played);
            else time=std::max(played,time+std::min(1.,std::max(double(dt),elapsed)));
        }
        last=Clock::now();
        movie_audio.collect();
        auto present=[&](){
            while(!waiting.empty()&&waiting.front().at<=time){
                image=std::move(waiting.front());waiting.pop_front();++imageRevision;
            }
        };
        // Bink pictures depend on earlier frames. Decode all of them but
        // retain only the most recent elapsed picture and a short lookahead.
        present();
        unsigned decoded=0;
        while(!eof&&(waiting.empty()||waiting.back().at<time+.15)&&waiting.size()<12&&decoded++<60) {
            media::Picture frame;
            eof=!film->next(frame,[&](Sound chunk){
                if(!silent_movie)movie_audio.submit(engine.Get(),std::move(chunk),.9f*video_gain);
            });
            if(!eof){
                if(frame.at<=time){image=std::move(frame);++imageRevision;}
                else waiting.push_back(std::move(frame));
            }
        }
        time=std::max(time,movie_audio.position());
        present();
        return eof&&waiting.empty()&&time>=film->duration()&&!movie_audio.active();
    }
    void music(Session& session) {
        if(!engine)return;
        auto& m=session.game->module;
        if(area!=session.game->code){
            area=session.game->code;line=0;ambient.clear();loops.clear();
        }
        bool battle=false;
        for(auto id:session.game->story.party)if(auto e=session.game->get(id);e&&e->target)battle=true;
        auto path=session.mini.active()&&!session.mini.view().music.empty()
                  ?session.media->music(session.mini.view().music)
                  :session.media->music((battle_override||battle)&&m.music_battle?m.music_battle:m.music_day);
        if(!battle_override&&!battle&&!background)path.clear();
        // Stunt DLGs carry a complete, non-looping cutscene track under
        // AmbientTrack. It spans the entire dialogue, including replies.
        const auto& talk=session.game->talk;
        bool oneShot=false;
        if(credits){
            // A continuous finale score covers both the scene and credits.
            // A queued ending film instead supplies its own audio, followed
            // by the dedicated credits track.
            path=carry_score?track.current():session.media->music("credits");
            oneShot=true;
        }else if(talk.cursor.active && !talk.data.ambient.empty()) {
            auto scene=session.media->music(talk.data.ambient);
            if(!scene.empty()){path=std::move(scene);oneShot=true;}
        }
        dialogCue=oneShot;
        track.play(engine.Get(),path,music_gain*volume*(voice.active()?.19f:.35f),!oneShot);
        ambient_scale=float(m.ambient_day_volume)/127.f;
        auto bed=credits||!m.ambient_day_volume?std::filesystem::path{}:session.media->music(m.ambient_day,true);
        ambient.play(engine.Get(),bed,environment?.36f*effects_gain*ambient_scale:0.f,true);
    }
    void environmental(Session& session){
        if(!engine)return;
        auto& g=*session.game;
        auto pc=g.get(g.leader);if(!pc)return;
        for(auto& [id,e]:g.entities){
            if(e.kind!=ObjectKind::Sound||!e.looping||e.sounds.empty())continue;
            float gain=.56f*effects_gain*(float(e.volume)/127.f);
            if(e.positional){
                auto range=std::hypot(e.pose.x-pc->pose.x,e.pose.y-pc->pose.y);
                float farthest=e.far_distance>e.near_distance?e.far_distance:20;
                gain*=std::clamp((farthest-range)/std::max(.01f,farthest-e.near_distance),0.f,1.f);
            }
            if(!e.active||e.removed||gain<=.005f){loops.erase(id);continue;}
            if(!loops.count(id)&&loops.size()<24){
                auto sound=std::make_unique<Track>();
                sound->submit(engine.Get(),cues.get(session,e.sounds.front()),gain,true);
                loops.emplace(id,std::move(sound));
            }
            if(auto it=loops.find(id);it!=loops.end()){
                it->second->volume(gain);
                if(g.sound_variance.count(id))it->second->pitch(g.sound_variance.at(id));
            }
        }
    }
    void say(Session& session,float dt){
        auto& d=session.game->talk;
        if(line==d.revision){
            if(silent_speech>=0)silent_speech=std::min(speech,silent_speech+dt);
            return;
        }
        line=d.revision;speech=0;silent_speech=-1;spoken_ref.clear();voice.clear();
        if(!d.cursor.active||!engine)return;
        const auto& e=d.line();
        auto tlk=e.text_ref==0xffffffffu?std::string{}:session.database->sound(e.text_ref);
        for(auto& ref:{e.sound,e.voice,tlk}){
            if(ref.empty())continue;
            auto path=session.media->speech(ref);
            if(path.empty())continue;
            auto pcm=media::decode_sound(path);
            const auto duration=pcm.seconds();
            voice.submit(engine.Get(),std::move(pcm),speech_gain);
            speech=duration;spoken_ref=ref;return;
        }
        if(!d.voice.empty()){
            auto data=session.media->sound(*session.database,d.voice);
            if(!data.empty()){
                // DLG sound also carries incidental cues such as footsteps
                // and console noises. They hold the line but never drive lips.
                auto pcm=media::decode_sound(std::move(data));
                const auto duration=pcm.seconds();
                voice.submit(engine.Get(),std::move(pcm),speech_gain);
                speech=duration;
            }
        }
    }
};
Playback::Playback():p(std::make_unique<Impl>()){}
Playback::~Playback()=default;
bool Playback::command(const ncs::Call& c){
    if(c.name=="StartCreditSequence"){
        p->credits=true;p->carry_score=p->dialogCue&&p->track.active();
        return false; // The UI still has to start the roll.
    }
    if(c.name=="SetMusicVolume")p->volume=std::clamp(c.args.at(0).f,0.f,1.f);
    else if(c.name=="MusicBackgroundPlay")p->background=true;
    else if(c.name=="MusicBackgroundStop")p->background=false;
    else if(c.name=="MusicBattlePlay")p->battle_override=true;
    else if(c.name=="MusicBattleStop")p->battle_override=false;
    else if(c.name=="AmbientSoundPlay")p->environment=true;
    else if(c.name=="AmbientSoundStop")p->environment=false;
    else if(c.name=="SoundObjectStop"||c.name=="SoundObjectFadeAndStop")p->loops.erase(c.args.at(0).object);
    else return false;
    return true;
}
void Playback::stop(){p->stop();}
void Playback::settings(const Profile& f){
    p->music_gain=f.scale(Profile::Music);p->effects_gain=f.scale(Profile::Effects);
    p->speech_gain=f.scale(Profile::Speech);p->video_gain=f.scale(Profile::Video);
    p->voice.volume(p->speech_gain);
    p->track.volume(p->music_gain*p->volume*.35f);
}
void Playback::title(Session& s){
    if(!s.media||!p->engine||p->paused||p->film)return;
    auto path=s.media->music("mus_theme_sith");
    if(path.empty())return;
    try{p->track.play(p->engine.Get(),path,.35f*p->music_gain,true);}
    catch(const std::exception& e){p->warning=e.what();}
}
bool Playback::replay(Session& s,const std::string& ref,float dt,bool skip){
    if(p->paused)return true;
    try{
        if(!skip&&s.media&&!p->advance(s.media->movie(ref),dt))return true;
    }catch(const std::exception& e){p->warning=ref+" - "+e.what();}
    p->end_movie();return false;
}
void Playback::pause(bool pause){
    if(p->paused==pause)return;
    p->paused=pause;
    p->last=Impl::Clock::now();
    if(pause){if(p->engine)p->engine->StopEngine();}
    else p->resume();
}
bool Playback::speaking()const{return p->voice.active()||(p->silent_speech>=0&&p->silent_speech<p->speech);}
double Playback::speech_length()const{return p->speech;}
const std::string& Playback::speech_ref()const{return p->spoken_ref;}
float Playback::speech_level()const{return p->spoken_ref.empty()?0.f:p->voice.level();}
float Playback::speech_time(float fallback)const{
    const auto position=p->silent_speech>=0?p->silent_speech:p->voice.position();
    if(position<0 || p->speech<=0)return fallback;
    if(!speaking())return std::max(fallback,float(p->speech)+.5f);
    return static_cast<float>(position);
}
const media::Picture* Playback::picture()const{return p->image.bgra.empty()?nullptr:&p->image;}
std::uint64_t Playback::picture_revision()const{return p->imageRevision;}
const std::string& Playback::warning()const{return p->warning;}
void Playback::cue(Session& s,const std::string& ref){
    if(!s.media||!p->engine||ref.empty())return;
    try {
        auto clip=p->cues.get(s,ref);
        if(!clip)return;
        auto& sound=p->fx[p->next_fx++%p->fx.size()];
        if(sound.active())sound.clear();
        sound.submit(p->engine.Get(),std::move(clip),.72f*p->effects_gain);
        sound.volume(.72f*p->effects_gain);
    }catch(const std::exception& e){p->warning=e.what();}
}
void Playback::tick(Session& s,float dt,bool skip){
    if(p->paused||!s.game||!s.media)return;
    auto& list=s.game->movies;
    if(!list.empty()) {
        // A script may defer StartCreditSequence until the first game tick
        // after this film. Its pre-film dialogue cue has already ended.
        p->dialogCue=p->carry_score=false;
        try {
            if(!skip&&!p->advance(s.media->movie(list.front()),dt))return;
        }catch(const std::exception& e){p->warning=list.front()+" - "+e.what();}
        p->end_movie();list.pop_front();return;
    }
    try{p->music(s);}catch(const std::exception& e){p->warning=e.what();}
    try{p->say(s,dt);}catch(const std::exception& e){p->warning=e.what();}
    try{p->environmental(s);}catch(const std::exception& e){p->warning=e.what();}
    p->track.volume(p->music_gain*p->volume*(p->voice.active()?.19f:.35f));
    for(auto& sound:p->fx)sound.collect();
    while(!s.game->sound_queue.empty()){
        cue(s,s.game->sound_queue.front());s.game->sound_queue.pop_front();
    }
}
}
