// Host-only test. The synthetic planes and readback code are never packaged.
#include "RoomView.hpp"
#include "FrameWait.hpp"
#include "geometry.hpp"
#include "animation.hpp"
#include "materials.hpp"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>

using Microsoft::WRL::ComPtr;
using Pixel = std::uint32_t;
// This standalone test has no game reader. The view needs only a stable
// shared identity to recognize the same area after an equipment swap.
struct k1::SceneCache {};

static void need(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

#include "OverlaySmoke.hpp"

// Deliberately use two distinct matrix rows and non-unit weights. Their
// weighted sum is the translation used by the separate instance check.
struct TestMotion final:k1::Motion {
    std::vector<k1::Influence> vertices;
    TestMotion() {
        k1::Influence influence;
        influence.nodes={0,1,0,0};
        influence.weights={.75f,.25f,0,0};
        vertices.assign(4,influence);
    }
    std::size_t count() const noexcept override {return 2;}
    const std::vector<k1::Influence>& influences() const noexcept override {return vertices;}
    float duration(std::string_view) const override {return 1;}
    void sample(const k1::Instance& pose,float,k1::MotionState& state,k1::Bone* out) const override {
        out[0].m[0][3]=-1.f;
        out[1].m[0][3]=-3.8f;
        if(!pose.clip.empty()) {
            out[1].m[0][3]=-1.7f;
            state.modifiers.resize(2);
            state.modifiers[1].opacity=pose.clip=="scriptloop01"?1.f:0.f;
        }
    }
};

static std::vector<Pixel> render(ID3D11Device* device, ID3D11DeviceContext* context, k1::RoomView& view,
                                 k1::RoomCamera camera, UINT w, UINT h,
                                 const std::vector<k1::Instance>* objects=nullptr,bool classic=false) {
    D3D11_TEXTURE2D_DESC t{};
    t.Width = w;
    t.Height = h;
    t.ArraySize = t.MipLevels = t.SampleDesc.Count = 1;
    t.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    t.BindFlags = D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> output, staging;
    ComPtr<ID3D11RenderTargetView> target;
    need(SUCCEEDED(device->CreateTexture2D(&t, nullptr, output.GetAddressOf())), "Test output");
    need(SUCCEEDED(device->CreateRenderTargetView(output.Get(), nullptr, target.GetAddressOf())), "Test RTV");
    t.Usage = D3D11_USAGE_STAGING;
    t.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    t.BindFlags = 0;
    need(SUCCEEDED(device->CreateTexture2D(&t, nullptr, staging.GetAddressOf())), "Test staging texture");
    view.draw(context, target.Get(), w, h, camera,objects,classic);
    context->CopyResource(staging.Get(), output.Get());
    std::vector<Pixel> pixels(w * h);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    need(SUCCEEDED(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)), "Readback");
    for (UINT y = 0; y < h; ++y)
        std::memcpy(&pixels[y * w], static_cast<const unsigned char*>(mapped.pData) + y * mapped.RowPitch, w * sizeof(Pixel));
    context->Unmap(staging.Get(), 0);
    return pixels;
}

