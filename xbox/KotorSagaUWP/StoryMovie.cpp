// SPDX-License-Identifier: GPL-3.0-or-later
#include "StoryMovie.hpp"
#include "../../src/GameFiles.hpp"
#include <windows.h>
#include <d2d1_1.h>
#include <wincodec.h>
#include <xaudio2.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <vector>

namespace kotor::xbox {
namespace {
using Microsoft::WRL::ComPtr;
using Bytes=std::vector<BYTE>;
using Clock=std::chrono::steady_clock;
using U32=std::uint32_t;
using U64=std::uint64_t;
constexpr std::array<const char*,3> movieNames{"01a","01c","01f"};
constexpr std::size_t MiB=1024*1024;

U32 readU32(const BYTE* p) {
    return U32(p[0])|(U32(p[1])<<8)|(U32(p[2])<<16)|(U32(p[3])<<24);
}

// Large ZIP entries are seekable and therefore not CRC-checked when opened.
// Verify the entire clip on the worker before passing bytes to the codecs.
U32 crc32(const BYTE* bytes,std::size_t size) {
    static const auto table=[] {
        std::array<U32,256> result{};
        for(U32 i=0;i<256;++i) {
            auto v=i;
            for(int j=0;j<8;++j)v=(v>>1)^((v&1u)?0xedb88320u:0u);
            result[i]=v;
        }
        return result;
    }();
    U32 crc=0xffffffffu;
    for(std::size_t i=0;i<size;++i)crc=table[(crc^bytes[i])&255u]^(crc>>8);
    return crc^0xffffffffu;
}

// KMV1 is little-endian. After the fixed header come the JPEG lengths,
// interleaved stereo PCM16, all JPEG frames and a CRC32 of the preceding bytes.
struct Clip {
    Bytes bytes;
    std::vector<U32> offsets;  // includes one-past-end sentinel
    U32 width{},height{},fpsNum{},fpsDen{},rate{},samples{},audioOffset{};

    bool read(const saga::GameFile& file,std::size_t remaining) {
        auto stream=file.open();
        if(!stream || !stream->seekg(0,std::ios::end))return false;
        const std::streamoff size=stream->tellg();
        if(size<40 || U64(size)>(std::min)(96*MiB,remaining))return false;
        bytes.resize(static_cast<std::size_t>(size));
        if(!stream->seekg(0).read(reinterpret_cast<char*>(bytes.data()),size))return false;
        const auto* p=bytes.data();
        const auto end=static_cast<U32>(bytes.size()-4);
        if(std::memcmp(p,"KMV1",4)!=0 || crc32(p,end)!=readU32(p+end))return false;
        width=readU32(p+4); height=readU32(p+8);
        fpsNum=readU32(p+12); fpsDen=readU32(p+16);
        const U32 count=readU32(p+20);
        rate=readU32(p+24); samples=readU32(p+28);
        if(!width || !height || width>1920 || height>1080 ||
           !fpsDen || fpsDen>100000 || fpsNum<10*fpsDen || fpsNum>60*fpsDen ||
           !count || count>18000 || rate<8000 || rate>48000 ||
           !samples || samples>300*rate)return false;
        // Header, table and stereo sample count must agree down to one sample.
        const U64 expected=(U64(count)*rate*fpsDen+fpsNum/2u)/fpsNum;
        if(expected+1<samples || U64(samples)+1<expected)return false;
        audioOffset=32+4*count;
        U32 cursor=audioOffset+4*samples;
        if(cursor>=end)return false;
        offsets.reserve(count+1u);
        for(U32 i=0;i<count;++i) {
            const auto length=readU32(p+32+4*i);
            if(length<4 || length>4*MiB || length>end-cursor ||
               p[cursor]!=0xff || p[cursor+1]!=0xd8 ||
               p[cursor+length-2]!=0xff || p[cursor+length-1]!=0xd9)return false;
            offsets.push_back(cursor);
            cursor+=length;
        }
        offsets.push_back(cursor);
        return cursor==end;
    }
};

// A separate source voice lets the game mix pause independently. The clip owns
// the PCM until DestroyVoice returns, including when the user skips mid-frame.
struct MovieSound {
    ComPtr<IXAudio2> engine;
    IXAudio2MasteringVoice* master{};
    IXAudio2SourceVoice* voice{};

