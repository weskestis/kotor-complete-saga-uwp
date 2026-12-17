// SPDX-License-Identifier: GPL-3.0-or-later
#include "GraphicsHost.hpp"
#include "StoryMovie.hpp"
#include "../../src/Deck.hpp"
#include <d2d1helper.h>
#include <cmath>
#include <algorithm>
#include <utility>
#include <stdexcept>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace kotor::xbox {
namespace {
    void check(HRESULT hr, const char* location) {
        if (FAILED(hr)) throw std::runtime_error(std::string(location)+" failed, HRESULT "+std::to_string(static_cast<uint32_t>(hr)));
    }
    std::wstring wide(const std::string& s) {return std::wstring(s.begin(),s.end());}
    std::wstring fromUtf8(const std::string& s) {
        if(s.empty())return {};
        const int bytes=static_cast<int>((std::min)(s.size(),std::size_t{16384}));
        std::wstring result(static_cast<std::size_t>(bytes),L'\0');
        const int chars=MultiByteToWideChar(CP_UTF8,0,s.data(),bytes,result.data(),bytes);
        result.resize(static_cast<std::size_t>(chars));
        return result;
    }
}
void GraphicsHost::initialize(IUnknown* coreWindow) {
    constexpr D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0};
    D3D_FEATURE_LEVEL actual{};
    HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels,2,D3D11_SDK_VERSION,&device_,&actual,&context_);
    if(hr==E_INVALIDARG) hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT,levels+1,1,D3D11_SDK_VERSION,&device_,&actual,&context_);
    check(hr,"D3D11CreateDevice");
    ComPtr<IDXGIDevice2> dxgiDevice;
    check(device_.As(&dxgiDevice),"IDXGIDevice2");
    ComPtr<IDXGIAdapter> adapter;
    check(dxgiDevice->GetAdapter(&adapter),"DXGI adapter");
    ComPtr<IDXGIFactory2> factory;
    check(adapter->GetParent(IID_PPV_ARGS(&factory)),"DXGI factory");
    DXGI_SWAP_CHAIN_DESC1 desc{};
    // CoreWindow can report a tiny placeholder during Xbox activation.
    // Give the swap chain real pixel dimensions even before the first SizeChanged.
    desc.Width=video::fullHD.width; desc.Height=video::fullHD.height;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count=1;
    desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount=2;
    desc.SwapEffect=DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    desc.Scaling=DXGI_SCALING_STRETCH;
    desc.AlphaMode=DXGI_ALPHA_MODE_IGNORE;
    check(factory->CreateSwapChainForCoreWindow(device_.Get(),coreWindow,&desc,nullptr,&swapChain_),"CreateSwapChainForCoreWindow");
    check(dxgiDevice->SetMaximumFrameLatency(1),"SetMaximumFrameLatency");
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), nullptr, reinterpret_cast<void**>(d2dFactory_.GetAddressOf())),"D2D factory");
    check(d2dFactory_->CreateDevice(dxgiDevice.Get(),&d2dDevice_),"D2D device");
    check(d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&d2dContext_),"D2D context");
    check(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf())),"DirectWrite factory");
    check(dwrite_->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,33.0f,L"en-us",&typeface_),"TextFormat");
    check(typeface_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"WordWrapping");
    auto makeFont=[&](float size,IDWriteTextFormat** format) {
        check(dwrite_->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_SEMI_BOLD,
            DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,size,L"en-us",format),"Viewer text");
        check((*format)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP),"Viewer wrapping");
    };
    makeFont(27,caption_.GetAddressOf()); makeFont(59,heading_.GetAddressOf());
    makeFont(24,small_.GetAddressOf());
    check(dwrite_->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,32.0f,L"en-us",&speech_),"Dialogue text");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0xFFFFFFu),&storyBrush_),"Story brush");
    d2dContext_->SetDpi(96.0f,96.0f);
    createSizeDependentResources(video::fullHD,false);
    try {
        roomRenderer_.initialize(device_.Get());
        showDeck();
    } catch(const std::exception& ex) {
        roomFailure_=ex.what();
        outputLog_+=" Room startup failed: "+roomFailure_;
    } catch(...) {
        roomFailure_="Room initialization failed";
        outputLog_+=" "+roomFailure_;
    }
    try {mesh_.initialize(device_.Get());}
    catch(const std::exception& ex) {meshWarning_=ex.what();}
    catch(...) {meshWarning_="Unable to initialize preview shaders";}
}
void GraphicsHost::createSizeDependentResources(video::OutputSize wanted,bool resizeBuffers) {
    // Release all Direct2D and D3D references before resizing the existing flip chain.
    if(d2dContext_) d2dContext_->SetTarget(nullptr);
    lineBrush_.Reset();amberBrush_.Reset();
    whiteBrush_.Reset();greenBrush_.Reset();grayBrush_.Reset();darkBrush_.Reset();
    d2dTarget_.Reset();renderTarget_.Reset();
    context_->ClearState();
    context_->Flush();
    ComPtr<ID3D11Texture2D> buffer;
    auto acquire=[&](video::OutputSize size,bool resize)->video::OutputSize {
        buffer.Reset();
        HRESULT status=S_OK;
        if(resize) {
            status=swapChain_->ResizeBuffers(2,size.width,size.height,DXGI_FORMAT_B8G8R8A8_UNORM,0);
            if(status==DXGI_ERROR_DEVICE_REMOVED || status==DXGI_ERROR_DEVICE_RESET)
                check(status,"ResizeBuffers");
        }
        D3D11_TEXTURE2D_DESC actual{};
        const auto hr=swapChain_->GetBuffer(0,IID_PPV_ARGS(&buffer));
        if(SUCCEEDED(hr))buffer->GetDesc(&actual);
        outputLog_+=std::string(resize?"resize":"inspect")+" request="+std::to_string(size.width)+
            "x"+std::to_string(size.height)+" actual="+std::to_string(actual.Width)+"x"+
            std::to_string(actual.Height)+" hr="+std::to_string(FAILED(hr)?hr:status)+" ";
        return {actual.Width,actual.Height};
    };
    const auto actual=video::acquireOutput(wanted,resizeBuffers,acquire);
    if(!actual.width)throw std::runtime_error("No usable Xbox display buffer. "+outputLog_);
    width_=actual.width;height_=actual.height;
    outputRequest_=wanted;
    recheck_=false;
    check(device_->CreateRenderTargetView(buffer.Get(),nullptr,&renderTarget_),"Backbuffer RTV");
    ComPtr<IDXGISurface> surface;
    check(buffer.As(&surface),"Backbuffer DXGI surface");
    const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
    check(d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(),&props,&d2dTarget_),"Backbuffer D2D bitmap");
    d2dContext_->SetTarget(d2dTarget_.Get());
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0.11f,0.25f,0.29f),&lineBrush_),"line brush");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(1.0f,0.74f,0.33f),&amberBrush_),"warning brush");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0.97f,0.99f,0.98f),&whiteBrush_),"white brush");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0.30f,0.95f,0.72f),&greenBrush_),"green brush");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0.57f,0.72f,0.76f),&grayBrush_),"gray brush");
    check(d2dContext_->CreateSolidColorBrush(D2D1::ColorF(0.025f,0.075f,0.096f),&darkBrush_),"dark brush");
}
void GraphicsHost::ensureSceneTarget(const video::GraphicsSettings& settings) {
    const auto desired=video::internalSize(settings);
    if(sceneTexture_ && desired.width==requestedWidth_ && desired.height==requestedHeight_)return;
    requestedWidth_=desired.width;requestedHeight_=desired.height;
    // Scene texture is a real, independently allocated GPU target. Its size changes with
    // user resolution and scale. The UI never inherits a reduced internal scale.
    d2dContext_->SetTarget(nullptr);
    context_->OMSetRenderTargets(0,nullptr,nullptr);
    context_->Flush();
    sceneBitmap_.Reset();sceneRtv_.Reset();sceneTexture_.Reset();
    sceneWidth_=sceneHeight_=0;
    // If Dev Mode denies the requested allocation, use a safe smaller target and report it.
    std::vector<video::RenderSize> candidates{{desired.width,desired.height},{1920,1080},{1280,720},{640,360}};
    for(const auto& size:candidates) {
        if(size.width>desired.width || size.height>desired.height)continue;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=size.width;d.Height=size.height;d.MipLevels=1;d.ArraySize=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;
        d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&texture)))continue;
        ComPtr<ID3D11RenderTargetView> rtv;
        if(FAILED(device_->CreateRenderTargetView(texture.Get(),nullptr,&rtv)))continue;
        ComPtr<IDXGISurface> surface;
        if(FAILED(texture.As(&surface)))continue;
        ComPtr<ID2D1Bitmap1> bitmap;
        const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
        if(FAILED(d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap)))continue;
        sceneTexture_=texture;sceneRtv_=rtv;sceneBitmap_=bitmap;
        sceneWidth_=size.width;sceneHeight_=size.height;
        break;
    }
    d2dContext_->SetTarget(d2dTarget_.Get());
    if(!sceneTexture_) throw std::runtime_error("No offscreen GPU render target could be allocated");
}
void GraphicsHost::text(const std::wstring& s,float x,float y,bool selected) {
    const auto rc=D2D1::RectF(x,y,1850.0f,y+46.0f);
    d2dContext_->DrawText(s.c_str(),static_cast<UINT32>(s.size()),typeface_.Get(),rc,
        selected?greenBrush_.Get():whiteBrush_.Get(),D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void GraphicsHost::failed(const std::string& reason) {
    loading_=false; meshReady_=false; flat_.Reset();
    preview_={}; preview_.game=currentGame_;
    preview_.name="Preview unavailable"; preview_.warning=reason;
}
std::string GraphicsHost::setPreview(saga::Preview preview) {
    loading_=false; currentGame_=preview.game; meshReady_=false; flat_.Reset();
    preview_=std::move(preview);
    auto& image=preview_.image;
    if(image.rgba.empty())return preview_.warning;
    // Show the color channels even for materials with a transparent effect mask.
    std::string warning=meshWarning_;
    if(warning.empty()) {
        try {
            mesh_.setTexture(device_.Get(),image);
            meshReady_=true;
        } catch(const std::exception& ex) {warning=ex.what();}
    }
    if(!meshReady_)preview_.warning="3D unavailable. Showing flat view.";
    // The D3D shader consumes RGBA. Convert once in place for Direct2D,
    // then let the CPU pixel storage go when this method returns.
    auto pixels=std::move(image.rgba);
    const auto props=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_NONE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),96,96);
    for(std::size_t i=0;i<pixels.size();i+=4)std::swap(pixels[i],pixels[i+2]);
    check(d2dContext_->CreateBitmap(D2D1::SizeU(image.width,image.height),pixels.data(),
        image.width*4,&props,flat_.GetAddressOf()),"Create flat preview");
    return warning;
}
void GraphicsHost::drawPreview(double seconds) {
    const float clear[]={0.016f,0.051f,0.071f,1.0f};
    context_->ClearRenderTargetView(sceneRtv_.Get(),clear);
    const bool cube=showMesh_ && meshReady_;
    // 2D and 3D previews both pass through the selected internal render size.
    d2dContext_->SetTarget(sceneBitmap_.Get());
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(
        static_cast<float>(sceneWidth_)/1920,static_cast<float>(sceneHeight_)/1080));
    auto grid=lineBrush_.Get();
    for(float r:{180.0f,252.0f,324.0f}) {
        d2dContext_->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(1300,528),r,r),grid,1.4f);
    }
    for(int i=0;i<72;++i) {
        const double angle=i*3.14159265/36.0;
        const float dx=static_cast<float>(std::cos(angle)),dy=static_cast<float>(std::sin(angle));
        const float inner=i%6==0?305.0f:317.0f;
        d2dContext_->DrawLine(D2D1::Point2F(1300+inner*dx,528+inner*dy),
            D2D1::Point2F(1300+324*dx,528+324*dy),grid,2);
    }
    if(!loading_ && !cube && flat_) {
        float w=static_cast<float>(preview_.image.width),h=static_cast<float>(preview_.image.height);
        float scale=(std::min)(920.0f/w,650.0f/h);
        const auto rect=D2D1::RectF(1300-scale*w/2,528-scale*h/2,1300+scale*w/2,528+scale*h/2);
        d2dContext_->DrawBitmap(flat_.Get(),rect,1,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    check(d2dContext_->EndDraw(),"Texture preview EndDraw");
    d2dContext_->SetTarget(d2dTarget_.Get());
    if(!loading_ && cube)mesh_.draw(context_.Get(),sceneRtv_.Get(),sceneWidth_,sceneHeight_,
        static_cast<float>(std::fmod(seconds*0.46+0.5,6.283185307)));
}
void GraphicsHost::label(const std::wstring& value,float x,float y,float right,ID2D1Brush* brush,
                         IDWriteTextFormat* font) {
    d2dContext_->DrawText(value.c_str(),static_cast<UINT32>(value.size()),font,
        D2D1::RectF(x,y,right,y+80),brush,D2D1_DRAW_TEXT_OPTIONS_CLIP);
}
void GraphicsHost::drawLabels(const video::GraphicsSettings& settings,float fps) {
    auto mint=greenBrush_.Get(), white=whiteBrush_.Get(), muted=grayBrush_.Get();
    auto cap=caption_.Get();
    auto line=[&](float x,float y,float right,float bottom) {
        d2dContext_->FillRectangle(D2D1::RectF(x,y,right,bottom),lineBrush_.Get());
    };
    line(98,154,1822,156); line(98,908,1822,910); line(750,200,752,852);
    d2dContext_->FillRectangle(D2D1::RectF(98,79,106,126),mint);
    label(L"KOTOR   /   COMPLETE SAGA",130,75,795,white,typeface_.Get());
    label(L"VIEW    /    Return to room",790,83,1260,mint,cap);
    auto perf=L"OUTPUT   "+std::to_wstring(width_)+L" x "+std::to_wstring(height_);
    if(settings.fpsOverlay)perf+=L"    /    "+std::to_wstring(static_cast<int>(std::lround(fps)))+L" FPS";
    label(perf,1340,83,1820,muted,cap);
    auto folder=L"KOTOR"+std::to_wstring(currentGame_);
    label(L"LB    /    RB       GAME FOLDER",100,201,720,muted,cap);
    label(currentGame_==1?L"KOTOR  I":L"KOTOR  II",98,236,720,white,heading_.Get());
    line(100,340,664,342);
    if(loading_) {
        label(L"Reading "+folder+L" ...",100,387,730,mint,typeface_.Get());
    } else {
        const auto& p=preview_;
        auto title=p.calibration?L"BUILT-IN TEST CHART":
            (p.count?L"TEXTURE    "+std::to_wstring(p.index+1)+L"   /   "+std::to_wstring(p.count):L"LOAD ERROR");
        label(title,100,380,732,mint,cap);
        label(wide(p.name),98,420,732,white,typeface_.Get());
        label(wide(p.source),100,477,732,muted,cap);
        if(flat_) {
            label(std::to_wstring(p.image.width)+L" x "+std::to_wstring(p.image.height)+
                (showMesh_ && meshReady_?L"    /    3D":L"    /    FLAT"),100,519,732,white,cap);
        }
        line(100,604,664,606);
        const bool usb=settings.usb(currentGame_);
        label(usb?L"USB DRIVE    /    READ FROM":L"DEVICE PORTAL    /    UPLOAD TO",100,649,732,muted,cap);
        label((usb?L"USB / ":L"LocalState / ")+folder,99,687,732,white,typeface_.Get());
        label(usb?L"PC files     .erf     .tpc     .tga":L"PC files or stored ZIP packs",100,746,732,muted,cap);
        if(!p.warning.empty()) {
            label(wide(p.warning.substr(0,42)),100,795,735,amberBrush_.Get(),cap);
            if(p.warning.size()>42)label(wide(p.warning.substr(42,42)),100,832,735,amberBrush_.Get(),cap);
        }
    }
    label(L"D-PAD   Browse    /    Up or down skips 25",100,948,695,white,cap);
    label(L"A   Rescan",719,948,915,mint,cap);
    label(L"X   Flat / 3D",945,948,1160,white,cap);
    label(L"Y   Graphics test",1190,948,1488,white,cap);
    label(L"MENU   Settings",1550,948,1822,white,cap);
}
void GraphicsHost::drawScene(double elapsedSeconds) {
    // CP1D diagnostic scene only: offscreen Direct3D target, 2D geometry overlay, no KOTOR models.
    const float pulse=static_cast<float>(0.025*std::sin(elapsedSeconds*1.4));
    const float clear[]={0.005f,0.038f+pulse,0.016f,1.0f};
    context_->OMSetRenderTargets(1,sceneRtv_.GetAddressOf(),nullptr);
    context_->ClearRenderTargetView(sceneRtv_.Get(),clear);
    d2dContext_->SetTarget(sceneBitmap_.Get());
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(
        static_cast<float>(sceneWidth_)/1920.0f,static_cast<float>(sceneHeight_)/1080.0f));
    const float shift=static_cast<float>(65.0*std::sin(elapsedSeconds*0.8));
    for(int i=0;i<26;i++) {
        const float x=80.0f+i*72.0f+shift;
        d2dContext_->DrawLine(D2D1::Point2F(x,0),D2D1::Point2F(x-320,1080),grayBrush_.Get(),1.6f);
    }
    for(int i=0;i<13;i++) {
        const float y=40.0f+i*85.0f;
        d2dContext_->DrawLine(D2D1::Point2F(0,y),D2D1::Point2F(1920,y),grayBrush_.Get(),1.3f);
    }
    const float cx=960.0f+static_cast<float>(180.0*std::sin(elapsedSeconds));
    const float cy=565.0f+static_cast<float>(100.0*std::cos(elapsedSeconds));
    d2dContext_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx,cy),42,42),greenBrush_.Get());
    text(L"GPU OFFSCREEN SCENE PROBE / NOT GAMEPLAY",85,840,true);
    check(d2dContext_->EndDraw(),"Offscreen EndDraw");
    d2dContext_->SetTarget(d2dTarget_.Get());
}
void GraphicsHost::draw(const video::GraphicsMenu& menu,float fps,double elapsedSeconds) {
    const auto output=video::presentationSize(menu.settings());
    if(recheck_ || !(output==outputRequest_)) {
        // Recheck only after activation/resize or a target change. Never loop
        // retrying 4K on every frame if the device has fallen back to 1080p.
        createSizeDependentResources(output,!(output==outputRequest_));
    }
    if(movie_ && movie_->playing() && !menu.visible()) {
        d2dContext_->SetTarget(d2dTarget_.Get());
        d2dContext_->BeginDraw();
        d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
        d2dContext_->Clear(D2D1::ColorF(0.f,0.f,0.f));
        movie_->draw(d2dContext_.Get());
        d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(
            static_cast<float>(width_)/1920.0f,static_cast<float>(height_)/1080.0f));
        storyBrush_->SetColor(D2D1::ColorF(0x020D18u,.72f));
        d2dContext_->FillRectangle(D2D1::RectF(1610,965,1820,1022),storyBrush_.Get());
        label(L"A  /  B     Skip",1644,976,1812,whiteBrush_.Get(),small_.Get());
        check(d2dContext_->EndDraw(),"Movie EndDraw");
        check(swapChain_->Present(menu.settings().vsync?1:0,0),"Movie DXGI Present");
        return;
    }
    ensureSceneTarget(menu.settings());
    if(roomView_ && !menu.visible()) {
        try {
            roomRenderer_.draw(context_.Get(),sceneRtv_.Get(),sceneWidth_,sceneHeight_,
                               walker_.eye(),walker_.yaw(),walker_.pitch(),static_cast<float>(elapsedSeconds));
        } catch(const std::exception& e) {
            context_->ClearState();
            roomFailure_=e.what();
            outputLog_+=" Room draw failed: "+roomFailure_;
            roomView_=false;
            drawPreview(elapsedSeconds);
        }
    } else if(probe_ || menu.visible())drawScene(elapsedSeconds);
    else drawPreview(elapsedSeconds);
    const auto& settings=menu.settings();
    d2dContext_->SetTarget(d2dTarget_.Get());
    d2dContext_->BeginDraw();
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Identity());
    d2dContext_->Clear(D2D1::ColorF(0.0f,0.01f,0.0f,1.0f));
    d2dContext_->DrawBitmap(sceneBitmap_.Get(),D2D1::RectF(0,0,static_cast<float>(width_),static_cast<float>(height_)),
        1.0f,D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    d2dContext_->SetTransform(D2D1::Matrix3x2F::Scale(
        static_cast<float>(width_)/1920.0f,static_cast<float>(height_)/1080.0f));
    if(roomView_ && !menu.visible()) {
        if(storyVisible_)drawStoryHud(settings,fps);
        else drawRoomHud(settings,fps);
    }
    else if(!probe_ && !menu.visible()) {
        drawLabels(settings,fps);
        if(!roomFailure_.empty())label(L"CP1G   "+wide(roomFailure_),770,865,1800,amberBrush_.Get(),caption_.Get());
    } else drawDiagnostics(menu,fps);
    check(d2dContext_->EndDraw(),"Backbuffer EndDraw");
    check(swapChain_->Present(settings.vsync?1:0,0),"DXGI Present");
}
void GraphicsHost::note(const std::string& message,int seconds) {
    roomNote_=message;
    noteUntil_=std::chrono::steady_clock::now()+std::chrono::seconds(seconds);
}
void GraphicsHost::setRoom(const saga::Room& room,const std::string& title) {
    saga::RoomWalker next;
    next.reset(room.walk,room.startingFaces);
    clearStory();
    roomReady_=false;
    roomView_=false;
    roomRenderer_.upload(device_.Get(),room);
    onDeck_=room.builtin;
    walker_=std::move(next);
    roomTitle_=title;
    roomFailure_.clear();
    roomNote_.clear();
    roomView_=roomReady_=true;
    probe_=false;
    help_=false;
    intro_=true;
    introUntil_=std::chrono::steady_clock::now()+std::chrono::seconds(9);
}
void GraphicsHost::showDeck() {
    auto room=saga::makeDeck();
    setRoom(room,room.name);
}
void GraphicsHost::storyFrame(const saga::StoryHud& hud,const std::vector<saga::ActorState>& actors) {
    hud_=hud;
    roomRenderer_.setActors(actors);
    storyVisible_=true;
}
void GraphicsHost::clearStory() {
    storyVisible_=false;
    hud_={};
    labels_={};
    movie_.reset();
    roomRenderer_.setActors({});
}
void GraphicsHost::drawStoryHud(const video::GraphicsSettings& settings,float fps) {
    // 1920 x 1080 design units, drawn at display resolution after scene scaling.
    // Keep the play area inside a five percent TV-safe margin on each edge.
    using Color=UINT32;
    constexpr Color navy=0x041424,ink=0x02101E,edge=0x28647F,blue=0x184C68;
    constexpr Color ice=0xEAF9FF,aqua=0x79E6FF,gold=0xFFD486,red=0xFF8876;
    const auto& h=hud_;
    auto dc=d2dContext_.Get();
    auto brush=[&](Color color,float opacity=1.0f) {
        storyBrush_->SetColor(D2D1::ColorF(color,opacity));
        return storyBrush_.Get();
    };
    auto rect=[&](float l,float t,float r,float b,Color c,float opacity=1.0f) {
        dc->FillRectangle(D2D1::RectF(l,t,r,b),brush(c,opacity));
    };
    auto line=[&](float x,float y,float u,float v,Color c,float weight=2.0f) {
        dc->DrawLine(D2D1::Point2F(x,y),D2D1::Point2F(u,v),brush(c),weight);
    };
    auto plate=[&](float l,float t,float r,float b,Color accent) {
        const auto shape=D2D1::RoundedRect(D2D1::RectF(l,t,r,b),8,8);
        dc->FillRoundedRectangle(shape,brush(navy,.93f));
        dc->DrawRoundedRectangle(shape,brush(edge),1.5f);
        rect(l+15,t-1,l+78,t+2,accent);
    };
    auto meter=[&](float x,float y,float w,float height,float value,Color color) {
        rect(x,y,x+w,y+height,blue);
        rect(x,y,x+w*std::clamp(value,0.0f,1.0f),y+height,color);
    };
    // Reflow only text that changes. Use actual glyph metrics for line breaks
    // and row heights, including UTF-8 subtitles from the PC dialogue table.
    auto typeset=[&](std::size_t slot,const std::string& s,IDWriteTextFormat* font,float wrap=0.f)
                 ->const HudLabel& {
        auto& item=labels_[slot];
        if(item.value==s && item.font==font && item.wrapWidth==wrap)return item;
        item={};item.value=s;item.font=font;item.wrapWidth=wrap;
        const auto w=fromUtf8(s);
        if(w.empty())return item;
        if(FAILED(dwrite_->CreateTextLayout(w.c_str(),static_cast<UINT32>(w.size()),font,
            wrap>0?wrap:32000.f,32000.f,&item.layout)))return item;
        if(wrap>0)item.layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        DWRITE_TEXT_METRICS metrics{};
        if(SUCCEEDED(item.layout->GetMetrics(&metrics))) {
            item.height=std::ceil(metrics.height);
            item.width=std::ceil(metrics.width);
        }
        return item;
    };
    const float sx=static_cast<float>(width_)/1920,sy=static_cast<float>(height_)/1080;
    auto paint=[&](const HudLabel& textRun,Color c,float l,float t,float r,float b,float align=0.f) {
        if(!textRun.layout || textRun.width<=0 || textRun.height<=0 || l>=r || t>=b)return;
        const float scale=(std::min)({1.0f,(r-l)/textRun.width,(b-t)/textRun.height});
        const float x=l+(r-l-scale*textRun.width)*align,y=t+(b-t-scale*textRun.height)*.5f;
        dc->SetTransform(D2D1::Matrix3x2F(sx*scale,0,0,sy*scale,x*sx,y*sy));
        dc->DrawTextLayout(D2D1::Point2F(0,0),textRun.layout.Get(),brush(c));
        dc->SetTransform(D2D1::Matrix3x2F::Scale(sx,sy));
    };
    auto cap=caption_.Get(),hint=small_.Get(),face=typeface_.Get();
    const auto& controls=typeset(1,h.controls,cap);
    const auto& feedback=typeset(2,!roomNote_.empty() && std::chrono::steady_clock::now()<noteUntil_
        ?roomNote_:h.feedback,cap);
    const bool modal=!h.title.empty();
    if(modal) {
        // Dialogue grows upwards from the bottom edge, leaving the speaker in
        // view. Other menus use a centered panel with a dimmed background.
        const float left=h.dialogue?100.f:226.f,right=1920-left;
        const float bodyWidth=right-left-76;
        const auto& body=typeset(17,h.body,speech_.Get(),bodyWidth);
        const float bodyHeight=(std::min)(body.height,h.dialogue?208.f:270.f);
        const int count=static_cast<int>(h.choices.size());
        const int cursor=std::clamp(h.selected,0,(std::max)(0,count-1));
        const float header=h.dialogue?63.f:100.f;
        const float textBlock=bodyHeight>0?bodyHeight+20:0;
        float height=header+textBlock+77;
        int visible=(std::min)(5,count);
        int first=0;
        float rowHeight[5]{};
        // Scroll around the cursor instead of pushing the controls off screen
        // when several long replies wrap onto multiple lines.
        for(;;) {
            first=std::clamp(cursor-visible/2,0,count-visible);
            float total=0;
            for(int i=0;i<visible;++i) {
                const auto& row=typeset(18+i,h.choices[first+i],cap,bodyWidth-64);
                rowHeight[i]=std::clamp(row.height+13,51.f,93.f);
                total+=rowHeight[i];
            }
            if(visible<=2 || height+total<=(h.dialogue?552.f:810.f)) {
                height+=total;
                break;
            }
            --visible;
        }
        const float top=h.dialogue?1022-height:540-height/2;
        const float bottom=top+height;
        if(!h.dialogue)rect(0,0,1920,1080,ink,.52f);
        plate(left,top,right,bottom,gold);
        const float x=left+38,end=right-38;
        paint(typeset(15,h.title,h.dialogue?face:heading_.Get()),gold,x,top+4,end-180,top+header);
        if(count>1)paint(typeset(16,std::to_string(cursor+1)+"   /   "+std::to_string(count),hint),
                          aqua,end-164,top+4,end,top+header,1);
        float y=top+header;
        paint(body,ice,x,y,end,y+bodyHeight);
        y+=textBlock;
        for(int i=0;i<visible;++i) {
            const float next=y+rowHeight[i];
            const bool selected=first+i==cursor;
            if(selected) {
                rect(x-11,y,end+11,next-2,blue);
                rect(x-11,y,x-6,next-2,gold);
                const float mid=(y+next)*.5f-1;
                line(x+14,mid-9,x+24,mid,gold,3);
                line(x+24,mid,x+14,mid+9,gold,3);
            } else {
                rect(x+15,(y+next)*.5f-3,x+21,(y+next)*.5f+3,edge);
            }
            paint(labels_[18+i],selected?gold:ice,x+48,y+3,end,next-5);
            y=next;
        }
        line(x,bottom-62,end,bottom-62,edge,1.5f);
        paint(controls,aqua,x,bottom-59,end,bottom-5);
        if(feedback.width>0) {
            plate(100,57,1570,119,gold);
            paint(feedback,gold,125,60,1545,116);
        }
    } else {
        if(!h.area.empty() || !h.objective.empty()) {
            const auto& task=typeset(4,h.objective,cap,682);
            const float bottom=122+(std::min)(task.height,77.f);
            plate(100,57,834,bottom,aqua);
            paint(typeset(3,h.area,hint),aqua,126,67,808,104);
            paint(task,ice,126,105,808,bottom-13);
        }
        if(h.waypoint && std::isfinite(h.bearing) && std::isfinite(h.distance)) {
            // The pointer follows the next walkable turn. At zero bearing the
            // tip points up, and clockwise bearings lead to the right.
            plate(1514,57,1820,181,gold);
            constexpr float cx=1583,cy=119;
            dc->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx,cy),43,43),brush(edge),3);
            for(int i=0;i<4;++i) {
                const float angle=1.57079633f*static_cast<float>(i),dx=std::sin(angle),dy=-std::cos(angle);
                line(cx+37*dx,cy+37*dy,cx+46*dx,cy+46*dy,i?aqua:gold,3);
            }
            const float dx=std::sin(h.bearing),dy=-std::cos(h.bearing);
            const float tx=cx+27*dx,ty=cy+27*dy;
            line(cx-23*dx,cy-23*dy,tx,ty,gold,5);
            for(float side:{-16.f,16.f})
                line(tx,ty,cx+5*dx+side*dy,cy+5*dy-side*dx,gold,5);
            const auto metres=std::lround(std::clamp(h.distance,0.f,99999.f));
            paint(typeset(6,"ROUTE",hint),aqua,1658,72,1794,110);
            paint(typeset(5,std::to_string(metres)+" m",face),gold,1658,108,1794,161);
        }
        if(!h.enemy.empty()) {
            plate(868,57,1480,181,red);
            paint(typeset(7,h.enemy,cap),ice,894,69,1290,105);
            paint(typeset(8,std::to_string(h.enemyHp)+" / "+std::to_string(h.enemyMax),hint),
                  red,1300,69,1454,105,1);
            meter(894,112,560,10,static_cast<float>(h.enemyHp)/static_cast<float>((std::max)(1,h.enemyMax)),red);
            paint(typeset(9,h.recovery>=1?"READY":"RECOVERING",hint),aqua,894,129,1064,172);
            meter(1075,149,379,5,h.recovery,aqua);
        }
        const float y=h.controls.empty()?1022.f:948.f;
        const float t=y-(h.companion.empty()?132.f:172.f);
        plate(100,t,620,y,aqua);
        paint(typeset(10,h.player,cap),ice,126,t+10,474,t+51);
        paint(typeset(12,"LV  "+std::to_string(h.level),hint),gold,476,t+10,594,t+51,1);
        const float hp=static_cast<float>(h.health)/static_cast<float>((std::max)(1,h.maxHealth));
        meter(126,t+59,468,11,hp,hp<=.25f?red:aqua);
        const auto items=std::to_string(h.health)+" / "+std::to_string(h.maxHealth)+" HP      "+
            std::to_string(h.medpacks)+(h.medpacks==1?" Medpac      ":" Medpacs      ")+
            std::to_string(h.grenades)+(h.grenades==1?" Grenade":" Grenades");
        paint(typeset(13,items,hint),ice,126,t+77,594,t+119);
        if(!h.companion.empty())
            paint(typeset(11,h.companion,hint),aqua,126,t+119,594,y-10);
        if(!h.prompt.empty()) {
            plate(644,y-74,1820,y,gold);
            paint(typeset(14,h.prompt,face),gold,670,y-70,1794,y-4,.5f);
        }
        if(feedback.width>0) {
            plate(644,y-154,1820,y-90,aqua);
            paint(feedback,ice,670,y-151,1794,y-93,.5f);
        }
        if(!h.controls.empty()) {
            rect(100,964,1820,1022,ink,.9f);
            paint(controls,aqua,124,967,1796,1019,.5f);
        }
    }
    if(settings.fpsOverlay) {
        const float y=!modal && h.waypoint?196.f:57.f;
        rect(1646,y,1820,y+54,ink,.9f);
        paint(typeset(0,std::to_string(static_cast<int>(std::lround(fps)))+" FPS",hint),
              aqua,1660,y,1806,y+54,.5f);
    }
}
void GraphicsHost::drawRoomHud(const video::GraphicsSettings& settings,float fps) {
    const auto now=std::chrono::steady_clock::now();
    const bool intro=intro_ && now<introUntil_;
    auto panel=[&](float x,float y,float right,float bottom) {
        darkBrush_->SetOpacity(.88f);
        d2dContext_->FillRectangle(D2D1::RectF(x,y,right,bottom),darkBrush_.Get());
        darkBrush_->SetOpacity(1);
        d2dContext_->FillRectangle(D2D1::RectF(x,y,x+5,bottom),greenBrush_.Get());
    };
    auto cap=caption_.Get();
    if(help_ || intro) {
        panel(98,65,950,134);
        label(wide(roomTitle_),123,81,938,whiteBrush_.Get(),cap);
    }
    if(settings.fpsOverlay) {
        panel(1615,65,1818,134);
        label(std::to_wstring(static_cast<int>(std::lround(fps)))+L" FPS",1653,81,1810,greenBrush_.Get(),cap);
    }
    if(help_) {
        panel(98,190,909,824);
        text(L"Room controls",130,219,true);
        const wchar_t* lines[]={
            L"Left stick   /   Move       Right stick   /   Look",
            L"RT   /   Sprint       X   /   Reset position",
            L"LB   /   Play KOTOR I       RB   /   Explore KOTOR II",
            L"A   /   Rescan selected game folder",
            L"D-pad   /   Starting room   /   Up or down 25",
            L"B   /   Return to observation deck",
            L"View   /   Texture viewer       Menu   /   Settings",
            L"Internal   /   LocalState/KOTOR1/KOTOR1_Prologue.zip"
        };
        float y=295;
        for(const auto& line:lines){label(line,130,y,893,whiteBrush_.Get(),cap);y+=62;}
    }
    if(now<noteUntil_ && !roomNote_.empty()) {
        panel(98,918,1820,1007);
        label(wide(roomNote_.substr(0,106)),126,943,1805,amberBrush_.Get(),cap);
    } else if(intro && !help_) {
        panel(98,923,1660,1002);
        label(L"LB   Play KOTOR I",123,943,385,greenBrush_.Get(),cap);
        label(L"RB   Explore KOTOR II       LS   Move       RS   Look       Y   Controls       Menu   Settings",
              409,943,1645,whiteBrush_.Get(),cap);
    } else if(onDeck_ && !help_) {
        panel(98,932,593,1002);
        label(L"LB   Play KOTOR I",123,948,384,greenBrush_.Get(),cap);
        label(L"Y   Controls",398,948,576,whiteBrush_.Get(),cap);
    }
}
void GraphicsHost::drawDiagnostics(const video::GraphicsMenu& menu,float fps) {
    const auto& settings=menu.settings();
    if(menu.visible()) {
        const auto cap=caption_.Get();
        auto panel=[&](float left,float right) {
            d2dContext_->FillRectangle(D2D1::RectF(left,214,right,903),darkBrush_.Get());
            d2dContext_->FillRectangle(D2D1::RectF(left,214,right,219),greenBrush_.Get());
        };
        d2dContext_->Clear(D2D1::ColorF(0.025f,0.055f,0.076f));
        label(L"Settings",98,78,755,whiteBrush_.Get(),heading_.Get());
        label(L"KOTOR    /    COMPLETE SAGA      +      CP1G  0.1.6.1",1120,106,1820,grayBrush_.Get(),cap);
        panel(98,1000);
        panel(1034,1822);
        label(L"GRAPHICS",144,255,966,greenBrush_.Get(),cap);
        label(L"STORAGE",1080,255,1788,greenBrush_.Get(),cap);
        const auto lines=menu.lines();
        for(int i=0;i<static_cast<int>(lines.size());++i) {
            const bool selected=i==menu.selected();
            const bool storage=i>=video::GraphicsMenu::storageStart;
            const float x=storage?1080.f:144.f;
            const float y=325.f+(storage?i-video::GraphicsMenu::storageStart:i)*73.f;
            const float right=storage?1788.f:966.f;
            if(selected)d2dContext_->FillRectangle(D2D1::RectF(x-17,y-7,right,y+54),greenBrush_.Get());
            label(wide(lines[i]),x,y,right,selected?darkBrush_.Get():whiteBrush_.Get(),typeface_.Get());
        }
        label(L"Internal",1080,523,1780,whiteBrush_.Get(),typeface_.Get());
        label(L"LocalState / KOTOR1 or KOTOR2   +   stored ZIP",1080,576,1780,grayBrush_.Get(),cap);
        label(L"USB",1080,655,1780,whiteBrush_.Get(),typeface_.Get());
        label(L"Place KOTOR1 or KOTOR2 at the drive root.",1080,708,1780,grayBrush_.Get(),cap);
        label(L"Close settings, then press LB or RB to load.",1080,813,1780,greenBrush_.Get(),cap);
        label(L"D-pad   Navigate and adjust      /      A   Change      /      B   Back",98,951,1160,whiteBrush_.Get(),cap);
        label(L"OUTPUT   "+std::to_wstring(width_)+L" x "+std::to_wstring(height_),1430,951,1820,grayBrush_.Get(),cap);
        return;
    }
    d2dContext_->FillRectangle(D2D1::RectF(45,28,1870,425),darkBrush_.Get());
    text(L"KOTOR COMPLETE SAGA / CP1G 0.1.6.1    -    GRAPHICS TEST",90,60,true);
    text(L"NATIVE DIRECT3D 11 RENDER TARGET PROBE",90,115);
    text(L"DISPLAY BACKBUFFER: " + std::to_wstring(width_) + L" x " + std::to_wstring(height_),90,173);
    text(L"REQUESTED INTERNAL: " + std::to_wstring(requestedWidth_) + L" x " + std::to_wstring(requestedHeight_),90,225);
    text(L"ALLOCATED INTERNAL: " + std::to_wstring(sceneWidth_) + L" x " + std::to_wstring(sceneHeight_),90,278);
    text(L"TARGET CAP: " + std::to_wstring(settings.fpsCap) + L" FPS / VSYNC: " +(settings.vsync?L"ON":L"OFF"),90,331);
    if(settings.fpsOverlay)text(L"MEASURED LOOP: " + std::to_wstring(static_cast<int>(std::lround(fps))) + L" FPS",90,384,true);
    text(L"Y   Texture viewer    /    Menu   Settings",80,945);
    text(L"4K/120 SELECTION DOES NOT GUARANTEE DISPLAY OR GAME PERFORMANCE",80,994);
}
void GraphicsHost::trim() {
    ComPtr<IDXGIDevice3> dxgi;
    if(SUCCEEDED(device_.As(&dxgi)))dxgi->Trim();
}
} // namespace kotor::xbox
