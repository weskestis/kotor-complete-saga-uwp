// SPDX-License-Identifier: GPL-3.0-or-later
// Native x64 CoreWindow host. LocalState is private to this package.
#include "session.hpp"
#include "control.hpp"
#include "sightline.hpp"
#include "chargen.hpp"
#include "cinematic.hpp"
#include "picture.hpp"
#include "Playback.hpp"
#include "profile.hpp"
#include "display.hpp"
#include <thread>
#include "install.hpp"
#include <atomic>
#include "pack.hpp"
#include "save.hpp"
#include "save_slots.hpp"
#include "RoomView.hpp"
#include "runtime_log.hpp"
#include <Windows.h>
#include <collection.h>
#include <wrl/client.h>
#include <dxgi1_3.h>
#include <d3d11.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <algorithm>
#include <cmath>
#include <chrono>
#include <future>
#include <memory>
#include <map>
#include <stdexcept>
#include <string>

using Microsoft::WRL::ComPtr;
using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Activation;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::Foundation;
using namespace Windows::Gaming::Input;
using namespace Windows::Storage;
using namespace Windows::UI::Core;
namespace fs = std::filesystem;
namespace {
constexpr unsigned W=1920, H=1080;
constexpr unsigned paper=0xe5f0f4, dim=0x92adbd, mint=0x63e2cd, gold=0xffc279, bg=0x071424;
void check(HRESULT h) { if (FAILED(h)) throw Platform::Exception::CreateException(h); }
using std::to_string;
using std::string;
string sign(int v) { return (v>0?"+":"")+to_string(v); }
std::wstring wide(const string& s) {
    const int n=MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,nullptr,0);
    if(n<2) return L"";
    std::wstring u(n,L'\0');
    MultiByteToWideChar(CP_UTF8,0,s.c_str(),-1,&u[0],n);
    u.pop_back();
    return u;
}
struct Screen {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID2D1DeviceContext> d2;
    ComPtr<IDWriteFactory> fonts;
    ComPtr<ID2D1SolidColorBrush> brush;
    std::map<int,ComPtr<IDWriteTextFormat>> formats;
    k1::RoomView rooms;
    k1::DisplayMode display;
    void bind_target() {
        ComPtr<ID3D11Texture2D> back;
        ComPtr<IDXGISurface> surface;
        check(chain->GetBuffer(0,IID_PPV_ARGS(&back)));
        check(dev->CreateRenderTargetView(back.Get(),nullptr,&target));
        check(back.As(&surface));
        const float dpi=display.ui_dpi();
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),dpi,dpi);
        ComPtr<ID2D1Bitmap1> bitmap;
        check(d2->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap));
        d2->SetTarget(bitmap.Get());
        // Coordinates stay at 1920 x 1080 DIPs. Text is rasterized natively.
        d2->SetDpi(dpi,dpi);
    }
    void unbind(){
        d2->SetTarget(nullptr);
        ctx->ClearState();
        target.Reset();
        ctx->Flush();
    }
    void mode(k1::DisplayMode desired){
        if(display.width!=desired.width){
            unbind();
            check(chain->ResizeBuffers(0,desired.width,desired.height,DXGI_FORMAT_UNKNOWN,0));
            display=desired;
            bind_target();
        }else display=desired;
    }
    explicit Screen(CoreWindow^ window) {
        D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
        check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels,2,D3D11_SDK_VERSION,dev.GetAddressOf(),nullptr,ctx.GetAddressOf()));
        ComPtr<IDXGIDevice> dx;
        ComPtr<IDXGIAdapter> adapter;
        ComPtr<IDXGIFactory2> factory;
        check(dev.As(&dx));
        check(dx->GetAdapter(&adapter));
        check(adapter->GetParent(IID_PPV_ARGS(&factory)));
        DXGI_SWAP_CHAIN_DESC1 sc{};
        sc.Width=W; sc.Height=H; sc.Format=DXGI_FORMAT_B8G8R8A8_UNORM; sc.SampleDesc.Count=1;
        sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT; sc.BufferCount=2;
        sc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; sc.Scaling=DXGI_SCALING_STRETCH;
        sc.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
        check(factory->CreateSwapChainForCoreWindow(dev.Get(),reinterpret_cast<IUnknown*>(window),&sc,nullptr,&chain));
        ComPtr<IDXGIDevice1> queue;
        if(SUCCEEDED(dev.As(&queue)))queue->SetMaximumFrameLatency(1);
        ComPtr<ID2D1Factory1> f;
        ComPtr<ID2D1Device> device;
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,f.GetAddressOf()));
        check(f->CreateDevice(dx.Get(),&device));
        check(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2));
        bind_target();
        check(d2->CreateSolidColorBrush(D2D1::ColorF(paper),&brush));
        check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(fonts.GetAddressOf())));
    }
    void fill(float x,float y,float w,float h,unsigned c,float a=1.f) {
        brush->SetColor(D2D1::ColorF(c,a));
        d2->FillRectangle(D2D1::RectF(x,y,x+w,y+h),brush.Get());
    }
    void label(float x,float y,int size,unsigned color,const string& s,float width=1580) {
        auto& fmt=formats[size];
        if (!fmt) {
            check(fonts->CreateTextFormat(L"Segoe UI",nullptr,size>=32?DWRITE_FONT_WEIGHT_SEMI_BOLD:DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"en-US",&fmt));
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        brush->SetColor(D2D1::ColorF(color));
        const auto u=wide(s);
        d2->DrawText(u.data(),static_cast<UINT32>(u.size()),fmt.Get(),
                     D2D1::RectF(x,y,x+width,y+size*1.7f),brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    ComPtr<ID2D1Bitmap1> video;
    UINT videoW=0,videoH=0;
    void film(const k1::media::Picture& frame) {
        d2->Clear(D2D1::ColorF(0u));
        if(!video||videoW!=frame.width||videoH!=frame.height){
            video.Reset();
            videoW=frame.width;videoH=frame.height;
            auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                 D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
            check(d2->CreateBitmap(D2D1::SizeU(videoW,videoH),nullptr,0,&props,video.GetAddressOf()));
        }
        check(video->CopyFromMemory(nullptr,frame.bgra.data(),videoW*4));
        float scale=std::min(float(W)/videoW,float(H)/videoH);
        float x=(W-videoW*scale)/2,y=(H-videoH*scale)/2;
        auto box=D2D1::RectF(x,y,W-x,H-y);
        d2->DrawBitmap(video.Get(),&box,1,D2D1_INTERPOLATION_MODE_LINEAR,nullptr,nullptr);
    }
    struct TextBox {
        ComPtr<IDWriteTextLayout> layout;
        float pixels=0;
    };
    std::map<std::pair<int,string>,TextBox> layouts;
    float scroll_offset=0,scroll_by=0;
    string scrolling;
    TextBox measure(int size,const string& text,float width){
        if(text.empty())return {};
        const auto key=std::make_pair(size*10000+int(width),text);
        if(auto it=layouts.find(key);it!=layouts.end())return it->second;
        if(layouts.size()>=96)layouts.clear();
        auto& fmt=formats[-size];
        if(!fmt){
            check(fonts->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"en-US",&fmt));
            check(fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP));
        }
        auto u=wide(text);
        auto& box=layouts[key];
        check(fonts->CreateTextLayout(u.data(),static_cast<UINT32>(u.size()),fmt.Get(),
                                      width,32000.f,box.layout.GetAddressOf()));
        DWRITE_TEXT_METRICS stats{};
        check(box.layout->GetMetrics(&stats));
        box.pixels=std::ceil(stats.height);
        return box;
    }
    void paragraph(float x,float y,int size,unsigned color,const string& s,float width,float height,bool scroll=false){
        if(s.empty())return;
        auto box=measure(size,s,width);
        float offset=0;
        if(scroll){
            if(s!=scrolling){scroll_offset=0;scrolling=s;}
            auto limit=std::max(0.f,box.pixels-height);
            offset=scroll_offset=std::clamp(scroll_offset+scroll_by,0.f,limit);
            if(limit>0){
                float thumb=std::max(12.f,height*height/box.pixels);
                fill(x+width+8,y,3,height,0x294755);
                fill(x+width+7,y+(height-thumb)*offset/limit,5,thumb,mint);
            }
        }
        brush->SetColor(D2D1::ColorF(color));
        d2->PushAxisAlignedClip(D2D1::RectF(x,y,x+width,y+height),D2D1_ANTIALIAS_MODE_ALIASED);
        d2->DrawTextLayout(D2D1::Point2F(x,y-offset),box.layout.Get(),brush.Get());
        d2->PopAxisAlignedClip();
    }
    void centered(float y,int size,unsigned color,const string& s,float center=W/2.f,float width=W-246.f){
        auto& fmt=formats[500+size];
        if(!fmt){
            check(fonts->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
                DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,float(size),L"en-US",&fmt));
            check(fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER));
        }
        auto u=wide(s);
        brush->SetColor(D2D1::ColorF(color));
        d2->DrawText(u.data(),static_cast<UINT32>(u.size()),fmt.Get(),D2D1::RectF(center-width*.5f,y,center+width*.5f,y+58),
            brush.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
    }
    void choice(float x,float y,float w,const string& s,bool focus,bool enabled=true){
        if(focus){fill(x,y,w,54,0x163b4b,.96f);fill(x,y,5,54,mint);}
        label(x+19,y+6,29,enabled?(focus?mint:paper):dim,s,w-32);
    }
    void divider(float x,float y,float width){fill(x,y,width,1,0x406475);}
    void meter(float x,float y,float w,int value,int total,unsigned color){
        fill(x,y,w,8,0x22384b);
        fill(x,y,w*std::clamp(float(value)/std::max(1,total),0.f,1.f),8,color);
    }
    std::unique_ptr<k1::TextureSource> icons;
    std::map<string,ComPtr<ID2D1Bitmap1>> art;
    bool picture(const k1::Resources& db,const string& key,float x,float y,float width,float height,float alpha=1,float reveal=1) {
        if(key.empty()||reveal<=0)return false;
        try {
            if(!icons)icons=std::make_unique<k1::TextureSource>(db,true);
            if(art.size()>96)art.clear();
            auto& image=art[key];
            if(!image){
                if(!icons->has(key))return false;
                auto t=icons->find(key);
                auto b=k1::bitmap_pixels(t);
                auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                     D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
                check(d2->CreateBitmap(D2D1::SizeU(t.width,t.height),b.data(),t.width*4,&props,image.GetAddressOf()));
            }
            // Match the source and destination crop so the curved health
            // and Force gauges stay aligned with their empty backgrounds.
            const auto extent=image->GetSize();
            const float offset=std::clamp(1.f-reveal,0.f,1.f);
            auto box=D2D1::RectF(x,y+offset*height,x+width,y+height);
            auto source=D2D1::RectF(0,offset*extent.height,extent.width,extent.height);
            d2->DrawBitmap(image.Get(),&box,alpha,D2D1_INTERPOLATION_MODE_LINEAR,&source,nullptr);
            return true;
        }catch(const std::exception&){return false;}
    }
    struct MapCache {
        ComPtr<ID2D1Bitmap1> image;
        unsigned width=0,height=0;
        std::uint64_t revision=0;
    } local_map,area_map;
    void reset_maps(){local_map={};area_map={};}
    void map_view(k1::Campaign& game,bool miniView){
        if(!icons)icons=std::make_unique<k1::TextureSource>(*game.db,true);
        auto& frame=game.automap.frame(game,*icons,miniView);
        if(!frame.width||!frame.height||frame.pixels.empty()){
            if(!miniView)label(149,321,30,dim,"No map for this area");
            return;
        }
        auto& cache=miniView?local_map:area_map;
        if(!cache.image||cache.width!=frame.width||cache.height!=frame.height){
            cache.image.Reset();cache.width=frame.width;cache.height=frame.height;cache.revision=0;
            auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
            check(d2->CreateBitmap(D2D1::SizeU(frame.width,frame.height),nullptr,0,&props,cache.image.GetAddressOf()));
        }
        if(!cache.revision||cache.revision!=frame.revision){
            check(cache.image->CopyFromMemory(nullptr,frame.pixels.data(),frame.width*4));
            cache.revision=frame.revision;
        }
        const float scale=miniView?208.f/frame.width:std::min(1000.f/frame.width,621.f/frame.height);
        const float x=miniView?1589.f:171.f,y=miniView?91.f:274.f;
        const float w=scale*frame.width,h=scale*frame.height;
        fill(x-5,y-5,w+10,h+10,0x0d2939,.89f);
        auto box=D2D1::RectF(x,y,x+w,y+h);
        d2->DrawBitmap(cache.image.Get(),&box,miniView?.84f:1.f,D2D1_INTERPOLATION_MODE_LINEAR,nullptr,nullptr);
        int count=0;
        const k1::MapMarker* lead=nullptr;
        for(auto& m:frame.markers){
            if(m.x<0||m.y<0||m.x>1||m.y>1)continue;
            float xx=x+w*m.x,yy=y+h*m.y;
            if(m.party){
                if(m.leader){lead=&m;continue;}
                fill(xx-6,yy-6,12,12,bg);
                fill(xx-4,yy-4,8,8,mint);
            }else if(!miniView){
                ++count;
                fill(xx-11,yy-12,27,28,0x164655);
                label(xx-8,yy-12,18,paper,to_string(count),26);
                if(count<=12)label(1212,272+46.f*(count-1),24,mint,to_string(count)+"     "+m.text,544);
            }else fill(xx-2,yy-2,5,5,paper);
        }
        if(lead){
            // Draw the leader last so that companions can share a map cell
            // without obscuring the current direction.
            const float xx=x+w*lead->x,yy=y+h*lead->y;
            const float degrees=std::atan2(lead->dx,-lead->dy)*57.29578f;
            D2D1_MATRIX_3X2_F previous{};
            d2->GetTransform(&previous);
            const auto turn=D2D1::Matrix3x2F::Rotation(degrees,D2D1::Point2F(xx,yy));
            d2->SetTransform(&turn);
            const bool arrow=picture(*game.db,"mm_barrow",xx-25,yy-25,50,50);
            d2->SetTransform(&previous);
            if(!arrow){
                fill(xx-6,yy-6,12,12,bg);
                fill(xx-4,yy-4,8,8,gold);
                for(int i=0;i<12;++i)fill(xx-2+i*lead->dx,yy-2+i*lead->dy,4,4,gold);
            }
        }
        if(miniView&&!picture(*game.db,"lbl_minimap",x-15,y-15,w+30,h+30))
            fill(x-5,y+h+3,w+10,2,mint,.8f);
    }
    void trim() {
        ctx->ClearState(); ctx->Flush();
        ComPtr<IDXGIDevice3> device;
        if(SUCCEEDED(dev.As(&device))) device->Trim();
    }
};
using Clock=std::chrono::steady_clock;
using k1::Panel;
using k1::Buttons;
struct Lab {
    k1::RuntimeLog log;
    bool pad_seen=false,movie_seen=false,voice_seen=false,audio_warning=false;
    std::unique_ptr<Screen> screen;
    std::unique_ptr<k1::Session> state;
    std::unique_ptr<k1::Chargen> hero;
    std::unique_ptr<k1::Control> play;
    k1::Playback playback;
    k1::Credits credits;
    k1::Profile profile;
    std::unique_ptr<k1::GuiLayout> menu;
    std::unique_ptr<k1::Geometry> opening;
    bool title_drawn=false,model_drawn=false;
    int preview_appearance=-1;
    float preview_yaw=0;
    std::unique_ptr<k1::Geometry> preview;
    std::unique_ptr<k1::GuiIcons> library;
    bool go_title=false,loaded_save=false;
    k1::Cinematic movie;
    std::future<k1::Session> pending;
    fs::path installed=Package::Current->InstalledLocation->Path->Data();
    fs::path local=ApplicationData::Current->LocalFolder->Path->Data();
    fs::path scratch=ApplicationData::Current->TemporaryFolder->Path->Data();
    std::shared_ptr<std::atomic<int>> progress=std::make_shared<std::atomic<int>>(-1);
    string status,clip;
    unsigned last=0;
    k1::MenuRepeat repeat;
    bool connected=false,interrupted=false;
    float rumble_left=0;
    string edit;
    bool typing=false,upper=true;
    unsigned key_index=0;
    string alphabet() const {return upper?"ABCDEFGHIJKLMNOPQRSTUVWXYZ- '":"abcdefghijklmnopqrstuvwxyz- '";}
    void key_press(k1::Chargen& c,const Buttons& p){
        if(p.b){typing=false;return;}
        unsigned col=key_index%10, r=key_index/10;
        if(p.left||p.right)col=(col+(p.left?9:1))%10;
        if(p.up||p.down)r=(r+(p.up?2:1))%3;
        key_index=10*r+col;
        if(p.x&&!edit.empty())edit.pop_back();
        if(p.y)upper=!upper;
        if(p.menu||(p.a&&key_index==29)){
            if(c.set_name(edit))typing=false;
            else tell("Enter a name with at least one letter and no spaces at either end.");
        }else if(p.a&&edit.size()<18){
            edit+=alphabet().at(key_index);
            upper=edit.back()==' '||edit.back()=='-';
        }
    }
    void vibrate(double low=0,double high=0) {
        try{
            auto pads=Gamepad::Gamepads;
            if(!pads->Size)return;
            GamepadVibration v{};
            v.LeftMotor=low;v.RightMotor=high;
            pads->GetAt(0)->Vibration=v;
        }catch(Platform::Exception^){}
    }
    void silence(){
        if(rumble_left>0){vibrate();rumble_left=0;}
    }
    void interrupt(){
        if(page!=Page::Game&&page!=Page::Replay&&page!=Page::Settings){playback.pause(true);return;}
        silence();playback.pause(true);interrupted=true;
    }
    void vibration(){
        if(!profile.value(k1::Profile::Rumble)||page!=Page::Game||play->paused()||interrupted){silence();return;}
        auto& pattern=state->game->rumble;
        if(pattern>=0){
            rumble_left=.19f;
            vibrate(.34,.19);
            pattern=-1;
        }else if(rumble_left>0){
            if(pattern==-2||rumble_left<=dt)silence();
            else rumble_left-=dt;
        }
    }
    k1::FramePacer pacer;
    k1::FrameMeter meter;
    k1::RefreshMeter refresh;
    bool apply_mode=false;
    static std::int64_t nanos(){
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
    }
    void pace(){
        using namespace std::chrono;
        auto now=nanos();
        const auto goal=pacer.schedule(now,screen->display.hz);
        if(goal-now>1200000)std::this_thread::sleep_for(nanoseconds(goal-now-800000));
        while(nanos()<goal)std::this_thread::yield();
    }
    void reduce_mode(){
        k1::DisplayMode::safe_mode(profile);
        save_preferences();
        tell("Display mode unavailable. Returning to 1080p, 60 FPS with sync.");
        log.mark("Display fallback");
        meter={};pacer={};apply_mode=true;
    }
    Clock::time_point tick=Clock::now();
    enum class Page {Title, Character, Start, Restore, Game, Preview, Movies, Replay, Settings, Quit} page=Page::Title;
    std::size_t row=0,tab=0;
    unsigned slot=1;
    int fixed_camera=-1,video_effect=-1;
    std::uint64_t revision=0,shot=0;
    float dt=0,notice=0;
    k1::RoomCamera camera;
    bool movie_handoff=false;
    bool deferred_save=false;
    k1::SaveSlots slots;
    bool recent=false;
    unsigned confirm_slot=0;
    float confirm_left=0;
    fs::path save_file() const {return k1::SaveSlots::path(local/"Saves",slot);}
    void refresh_slots(){
        slots.clear();recent=k1::SaveSlots::any(local/"Saves");confirm_slot=0;confirm_left=0;
    }
    const k1::SaveSlots::Slot& slot_info(){return slots.inspect(state->database,local/"Saves",slot);}
    bool has_save() const {
        std::error_code ec;
        return fs::is_regular_file(save_file(),ec)||fs::is_regular_file(k1::save_backup(save_file()),ec);
    }
    void save_progress(const fs::path& path,bool automatic){
        try{
            state->game->save(path);
            refresh_slots();
            log.mark(automatic?"Autosave written":"Slot written");
            if(!automatic)tell("Game saved in slot "+to_string(slot));
        }catch(const std::exception& e){
            log.mark("Save error");
            tell(string(automatic?"Autosave failed. ":"Save failed. ")+e.what());
        }
    }
    string last_area;
    void import_pc() {
        if(pending.valid())return;
        log.mark("Checking game data");
        status.clear();progress->store(-1);
        pending=std::async(std::launch::async,[root=local,temp=scratch,pc=progress]{
            const auto full=k1::install_game(root,[&](int pct,const string&){pc->store(pct);});
            if(!full.empty())return k1::load_session(full);
            const auto input=root/"K1PC.k1pack";
            if(!fs::exists(input))throw std::runtime_error("Waiting for PC data");
            const auto dir=temp/("k1-"+to_string(Clock::now().time_since_epoch().count()));
            k1::unpack_pc(input,dir);
            struct Temp { fs::path p;~Temp(){std::error_code ec;fs::remove_all(p,ec);} } cleanup{dir};
            return k1::load_session(dir);
        });
    }
    void load_ready(){
        if(!pending.valid()||pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        try {
            state=std::make_unique<k1::Session>(pending.get());
            if(state->full()){
                hero=std::make_unique<k1::Chargen>(*state->database,state->rules);
                library=std::make_unique<k1::GuiIcons>(*state->database);
                menu_resources();
                refresh_slots();
            }
            page=Page::Title;row=0;
            log.mark(state->full()?"Game data ready":"Preview data only");
        }catch(const std::exception& e){log.mark("Waiting for usable game data");state.reset();status=e.what();}
    }
    Buttons input(){
        auto now=Clock::now();dt=std::min(.083f,std::chrono::duration<float>(now-tick).count());tick=now;
        notice=std::max(0.f,notice-dt);
        auto pads=Gamepad::Gamepads;
        Buttons btn{};
        connected=false;
        if(!pads->Size){repeat={};last=0;return btn;}
        GamepadReading p{};
        try{p=pads->GetAt(0)->GetCurrentReading();}catch(Platform::Exception^){repeat={};last=0;return btn;}
        connected=true;
        unsigned bits=static_cast<unsigned>(p.Buttons),edge=bits&~last;last=bits;
        using B=GamepadButtons;
        const auto arrows=static_cast<unsigned>(B::DPadUp)|static_cast<unsigned>(B::DPadDown)|
                          static_cast<unsigned>(B::DPadLeft)|static_cast<unsigned>(B::DPadRight);
        const bool cursor=page==Page::Character||page==Page::Settings||page==Page::Movies|| (page==Page::Game&&play&&!interrupted&&
                          (play->paused()||state->game->talk.responses.size()>1));
        edge|=repeat.update(cursor?(bits&arrows):0,dt);
        auto hit=[edge](GamepadButtons b){return (edge&static_cast<unsigned>(b))!=0;};
        btn.held=p.RightTrigger>.32||(bits&static_cast<unsigned>(B::A));
        btn.a=hit(B::A);btn.b=hit(B::B);btn.x=hit(B::X);btn.y=hit(B::Y);
        btn.lb=hit(B::LeftShoulder);btn.rb=hit(B::RightShoulder);
        btn.map=hit(B::LeftThumbstick);btn.powers=hit(B::RightThumbstick);
        btn.menu=hit(B::Menu);btn.view=hit(B::View);
        btn.up=hit(B::DPadUp);btn.down=hit(B::DPadDown);btn.left=hit(B::DPadLeft);btn.right=hit(B::DPadRight);
        auto axis=[](double v){return std::abs(v)<.17?0.f:float(std::copysign((std::abs(v)-.17)/.83,v));};
        btn.forward=axis(p.LeftThumbstickY);btn.side=axis(p.LeftThumbstickX);
        btn.yaw=axis(p.RightThumbstickX);btn.pitch=axis(p.RightThumbstickY);
        return btn;
    }
    void tell(const string& s){notice=4;status=s;}
    void character(const Buttons& p){
        auto& c=*hero;
        if(typing){key_press(c,p);return;}
        preview_yaw=std::remainder(preview_yaw+p.yaw*3.1f*dt,6.2831853f);
        if(p.b){page=Page::Title;row=0;return;}
        if(p.a&&tab==0&&row==3){edit.clear();typing=true;upper=true;key_index=0;return;}
        if(p.lb||p.rb){tab=k1::Control::cycle(tab,3,p.rb?1:-1);row=0;}
        if(p.y)c.recommend();
        if(p.x){
            if(tab==0)c.random_name();
            else if(tab==1)c.reset();
            else {while(c.hero.decrease(state->rules,row)){}}
        }
        row=k1::Control::cycle(row,tab==0?4:tab==1?6:8,int(p.down)-int(p.up));
        int by=int(p.right||p.a)-int(p.left);
        if(by&&tab==0){
            if(!row)c.choose(k1::Control::cycle(c.choice,6,by));
            else if(row==1)c.cycle_face(by);
            else if(row==2)c.cycle_feat(by);
            else c.random_name();
        }
        if(by&&tab==1)c.adjust(row,by);
        if(by&&tab==2){
            if(by>0)c.hero.increase(state->rules,row);
            else c.hero.decrease(state->rules,row);
        }
        if(p.menu){
            if(!c.ready()){tell("Finish allocating attributes or press Y for recommended choices.");return;}
            page=Page::Start;
        }
    }
    void save_preferences(){
        try{
            if(profile.save(local/"K1Profile.txt"))return;
        }catch(const std::exception&){}
        tell("Settings could not be saved.");
    }
    void menu_resources(){
        profile.load(local/"K1Profile.txt");
        apply_mode=true;
        playback.settings(profile);
        try{
            if(state->media)profile.catalog(*state->database,*state->media);
            menu=std::make_unique<k1::GuiLayout>(*state->database,"mainmenu");
        }catch(const std::exception&){menu.reset();}
        try{
            opening=std::make_unique<k1::Geometry>(k1::load_title_scene(*state->database));
        }catch(const std::exception&){opening.reset();}
    }
    void configure(const Buttons& p){
        if(p.menu||p.b){
            save_preferences();
            apply_mode=true;
            if(play)state->game->difficulty=profile.value(k1::Profile::Challenge);
            page=play?Page::Game:Page::Title;
            row=3;return;
        }
        constexpr std::size_t split=k1::Profile::Resolution;
        if(p.lb||p.rb)row=row<split?split:0;
        const auto begin=row<split?0u:split;
        const auto end=row<split?split:std::size_t(k1::Profile::Count);
        row=begin+k1::Control::cycle(row-begin,end-begin,int(p.down)-int(p.up));
        if(p.y)profile.defaults();
        else profile.adjust(static_cast<k1::Profile::Option>(row),int(p.a||p.right)-int(p.left));
        if(p.a||p.y||p.left||p.right){
            playback.settings(profile);
            if(!play)playback.cue(*state,"gui_button");
        }
    }
    void films(const Buttons& p){
        if(p.b||p.menu){page=Page::Title;row=2;return;}
        auto count=profile.movies.size();if(!count)return;
        row=k1::Control::cycle(row,count,int(p.down)-int(p.up));
        if(p.rb)row=std::min(count-1,row+10);
        if(p.lb)row=row>=10?row-10:0;
        if(!p.a)return;
        const auto& film=profile.movies[row];
        if(!film.available){tell("Watch this movie in the campaign to unlock it.");return;}
        clip=film.ref;page=Page::Replay;notice=0;
        playback.replay(*state,clip,0,false);
    }
    void title(const Buttons& p) {
        if(!state->full()){
            if(p.a){auto& e=state->area.entry;camera={e.x,e.y,e.z+1.62f,std::atan2(e.dir_x,e.dir_y),0};page=Page::Preview;}
            return;
        }
        playback.title(*state);
        if(p.x){
            refresh_slots();
            auto latest=slots.newest(state->database,local/"Saves");
            if(!latest){tell(recent?"No readable save or backup found.":"No save found.");return;}
            slot=*latest;row=1;page=Page::Restore;
            return;
        }
        if(p.left||p.right)slot=static_cast<unsigned>(k1::Control::cycle(slot,6,p.right?1:-1));
        row=k1::Control::cycle(row,5,int(p.down)-int(p.up));
        if(!p.a&&!p.menu)return;
        switch(row){
            case 0:page=Page::Character;row=0;tab=0;break;
            case 1:if(!has_save()){tell("Empty save slot");return;}page=Page::Restore;break;
            case 2:page=Page::Movies;row=0;break;
            case 3:page=Page::Settings;row=0;break;
            case 4:page=Page::Quit;break;
        }
        playback.cue(*state,"gui_button");
    }
    void to_title(){
        refresh_slots();
        silence();interrupted=false;movie_handoff=false;playback.stop();playback.pause(false);play.reset();screen->rooms.reset();screen->reset_maps();
        credits.cancel();go_title=false;state->game.reset();row=0;tab=0;page=Page::Title;clip.clear();movie={};notice=0;
    }
    void base_camera(){
        const auto& v=play->camera;
        camera={v.eye.x,v.eye.y,v.eye.z,v.yaw,v.pitch};
        camera.fov=state->geometry.environment.fov;
        if(state->mini.active())mini_camera(state->mini.view());
        camera.effect=video_effect;
    }
    void start(){
        log.mark(page==Page::Start?"Starting character":"Loading save");
        if(page==Page::Restore){
            // Stage the whole scene before discarding the running campaign.
            // Navigation and combat callbacks retain the Session's address.
            try{
                auto next=std::make_unique<k1::Session>();
                next->database=state->database;
                next->keys=state->keys;
                next->rules=state->rules;
                next->appearance=std::make_unique<k1::Appearance>(*next->database);
                next->resume(save_file());
                auto nextHero=std::make_unique<k1::Chargen>(*next->database,next->rules);
                auto nextPlay=std::make_unique<k1::Control>(*next);
                next->area=std::move(state->area);
                next->media=std::move(state->media);
                play.swap(nextPlay);
                hero.swap(nextHero);
                state.swap(next);
            }catch(const std::exception&){
                log.mark("Load error");
                page=play?Page::Game:Page::Title;
                tell("Could not load this save or its backup. Try another slot.");
                tick=Clock::now();
                return;
            }
        }
        silence();interrupted=false;playback.stop();playback.pause(false);
        screen->rooms.reset();screen->reset_maps();revision=0;shot=0;movie={};clip.clear();
        preview.reset();preview_appearance=-1;preview_yaw=0;
        fixed_camera=video_effect=-1;
        loaded_save=page==Page::Restore;credits.cancel();go_title=false;
        if(page==Page::Start){
            state->choice=hero->choice;state->hero=hero->hero;
            state->start(hero->name,hero->appearance(),[&](k1::Entity& e){hero->apply(e);});
            play=std::make_unique<k1::Control>(*state);
        }
        page=Page::Game;row=0;notice=0;deferred_save=false;
        auto& game=*state->game;
        game.stage_replies=true;
        game.difficulty=profile.value(k1::Profile::Challenge);
        game.interface_command=[this](const k1::ncs::Call& c){
            if(c.name=="DoSinglePlayerAutoSave"){deferred_save=true;return true;}
            if(play->handle(c)||playback.command(c))return true;
            if(c.name=="EnableVideoEffect"){video_effect=c.args.at(0).i;return true;}
            if(c.name=="DisableVideoEffect"){video_effect=-1;return true;}
            if(c.name=="SetDialogPlaceableCamera"){fixed_camera=c.args.at(0).i;shot=0;return true;}
            if(c.name=="StartCreditSequence")return credits.begin(*state->database,c);
            if(c.name=="IsCreditSequenceInProgress")return credits.active();
            if(c.name=="GetLoadFromSaveGame")return loaded_save;
            if(c.name=="EndGame"){
                if(!c.args.empty()&&!c.args[0].i)go_title=true;
                else play->open(Panel::Dead);
                return true;
            }
            return false;
        };
        game.flush_interface();last_area=game.code;
        log.mark("Campaign ready");
        base_camera();
        movie_handoff=!game.movies.empty();
        if(movie_handoff){
            if(profile.unlock(game.movies.front()))save_preferences();
            playback.tick(*state,0);
        }
        tick=Clock::now();
    }
    void pause_menu(const Buttons& p){
        if(p.b||p.menu){
            if(confirm_left>0){confirm_left=0;return;}
            play->open(Panel::Play);return;
        }
        auto& selected=play->row;
        if(p.up||p.down||p.left||p.right){confirm_left=0;confirm_slot=0;}
        selected=k1::Control::cycle(selected,8,int(p.down)-int(p.up));
        if(p.left||p.right)slot=static_cast<unsigned>(k1::Control::cycle(slot,6,p.right?1:-1));
        if(!p.a)return;
        switch(selected){
            case 0:play->open(Panel::Play);break;
            case 1:play->open(Panel::Inventory);break;
            case 2:play->open(Panel::Party);break;
            case 3:play->open(Panel::Journal);break;
            case 4:
                if(!slot){tell("Select a manual save slot first");break;}
                if(state->game->can_save()){
                    if(has_save()&&(confirm_slot!=slot||confirm_left<=0)){
                        confirm_slot=slot;confirm_left=5;
                        return;
                    }
                    confirm_slot=0;confirm_left=0;
                    save_progress(save_file(),false);
                }else tell("Wait for combat or the current scene to end.");
                break;
            case 5:if(has_save())page=Page::Restore;else tell("Empty save slot");break;
            case 6:page=Page::Settings;row=0;break;
            case 7:to_title();break;
        }
    }
    void sync_shot(){
        auto& g=*state->game;
        auto& d=g.talk;
        if(!d.cursor.active){clip.clear();fixed_camera=-1;shot=0;return;}
        auto& e=d.line();
        if(clip!=d.data.resref){
            clip=d.data.resref;
            movie.prepare(*state->database,d.data);
        }
        if(shot!=d.revision){
            shot=d.revision;
            if(fixed_camera>=0){
                auto placed=e;placed.camera_id=fixed_camera;placed.camera_angle=6;
                movie.begin(placed,g.module,d.cursor.answering());fixed_camera=-1;
            }else movie.begin(e,g.module,d.cursor.answering());
        }
    }
    void update_shot(Buttons& input){
        sync_shot();
        auto& d=state->game->talk;
        if(!d.cursor.active)return;
        auto& e=d.line();
        bool automatic=d.responses.empty()||(d.responses.size()==1&&
            d.responses[0].find_first_not_of(" \t\r\n")==string::npos);
        if(!automatic||d.paused)return;
        double delay=e.delay!=0xffffffffu?double(e.delay):0;
        if((e.wait_flags&5)||d.data.animated_cut||d.cursor.answering())delay=std::max(delay,double(movie.duration()));
        if(e.wait_flags&8)delay=std::max(delay,double(e.fade_delay+e.fade_length));
        if(playback.speech_length()>0)delay=std::max(delay,playback.speech_length()+.18);
        if(delay<=0)delay=d.caption.empty()?.16:std::clamp(d.caption.size()*.051,1.65,15.);
        if(play->elapsed>=delay&&!playback.speaking())input.a=true;
    }
    void adventure(Buttons p){
        auto& g=*state->game;
        if(go_title){log.mark("Campaign complete");to_title();return;}
        movie_handoff=!g.movies.empty();
        if(credits.active()){
            if(p.menu||p.b)credits.cancel();
            else credits.tick(dt);
            g.tick(dt);
            playback.tick(*state,dt);
            return;
        }
        loaded_save=false;
        if(!g.movies.empty()){
            playback.pause(false);
            if(profile.unlock(g.movies.front()))save_preferences();
            playback.tick(*state,dt,p.a||p.b||p.menu);
            return;
        }
        if(play->panel==Panel::Pause)pause_menu(p);
        else if(play->panel==Panel::Dead){
            if(p.left||p.right)slot=static_cast<unsigned>(k1::Control::cycle(slot,6,p.right?1:-1));
            if(p.b)to_title();
            else if(p.a&&has_save())page=Page::Restore;
        }else if(play->panel==Panel::Journal){
            play->row=k1::Control::cycle(play->row,g.growth.journal(g).size(),int(p.down)-int(p.up));
            if(p.b||p.menu)play->open(Panel::Play);
        }else{
            if(play->panel==Panel::Play)update_shot(p);
            play->step(p,dt);
        }
        if(page!=Page::Game)return;
        playback.pause(play->paused());
        if(!play->paused()){
            movie_handoff=!g.movies.empty();
            if(!g.movies.empty()&&profile.unlock(g.movies.front()))save_preferences();
            playback.tick(*state,dt);
        }
        if(last_area!=g.code){
            last_area=g.code;deferred_save=true;
            log.mark("Area loaded");
        }
        if(deferred_save&&play->panel==Panel::Play&&!state->mini.active()&&g.can_save()){
            deferred_save=false;save_progress(local/"Saves"/"Autosave.k1save",true);
        }
        sync_shot();
        base_camera();
        if(g.talk.cursor.active&&g.talk.revision==shot){
            movie.set_voice(playback.speech_ref(),float(playback.speech_length()),playback.speech_level());
            const bool responding=movie.response(g.talk.data,g.talk.cursor,g.module,float(play->elapsed),
                    float(playback.speech_length()),playback.speaking()||g.talk.paused);
            const bool directed=movie.camera(float(play->elapsed),camera);
            const auto speakerId=responding?g.main_pc():g.talk.speaker;
            auto speaker=g.get(speakerId);
            auto& node=g.talk.line();
            auto listener=g.get(movie.listener(speakerId,responding?g.talk.speaker:
                                               node.listener.empty()?0:g.dialog_actor(node.listener),
                                               speakerId==g.leader?g.main_pc():g.leader,g.talk.owner));
            if(!directed&&!g.talk.data.animated_cut&&speaker&&listener&&speaker!=listener&&
               speaker->kind==k1::ObjectKind::Creature&&listener->kind==k1::ObjectKind::Creature){
                const auto& a=speaker->pose;const auto& b=listener->pose;
                auto yaw=play->orientation_lock.count(speaker->id)?
                    std::atan2(a.dir_x,a.dir_y):std::atan2(b.x-a.x,b.y-a.y);
                movie.conversation(state->movement,{a.x,a.y,a.z},
                    k1::model_height(state->geometry,state->actors,speaker->id),yaw,{b.x,b.y,b.z},
                    k1::model_height(state->geometry,state->actors,listener->id),camera);
            }
            const auto spoken=playback.speech_time(float(play->elapsed));
            for(std::size_t i=0;i<state->actors.size();++i){
                auto e=g.get(state->actors[i]);
                if(!e)continue;
                auto& pose=state->geometry.instances[i];
                const auto rig=i<state->geometry.rigs.size()?state->geometry.rigs[i].motion.get():nullptr;
                movie.perform(e->id==g.main_pc()?"PLAYER":e->tag,e->id==g.talk.owner,
                              e==speaker,e==listener,float(play->elapsed),spoken,
                              pose,rig);
                auto other=e==speaker?listener:e==listener?speaker:nullptr;
                if(!other||other==e||pose.stunt||g.talk.data.animated_cut||e->dying||
                   e->kind!=k1::ObjectKind::Creature||g.talk.paused)continue;
                float dx=other->pose.x-e->pose.x,dy=other->pose.y-e->pose.y;
                auto distance=std::hypot(dx,dy);
                if(node.camera_effect==0||distance<.25f||distance>12.f)continue;
                float facing=std::atan2(dx,dy);
                if(!play->orientation_lock.count(e->id))pose.yaw=facing;
                float delta=facing-pose.yaw;
                if(!play->head_lock.count(e->id)){
                    pose.headYaw=std::clamp(std::atan2(std::sin(delta),std::cos(delta)),-.523599f,.523599f);
                    const float eyes=other->pose.z-e->pose.z+.87f*(
                        k1::model_height(state->geometry,state->actors,other->id)-
                        k1::model_height(state->geometry,state->actors,e->id));
                    pose.headPitch=k1::Cinematic::gaze(distance,eyes);
                }
            }
            camera.effect=!responding&&node.camera_effect>=0?node.camera_effect:video_effect;
        }
    }
    void step(){
        auto p=input();
        if(page!=Page::Game||!play||play->panel!=Panel::Pause||interrupted||!connected||
           p.lb||p.rb)confirm_left=0;
        confirm_left=std::max(0.f,confirm_left-dt);
        if(connected&&!pad_seen){log.mark("Gamepad detected");pad_seen=true;}
        if(!voice_seen&&playback.speaking()){log.mark("Voice started");voice_seen=true;}
        if(!movie_seen&&playback.picture()){log.mark("Movie decoded");movie_seen=true;}
        if(!audio_warning&&!playback.warning().empty()){log.mark("Playback warning");audio_warning=true;}
        screen->scroll_by=-p.pitch*dt*502.f;
        if(p.up||p.down||p.lb||p.rb||p.b||p.a)screen->scroll_offset=0;
        if(!state){if(p.a)import_pc();return;}
        if(page==Page::Game||page==Page::Replay||page==Page::Settings){
            if(!connected)interrupt();
            if(interrupted){
                if(connected&&(p.a||p.menu)){
                    interrupted=false;
                    playback.pause(play&&play->paused()&&state->game->movies.empty());
                    tick=Clock::now();
                }
                return;
            }
        }
        if(!play&&(page==Page::Character||page==Page::Movies||page==Page::Settings||
                   page==Page::Quit||page==Page::Preview)){
            playback.pause(false);
            playback.title(*state);
        }
        switch(page){
        case Page::Title:playback.pause(false);title(p);break;
        case Page::Movies:playback.pause(false);films(p);break;
        case Page::Settings:configure(p);break;
        case Page::Quit:
            if(p.b)page=Page::Title;
            else if(p.a)CoreApplication::Exit();
            break;
        case Page::Replay:
            if(!playback.replay(*state,clip,dt,p.b||p.a||p.menu)){page=Page::Movies;clip.clear();}
            break;
        case Page::Character:character(p);break;
        case Page::Game:
            if(play->panel==Panel::Play&&!state->mini.active()&&!state->game->busy()){
                p.yaw*=profile.scale(k1::Profile::Turn);
                p.pitch*=profile.scale(k1::Profile::Tilt)*(profile.value(k1::Profile::Invert)?-1.f:1.f);
            }
            adventure(p);vibration();break;
        case Page::Restore:case Page::Start:start();break;
        case Page::Preview:
            if(p.b){page=Page::Title;return;}
            camera.yaw+=p.yaw*dt*2.5f;
            camera.pitch=std::clamp(camera.pitch+p.pitch*dt,-1.5f,1.5f);
            {
                k1::Position feet{camera.x,camera.y,camera.z-1.62f};
                state->walk.move(feet,dt*4*(std::sin(camera.yaw)*p.forward+std::cos(camera.yaw)*p.side),
                      dt*4*(std::cos(camera.yaw)*p.forward-std::sin(camera.yaw)*p.side));
                camera.x=feet.x;camera.y=feet.y;camera.z=feet.z+1.62f;
            }
            break;
        }
    }
    static std::size_t first(std::size_t selected,std::size_t count,std::size_t visible=10) {
        if(count<=visible||selected<visible/2)return 0;
        return std::min(count-visible,selected-visible/2);
    }
    string slot_name() const {return slot?"Slot "+to_string(slot):"Autosave";}
    void heading(Screen& g,string group,string title,string hints) {
        g.fill(90,65,1740,950,bg,.95f);
        g.fill(90,65,1740,3,mint);
        g.label(148,103,23,mint,group);
        g.label(146,142,51,paper,title);
        g.divider(148,232,1624);
        g.divider(148,914,1624);
        g.label(148,937,26,dim,hints,1640);
    }
    void main_menu(Screen& g){
        constexpr float cx=1170;
        if(!title_drawn){
            g.d2->Clear(D2D1::ColorF(bg));
            g.picture(*state->database,"load_end_m01aa",0,0,1440,1080,.38f);
        }
        auto artwork=[&](const string& tag,const string& fallback){
            auto c=menu?menu->find(tag):nullptr;
            return c&&!c->border.fill.empty()?c->border.fill:fallback;
        };
        if(!g.picture(*state->database,artwork("LBL_GAMELOGO","logo_sw_02"),cx-334,1,668,668))
            g.centered(298,44,gold,"Knights of the Old Republic",cx,750);
        g.picture(*state->database,artwork("LBL_MENUBG","lbl_mmenubut"),cx-288,489,576,288);
        const char* refs[]={"BTN_NEWGAME","BTN_LOADGAME","BTN_MOVIES","BTN_OPTIONS","BTN_EXIT"};
        const char* names[]={"New Game","Load Game","Movies","Options","Quit"};
        for(unsigned i=0;i<5;++i){
            auto entry=menu?menu->find(refs[i]):nullptr;
            string text=entry&&!entry->text.empty()?entry->text:names[i];
            float y=502+54.f*i;
            if(row==i){
                g.fill(cx-226,y,452,48,0x135265,.85f);
                g.fill(cx-226,y,3,48,0x55d4e9);
                g.fill(cx+223,y,3,48,0x55d4e9);
            }
            g.centered(y+2,30,row==i?0xf7df8f:0x6fdbed,text,cx,432);
        }
        if(recent)g.centered(955,25,mint,"X    Continue latest save",cx,800);
        if(row==1){
            g.centered(823,27,paper,slot_name()+"     •     "+slot_info().label,cx,1120);
            g.centered(884,24,dim,"Left / Right    Change slot         A    Load",cx,810);
        }else{
            g.picture(*state->database,artwork("LBL_BW","lbl_bwlogo"),cx-188,837,242,60);
            g.picture(*state->database,artwork("LBL_LUCAS","lbl_lucasarts"),cx+84,812,112,112);
        }
    }
    void settings_menu(Screen& g){
        g.d2->Clear(D2D1::ColorF(bg));
        const bool display=row>=k1::Profile::Resolution;
        heading(g,display?"OPTIONS    /    2 OF 2":"OPTIONS    /    1 OF 2",
                display?"Display and performance":"Gameplay, sound and controller",
                "LB / RB    Change page          Left / Right    Adjust          Y    All defaults          B    Save and return");
        g.label(1330,155,27,mint,display?"LB    Gameplay":"RB    Display and performance",445);
        if(display){
            const auto mode=k1::DisplayMode::from(profile);
            const char* names[]={"Render resolution","Frame rate target","Vertical sync","Frame counter"};
            const string values[]={to_string(mode.width)+" x "+to_string(mode.height),
                to_string(mode.hz)+" FPS",mode.interval?"On":"Off",mode.counter?"On":"Off"};
            for(int i=0;i<4;++i){
                const float y=266+84.f*i;
                const bool active=row==std::size_t(i+k1::Profile::Resolution);
                g.choice(152,y,710,names[i],active);
                g.label(1110,y+4,31,active?mint:paper,values[i],626);
            }
            g.divider(148,626,1624);
            g.label(166,663,24,mint,"CURRENT RENDERING");
            const auto& active=g.display;
            g.label(166,710,33,paper,to_string(active.width)+" x "+to_string(active.height)+"     /     "+
                    to_string(active.hz)+" FPS target     /     "+(active.interval?"Sync on":"Sync off"));
            g.paragraph(166,790,26,dim,"Changes apply on exit. The counter measures app frames. Xbox output and your display can limit the frames you see. Lower the resolution if movement stutters.",1500,103);
            return;
        }
        const char* labels[]={"Music","Dialogue","Sound effects","Movie sound","Horizontal sensitivity",
                              "Vertical sensitivity","Invert vertical look","Controller vibration","Combat difficulty"};
        for(int i=0;i<k1::Profile::Resolution;++i){
            auto opt=static_cast<k1::Profile::Option>(i);
            float y=264+70.f*i;
            int value=profile.value(opt);
            bool toggle=i>=k1::Profile::Invert;
            g.choice(152,y,710,labels[i],row==std::size_t(i));
            if(i==k1::Profile::Challenge){
                const char* difficulty[]={"Easy","Normal","Difficult"};
                g.label(1410,y+4,30,paper,difficulty[value]);continue;
            }
            if(!toggle)g.meter(915,y+19,542,value,i<k1::Profile::Turn?10:20,mint);
            g.label(1516,y+4,30,paper,toggle?string(value?"On":"Off"):to_string(value*10)+"%");
        }
    }
    void theater(Screen& g){
        g.d2->Clear(D2D1::ColorF(bg));
        heading(g,"MAIN MENU","Movies","A    Play or skip          LB / RB    Page          B    Return");
        const auto& choices=profile.movies;
        if(choices.empty()){g.label(160,300,30,dim,"No movies found");return;}
        auto start=first(row,choices.size());
        for(auto i=start;i<choices.size()&&i<start+10;++i){
            const auto& film=choices[i];
            g.choice(146,284+60.f*(i-start),776,film.available?film.title:"Locked",i==row,film.available);
        }
        if(row>=choices.size())return;
        const auto& film=choices[row];
        g.label(988,303,24,mint,to_string(row+1)+"  /  "+to_string(choices.size()));
        g.label(986,366,35,paper,film.available?film.title:"Locked",733);
        g.paragraph(988,462,27,dim,film.available?film.description:
                    "Watch this movie in the campaign to unlock it here.",700,349,true);
    }
    void welcome(Screen& g) {
        if(state&&state->full()&&page==Page::Title){main_menu(g);return;}
        g.d2->Clear(D2D1::ColorF(bg));
        if(state&&state->full()){
            g.picture(*state->database,"load_end_m01aa",490,40,1400,1000,.55f);
            for(int i=0;i<200;++i)g.fill(490+i*5.f,40,5.1f,1000,bg,1-i*.005f);
        }
        g.label(147,180,28,gold,"S T A R    W A R S");
        g.label(142,231,88,paper,"Knights of the");
        g.label(141,328,88,paper,"Old Republic");
        g.fill(149,475,90,5,mint);
        if(!state) {
            auto pct=progress->load();
            if(pending.valid()){
                g.label(149,594,38,paper,pct<0?"Reading PC installation":pct==100?"Loading game data":"Importing PC data    "+to_string(pct)+"%");
                if(pct>=0)g.meter(149,687,1050,pct,100,mint);
            }else{
                g.label(149,540,36,paper,status.empty()?"PC game data required":status);
                g.paragraph(149,624,29,dim,"In Xbox Device Portal, open this app’s LocalState folder. Upload all five KOTOR1-0.2.1.0.7z parts (.001 to .005) together. You can also use KOTOR1_PC.zip, the KOTOR1_PC folder, numbered KOTOR1 packs or a KOTOR1 data MSIX.",1260,183);
                g.label(149,864,29,mint,"A    Check again");
            }
        }else if(!state->full()){
            g.label(149,576,36,paper,"Partial installation");
            g.paragraph(149,655,27,dim,"The room preview pack cannot start the campaign. Copy your full PC game to LocalState and restart the app.",912,137);
            g.label(149,850,29,mint,"A    View room");
        }else if(page==Page::Restore||page==Page::Start) {
            g.label(149,638,44,mint,page==Page::Start?"Starting new game…":"Loading "+slot_name()+"…");
        }
    }
    void creation(Screen& g) {
        auto& c=*hero;auto& heroClass=state->rules.choices.at(c.choice);
        if(typing){
            g.d2->Clear(D2D1::ColorF(bg));
            heading(g,"NEW GAME      /      NAME","Name your character",
                "A    Select          X    Delete          Y    Shift          B    Cancel          Menu    Accept");
            g.label(263,301,48,paper,edit+(edit.size()<18?"_":""));
            g.label(1462,320,27,dim,to_string(edit.size())+" / 18");
            auto letters=alphabet();
            for(unsigned i=0;i<30;++i){
                auto x=253.f+(i%10)*142.f,y=446.f+(i/10)*119.f;
                bool focus=i==key_index;
                g.fill(x,y,124,99,focus?0x21586b:0x0c2639);
                if(focus)g.fill(x,y,124,4,mint);
                string text=i==29?"Done":i==27?"Space":letters.substr(i,1);
                g.label(x+(text.size()==1?47:20),y+24,text.size()==1?36:29,focus?mint:paper,text,101);
            }
            return;
        }
        string cls=(heroClass.gender?"Female  ":"Male  ")+state->rules.classes[heroClass.profession].name;
        if(!model_drawn)g.d2->Clear(D2D1::ColorF(bg));
        g.fill(90,65,1175,950,bg,.96f);
        g.fill(90,65,1175,3,mint);
        g.label(148,102,23,mint,"NEW GAME       /       "+to_string(tab+1)+"   OF   3");
        g.label(146,140,51,paper,tab==0?"Character":tab==1?"Attributes":"Skills");
        g.divider(148,232,1062);
        g.divider(148,910,1062);
        g.label(148,930,23,dim,"LB / RB   Page       D-pad   Adjust       Y   Recommended       B   Back       Menu   Start game",1080);
        auto& ch=c.hero;
        const auto feat=c.selected_feat>=0?&c.feats.at(c.selected_feat):nullptr;
        g.fill(990,282,202,202,0x214359);
        g.picture(*state->database,c.portrait_ref(),995,287,192,192);
        if(model_drawn){
            g.fill(1340,926,487,74,bg,.83f);
            g.centered(940,26,dim,"Right stick    Rotate",1583,450);
        }else{
            g.picture(*state->database,c.portrait_ref(),1360,313,428,428);
            g.centered(776,34,paper,c.name,1574,525);
        }
        if(tab==0) {
            g.choice(148,306,780,"Class             "+cls,row==0);
            g.choice(148,370,780,"Portrait         "+to_string(c.face+1),row==1);
            g.choice(148,434,780,"Feat               "+(feat?feat->name:string("Choose attributes first")),row==2);
            g.choice(148,498,780,"Name            "+c.name,row==3);
            g.label(148,577,23,dim,"A on Name    Type a name            X    Generate a name");
            if(feat){
                g.picture(*state->database,feat->icon,148,652,64,64);
                g.label(243,658,32,gold,feat->name,958);
                g.paragraph(149,737,25,paper,feat->description,1045,137,true);
            }
        }else if(tab==1){
            for(std::size_t i=0;i<6;i++){
                float y=291+i*66.f;
                g.choice(148,y,780,k1::ability_names[i],i==row);
                g.label(566,y+7,28,paper,to_string(ch.base[i]));
                g.label(762,y+7,28,mint,sign(ch.modifier(static_cast<k1::Ability>(i))));
            }
            g.label(148,770,28,gold,to_string(c.points())+" attribute points left");
            g.paragraph(961,552,25,paper,"Next increase costs "+to_string(c.cost(row))+" points",251,119);
            g.label(965,711,23,dim,"X    Reset attributes");
        }else{
            for(std::size_t i=0;i<ch.ranks.size();++i){
                float y=281+i*61.f;
                g.choice(148,y,780,state->rules.skills[i].name,i==row);
                g.label(566,y+7,28,paper,to_string(ch.ranks[i])+" / "+to_string(ch.skill_cap(state->rules,i)));
                g.label(762,y+7,28,mint,sign(ch.skill_value(state->rules,i)));
            }
            g.label(148,808,28,gold,to_string(ch.points)+" skill points left");
            g.label(960,552,26,paper,"Cost per rank     "+to_string(ch.skill_cost(state->rules,row)));
            g.paragraph(961,641,24,dim,"X    Refund selected skill",248,126);
        }
    }
    void dialogue(Screen& g,const k1::DialogueState& d){
        g.fill(0,0,W,71,0);
        bool choices=d.responses.size()>1||(!d.responses.empty()&&d.responses.front().find_first_not_of(" \r\n\t")!=string::npos);
        if(d.caption.empty()&&!choices){g.fill(0,1009,W,71,0);return;}
        auto count=choices?std::min<std::size_t>(4,d.responses.size()):0;
        int size=d.caption.size()>450?25:30;
        float caption=std::clamp(g.measure(size,d.caption,1627).pixels+4,54.f,341.f);
        float line[4]{},height=0;
        std::size_t from=0;
        while(true){
            from=first(d.selected,d.responses.size(),count);
            height=caption+77;
            for(std::size_t i=0;i<count;++i){
                line[i]=std::clamp(g.measure(25,d.responses[from+i],1490).pixels+14,54.f,296.f);
                height+=line[i];
            }
            if(height<875||count<=1)break;
            --count;
        }
        float top=1008-height;
        g.fill(0,top,W,H-top,0x020911,.91f);
        g.label(140,top+14,24,gold,d.by);
        g.paragraph(140,top+54,size,paper,d.caption,1627,caption,true);
        if(!choices){
            if(!d.paused)g.label(1576,1005,22,mint,"A   Continue");
            return;
        }
        float y=top+66+caption;
        for(std::size_t i=0;i<count;++i){
            auto n=from+i;
            if(n==d.selected){g.fill(133,y,1654,line[i]-3,0x143645);g.fill(133,y,5,line[i]-3,mint);}
            g.label(156,y+4,26,gold,to_string(n+1));
            g.paragraph(217,y+4,25,n==d.selected?mint:paper,d.responses[n],1490,line[i]-7);
            y+=line[i];
        }
        if(d.responses.size()>count)g.label(1580,top+15,22,mint,to_string(d.selected+1)+" / "+to_string(d.responses.size()));
    }
    void show_panel(Screen& g){
        auto& game=*state->game;
        if(play->panel==Panel::Roster)play->refresh_list();
        auto p=play->panel;auto n=play->row;
        auto pc=game.get(game.leader);
        if(p==Panel::Pause){
            heading(g,"PAUSED",state->location,"A    Select             Left / Right    Save slot             B    Return");
            string labels[]={"Resume","Inventory","Party","Journal","Save     "+slot_name(),"Load     "+slot_name(),"Options","Main menu"};
            for(int i=0;i<8;++i)g.choice(148,292+68.f*i,730,labels[i],n==std::size_t(i),
                i==5?has_save():i!=4||(slot&&game.can_save()));
            g.label(1000,314,38,paper,pc->name);
            g.label(1000,387,28,mint,"Level "+to_string(pc->level())+"       "+to_string(pc->xp)+" XP");
            g.label(1000,462,27,dim,"Credits      "+to_string(game.get(game.player)->credits));
            if(n==4||n==5){
                const auto& info=slot_info();
                g.label(1000,567,24,mint,slot_name());
                g.paragraph(1000,619,28,paper,info.label,713,127);
                if(n==4&&confirm_slot==slot&&confirm_left>0)
                    g.label(1000,774,26,gold,"A    Confirm overwrite         B    Cancel",721);
                else if(n==4&&!slot)g.label(1000,774,26,dim,"Choose a manual slot to save.",721);
            }else g.paragraph(1000,635,26,dim,"Left stick    Move / Press for map\nRight stick    Look / Press for actions\nLB / RB    Change target\nLeft / Right    Switch party member\nView    Hide interface",720,215);
        }else if(p==Panel::Dead){
            heading(g,"CAMPAIGN","Game over","A    Load game          Left / Right    Save slot          B    Main menu");
            g.label(150,340,32,paper,slot_name()+"      "+slot_info().label);
        }else if(p==Panel::Cards||p==Panel::Training||p==Panel::Workshop||p==Panel::Galaxy){
            bool training=p==Panel::Training,cards=p==Panel::Cards,galaxy=p==Panel::Galaxy;
            auto& labels=training?play->levels.options:galaxy?play->galaxy.options:cards?play->cards.options:play->workshop.options;
            auto& body=training?play->levels.text:galaxy?play->galaxy.text:cards?play->cards.text:play->workshop.text;
            auto& title=training?play->levels.title:galaxy?play->galaxy.title:cards?play->cards.title:play->workshop.title;
            heading(g,training?"LEVEL UP":galaxy?"GALAXY MAP":cards?"PAZAAK":"WORKBENCH",title,cards?
                      "A    Select          Left / Right    Wager          B    Back":"A    Select          B    Cancel");
            auto offset=first(n,labels.size());
            for(auto i=offset;i<labels.size()&&i<offset+10;++i)
                g.choice(149,273+60.f*(i-offset),682,labels[i],i==n);
            if(galaxy&&play->galaxy.destination<0&&n<play->galaxy.planets.size()){
                const auto& selected=play->galaxy.planets[n];
                g.picture(*state->database,selected.icon,915,279,220,220);
                g.label(1184,352,39,mint,selected.name,522);
                g.paragraph(905,539,25,paper,selected.description,849,334,true);
            }else g.paragraph(902,272,26,paper,body,849,599,true);
        }else if(p==Panel::Abilities){
            heading(g,"COMBAT",pc->name,"A    Use          X    Queue          View    Undo          LB / RB    Target          Y    Solo          B    Resume");
            auto& list=play->moves;
            auto start=first(n,list.size());
            if(list.empty())g.label(150,354,29,dim,"No available combat feats or powers");
            for(auto i=start;i<list.size()&&i<start+10;++i)
                g.choice(148,274+60.f*(i-start),741,list[i].title,n==i);
            if(n<list.size()){
                auto& ability=list[n];
                g.picture(*state->database,ability.icon,949,274,96,96);
                g.label(1071,285,33,paper,ability.title,645);
                if(ability.power)g.label(1071,333,24,mint,"Cost    "+to_string(ability.cost)+" FP");
                auto actor=ability.offensive?game.get(play->target):pc;
                auto range=actor&&actor!=pc?"     "+to_string(int(std::round(std::hypot(actor->pose.x-pc->pose.x,actor->pose.y-pc->pose.y))))+" m":string();
                g.label(949,408,26,gold,actor?"Target    "+actor->name+range:"Select a target first",804);
                g.paragraph(949,470,25,paper,ability.text,811,185,true);
            }
            auto& pending_actions=play->plan();
            g.label(950,677,22,gold,"QUEUED    "+to_string(pending_actions.size())+" / 4");
            for(std::size_t i=0;i<pending_actions.size();++i){
                auto& order=pending_actions[i];
                auto aim=game.get(order.target);
                g.label(950,714+33.f*i,23,paper,to_string(i+1)+"    "+order.action.title+
                    (aim?"     /     "+aim->name:""),790);
            }
            const string ai=game.party_ai==2?"Passive":game.party_ai==1?"Assist":"Attack";
            g.label(951,859,24,dim,(game.solo?"Solo mode":"Party mode")+string("      Left / Right    ")+ai);
        }else if(p==Panel::Tutorial){
            auto& tip=play->tutorial;
            heading(g,"TUTORIAL",tip.title,"A    Continue          B    Close");
            g.paragraph(150,298,34,paper,tip.text,1492,391,true);
            if(!tip.options.empty())g.choice(150,778,600,tip.options.front(),true);
        }else if(p==Panel::Transit){
            auto& transit=play->transit;
            heading(g,"TRANSIT",transit.title,"A    Select          B    Cancel");
            g.paragraph(150,287,31,paper,transit.text,1540,282,true);
            for(std::size_t i=0;i<transit.options.size();++i)
                g.choice(154,638+66.f*i,1300,transit.options[i],n==i);
        }else if(p==Panel::Map){
            heading(g,"DATAPAD",state->location,"B    Return          "+(play->transit.active()?"X    "+play->transit.title:play->transit.title));
            g.map_view(game,false);
        }else if(p==Panel::Journal){
            heading(g,"DATAPAD","Journal","D-pad    Select quest          B    Return");
            auto entries=game.growth.journal(game);
            auto start=first(n,entries.size());
            if(entries.empty())g.label(152,296,30,dim,"No journal entries yet");
            for(std::size_t i=start;i<entries.size()&&i<start+10;++i){
                auto& e=entries[i];
                g.choice(148,281+59.f*(i-start),700,e.title,n==i,!e.complete);
                if(n==i){
                    g.label(930,280,26,e.complete?dim:mint,e.complete?"COMPLETED":"ACTIVE");
                    g.paragraph(930,345,26,paper,e.text,800,517,true);
                }
            }
        }else{
            bool roster=p==Panel::Roster,store=p==Panel::Store;
            bool loot=p==Panel::Container,party=p==Panel::Party||roster;
            heading(g,party?"TEAM":loot?"CONTENTS":"EQUIPMENT",store?string(play->buying?"Buy":"Sell")+"     /     "+to_string(game.get(game.player)->credits)+" credits":
                 roster?"Choose companions":party?"Party":loot?(play->depositing?"Give items":"Take items"):pc->name,
                 store?"A    Trade          LB / RB    Buy or sell          B    Close":
                 roster?(play->editing_party?"A    Add or remove          Menu    Confirm party          B    Cancel":
                          "A    Add or remove          Menu    Confirm party"):
                 party?"A    Lead        X    Level up        Y    Change party        LB / RB    Details        B    Return":
                 loot?(play->depositing?"A    Place one          LB / RB    Take items          B    Close":
                 "A    Take          Y    Take all          LB / RB    Give items          B    Close"):"A    Equip / remove          RB    Alternate slot          X    Use          B    Return");
            auto& list=play->list;
            if(list.empty())g.label(152,296,30,dim,"Empty");
            auto start=first(n,list.size());
            for(std::size_t i=start;i<list.size()&&i<start+10;++i){
                auto item=game.get(list[i]);if(!item)continue;
                auto label=item->name;
                if(store)label+="     "+to_string(play->quote(item->id))+" cr";
                if(roster&&std::find(play->forced.begin(),play->forced.end(),item->id)!=play->forced.end())label+="     [required]";
                else if(roster&&std::find(play->chosen.begin(),play->chosen.end(),item->id)!=play->chosen.end())label+="     [in party]";
                if(item->item.stack>1)label+="    ×"+to_string(item->item.stack);
                if(item->equipped)label+="    •";
                g.choice(148,281+59.f*(i-start),720,label,n==i);
            }
            if(n<list.size())if(auto item=game.get(list[n])){
                if(!g.icons)g.icons=std::make_unique<k1::TextureSource>(*state->database,true);
                auto icon=party?library->portrait(*g.icons,*item):library->item(*g.icons,*item);
                g.picture(*state->database,icon,947,260,88,88);
                g.label(1064,282,33,gold,item->name,685);
                if(p==Panel::Party){
                    auto& sheet=play->sheet;
                    g.label(950,369,30,mint,sheet.title);
                    g.paragraph(950,420,26,paper,sheet.body,793,393,true);
                    g.label(950,834,24,mint,to_string(sheet.page+1)+" / 5         Right stick    Scroll");
                }else if(roster){
                    int goal=game.growth.next_xp(*item);
                    g.label(950,369,30,mint,"Level "+to_string(item->level())+"       "+to_string(item->xp)+" XP");
                    g.label(950,435,27,dim,goal<0?"Maximum level":item->xp>=goal?"Ready to level up":"Next level at "+to_string(goal)+" XP");
                    for(std::size_t i=0;i<6;++i){
                        g.label(950,517+54.f*i,27,paper,k1::ability_names[i]);
                        g.label(1280,517+54.f*i,27,mint,to_string(item->abilities[i]));
                    }
                }else{
                    auto text=library->describe(game,*pc,*item);
                    g.paragraph(950,368,25,paper,text,791,448,true);
                    g.label(950,834,24,mint,to_string(n+1)+" / "+to_string(list.size())+"         Right stick    Scroll");
                }
            }
        }
    }
    void mini_camera(const k1::MiniView& h){
        auto d=h.aim;
        d.x-=h.eye.x;d.y-=h.eye.y;d.z-=h.eye.z;
        float yaw=std::atan2(d.x,d.y), pitch=std::atan2(d.z,std::hypot(d.x,d.y));
        float a=std::sin(yaw),b=std::cos(yaw);
        auto up=h.up;
        float roll=std::atan2(a*up.y-b*up.x,std::cos(pitch)*up.z-std::sin(pitch)*(a*up.x+b*up.y));
        camera={h.eye.x,h.eye.y,h.eye.z,yaw,pitch,roll,h.fov,h.near_clip,h.far_clip};
    }
    bool project(k1::Position p,float& x,float& y)const{
        p.x-=camera.x;p.y-=camera.y;p.z-=camera.z;
        float horizontal=p.x*std::cos(camera.yaw)-p.y*std::sin(camera.yaw);
        float ahead=p.x*std::sin(camera.yaw)+p.y*std::cos(camera.yaw);
        float vertical=p.z*std::cos(camera.pitch)-ahead*std::sin(camera.pitch);
        float z=p.z*std::sin(camera.pitch)+ahead*std::cos(camera.pitch);
        if(z<=.05f)return false;
        float scale=540.f/(z*std::tan(camera.fov*.00872664626f));
        x=960+scale*(horizontal*std::cos(camera.roll)+vertical*std::sin(camera.roll));
        y=540-scale*(vertical*std::cos(camera.roll)-horizontal*std::sin(camera.roll));
        return x>90&&y>72&&x<1830&&y<1008;
    }
    void mini_hud(Screen& g,const k1::MiniView& h){
        if(h.race) {
            int cs=int(h.seconds*100);
            string clock=to_string(cs/100)+"."+(cs%100<10?"0":"")+to_string(cs%100);
            g.fill(115,80,400,110,bg,.85f);
            g.label(143,92,26,mint,"RACE TIME");
            g.label(140,126,36,paper,clock);
            g.meter(115,194,1690,int(h.progress*10000),10000,gold);
            g.fill(115,831,533,159,bg,.89f);
            g.label(142,841,34,mint,"Gear "+to_string(std::max(0,h.gear))+"      "+to_string(int(h.speed))+" m/s");
            g.meter(143,904,474,int(h.speed*100),int(h.max_speed*100),mint);
            g.label(143,927,26,paper,"Left stick    Steer        A    Shift");
        }else{
            for(auto target:h.targets){
                float x,y;
                if(!project(target,x,y))continue;
                for(int a:{-1,1})for(int b:{-1,1}){
                    g.fill(x+(a<0?-23.f:12.f),y+b*22.f,11,2,0xff9568);
                    g.fill(x+a*22.f,y+(b<0?-23.f:12.f),2,11,0xff9568);
                }
            }
            g.fill(934,539,17,2,mint);g.fill(969,539,17,2,mint);
            g.fill(959,514,2,17,mint);g.fill(959,549,2,17,mint);
            g.fill(958,538,4,4,paper);
            g.fill(113,843,497,141,bg,.85f);
            g.label(142,862,29,paper,"Hull    "+to_string(h.hp)+" / "+to_string(h.max_hp));
            g.meter(142,915,421,h.hp,h.max_hp,mint);
            g.label(142,939,23,mint,"Stick   Aim          RT   Fire");
            g.fill(1498,75,301,81,bg,.88f);g.label(1522,95,30,gold,"Fighters     "+to_string(h.enemies));
        }
        if(!h.message.empty()){
            g.fill(653,832,620,73,bg,.83f);
            g.label(686,845,32,gold,h.message,560);
        }
    }
    void field_hud(Screen& g){
        auto& game=*state->game;
        auto pc=game.get(game.leader);
        if(!pc)return;
        g.map_view(game,true);
        // The PC party stack is anchored at the TV-safe lower right.
        if(library){
            if(!g.icons)g.icons=std::make_unique<k1::TextureSource>(*game.db,true);
            constexpr float scale=2.3f;
            for(const auto& part:library->party(*g.icons,game)){
                const auto& r=part.rect;
                g.picture(*game.db,part.texture,1518+scale*r.left,668+scale*r.top,
                          scale*r.width,scale*r.height,part.opacity,part.fill);
            }
        }
        if(auto e=game.get(play->target)){
            const bool foe=game.reputation(pc,e)<=10&&e->kind==k1::ObjectKind::Creature&&!e->dying;
            const bool object=!e->locked&&k1::Control::destructible(*e);
            const bool doorway=e->kind==k1::ObjectKind::Door&&e->open;
            const auto accent=foe?0xff8263:mint;
            g.fill(642,79,630,111,bg,.64f);
            if(!library||!g.picture(*game.db,library->target_frame(),608,36,704,196))
                g.fill(636,76,648,111,bg,.9f);
            g.label(661,90,30,paper,e->name.empty()?(doorway?"Open passage":e->locked?"Locked":"Interact"):e->name,598);
            if(foe||object)g.meter(661,131,598,e->hp,e->max_hp,accent);
            const char* hint=foe?"A    Attack        B    Stop":object?"X    Attack        B    Stop":
                doorway?(!e->linked_module.empty()?"A    Enter":e->locked?"Passage open":"A    Close"):
                k1::Control::receives_power(*e)?"RS    Powers        LB / RB    Target":
                e->locked?(play->failed_lock==e->id?"X    Bash lock        B    Cancel":"X    Security         A    Open"):
                "A    Interact        LB / RB    Target";
            g.label(661,157,24,foe?0xffbb9b:mint,hint,598);
        }
        if(pc->stealth)g.label(128,764,26,mint,"STEALTH");
        g.fill(107,803,455,103,bg,.87f);
        g.fill(107,803,455,3,mint);
        g.label(128,815,31,paper,pc->name,413);
        auto vital="Vitality  "+to_string(pc->hp)+"/"+to_string(pc->max_hp);
        if(pc->max_force>0)vital+="     Force  "+to_string(pc->force)+"/"+to_string(pc->max_force);
        g.label(128,861,24,mint,vital,413);
        g.fill(107,914,582,68,bg,.87f);
        g.label(128,930,24,paper,play->suit_device()?"X   Sonic emitter        Y   Inventory":"Y   Inventory      Up   Party      Menu   Pause",543);
        if(!play->plan().empty()){
            auto& next=play->plan().front().action;
            g.fill(709,914,717,68,bg,.87f);
            const bool icon=g.picture(*game.db,next.icon,721,920,56,56);
            g.label(icon?791:730,930,24,gold,"Next   "+next.title+"     /     "+
                    to_string(play->plan().size())+" queued",icon?618:675);
        }
    }
    void hud(Screen& g) {
        auto& game=*state->game;
        if(credits.active()){
            if(!credits.transparent)g.fill(0,0,W,H,0);
            for(auto& line:credits.visible())g.centered(line.y*H,line.heading?35:28,line.heading?gold:paper,line.text);
            g.label(1510,969,22,dim,"Menu    Skip credits");
            return;
        }
        if(play->fade>0){
            auto byte=[](float c){return unsigned(std::clamp(c,0.f,1.f)*255);};
            auto v=play->color;
            g.fill(0,0,W,H,(byte(v.x)<<16)|(byte(v.y)<<8)|byte(v.z),play->fade);
        }
        if(game.talk.cursor.active){
            auto& line=game.talk.line();
            auto opacity=k1::dialog_fade(line,float(play->elapsed));
            if(opacity>0)g.fill(0,0,W,H,line.fade_color,opacity);
        }
        if(play->paused())show_panel(g);
        else if(game.talk.cursor.active)dialogue(g,game.talk);
        else if(state->mini.active())mini_hud(g,state->mini.view());
        else if(!play->hide&&play->fade<.95f)field_hud(g);
        if(play->timeout>0&&!game.talk.cursor.active&&!play->toast.empty()){
            g.fill(585,824,840,74,bg,.93f);
            g.label(608,842,26,gold,play->toast,785);
        }
    }
    bool frame(){
        auto& g=*screen;
        bool rendering=false;
        try{
            load_ready();step();
            rendering=true;
            if(apply_mode){
                const auto wanted=k1::DisplayMode::from(profile);
                try{g.mode(wanted);}
                catch(Platform::Exception^){
                    // A reset can occur during the allocation itself. Discard
                    // the high mode before recreating the device in that case.
                    if(wanted.conservative())throw;
                    reduce_mode();
                    return false;
                }
                apply_mode=false;meter={};pacer={};refresh={};
                log.mark("Render height",wanted.height);
                log.mark(wanted.interval?"Synced target":"Unsynced target",wanted.hz);
            }
            title_drawn=false;model_drawn=false;
            if(page==Page::Character&&!typing){
                const int current=hero->appearance();
                try{
                    if(preview_appearance!=current){
                        preview_appearance=current;
                        g.rooms.reset();revision=0;preview.reset();
                        preview=std::make_unique<k1::Geometry>(k1::load_chargen_scene(*state->database,current));
                    }
                    if(preview&&!preview->instances.empty()){
                        if(!g.rooms.ready()||revision!=~std::uint64_t(1)){
                            g.rooms.reset();g.rooms.load(g.dev.Get(),installed,*preview);
                            revision=~std::uint64_t(1);
                        }
                        auto view=k1::chargen_camera(*preview,float(W)/float(H));
                        auto objects=preview->instances;
                        objects.front().yaw+=preview_yaw;
                        g.rooms.draw(g.ctx.Get(),g.target.Get(),g.display.width,g.display.height,view,&objects);
                        model_drawn=true;
                    }
                }catch(const std::exception&){
                    if(FAILED(g.dev->GetDeviceRemovedReason()))return false;
                    g.rooms.reset();revision=0;preview.reset();
                }
            }
            if(page==Page::Title&&opening){
                try{
                    if(!g.rooms.ready()||revision!=~std::uint64_t(0)){
                        g.rooms.reset();
                        g.rooms.load(g.dev.Get(),installed,*opening);
                        revision=~std::uint64_t(0);
                    }
                    auto view=k1::title_camera(*opening,float(W)/float(H));
                    g.rooms.draw(g.ctx.Get(),g.target.Get(),g.display.width,g.display.height,view,&opening->instances);
                    title_drawn=true;
                }catch(const std::exception&){
                    if(FAILED(g.dev->GetDeviceRemovedReason()))return false;
                    g.rooms.reset();revision=0;opening.reset();
                }
            }
            if((page==Page::Preview||(page==Page::Game&&!movie_handoff))&&!playback.picture()){
                if(!g.rooms.ready()||revision!=state->revision){
                    g.rooms.load(g.dev.Get(),installed,state->geometry);
                    revision=state->revision;
                }
                k1::PartySightline view;
                if(page==Page::Game)view.follow(*state,{camera.x,camera.y,camera.z});
                g.rooms.draw(g.ctx.Get(),g.target.Get(),g.display.width,g.display.height,camera,&state->geometry.instances);
            }
        }catch(const std::exception& e){
            // Buffer uploads can detect removal before DXGI Present.
            // Rebuild the device without discarding the active save.
            if(FAILED(g.dev->GetDeviceRemovedReason()))return false;
            if(rendering&&g.display.width>W){reduce_mode();return false;}
            log.mark("Frame error");
            if(state)to_title();
            tell(e.what());notice=12;
        }
        g.d2->BeginDraw();
        if(page==Page::Game){
            if(auto frame=playback.picture())g.film(*frame);
            else if(movie_handoff)g.d2->Clear(D2D1::ColorF(0u));
            else hud(g);
        }else if(page==Page::Settings)settings_menu(g);
        else if(page==Page::Movies)theater(g);
        else if(page==Page::Replay){
            if(auto frame=playback.picture())g.film(*frame);
            else g.d2->Clear(D2D1::ColorF(0,0,0));
        }else if(page==Page::Quit){
            g.d2->Clear(D2D1::ColorF(bg));
            g.centered(445,45,paper,"Quit to the Xbox dashboard?");
            g.centered(542,30,mint,"A    Quit          B    Cancel");
        }else if(page==Page::Character)creation(g);
        else if(page==Page::Preview)g.label(120,944,26,mint,"Room preview     /     B    Return");
        else welcome(g);
        if(interrupted&&(page==Page::Game||page==Page::Replay||page==Page::Settings)){
            g.fill(0,0,W,H,bg,.85f);
            g.centered(445,45,paper,connected?"Game paused":"Reconnect your controller");
            g.centered(542,30,mint,"A    Continue");
        }
        if(notice>0&&!status.empty()){
            g.fill(116,73,1680,69,0x0b2435);
            g.label(139,88,27,gold,status,1640);
        }
        if(g.display.counter){
            g.fill(1274,24,596,50,0x06131e,.88f);
            g.label(1296,31,24,mint,to_string(g.display.height)+"p    /    "+
                (meter.rate?to_string(meter.rate):string("..."))+" app FPS    /    "+
                to_string(g.display.hz)+" target"+
                (refresh.hz?"    /    "+to_string(refresh.hz)+" Hz":string()),560);
        }
        HRESULT hr=g.d2->EndDraw();
        if(hr==D2DERR_RECREATE_TARGET)return false;
        check(hr);
        hr=g.chain->Present(g.display.interval,0);
        if(hr==S_OK&&g.display.counter){
            const auto before=meter.start;
            meter.sample(nanos());
            if(before!=meter.start){
                DXGI_FRAME_STATISTICS stats{};
                LARGE_INTEGER freq{};
                if(SUCCEEDED(g.chain->GetFrameStatistics(&stats))&&QueryPerformanceFrequency(&freq))
                    refresh.sample(stats.SyncQPCTime.QuadPart,stats.SyncRefreshCount,freq.QuadPart);
                else refresh={};
            }
        }
        if(FAILED(hr)&&!g.display.conservative()){
            log.mark("Presentation rejected",hr);
            reduce_mode();return false;
        }
        if(hr==DXGI_ERROR_DEVICE_REMOVED||hr==DXGI_ERROR_DEVICE_RESET)return false;
        check(hr);return true;
    }
};

}
ref class K1View sealed : IFrameworkView {
public:
    virtual void Initialize(CoreApplicationView^ view) {
        view->Activated+=ref new TypedEventHandler<CoreApplicationView^,IActivatedEventArgs^>(this,&K1View::activate);
        CoreApplication::Suspending+=ref new EventHandler<SuspendingEventArgs^>(this,&K1View::suspend);
    }
    virtual void SetWindow(CoreWindow^ w) {
        Windows::UI::Core::SystemNavigationManager::GetForCurrentView()->BackRequested+=
            ref new EventHandler<BackRequestedEventArgs^>(this,&K1View::back);
        w->Closed+=ref new TypedEventHandler<CoreWindow^,CoreWindowEventArgs^>(this,&K1View::close);
        w->VisibilityChanged+=ref new TypedEventHandler<CoreWindow^,VisibilityChangedEventArgs^>(this,&K1View::visibility);
    }
    virtual void Load(Platform::String^) {}
    virtual void Run() {
        Lab lab;
        auto v=Package::Current->Id->Version;
        lab.log.begin(lab.local,v.Major,v.Minor,v.Build,v.Revision);
        lab.log.mark("Starting graphics");
        try{
        auto window=CoreWindow::GetForCurrentThread();
        lab.screen=std::make_unique<Screen>(window);
        lab.log.mark("Graphics ready");
        lab.import_pc(); app_=&lab;
        bool presented=false;
        while(!closed_) {
            window->Dispatcher->ProcessEvents(visible_?CoreProcessEventsOption::ProcessAllIfPresent:
                                                 CoreProcessEventsOption::ProcessOneAndAllPending);
            if(!visible_||closed_) continue;
            lab.pace();
            bool ready=false;
            try{ready=lab.frame();}
            catch(Platform::Exception^ e){
                const HRESULT hr=e->HResult;
                if(!lab.screen->display.conservative())lab.reduce_mode();
                else if(hr!=D2DERR_RECREATE_TARGET&&hr!=DXGI_ERROR_DEVICE_REMOVED&&hr!=DXGI_ERROR_DEVICE_RESET&&
                   SUCCEEDED(lab.screen->dev->GetDeviceRemovedReason()))throw;
            }
            if(!ready) {
                lab.log.mark("Recreating graphics device");
                if(!lab.screen->display.conservative()&&!lab.apply_mode)lab.reduce_mode();
                // Let deferred D3D destruction finish after the last owner
                // of the flip chain releases it, before reusing CoreWindow.
                auto oldContext=lab.screen->ctx;
                lab.screen->unbind();
                lab.screen.reset();
                oldContext->ClearState();oldContext->Flush();oldContext.Reset();
                lab.screen=std::make_unique<Screen>(window);
                lab.tick=Clock::now();lab.pacer={};lab.meter={};lab.apply_mode=true;
                presented=false;
            }else if(!presented){
                lab.log.mark("Frame presented");
                presented=true;
            }
        }
        lab.log.mark("Closed");
        }catch(Platform::Exception^ e){
            lab.log.mark("Windows error",e->HResult);app_=nullptr;throw;
        }catch(...){
            lab.log.mark("Native failure");app_=nullptr;throw;
        }
        lab.silence();app_=nullptr;
    }
    virtual void Uninitialize() {}
private:
    void activate(CoreApplicationView^,IActivatedEventArgs^) {CoreWindow::GetForCurrentThread()->Activate();}
    void back(Platform::Object^,BackRequestedEventArgs^ e) {
        // Gamepad B is handled by the input loop while a character is active.
        if (app_ && app_->state) e->Handled=true;
    }
    void suspend(Platform::Object^,SuspendingEventArgs^) {if(app_){app_->interrupt();app_->screen->trim();}}
    void visibility(CoreWindow^,VisibilityChangedEventArgs^ e) {visible_=e->Visible;if(!visible_&&app_)app_->interrupt();}
    void close(CoreWindow^,CoreWindowEventArgs^) {closed_=true;}
    Lab* app_=nullptr;
    bool visible_=true, closed_=false;
};
ref class K1Source sealed : IFrameworkViewSource {
public:
    virtual IFrameworkView^ CreateView() {return ref new K1View();}
};
[Platform::MTAThread]
int main(Platform::Array<Platform::String^>^) {
    CoreApplication::Run(ref new K1Source());
    return 0;
}
