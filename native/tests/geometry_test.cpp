// SPDX-License-Identifier: GPL-3.0-or-later
#include "../core/geometry.hpp"
#include "../core/sightline.hpp"
#include "../core/animation.hpp"
#include "../core/cinematic.hpp"
#include "../core/dialog.hpp"
#include "../core/module.hpp"
#include "../core/materials.hpp"
#include "../core/movement.hpp"
#include "../core/resources.hpp"
#include "../core/voice_level.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace {
using Bytes = std::vector<std::uint8_t>;
namespace fs = std::filesystem;
void check(bool pass) {
    if (!pass) throw std::runtime_error("Invalid native PC mesh test result");
}
struct Data {
    fs::path root = fs::temp_directory_path() /
        ("k1-layout-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    Data() {
        check(fs::create_directory(root));
        fs::create_directory(root/"Override");
    }
    ~Data() { std::error_code ec; fs::remove_all(root,ec); }
    void save(const char* name, const Bytes& bytes) const {
        std::ofstream out(root/name,std::ios::binary);
        out.write(reinterpret_cast<const char*>(bytes.data()),static_cast<std::streamsize>(bytes.size()));
        out.close();
        check(static_cast<bool>(out));
    }
    void layout(const std::string& text) const {
        save("Override/scene.lyt", Bytes(text.begin(),text.end()));
    }
};
void u32(Bytes& b,std::size_t i,std::uint32_t value) {
    for (unsigned j=0; j<4; ++j) b.at(i+j)=static_cast<std::uint8_t>(value>>(j*8));
}
void f32(Bytes& b,std::size_t i,float value) {
    std::uint32_t bits=0;
    std::memcpy(&bits,&value,4);
    u32(b,i,bits);
}

