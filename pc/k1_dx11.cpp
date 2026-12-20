// SPDX-License-Identifier: GPL-2.0-or-later
// Offscreen pass for the original game's color and depth buffers. The SDL
// window owns presentation; using a second CoreWindow swapchain would fail.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cstdint>
#include <vector>
#include <cstring>
#include <memory>
#include <mutex>
#include "k1_vs.inc"
#include "k1_ps.inc"
#pragma comment(lib,"d3d11.lib")

namespace {
using Microsoft::WRL::ComPtr;
void requireDX(HRESULT hr) { if (FAILED(hr)) throw hr; }
struct Frame { float sx, sy, depth, strength; };
struct Pipeline {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11SamplerState> clampSampler;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11Buffer> frame;
    ComPtr<ID3D11Texture2D> scene, depth, target, copy;
    ComPtr<ID3D11ShaderResourceView> sceneView, depthView;
    ComPtr<ID3D11RenderTargetView> targetView;
    UINT width=0, height=0;
    Pipeline() {
        D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
#ifdef K1_TEST_DX
        constexpr auto driver=D3D_DRIVER_TYPE_WARP;
#else
        constexpr auto driver=D3D_DRIVER_TYPE_HARDWARE;
#endif
        requireDX(D3D11CreateDevice(nullptr,driver,nullptr,0,&level,1,D3D11_SDK_VERSION,
                                   dev.GetAddressOf(),nullptr,ctx.GetAddressOf()));
        requireDX(dev->CreateVertexShader(k1VS,sizeof(k1VS),nullptr,vs.GetAddressOf()));
        requireDX(dev->CreatePixelShader(k1PS,sizeof(k1PS),nullptr,ps.GetAddressOf()));
        D3D11_SAMPLER_DESC smp{};
        smp.AddressU=smp.AddressV=smp.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        smp.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        smp.ComparisonFunc=D3D11_COMPARISON_NEVER;
        smp.MaxAnisotropy=1;
        smp.MaxLOD=D3D11_FLOAT32_MAX;
        requireDX(dev->CreateSamplerState(&smp,clampSampler.GetAddressOf()));
        D3D11_RASTERIZER_DESC rs{};
        rs.FillMode=D3D11_FILL_SOLID;
        rs.CullMode=D3D11_CULL_NONE;
        rs.DepthClipEnable=TRUE;
        requireDX(dev->CreateRasterizerState(&rs,raster.GetAddressOf()));
        D3D11_BUFFER_DESC b{};
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        b.ByteWidth=sizeof(Frame);
        requireDX(dev->CreateBuffer(&b,nullptr,frame.GetAddressOf()));
    }
    void resize(UINT w, UINT h) {
        if (width==w && height==h) return;
        ctx->ClearState();
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w; d.Height=h;
        d.SampleDesc.Count=d.MipLevels=d.ArraySize=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        requireDX(dev->CreateTexture2D(&d,nullptr,scene.ReleaseAndGetAddressOf()));
        requireDX(dev->CreateShaderResourceView(scene.Get(),nullptr,sceneView.ReleaseAndGetAddressOf()));
        d.Format=DXGI_FORMAT_R32_FLOAT;
        requireDX(dev->CreateTexture2D(&d,nullptr,depth.ReleaseAndGetAddressOf()));
        requireDX(dev->CreateShaderResourceView(depth.Get(),nullptr,depthView.ReleaseAndGetAddressOf()));
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;
        requireDX(dev->CreateTexture2D(&d,nullptr,target.ReleaseAndGetAddressOf()));
        requireDX(dev->CreateRenderTargetView(target.Get(),nullptr,targetView.ReleaseAndGetAddressOf()));
        d.BindFlags=0;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        requireDX(dev->CreateTexture2D(&d,nullptr,copy.ReleaseAndGetAddressOf()));
        width=w; height=h;
    }
    void process(UINT w,UINT h,unsigned char* pixels,const float* z,float strength) {
        resize(w,h);
        Frame params={1.f/w,1.f/h,z?1.f:0.f,strength};
        ctx->UpdateSubresource(frame.Get(),0,nullptr,&params,0,0);
        ctx->UpdateSubresource(scene.Get(),0,nullptr,pixels,4*w,0);
        if(z)ctx->UpdateSubresource(depth.Get(),0,nullptr,z,4*w,0);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(vs.Get(),nullptr,0);
        ctx->PSSetShader(ps.Get(),nullptr,0);
        ctx->PSSetSamplers(0,1,clampSampler.GetAddressOf());
        ctx->PSSetConstantBuffers(0,1,frame.GetAddressOf());
        ID3D11ShaderResourceView* srvs[2]={sceneView.Get(),z?depthView.Get():nullptr};
        ctx->PSSetShaderResources(0,2,srvs);
        ctx->RSSetState(raster.Get());
        const D3D11_VIEWPORT vp={0,0,float(w),float(h),0,1};
        ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,targetView.GetAddressOf(),nullptr);
        ctx->Draw(3,0);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ID3D11ShaderResourceView* empty[2]{};
        ctx->PSSetShaderResources(0,2,empty);
        ctx->CopyResource(copy.Get(),target.Get());
        D3D11_MAPPED_SUBRESOURCE view{};
        requireDX(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&view));
        auto* p=static_cast<unsigned char*>(view.pData);
        for(UINT y=0;y<h;++y)std::memcpy(pixels+4*w*y,p+view.RowPitch*y,4*w);
        ctx->Unmap(copy.Get(),0);
    }
};
}
long k1Filter(int w,int h,unsigned char* pixels,const float* z,float strength) noexcept {
    if (!pixels || w<=0 || h<=0 || w>3840 || h>2160) return E_INVALIDARG;
    static std::mutex gate;
    static std::unique_ptr<Pipeline> pipeline;
    std::lock_guard<std::mutex> lock(gate);
    try {
        if(!pipeline)pipeline=std::make_unique<Pipeline>();
        pipeline->process(w,h,pixels,z,strength);
        return S_OK;
    } catch(HRESULT hr) { pipeline.reset(); return hr; }
      catch(...) { pipeline.reset(); return E_FAIL; }
}

#ifdef K1_TEST_DX
#include <cstdio>
int main() {
    if (k1Filter(0,0,nullptr,nullptr,1)>=0) return 2;
    for (int w: {321,1024,640}) {
        int h=w*3/4;
        std::vector<unsigned char> src(w*h*4);
        std::vector<float> z(w*h);
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            int p=y*w+x;
            src[p*4]=static_cast<unsigned char>(x);
            src[p*4+1]=static_cast<unsigned char>(y);
            src[p*4+2]=static_cast<unsigned char>((x+y)/3);
            src[p*4+3]=static_cast<unsigned char>((x^y)&255);
            z[p]=x<w/2?1.f:0.7f+float(y)*.0003f;
        }
        auto dst=src;
        if(k1Filter(w,h,dst.data(),z.data(),0.f)<0 || dst!=src)return 3;
        if(k1Filter(w,h,dst.data(),z.data(),1.f)<0)return 4;
        int edits=0;
        for(int p=0;p<w*h;++p) {
            if(src[4*p+3]!=dst[4*p+3])return 5;
            if(std::memcmp(&src[4*p],&dst[4*p],3)) {
                if(z[p]==1.f)return 6;
                ++edits;
            }
        }
        if(edits<w*h/8)return 7;
        dst=src;
        if(k1Filter(w,h,dst.data(),nullptr,1.f)<0||dst==src)return 8;
        std::printf("D3D11 WARP %dx%d: %d changed pixels, clear depth and alpha preserved, color-only fallback OK\n",w,h,edits);
    }
}
#endif
