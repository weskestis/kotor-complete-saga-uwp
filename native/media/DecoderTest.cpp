// SPDX-License-Identifier: GPL-3.0-or-later
#include "Decoder.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <iostream>
#include <stdexcept>
namespace fs=std::filesystem;
using namespace k1::media;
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
        std::cout<<"Native memory decode, PCM channels and container offsets passed.\n";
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
                time+=s.seconds();++audios;
            }
        } catch(const std::exception& e){++errors;std::cerr<<f.path()<<" "<<e.what()<<std::endl;}
    }
    std::cout<<audios<<" audio files, "<<time<<"s, "<<movies<<" movies, "<<frames<<" frames, "<<errors<<" errors.\n";
    return (audios||movies)&&!errors?0:1;
}