void stub_index(const Data& files) {
    // The two test meshes and layout come from Override. The intentionally
    // absent archive checks that the loader does not touch unrelated BIFs.
    Bytes key(112);
    std::memcpy(key.data(),"KEY V1  ",8);
    u32(key,8,1); u32(key,12,1); u32(key,16,64); u32(key,20,90);
    u32(key,68,76); u32(key,72,14);
    std::memcpy(key.data()+76,"data/test.bif",14);
    key.at(90)='x';
    u32(key,106,2002);
    files.save("chitin.key",key);
}
constexpr std::size_t rootNode=12+196, meshNode=12+280, header=meshNode+80;
Bytes model() {
    Bytes b(12+736);
    u32(b,4,736); u32(b,8,36);
    u32(b,12,4273776); u32(b,12+40,196);
    // A root rotating ninety degrees about Z. Child and vertices in the
    // local frame must rotate with it before the layout offset is added.
    f32(b,rootNode+16,1); f32(b,rootNode+28,1); f32(b,rootNode+40,1);
    u32(b,rootNode+44,276); u32(b,rootNode+48,1); u32(b,12+276,280);
    b[meshNode]=0x21;
    f32(b,meshNode+16,2); f32(b,meshNode+28,1);
    u32(b,header+8,704); u32(b,header+12,1);
    u32(b,header+252,12); b[header+304]=3; b[header+313]=1;
    b[12+704+28]=1; b[12+704+30]=2;
    return b;
}
void reject(const k1::Resources& db) {
    try { (void)k1::load_geometry(db,"scene"); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Invalid scene accepted");
}

void textures() {
    // Synthetic PC TPC with three BC1 mip levels. Preserve even the 2x2
    // and 1x1 mips, which still occupy one complete compressed block each.
    Bytes tpc(128+24);
    u32(tpc,0,8); f32(tpc,4,1.f); tpc[8]=tpc[10]=4; tpc[12]=2; tpc[13]=3;
    tpc[128]=255; tpc[151]=63;
    const std::string meta="envmaptexture Sample\r\nclamp 3\r\n";
    tpc.insert(tpc.end(),meta.begin(),meta.end());
    const auto mip=k1::read_tpc(tpc);
    check(mip.environment=="sample" && mip.clamp && mip.format==k1::PixelFormat::BC1 &&
          mip.pixels.size()==24 && mip.pixels.back()==63);
    for(const auto length:{0u,127u,128u,135u,151u}) {
        bool failed=false;
        try { (void)k1::read_tpc(Bytes(tpc.begin(),tpc.begin()+length)); }
        catch(const std::runtime_error&) { failed=true; }
        check(failed);
    }
    auto cube=tpc;
    cube.resize(128); cube[10]=24; cube[12]=4;
    u32(cube,0,16); cube.resize(128+6*3*16);
    const auto six=k1::read_tpc(cube);
    check(six.cube && six.slices==6 && six.height==4 && six.levels==3 && six.format==k1::PixelFormat::BC3);
    auto cycle=tpc;
    cycle.resize(128+96); cycle[8]=cycle[10]=8; cycle[13]=1; u32(cycle,0,96);
    const std::string timing="proceduretype cycle\r\nnumx 2\r\nnumy 2\r\nfps 15\r\nblending additive";
    cycle.insert(cycle.end(),timing.begin(),timing.end());
    auto animated=k1::read_tpc(cycle);
    check(animated.slices==4 && animated.width==4 && animated.levels==3 &&
          animated.fps==15 && animated.blend==k1::Blend::Add);

    // Two pixels stored top first. Both uncompressed and RLE must land
    // in the MDX bottom-left convention. Pixel values start as BGR.
    Bytes tga(18);
    tga[2]=2; tga[12]=1; tga[14]=2; tga[16]=24; tga[17]=32;
    tga.insert(tga.end(),{1,2,3,4,5,6});
    check(k1::read_tga(tga).pixels==Bytes({6,5,4,255,3,2,1,255}));
    tga[2]=10;
    tga.resize(18); tga.insert(tga.end(),{0x81,1,2,3});
    check(k1::read_tga(tga).pixels==Bytes({3,2,1,255,3,2,1,255}));
    tga[18]=0x82;
    bool invalid=false;
    try { (void)k1::read_tga(tga); } catch(const std::runtime_error&) { invalid=true; }
    check(invalid);

    Data files;
    stub_index(files);
    files.layout("roomcount 2\n**** 5 4 3\nleft 0 0 0");
    auto mdl=model();
    Bytes mdx(120);
    mdl[12+83]=1;u32(mdl,header+232,1);f32(mdl,header+240,.125f);
    u32(mdl,8,120);
    u32(mdl,header+252,40); u32(mdl,header+256,39);
    u32(mdl,header+264,12); u32(mdl,header+272,24); u32(mdl,header+276,32);
    mdl[header+308]=1;
    std::memcpy(mdl.data()+header+88,"Test",4);
    std::memcpy(mdl.data()+header+120,"Light",5);
    f32(mdx,40,1); f32(mdx,84,1);
    f32(mdx,12,1); f32(mdx,24,-.5f); f32(mdx,28,2); f32(mdx,32,.25f); f32(mdx,36,.75f);
    files.save("Override/left.mdl",mdl);
    files.save("Override/left.mdx",mdx);
    tga[18]=0x81;
    files.save("Override/light.tga",tga);
    Bytes heights(18);
    heights[2]=3;heights[12]=6;heights[14]=2;heights[16]=8;
    heights.insert(heights.end(),{50,50,50,0,128,255,50,50,50,0,128,255});
    files.save("Override/ripple.tga",heights);
    const std::string txi="isbumpmap 1\nbumpmapscaling .25\nproceduretype cycle\nnumx 2\nnumy 1\nfps 30";
    files.save("Override/ripple.txi",Bytes(txi.begin(),txi.end()));
    // File ID and key order are not required to match in an ERF.
    Bytes erf(224);
    std::memcpy(erf.data(),"ERF V1.0",8);
    u32(erf,16,2); u32(erf,24,160); u32(erf,28,208);
    std::memcpy(erf.data()+160,"TEST",4); u32(erf,176,1); u32(erf,180,3007);
    std::memcpy(erf.data()+184,"other",5); u32(erf,204,3007);
    u32(erf,208,224); u32(erf,212,static_cast<unsigned>(cube.size()));
    u32(erf,216,static_cast<unsigned>(224+cube.size())); u32(erf,220,static_cast<unsigned>(tpc.size()));
    erf.insert(erf.end(),cube.begin(),cube.end());
    erf.insert(erf.end(),tpc.begin(),tpc.end());
    files.save("swpc_tex_tpa.erf",erf);
    k1::Resources db(files.root);
    auto scene=k1::load_geometry(db,"scene");
    check(scene.rooms==1 && scene.sections.size()==1 && scene.textures.size()==2);
    check(scene.sections.at(0).base=="test" && scene.sections[0].lightmap=="light");
    check(scene.sections.at(0).fog && scene.sections[0].scrollV==.125f);
    auto normals=k1::TextureSource(db).find("Ripple");
    check(normals.slices==2 && normals.width==3 && normals.height==2 && normals.fps==30 &&
          normals.bumpScale==.25f && normals.pixels[0]==128 && normals.pixels[28]<64);
    check(scene.textures.at("test").pixels==mip.pixels);
    const auto& a=scene.surfaces.at(0);
    check(a.normal.y==1 && a.u==-.5f && a.v==2 && a.lightU==.25f && a.lightV==.75f);
    k1::append_model(scene,db,{"left","","",""},{{2,3,4}});
    check(scene.instances.size()==1 && scene.vertices.size()==6 && scene.sections.back().object==0);
    const auto roomPixel=scene.textures.at("test").pixels.data();
    auto revision=scene.cache;
    k1::replace_models(scene,db,{{{"left","","",""},{{1,2,3}}},{{"left","","",""},{{8,9,10}}}});
    check(scene.vertices.size()==9 && scene.sections.back().object==1 && scene.indices.at(6)>=6 &&
          scene.instances.size()==2 && scene.cache==revision && scene.textures.at("test").pixels.data()==roomPixel);
    bool missing=false;
    try {k1::replace_models(scene,db,{{{"wrong","","",""},{}}});}
    catch(const std::runtime_error&) {missing=true;}
    check(missing && scene.vertices.size()==9 && scene.instances.at(1).origin.z==10);
    k1::replace_models(scene,db,{{{"left","","",""},{{2,3,4}}}});
    invalid=false;
    try { k1::append_model(scene,db,{"left","","absent",""},{}); }
    catch(const std::runtime_error&) { invalid=true; }
    check(invalid && scene.vertices.size()==6 && scene.surfaces.size()==6 && scene.indices.size()==6);
    u32(mdl,header+276,36); files.save("Override/left.mdl",mdl);
    reject(db);
    u32(erf,216,160); files.save("swpc_tex_tpa.erf",erf);
    invalid=false;
    try { k1::TextureSource broken(db); } catch(const std::runtime_error&) { invalid=true; }
    check(invalid);
}

void animation() {
    Data files;
    stub_index(files);
    auto actor=model();
    // The actor's mesh is a child of its root. Matching the supermodel
    // controller uses node number 7, independent of its order in the file.
    u32(actor,meshNode+2,7);
    u32(actor,12+168,196); f32(actor,12+132,1.5f);
    std::memcpy(actor.data()+12+136,"ancestor",8);
    auto library=actor;
    library.resize(12+1120);
    u32(library,4,1120); u32(library,12+136,0);
    u32(library,12+88,736); u32(library,12+92,1); u32(library,12+736,740);
    const auto clip=12+740, root=12+872, child=12+956, control=12+1036, values=12+1068;
    std::memcpy(library.data()+clip+8,"Stride",6);
    u32(library,clip+40,872); f32(library,clip+80,1);
    u32(library,root+44,952); u32(library,root+48,1); u32(library,12+952,956);
    u32(library,child+2,7);
    u32(library,child+56,1036); u32(library,child+60,2);
    u32(library,child+68,1068); u32(library,child+72,10);
    u32(library,control,8); u32(library,control+6,2); u32(library,control+10,2);
    library.at(control+12)=3;
    u32(library,control+16,20); u32(library,control+22,2); u32(library,control+26,8);
    library.at(control+28)=2;
    f32(library,values+4,1); f32(library,values+20,2);
    // Packed identity and a half-turn about Z with negative scalar sign.
    u32(library,values+32,1023u|(1023u<<11)|(511u<<22));
    u32(library,values+36,1023u|(1023u<<11));
    Bytes mdx(36); f32(mdx,12,1); f32(mdx,28,1);
    files.save("Override/actor.mdl",actor); files.save("Override/actor.mdx",mdx);
    files.save("Override/ancestor.mdl",library);
    // A separate stunt & camera MDL without any MDX. Give the camera
    // hook a nonzero parent translation and a rotated ancestor.
    auto stunt=library;
    stunt.resize(12+1160);
    u32(stunt,4,1160);
    u32(stunt,12+184,1120); u32(stunt,12+188,2);
    u32(stunt,12+1120,1128); u32(stunt,12+1124,1136);
    u32(stunt,meshNode+4,1);
    std::memcpy(stunt.data()+12+1128,"Base",4);
    std::memcpy(stunt.data()+12+1136,"CameraHook",10);
    std::memcpy(stunt.data()+clip+8,"cut001w",7);
    files.save("Override/stunt.mdl",stunt);
    fs::create_directory(files.root/"lips");
    Bytes lips(218);
    std::memcpy(lips.data(),"MOD V1.0",8);
    u32(lips,16,1); u32(lips,24,160); u32(lips,28,184);
    std::memcpy(lips.data()+160,"LINE",4); u32(lips,180,3004);
    u32(lips,184,192); u32(lips,188,26);
    std::memcpy(lips.data()+192,"LIP V1.0",8); f32(lips,200,1); u32(lips,204,2);
    lips[212]=2; f32(lips,213,1); lips[217]=15;
    files.save("lips/Scene_LOC.MOD",lips);
    const k1::Resources db(files.root);
    k1::Geometry scene;
    const k1::ModelSpec spec{"actor","","",""};
    {
        std::shared_ptr<k1::AnimationCache> index;
        auto live=k1::load_motion(index,db,spec);
        check(live && live==k1::load_motion(index,db,spec));
        check(live->buffer_bytes()>=3*sizeof(k1::Influence)+2*sizeof(k1::Bone));
        std::weak_ptr<const k1::Motion> old=live;
        live.reset();
        check(old.expired());
        auto fresh=k1::load_motion(index,db,spec);
        check(fresh && fresh->duration("stride")==1);

        // An actor without a hand hook ignores the accessory while the
        // outfit key still changes. Alternating kept models reuses both rigs.
        k1::Geometry outfits;
        auto equipped=spec;
        equipped.rightHand="tool";
        k1::replace_models(outfits,db,{{spec,{}}});
        old=outfits.rigs.front().motion;
        k1::replace_models(outfits,db,{{equipped,{}}});
        check(old.lock()!=outfits.rigs.front().motion);
        k1::replace_models(outfits,db,{{spec,{}}});
        check(old.lock()==outfits.rigs.front().motion);
    }
    k1::append_models(scene,db,{{spec,{}},{spec,{}}});
    check(scene.rigs.size()==2 && scene.rigs[1].first==3 && scene.rigs[0].motion==scene.rigs[1].motion);
    const auto& rig=*scene.rigs[0].motion;
    check(rig.count()==2 && rig.duration("stride")==1 && rig.influences().at(0).nodes[0]==1);
    k1::MotionState cursor;
    k1::Instance pose;
    check(k1::script_duration(nullptr,5,1,-1)==-1 && k1::script_duration(nullptr,104,2,4)==.5f);
    check(k1::script_animation(nullptr,204,2,.25f,pose) && pose.clip=="animloop01" && pose.loop &&
          pose.clipTime==.5f && !k1::script_animation(&rig,999,2,.5f,pose));
    check(k1::placeable_clip(4,false)=="on" && k1::placeable_clip(5,true)=="off");
    pose.clip="stride"; pose.loop=false; pose.clipTime=.5f;
    std::vector<k1::Bone> palette(rig.count());
    rig.sample(pose,1.f,cursor,palette.data());
    auto near=[](float a,float b){return std::abs(a-b)<.0001f;};
    auto v=palette[1].point(scene.vertices[0]);
    {
        k1::materials::SkinBounds bounds;
        bounds.build(scene,scene.sections.front(),scene.rigs.front());
        k1::Position middle;
        float radius=0;
        check(bounds.sample(palette.data(),middle,radius));
        check(std::hypot(v.x-middle.x,v.y-middle.y,v.z-middle.z)<=radius);
        auto translated=palette;
        translated[1].m[0][3]+=500;
        k1::Position shifted;
        check(bounds.sample(translated.data(),shifted,radius));
        check(near(shifted.x-middle.x,500) && near(shifted.y,middle.y));
    }
    check(near(v.x,1) && near(v.y,3.5f));
    const auto tip=palette[1].point(scene.vertices[1]);
    check(near(std::abs(tip.x-v.x),1.f) && near(tip.y,v.y));
    pose.clipTime=2.f;
    rig.sample(pose,2,cursor,palette.data());
    v=palette[1].point(scene.vertices[1]);
    check(near(v.x,1) && near(v.y,4));
    pose.loop=true;
    rig.sample(pose,2,cursor,palette.data());
    v=palette[1].point(scene.vertices[1]);
    check(near(v.x,1) && near(v.y,3));
    pose.layers={{"stride",0,false},{"stride",1,false},{"absent",0,false}};
    rig.sample(pose,2,cursor,palette.data());
    v=palette[1].point(scene.vertices[1]);
    check(near(v.x,1) && near(v.y,4));
    pose.layers.clear();
    auto set=std::make_shared<k1::RoomMotion>();
    std::memcpy(library.data()+clip+8,"scriptloop09",12);
    set->name="testroom"; set->origin={21,32,-8};
    set->motion=k1::load_room_motion(library);
    scene.roomMotions.push_back(set);
    check(!k1::play_room(scene,"missing",9) && !k1::play_room(scene,"testroom",5));
    check(k1::play_room(scene,"TestRoom",9,2.f));
    k1::RoomCursor room;
    room.sample(*set,7,palette.data());
    room.sample(*set,7.25f,palette.data());
    auto world=scene.vertices[0];
    world.x+=21;world.y+=32;world.z-=8;
    v=palette[1].point(world);
    check(near(v.x,22) && near(v.y,35));
    check(k1::play_room(scene,"testroom",9));
    room.sample(*set,9.5f,palette.data());
    v=palette[1].point(world);
    check(near(v.x,22) && near(v.y,34));

    k1::Dialog dialog;
    dialog.camera_model="stunt";
    dialog.stunts={{"PLAYER","stunt"}};
    k1::DialogNode node;
    node.camera_angle=4; node.camera_animation=1200; node.fov=34.5f;
    node.voice="line";
    node.animations={{"Player",1200}};
    k1::Cinematic movie;
    k1::RoomCamera camera;
    movie.prepare(db,dialog);
    movie.begin(node,{});
    check(movie.duration()==1 && movie.camera(.5f,camera));
    check(near(camera.x,1) && near(camera.y,3) && near(camera.fov,34.5f));
    pose.origin={10,11,12}; pose.yaw=1; pose.lift=2;
    check(!movie.actor("owner",.5f,pose) && movie.actor("player",.5f,pose));
    check(pose.clip=="cut001w" && !pose.loop && pose.stunt && pose.origin.x==0 && pose.yaw==0 && pose.lift==0);
    check(movie.speak(.25f,pose) && pose.speech.first==2 && pose.speech.second==15 &&
          pose.speech.blend==.25f && pose.speech.weight==1);
    check(movie.speak(1.25f,pose) && pose.speech.weight==.5f);
    check(!movie.speak(1.5f,pose) && pose.speech.weight==0);
    rig.sample(pose,2,cursor,palette.data());
    v=palette[1].point(scene.vertices[0]);
    check(near(v.x,1) && near(v.y,3));
    {
        k1::DialogNode bridge;
        bridge.camera_angle=4;bridge.camera_animation=10098;
        k1::RoomCamera last,held;
        check(movie.camera(movie.duration(),last));
        movie.begin(bridge,{},true);
        check(movie.camera(0,held) && near(held.x,last.x) && near(held.y,last.y) &&
              near(held.z,last.z) && near(held.fov,last.fov));
    }
    {
        k1::Instance face;
        k1::DialogNode line;
        line.voice="placeholder";
        line.text="Testing";
        movie.begin(line,{});
        movie.set_voice("LiNe",.75f,0);
        check(movie.speak(.25f,face) && face.speech.first==2 && face.speech.second==15 &&
              face.speech.blend==.25f && face.speech.weight==1);
        check(!movie.speak(.75f,face) && !face.speech.weight);
        movie.begin(line,{});
        movie.set_voice("missing_lip",1,.4f);
        check(movie.speak(.36f,face) && face.speech.first==0 && face.speech.second==3 &&
              face.speech.blend==.4f);
        movie.set_voice("missing_lip",1,0);
        check(movie.speak(.52f,face) && face.speech.blend==0);
        movie.begin(line,{});
        movie.set_voice("",1,.8f); // DLG sound effect, no voice
        check(!movie.speak(.25f,face) && !face.speech.weight);
        std::vector<std::int16_t> pcm(16000);
        for(std::size_t i=4000;i<8000;i+=2) {
            pcm[i]=2600;pcm[i+1]=-2600; // Don't average opposite channels to silence.
        }
        const auto level=k1::voice_level(pcm,8000,2,.36);
        check(level>.49f && level<.51f && k1::voice_level(pcm,8000,2,.36)==level);
        check(k1::voice_level(pcm,8000,2,.03)==0 && k1::voice_level(pcm,8000,2,.9)==0 &&
              k1::voice_level(pcm,8000,0,.36)==0 && k1::voice_level(pcm,8000,2,-1)==0);
    }
    node={}; node.camera_angle=6; node.camera_id=23;
    k1::Module area;
    area.cameras.push_back({23,{5,10,2},{0,0,0,1},90,1.5f,55});
    movie.begin(node,area);
    check(!movie.actor("player",0,pose) && movie.duration()==0 && movie.camera(.1f,camera));
    check(near(camera.z,3.5f) && near(camera.yaw,0) && near(camera.pitch,0) && near(camera.fov,55));
    node.camera_angle=5;
    movie.begin(node,area);
    check(movie.camera(1,camera) && near(camera.z,3.5f));
    node.camera_angle=6;node.camera_id=24;
    movie.begin(node,area);
    check(!movie.camera(.1f,camera));
    k1::Movement space;
    check(movie.conversation(space,{},1.8f,0,{0,1.8f,0},1.65f,camera) && camera.y>1.8f);
    node.camera_angle=4;node.camera_animation=10098;
    movie.begin(node,area);
    check(!movie.camera(.1f,camera) &&
          movie.conversation(space,{},1.8f,0,{0,1.8f,0},1.65f,camera) && camera.y>1.8f);
    auto shot=[&](int angle) {
        node.camera_angle=angle;
        movie.begin(node,area);
        return movie.conversation(space,{},1.8f,0,{0,1.8f,0},1.65f,camera);
    };
    check(shot(1) && camera.y>.4f && camera.y<.9f && camera.x>0 && near(camera.fov,55));
    space.blockers.push_back({{.32f,.46f,0},0,.13f,.13f,2});
    check(shot(1) && camera.x<0);
    space.blockers.clear();
    check(shot(2) && camera.y>1.8f && camera.x>.3f);
    check(shot(3) && camera.x>1.5f && near(camera.y,.9f));
    check(shot(5) && camera.x>1.5f && near(camera.y,.9f));
    // Both side positions are too close to a wall for a two-shot.
    // Keep the speaker framed between the two actors.
    for(float x:{-.9f,.9f}) space.blockers.push_back({{x,.9f,0},0,.1f,1.5f,2});
    check(shot(3) && std::abs(camera.x)<.3f && camera.y>.5f && camera.y<.9f);
    space.blockers.clear();
    space.blockers.push_back({{0,1.2f,0},0,1.5f,.13f,2});
    check(shot(2) && camera.y>.5f && camera.y<.9f);
    space.blockers.clear();
    check(k1::Cinematic::gaze(2,0)==0 && k1::Cinematic::gaze(.05f,1)==0);
    check(k1::Cinematic::gaze(2,.1f)>0 && k1::Cinematic::gaze(1,-.3f)<0 &&
          k1::Cinematic::gaze(1,7)<.3f && k1::Cinematic::gaze(1,-7)>-.39f);
    node.animations={{"Battle Screen 2",1201}};
    movie.begin(node,area);
    pose.origin={1,2,3};
    check(!movie.actor("BattleScreen2",1,pose,&rig) && pose.origin.x==1);
    check(movie.actor("BattleScreen2",1,pose) && pose.clip=="cut002w");
    {
        std::vector<k1::Instance> crowd(1);
        auto& fx=crowd[0].bursts;
        fx.assign(24,{"beam",{0,1,1},{0,2,1},{1,1,1},.1f,1});
        fx.push_back(fx.front());
        fx.back().additive=false;
        fx.push_back(fx.front());
        k1::materials::Particles particles;
        particles.draw({},crowd,{},{1,0,0},{0,0,1},{0,1,0},1);
        check(particles.vertices.size()==156 && particles.draws.size()==3 &&
              particles.draws[0].count==144 && !particles.draws[1].additive &&
              particles.draws[2].first==150);
    }
    {
        k1::Conversation choice{true,0,{0,1}};
        k1::Dialog list;
        list.entries.resize(1);list.replies.resize(2);
        list.entries[0].camera_angle=2;
        list.entries[0].voice="line";
        k1::DialogNode fade;
        fade.fade_type=1;fade.fade_delay=.3f;
        check(!k1::dialog_fade(fade,.1f) && k1::dialog_fade(fade,.3f)==1);
        fade.fade_type=2;
        check(k1::dialog_fade(fade,.1f)==1 && !k1::dialog_fade(fade,.3f));
        {
            // A delayed reply runs its action immediately. Only completion
            // traverses its links, including state changed during the delay.
            k1::Dialog story;
            story.entries.resize(2);story.replies.resize(1);
            story.starts.push_back({0,""});
            story.entries[0].links.push_back({0,""});
            story.replies[0].links.push_back({1,"ready"});
            story.replies[0].delay=2;
            story.replies[0].script="arrival";
            k1::Conversation cursor;
            k1::DialogCallbacks cb;
            bool ready=false;
            int events=0,tests=0;
            cb.action=[&](const std::string& name){check(name=="arrival");++events;};
            cb.condition=[&](const std::string& name){check(name=="ready");++tests;return ready;};
            check(cursor.start(story,cb));
            check(cursor.advance(story,0,cb,true) && cursor.answering() && cursor.replies.empty());
            check(events==1 && tests==0);
            ready=true;
            check(cursor.advance(story,0,cb,true) && !cursor.answering() && cursor.entry==1);
            check(events==1 && tests==1 && !cursor.advance(story,0,cb,true));
            check(cursor.start(story,cb) && cursor.advance(story,0,cb) && cursor.entry==1);
            check(events==2 && tests==2);
        }
        for(auto& item:list.replies) {
            item.text="Answer";
            item.camera_angle=6;
            item.camera_id=23;
        }
        movie.begin(list.entries[0],area);
        check(!movie.response(list,choice,area,1.05f,1,false));
        check(!movie.response(list,choice,area,2,1,true));
        check(movie.response(list,choice,area,2,1,false));
        check(movie.camera(2,camera) && near(camera.z,3.5f) && camera.inset);
        check(!movie.speak(.1f,pose));
        // Once the reply view is set it holds across a pause or reordering.
        std::swap(choice.replies[0],choice.replies[1]);
        check(movie.response(list,choice,area,3,1,true));
        list.replies[0].camera_id=99;
        movie.begin(list.entries[0],area);
        check(!movie.response(list,choice,area,2,1,false));
        list.replies[0].text=" ";
        choice.replies={0};
        check(!movie.response(list,choice,area,2,1,false));
    }
    lips[217]=16;
    files.save("lips/Scene_LOC.MOD",lips);
    bool badLips=false;
    try { k1::Cinematic{}.prepare(db,dialog); } catch(const std::runtime_error&) { badLips=true; }
    check(badLips);
    u32(library,control+10,65535); library.at(control+12)=3;
    files.save("Override/ancestor.mdl",library);
    k1::Geometry corrupt;
    bool rejected=false;
    try { k1::append_model(corrupt,db,spec,{}); } catch(const std::runtime_error&) { rejected=true; }
    check(rejected && corrupt.vertices.empty() && corrupt.rigs.empty());
}

void camera_collision() {
    k1::Geometry scene;
    scene.vertices={{-2,2,0},{2,2,0},{-2,2,3},{2,2,3}};
    scene.indices={0,1,2,2,3,1};
    k1::Movement movement;
    movement.rebuild(scene);
    const auto hit=movement.camera({0,0,1},{0,5,1});
    check(std::abs(hit.y-1.85f)<.001f && hit.x==0 && hit.z==1);
    check(!movement.visible({0,0,1},{0,3,1}) && movement.visible({0,0,1},hit));
    const auto edge=movement.camera({2.07f,0,1},{2.07f,5,1});
    check(edge.y>1.8f && edge.y<2 && movement.visible({2.07f,0,1},{2.07f,5,1}));
    check(movement.camera({2.2f,0,1},{2.2f,5,1}).y==5);
    check(movement.camera({0,5,1},{0,0,1}).y>2.14f);
    movement.blockers.push_back({{0,1,0},0,.8f,.1f,2,false});
    check(movement.camera({0,0,1},{0,5,1}).y<.8f);
    check(!movement.visible({0,0,1},{0,1.8f,1}));
    movement.blockers[0].round=true;
    check(movement.visible({0,0,1},{0,1.8f,1}));
    auto follow=movement.follow(scene,{0,0,0},1.8f,3.141593f,0);
    check(follow.eye.y>1.8f && follow.eye.y<2.f && std::abs(follow.eye.z-1.35f)<.001f);
    auto portrait=movement.portrait({0,1.7f,0},1.8f,0);
    check(portrait.eye.y<2 && std::abs(portrait.eye.x)>.65f);
    const auto observer=movement.observer({0,-3,0},{0,0,0},1.8f,0);
    check(observer.eye.y==-3 && observer.eye.z==1.5f && observer.yaw==0 && observer.pitch<0);
    const auto occluded=movement.observer({0,5,0},{0,0,0},1.8f,0);
    check(occluded.eye.y>1.8f && occluded.eye.y<2 && movement.visible({0,0,1},occluded.eye));
}
void mine_clips(const k1::Resources& db) {
    for(const auto& model:{"v_mnfrag","v_mnplasma","v_mnstun","v_mngas","v_mndeadfall_1","v_mndeadfall_2"}) {
        if(!db.has(model,2002)) continue;
        k1::Geometry scene;
        k1::append_model(scene,db,{model,"","",""},{});
        auto& pose=scene.instances.front();
        const auto& motion=scene.rigs.front().motion;
        check(motion && motion->duration("activate")>1 && !scene.emitters.empty());
        k1::materials::Particles particles;
        const auto draw=[&](const std::string& clip,float t,float clock) {
            pose.clip=clip;
            pose.clipTime=t;
            particles.draw(scene.emitters,scene.instances,{0,-3,1},{1,0,0},{0,0,1},{0,1,0},clock);
            return particles.vertices.size();
        };
        for(const auto& clip:{"default","detect","deactivate"}) check(!draw(clip,.2f,99));
        bool fired=false;
        for(const auto& effect:scene.emitters) {
            check(effect.activation && scene.textures.count(effect.texture));
            const auto& schedule=*effect.activation;
            check(std::is_sorted(schedule.begin(),schedule.end(),[](const auto& a,const auto& b){return a.time<b.time;}));
            if(effect.explosion && !schedule.empty()) {
                fired=true;
                const auto& cues=motion->events("activate");
                check(std::any_of(cues.begin(),cues.end(),[&](const auto& e){
                    return e.name=="detonate" && e.at==schedule.front().time;
                }));
            }
        }
        const auto& name=scene.rigs.front().body;
        check(fired==(name!="v_mndeadfall_1" && name!="v_mngas"));
        const auto count=draw("activate",.4f,10);
        check(count && count<k1::materials::Particles::limit);
        const auto point=particles.vertices.front().position;
        check(draw("activate",.4f,120)==count && point.x==particles.vertices.front().position.x);
        if(name=="v_mngas" || name=="v_mnplasma") {
            // At peak density these used to draw 100+ large overlapping
            // smoke or flare quads per trap, even in a very close view.
            draw("activate",name=="v_mngas"?3.f:1.f/3,33);
            unsigned wide=0;
            for(std::size_t i=0;i<particles.vertices.size();i+=6) {
                const auto side=k1::materials::sub(particles.vertices[i].position,particles.vertices[i+1].position);
                if(k1::materials::dot(side,side)>2.25f) ++wide;
            }
            check(wide>0 && wide<80);
        }
        if(name=="v_mndeadfall_1") check(scene.indices.empty() && draw("activate",4,120));
        check(!draw("activate",20,120));
    }
}
} // namespace

