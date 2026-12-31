// SPDX-License-Identifier: GPL-3.0-or-later
#include "picture.hpp"
#include <array>
#include <stdexcept>

namespace k1 {
std::vector<std::uint8_t> bitmap_pixels(const Texture& t) {
    using U=std::uint8_t;
    if(!t.width||!t.height||t.width>4096||t.height>4096||
       t.pixels.size()<std::size_t(t.pitch(t.width))*t.rows(t.height))
        throw std::runtime_error("Invalid UI bitmap");
    std::vector<U> image(4*t.width*t.height);
    auto store=[&](unsigned x,unsigned y,unsigned r,unsigned g,unsigned b,unsigned a) {
        if(x>=t.width||y>=t.height)return;
        auto dst=image.data()+4*((t.height-1-y)*t.width+x);
        dst[0]=U((b*a+127)/255);dst[1]=U((g*a+127)/255);dst[2]=U((r*a+127)/255);dst[3]=U(a);
    };
    auto p=t.pixels.data();
    if(t.format==PixelFormat::RGBA) {
        for(unsigned y=0;y<t.height;++y)for(unsigned x=0;x<t.width;++x,p+=4)
            store(x,y,p[0],p[1],p[2],p[3]);
        return image;
    }
    for(unsigned y=0;y<t.height;y+=4)for(unsigned x=0;x<t.width;x+=4) {
        unsigned alpha[8]={255};
        std::uint64_t abits=0;
        if(t.format==PixelFormat::BC3) {
            alpha[0]=p[0];alpha[1]=p[1];
            const unsigned n=p[0]>p[1]?7:5;
            for(unsigned i=1;i<n;++i)alpha[i+1]=((n-i)*p[0]+i*p[1])/n;
            if(n==5){alpha[6]=0;alpha[7]=255;}
            for(unsigned j=0;j<6;++j)abits|=std::uint64_t(p[j+2])<<(8*j);
            p+=8;
        }
        unsigned colors[4][3]{};
        unsigned a=p[0]+256*p[1],b=p[2]+256*p[3];
        const bool cut=t.format==PixelFormat::BC1&&a<=b;
        unsigned n=cut?2:3;
        for(int j=0;j<2;++j) {
            unsigned v=j?b:a;
            colors[j][0]=((v>>11)*255+15)/31;
            colors[j][1]=(((v>>5)&63)*255+31)/63;
            colors[j][2]=((v&31)*255+15)/31;
        }
        for(int j=0;j<3;++j)for(unsigned i=1;i<n;++i)
            colors[i+1][j]=((n-i)*colors[0][j]+i*colors[1][j])/n;
        for(unsigned i=0;i<16;++i) {
            unsigned index=(p[4+i/4]>>(2*(i%4)))&3;
            auto c=colors[index];
            unsigned opacity=cut&&index==3?0:alpha[(abits>>(3*i))&7];
            store(x+i%4,y+i/4,c[0],c[1],c[2],opacity);
        }
        p+=8;
    }
    return image;
}
}