    ~MovieSound() { reset(); }
    void reset() noexcept {
        if(voice) { voice->DestroyVoice(); voice=nullptr; }
        if(master) { master->DestroyVoice(); master=nullptr; }
        engine.Reset();
    }
    void start(const Clip& clip) noexcept {
        WAVEFORMATEX format{};
        format.wFormatTag=WAVE_FORMAT_PCM;
        format.nChannels=2;
        format.nSamplesPerSec=clip.rate;
        format.wBitsPerSample=16;
        format.nBlockAlign=4;
        format.nAvgBytesPerSec=clip.rate*4;
        XAUDIO2_BUFFER buffer{};
        buffer.Flags=XAUDIO2_END_OF_STREAM;
        buffer.AudioBytes=clip.samples*4;
        buffer.pAudioData=clip.bytes.data()+clip.audioOffset;
        if(FAILED(XAudio2Create(engine.GetAddressOf())) ||
           FAILED(engine->CreateMasteringVoice(&master)) ||
           FAILED(engine->CreateSourceVoice(&voice,&format)) ||
           FAILED(voice->SubmitSourceBuffer(&buffer)) ||
           FAILED(voice->Start()))reset(); // no connected audio endpoint
    }
};
}

struct StoryMovie::Impl {
    std::array<Clip,movieNames.size()> clips;
    Clip* active{};
    MovieSound sound;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID2D1Bitmap1> bitmap;
    Bytes pixels;
    std::size_t frame{};
    Clock::time_point startTime{},pauseTime{};
    bool paused{},visionAfterEscape{};

    bool beginClip(std::size_t index) noexcept {
        auto& clip=clips[index];
        if(clip.bytes.empty() ||
           FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                  IID_PPV_ARGS(wic.GetAddressOf()))))return false;
        active=&clip;
        sound.start(clip);
        startTime=Clock::now();
        return true;
    }

    bool decode(ID2D1DeviceContext* context,std::size_t index) {
        auto& clip=*active;
        const U32 begin=clip.offsets[index];
        const U32 size=clip.offsets[index+1]-begin;
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapDecoder> decoder;
        ComPtr<IWICBitmapFrameDecode> image;
        ComPtr<IWICBitmapSource> converted;
        UINT width{},height{};
        if(FAILED(wic->CreateStream(&stream)) ||
           FAILED(stream->InitializeFromMemory(clip.bytes.data()+begin,size)) ||
           FAILED(wic->CreateDecoder(GUID_ContainerFormatJpeg,&GUID_VendorMicrosoft,&decoder)) ||
           FAILED(decoder->Initialize(stream.Get(),WICDecodeMetadataCacheOnDemand)) ||
           FAILED(decoder->GetFrame(0,&image)) ||
           FAILED(image->GetSize(&width,&height)) ||
           width!=clip.width || height!=clip.height ||
           FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppBGRA,image.Get(),&converted)))return false;
        const UINT stride=4*width;
        if(!bitmap) {
            const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96.f,96.f);
            if(FAILED(context->CreateBitmap(D2D1::SizeU(width,height),nullptr,0,&props,
                bitmap.GetAddressOf())))return false;
            pixels.resize(stride*height);
        }
        if(FAILED(converted->CopyPixels(nullptr,stride,stride*height,pixels.data())) ||
           FAILED(bitmap->CopyFromMemory(nullptr,pixels.data(),stride)))return false;
        frame=index;
        return true;
    }
    bool present(ID2D1DeviceContext* context) {
        const auto& clip=*active;
        const double elapsed=std::chrono::duration<double>(
            (paused?pauseTime:Clock::now())-startTime).count();
        U64 played=static_cast<U64>((std::max)(0.,elapsed)*clip.rate);
        if(sound.voice) {
            XAUDIO2_VOICE_STATE state{};
            sound.voice->GetState(&state);
            if(!state.BuffersQueued)return false;
            // Follow the rendered audio rather than accumulating frame times.
            // If the device disappears, the source clock may stall indefinitely.
            if(played>state.SamplesPlayed+clip.rate/2u)sound.reset();
            else played=state.SamplesPlayed;
        }
        if(played>=clip.samples)return false;
        const auto index=static_cast<std::size_t>(played*clip.fpsNum/(U64(clip.rate)*clip.fpsDen));
        if(index>=clip.offsets.size()-1)return false;
        if((!bitmap || frame!=index) && !decode(context,index))return false;
        const auto viewport=context->GetSize();
        const float scale=(std::min)(viewport.width/float(clip.width),viewport.height/float(clip.height));
        const float dx=(viewport.width-float(clip.width)*scale)*0.5f;
        const float dy=(viewport.height-float(clip.height)*scale)*0.5f;
        const auto rect=D2D1::RectF(dx,dy,viewport.width-dx,viewport.height-dy);
        context->Clear(D2D1::ColorF(0.f,0.f,0.f,1.f));
        context->DrawBitmap(bitmap.Get(),&rect,1.f,D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC,
                            nullptr,nullptr);
        return true;
    }
};