// Time completed D3D work on the software device only. All samples use
// the same opaque wall and translucent panel. Resource allocation, first
// frame, full texture readback and presentation are outside
// timing. A single pixel copy and blocking Map finish each batch without
// polling the driver or yielding the thread for a scheduler timeslice.
static void display_probe(ID3D11Device* device,ID3D11DeviceContext* context,k1::RoomView& view){
    using Clock=std::chrono::steady_clock;
    k1::ui::Overlay ui;
    init_overlay(device,ui);
    for(UINT h:{720u,1080u,1440u,2160u}){
        const UINT w=h/9*16;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> output,staging,pixel;
        ComPtr<ID3D11RenderTargetView> target;
        need(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&output)),"Timing texture");
        need(SUCCEEDED(device->CreateRenderTargetView(output.Get(),nullptr,&target)),"Timing target");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        need(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&staging)),"Timing readback");
        desc.Width=desc.Height=1;
        need(SUCCEEDED(device->CreateTexture2D(&desc,nullptr,&pixel)),"Completion texture");
        auto finish=[&](){
            const D3D11_BOX box{w/2,h/2,0,w/2+1,h/2+1,1};
            context->CopySubresourceRegion(pixel.Get(),0,0,0,0,output.Get(),0,&box);
            D3D11_MAPPED_SUBRESOURCE tiny{};
            need(SUCCEEDED(context->Map(pixel.Get(),0,D3D11_MAP_READ,0,&tiny)),"Frame completion");
            context->Unmap(pixel.Get(),0);
        };
        const auto wide=render(device,context,view,{},w,h);
        k1::DisplayMode mode;
        mode.width=w;mode.height=h;
        bind_overlay(ui,output.Get(),mode.ui_dpi());
        for(bool classic:{false,true}){
            mode.classic=classic;
            auto draw=[&](bool paused,bool away=false){
                k1::RoomCamera camera{};
                if(away)camera.yaw=3.14159265f;
                view.draw(context,target.Get(),w,h,camera,nullptr,classic,paused);
            };
            auto verify=[&](bool away){
                context->CopyResource(staging.Get(),output.Get());
                D3D11_MAPPED_SUBRESOURCE pixels{};
                need(SUCCEEDED(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&pixels)),"Read frame");
                const UINT inset=classic?w/8:0;
                bool ok=true;
                for(UINT y=0;y<h;++y){
                    const auto row=reinterpret_cast<const Pixel*>(
                        static_cast<const unsigned char*>(pixels.pData)+pixels.RowPitch*y);
                    if(away)ok=ok&&row[w/2]!=wide[y*w+w/2];
                    else ok=ok&&!std::memcmp(row+inset,wide.data()+y*w+inset,(w-2*inset)*sizeof(Pixel));
                    if(classic)ok=ok&&row[0]!=wide[y*w]&&row[w-1]!=wide[y*w+w-1];
                }
                context->Unmap(staging.Get(),0);
                need(ok,"Framing, pause background or resume mismatch");
            };
            auto median=[&](bool paused,bool menu){
                auto compose=[&](){
                    draw(paused);
                    if(!menu)return;
                    ui.d2->BeginDraw();
                    ui.begin_ui(mode);
                    ui.pause_choices("Northern station",1,"Slot 5",true,true);
                    ui.label(1000,314,38,k1::ui::paper,"Test character",750);
                    ui.label(1000,387,28,k1::ui::mint,"Level 15       112000 XP",750);
                    ui.status_line("","Display test");
                    ui.finish_ui();
                    k1::ui::check(ui.d2->EndDraw());
                };
                compose();compose();finish();
                std::array<double,7> samples{};
                constexpr int batch=4;
                for(auto& sample:samples){
                    const auto start=Clock::now();
                    for(int i=0;i<batch;++i)compose();
                    finish();
                    sample=std::chrono::duration<double,std::milli>(Clock::now()-start).count()/batch;
                }
                std::sort(samples.begin(),samples.end());
                return samples[samples.size()/2];
            };
            const auto scene=median(false,false);
            verify(false);
            const auto redraw=median(false,true);
            const auto pause=median(true,true);
            // Simulate an overlay overwriting the backbuffer. Change the
            // camera to prove pause reuses the original image, then resume.
            const float green[4]={0,1,0,1};
            context->ClearRenderTargetView(target.Get(),green);
            draw(true,true);verify(false);
            draw(false,true);verify(true);
            std::printf("WARP probe %ux%u %s live %.3f ms menu-redraw %.3f ms menu-reuse %.3f ms (median of 7 x 4)\n",
                        w,h,classic?"4:3":"16:9",scene,redraw,pause);
        }
        ui.d2->SetTarget(nullptr);
    }
}

