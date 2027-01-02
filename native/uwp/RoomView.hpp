#pragma once
#include "cinematic.hpp"
#include <filesystem>
#include <memory>
#include <vector>

struct ID3D11Device;
struct ID3D11DeviceContext;
struct ID3D11RenderTargetView;

namespace k1 {
struct Geometry;
struct Instance;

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
              const std::vector<Instance>* objects=nullptr, bool classic=false, bool paused=false);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