StoryMovie::StoryMovie():impl_(std::make_unique<Impl>()) {}
StoryMovie::~StoryMovie()=default;

bool StoryMovie::load(const saga::GameFiles& files) noexcept {
    stop();
    auto& clips=impl_->clips;
    for(auto& clip:clips)clip=Clip{};
    std::size_t remaining=128*MiB;
    bool found=false;
    for(const auto& file:files.files) {
        if(!file.open)continue;
        try {
            auto name=file.path.filename().u8string();
            for(auto& c:name)if(c>='A' && c<='Z')c=char(c-'A'+'a');
            for(std::size_t i=0;i<clips.size();++i) {
                if(!clips[i].bytes.empty() || name!=std::string(movieNames[i])+".kmv")continue;
                Clip clip;
                if(clip.read(file,remaining)) {
                    remaining-=clip.bytes.size();
                    clips[i]=std::move(clip);
                    found=true;
                }
                break;
            }
        } catch(...) { /* Optional movie, keep the rest of the campaign playable. */ }
    }
    return found;
}
bool StoryMovie::start(const std::string& name) noexcept {
    stop();
    if(name=="intro")return impl_->beginClip(0);
    if(name=="escape") {
        // The pod lands before the vision. Only natural completion advances
        // to the second clip so one press of Skip cancels the whole sequence.
        if(!impl_->beginClip(1))return false;
        impl_->visionAfterEscape=true;
        return true;
    }
    for(std::size_t i=0;i<movieNames.size();++i)
        if(name==movieNames[i])return impl_->beginClip(i);
    return false;
}
bool StoryMovie::playing() const noexcept { return impl_->active!=nullptr; }
void StoryMovie::pause(bool paused) noexcept {
    if(!playing() || impl_->paused==paused)return;
    auto& sound=impl_->sound;
    if(paused) {
        impl_->pauseTime=Clock::now();
        if(sound.voice && FAILED(sound.voice->Stop()))sound.reset();
    } else {
        impl_->startTime+=Clock::now()-impl_->pauseTime;
        if(sound.voice && FAILED(sound.voice->Start()))sound.reset();
    }
    impl_->paused=paused;
}
void StoryMovie::stop() noexcept {
    impl_->sound.reset();
    impl_->bitmap.Reset();
    impl_->wic.Reset();
    impl_->active=nullptr;
    impl_->paused=false;
    impl_->visionAfterEscape=false;
}
void StoryMovie::draw(ID2D1DeviceContext* context) noexcept {
    if(!playing())return;
    try {
        if(context && impl_->present(context))return;
        if(context && impl_->visionAfterEscape) {
            stop();
            if(impl_->beginClip(2) && impl_->present(context))return;
        }
    } catch(...) {}
    stop();
}
}
