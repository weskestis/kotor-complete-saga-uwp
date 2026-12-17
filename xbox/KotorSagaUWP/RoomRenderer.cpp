// SPDX-License-Identifier: GPL-3.0-or-later
#include "RoomRenderer.hpp"
#include "../../src/Room.hpp"
#include <DirectXMath.h>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace kotor::xbox {
namespace {
using Microsoft::WRL::ComPtr;
using saga::RoomVertex;

struct ActorData {
    DirectX::XMFLOAT4 pivotTurn; // world pivot + turn from uploaded facing
    DirectX::XMFLOAT4 offsetYaw; // translation + initial facing
    DirectX::XMFLOAT4 feedback;  // intensity of damaging or firing flash
    DirectX::XMFLOAT4 clip;      // first vertex, vertex count, sample index, frames
};
static_assert(sizeof(ActorData)==64,"Match Actor in RoomVS");

struct CameraData {
    DirectX::XMFLOAT4X4 viewProj;
    DirectX::XMFLOAT4 eyeTime;
    DirectX::XMFLOAT4 flags;
};
static_assert(sizeof(CameraData) == 96, "Match Camera in both room shaders");
static_assert(sizeof(RoomVertex) == 40 && offsetof(RoomVertex, normal) == 12 &&
              offsetof(RoomVertex, u) == 24 && offsetof(RoomVertex, color) == 32 &&
              offsetof(RoomVertex, material) == 36, "Room vertex layout changed");

void check(HRESULT hr, const char* operation) {
    if (FAILED(hr)) throw std::runtime_error(std::string(operation) +
        " failed, HRESULT " + std::to_string(static_cast<unsigned>(hr)));
}

std::vector<char> readShader(const char* name) {
#ifdef SAGA_ROOM_SMOKE
    const std::filesystem::path path(name);
#else
    const auto folder = Windows::ApplicationModel::Package::Current->InstalledLocation->Path;
    const auto path = std::filesystem::path(folder->Data()) / name;
#endif
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = file.tellg();
    if (size < 32 || size > 1024 * 1024)
        throw std::runtime_error(std::string("Invalid or missing shader: ") + name);
    std::vector<char> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0).read(bytes.data(), size))
        throw std::runtime_error(std::string("Cannot read shader: ") + name);
    return bytes;
}

template<class T>
ComPtr<ID3D11Buffer> geometryBuffer(ID3D11Device* device, const std::vector<T>& data, UINT bind) {
    D3D11_BUFFER_DESC desc{};
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = bind;
    desc.ByteWidth = static_cast<UINT>(data.size() * sizeof(T));
    const D3D11_SUBRESOURCE_DATA initial{data.data(), 0, 0};
    ComPtr<ID3D11Buffer> buffer;
    check(device->CreateBuffer(&desc, &initial, buffer.GetAddressOf()), "Room geometry");
    return buffer;
}

ComPtr<ID3D11ShaderResourceView> uploadMotion(ID3D11Device* device,const saga::ActorMotion& motion) {
    // Consecutive pairs of signed RGBA16 texels encode displacement and normal.
    auto resource=geometryBuffer(device,motion.samples,D3D11_BIND_SHADER_RESOURCE);
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    desc.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
    desc.Format=DXGI_FORMAT_R16G16B16A16_SNORM;
    desc.Buffer.NumElements=static_cast<UINT>(motion.samples.size()/4);
    ComPtr<ID3D11ShaderResourceView> view;
    check(device->CreateShaderResourceView(resource.Get(),&desc,view.GetAddressOf()),"Actor motion view");
    return view;
}

ComPtr<ID3D11ShaderResourceView> uploadTexture(ID3D11Device* device, ID3D11DeviceContext* context,
                                              const saga::TextureImage& image) {
    if (!image.width || !image.height || image.width > 4096 || image.height > 4096 ||
        image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4)
        throw std::runtime_error("Invalid room texture dimensions or pixels");

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = image.width;
    desc.Height = image.height;
    desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    ComPtr<ID3D11Texture2D> resource;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, resource.GetAddressOf()))) {
        desc.MipLevels = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = 0;
        check(device->CreateTexture2D(&desc, nullptr, resource.ReleaseAndGetAddressOf()), "Room texture");
    }
    ComPtr<ID3D11ShaderResourceView> view;
    check(device->CreateShaderResourceView(resource.Get(), nullptr, view.GetAddressOf()), "Room texture view");
    context->UpdateSubresource(resource.Get(), 0, nullptr, image.rgba.data(), image.width * 4, 0);
    if (desc.MiscFlags) context->GenerateMips(view.Get());
    return view;
}
} // namespace

