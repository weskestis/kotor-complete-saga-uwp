// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryAudio.hpp"
#include <windows.h>
#include <xaudio2.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <map>
#include <utility>
#pragma comment(lib,"xaudio2.lib")

namespace kotor::xbox {
namespace {
using Byte = std::uint8_t;
using U32 = std::uint32_t;
using Bytes = std::vector<Byte>;
using Clock = std::chrono::steady_clock;
constexpr std::size_t maxBank = 192u*1024*1024;
U32 word(const Byte* p) {
    return U32(p[0]) | (U32(p[1])<<8) | (U32(p[2])<<16) | (U32(p[3])<<24);
}
std::string lower(std::string name) {
    for(char& ch:name)if(ch>='A' && ch<='Z')ch=char(ch-'A'+'a');
    return name;
}
// Adler-32 catches incomplete/corrupt copies, including loose USB files.
// Limit each chunk so neither accumulator can overflow before reduction.
U32 checksum(const Byte* p,std::size_t n) {
    U32 a=1,b=0;
    while(n) {
        auto count=(std::min<std::size_t>)(n,5552);
        n-=count;
        while(count--) {a+=*p++;b+=a;}
        a%=65521;
        b%=65521;
    }
    return (b<<16)|a;
}
struct Clip {
    U32 hz,channels,bytes;
    const Byte* data;
};
using Clips=std::map<std::string,Clip>;

// K1A1: magic, count, payload bytes, checksum from offset 16. Each
// directory row is [name:16, sample rate, channel count, byte length].
// Signed 16-bit little-endian PCM follows the directory in row order.
bool indexClips(const Bytes& bank,Clips& clips) {
    if(bank.size()<16 || bank.size()>maxBank || std::memcmp(bank.data(),"K1A1",4))return false;
    const auto count=word(bank.data()+4);
    if(!count || count>4096)return false;
    std::size_t pos=16+28*count;
    if(pos>bank.size() || word(bank.data()+8)!=bank.size()-pos)return false;
    for(U32 i=0;i<count;++i) {
        const auto* row=bank.data()+16+28*i;
        std::string name;
        for(int j=0;j<16;++j) {
            const auto c=row[j];
            if(!c)break;
            if((c<'a'||c>'z') && (c<'0'||c>'9') && c!='_')return false;
            name+=static_cast<char>(c);
        }
        Clip clip{word(row+16),word(row+20),word(row+24),bank.data()+pos};
        if(name.empty() || clip.hz<8000 || clip.hz>48000 ||
           (clip.channels!=1 && clip.channels!=2) || !clip.bytes ||
           clip.bytes%(2*clip.channels) || clip.bytes>bank.size()-pos ||
           !clips.emplace(name,clip).second)return false;
        pos+=clip.bytes;
    }
    return pos==bank.size();
}

// One source per active cue. Destruction synchronizes with the mixer so
// the backing bank may be released once all sources have been destroyed.
struct Source {
    IXAudio2SourceVoice* voice{};
    U32 rate{},channels{};
    Source()=default;
    Source(const Source&)=delete;
    Source& operator=(const Source&)=delete;
    ~Source() { clear(); }
    void clear() noexcept {
        if(voice)voice->DestroyVoice();
        voice=nullptr;
    }
    bool playing() const noexcept {
        if(!voice)return false;
        XAUDIO2_VOICE_STATE state{};
        voice->GetState(&state,XAUDIO2_VOICE_NOSAMPLESPLAYED);
        return state.BuffersQueued!=0;
    }
    void gain(float volume) noexcept {
        if(voice)voice->SetVolume(volume);
    }
    void play(IXAudio2* engine,const Clip& clip,float volume,bool loop) noexcept {
        // Keep finished, format-compatible sources for repeated actions.
        // A skipped dialogue line must stop immediately, even mid-buffer.
        if(voice && (rate!=clip.hz || channels!=clip.channels || playing()))clear();
        const bool needsStart=!voice;
        if(needsStart) {
            rate=clip.hz;
            channels=clip.channels;
            WAVEFORMATEX fmt{};
            fmt.wFormatTag=WAVE_FORMAT_PCM;
            fmt.nChannels=static_cast<WORD>(channels);
            fmt.nSamplesPerSec=rate;
            fmt.wBitsPerSample=16;
            fmt.nBlockAlign=static_cast<WORD>(2*channels);
            fmt.nAvgBytesPerSec=fmt.nBlockAlign*rate;
            if(FAILED(engine->CreateSourceVoice(&voice,&fmt)))return;
        }
        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes=clip.bytes;
        buffer.pAudioData=clip.data;
        buffer.Flags=XAUDIO2_END_OF_STREAM;
        if(loop)buffer.LoopCount=XAUDIO2_LOOP_INFINITE;
        gain(volume);
        if(FAILED(voice->SubmitSourceBuffer(&buffer)) || (needsStart && FAILED(voice->Start())))clear();
    }
};
}

StoryAudio::Bank StoryAudio::load(const saga::GameFiles& files) noexcept {
    try {
        for(const auto& file:files.files) {
            const auto name=lower(file.path.generic_u8string());
            if(name!="data/endar.k1a" && name!="endar.k1a")continue;
            auto stream=file.open();
            if(!stream || !stream->seekg(0,std::ios::end))return {};
            const std::streamoff size=stream->tellg();
            if(size<16 || size>static_cast<std::streamoff>(maxBank))return {};
            auto bytes=std::make_shared<Bytes>(static_cast<std::size_t>(size));
            if(!stream->seekg(0,std::ios::beg).read(reinterpret_cast<char*>(bytes->data()),size))return {};
            if(std::memcmp(bytes->data(),"K1A1",4) ||
               checksum(bytes->data()+16,bytes->size()-16)!=word(bytes->data()+12))return {};
            return bytes;
        }
    } catch(...) {} // Optional audio must never prevent the room from loading.
    return {};
}

struct StoryAudio::Impl final : IXAudio2EngineCallback {
    Bank bank;
    Clips clips;
    IXAudio2* engine{};
    IXAudio2MasteringVoice* master{};
    Source ambient,explore,battle,speech;
    std::array<Source,6> effects;
    std::size_t nextEffect{};
    std::string current;
    Clock::time_point tick=Clock::now();
    float mix{},duck{};
    bool paused{},registered{};
    int location=-1;
    std::atomic<bool> failed{false};