void test_geometry() {
    textures();
    animation();
    camera_collision();
    {
        using namespace k1;
        Position eye{0,-3,1.8f}, focus{0,0,1.2f};
        check(companion_visibility(eye,focus,{0,-1.3f,0},1.8f)<.01f);
        check(companion_visibility(eye,focus,{0,0,0},1.8f)<.01f);
        check(companion_visibility(eye,focus,{.9f,-1.3f,0},1.8f)==1.f);
        check(companion_visibility(eye,focus,{0,-1.3f,4},1.8f)==1.f);
        check(companion_visibility(eye,focus,{0,-1.3f,-3},1.8f)==1.f);
        check(companion_visibility(eye,focus,{0,-4,0},1.8f)==1.f);
        check(companion_visibility(eye,focus,{0,1,0},1.8f)==1.f);
        check(companion_visibility(eye,eye,{0,-3,0},1.8f)==1.f);
        Instance a,b;
        a.origin={0,-1.3f,0};b.origin={.5f,-1.3f,0};
        a.field.opacity=.8f;b.field.opacity=.4f;
        {
            PartySightline draw;
            draw.apply(a,eye,focus,1.8f);draw.apply(b,eye,focus,1.8f);
            check(!a.visible&&b.visible&&b.field.opacity>0&&b.field.opacity<.4f);
        }
        check(a.visible&&b.visible&&a.field.opacity==.8f&&b.field.opacity==.4f);
    }
    Data files;
    stub_index(files);
    files.layout("beginlayout\r\n roomcount 2\r\n left 10 5 -3\r\n right -10 4 1\r\n donelayout");
    auto mdl=model();
    Bytes mdx(36);
    f32(mdx,12,1); f32(mdx,28,1);
    files.save("Override/left.mdl",mdl);
    files.save("Override/left.mdx",mdx);
    // Right room uses a second level of indirection for packed indices.
    u32(mdl,header+188,692); u32(mdl,header+192,1); u32(mdl,12+692,730);
    files.save("Override/right.mdl",mdl);
    files.save("Override/right.mdx",mdx);
    const k1::Resources db(files.root);
    const auto scene=k1::load_geometry(db,"scene");
    check(scene.rooms==2 && scene.vertices.size()==6 &&
          scene.indices==std::vector<std::uint32_t>{0,1,2,3,4,5});
    const auto& v=scene.vertices;
    check(v[0].x==11 && v[0].y==7 && v[0].z==-3);
    check(v[1].x==11 && v[1].y==8 && v[2].x==10 && v[2].y==7);
    check(v[3].x==-9 && v[3].y==6 && v[3].z==1);

    for (auto pos : {rootNode+44,header+188,header+260,header+324}) {
        auto invalid=mdl;
        u32(invalid,pos,0xffffffffu);
        files.save("Override/right.mdl",invalid);
        reject(db);
    }
    for (int mode=0; mode<3; ++mode) {
        auto invalid=mdl;
        if (mode==0) u32(invalid,12+276,196); // cyclic tree
        if (mode==1) invalid[12+730]=3; // vertex outside mesh
        if (mode==2) u32(invalid,meshNode+16,0x7fc00000u); // NaN
        files.save("Override/right.mdl",invalid);
        reject(db);
    }
    files.save("Override/right.mdl",mdl);
    files.save("Override/right.mdx",Bytes(35));
    reject(db);
    files.layout("roomcount 50100");
    reject(db);
    files.layout("roomcount 1\n../left 0 0 0");
    reject(db);
}

