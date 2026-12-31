// SPDX-License-Identifier: GPL-3.0-or-later
// Native x64 CoreWindow host. LocalState is private to this package.
#include "session.hpp"
#include "pack.hpp"
#include "RoomView.hpp"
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
        ComPtr<ID3D11Texture2D> back;
        ComPtr<IDXGISurface> surface;
        check(chain->GetBuffer(0,IID_PPV_ARGS(&back)));
        check(dev->CreateRenderTargetView(back.Get(),nullptr,&target));
        check(back.As(&surface));
        ComPtr<ID2D1Factory1> f;
        ComPtr<ID2D1Device> device;
        check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,f.GetAddressOf()));
        check(f->CreateDevice(dx.Get(),&device));
        check(device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2));
        auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(sc.Format,D2D1_ALPHA_MODE_IGNORE),96,96);
        ComPtr<ID2D1Bitmap1> bitmap;
        check(d2->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap));
        d2->SetTarget(bitmap.Get());
        d2->SetDpi(96,96);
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
    void trim() {
        ctx->ClearState(); ctx->Flush();
        ComPtr<IDXGIDevice3> device;
        if(SUCCEEDED(dev.As(&device))) device->Trim();
    }
};
using Clock=std::chrono::steady_clock;
struct Lab {
    std::unique_ptr<Screen> screen;
    std::unique_ptr<k1::Session> state;
    std::future<k1::Session> pending;
    fs::path installed=Package::Current->InstalledLocation->Path->Data();
    fs::path local=ApplicationData::Current->LocalFolder->Path->Data();
    fs::path scratch=ApplicationData::Current->TemporaryFolder->Path->Data();
    string status;
    unsigned last=0;
    Clock::time_point tick=Clock::now();
    bool explore=false, hide=false, walking=false;
    k1::Position feet{};
    k1::RoomCamera camera{};
    void import_pc() {
        if (pending.valid()) return;
        status.clear();
        pending=std::async(std::launch::async,[root=local,temp=scratch]{
            const auto input=root/"K1PC.k1pack";
            if (!fs::exists(input)) {
                if (fs::exists(root/"KOTOR1"/"chitin.key")) return k1::load_session(root/"KOTOR1");
                if (fs::exists(root/"chitin.key")) return k1::load_session(root);
                throw std::runtime_error("Waiting for K1PC.k1pack");
            }
            const auto dir=temp/("k1-"+to_string(Clock::now().time_since_epoch().count()));
            k1::unpack_pc(input,dir);
            struct Temp { fs::path p; ~Temp(){std::error_code e; fs::remove_all(p,e);} } clean{dir};
            return k1::load_session(dir);
        });
    }
    void reset_view() {
        const auto& e=state->area.entry;
        feet={e.x,e.y,e.z};
        walking=state->walk.snap(feet);
        camera={feet.x,feet.y,feet.z+1.62f,std::atan2(e.dir_x,e.dir_y),0.f};
    }
    void move(const GamepadReading& p, float dt) {
        auto axis=[](double a){return std::abs(a)>.18?float(a):0.f;};
        camera.yaw+=axis(p.RightThumbstickX)*dt*2.4f;
        camera.pitch=std::clamp(camera.pitch+axis(p.RightThumbstickY)*dt*1.8f,-1.5f,1.5f);
        const float f=axis(p.LeftThumbstickY)*dt*4.f, r=axis(p.LeftThumbstickX)*dt*4.f;
        const float dx=std::sin(camera.yaw)*f+std::cos(camera.yaw)*r;
        const float dy=std::cos(camera.yaw)*f-std::sin(camera.yaw)*r;
        if (walking) {
            if (dx || dy) state->walk.move(feet,dx,dy);
            camera.x=feet.x; camera.y=feet.y; camera.z=feet.z+1.62f;
        } else {
            camera.x+=dx; camera.y+=dy;
            camera.z+=float(p.RightTrigger-p.LeftTrigger)*dt*3.5f;
        }
    }
    void input() {
        auto now=Clock::now();
        const float dt=std::min(.05f,std::chrono::duration<float>(now-tick).count());
        tick=now;
        auto pads=Gamepad::Gamepads;
        if(!pads->Size) {last=0;return;}
        GamepadReading p{};
        try {p=pads->GetAt(0)->GetCurrentReading();}
        catch (Platform::Exception^) {last=0;return;}
        unsigned bits=static_cast<unsigned>(p.Buttons);
        unsigned edge=bits&~last; last=bits;
        auto hit=[edge](GamepadButtons b){return (static_cast<unsigned>(b)&edge)!=0;};
        using B=GamepadButtons;
        if (!state) { if(hit(B::A)) import_pc(); return; }
        if(hit(B::Menu)) {explore=!explore;hide=false;return;}
        if(explore) {
            if(hit(B::B)) explore=false;
            if(hit(B::A)) {
                if(walking) walking=false;
                else {
                    feet={camera.x,camera.y,camera.z-1.62f};
                    walking=state->walk.snap(feet);
                    if(!walking) reset_view();
                }
            }
            if(hit(B::Y)) reset_view();
            if(hit(B::X)) hide=!hide;
            move(p,dt); return;
        }
        auto& s=*state;
        if(hit(B::RightShoulder)) s.choose((s.choice+1)%6);
        if(hit(B::LeftShoulder)) s.choose((s.choice+5)%6);
        auto n=s.rules.skills.size();
        if(hit(B::DPadDown)) s.selected=(s.selected+1)%n;
        if(hit(B::DPadUp)) s.selected=(s.selected+n-1)%n;
        if(hit(B::A)||hit(B::DPadRight)) s.hero.increase(s.rules,s.selected);
        if(hit(B::B)||hit(B::DPadLeft)) s.hero.decrease(s.rules,s.selected);
        if(hit(B::X)) s.reset_skills();
        if(hit(B::Y)) s.hero.recommend(s.rules,s.rules.choices[s.choice].profession,true);
    }
    void panel(Screen& g) {
        g.label(108,62,26,mint,"KOTOR   /   I      +      PC ENGINE                                      NATIVE   X64");
        g.label(1475,62,26,dim,"DEVELOPMENT    0.3.0",350);
        g.fill(108,119,1704,2,0x24506a);
        if(!state) {
            g.label(108,252,62,paper,pending.valid()?"Loading PC resources":"Connect your game data");
            g.label(108,394,34,dim,"In Xbox Device Portal, open File explorer and choose K1 Native Lab.");
            g.label(108,454,34,dim,"Upload K1PC.k1pack to LocalState. The file stays on your console.");
            g.label(108,605,28,gold,status);
            g.label(108,885,30,mint,"A    Check for game data");
            return;
        }
        auto& s=*state;
        const auto& c=s.hero;
        const auto choice=s.rules.choices[s.choice];
        const auto& cls=s.rules.classes[choice.profession];
        g.label(108,151,64,paper,cls.name,680);
        g.label(110,245,28,dim,string(choice.gender?"Female":"Male")+"    /    Level 1    /    Recommended attributes");
        g.label(900,166,44,paper,"Skill allocation");
        g.label(1520,178,32,gold,to_string(c.points)+" points left",300);
        for(std::size_t i=0;i<6;++i) {
            const float y=337+float(i)*65;
            g.label(110,y,31,paper,k1::ability_names[i]);
            g.label(355,y,31,mint,to_string(c.current[i]));
            g.fill(435,y+16,224,9,0x183953);
            g.fill(435,y+16,224.f*std::min(20,int(c.current[i]))/20.f,9,0x53cbbf);
            g.label(701,y,30,dim,sign(c.modifier(static_cast<k1::Ability>(i))));
        }
        auto b=c.bonuses(s.rules);
        g.label(110,753,26,dim,"ATTACK          FORTITUDE          REFLEX           WILL");
        g.label(112,795,36,paper,sign(b.attack));
        g.label(295,795,36,paper,sign(k1::as_signed(b.fortitude)));
        g.label(526,795,36,paper,sign(k1::as_signed(b.reflex)));
        g.label(703,795,36,paper,sign(k1::as_signed(b.will)));
        g.label(918,261,24,dim,"SKILL");
        g.label(1378,261,24,dim,"COST");
        g.label(1518,261,24,dim,"RANK");
        g.label(1700,261,24,dim,"TOTAL");
        auto first=(s.selected/8)*8;
        for(auto i=first;i<std::min(first+8,s.rules.skills.size());++i) {
            float y=317.f+float(i-first)*68.f;
            if(i==s.selected){g.fill(900,y-7,908,58,0x143849);g.fill(900,y-7,5,58,mint);}
            g.label(919,y,30,paper,s.rules.skills[i].name,395);
            g.label(1378,y,30,dim,to_string(c.skill_cost(s.rules,i)));
            g.label(1518,y,30,mint,to_string(c.ranks[i])+" / "+to_string(c.skill_cap(s.rules,i)));
            g.label(1700,y,30,paper,c.usable(s.rules,i)?to_string(c.skill_value(s.rules,i)):"—");
        }
        g.fill(108,899,1704,2,0x24506a);
        g.label(108,927,26,paper,"LB / RB   Change class or gender         D-pad   Select and adjust         X   Reset skills         Y   Recommend");
        g.label(108,976,26,mint,"Menu   Explore Endar Spire geometry          /          Engine test only. Campaign and saves are disabled.");
    }
    bool frame() {
        if(pending.valid()&&pending.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
            try {state=std::make_unique<k1::Session>(pending.get());reset_view();}
            catch(const std::exception& e){status=e.what();}
        }
        input();
        auto& g=*screen;
        if(explore && state) {
            try {
                if(!g.rooms.ready()) g.rooms.load(g.dev.Get(),installed,state->geometry);
                g.rooms.draw(g.ctx.Get(),g.target.Get(),W,H,camera);
            } catch(const std::exception& e) {
                explore=false;state.reset();g.rooms.reset();status=e.what();
            }
        }
        g.d2->BeginDraw();
        if(!explore) {g.d2->Clear(D2D1::ColorF(bg));panel(g);}
        else if (!hide) {
            g.fill(95,64,800,115,bg,.88f);
            g.label(120,76,36,paper,walking?"Endar Spire   /   Walkmesh":"Endar Spire   /   Free camera");
            g.label(120,132,24,mint,to_string(state->geometry.rooms)+" rooms     "+to_string(state->geometry.indices.size()/3)+
                    " triangles     "+to_string(state->area.creatures.size())+" creature placements");
            g.fill(95,944,1730,70,bg,.88f);
            g.label(117,959,26,paper,walking?
                "Sticks   Walk and look       A   Free camera       Y   Reset       X   Hide overlay       B   Character":
                "Sticks   Fly and look       Triggers   Height       A   Walk       Y   Reset       X   Hide overlay       B   Character");
        }
        HRESULT hr=g.d2->EndDraw();
        if(hr==D2DERR_RECREATE_TARGET) return false;
        check(hr);
        hr=g.chain->Present(1,0);
        if(hr==DXGI_ERROR_DEVICE_REMOVED||hr==DXGI_ERROR_DEVICE_RESET) return false;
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
            ref new TypedEventHandler<SystemNavigationManager^,BackRequestedEventArgs^>(this,&K1View::back);
        w->Closed+=ref new TypedEventHandler<CoreWindow^,CoreWindowEventArgs^>(this,&K1View::close);
        w->VisibilityChanged+=ref new TypedEventHandler<CoreWindow^,VisibilityChangedEventArgs^>(this,&K1View::visibility);
    }
    virtual void Load(Platform::String^) {}
    virtual void Run() {
        Lab lab;
        auto window=CoreWindow::GetForCurrentThread();
        lab.screen=std::make_unique<Screen>(window);
        lab.import_pc(); app_=&lab;
        while(!closed_) {
            window->Dispatcher->ProcessEvents(visible_?CoreProcessEventsOption::ProcessAllIfPresent:
                                                 CoreProcessEventsOption::ProcessOneAndAllPending);
            if(!visible_||closed_) continue;
            if(!lab.frame()) {lab.screen.reset();lab.screen=std::make_unique<Screen>(window);}
        }
        app_=nullptr;
    }
    virtual void Uninitialize() {}
private:
    void activate(CoreApplicationView^,IActivatedEventArgs^) {CoreWindow::GetForCurrentThread()->Activate();}
    void back(SystemNavigationManager^,BackRequestedEventArgs^ e) {
        // Gamepad B is handled by the input loop while a character is active.
        if (app_ && app_->state) e->Handled=true;
    }
    void suspend(Platform::Object^,SuspendingEventArgs^) {if(app_) app_->screen->trim();}
    void visibility(CoreWindow^,VisibilityChangedEventArgs^ e) {visible_=e->Visible;}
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