    void STDMETHODCALLTYPE OnProcessingPassStart() noexcept override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() noexcept override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT) noexcept override {failed.store(true);}

    bool open(Bank input) {
        bank=std::move(input);
        if(!bank || !indexClips(*bank,clips))return false;
        if(FAILED(XAudio2Create(&engine)))return false;
        if(FAILED(engine->RegisterForCallbacks(this)))return false;
        registered=true;
        return SUCCEEDED(engine->CreateMasteringVoice(&master));
    }
    ~Impl() {
        if(!engine)return;
        if(registered)engine->UnregisterForCallbacks(this);
        engine->StopEngine();
        speech.clear();
        ambient.clear();
        explore.clear();
        battle.clear();
        for(auto& effect:effects)effect.clear();
        if(master)master->DestroyVoice();
        engine->Release();
    }
    void cue(Source& source,const std::string& name,float volume,bool loop=false) {
        const auto clip=clips.find(name);
        if(clip==clips.end())source.clear();
        else source.play(engine,clip->second,volume,loop);
    }
    void frame(const std::string& voiceRef,bool combat,bool taris) {
        if(paused)return;
        const int zone=taris?1:0;
        if(zone!=location) {
            location=zone;
            for(auto& effect:effects)effect.clear();
            current.clear();
            speech.clear();
            battle.clear();
            cue(ambient,taris?"tar_ambient":"ambient",0,true);
            cue(explore,taris?"tar_explore":"explore",0,true);
            mix=duck=0;
        }
        if(voiceRef!=current) {
            current=voiceRef;
            cue(speech,lower(current),.82f);
        }

        // Smooth music changes independently of display refresh and lower
        // both loops while a voice clip is actually speaking.
        const auto now=Clock::now();
        const float dt=(std::min)(.1f,std::chrono::duration<float>(now-tick).count());
        tick=now;
        const bool speaking=speech.playing();
        const float speed=speaking?17.f:3.f;
        duck+=((speaking?1.f:0.f)-duck)*(1.f-std::exp(-speed*dt));
        mix+=((combat?1.f:0.f)-mix)*(1.f-std::exp(-4.f*dt));
        if(combat && !battle.voice)cue(battle,taris?"tar_battle":"battle",0,true);
        if(!combat && mix<.001f)battle.clear();
        const float bed=1.f-.55f*duck;
        ambient.gain((taris?.085f:.12f)*bed);
        explore.gain(.29f*(1.f-mix)*bed);
        battle.gain(.20f*mix*bed);
    }
};

StoryAudio::StoryAudio() noexcept=default;
StoryAudio::~StoryAudio()=default;
bool StoryAudio::start(Bank bank) noexcept {
    stop();
    if(!bank)return false;
    try {
        auto audio=std::make_unique<Impl>();
        if(!audio->open(std::move(bank)))return false;
        impl_=std::move(audio);
        return true;
    } catch(...) {return false;}
}
void StoryAudio::update(const std::string& voiceRef,bool combat,bool taris) noexcept {
    if(!impl_ || impl_->paused)return;
    try {
        // Device loss is reported on the audio thread. Recreate on the game
        // thread, keeping the bank alive across teardown and reinitialization.
        if(impl_->failed.load() && !start(impl_->bank))return;
        impl_->frame(voiceRef,combat,taris);
    } catch(...) {stop();}
}
void StoryAudio::effect(const std::string& cue) noexcept {
    if(!impl_ || impl_->paused || cue.empty())return;
    try {
        auto& fx=impl_->effects;
        auto& source=fx[impl_->nextEffect++%fx.size()];
        const float volume=cue=="attack" || cue=="enemy" || cue=="hit"?.30f:
                           cue=="droid" || cue=="saber"?.36f:
                           cue=="melee" || cue=="quest" || cue=="equip"?.68f:.48f;
        impl_->cue(source,cue,volume);
    } catch(...) {}
}
void StoryAudio::pause(bool paused) noexcept {
    if(!impl_ || impl_->paused==paused)return;
    impl_->paused=paused;
    if(paused)impl_->engine->StopEngine();
    else {
        impl_->tick=Clock::now();
        if(FAILED(impl_->engine->StartEngine()))impl_->failed.store(true);
    }
}
void StoryAudio::stop() noexcept {impl_.reset();}
}