// Optional private-data test, usable with either the dedicated import pack
// after extraction or a full English GOG 1.03 PC directory.
void test_geometry_pc(const std::filesystem::path& root) {
    const k1::Resources db(root);
    const auto scene=k1::load_geometry(db);
    check(scene.rooms==15 && scene.vertices.size()==169781 && scene.indices.size()==78319*3);
    for (auto index:scene.indices) check(index < scene.vertices.size());
    for (auto p:scene.vertices)
        check(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
    check(scene.surfaces.size()==scene.vertices.size() && scene.sections.size()==502);
    if(fs::exists(root/"TexturePacks"/"swpc_tex_tpa.erf") && fs::exists(root/"data"/"lightmaps.bif")) {
        std::size_t baked=0;
        for(const auto& section:scene.sections) {
            check(scene.textures.count(section.base)>0);
            if(scene.textures.count(section.lightmap)) baked+=section.count;
        }
        check(baked==61916*3 && scene.textures.size()==127 && scene.textures.at("cm_endar").cube);
        check(scene.emitters.size()==12 && scene.lights.size()==134);
        if(fs::exists(root/"rims"/"mainmenu.rim") && fs::exists(root/"rims"/"mainmenudx.rim") &&
           fs::exists(root/"TexturePacks"/"swpc_tex_gui.erf")) {
            const auto title=k1::load_title_scene(db);
            const auto cam=k1::title_camera(title,16.f/9.f);
            check(title.vertices.size()==3816 && title.indices.size()==3618*3);
            check(title.lights.size()==2 && title.emitters.size()==6 && title.textures.count("loadscreen3") &&
                  title.textures.count("innermenu") && title.textures.count("n_darthmalak01"));
            check(std::abs(cam.y+6.11356f)<.001f && std::abs(cam.pitch)<.001f && cam.fov==22.5f);
            const auto& motion=*title.rigs.at(0).motion;
            check(motion.duration("default")==16.f && title.instances.at(0).loop);
            k1::MotionState state;
            std::vector<k1::Bone> start(motion.count()),later(motion.count());
            motion.sample(title.instances[0],0,state,start.data());
            motion.sample(title.instances[0],9,state,later.data());
            float change=0;
            for(std::size_t j=0;j<motion.count();++j)
                change=std::max(change,std::abs(start[j].m[0][3]-later[j].m[0][3]));
            check(change>.01f);
        }
        if(db.has("m01aa",3001) && db.has("m01aa_08c",2016)) {
            check(scene.visibility && scene.visibility->rooms.size()>10);
            const auto seen=scene.visibility->camera({17.44f,20.1f,0},{1,0,0});
            check(!seen[1] && !scene.visibility->actor(seen,{39,130,0}));
            check(scene.visibility->actor(seen,{17,20,-1.3f}) &&
                  scene.visibility->camera({-10000,0,0},{}).all());
        }
        if(db.has("cgbody_light",2002) && db.has("appearance",2017)) {
            for(const auto appearance:{91,92,93,136,137,138}) {
                const auto preview=k1::load_chargen_scene(db,appearance);
                const auto view=k1::chargen_camera(preview,16.f/9.f);
                check(preview.rigs.size()==1 && preview.lights.size()==3 && preview.emitters.size()==2);
                check(std::abs(view.offsetX-.66f)<.001f && view.fov>=20 && view.fov<=30);
                check(preview.rigs.front().motion && preview.rigs.front().motion->duration("pause1")>0);
                for(const auto& section:preview.sections)
                    check(section.base.empty() || preview.textures.count(section.base));
            }
        }
        std::size_t lit=0,casters=0;
        for(const auto& section:scene.sections) if(section.emission.x>.1f) ++lit;
        for(const auto& lamp:scene.lights) if(lamp.shadow) ++casters;
        check(lit>32 && casters>40);
        k1::PointLight sun{{200,-200,200},{1,1,1},2000,1,{},true};
        const auto field=k1::materials::shadow_area({sun},{0,0,1},{0,1,0});
        check(field.slope.x>.9f && field.slope.y<-.9f && field.contains({0,2,0},0));
        check(!field.contains({-20,2,0},0));
        bool animatedLamp=false;
        for(const auto& room:scene.roomMotions) {
            k1::RoomCursor cursor;
            std::vector<k1::Bone> bones(room->motion->count());
            cursor.sample(*room,0,bones.data());
            const auto rest=cursor.state.modifiers;
            cursor.sample(*room,.5f,bones.data());
            for(std::size_t i=0;i<rest.size();++i) {
                const auto after=cursor.state.modifiers[i].color;
                if(rest[i].color.x>=0 && after.x-rest[i].color.x>.4f) animatedLamp=true;
            }
        }
        check(animatedLamp);
        if(db.has("m17mg_camera",2002)) {
            k1::Geometry dashboard;
            k1::append_model(dashboard,db,{"m17mg_camera","","",""},{});
            k1::TextureSource icons(db,true);
            const auto prompt=icons.find("abutton");
            check(prompt.width>0 && dashboard.textures.at("abutton").pixels==prompt.pixels);
            for(const auto& part:dashboard.sections)
                check(part.base.empty() || dashboard.textures.count(part.base));
            const auto& dial=*dashboard.rigs.at(0).motion;
            check(dial.duration("milsecone3")==0 && dial.duration("secone4")==0);
            k1::Instance driving;
            k1::MotionState state;
            std::vector<k1::Bone> transforms(dial.count());
            const auto moved=[&]() {
                dial.sample(driving,.5f,state,transforms.data());
                return std::count_if(transforms.begin(),transforms.end(),[](const auto& b) {
                    return std::abs(b.m[2][3])>95;
                });
            };
            check(moved()==0);
            driving.layers={{"milsecone3",0,true}};
            check(moved()==2);
            driving.layers.push_back({"secone4",0,true});
            check(moved()==4);
            driving.layers.push_back({"s3",.5f,false});
            check(moved()==4);
            bool housing=false,halo=false;
            for(const auto& section:dashboard.sections) {
                const auto& material=state.modifiers.at(section.joint.node);
                if(material.opacity==1 && material.color.x==0) housing=true;
                if(material.opacity==0 && material.color.x==1) halo=true;
            }
            check(housing && halo);
        }
        if(db.has("m12aa_01q",2002)) {
            auto ship=k1::load_geometry(db,"m12aa");
            check(k1::play_room(ship,"M12AA_01Q",9) && !k1::play_room(ship,"m12aa_01q",11));
            unsigned displaced=0;
            for(const auto& room:ship.roomMotions) if(room->name=="m12aa_01q") {
                k1::RoomCursor cursor;
                std::vector<k1::Bone> bones(room->motion->count());
                cursor.sample(*room,1.f,bones.data());
                for(const auto& bone:bones) if(bone.m[2][3]<-10) ++displaced;
                check(room->pose.clip=="scriptloop09" && room->pose.loop);
            }
            check(displaced==8);
        }
        k1::Geometry actor;
        k1::append_model(actor,db,{"pmbam","","pmhc01",""},{});
        check(actor.rigs.front().castsShadow);
        if(db.has("i_mask_012",2002)) {
            k1::Geometry wearing;
            const k1::ModelSpec mask{"pmbam","","pmhc01","","","","i_mask_012"};
            k1::append_model(wearing,db,mask,{});
            const auto& motion=*wearing.rigs.front().motion;
            check(wearing.vertices.size()>actor.vertices.size() && motion.influences().size()==wearing.vertices.size());
            std::vector<k1::Bone> skin(motion.count());
            k1::MotionState state;
            k1::Instance instance;
            instance.clip="pause1";
            motion.sample(instance,0,state,skin.data());
            const auto vertex=actor.vertices.size();
            const auto joint=motion.influences().at(vertex).nodes[0];
            const auto before=skin[joint].point(wearing.vertices.at(vertex));
            instance.headYaw=.4f;
            motion.sample(instance,0,state,skin.data());
            const auto after=skin[joint].point(wearing.vertices.at(vertex));
            check(before.z>1.3f && before.z<2.f && std::hypot(after.x-before.x,after.y-before.y)>.002f);
            // HItem means the head slot. The Dantooine cut puts the mask
            // away without discarding the player's weapon or inventory.
            if(fs::exists(root/"modules"/"danm13_s.rim")) {
                const auto enclave=k1::load_module(root,"danm13",&db);
                const auto trial=k1::load_dialog(enclave,db,"k_player_dialog");
                k1::Cinematic movie;
                movie.prepare(db,trial);
                movie.begin(trial.entries.at(0),enclave);
                movie.perform("PLAYER",false,false,false,.3f,0,instance,&motion);
                check(!instance.hideHands && instance.hideHeadgear);
                motion.sample(instance,.3f,state,skin.data());
                check(state.modifiers.at(joint).opacity==0);
                movie.perform("bystander",false,false,false,.4f,0,instance,&motion);
                check(!instance.hideHands && !instance.hideHeadgear);
                motion.sample(instance,.4f,state,skin.data());
                check(state.modifiers.empty() || state.modifiers.at(joint).opacity!=0);
            }
        }
        check(actor.vertices.size()==1920 && actor.indices.size()==2703*3 && actor.instances.size()==1);
        float high=0;
        for(auto point:actor.vertices) high=std::max(point.z,high);
        check(high>1.7f && high<1.9f);
        k1::append_model(actor,db,{"pmbam","","pmhc01","","w_blstrpstl_001"},{});
        check(k1::model_height(actor,{25,27},25)==high && k1::model_height(actor,{25,27},27)==high);
        if(db.has("lma_water01b",2022)) {
            k1::TextureSource source(db);
            auto water=source.find("lma_water01");
            auto normal=source.find(water.bump);
            check(water.waterAlpha==.75f && water.bump=="lma_water01b" && normal.width==32 &&
                  normal.height==32 && normal.slices==64 && normal.fps==30 && normal.bumpScale==.3f);
        }
        const auto& rig=actor.rigs.at(1);
        check(rig.motion && rig.motion->count()==99 && rig.motion->influences().size()==2118);
        check(std::abs(rig.motion->duration("walk")-1.06667f)<.001f &&
              std::abs(rig.motion->duration("run")-.73333f)<.001f);
        k1::MotionState state;
        std::vector<k1::Bone> rows(rig.motion->count());
        if(db.has("animations",2017)){
            const auto weapon=actor.sections.back().joint.node;
            k1::MotionState sample;
            k1::Instance item;
            for(const auto* clip:{"inject","unlockdr","unlockcntr","disablemine","setmine"}){
                item.clip=clip;
                rig.motion->sample(item,.3f,sample,rows.data());
                check(!sample.modifiers.empty() && sample.modifiers.at(weapon).opacity==0);
            }
            item.clip="pause1";
            rig.motion->sample(item,.4f,sample,rows.data());
            check(sample.modifiers.empty() || sample.modifiers.at(weapon).opacity!=0);
        }
        const auto check_bounds=[](const k1::Geometry& mesh,int actorIndex,const std::vector<k1::Bone>& palette) {
            const auto& body=mesh.rigs.at(actorIndex);
            for(const auto& part:mesh.sections) {
                if(part.object!=actorIndex) continue;
                k1::materials::SkinBounds bounds;
                bounds.build(mesh,part,body);
                k1::Position center;
                float radius=0;
                check(bounds.sample(palette.data(),center,radius) && radius>0);
                for(std::size_t j=part.start;j<part.start+part.count;++j) {
                    const auto index=mesh.indices.at(j);
                    const auto& link=body.motion->influences().at(index-body.first);
                    k1::Position point;
                    for(unsigned k=0;k<4;++k) {
                        const auto v=palette.at(link.nodes[k]).point(mesh.vertices[index]);
                        point=k1::materials::add(point,k1::materials::mul(v,link.weights[k]));
                    }
                    const auto separation=k1::materials::sub(point,center);
                    check(k1::materials::dot(separation,separation)<=radius*radius);
                }
            }
        };
        {
            k1::Instance pose;
            check(k1::script_animation(rig.motion.get(),5,1.25f,2.f,pose) &&
                  pose.clip=="tlknorm" && pose.loop && pose.clipTime==2.5f);
            check(k1::script_animation(rig.motion.get(),104,2,.25f,pose) &&
                  pose.clip=="salute" && !pose.loop && pose.clipTime==.5f);
            check(k1::script_duration(rig.motion.get(),104,2,10)==rig.motion->duration("salute")*.5f);
        }
        {
            k1::Instance pose;
            pose.clip="pause1";pose.clipTime=.5f;
            rig.motion->sample(pose,.5f,state,rows.data());
            const auto straight=rows;
            k1::Position before,after;
            check(rig.motion->anchor("headturn",state,before));
            pose.headYaw=.56f;
            rig.motion->sample(pose,.5f,state,rows.data());
            check(rig.motion->anchor("headturn",state,after));
            check(std::abs(before.z-after.z)<.0001f && before.z>1.3f);
            unsigned changed=0;
            for(std::size_t i=0;i<rows.size();++i)
                if(std::memcmp(&straight[i],&rows[i],sizeof(k1::Bone))) ++changed;
            check(changed>=5 && changed<30);
        }
        for(const auto clip:{"pause1","walk","run","b5a1","dead"}) {
            k1::Instance pose;
            pose.clip=clip;
            pose.clipTime=0;
            rig.motion->sample(pose,1,state,rows.data());
            rig.motion->sample(pose,2,state,rows.data());
            check_bounds(actor,1,rows);
            float height=0;
            for(std::size_t i=0;i<rig.motion->influences().size();++i) {
                const auto& link=rig.motion->influences()[i];
                float z=0,total=0;
                for(unsigned j=0;j<4;++j) {
                    total+=link.weights[j];
                    z+=rows.at(link.nodes[j]).point(actor.vertices.at(rig.first+i)).z*link.weights[j];
                }
                check(std::isfinite(z) && std::abs(total-1)<1.e-5f);
                height=std::max(height,z);
            }
            if(std::string(clip)=="dead") check(height>.15f && height<.45f);
            else check(height>1.5f && height<2.0f);
        }
        if(fs::exists(root/"modules"/"danm14aa_s.rim") && db.has("m14aa",3000)) {
            auto area=k1::load_module(root,"danm14aa",&db);
            k1::Geometry grass;
            k1::apply_environment(grass,db,area);
            check(grass.grass && grass.grass->texture=="lda_grass2" && grass.grass->wind==1 &&
                  grass.textures.count("lda_grass2"));
            std::array<unsigned,4> atlas{};
            for(const auto& patch:grass.grass->patches)
                for(const auto& point:patch.sites) ++atlas.at(point.quadrant);
            check(atlas[0]>1800 && atlas[0]<3000 && atlas[1]>50000 && atlas[2]>8000 && atlas[3]>50000);
            const auto spot=grass.grass->patches.front().sites.front().base;
            k1::materials::Particles stream;
            const k1::Position eye{spot.x,spot.y-3,spot.z+1.5f};
            stream.foliage(*grass.grass,eye,{1,0,0},{0,1,0},.1f);
            check(!stream.vertices.empty() && stream.vertices.size()<=stream.limit);
            const auto rootX=stream.vertices[0].position.x,tipX=stream.vertices[2].position.x;
            stream.foliage(*grass.grass,eye,{1,0,0},{0,1,0},.8f);
            check(stream.vertices[0].position.x==rootX && stream.vertices[2].position.x!=tipX);
            stream.foliage(*grass.grass,{-50000,50000,0},{1,0,0},{0,1,0},1);
            check(stream.vertices.empty());
        }
        if(fs::exists(root/"modules"/"end_m01aa_s.rim") && db.has("m01aa_c01_cam",2002)) {
            const auto area=k1::load_module(root,"end_m01aa",&db);
            check(area.ambient_day_volume==86);
            k1::apply_environment(actor,db,area);
            if(db.has("camerastyle",2017))
                check(actor.environment.fov==55.f && actor.environment.distance==3.2f);
            if(db.has("videoeffects",2017))
                check(actor.environment.video.size()>=3 && actor.environment.video[0].scanNoise &&
                      actor.environment.video[2].tint.x==2.4f);
            const auto dialog=k1::load_dialog(area,db,"m01aa_c01");
            const auto reveal=k1::load_dialog(area,db,"end_room3");
            const auto& fading=reveal.entries.at(0);
            check(fading.fade_type==3 && fading.fade_color==0 && k1::dialog_fade(fading,.4f)==1 &&
                  k1::dialog_fade(fading,.75f)==.5f && k1::dialog_fade(fading,1)==0);
            k1::Cinematic movie;
            movie.prepare(db,dialog);
            check(dialog.animated_cut && dialog.entries.size()==18);
            for(std::size_t shot=0;shot<dialog.entries.size();++shot) {
                movie.begin(dialog.entries[shot],area);
                check(movie.duration()>3.8f && movie.duration()<5.f);
                for(float t:{0.f,movie.duration()*.5f,movie.duration()}) {
                    k1::Instance pose;
                    k1::RoomCamera camera;
                    check(movie.camera(t,camera) && movie.actor("PLAYER",t,pose));
                    check(pose.stunt && !pose.loop && pose.clipTime==t && camera.fov==34.5f);
                    check(std::isfinite(camera.x+camera.y+camera.z+camera.roll+camera.yaw+camera.pitch));
                    rig.motion->sample(pose,t,state,rows.data());
                    if(shot!=9 && shot!=13) continue;
                    check_bounds(actor,1,rows);
                    float highest=-10.f,lowest=10.f;
                    for(std::size_t i=0;i<actor.rigs[0].motion->influences().size();++i) {
                        const auto& link=rig.motion->influences()[i];
                        float z=0;
                        for(unsigned j=0;j<4;++j)
                            z+=rows.at(link.nodes[j]).point(actor.vertices.at(rig.first+i)).z*link.weights[j];
                        highest=std::max(highest,z); lowest=std::min(lowest,z);
                    }
                    if(shot==9) check(highest<-.3f && highest-lowest<.5f);
                    if(shot==13 && t==movie.duration()) check(highest-lowest>1.7f && highest-lowest<1.9f);
                }
            }
            if(fs::exists(root/"lips"/"end_m01aa_loc.mod")) {
                k1::DialogNode line;
                line.voice="nm01aacut101000_";
                line.camera_angle=1;
                movie.begin(line,area);
                check(movie.listener(12,0,1,12)==1);
                k1::Instance companion;
                movie.perform("player",false,false,true,1,.108f,companion,rig.motion.get());
                check(companion.clip=="listen" && !companion.speech.weight);
                companion.clip="pauseinj";
                movie.perform("player",false,false,true,1,.108f,companion,rig.motion.get());
                check(companion.clip=="listeninj");
                movie.perform("npc",true,true,false,1,.108f,companion,rig.motion.get());
                check(companion.clip=="talkinj" && companion.speech.first==2);
                k1::Instance pose;
                movie.perform("npc",true,true,false,1,.108f,pose,rig.motion.get());
                check(pose.clip=="tlknorm" && pose.clipTime==1 && pose.speech.first==2);
                // A long frame may leave body and audio clocks apart.
                // End the speaking motion once the voice has finished.
                movie.perform("npc",true,true,false,3,3,pose,rig.motion.get());
                check(pose.clip=="listen" && !pose.speech.weight);
                movie.perform("npc",true,true,false,.108f,.108f,pose,rig.motion.get());
                pose.speech={};
                k1::MotionState cursor;
                rig.motion->sample(pose,.108f,cursor,rows.data());
                const auto silent=rows;
                check(movie.speak(.108f,pose) && pose.speech.first==2);
                rig.motion->sample(pose,.108f,cursor,rows.data());
                unsigned changed=0;
                for(std::size_t i=0;i<rows.size();++i)
                    if(std::memcmp(&silent[i],&rows[i],sizeof(k1::Bone))) ++changed;
                check(changed>=5 && changed<=12);
                const auto joint=[&](const char* name) {
                    k1::Bone result;
                    check(rig.motion->anchor_transform(name,cursor,result));
                    return result;
                };
                const auto tilt=[&](const char* name) {
                    const auto head=joint("head_g"),face=joint(name);
                    float value=0;
                    for(int i=0;i<3;++i) value+=head.m[i][1]*face.m[i][2];
                    return value;
                };
                // The neutral LIP pose is at frame zero, followed by 15
                // mouth shapes. Shape 2 and shape 3 differ by 2.6 degrees.
                for(unsigned n:{0u,2u,3u}) {
                    pose.speech={std::uint8_t(n),std::uint8_t(n),0,1};
                    rig.motion->sample(pose,.108f,cursor,rows.data());
                    const auto jaw=tilt("f_jaw_g");
                    check(std::abs(jaw-(n==0?0.f:n==2?.051f:.097f))<.002f);
                }
                // The blink and brow channels must survive the LIP overlay.
                pose.clipTime=7.2f;
                rig.motion->sample(pose,7.2f,cursor,rows.data());
                const auto lid=joint("eyellid"),brow=joint("f_mdbrw_g");
                check(std::abs(tilt("eyellid"))>.55f);
                pose.speech={};
                rig.motion->sample(pose,7.2f,cursor,rows.data());
                const auto lid2=joint("eyellid"),brow2=joint("f_mdbrw_g");
                check(!std::memcmp(&lid,&lid2,sizeof(lid)) && !std::memcmp(&brow,&brow2,sizeof(brow)));
                movie.begin(line,area);
                check(movie.listener(37,0,1,12)==12);
                line.animations={{"OWNER",10040}};
                movie.begin(line,area);
                check(movie.listener(12,37,1,12)==37);
                movie.perform("npc",true,true,false,.5f,.108f,pose,rig.motion.get());
                check(pose.clip=="tlkforce" && pose.speech.first==2);
                k1::RoomCamera shot;
                const k1::Movement empty;
                check(movie.conversation(empty,{},1.8f,0,{0,2,0},1.8f,shot));
                if(db.has("dialoganimations",2017)) check(shot.y>1.6f && shot.y<1.7f);
            }
            if(fs::exists(root/"modules"/"ebo_m12aa_s.rim")) {
                const auto ship=k1::load_module(root,"ebo_m12aa",&db);
                const auto gizka=k1::load_dialog(ship,db,"ebo46_gizka");
                const auto sasha=k1::load_dialog(ship,db,"ebo46_sasha");
                check(gizka.entries.at(0).cam_height==.8f && sasha.entries.at(1).target_height==-.15f);
                k1::RoomCamera shot;
                const k1::Movement empty;
                movie.prepare(db,gizka);
                movie.begin(gizka.entries.at(0),ship);
                k1::Instance player;
                movie.perform("PLAYER",false,false,true,.3f,0,player,rig.motion.get());
                check(player.hideHands && !player.hideHeadgear);
                rig.motion->sample(player,.3f,state,rows.data());
                check(state.modifiers.at(actor.sections.back().joint.node).opacity==0);
                check(movie.conversation(empty,{},.6f,0,{0,2,0},1.8f,shot));
                // Gizka adds an elevated eye and its victory gesture
                // pulls the camera back by a further .8 metres.
                check(shot.z>1.3f && shot.pitch<-.6f);
                if(db.has("dialoganimations",2017)) check(shot.y>1.f && shot.pitch>-.73f);
                movie.begin(gizka.replies.at(7),ship,true);
                check(movie.duration()==1);
            }
            if(fs::exists(root/"modules"/"manm26ae_s.rim")) {
                const auto district=k1::load_module(root,"manm26ae",&db);
                const auto exchange=k1::load_dialog(district,db,"man26_firith");
                movie.prepare(db,exchange);
                movie.begin(exchange.replies.at(15),district,true);
                k1::Instance gesture;
                movie.perform("PLAYER",false,true,false,.2f,.2f,gesture,rig.motion.get());
                check(gesture.clip=="persuade" && !gesture.loop &&
                      movie.duration()>=rig.motion->duration("persuade"));
            }
            if(fs::exists(root/"modules"/"end_m01ab_s.rim")) {
                const auto bridge=k1::load_module(root,"end_m01ab",&db);
                const auto carth=k1::load_dialog(bridge,db,"end_carth001");
                check(carth.entries.at(1).camera_effect==-1 && carth.entries.at(3).camera_effect==0);
                k1::RoomCamera shot;
                movie.prepare(db,carth);
                movie.begin(carth.entries.at(3),bridge);
                check(movie.camera(0,shot));
                check(std::abs(shot.yaw-1.6057f)<.001f && std::abs(shot.pitch-.17453f)<.001f &&
                      std::abs(shot.roll)<.001f && shot.near_clip==.2f);
            }
            if(fs::exists(root/"modules"/"ebo_m46ab_s.rim")) {
                const auto prison=k1::load_module(root,"ebo_m46ab",&db);
                const auto exchange=k1::load_dialog(prison,db,"ebo46_rakata2");
                const auto& fade=exchange.entries.at(39);
                check(fade.fade_type==4 && fade.fade_color==0xfefefe &&
                      k1::dialog_fade(fade,6)==0 && k1::dialog_fade(fade,7.5f)==.5f &&
                      k1::dialog_fade(fade,8)==1);
            }
            {
                const auto trask=k1::load_dialog(area,db,"end_trask01");
                k1::Conversation choice{true,55,{74,72}};
                movie.prepare(db,trask);
                movie.begin(trask.entries.at(choice.entry),area);
                check(!movie.response(trask,choice,area,3,4,false));
                check(movie.response(trask,choice,area,5,4,false));
                k1::Instance player;
                movie.perform("player",false,true,false,5,5,player,rig.motion.get());
                check(player.clip=="listen" && player.clipTime==0 && !player.speech.weight);
            }
            if(fs::exists(root/"modules"/"sta_m45ad_s.rim")) {
                const auto summit=k1::load_module(root,"sta_m45ad",&db);
                const auto exchange=k1::load_dialog(summit,db,"sta_firstjedi_co");
                k1::Conversation choice{true,9,{19,18,11,10}};
                movie.prepare(db,exchange);
                movie.begin(exchange.entries.at(choice.entry),summit);
                k1::RoomCamera first,answer;
                check(movie.camera(0,first));
                check(movie.response(exchange,choice,summit,12,10,false));
                check(movie.camera(12,answer));
                check(std::hypot(first.x-answer.x,first.y-answer.y)>.05f &&
                      std::abs(first.yaw-1.22609f)<.001f && std::abs(answer.yaw+1.30725f)<.001f &&
                      std::abs(first.roll)<.001f && std::abs(answer.roll)<.001f);
                k1::Instance listener;
                movie.perform("sta_45darthMalak",true,false,true,12,12,listener,rig.motion.get());
                check(listener.clip=="kdtlksad" && listener.clipTime==12 && !listener.speech.weight);
            }
            std::size_t budget=1024*1024;
            auto track=k1::motion::load_hook(db,"m03mg_tr01","modelhook",budget);
            k1::Bone sample;
            check(k1::motion::duration(track,"track")==48 && k1::motion::sample_hook(track,"track",0,false,sample));
            auto start=sample.point({});
            check(std::abs(start.x-5)<.001f && std::abs(start.z-2)<.001f);
            check(k1::collision_mesh(db,"m03mg_mgo01").size()==36);
            k1::Geometry beast;
            k1::append_model(beast,db,{"c_rancor","","",""},{});
            const auto& motion=*beast.rigs.front().motion;
            check(motion.duration("walk")==motion.duration("cwalk") && motion.duration("walk")>1 &&
                  motion.duration("run")==motion.duration("crun") && motion.duration("die")>2);
            k1::append_models(beast,db,{{{"p_bastilabb","p_bastilabb01","p_bastilah",""},{}},
                                        {{"c_hutt","c_hutt02","",""},{}},
                                        {{"c_drdastro","c_drdastro02","",""},{}},
                                        {{"c_drdwar","c_drdwar03","",""},{}}});
            std::size_t solid[3]{},trim=0;
            for(const auto& section:beast.sections) {
                if(section.object<0 || section.object>2 || section.base.empty()) continue;
                const auto& image=beast.textures.at(section.base);
                if(image.blend!=k1::Blend::Alpha) continue;
                if(section.materialBlend(image)==k1::Blend::Opaque) solid[section.object]+=section.count;
                else if(section.object==1) trim+=section.count;
            }
            check(solid[0]>3000 && solid[1]>3000 && solid[2]>3000 && trim==48*3);
            check(beast.textures.count("c_drdastro02") && beast.textures.count("p_t3m3_01") &&
                  beast.textures.count("c_drdwar03") && beast.textures.count("w_rptnblstr_001"));
            check(!beast.textures.count("c_drdastro01") && !beast.textures.count("c_drdwar01"));
            mine_clips(db);
            const auto& cloth=*beast.rigs.at(1).motion;
            check(cloth.count()==cloth.jointCount()+6 && rig.motion->count()==rig.motion->jointCount());
            const auto run=[&](int hz) {
                k1::MotionState cursor;
                std::vector<k1::Bone> palette(cloth.count());
                std::vector<k1::Position> trace;
                k1::Instance pose;
                pose.clip="run";
                for(int i=0;i<=hz;++i) {
                    float t=float(i)/hz;
                    pose.origin.y=4*t;
                    pose.yaw=.8f*std::sin(4*t);
                    pose.clipTime=t;
                    cloth.sample(pose,t,cursor,palette.data());
                    if(i==hz/2) check_bounds(beast,1,palette);
                    if(i%(hz/30)) continue;
                    for(auto j=cloth.jointCount();j<cloth.count();++j) trace.push_back(palette[j].point({}));
                }
                check(cursor.springs.size()==6 && std::abs(cursor.springs.front().offset.y)>.001f);
                pose.origin.y=100;
                cloth.sample(pose,1.01f,cursor,palette.data());
                for(const auto& panel:cursor.springs) check(k1::materials::dot(panel.offset,panel.offset)==0);
                return trace;
            };
            const auto baseline=run(120);
            for(auto hz:{30,60}) {
                const auto trace=run(hz);
                check(trace.size()==baseline.size());
                for(std::size_t i=0;i<trace.size();++i) {
                    const auto delta=k1::materials::sub(trace[i],baseline[i]);
                    check(k1::materials::dot(delta,delta)<.003f*.003f);
                }
            }
        }
        k1::Geometry props;
        k1::append_models(props,db,{{{"dor_lhr01","","",""},{{20.f,20.12f,-1.275f},1.57079632f}},
                                    {{"plc_footlker","","",""},{{20.f,20.12f,-1.275f}}},
                                    {{"plc_esparksm","","",""},{{20.f,20.12f,-1.275f}}}});
        const auto walk=k1::load_walk(db);
        k1::Movement movement;
        movement.rebuild(props,&db);
        const k1::Position start{15.4248f,20.1215f,-1.275f};
        check(walk.surface(start)==10 && walk.surface({start.x,start.y,4})==-1);
        for(unsigned i=0;i<3;++i) {
            auto p=start;
            auto block=movement.obstacle(props,i);
            check(block.valid()==(i<2));
            movement.blockers={block};
            check(movement.move(walk,p,10,0));
            if(i==0) check(p.x>19.39f && p.x<19.41f);
            if(i==1) check(block.shape && p.x>19.46f && p.x<19.48f);
            if(i==2) check(p.x>25.4f);
        }
        movement.rebuild(scene,&db);
        unsigned contacts=0;
        for(int i=0;i<256;++i) {
            float t=float(i)*.025f;
            auto eye=start; eye.z+=1.38f;
            auto v=movement.camera(eye,{eye.x+std::sin(t)*8,eye.y+std::cos(t)*8,eye.z+.54f});
            check(movement.visible(eye,v));
            if(std::hypot(v.x-eye.x,v.y-eye.y)<7.99f) ++contacts;
        }
        check(contacts>100 && contacts<240);
    }
}
