// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>

namespace saga { struct Room; struct Vec3; }

namespace kotor::xbox {
class RoomRenderer final {
public:
    void initialize(ID3D11Device* device);
    // Upload and draw on the render thread, outside Direct2D BeginDraw/EndDraw.
    void upload(ID3D11Device* device, const saga::Room& room);
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, saga::Vec3 eye, float yaw, float pitch, float seconds);
    void reset(); // Keep the shaders and fixed states available for the next room.

private:
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Batch {
        Ptr<ID3D11ShaderResourceView> texture;
        UINT first, count;
    };
    void ensureDepth(ID3D11DeviceContext* context, unsigned width, unsigned height);

    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11InputLayout> layout_;
    Ptr<ID3D11Buffer> camera_[2];
    Ptr<ID3D11SamplerState> sampler_;
    Ptr<ID3D11DepthStencilState> depthState_;
    Ptr<ID3D11RasterizerState> rasterizer_;
    Ptr<ID3D11DepthStencilView> depth_;
    unsigned depthWidth_{}, depthHeight_{};
    Ptr<ID3D11Buffer> vertices_, indices_;
    std::vector<Batch> batches_;
    bool builtin_{};
};
} // namespace kotor::xbox
