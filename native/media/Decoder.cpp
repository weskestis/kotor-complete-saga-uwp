// SPDX-License-Identifier: GPL-3.0-or-later
// Offline demux and decode. The application supplies the file handle. There
// are no FFmpeg filesystem protocols, networking, shell calls or desktop DLLs.
#include "Decoder.hpp"
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/samplefmt.h>
}
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>

namespace k1::media {
namespace {
void need(bool b,const char* error){if(!b)throw std::runtime_error(error);}
void avcheck(int error,const char* what) {
    if(error<0) {
        char reason[128]={};
        av_strerror(error,reason,sizeof(reason));
        throw std::runtime_error(std::string(what)+": "+reason);
    }
}
struct Reader {
    std::ifstream movie;
    Data memory;
    std::int64_t pos=0,length=0,base=0;
    static int read(void* cookie,std::uint8_t* dest,int bytes) {
        auto& r=*static_cast<Reader*>(cookie);
        const auto n=static_cast<int>(std::min<std::int64_t>(bytes,r.length-r.pos));
        if(n<=0)return AVERROR_EOF;
        if(!r.memory.empty())std::memcpy(dest,r.memory.data()+r.base+r.pos,n);
        else if(!r.movie.read(reinterpret_cast<char*>(dest),n))return AVERROR(EIO);
        r.pos+=n;return n;
    }
    static std::int64_t seek(void* cookie,std::int64_t offset,int mode) {
        auto& r=*static_cast<Reader*>(cookie);
        mode&=~AVSEEK_FORCE;
        if(mode==AVSEEK_SIZE)return r.length;
        auto start=mode==SEEK_CUR?r.pos:mode==SEEK_END?r.length:0;
        if(offset < -start||offset>r.length-start)return AVERROR(EINVAL);
        if(r.memory.empty()){
            r.movie.clear();r.movie.seekg(r.base+start+offset);
            if(!r.movie)return AVERROR(EIO);
        }
        return r.pos=start+offset;
    }
};
struct Source {
    Reader input;
    AVIOContext* io=nullptr;
    AVFormatContext* fmt=nullptr;
    AVCodecContext *video=nullptr,*audio=nullptr;
    int vi=-1,ai=-1;
    AVPacket* pkt=av_packet_alloc();
    AVFrame* frame=av_frame_alloc();
    Source()=default;
    Source(const Source&)=delete;
    ~Source(){
        av_packet_free(&pkt);av_frame_free(&frame);
        avcodec_free_context(&audio);avcodec_free_context(&video);
        avformat_close_input(&fmt);
        if(io)av_freep(&io->buffer);
        avio_context_free(&io);
    }
    void open(const char* kind,bool is_movie){
        need(pkt&&frame,"No decoder workspace");
        fmt=avformat_alloc_context();need(fmt,"Cannot allocate media reader");
        auto buf=static_cast<std::uint8_t*>(av_malloc(65536));
        need(buf,"Cannot allocate media input");
        io=avio_alloc_context(buf,65536,0,&input,&Reader::read,nullptr,&Reader::seek);
        if(!io)av_free(buf);
        need(io,"Cannot allocate file reader");
        fmt->pb=io;fmt->flags|=AVFMT_FLAG_CUSTOM_IO;
        const auto f=av_find_input_format(kind);need(f,"Missing native demuxer");
        avcheck(avformat_open_input(&fmt,nullptr,f,nullptr),"Game media header");
        if(!is_movie)avcheck(avformat_find_stream_info(fmt,nullptr),"Game audio format");
        for(unsigned i=0;i<fmt->nb_streams;++i){
            auto par=fmt->streams[i]->codecpar;
            bool pic=par->codec_type==AVMEDIA_TYPE_VIDEO;
            if((pic&&(!is_movie||video))||(!pic&&(par->codec_type!=AVMEDIA_TYPE_AUDIO||audio)))continue;
            switch(par->codec_id){
                case AV_CODEC_ID_BINKVIDEO:case AV_CODEC_ID_BINKAUDIO_DCT:case AV_CODEC_ID_BINKAUDIO_RDFT:
                case AV_CODEC_ID_MP3:case AV_CODEC_ID_PCM_S16LE:case AV_CODEC_ID_PCM_U8:
                case AV_CODEC_ID_ADPCM_IMA_WAV:break;
                default:throw std::runtime_error("Unsupported game codec");
            }
            auto decoder=avcodec_find_decoder(par->codec_id);need(decoder,"Game decoder is unavailable");
            auto& ctx=pic?video:audio;
            ctx=avcodec_alloc_context3(decoder);need(ctx,"Cannot allocate decoder");
            avcheck(avcodec_parameters_to_context(ctx,par),"Stream parameters");
            ctx->max_pixels=4096*2160;
            ctx->thread_count=1;
            avcheck(avcodec_open2(ctx,decoder,nullptr),"Game codec");
            (pic?vi:ai)=static_cast<int>(i);
        }
        need(is_movie?video!=nullptr:audio!=nullptr,"Required stream missing");
    }
    template<class F>void decode(AVCodecContext* ctx,AVPacket* packet,F&& emit){
        int rc=avcodec_send_packet(ctx,packet);
        if(rc==AVERROR_EOF)return;
        avcheck(rc,"Submitting game packet");
        while((rc=avcodec_receive_frame(ctx,frame))>=0){
            emit(*frame);
            av_frame_unref(frame);
        }
        if(rc!=AVERROR(EAGAIN)&&rc!=AVERROR_EOF)avcheck(rc,"Decoding game packet");
    }
};
void append_audio(Sound& out,const AVFrame& f,std::size_t limit=64*1024*1024) {
    auto rate=f.sample_rate,channels=f.ch_layout.nb_channels;
    need(rate>=4000&&rate<=96000&&channels>=1&&channels<=2&&f.nb_samples>0&&f.nb_samples<=1048576,
         "Invalid game audio parameters");
    if(out.channels)need(out.channels==static_cast<unsigned>(channels)&&out.rate==static_cast<unsigned>(rate),"Changing audio format");
    out.channels=channels;out.rate=rate;
    auto format=static_cast<AVSampleFormat>(f.format);
    bool planar=av_sample_fmt_is_planar(format)!=0;
    auto packed=av_get_packed_sample_fmt(format);
    auto size=out.samples.size();
    need(size+channels*f.nb_samples<=limit,"Audio cue too long");
    out.samples.resize(size+channels*f.nb_samples);
    auto dest=out.samples.data()+size;
    for(int n=0;n<f.nb_samples;++n)for(int ch=0;ch<channels;++ch) {
        int i=planar?n:n*channels+ch;
        auto src=f.extended_data[planar?ch:0];
        if(packed==AV_SAMPLE_FMT_S16)*dest++=reinterpret_cast<const std::int16_t*>(src)[i];
        else if(packed==AV_SAMPLE_FMT_FLT){
            float x=reinterpret_cast<const float*>(src)[i];
            *dest++=static_cast<std::int16_t>(std::isfinite(x)?std::clamp(x*32768.f,-32768.f,32767.f):0);
        }else if(packed==AV_SAMPLE_FMT_U8)*dest++=static_cast<std::int16_t>((src[i]-128)*256);
        else throw std::runtime_error("Unknown game audio sample format");
    }
}
void image(Picture& out,const AVFrame& f,double pts) {
    need(f.width>0&&f.height>0&&f.width<=4096&&f.height<=2160&&
         (f.format==AV_PIX_FMT_YUV420P||f.format==AV_PIX_FMT_YUVA420P),"Invalid Bink picture");
    out.width=f.width;out.height=f.height;out.at=pts;
    out.bgra.resize(out.width*out.height*4u);
    auto dest=out.bgra.data();
    auto clamp=[](int n){return static_cast<std::uint8_t>(std::clamp((n+128)>>8,0,255));};
    for(int y=0;y<f.height;++y){
        auto luma=f.data[0]+y*f.linesize[0];
        auto cb=f.data[1]+(y/2)*f.linesize[1];auto cr=f.data[2]+(y/2)*f.linesize[2];
        for(int x=0;x<f.width;++x){
            const int a=298*(luma[x]-16),u=cb[x/2]-128,v=cr[x/2]-128;
            *dest++=clamp(a+516*u);*dest++=clamp(a-100*u-208*v);
            *dest++=clamp(a+409*v);*dest++=255;
        }
    }
}
const char* sound_format(const Data& bytes,std::int64_t& base){
    need(bytes.size()>=16&&bytes.size()<=128*1024*1024,"Invalid PC sound length");
    const char* type="wav";
    if(bytes.size()>58&&std::memcmp(bytes.data(),"RIFF\x32\0\0\0",8)==0&&
       std::memcmp(bytes.data()+50,"data\0\0\0\0",8)==0){base=58;type="mp3";}
    else if(bytes.size()>482&&std::memcmp(bytes.data()+470,"RIFF",4)==0&&
            std::memcmp(bytes.data()+478,"WAVE",4)==0)base=470;
    else if(std::memcmp(bytes.data(),"RIFF",4)!=0)throw std::runtime_error("Unknown PC sound header");
    return type;
}
}
Sound decode_sound(Data bytes){
    Source s;
    auto type=sound_format(bytes,s.input.base);
    s.input.length=static_cast<std::int64_t>(bytes.size())-s.input.base;s.input.memory=std::move(bytes);
    s.open(type,false);
    Sound sound;
    auto emit=[&](const AVFrame& f){append_audio(sound,f);};
    for(int rc;(rc=av_read_frame(s.fmt,s.pkt))!=AVERROR_EOF;){
        avcheck(rc,"Reading sound");
        if(s.pkt->stream_index==s.ai)s.decode(s.audio,s.pkt,emit);
        av_packet_unref(s.pkt);
    }
    s.decode(s.audio,nullptr,emit);need(!sound.samples.empty(),"Empty sound");return sound;
}
Sound decode_sound(const std::filesystem::path& path){
    std::ifstream f(path,std::ios::binary|std::ios::ate);
    std::streamoff size=f.tellg();need(size>0&&size<=128*1024*1024,"Missing or oversized PC sound");
    f.seekg(0);Data data(static_cast<std::size_t>(size));
    need(bool(f.read(reinterpret_cast<char*>(data.data()),size)),"Cannot read PC sound");
    return decode_sound(std::move(data));
}
struct MusicStream::Impl {
    Source s;
    bool eof=false;
};
MusicStream::MusicStream(const std::filesystem::path& path):impl_(std::make_unique<Impl>()){
    auto& s=impl_->s;
    auto& input=s.input;
    input.movie.open(path,std::ios::binary|std::ios::ate);
    const std::streamoff size=input.movie.tellg();
    need(size>=16&&size<=128*1024*1024,"Missing or oversized PC music");
    input.movie.seekg(0);
    Data prefix(static_cast<std::size_t>(std::min<std::streamoff>(size,512)));
    need(bool(input.movie.read(reinterpret_cast<char*>(prefix.data()),static_cast<std::streamsize>(prefix.size()))),
         "Cannot read PC music");
    auto type=sound_format(prefix,input.base);
    input.length=size-input.base;
    need(Reader::seek(&input,0,SEEK_SET)==0,"Cannot seek PC music");
    s.open(type,false);
}
MusicStream::~MusicStream()=default;
bool MusicStream::next(Sound& out){
    out={};
    if(impl_->eof)return false;
    auto& s=impl_->s;
    auto emit=[&](const AVFrame& f){append_audio(out,f,128*1024);};
    // Keep packets intact at chunk boundaries. Even a corrupt or empty
    // stream gets a fixed amount of work before yielding a decode error.
    for(unsigned n=0;out.seconds()<.25;++n){
        need(n<512,"Invalid PC music packets");
        auto rc=av_read_frame(s.fmt,s.pkt);
        if(rc==AVERROR_EOF){
            impl_->eof=true;
            s.decode(s.audio,nullptr,emit);
            break;
        }
        avcheck(rc,"Reading PC music");
        if(s.pkt->stream_index==s.ai)s.decode(s.audio,s.pkt,emit);
        av_packet_unref(s.pkt);
    }
    return !out.samples.empty();
}
struct Movie::Impl {
    Source s;
    std::uint64_t frame=0;
    double delta=0,seconds=0;
    bool eof=false;
};
Movie::Movie(const std::filesystem::path& path):impl_(std::make_unique<Impl>()){
    auto& s=impl_->s;
    s.input.movie.open(path,std::ios::binary|std::ios::ate);
    s.input.length=s.input.movie.tellg();
    need(s.input.length>=44,"Missing Bink movie");
    s.input.movie.seekg(0);
    s.open("bink",true);
    auto st=s.fmt->streams[s.vi];
    impl_->delta=av_q2d(st->time_base);
    need(impl_->delta>0&&impl_->delta<2,"Bink frame rate");
    impl_->seconds=st->duration>0?st->duration*impl_->delta:0;
}
Movie::~Movie()=default;
double Movie::duration() const{return impl_->seconds;}
bool Movie::next(Picture& picture,const std::function<void(Sound)>& audio){
    auto& s=impl_->s;
    auto deliver=[&](const AVFrame& f){Sound out;append_audio(out,f);audio(std::move(out));};
    if(impl_->eof)return false;
    for(;;){
        auto rc=av_read_frame(s.fmt,s.pkt);
        if(rc==AVERROR_EOF){
            impl_->eof=true;
            if(s.audio)s.decode(s.audio,nullptr,deliver);
            return false;
        }
        avcheck(rc,"Reading Bink movie");
        bool decoded=false;
        if(s.pkt->stream_index==s.vi)s.decode(s.video,s.pkt,[&](const AVFrame& f){
            image(picture,f,impl_->delta*impl_->frame++);decoded=true;
        });
        else if(s.pkt->stream_index==s.ai)s.decode(s.audio,s.pkt,deliver);
        av_packet_unref(s.pkt);
        if(decoded)return true;
    }
}
}