void RoomRenderer::initialize(ID3D11Device* device) {
    reset();
    const auto vs = readShader("RoomVS.cso");
    const auto ps = readShader("RoomPS.cso");
    check(device->CreateVertexShader(vs.data(), vs.size(), nullptr, vs_.ReleaseAndGetAddressOf()), "Room VS");
    check(device->CreatePixelShader(ps.data(), ps.size(), nullptr, ps_.ReleaseAndGetAddressOf()), "Room PS");
    constexpr auto vertex = D3D11_INPUT_PER_VERTEX_DATA;
    const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0,  0, vertex, 0},
        {"NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12, vertex, 0},
        {"TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,    0, 24, vertex, 0},
        {"COLOR",    0, DXGI_FORMAT_R8G8B8A8_UNORM,  0, 32, vertex, 0},
        {"TEXCOORD", 1, DXGI_FORMAT_R32_FLOAT,       0, 36, vertex, 0}
    };
    check(device->CreateInputLayout(elements, static_cast<UINT>(ARRAYSIZE(elements)), vs.data(), vs.size(),
                                    layout_.ReleaseAndGetAddressOf()), "Room vertex layout");

    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth = sizeof(CameraData);
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    for (auto& camera : camera_)
        check(device->CreateBuffer(&cb, nullptr, camera.ReleaseAndGetAddressOf()), "Room camera");

    cb.ByteWidth = sizeof(ActorData);
    check(device->CreateBuffer(&cb, nullptr, actorData_.ReleaseAndGetAddressOf()), "Actor transforms");

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_ANISOTROPIC;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    sampler.MaxAnisotropy = 8;
    sampler.MaxLOD = D3D11_FLOAT32_MAX;
    sampler.ComparisonFunc = D3D11_COMPARISON_NEVER;
    check(device->CreateSamplerState(&sampler, sampler_.ReleaseAndGetAddressOf()), "Room sampler");

    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode = D3D11_FILL_SOLID;
    rs.CullMode = D3D11_CULL_NONE;
    rs.DepthClipEnable = TRUE;
    check(device->CreateRasterizerState(&rs, rasterizer_.ReleaseAndGetAddressOf()), "Room rasterizer");

    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable = TRUE;
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
    ds.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
    check(device->CreateDepthStencilState(&ds, depthState_.ReleaseAndGetAddressOf()), "Room depth state");
    ds.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
    check(device->CreateDepthStencilState(&ds, decalDepth_.ReleaseAndGetAddressOf()), "Decal depth state");
    D3D11_BLEND_DESC blend{};
    auto& rt = blend.RenderTarget[0];
    rt.BlendEnable = TRUE;
    rt.SrcBlend = D3D11_BLEND_SRC_ALPHA;
    rt.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
    rt.BlendOp = rt.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rt.SrcBlendAlpha = D3D11_BLEND_ZERO;
    rt.DestBlendAlpha = D3D11_BLEND_ONE;
    rt.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    check(device->CreateBlendState(&blend, decalBlend_.ReleaseAndGetAddressOf()), "Decal blend state");
}

void RoomRenderer::reset() {
    batches_.clear();
    decals_.clear();
    actors_.clear();
    vertices_.Reset();
    indices_.Reset();
    depth_.Reset();
    depthWidth_ = depthHeight_ = 0;
    builtin_ = false;
}

