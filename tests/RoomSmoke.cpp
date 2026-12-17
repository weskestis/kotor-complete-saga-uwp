// SPDX-License-Identifier: GPL-3.0-or-later
// Windows CI only. Render the same mesh and packaged shaders as the Xbox app,
// without needing a CoreWindow, interactive session or physical GPU.
#include "Deck.hpp"
#include "RoomWalk.hpp"
#include "RoomRenderer.hpp"
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
constexpr UINT width = 1280, height = 720, pitchBytes = width * 4;
using Pixels = std::vector<BYTE>;

void check(HRESULT result, const char* step) {
    if (FAILED(result))
        throw std::runtime_error(std::string(step) + " failed, HRESULT " + std::to_string(result));
}

void savePng(const wchar_t* name, Pixels& pixels) {
    ComPtr<IWICImagingFactory> factory;
    check(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(factory.GetAddressOf())), "Create WIC");
    ComPtr<IWICStream> stream;
    check(factory->CreateStream(&stream), "Create PNG stream");
    check(stream->InitializeFromFilename(name, GENERIC_WRITE), "Open PNG");
    ComPtr<IWICBitmapEncoder> encoder;
    check(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder), "Create PNG encoder");
    check(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache), "Initialize PNG");
    ComPtr<IWICBitmapFrameEncode> frame;
    check(encoder->CreateNewFrame(&frame, nullptr), "Create PNG frame");
    check(frame->Initialize(nullptr), "Initialize PNG frame");
    check(frame->SetSize(width, height), "Set PNG size");
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
    check(frame->SetPixelFormat(&fmt), "Set PNG color format");
    if (!IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA))
        throw std::runtime_error("Unsupported PNG pixel format");
    check(frame->WritePixels(height, pitchBytes, height * pitchBytes, pixels.data()), "Write PNG");
    check(frame->Commit(), "Commit PNG frame");
    check(encoder->Commit(), "Commit PNG");
}

void validate(const Pixels& image) {
    std::array<bool, 4096> palette{};
    int darkest = 255, brightest = 0;
    for (std::size_t i = 0; i < image.size(); i += 4) {
        int b = image[i], g = image[i+1], r = image[i+2];
        palette[(r >> 4) * 256 + (g >> 4) * 16 + (b >> 4)] = true;
        const int luma = (2*r + 7*g + b) / 10;
        darkest = std::min(darkest, luma);
        brightest = std::max(brightest, luma);
    }
    const auto colors = std::count(palette.begin(), palette.end(), true);
    std::cout << "Luma " << darkest << ".." << brightest << ", RGB444 colors " << colors << '\n';
    if (brightest - darkest < 25 || colors < 10)
        throw std::runtime_error("Blank or nearly flat room render");
}

