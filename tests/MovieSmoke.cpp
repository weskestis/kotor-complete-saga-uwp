// SPDX-License-Identifier: GPL-3.0-or-later
// Windows WARP movie smoke test. Generate a solid JPEG and silence, render
// through the same player as the UWP, then inspect the letterboxed output.
#include "StoryMovie.hpp"
#include "GameFiles.hpp"
#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Bytes=std::vector<BYTE>;
void require(bool condition,const char* step) {
    if(!condition)throw std::runtime_error(step);
}
void check(HRESULT hr,const char* step) {
    if(FAILED(hr))throw std::runtime_error(std::string(step)+", HRESULT "+std::to_string(hr));
}
Bytes makeImage() {
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,
                           IID_PPV_ARGS(wic.GetAddressOf())),"WIC");
    ComPtr<IStream> stream;
    check(CreateStreamOnHGlobal(nullptr,TRUE,&stream),"Create memory stream");
    ComPtr<IWICBitmapEncoder> encoder;
    check(wic->CreateEncoder(GUID_ContainerFormatJpeg,nullptr,&encoder),"JPEG encoder");
    check(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache),"Encoder init");
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame,nullptr),"Frame");
    check(frame->Initialize(nullptr),"Frame init");
    check(frame->SetSize(16,8),"Frame dimensions");
    auto fmt=GUID_WICPixelFormat24bppBGR;
    check(frame->SetPixelFormat(&fmt),"Pixel format");
    require(IsEqualGUID(fmt,GUID_WICPixelFormat24bppBGR),"Expected BGR");
    Bytes data(16*8*3);
    for(std::size_t i=2;i<data.size();i+=3)data[i]=255;
    check(frame->WritePixels(8,16*3,static_cast<UINT>(data.size()),data.data()),"Write JPEG");
    check(frame->Commit(),"Commit frame");
    check(encoder->Commit(),"Commit JPEG");
    STATSTG stat{};
    check(stream->Stat(&stat,STATFLAG_NONAME),"Length");
    data.resize(static_cast<std::size_t>(stat.cbSize.QuadPart));
    check(stream->Seek({},STREAM_SEEK_SET,nullptr),"Rewind");
    check(stream->Read(data.data(),static_cast<ULONG>(data.size()),nullptr),"Read JPEG");
    return data;
}
void append(Bytes& dst,UINT32 word) {
    for(int i=0;i<32;i+=8)dst.push_back(static_cast<BYTE>(word>>i));
}
Bytes makeMovie() {
    const auto jpeg=makeImage();
    Bytes data{'K','M','V','1'};
    for(auto word:{16u,8u,10u,1u,10u,32000u,32000u})append(data,word);
    for(int i=0;i<10;++i)append(data,static_cast<UINT32>(jpeg.size()));
    data.resize(data.size()+32000*4); // one second of stereo silence
    for(int i=0;i<10;++i)data.insert(data.end(),jpeg.begin(),jpeg.end());
    UINT32 crc=~0u;
    for(BYTE b:data) {
        crc^=b;
        for(int i=0;i<8;++i)crc=(crc>>1)^((crc&1u)?0xedb88320u:0u);
    }
    append(data,~crc);
    return data;
}
void smoke() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> gpu;
    check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,
        nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&gpu),"D3D WARP");
    ComPtr<IDXGIDevice> dxgi;
    check(device.As(&dxgi),"DXGI");
    ComPtr<ID2D1Device> d2d;
    check(D2D1CreateDevice(dxgi.Get(),nullptr,&d2d),"D2D device");
    ComPtr<ID2D1DeviceContext> context;
    check(d2d->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE,&context),"D2D context");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=128;
    desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target;
    check(device->CreateTexture2D(&desc,nullptr,&target),"Texture");
    ComPtr<IDXGISurface> surface;
    check(target.As(&surface),"Surface");
    const auto props=D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET|D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(desc.Format,D2D1_ALPHA_MODE_IGNORE),96.f,96.f);
    ComPtr<ID2D1Bitmap1> bitmap;
    check(context->CreateBitmapFromDxgiSurface(surface.Get(),&props,&bitmap),"Target");
    context->SetTarget(bitmap.Get());
    context->SetDpi(96.f,96.f);

    auto bytes=makeMovie();
    saga::GameFiles files;
    files.files.push_back({"01A.KMV",[&bytes] {
        return std::make_unique<std::istringstream>(std::string(bytes.begin(),bytes.end()));
    }});
    files.files.push_back({"01c.kmv",files.files.front().open});
    kotor::xbox::StoryMovie movie;
    require(movie.load(files),"Load synthetic clip");
    require(!movie.start("01f"),"Missing clip should not start");
    require(movie.start("escape"),"Start escape sequence");
    movie.stop();
    require(!movie.playing(),"Skip escape sequence");
    require(movie.start("intro"),"Start intro");
    movie.pause(true);
    context->BeginDraw();
    context->Clear(D2D1::ColorF(0.f,1.f,0.f,1.f));
    movie.draw(context.Get());
    check(context->EndDraw(),"Draw");
    require(movie.playing(),"Paused frame should still be visible");
    movie.pause(false);
    movie.stop();
    require(!movie.playing(),"Stop");
    bytes.back()^=1;
    require(!movie.load(files) && !movie.start("01a"),"Reject bad CRC");

    desc.Usage=D3D11_USAGE_STAGING;
    desc.BindFlags=0;
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    check(device->CreateTexture2D(&desc,nullptr,&staging),"Readback texture");
    gpu->CopyResource(staging.Get(),target.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    check(gpu->Map(staging.Get(),0,D3D11_MAP_READ,0,&mapped),"Map pixels");
    const auto top=static_cast<const BYTE*>(mapped.pData)+64*4;
    const auto middle=top+mapped.RowPitch*64;
    const bool black=top[0]<8 && top[1]<8 && top[2]<8;
    const bool red=middle[0]<8 && middle[1]<8 && middle[2]>240;
    gpu->Unmap(staging.Get(),0);
    require(black && red,"Expected a red frame and a black letterbox");
    std::cout<<"WIC decode, D2D playback, skip, pause and CRC checks passed\n";
}
}
int main() {
    const HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    try {
        check(hr,"COM");
        smoke();
    } catch(const std::exception& e) {
        std::cerr<<"Movie test failed. "<<e.what()<<'\n';
        if(SUCCEEDED(hr))CoUninitialize();
        return 1;
    }
    CoUninitialize();
    return 0;
}