void RoomRenderer::upload(ID3D11Device* device, const saga::Room& room) {
    if (!device || !depthState_) throw std::runtime_error("Room renderer is not initialized");
    // Bound both the CPU staging arrays and the immutable GPU buffers before
    // narrowing counts and offsets to UINT, even if a malformed file gets here.
    constexpr std::size_t maxVertices = 128u * 1024 * 1024 / sizeof(RoomVertex);
    constexpr std::size_t maxIndices = 64u * 1024 * 1024 / sizeof(std::uint32_t);
    std::size_t vertexCount = 0, indexCount = 0;
    for (const auto& part : room.parts) {
        if (part.indices.empty()) continue;
        if (part.vertices.size() > maxVertices - vertexCount || part.indices.size() > maxIndices - indexCount)
            throw std::runtime_error("Room geometry exceeds GPU upload budget");
        if (part.indices.size() % 3) throw std::runtime_error("Incomplete room triangle");
        for (auto index : part.indices)
            if (index >= part.vertices.size()) throw std::runtime_error("Room vertex index out of bounds");
        vertexCount += part.vertices.size();
        indexCount += part.indices.size();
    }
    if (!indexCount) throw std::runtime_error("Room contains no triangles");

    reset();
    ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(context.GetAddressOf());
    std::vector<RoomVertex> vertices;
    std::vector<std::uint32_t> indices;
    vertices.reserve(vertexCount);
    indices.reserve(indexCount);
    std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> textures;
    std::vector<Batch> batches;
    std::unordered_map<const saga::ActorMotion*,ComPtr<ID3D11ShaderResourceView>> motions;
    std::size_t motionBudget = 64u * 1024 * 1024 / sizeof(std::int16_t);
    for (const auto& part : room.parts) {
        if (part.indices.empty()) continue;
        const auto base = static_cast<std::uint32_t>(vertices.size());
        const auto first = static_cast<UINT>(indices.size());
        // Endar Spire blast marks and cutouts use straight alpha. Other
        // surfaces (including reflective floor panels) use alpha as data.
        const bool decal = !room.builtin && part.actor < 0 &&
            (part.texture == "lhr_blst02" || part.texture == "lhr_blst03" ||
             part.texture == "lhr_panl03" || part.texture == "lhr_sithfighter1");
        for (auto v : part.vertices) {
            // Little-endian input layout expects bytes R,G,B,A.
            const auto rgb = v.color;
            v.color = 0xff000000u | ((rgb & 255u) << 16) | (rgb & 0xff00u) | ((rgb >> 16) & 255u);
            if (decal) v.material = 1.0f;
            if (part.actor >= 0) {
                if (v.material != 14.0f) v.material = 10.0f;
                if (part.texture == "w_lsabrered01") v.material = 12.0f;
                if (part.texture == "w_lsabreblue01") v.material = 13.0f;
            }
            vertices.push_back(v);
        }
        for (auto index : part.indices) indices.push_back(base + index);

        auto& view = textures[part.texture];
        if (!view && !part.texture.empty()) {
            const auto found = room.textures.find(part.texture);
            if (found != room.textures.end()) view = uploadTexture(device, context.Get(), found->second);
        }
        if (decal) {
            if (view) {
                Batch batch;
                batch.texture = view;
                batch.first = first;
                batch.count = static_cast<UINT>(part.indices.size());
                decals_.push_back(std::move(batch));
            }
            continue;
        }
        if (part.actor >= 0 || batches.empty() || batches.back().actor >= 0 ||
            batches.back().texture.Get() != view.Get() ||
            batches.back().first + batches.back().count != first) {
            Batch batch;
            batch.texture = view;
            batch.first = first;
            batch.actor = part.actor;
            batch.pivot = part.pivot;
            batch.yaw = part.yaw;
            if (part.actor >= 0 && part.motion) {
                const auto& m = *part.motion;
                if (m.frames < 2 || m.frames > 120 || !(m.duration >= .1f && m.duration <= 120) ||
                    m.samples.size() != part.vertices.size() * 8 * m.frames)
                    throw std::runtime_error("Invalid actor motion");
                auto& shared = motions[&m];
                if (!shared) {
                    if (m.samples.size() > motionBudget) throw std::runtime_error("Actor motion too large");
                    motionBudget -= m.samples.size();
                    shared = uploadMotion(device, m);
                }
                batch.motion = shared;
                batch.base = base;
                batch.vertices = static_cast<UINT>(part.vertices.size());
                batch.frames = m.frames;
                batch.duration = m.duration;
            }
            batches.push_back(std::move(batch));
        }
        batches.back().count += static_cast<UINT>(part.indices.size());
    }
    auto vb = geometryBuffer(device, vertices, D3D11_BIND_VERTEX_BUFFER);
    auto ib = geometryBuffer(device, indices, D3D11_BIND_INDEX_BUFFER);
    vertices_ = std::move(vb);
    indices_ = std::move(ib);
    batches_ = std::move(batches);
    builtin_ = room.builtin;
}

void RoomRenderer::ensureDepth(ID3D11DeviceContext* context, unsigned width, unsigned height) {
    if (depth_ && width == depthWidth_ && height == depthHeight_) return;
    depth_.Reset();
    ComPtr<ID3D11Device> device;
    context->GetDevice(device.GetAddressOf());
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width;
    desc.Height = height;
    desc.Format = DXGI_FORMAT_D32_FLOAT;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> resource;
    check(device->CreateTexture2D(&desc, nullptr, resource.GetAddressOf()), "Room depth texture");
    check(device->CreateDepthStencilView(resource.Get(), nullptr, depth_.GetAddressOf()), "Room depth view");
    depthWidth_ = width;
    depthHeight_ = height;
}

