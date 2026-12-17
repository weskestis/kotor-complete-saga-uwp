// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <d2d1_1.h>
#include "MeshPreview.hpp"
#include "RoomRenderer.hpp"
#include "../../src/RoomWalk.hpp"
#include "../../src/StoryHud.hpp"
#include <array>
#include <chrono>
#include <memory>
#include "../../src/Presentation.hpp"
#include "../../src/TextureLibrary.hpp"
#include <d3d11_1.h>
#include <dwrite.h>
#include <dxgi1_3.h>
#include <wrl/client.h>
#include <cstdint>
#include <string>
#include "../../src/GraphicsMenu.hpp"

namespace kotor::xbox {
class StoryMovie;
// Rooms and story scenes share the viewer's offscreen rendering target.
class GraphicsHost final {
public:
    void initialize(IUnknown* coreWindow);
    void recheckOutput() noexcept { recheck_=true; }
    std::string takeOutputLog() {std::string result; result.swap(outputLog_);return result;}
    void draw(const video::GraphicsMenu& menu, float fps, double elapsedSeconds);
    void trim();
    bool walking() const noexcept { return roomView_; }
    void setRoom(const saga::Room& room,const std::string& title);
    saga::RoomWalker& walker() noexcept { return walker_; }
    void storyFrame(const saga::StoryHud& hud,const std::vector<saga::ActorState>& actors);
    void setMovie(const std::shared_ptr<StoryMovie>& movie) { movie_=movie; }
    void clearStory();
    void showDeck();
    void toggleView() { if(roomReady_){ roomView_=!roomView_; probe_=false; } }
    void toggleHelp() { help_=!help_; intro_=false; }
    void note(const std::string& msg,int seconds=6);
    void restartWalk() { walker_.restart(); note("Back at the entrance",2); }
    void move(float dt,float x,float y,float lookX,float lookY,bool sprint) {
        walker_.step(dt,x,y,lookX,lookY,sprint);
    }
    void loading(unsigned game) { loading_=true; currentGame_=game; }
    void failed(const std::string& reason);
    std::string setPreview(saga::Preview preview);
    void toggleProbe() { probe_=!probe_; }
    bool probe() const { return probe_; }
    void toggleMesh() { if(meshReady_)showMesh_=!showMesh_; }
    uint32_t width() const noexcept { return width_; }
    uint32_t height() const noexcept { return height_; }
    uint32_t sceneWidth() const noexcept { return sceneWidth_; }
    uint32_t sceneHeight() const noexcept { return sceneHeight_; }
private:
    void createSizeDependentResources(video::OutputSize wanted, bool resizeBuffers);
    video::OutputSize outputRequest_{video::fullHD};
    bool recheck_{false};
    std::string outputLog_;
    void ensureSceneTarget(const video::GraphicsSettings& settings);
    void drawScene(double elapsedSeconds);
    void drawRoomHud(const video::GraphicsSettings& settings,float fps);
    void drawStoryHud(const video::GraphicsSettings& settings,float fps);
    // A fixed number of visible text slots bounds the cache even as the player
    // cycles through a large conversation or inventory.
    struct HudLabel {
        std::string value;
        float wrapWidth{},width{},height{};
        IDWriteTextFormat* font{};
        Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    };
    std::array<HudLabel,24> labels_{};
    Microsoft::WRL::ComPtr<IDWriteTextFormat> speech_,small_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> storyBrush_;
    saga::StoryHud hud_;
    std::shared_ptr<StoryMovie> movie_;
    bool storyVisible_{};
    RoomRenderer roomRenderer_;
    saga::RoomWalker walker_;
    bool roomReady_{false},roomView_{false},help_{false},intro_{true},onDeck_{false};
    std::string roomTitle_, roomNote_, roomFailure_;
    std::chrono::steady_clock::time_point noteUntil_{},introUntil_{};
    void drawPreview(double seconds);
    void drawDiagnostics(const video::GraphicsMenu& menu,float fps);
    void drawLabels(const video::GraphicsSettings& settings,float fps);
    void label(const std::wstring& value,float x,float y,float right,ID2D1Brush* brush,
               IDWriteTextFormat* font);
    bool probe_{false}, showMesh_{true}, meshReady_{false}, loading_{false};
    unsigned currentGame_{1};
    MeshPreview mesh_;
    saga::Preview preview_;
    std::string meshWarning_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> flat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> caption_, heading_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> lineBrush_,amberBrush_;
    void text(const std::wstring& value, float x, float y, bool selected=false);
    uint32_t width_{0}, height_{0}, sceneWidth_{0}, sceneHeight_{0};
    int requestedWidth_{-1}, requestedHeight_{-1};
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> renderTarget_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneTexture_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv_;
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> d2dTarget_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> sceneBitmap_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> whiteBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> greenBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> grayBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> darkBrush_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> typeface_;
};
} // namespace kotor::xbox