// Measure the actual Windows wait path separately from drawing and DXGI.
// The host can be preempted, so only early wakeups fail the check.
static void wait_probe(){
    using Wait=k1::FrameWait;
    for(unsigned hz:{60u,120u}){
        for(bool request:{false,true}){
            Wait wait(request);
            k1::FramePacer pacing;
            std::array<long long,60> late{};
            const auto start=Wait::now();
            wait.until(pacing.schedule(start,hz));
            for(auto& delay:late){
                const auto due=pacing.schedule(Wait::now(),hz);
                wait.until(due);
                delay=Wait::now()-due;
                need(delay>=0,"Frame wait returned early");
            }
            const auto elapsed=Wait::now()-start;
            std::sort(late.begin(),late.end());
            std::printf("Frame wait %u target %s %.2f ticks/s p95 late %.3f ms worst %.3f ms (no GPU or Present)\n",
                hz,wait.precise()?"precise":"standard",6.0e10/elapsed,late[56]/1.0e6,late.back()/1.0e6);
        }
    }
}

int wmain(int argc, wchar_t** argv) try {
    need(argc == 2, "Pass the unpacked package root");
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    need(SUCCEEDED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
             nullptr, 0, D3D11_SDK_VERSION, device.GetAddressOf(), nullptr, context.GetAddressOf())), "WARP unavailable");

    wait_probe();
    overlay_test(device.Get(),context.Get());

    // An asymmetrical near panel to the right and a larger, farther wall.
    k1::Geometry mesh;
    mesh.vertices = {{.1f,2,-.8f},{1.3f,2,-.8f},{1.3f,2,.8f},{.1f,2,.8f},
                     {-9,6,-6},{9,6,-6},{9,6,6},{-9,6,6}};
    mesh.indices = {0,1,2, 0,2,3, 4,5,6, 4,6,7};
    k1::RoomView view;
    auto frame = [&](k1::RoomCamera camera = {}, UINT w = 240, UINT h = 160) {
        return render(device.Get(), context.Get(), view, camera, w, h);
    };
    view.load(device.Get(), argv[1], mesh);
    const auto first = frame();
    std::printf("Depth probe %08x %08x %08x\n",first[80*240+60],first[80*240+180],first.front());
    need(first[80*240+60] != first[80*240+180], "Flat room output");
    auto behind = frame({0,0,0,3.14159265f,0});
    need(behind.front() != first.front() && (behind.front() >> 24) == 255 &&
         std::all_of(behind.begin(), behind.end(), [&](Pixel p){ return p == behind.front(); }), "Camera or clear");
    std::rotate(mesh.indices.begin(), mesh.indices.begin() + 6, mesh.indices.end());
    view.load(device.Get(), argv[1], mesh);
    need(first == frame(), "Depth depends on triangle order");
    mesh.indices.resize(6);
    view.load(device.Get(), argv[1], mesh);
    const auto wall = frame();
    need(first[80*240+60] == wall[80*240+60] && first[80*240+180] != wall[80*240+180], "Panel mirrored or missing");
    (void)frame({}, 173, 101);
    need(wall == frame(), "Resize round trip");
    // A BC1 red wall sampled through a quarter-intensity baked lightmap.
    // Put a half-transparent BC3 blue object in front and move it left.
    auto& red=mesh.textures["red"];
    red.width=red.height=4;
    red.format=k1::PixelFormat::BC1;
    red.pixels={0,248,0,0,0,0,0,0};
    auto& light=mesh.textures["lm"];
    light.width=light.height=1;
    light.pixels={64,64,64,255};
    auto& blue=mesh.textures["blue"];
    blue.width=blue.height=4;
    blue.format=k1::PixelFormat::BC3;
    blue.blend=k1::Blend::Alpha;
    blue.pixels={128,0,0,0,0,0,0,0,31,0,0,0,0,0,0,0};
    mesh.indices.insert(mesh.indices.end(),{0,1,2,0,2,3});
    mesh.surfaces.resize(mesh.vertices.size());
    mesh.sections={{0,6,"red","lm"},{6,6,"blue","lm",{1,1,1},0}};
    mesh.instances.resize(1);
    mesh.environment.video.push_back({{1,1,1},0,false});
    view.load(device.Get(),argv[1],mesh);
    display_probe(device.Get(),context.Get(),view);
    const auto layered=frame();
    const auto redPixel=layered[80*240+60],mixPixel=layered[80*240+180];
    std::printf("Material probe %08x %08x\n",redPixel,mixPixel);
    need((redPixel&0x00ffffffu)==0x00800000u,"BC1 or baked lightmap sample");
    need(((mixPixel>>16)&255)>=63 && ((mixPixel>>16)&255)<=65 &&
         (mixPixel&255)>=63 && (mixPixel&255)<=65,"BC3 alpha depth pass");
    {
        auto split=mesh;
        split.sections={{0,3,"red","lm"},{3,3,"red","lm"},mesh.sections.back()};
        view.load(device.Get(),argv[1],split);
        need(frame()==layered,"Joined adjacent opaque sections");
        split.sections[1].tint={.5f,1,1};
        view.load(device.Get(),argv[1],split);
        const auto tinted=frame();
        need(((tinted[80*240+60]>>16)&255)==64 && tinted[80*240+180]==mixPixel,
             "Merged opaque sections with different tint");
    }
    {
        auto room=mesh;
        room.sections[1].object=-1;
        room.sections[1].solidSkin=true;
        k1::RoomCamera placed;
        placed.y=1.4f;
        placed.inset=true;
        const auto sample=[&](const k1::RoomCamera& lens){return frame(lens)[80*240+180]&0xffffffu;};
        view.load(device.Get(),argv[1],room);
        need(sample(placed)==0x80u,"Inset camera removed a front wall");
        std::reverse(room.indices.begin()+6,room.indices.end());
        view.load(device.Get(),argv[1],room);
        need(sample(placed)==0x800000u,"Inset camera looking at a wall interior");
        placed.inset=false;
        need(sample(placed)==0x80u,"Two-sided exploration geometry");
        placed.inset=true;
        room.sections[1].object=0;
        view.load(device.Get(),argv[1],room);
        need(sample(placed)==0x80u,"Inset camera clipped an actor");
    }
    // The same BC3 material can mask a solid body or shade a sheer panel.
    mesh.sections[1].solidSkin=true;
    view.load(device.Get(),argv[1],mesh);
    need((frame()[80*240+180]&0x00ffffffu)==0x00000080u,"Solid character depth");
    mesh.sections[1].solidSkin=false;
    view.load(device.Get(),argv[1],mesh);
    need(frame()==layered,"Translucent panel after skin update");
    mesh.instances.front().field={"lm",{0,1,0},1,.2f};
    const auto shield=render(device.Get(),context.Get(),view,{},240,160,&mesh.instances);
    need((shield[80*240+180]&0x00ff00u)>0 && shield[80*240+60]==redPixel,"Shield layer");
    mesh.instances.front().field={};
    mesh.instances.front().bursts.push_back({"fx_laser_01",{0,5,0},{0,5.6f,0},{1,.4f,.2f},.12f,1});
    const auto flash=render(device.Get(),context.Get(),view,{},240,160,&mesh.instances);
    need(((flash[80*240+120]>>16)&255)>140 && flash[80*240+60]==redPixel,"Moving weapon light");
    mesh.instances.front().bursts.clear();
    k1::RoomCamera preview;
    preview.offsetX=-.5f;
    const auto recentered=frame(preview);
    need(recentered[80*240+120]==mixPixel && recentered[80*240+170]==redPixel,"Preview lens shift");
    k1::RoomCamera monitor;
    monitor.effect=0;
    const auto filtered=frame(monitor);
    const auto filteredClassic=render(device.Get(),context.Get(),view,monitor,240,160,nullptr,true);
    for(int y=0;y<160;++y)
        need(!std::memcmp(filtered.data()+y*240+30,filteredClassic.data()+y*240+30,180*sizeof(Pixel)),
             "Classic monitor changed visible pixels");
    const auto grey=filtered[80*240+60]&0xffffffu;
    need(grey==0x262626u && frame()==layered,"Video effect or restoration");
    // Exercise the console target sizes on the same view. The color filter
    // must release its larger target when returning to direct rendering.
    need((frame(monitor,3840,2160)[1080*3840+960]&0xffffffu)==grey,"4K monitor");
    need(frame({},1920,1080)[540*1920+480]==redPixel,"4K to 1080p resize");
    need(frame({},2560,1440)[720*2560+640]==redPixel && frame()==layered,"1440p resize");
    mesh.environment.fogFar=4;
    mesh.environment.fog={0,1,0};
    view.load(device.Get(),argv[1],mesh);
    need((frame()[80*240+60]&0xffffffu)==0x00ff00u,"Area fog");
    mesh.environment={};
    view.load(device.Get(),argv[1],mesh);
    mesh.instances.front().origin.x=-1.7f;
    auto moved=render(device.Get(),context.Get(),view,{},240,160,&mesh.instances);
    need(moved[80*240+60]==mixPixel && moved[80*240+180]==redPixel,"Instance transform");
    mesh.instances.front().visible=false;
    auto hidden=render(device.Get(),context.Get(),view,{},240,160,&mesh.instances);
    need(hidden[80*240+60]==redPixel && hidden[80*240+180]==redPixel,"Hidden model");
    mesh.instances.front()={};
    mesh.rigs.push_back({0,std::make_shared<TestMotion>()});
    mesh.sections[1].joint={0,1};
    view.load(device.Get(),argv[1],mesh);
    auto skinned=frame();
    need(skinned[80*240+60]==mixPixel && skinned[80*240+180]==redPixel,"Weighted joint transform");
    mesh.instances.front().clip="hide";
    auto disabled=render(device.Get(),context.Get(),view,{},240,160,&mesh.instances);
    need(disabled==hidden,"Animated actor opacity");
    mesh.instances.front().clip.clear();
    auto room=std::make_shared<k1::RoomMotion>();
    room->motion=mesh.rigs[0].motion;
    room->pose.clip="scriptloop01";
    mesh.rigs.clear();
    mesh.roomMotions.push_back(room);
    mesh.sections[1].object=-1;
    mesh.sections[1].joint={1,1};
    view.load(device.Get(),argv[1],mesh);
    const auto shifted=frame();
    need(shifted[80*240+60]==mixPixel && shifted[80*240+180]==redPixel,"Room joint placement");
    room->pose.clip="scriptloop02";
    ++room->revision;
    const auto changed=frame();
    need(changed[80*240+60]==redPixel && changed[80*240+180]==redPixel,"Room animation switch");
    mesh.roomMotions.clear();
    mesh.sections[1].joint={};
    {
        // An opaque checker seen far below texel scale must average to
        // half red. If the file already has a custom green mip, use it.
        auto scene=mesh;
        scene.sections[1].opacity=0;
        scene.sections[0].base="checker";
        scene.sections[0].lightmap="";
        auto& checker=scene.textures["checker"];
        checker.width=checker.height=32;
        for(unsigned y=0;y<32;++y) for(unsigned x=0;x<32;++x)
            checker.pixels.insert(checker.pixels.end(),{std::uint8_t(((x^y)&1)*255),0,0,255});
        scene.surfaces[5].u=scene.surfaces[6].u=1024;
        scene.surfaces[6].v=scene.surfaces[7].v=1024;
        view.load(device.Get(),argv[1],scene);
        const auto reduced=frame();
        for(unsigned x=32;x<208;++x) {
            const auto redLevel=(reduced[80*240+x]>>16)&255;
            need(redLevel>=126 && redLevel<=129,"Missing mip shimmer");
        }
        checker.levels=2;
        for(unsigned i=0;i<16*16;++i) checker.pixels.insert(checker.pixels.end(),{0,255,0,255});
        view.load(device.Get(),argv[1],scene);
        need((frame()[80*240+60]&0xffffffu)==0xff00u,"Authored mips replaced");
    }
    {
        auto scene=mesh;
        auto& cloth=scene.textures["cloth"];
        cloth.width=cloth.height=1;
        cloth.pixels={255,217,173,255};
        scene.sections[1].base="cloth";
        scene.sections[1].lightmap="";
        scene.sections[1].object=0;
        scene.lights.push_back({{.9f,1.6f,0},{1,1,1},10,3});
        view.load(device.Get(),argv[1],scene);
        const auto lit=frame()[80*240+180];
        const auto r=(lit>>16)&255,g=(lit>>8)&255,b=lit&255;
        std::printf("Actor highlight probe %08x\n",lit);
        need(r>=235 && r<255 && g+20<r && b+20<g && b>140,"Overlit character lost diffuse detail");
    }
    {
        // A pale surface in blue daylight. Multiplying without limiting
        // the highlight would clamp all channels to the same white value.
        auto scene=mesh;
        auto& tile=scene.textures["tile"];
        tile.width=tile.height=1;
        tile.pixels={222,217,205,255};
        scene.textures["lm"].pixels={180,205,216,255};
        scene.sections[0].base="tile";
        view.load(device.Get(),argv[1],scene);
        const auto daylight=frame()[80*240+60];
        const auto r=(daylight>>16)&255,g=(daylight>>8)&255,b=daylight&255;
        std::printf("Daylight probe %08x\n",daylight);
        need(r>=207 && r<=211 && g>=231 && g<=235 && b>=229 && b<=233,"Lightmap highlight detail");
    }
    {
        // Top-down view of a suspended panel and its shadow, displaced
        // along the ceiling-light direction on a lightmapped floor.
        auto scene=mesh;
        scene.vertices={{-.2f,-.2f,1.5f},{.2f,-.2f,1.5f},{.2f,.2f,1.5f},{-.2f,.2f,1.5f},
                        {-6,-6,0},{6,-6,0},{6,6,0},{-6,6,0}};
        scene.sections[1].object=0;
        scene.rigs.push_back({0,{},"panel",1.5f,true});
        scene.environment.shadowOpacity=1;
        view.load(device.Get(),argv[1],scene);
        const k1::RoomCamera overhead{0,0,4,0,-1.5707963f};
        auto projected=frame(overhead);
        auto cropped=render(device.Get(),context.Get(),view,overhead,240,160,nullptr,true);
        for(int y=0;y<160;++y)
            need(!std::memcmp(projected.data()+y*240+30,cropped.data()+y*240+30,180*sizeof(Pixel)),
                 "Pillarbox cropped the character shadow map");
        const auto at=68*240+139;
        const auto shadowRed=(projected[at]>>16)&255;
        scene.instances[0].visible=false;
        auto clearFloor=render(device.Get(),context.Get(),view,overhead,240,160,&scene.instances);
        std::printf("Actor shadow %08x %08x\n",projected[at],clearFloor[at]);
        need(shadowRed>24 && shadowRed<80 && clearFloor[at]==redPixel,"Actor shadow map");
        scene.instances[0].visible=true;
        auto& veil=scene.textures["veil"];
        veil.width=2;veil.height=1;
        veil.blend=k1::Blend::Cutout;veil.clamp=true;
        veil.pixels={255,255,255,0,255,255,255,255};
        scene.sections[1].base="veil";
        scene.surfaces[1].u=scene.surfaces[2].u=1;
        view.load(device.Get(),argv[1],scene);
        const auto perforated=frame(overhead);
        std::printf("Cutout shadow %08x %08x\n",perforated[at-3],perforated[at+3]);
        need(perforated[at-3]==redPixel && ((perforated[at+3]>>16)&255)<80,"Shadow ignored texture mask");
        scene.instances[0].origin={-6.5f*.42f,-6.5f*.25f,6.5f};
        const auto upper=render(device.Get(),context.Get(),view,overhead,240,160,&scene.instances);
        need(upper[at+3]==redPixel,"Shadow leaked through a distant deck");
        scene.instances[0].origin={};
        scene.sections[0].emission={1,0,0};
        view.load(device.Get(),argv[1],scene);
        need((frame(overhead)[at+3]&0xffffffu)==0xff0000u,"Self-illumination");
    }
    {
        auto equipment=mesh;
        std::rotate(equipment.vertices.begin(),equipment.vertices.begin()+4,equipment.vertices.end());
        for(auto& i:equipment.indices) i^=4u;
        equipment.sections[1].object=0;
        equipment.rigs.push_back({4,{}});
        equipment.cache=std::make_shared<k1::SceneCache>();
        view.load(device.Get(),argv[1],equipment);
        need(frame()==layered,"Equipment base scene");
        for(UINT i=4;i<8;++i) equipment.vertices[i].x-=1.7f;
        view.load(device.Get(),L"unused-on-update",equipment);
        const auto replaced=frame();
        need(replaced[80*240+60]==mixPixel && replaced[80*240+180]==redPixel,
             "Actor buffer update over retained room geometry");
    }
    mesh.sections[1].opacity=0;
    auto& green=mesh.textures["green"];
    green.width=green.height=1;
    green.pixels={0,255,0,255};
    auto plants=std::make_shared<k1::Grass>();
    plants->texture="green";
    plants->size=.6f;
    plants->patches.push_back({0,1,{{{0,1,-.28f},0}}});
    mesh.grass=plants;
    view.load(device.Get(),argv[1],mesh);
    const auto grass=frame();
    need((grass[80*240+120]&0xffffffu)==0x00ff00u && grass[80*240+60]==redPixel,
         "Grass atlas and depth");
    mesh.grass.reset();
    k1::Emitter spark;
    spark.origin={0,1,0};
    spark.texture="green";
    spark.start.color=spark.mid.color=spark.end.color={1.f,1.f,1.f};
    spark.single=true;
    spark.life=1;
    spark.start.size=spark.mid.size=spark.end.size=.2f;
    mesh.emitters.push_back(spark);
    view.load(device.Get(),argv[1],mesh);
    auto effect=frame();
    k1::materials::Particles check;
    check.draw(mesh.emitters,mesh.instances,{},{1,0,0},{0,0,1},{0,1,0},.01f);
    need(check.vertices.size()==6,"Missing particle vertices");
    const auto& rgba=check.vertices.front().color.weights;
    std::printf("Particle colors %.3f %.3f %.3f %.3f\n",rgba[0],rgba[1],rgba[2],rgba[3]);
    mesh.sections[0].base="green";
    mesh.sections[0].lightmap="";
    mesh.emitters[0].texture="red";
    view.load(device.Get(),argv[1],mesh);
    const auto reversed=frame();
    std::printf("Reversed probe (red sprite, green wall) %08x %08x\n",
                reversed[80*240+120],reversed[80*240+60]);
    std::printf("Particle probe %08x %08x %08x (%u changed, %u green)\n",effect[80*240+120],effect[80*240+123],
                effect[80*240+60],static_cast<UINT>(std::count_if(effect.begin(),effect.end(),
                    [&](Pixel p){return p!=redPixel;})),
                static_cast<UINT>(std::count_if(effect.begin(),effect.end(),[](Pixel p){return (p&0xff00u)>0;})));
    need((effect[80*240+120]&0xffffffu)==0x00ff00u,"Particle billboard");
    need(effect[80*240+60]==redPixel,"Invisible transition surface");
    view.reset();
    need(!view.ready(), "Device release");
    std::puts("D3D11 WARP passed shaders, depth, handedness, yaw, resize, BC1/3, lightmap, alpha, shield, weapon light, transform, visibility, skinning, animations, shadows, self-illumination, fog, monitor, actor updates, foliage, particles and reset.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "Room smoke failed: %s\n", e.what());
    return 1;
}
