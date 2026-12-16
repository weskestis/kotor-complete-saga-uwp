// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <wrl/client.h>

namespace saga { struct TextureImage; }

namespace kotor::xbox {
class MeshPreview final {
public:
    void initialize(ID3D11Device* device);
    void setTexture(ID3D11Device* device, const saga::TextureImage& image);
    // Draw outside BeginDraw/EndDraw. The caller owns the target and its clear.
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, float angle);
private:
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vertex_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> pixel_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> rotation_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texture_;
};
} // namespace kotor::xbox
