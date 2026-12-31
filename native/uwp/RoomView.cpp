#include "RoomView.hpp"
#include "geometry.hpp"
#include <d3d11.h>
#include <DirectXMath.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace k1 {
namespace {
using namespace DirectX;
using Microsoft::WRL::ComPtr;

void check(HRESULT result, const char* what) {
    if (FAILED(result)) throw std::runtime_error(what);
}

std::vector<char> shader(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = input.tellg();
    if (size < 32 || size > 1024 * 1024) throw std::runtime_error("Missing or invalid room shader");
    std::vector<char> bytes(static_cast<size_t>(size));
    input.seekg(0, std::ios::beg);
    if (!input.read(bytes.data(), size)) throw std::runtime_error("Room shader read failed");
    return bytes;
}

ComPtr<ID3D11Buffer> buffer(ID3D11Device* device, UINT bind, UINT size, const void* bytes) {
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth = size;
    desc.BindFlags = bind;
    desc.Usage = bytes ? D3D11_USAGE_IMMUTABLE : D3D11_USAGE_DEFAULT;
    D3D11_SUBRESOURCE_DATA data{};
    data.pSysMem = bytes;
    ComPtr<ID3D11Buffer> result;
    check(device->CreateBuffer(&desc, bytes ? &data : nullptr, result.GetAddressOf()), "Cannot allocate a room buffer");
    return result;
}

// Matches RoomFrame.hlsli. The last three vectors reconstruct position from
// positive view depth in the lighting pass without a per-pixel matrix inverse.
struct Frame {
    XMFLOAT4X4 viewProjection;
    XMFLOAT4 eye, forward, right, up;
};
static_assert(sizeof(Frame) == 128);
static_assert(sizeof(Position) == 3 * sizeof(float));

Frame makeFrame(const RoomCamera& camera, UINT width, UINT height) {
    const float yaw = camera.yaw;
    const float pitch = std::clamp(camera.pitch, -1.56f, 1.56f);
    const float aspect = float(width) / float(height);
    const float fov = XMConvertToRadians(67.0f);
    const float slope = std::tan(fov * .5f);
    const auto eye = XMVectorSet(camera.x, camera.y, camera.z, 1);
    const auto forward = XMVectorSet(std::sin(yaw) * std::cos(pitch), std::cos(yaw) * std::cos(pitch), std::sin(pitch), 0);
    const auto right = XMVectorSet(std::cos(yaw), -std::sin(yaw), 0, 0);
    const auto up = XMVector3Cross(right, forward);
    // In the Z-up room a viewer facing +Y sees +X on screen right.
    const auto view = XMMatrixLookToRH(eye, forward, up);
    const auto projection = XMMatrixPerspectiveFovRH(fov, aspect, .05f, 750.f);
    Frame result{};
    XMStoreFloat4x4(&result.viewProjection, XMMatrixMultiply(view, projection));
    XMStoreFloat4(&result.eye, eye);
    XMStoreFloat4(&result.forward, forward);
    XMStoreFloat4(&result.right, XMVectorScale(right, slope * aspect));
    XMStoreFloat4(&result.up, XMVectorScale(up, slope));
    result.right.w = 1.f / width;
    result.up.w = 1.f / height;
    return result;
}
} // namespace

struct RoomView::Impl {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Buffer> positions, indices, frame;
    ComPtr<ID3D11VertexShader> meshVS, lightVS;
    ComPtr<ID3D11PixelShader> meshPS, lightPS;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11RasterizerState> twoSided;
    ComPtr<ID3D11RenderTargetView> surface;
    ComPtr<ID3D11ShaderResourceView> surfaceInput;
    ComPtr<ID3D11DepthStencilView> depth;
    UINT count = 0, width = 0, height = 0;

    void resize(UINT w, UINT h) {
        if (width == w && height == h) return;
        // Drop old buffers before a 4K allocation. Retry on the next call if
        // allocation fails, keeping all size-independent resources intact.
        width = height = 0;
        surface.Reset();
        surfaceInput.Reset();
        depth.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
        desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> texture;
        check(device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf()), "Cannot allocate normal and depth texture");
        check(device->CreateRenderTargetView(texture.Get(), nullptr, surface.GetAddressOf()), "Cannot bind room surface");
        check(device->CreateShaderResourceView(texture.Get(), nullptr, surfaceInput.GetAddressOf()), "Cannot sample room surface");
        desc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        desc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        check(device->CreateTexture2D(&desc, nullptr, texture.ReleaseAndGetAddressOf()), "Cannot allocate room depth");
        check(device->CreateDepthStencilView(texture.Get(), nullptr, depth.GetAddressOf()), "Cannot bind room depth");
        width = w;
        height = h;
    }
};