void render() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    check(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr,
                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, &level, 1, D3D11_SDK_VERSION,
                            &device, nullptr, &context), "Create D3D11 WARP device");
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width; desc.Height = height;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> target, staging;
    check(device->CreateTexture2D(&desc, nullptr, &target), "Create render texture");
    ComPtr<ID3D11RenderTargetView> rtv;
    check(device->CreateRenderTargetView(target.Get(), nullptr, &rtv), "Create RTV");
    desc.BindFlags = 0;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    check(device->CreateTexture2D(&desc, nullptr, &staging), "Create readback texture");

    const auto room = saga::makeDeck();
    saga::RoomWalker walker;
    walker.reset(room.walk);
    kotor::xbox::RoomRenderer renderer;
    renderer.initialize(device.Get());
    renderer.upload(device.Get(), room);
    float sampleTime = 1.25f;
    auto capture = [&](saga::Vec3 eye, float yaw, float pitch, const wchar_t* name) {
        std::cout << "Eye (" << eye.x << ", " << eye.y << ", " << eye.z << ") yaw " << yaw << '\n';
        // Freeze animation so a changed frame must come from camera motion.
        renderer.draw(context.Get(), rtv.Get(), width, height, eye, yaw, pitch, sampleTime);
        context->CopyResource(staging.Get(), target.Get());
        Pixels image(pitchBytes * height);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read room frame");
        for (UINT y = 0; y < height; ++y)
            std::memcpy(image.data() + y * pitchBytes,
                        static_cast<const BYTE*>(mapped.pData) + y * mapped.RowPitch, pitchBytes);
        context->Unmap(staging.Get(), 0);
        for (std::size_t i = 3; i < image.size(); i += 4) image[i] = 255;
        if (name) savePng(name, image);
        validate(image);
        return image;
    };

    const auto start = walker.eye();
    const auto first = capture(start, walker.yaw(), walker.pitch(), L"spawn.png");
    for (int i = 0; i < 18; ++i) walker.step(1.0f / 60, 0, 1, 0, 0, false);
    const auto moved = walker.eye();
    if (!(moved.y > start.y + 0.1f))
        throw std::runtime_error("Spawn does not allow movement forward");
    const auto second = capture(moved, walker.yaw(), walker.pitch(), nullptr);
    unsigned changed = 0;
    for (std::size_t i = 0; i < first.size(); i += 4) {
        if (std::abs(int(first[i]) - second[i]) + std::abs(int(first[i+1]) - second[i+1]) +
            std::abs(int(first[i+2]) - second[i+2]) > 10) ++changed;
    }
    std::cout << changed << " pixels changed after walking forward\n";
    if (changed < width * height / 1000)
        throw std::runtime_error("Moving the camera produced no meaningful image change");
    capture({0,-8,1.62f}, 3.14159265f, 0, L"rear.png");
    capture({4.5f,-2,1.62f}, -0.8f, 0, L"hologram.png");
    // An asset-free scene tests the packaged actor shader, including a
    // nonzero base vertex. Move the triangle with a two-frame motion buffer,
    // then verify visibility, translation and damage feedback independently.
    saga::Room stage;
    saga::RoomPart panel;
    panel.vertices={
        {{-4,4,-3},{0,-1,0},0,0,0x001044u},
        {{ 4,4,-3},{0,-1,0},0,0,0x102099u},
        {{ 0,4, 3},{0,-1,0},0,0,0x996633u}
    };
    panel.indices={0,1,2};
    stage.parts.push_back(panel);
    auto loop=std::make_shared<saga::ActorMotion>();
    loop->duration=2.f;
    loop->frames=2;
    for(int i=0;i<6;++i) {
        const auto x=static_cast<std::int16_t>(i<3?0:8192); // 1 m displacement at t=1
        loop->samples.insert(loop->samples.end(),{x,0,0,0,0,-32767,0,0});
    }
    saga::RoomPart actor;
    actor.actor=0;actor.pivot={0,2,0};actor.motion=loop;
    actor.vertices={
        {{-.35f,2,-.35f},{0,-1,0},0,0,0x00ff00u},
        {{ .35f,2,-.35f},{0,-1,0},0,0,0x00ff00u},
        {{0,2,.35f},{0,-1,0},0,0,0x00ff00u}
    };
    actor.indices={0,1,2};
    stage.parts.push_back(actor);
    renderer.upload(device.Get(),stage);
    auto center=[&](float time,saga::ActorState state) {
        sampleTime=time;
        renderer.setActors({state});
        const auto px=capture({0,0,0},0,0,nullptr);
        const auto pos=(height/2*width+width/2)*4;
        return std::array<int,3>{px[pos+2],px[pos+1],px[pos]};
    };
    saga::ActorState off;off.visible=false;
    saga::ActorState hit;hit.flash=1.f;
    saga::ActorState shifted;shifted.offset.x=-1.f;
    const auto original=center(0.f,{}),empty=center(0.f,off);
    if(original[1]<180 || original[0]>10 || original==empty ||
       center(1.f,{})!=empty || center(1.f,shifted)!=original ||
       center(0.f,hit)[0]<140 || center(2.f,{})!=original)
        throw std::runtime_error("D3D11 actor animation or visibility check failed");
    std::cout << "D3D11 WARP actor motion, translation, hit feedback and visibility passed\n";
    // A half-transparent decal must darken the wall behind the character
    // without appearing on top of the character or writing opaque black.
    auto decal=panel;
    decal.texture="lhr_blst02";
    for(auto& v:decal.vertices)v.position.y=3.f;
    stage.parts.insert(stage.parts.begin()+1,decal);
    stage.textures.emplace(decal.texture,saga::TextureImage{1,1,{0,0,0,128}});
    renderer.upload(device.Get(),stage);
    const auto shaded=center(0.f,off);
    if(center(0.f,{})!=original || std::abs(shaded[2]*2-empty[2])>3 || shaded[2]<10)
        throw std::runtime_error("D3D11 decal alpha or depth test failed");
    std::cout << "D3D11 WARP room test passed\n";
}
}

int main() {
    const HRESULT result = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    try {
        check(result, "Initialize COM");
        render();
    } catch (const std::exception& e) {
        std::cerr << "Room smoke test failed. " << e.what() << '\n';
        if (SUCCEEDED(result)) CoUninitialize();
        return 1;
    }
    CoUninitialize();
    return 0;
}