void RoomRenderer::draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target, unsigned width,
                        unsigned height, saga::Vec3 eye, float yaw, float pitch, float seconds) {
    if (!context || !target || !width || !height || batches_.empty())
        throw std::runtime_error("No room ready to draw");
    ensureDepth(context, width, height);

    using namespace DirectX;
    const auto position = XMVectorSet(eye.x, eye.y, eye.z, 1.0f);
    const float cp = std::cos(pitch);
    const auto forward = XMVectorSet(std::sin(yaw)*cp, std::cos(yaw)*cp, std::sin(pitch), 0.0f);
    // Right-handed Z-up: looking toward +Y places +X on the right.
    const auto view = XMMatrixLookToRH(position, forward, XMVectorSet(0, 0, 1, 0));
    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    // Reversed near and far give more precision on distant room surfaces.
    const auto projection = XMMatrixPerspectiveFovRH(XMConvertToRadians(57.0f), aspect, 4096.0f, 0.05f);
    CameraData constants{};
    XMStoreFloat4x4(&constants.viewProj, XMMatrixMultiply(view, projection));
    constants.eyeTime = XMFLOAT4(eye.x, eye.y, eye.z, seconds);
    constants.flags = XMFLOAT4(0, builtin_ ? 1.0f : 0.0f, 0, 0);
    // Two camera buffers let the texture flag change without a GPU upload per mesh.
    for (UINT i = 0; i < 2; ++i) {
        constants.flags.x = static_cast<float>(i);
        context->UpdateSubresource(camera_[i].Get(), 0, nullptr, &constants, 0, 0);
    }

    const D3D11_VIEWPORT viewport{0, 0, static_cast<float>(width), static_cast<float>(height), 0, 1};
    const float midnight[] = {0.012f, 0.026f, 0.060f, 1.0f};
    context->ClearRenderTargetView(target, midnight);
    context->ClearDepthStencilView(depth_.Get(), D3D11_CLEAR_DEPTH, 0.0f, 0);
    context->OMSetRenderTargets(1, &target, depth_.Get());
    context->OMSetDepthStencilState(depthState_.Get(), 0);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    context->RSSetState(rasterizer_.Get());
    context->RSSetViewports(1, &viewport);
    const UINT stride = sizeof(RoomVertex), offset = 0;
    context->IASetInputLayout(layout_.Get());
    context->IASetVertexBuffers(0, 1, vertices_.GetAddressOf(), &stride, &offset);
    context->IASetIndexBuffer(indices_.Get(), DXGI_FORMAT_R32_UINT, 0);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vs_.Get(), nullptr, 0);
    context->PSSetShader(ps_.Get(), nullptr, 0);
    context->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    context->VSSetConstantBuffers(1, 1, actorData_.GetAddressOf());
    for (const auto& batch : batches_) {
        if (batch.actor >= 0) {
            const auto id = static_cast<std::size_t>(batch.actor);
            const auto state = id < actors_.size() ? actors_[id] : saga::ActorState{};
            if (!state.visible) continue;
            ActorData data{};
            const auto p = batch.pivot, d = state.offset;
            data.pivotTurn = XMFLOAT4(p.x,p.y,p.z,state.turn);
            data.offsetYaw = XMFLOAT4(d.x,d.y,d.z,batch.yaw);
            data.feedback = XMFLOAT4(state.flash,0.f,0.f,0.f);
            if (batch.motion) {
                // Keep all pieces on a character synchronized while offsetting
                // identical nearby characters by a stable fraction of the cycle.
                const auto cycles = seconds / batch.duration + static_cast<float>(id)*.381966f;
                const auto frames = static_cast<float>(batch.frames);
                data.clip = XMFLOAT4(static_cast<float>(batch.base),static_cast<float>(batch.vertices),
                                       (cycles-std::floor(cycles))*frames,frames);
            }
            context->UpdateSubresource(actorData_.Get(), 0, nullptr, &data, 0, 0);
            context->VSSetShaderResources(0, 1, batch.motion.GetAddressOf());
        }
        auto& buffer = camera_[batch.texture ? 1 : 0];
        context->VSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        context->PSSetConstantBuffers(0, 1, buffer.GetAddressOf());
        context->PSSetShaderResources(0, 1, batch.texture.GetAddressOf());
        context->DrawIndexed(batch.count, batch.first, 0);
    }
    if (!decals_.empty()) {
        context->OMSetDepthStencilState(decalDepth_.Get(), 0);
        context->OMSetBlendState(decalBlend_.Get(), nullptr, 0xffffffffu);
        context->VSSetConstantBuffers(0, 1, camera_[1].GetAddressOf());
        context->PSSetConstantBuffers(0, 1, camera_[1].GetAddressOf());
        for (const auto& decal : decals_) {
            context->PSSetShaderResources(0, 1, decal.texture.GetAddressOf());
            context->DrawIndexed(decal.count, decal.first, 0);
        }
    }
    context->ClearState(); // Unbind all surfaces before Direct2D composites the scene.
}
} // namespace kotor::xbox