RoomView::RoomView() = default;
RoomView::~RoomView() = default;
void RoomView::reset() noexcept { impl_.reset(); }

void RoomView::load(ID3D11Device* device, const std::filesystem::path& root, const Geometry& mesh) {
    if (!device || mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size() % 3 != 0 ||
        mesh.vertices.size() > UINT32_MAX / sizeof(Position) || mesh.indices.size() > UINT32_MAX / sizeof(uint32_t))
        throw std::runtime_error("Invalid room geometry");
    for (const auto index : mesh.indices)
        if (index >= mesh.vertices.size()) throw std::runtime_error("Out-of-range room vertex");

    auto next = std::make_unique<Impl>();
    next->device = device;
    next->count = static_cast<UINT>(mesh.indices.size());
    next->positions = buffer(device, D3D11_BIND_VERTEX_BUFFER,
        static_cast<UINT>(mesh.vertices.size() * sizeof(Position)), mesh.vertices.data());
    next->indices = buffer(device, D3D11_BIND_INDEX_BUFFER, next->count * sizeof(uint32_t), mesh.indices.data());
    next->frame = buffer(device, D3D11_BIND_CONSTANT_BUFFER, sizeof(Frame), nullptr);
    const auto vs = shader(root / L"RoomMeshVS.cso");
    const auto ps = shader(root / L"RoomMeshPS.cso");
    const auto lightVS = shader(root / L"RoomLightVS.cso");
    const auto lightPS = shader(root / L"RoomLightPS.cso");
    check(device->CreateVertexShader(vs.data(), vs.size(), nullptr, next->meshVS.GetAddressOf()), "Cannot create room vertex shader");
    check(device->CreatePixelShader(ps.data(), ps.size(), nullptr, next->meshPS.GetAddressOf()), "Cannot create room pixel shader");
    check(device->CreateVertexShader(lightVS.data(), lightVS.size(), nullptr, next->lightVS.GetAddressOf()), "Cannot create lighting vertex shader");
    check(device->CreatePixelShader(lightPS.data(), lightPS.size(), nullptr, next->lightPS.GetAddressOf()), "Cannot create lighting pixel shader");
    const D3D11_INPUT_ELEMENT_DESC attr = {"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0};
    check(device->CreateInputLayout(&attr, 1, vs.data(), vs.size(), next->layout.GetAddressOf()), "Cannot create room input layout");
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    check(device->CreateRasterizerState(&raster, next->twoSided.GetAddressOf()), "Cannot create two-sided room state");
    impl_ = std::move(next);
}

void RoomView::draw(ID3D11DeviceContext* ctx, ID3D11RenderTargetView* target,
                    unsigned width, unsigned height, const RoomCamera& camera) {
    if (!width || !height) return;
    if (!ctx || !target || !ready()) throw std::runtime_error("Missing room render target or geometry");
    auto& r = *impl_;
    r.resize(width, height);
    const auto data = makeFrame(camera, width, height);
    const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    const UINT stride = sizeof(Position), offset = 0;
    const float clear[4]{};
    ctx->UpdateSubresource(r.frame.Get(), 0, nullptr, &data, 0, 0);
    ctx->RSSetViewports(1, &viewport);
    ctx->RSSetState(r.twoSided.Get());
    ctx->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    ctx->OMSetDepthStencilState(nullptr, 0);
    ctx->OMSetRenderTargets(1, r.surface.GetAddressOf(), r.depth.Get());
    ctx->ClearRenderTargetView(r.surface.Get(), clear);
    ctx->ClearDepthStencilView(r.depth.Get(), D3D11_CLEAR_DEPTH, 1.f, 0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetInputLayout(r.layout.Get());
    ctx->IASetVertexBuffers(0, 1, r.positions.GetAddressOf(), &stride, &offset);
    ctx->IASetIndexBuffer(r.indices.Get(), DXGI_FORMAT_R32_UINT, 0);
    ctx->VSSetConstantBuffers(0, 1, r.frame.GetAddressOf());
    ctx->PSSetConstantBuffers(0, 1, r.frame.GetAddressOf());
    ctx->GSSetShader(nullptr, nullptr, 0);
    ctx->VSSetShader(r.meshVS.Get(), nullptr, 0);
    ctx->PSSetShader(r.meshPS.Get(), nullptr, 0);
    ctx->DrawIndexed(r.count, 0, 0);

    // Full-screen triangle covers the entire back buffer, including the
    // zero-depth background. Release both bindings before the D2D overlay.
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->IASetInputLayout(nullptr);
    ctx->VSSetShader(r.lightVS.Get(), nullptr, 0);
    ctx->PSSetShader(r.lightPS.Get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, r.surfaceInput.GetAddressOf());
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* empty = nullptr;
    ctx->PSSetShaderResources(0, 1, &empty);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}
} // namespace k1
