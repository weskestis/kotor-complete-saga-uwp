// SPDX-License-Identifier: GPL-3.0-or-later
// Host only. Read back the actual shared menu drawing code, using WARP.
// The fixture contains synthetic text and geometry only.
#pragma once
#include "Overlay.hpp"
#pragma comment(lib,"d2d1.lib")
#pragma comment(lib,"dwrite.lib")

static void init_overlay(ID3D11Device* device,k1::ui::Overlay& g){
    using namespace k1::ui;
    ComPtr<IDXGIDevice> dx;
    check(device->QueryInterface(IID_PPV_ARGS(&dx)));
    ComPtr<ID2D1Factory1> factory;
    ComPtr<ID2D1Device> d2device;
    check(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,factory.GetAddressOf()));
    check(factory->CreateDevice(dx.Get(),&d2device));
    check(d2device->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&g.d2));
    g.init_text();
}

static void bind_overlay(k1::ui::Overlay& g,ID3D11Texture2D* output,float dpi){
    using namespace k1::ui;
    ComPtr<IDXGISurface> surface;
    check(output->QueryInterface(IID_PPV_ARGS(&surface)));
    ComPtr<ID2D1Bitmap1> bitmap;
    auto options=D2D1::BitmapProperties1(D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_IGNORE),dpi,dpi);
    check(g.d2->CreateBitmapFromDxgiSurface(surface.Get(),&options,&bitmap));
    g.d2->SetTarget(bitmap.Get());
    g.d2->SetDpi(dpi,dpi);
}

static void overlay_test(ID3D11Device* device,ID3D11DeviceContext* context){
    using namespace k1::ui;
    Overlay g;
    init_overlay(device,g);
    // Long strings must be shortened to a single row without spilling
    // behind the price, scrollbar or adjacent row.
    DWRITE_TEXT_METRICS metrics{};
    check(g.single_line(29,std::string(150,'W'),400,false)->GetMetrics(&metrics));
    need(metrics.lineCount==1&&metrics.width<401,"Long choice exceeded its column");
    unsigned frames=0;
    for(unsigned height:{720u,1080u,1440u,2160u}){
        k1::DisplayMode mode;
        mode.height=height;mode.width=height/9*16;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=mode.width;desc.Height=mode.height;
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> output,staging;
        check(device->CreateTexture2D(&desc,nullptr,&output));
        desc.Usage=D3D11_USAGE_STAGING;
        desc.BindFlags=0;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&desc,nullptr,&staging));
        bind_overlay(g,output.Get(),mode.ui_dpi());
        for(bool classic:{false,true})for(unsigned margin:{100u,95u,90u})for(int page:{0,1}){
            mode.classic=classic;mode.safe_percent=margin;
            g.d2->BeginDraw();
            g.d2->Clear(D2D1::ColorF(0x203040u));
            g.begin_ui(mode);
            if(!page){
                g.pause_choices("Northern station",7,"Slot 5",true,true);
                g.label(1000,314,38,paper,"A very long character name",750);
                g.paragraph(1000,591,28,paper,std::string(600,'W'),742,168,true);
            }else{
                g.heading("OPTIONS    /    2 OF 2","Display and performance","Left / Right    Adjust          B    Save and return");
                g.display_choices(mode,mode,k1::Profile::AspectRatio);
            }
            g.status_line("A sample notice to check separation from the menu and counter",
                          "2160p    /    120 app FPS    /    120 target    /    120 Hz");
            g.finish_ui();
            check(g.d2->EndDraw());
            context->CopyResource(staging.Get(),output.Get());
            D3D11_MAPPED_SUBRESOURCE map{};
            check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map));
            // Compute expected coordinates independently of the UI transform.
            const float px=height/1080.f*(classic?.75f:1.f)*margin/100;
            auto sample=[&](float x,float y){
                auto u=static_cast<unsigned>(mode.width*.5f+(x-960)*px);
                auto v=static_cast<unsigned>(height*.5f+(y-540)*px);
                auto scan=static_cast<const unsigned char*>(map.pData)+v*map.RowPitch;
                return reinterpret_cast<const Pixel*>(scan)[u]&0xffffffu;
            };
            auto bright=[&](int left,int top,int right,int bottom){
                for(int y=top;y<bottom;++y)for(int x=left;x<right;++x)
                    if((sample(float(x),float(y))&0xff00u)>0x7800u)return true;
                return false;
            };
            const int y=page?259+67*4:292+68*7;
            const auto stripe=sample(page?154.5f:150.5f,float(y+25));
            const bool selected=(stripe&0xff00u)>0x9800u && bright(166,y+6,430,y+48);
            const bool header=bright(145,142,940,216),footer=bright(148,937,1000,978);
            const bool detail=page?bright(1110,y,1600,y+53):bright(1000,591,1730,759);
            const bool notifications=bright(108,13,760,51)&&bright(1252,14,1740,48);
            const auto corner=static_cast<const Pixel*>(map.pData)[0]&0xffffffu;
            context->Unmap(staging.Get(),0);
            need(selected,"Missing or shifted highlighted row");
            need(header&&footer&&detail,"Missing title, details or footer");
            need(notifications,"Missing or displaced notice and counter");
            need(classic?corner==0:corner!=0,"Incorrect widescreen or classic bounds");
            ++frames;
        }
        for(bool classic:{false,true})for(unsigned margin:{100u,95u,90u}){
            mode.classic=classic;mode.safe_percent=margin;
            g.d2->BeginDraw();
            g.d2->Clear(D2D1::ColorF(0x203040u));
            g.begin_ui(mode);
            g.fill(0,0,W,H,0);
            g.finish_ui();
            check(g.d2->EndDraw());
            context->CopyResource(staging.Get(),output.Get());
            D3D11_MAPPED_SUBRESOURCE map{};
            check(context->Map(staging.Get(),0,D3D11_MAP_READ,0,&map));
            bool covered=true;
            for(unsigned y:{0u,height/4,height/2,3*height/4,height-1}){
                auto scan=static_cast<const unsigned char*>(map.pData)+y*map.RowPitch;
                for(unsigned x=0;x<mode.width;++x)
                    if(reinterpret_cast<const Pixel*>(scan)[x]&0xffffffu)covered=false;
            }
            context->Unmap(staging.Get(),0);
            need(covered,"UI scaling left gaps at fade or credits edges");
        }
        g.d2->SetTarget(nullptr);
    }
    std::printf("Direct2D and DirectWrite passed %u pause and display screens plus 24 fade checks across 4 resolutions, 2 aspect ratios and 3 safe areas.\n",frames);
}
