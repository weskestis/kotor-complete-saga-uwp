// SPDX-License-Identifier: GPL-3.0-or-later
#include "Decoder.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs=std::filesystem;
using namespace k1::media;
namespace {
void test_stream(const fs::path& path,const Sound& expected){
    MusicStream stream(path);
    Sound chunk;
    std::size_t offset=0;
    while(stream.next(chunk)){
        auto count=chunk.samples.size();
        if(!count||count>128*1024||offset+count>expected.samples.size()||
                chunk.rate!=expected.rate||chunk.channels!=expected.channels||
                !std::equal(chunk.samples.begin(),chunk.samples.end(),expected.samples.begin()+offset))
            throw std::runtime_error("Streamed audio differs from full decode");
        offset+=count;
    }
    if(offset!=expected.samples.size()||stream.next(chunk)||!chunk.samples.empty())
        throw std::runtime_error("Incorrect music stream end");
}
}
int main(int argc,char** argv) {
    if(argc==1){
        Data wav={'R','I','F','F',0x24,1,0,0,'W','A','V','E','f','m','t',' ',16,0,0,0,
                  1,0,1,0,0x40,0x1f,0,0,0x80,0x3e,0,0,2,0,16,0,'d','a','t','a',0,1,0,0};
        wav.resize(300);wav[44]=0x55;wav[45]=0x11;
        Sound pcm=decode_sound(wav);
        if(pcm.samples.size()!=128||pcm.rate!=8000||pcm.channels!=1||pcm.samples[0]!=0x1155)return 2;
        Data offset(470+wav.size());std::copy(wav.begin(),wav.end(),offset.begin()+470);
        if(decode_sound(offset).samples!=pcm.samples)return 3;
        for(const auto& bad:{Data(),Data(37),Data(59,0xff)}){
            try{decode_sound(bad);return 4;}catch(const std::runtime_error&){}
        }
        // Force both a seek past the custom header and multiple refills of
        // the decoder's 64 KiB input. Use only synthetic PCM on CI.
        offset.resize(470+44+256*1024);
        offset[470+5]=offset[470+41]=0;
        offset[470+6]=offset[470+42]=4;
        for(std::size_t i=470+44;i<offset.size();++i)offset[i]=static_cast<std::uint8_t>(i*31u+i/257);
        auto path=fs::temp_directory_path()/("k1-audio-"+std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count())+".wav");
        {
            std::ofstream file(path,std::ios::binary);
            if(!file.write(reinterpret_cast<const char*>(offset.data()),static_cast<std::streamsize>(offset.size())))return 5;
        }
        test_stream(path,decode_sound(offset));
        fs::remove(path);
        std::cout<<"Native memory and streaming decode, PCM channels and container offsets passed.\n";
        return 0;
    }
    unsigned errors=0,audios=0,movies=0;
    std::uint64_t frames=0;
    double time=0;
    for(auto& f:fs::recursive_directory_iterator(argv[1])) {
        if(!f.is_regular_file())continue;
        auto ext=f.path().extension().string();
        for(auto& c:ext)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        try {
            if(ext==".bik"){
                Movie m(f.path());Picture p;
                double total=0,prev=-1;int count=0;
                while(m.next(p,[&](const Sound& s){total+=s.seconds();})){
                    if(p.bgra.size()!=4*p.width*p.height||p.at<=prev)throw std::runtime_error("Picture order");
                    prev=p.at;++count;
                }
                if(!count||prev>m.duration()+.1||prev<m.duration()-.11)throw std::runtime_error("Movie timing");
                std::cout<<f.path().filename()<<" "<<count<<" pictures, "<<m.duration()<<"s, "<<total<<"s audio\n";
                frames+=count;++movies;
            }
            if(ext==".wav"){
                auto s=decode_sound(f.path());
                if(s.samples.empty()||s.seconds()<=0)throw std::runtime_error("Invalid sound");
                if(s.seconds()>10)test_stream(f.path(),s);
                time+=s.seconds();++audios;
            }
        } catch(const std::exception& e){++errors;std::cerr<<f.path()<<" "<<e.what()<<std::endl;}
    }
    std::cout<<audios<<" audio files, "<<time<<"s, "<<movies<<" movies, "<<frames<<" frames, "<<errors<<" errors.\n";
    return (audios||movies)&&!errors?0:1;
}
