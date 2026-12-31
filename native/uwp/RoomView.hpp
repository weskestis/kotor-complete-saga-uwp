#pragma once
#include <filesystem>
#include <memory>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

namespace k1 {
struct Geometry;
struct Instance;

// Positions use the PC layout's world coordinates. Yaw turns from +Y toward
// +X. Positive pitch looks toward +Z. Both angles are in radians.
struct RoomCamera {
    float x = 0, y = 0, z = 0, yaw = 0, pitch = 0;
};

class RoomView {
public:
    RoomView();
    ~RoomView();
    RoomView(const RoomView&) = delete;
    RoomView& operator=(const RoomView&) = delete;

    void load(ID3D11Device* device, const std::filesystem::path& installedRoot, const Geometry& mesh);
    bool ready() const noexcept { return impl_ != nullptr; }
    void reset() noexcept;
    void draw(ID3D11DeviceContext* context, ID3D11RenderTargetView* target,
              unsigned width, unsigned height, const RoomCamera& camera,
              const std::vector<Instance>* objects=nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
