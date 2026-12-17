// SPDX-License-Identifier: GPL-3.0-or-later
#include "MeshPreview.hpp"
#include "../../src/TextureDecoder.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace kotor::xbox {
namespace {
    void requireSuccess(HRESULT hr, const char* operation) {
        if (FAILED(hr)) throw std::runtime_error(
            std::string(operation) + " failed, HRESULT " + std::to_string(static_cast<unsigned>(hr)));
    }

    std::vector<char> readShader(const char* name) {
        const auto location = Windows::ApplicationModel::Package::Current->InstalledLocation->Path;
        const auto path = std::filesystem::path(location->Data()) / name;
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        const std::streamoff length = file.tellg();
        if (length <= 0 || length > 1024 * 1024)
            throw std::runtime_error(std::string("Missing or invalid shader: ") + name);
        std::vector<char> bytes(static_cast<std::size_t>(length));
        if (!file.seekg(0).read(bytes.data(), length))
            throw std::runtime_error(std::string("Cannot read shader: ") + name);
        return bytes;
    }
}

void MeshPreview::initialize(ID3D11Device* device) {
    const auto vs = readShader("PreviewVS.cso");
    const auto ps = readShader("PreviewPS.cso");
    requireSuccess(device->CreateVertexShader(vs.data(), vs.size(), nullptr, vertex_.ReleaseAndGetAddressOf()),
                   "Create preview vertex shader");
    requireSuccess(device->CreatePixelShader(ps.data(), ps.size(), nullptr, pixel_.ReleaseAndGetAddressOf()),
                   "Create preview pixel shader");

    D3D11_BUFFER_DESC buffer{};
    buffer.ByteWidth = 16;
    buffer.Usage = D3D11_USAGE_DEFAULT;
    buffer.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    requireSuccess(device->CreateBuffer(&buffer, nullptr, rotation_.ReleaseAndGetAddressOf()),
                   "Create preview constants");

    D3D11_SAMPLER_DESC desc{};
    desc.Filter = D3D11_FILTER_ANISOTROPIC;
    desc.AddressU = desc.AddressV = desc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    desc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    desc.MaxAnisotropy = 8;
    desc.MaxLOD = D3D11_FLOAT32_MAX;
    requireSuccess(device->CreateSamplerState(&desc, sampler_.ReleaseAndGetAddressOf()),
                   "Create preview sampler");
}

void MeshPreview::setTexture(ID3D11Device* device, const saga::TextureImage& image) {
    texture_.Reset();
    constexpr unsigned limit = D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;
    if (!image.width || !image.height || image.width > limit || image.height > limit ||
        image.rgba.size() != static_cast<std::size_t>(image.width) * image.height * 4)
        throw std::runtime_error("Invalid RGBA preview texture");

    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = image.width;
    desc.Height = image.height;
    desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> resource;
    // A full mip chain limits shimmer as the high-resolution chart rotates.
    // Keep single-level uploads available if memory is tight.
    if (FAILED(device->CreateTexture2D(&desc, nullptr, resource.GetAddressOf()))) {
        desc.MipLevels = 1;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags = 0;
        requireSuccess(device->CreateTexture2D(&desc, nullptr, resource.ReleaseAndGetAddressOf()),
                       "Create preview texture");
    }
    requireSuccess(device->CreateShaderResourceView(resource.Get(), nullptr, texture_.GetAddressOf()),
                   "Create preview texture view");
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    device->GetImmediateContext(context.GetAddressOf());
    context->UpdateSubresource(resource.Get(), 0, nullptr, image.rgba.data(), image.width * 4, 0);
    if (desc.MiscFlags) context->GenerateMips(texture_.Get());
}

void MeshPreview::draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
                       unsigned width, unsigned height, float angle) {
    if (!vertex_ || !pixel_ || !rotation_ || !sampler_ || !texture_ || !width || !height)
        throw std::runtime_error("Preview mesh is not ready");
    const float sx = static_cast<float>(width) / 1920.0f;
    const float sy = static_cast<float>(height) / 1080.0f;
    const D3D11_VIEWPORT viewport{800.0f*sx, 185.0f*sy, 1000.0f*sx, 685.0f*sy, 0.0f, 1.0f};
    const float rotation[4] = {std::cos(angle), std::sin(angle), 0.0f, 0.0f};
    context->UpdateSubresource(rotation_.Get(), 0, nullptr, rotation, 0, 0);

    // With a convex cube and the default clockwise front faces, no visible
    // triangles overlap. Back-face culling saves a full-size depth buffer.
    context->RSSetState(nullptr);
    context->RSSetViewports(1, &viewport);
    context->OMSetRenderTargets(1, &target, nullptr);
    context->OMSetBlendState(nullptr, nullptr, 0xffffffffu);
    context->IASetInputLayout(nullptr);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context->VSSetShader(vertex_.Get(), nullptr, 0);
    context->VSSetConstantBuffers(0, 1, rotation_.GetAddressOf());
    context->PSSetShader(pixel_.Get(), nullptr, 0);
    context->PSSetSamplers(0, 1, sampler_.GetAddressOf());
    context->PSSetShaderResources(0, 1, texture_.GetAddressOf());
    context->Draw(36, 0);
    // Release the scene for the Direct2D pass and any pending target resize.
    context->ClearState();
}
} // namespace kotor::xbox
