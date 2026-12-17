// SPDX-License-Identifier: GPL-3.0-or-later
#include "Deck.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace saga {
namespace {
using V=Vec3;
constexpr float tau=6.283185307f;
constexpr unsigned steel=0x607687,iron=0x253745,black=0x101e2b,porcelain=0xb8c9c9,
                   frost=0x91efff,amber=0xffac54,orange=0xd66c32,brass=0xcb925b;
constexpr float metal=1,floorTile=2,lamp=3,glass=4,display=5,holo=6,door=7,lockLight=8,reactor=9;
V sub(V a,V b){return {a.x-b.x,a.y-b.y,a.z-b.z};}
V normal(V u,V v) {
    V n{u.y*v.z-u.z*v.y,u.z*v.x-u.x*v.z,u.x*v.y-u.y*v.x};
    float l=std::sqrt(n.x*n.x+n.y*n.y+n.z*n.z);
    return {n.x/l,n.y/l,n.z/l};
}
struct Ship {
    RoomPart mesh;
    void quad(V a,V b,V c,V d,unsigned col,float kind=metal) {
        auto k=static_cast<std::uint32_t>(mesh.vertices.size());
        V n=normal(sub(b,a),sub(d,a));
        mesh.vertices.insert(mesh.vertices.end(),{{a,n,0,0,col,kind},{b,n,1,0,col,kind},
                                                {c,n,1,1,col,kind},{d,n,0,1,col,kind}});
        mesh.indices.insert(mesh.indices.end(),{k,k+1,k+2,k,k+2,k+3});
    }
    void box(float x,float y,float z,float w,float l,float h,unsigned col,float kind=metal) {
        float a=x-w*.5f,b=x+w*.5f,c=y-l*.5f,d=y+l*.5f,e=z-h*.5f,f=z+h*.5f;
        quad({a,c,e},{b,c,e},{b,c,f},{a,c,f},col,kind);
        quad({b,d,e},{a,d,e},{a,d,f},{b,d,f},col,kind);
        quad({a,d,e},{a,c,e},{a,c,f},{a,d,f},col,kind);
        quad({b,c,e},{b,d,e},{b,d,f},{b,c,f},col,kind);
        quad({a,c,f},{b,c,f},{b,d,f},{a,d,f},col,kind);
        quad({a,d,e},{b,d,e},{b,c,e},{a,c,e},col,kind);
    }
    void drum(float x,float y,float z,float r,float r2,float h,unsigned col,float kind=metal,int count=40) {
        auto point=[&](int i,float radius,float height) {
            const auto t=tau*static_cast<float>(i)/static_cast<float>(count);
            return V{x+radius*std::cos(t),y+radius*std::sin(t),height};
        };
        for(int i=0;i<count;++i) {
            V a=point(i,r,z),b=point(i+1,r,z),c=point(i+1,r2,z+h),d=point(i,r2,z+h);
            quad(a,b,c,d,col,kind);
            quad({x,y,z+h},d,c,c,col,kind);
        }
    }
    void console(float x,float y) {
        box(x,y,.16f,2.38f,1.34f,.32f,iron);
        box(x,y,.36f,2.15f,1.11f,.09f,amber,lamp);
        box(x,y,.65f,2.12f,1.08f,.55f,steel);
        box(x,y,.89f,2.42f,1.39f,.18f,black);
        box(x,y+.3f,1.31f,2.36f,.21f,.86f,iron);
        for(float dx:{-.56f,.56f}) {
            box(x+dx,y+.18f,1.33f,1.03f,.055f,.65f,frost,display);
            box(x+dx,y-.3f,.99f,.99f,.49f,.042f,steel);
            for(int i=0;i<6;++i)
                box(x+dx-.38f+i*.15f,y-.29f,1.035f,.09f,.2f,.05f,(i%3)?frost:amber,lamp);
        }
        for(int i=0;i<12;++i)
            box(x-.99f+i*.18f,y+.418f,1.33f,.06f,.04f,.52f,black);
    }
    void build() {
        // Main observation bay and the lower-lit engine gallery behind it.
        box(0,1,-.11f,16,14,.22f,steel,floorTile);
        box(0,-10,-.11f,8,8,.22f,steel,floorTile);
        box(0,1,5.65f,16,14,.3f,black);
        box(0,-10,4.16f,8,8,.32f,iron);
        box(0,8.15f,2.75f,16,.24f,5.5f,black,glass);
        for(float z:{.36f,5.12f})box(0,8,z,16,.59f,.76f,steel);
        box(0,7.66f,.755f,16,.1f,.065f,frost,lamp);
        for(float x:{-7.6f,-4.8f,-2.45f,2.45f,4.8f,7.6f}) {
            box(x,7.93f,2.7f,.21f,.47f,5.4f,iron);
            for(float z:{1.05f,4.46f})box(x,7.81f,z,.32f,.56f,.72f,steel);
        }
        for(float side:{-1.f,1.f}) {
            box(side*7.94f,1,2.7f,.18f,14,5.6f,black);
            for(int i=0;i<7;++i) {
                float y=-5.f+i*2;
                box(side*7.76f,y,2.62f,.22f,1.94f,4.73f,i%2?steel:porcelain);
                box(side*7.58f,y,1.36f,.25f,1.99f,.74f,iron);
                box(side*7.43f,y,1.61f,.07f,1.8f,.05f,amber,lamp);
                for(int j=0;j<5;++j)
                    box(side*7.62f,y-.48f+.24f*j,3.5f,.08f,.12f,.79f,iron);
            }
            // Overhead trusses, beveled wall returns and recessed running lights.
            for(float y:{-5.6f,-2.f,1.6f,5.2f,7.54f}) {
                box(side*7.43f,y,2.65f,.53f,.39f,5.3f,iron);
                box(side*7.14f,y,2.77f,.055f,.16f,2.34f,frost,lamp);
                box(side*4.0f,y,5.2f,8.f,.39f,.46f,steel);
                quad({side*7.1f,y-.195f,3.8f},{side*7.1f,y+.195f,3.8f},
                     {side*5.64f,y+.195f,4.98f},{side*5.64f,y-.195f,4.98f},porcelain);
            }
            for(float x:{2.45f,5.7f}) {
                box(side*x,1,4.93f,.63f,13.96f,.18f,iron);
                for(int i=0;i<6;++i)
                    box(side*x,-4.8f+i*2.3f,4.82f,.27f,1.97f,.065f,0xfff2dd,lamp);
            }
            for(float x:{1.53f,6.4f}) {
                box(side*x,1,.008f,.19f,13.94f,.016f,black);
                box(side*x,1,.021f,.04f,13.94f,.013f,x<2?frost:amber,lamp);
            }
            console(side*4.5f,1.4f);
            // Wall & automatic split hatch at y=-6. Both halves slide away on approach.
            box(side*5,-6,2.7f,6,.35f,5.5f,steel);
            for(int i=0;i<4;++i) {
                float x=side*(3.3f+i*1.25f);
                box(x,-5.75f,2.54f,1.18f,.21f,4.86f,iron);
                box(x,-5.63f,2.52f,.81f,.06f,3.16f,steel);
                box(x,-5.58f,3.8f,.61f,.052f,.081f,amber,lamp);
            }
            box(side*2.13f,-6,1.69f,.32f,.78f,3.38f,black);
            box(side*2.13f,-6,1.69f,.10f,.82f,3.12f,frost,lamp);
            box(side*1.f,-6,1.64f,1.999f,.19f,3.28f,iron,door);
            box(side*1.07f,-6,1.67f,1.68f,.233f,2.93f,steel,door);
            box(side*.14f,-6,1.64f,.062f,.264f,3.19f,amber,lockLight);
            box(side*1.08f,-6,1.48f,1.67f,.252f,.47f,black,door);
            box(side*1.1f,-6,1.48f,1.15f,.262f,.061f,frost,lockLight);
            box(side*3.95f,-10,2,.22f,8,4,iron);
            for(int i=0;i<4;++i) {
                float y=-7.25f-1.72f*i;
                box(side*3.68f,y,2,.39f,1.54f,3.77f,steel);
                box(side*3.44f,y,2,.14f,1.11f,2.8f,black);
                for(int j=0;j<8;++j)
                    box(side*3.32f,y,.84f+j*.32f,.16f,.87f,.087f,j%3==1?amber:orange,j%3==1?lamp:metal);
            }
            box(side*2.39f,-10,.018f,.10f,7.9f,.036f,amber,lamp);
            box(side*1.92f,-10,3.92f,.21f,7.7f,.12f,amber,lamp);
        }
        box(0,-6,4.39f,4,.51f,2.26f,iron);
        box(0,-6,3.38f,4.66f,.86f,.21f,porcelain);
        box(0,-6,3.58f,3.64f,.62f,.08f,amber,lamp);
        box(0,-14,2,8,.29f,4,iron);
        // Five pulsing columns with bronze collars and dark service ribs.
        for(int i=-2;i<=2;++i) {
            float x=1.36f*i;
            drum(x,-13,0,.52f,.52f,3.98f,frost,reactor);
            for(float z:{.01f,.46f,3.12f,3.59f})drum(x,-13,z,.65f,.60f,.38f,steel);
            for(float z:{.86f,1.24f,2.42f,3.06f})drum(x,-13,z,.55f,.55f,.06f,brass);
            for(float side:{-1.f,1.f})box(x+side*.44f,-12.68f,2,.08f,.12f,4,iron);
        }
        // Central navigation instrument. The spherical display uses its own pixel shader.
        drum(0,1.4f,.004f,1.09f,.91f,.2f,black);
        drum(0,1.4f,.206f,.91f,.86f,.057f,amber,lamp);
        drum(0,1.4f,.264f,.87f,.63f,.46f,steel);
        drum(0,1.4f,.725f,.66f,1.05f,.25f,iron);
        drum(0,1.4f,.978f,1.05f,1.05f,.052f,frost,lamp);
        drum(0,1.4f,1.032f,1.07f,1.07f,.08f,brass);
        drum(0,1.4f,1.114f,.96f,.96f,.027f,black);
        drum(0,1.4f,1.144f,.54f,.54f,.026f,frost,lamp);
        for(auto z:{5.13f,4.94f,4.83f})
            drum(0,1.4f,z,1.49f,1.51f,.09f,z<4.9f?frost:iron,z<4.9f?lamp:metal);
        auto orb=[](int i,int j) {
            const float a=i*tau/64,b=j*tau/64;
            float r=.84f*std::cos(b);
            return V{r*std::cos(a),1.4f+r*std::sin(a),2.28f+.84f*std::sin(b)};
        };
        for(int i=0;i<64;++i)for(int j=-16;j<16;++j) {
            V a=orb(i,j),b=orb(i+1,j),c=orb(i+1,j+1),d=orb(i,j+1);
            if(j==-16)quad(c,d,a,a,frost,holo);
            else if(j==15)quad(a,b,c,c,frost,holo);
            else quad(a,b,c,d,frost,holo);
        }
    }
};
}

Room makeDeck() {
    Ship ship;
    ship.build();
    Room r;
    r.name="Meridian   /   Observation deck"; r.builtin=true;
    r.parts.push_back(std::move(ship.mesh));
    // Shared triangle edges at doorway, consoles, and the navigation plinth.
    constexpr float xs[]={-7.08f,-5.72f,-3.28f,-3.19f,-1.94f,-1.1f,1.1f,1.94f,3.19f,3.28f,5.72f,7.08f};
    constexpr float ys[]={-12.31f,-6.45f,-6.f,-5.53f,-1.8f,.29f,.69f,2.11f,2.51f,7.52f};
    auto cell=[&](int i,int j) {
        V a{xs[i],ys[j],0},b{xs[i+1],ys[j],0},c{xs[i+1],ys[j+1],0},d{xs[i],ys[j+1],0};
        r.walk.push_back({a,b,c}); r.walk.push_back({a,c,d});
    };
    cell(5,3); // camera starts in the central aisle
    for(int j=0;j<9;++j)for(int i=0;i<11;++i) {
        if(i==5 && j==3)continue;
        if(j==0 && (i<3 || i>7))continue;
        if((j==1 || j==2) && (i<4 || i>6))continue;
        if(i==5 && j>=5 && j<=7)continue;
        if((i==1 || i==9) && j==6)continue;
        cell(i,j);
    }
    return r;
}
}
