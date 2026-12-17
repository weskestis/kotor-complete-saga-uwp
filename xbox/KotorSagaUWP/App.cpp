// SPDX-License-Identifier: GPL-3.0-or-later
// C++/CX Windows.Universal DirectX CoreWindow entry point (no Win32/desktop process).
#include "GraphicsHost.hpp"
#include "../../src/FramePacer.hpp"
#include "../../src/GraphicsMenu.hpp"
#include <Windows.h>
#include <collection.h>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <utility>
#include <iterator>
#include <memory>
#include <string>
#include <sstream>
#include <iomanip>
#include <exception>
#include <stdexcept>

using namespace Windows::ApplicationModel;
using namespace Windows::ApplicationModel::Activation;
using namespace Windows::ApplicationModel::Core;
using namespace Windows::Gaming::Input;
using namespace Windows::Foundation;
using namespace Windows::Storage;
using namespace Windows::System;
using namespace Windows::UI::Core;
using namespace kotor;

namespace {
    std::filesystem::path configPath() {
        const auto base=ApplicationData::Current->LocalFolder->Path;
        return std::filesystem::path(base->Data()) / L"graphics.cfg";
    }
    video::GraphicsSettings loadSettings() {
        // Conservative first-boot setting; 4K and 120 FPS selectable in the menu.
        auto settings=video::defaults();
        settings.renderWidth=1920;settings.renderHeight=1080;
        settings.fpsCap=60;
        video::applyPreset(settings,video::Quality::Medium);
        try {
            std::ifstream input(configPath(),std::ios::binary);
            if(input) {
                const std::string contents(std::istreambuf_iterator<char>{input},{});
                settings=video::deserialize(contents);
            }
        } catch(const std::exception&) {
            OutputDebugStringW(L"KotorSaga: failed to read config; using defaults\n");
        }
        return settings;
    }
    void saveSettings(const video::GraphicsSettings& s) {
        try {
            std::ofstream output(configPath(),std::ios::trunc|std::ios::binary);
            output<<video::serialize(s);
        } catch(const std::exception&) {
            OutputDebugStringW(L"KotorSaga: failed to write graphics config\n");
        }
    }
    // All diagnostic files remain inside the app's sandbox (LocalState).
    // No stdout or remote server is required to capture a failed launch.
    void diagnostic(const std::string& message) noexcept {
        try {
            std::ofstream log(configPath().parent_path()/L"diagnostics.log",std::ios::app);
            log<<message<<'\n';
        } catch(...) {} // Never permit logging to crash a running game.
        OutputDebugStringA(("KotorSaga: "+message+"\n").c_str());
    }
    enum class ViewerAction { Probe, Mesh, SwitchGame };
    unsigned bits(GamepadButtons button) {return static_cast<unsigned>(button);}
}

ref class SagaView sealed : IFrameworkView {
internal:
    SagaView():menu_(loadSettings()) {
        pacer_.setCap(menu_.settings().fpsCap);
        diagnostic("CP1E / 0.1.4.1: game host created");
    }
public:
    virtual void Initialize(CoreApplicationView^ view) {
        view->Activated+=ref new TypedEventHandler<CoreApplicationView^,IActivatedEventArgs^>(
            this,&SagaView::onActivated);
        CoreApplication::Suspending+=ref new EventHandler<SuspendingEventArgs^>(this,&SagaView::onSuspending);
        CoreApplication::Resuming+=ref new EventHandler<Platform::Object^>(this,&SagaView::onResuming);
    }
    virtual void SetWindow(CoreWindow^ window) {
        window->Closed+=ref new TypedEventHandler<CoreWindow^,CoreWindowEventArgs^>(this,&SagaView::onClosed);
        window->VisibilityChanged+=ref new TypedEventHandler<CoreWindow^,VisibilityChangedEventArgs^>(
            this,&SagaView::onVisibility);
        window->SizeChanged+=ref new TypedEventHandler<CoreWindow^,WindowSizeChangedEventArgs^>(
            this,&SagaView::onSizeChanged);
        window->KeyDown+=ref new TypedEventHandler<CoreWindow^,KeyEventArgs^>(this,&SagaView::onKeyDown);
    }
    virtual void Load(Platform::String^) {
        try {
            renderer_=std::make_unique<xbox::GraphicsHost>();
            auto window=CoreWindow::GetForCurrentThread();
            if(!window)throw std::runtime_error("Missing CoreWindow");
            renderer_->initialize(reinterpret_cast<IUnknown*>(window));
            diagnostic("Direct3D 11 / Direct2D initialized. "+renderer_->takeOutputLog());
            requestTexture(0,1);
        } catch(const std::exception& e) {
            diagnostic(std::string("FATAL initialize: ")+e.what());
            renderer_.reset(); closed_=true;
        } catch(...) {
            diagnostic("FATAL initialize: unknown error");
            renderer_.reset(); closed_=true;
        }
    }
    virtual void Run() {
        if(closed_)return;
        const auto dispatcher=CoreWindow::GetForCurrentThread()->Dispatcher;
        const auto start=std::chrono::steady_clock::now();
        while(!closed_) {
            dispatcher->ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
            if(closed_)break;
            if(!visible_) {
                pacer_.reset();
                dispatcher->ProcessEvents(CoreProcessEventsOption::ProcessOneAndAllPending);
                continue;
            }
            finishTexture();
            pollGamepad();
            const auto now=std::chrono::steady_clock::now();
            const double elapsed=std::chrono::duration<double>(now-start).count();
            try {
                renderer_->draw(menu_,pacer_.observedFps(),elapsed);
                const auto outputLog=renderer_->takeOutputLog();
                if(!outputLog.empty())diagnostic("Presentation "+outputLog);
                const auto requested=video::internalSize(menu_.settings());
                if(requested.width!=lastRequestedWidth_ || requested.height!=lastRequestedHeight_
                   || renderer_->sceneWidth()!=lastSceneWidth_
                   || renderer_->sceneHeight()!=lastSceneHeight_) {
                    lastRequestedWidth_=requested.width;lastRequestedHeight_=requested.height;
                    lastSceneWidth_=renderer_->sceneWidth();lastSceneHeight_=renderer_->sceneHeight();
                    std::ostringstream info;
                    info<<"resolution requested="<<requested.width<<"x"<<requested.height
                        <<", allocated="<<lastSceneWidth_<<"x"<<lastSceneHeight_
                        <<", backbuffer="<<renderer_->width()<<"x"<<renderer_->height();
                    diagnostic(info.str());
                }
                if(lastMetricsAt_==std::chrono::steady_clock::time_point{} ||
                    now-lastMetricsAt_>=std::chrono::seconds(10)) {
                    std::ostringstream metrics;
                    metrics<<"frame pacing cap="<<menu_.settings().fpsCap
                        <<" actual_loop_fps="<<static_cast<int>(pacer_.observedFps()+0.5f)
                        <<" vsync="<<(menu_.settings().vsync?"on":"off");
                    diagnostic(metrics.str());
                    lastMetricsAt_=now;
                }
                pacer_.wait();
            } catch(const std::exception& e) {
                diagnostic(std::string("FATAL render: ")+e.what());
                closed_=true;
            } catch(...) {
                diagnostic("FATAL render: unknown error");
                closed_=true;
            }
        }
        saveSettings(menu_.settings());
        diagnostic("App Run() completed");
    }
    virtual void Uninitialize() {renderer_.reset();}
private:
    // A single worker owns the index and decodes at most one request at a
    // time. Only the UI thread touches the graphics device or the renderer.
    void requestTexture(int step,unsigned game) {
        if(!renderer_ || pending_.valid())return;
        renderer_->loading(game);
        try {
            auto root=configPath().parent_path();
            auto library=library_;
            pending_=std::async(std::launch::async,[root,game,step,library]() {
                return step==0?library->scan(root,game):library->move(step);
            });
            game_=game;
        } catch(...) {
            renderer_->failed("Could not start the loader. Press A to retry.");
            diagnostic("Resource worker could not start");
        }
    }
    void finishTexture() {
        if(!pending_.valid() || pending_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        try {
            auto preview=pending_.get();
            std::ostringstream info;
            info<<"KOTOR"<<preview.game<<" resources="<<preview.count<<" source="<<preview.source
                <<" name="<<preview.name<<" size="<<preview.image.width<<"x"<<preview.image.height
                <<" calibration="<<preview.calibration<<" warning="<<preview.warning;
            diagnostic(info.str());
            auto warning=renderer_->setPreview(std::move(preview));
            if(!warning.empty())diagnostic("Preview: "+warning);
        } catch(const std::exception& e) {
            diagnostic(std::string("Texture load failed: ")+e.what());
            renderer_->failed("Texture load failed. Press A to rescan.");
        } catch(...) {
            diagnostic("Unknown error loading texture");
            renderer_->failed("Texture load failed. Press A to rescan.");
        }
    }
    void resourceKey(ViewerAction key) {
        if(!renderer_ || menu_.visible())return;
        if(key==ViewerAction::Probe){renderer_->toggleProbe();return;}
        if(renderer_->probe())return;
        if(key==ViewerAction::Mesh)renderer_->toggleMesh();
        if(key==ViewerAction::SwitchGame)requestTexture(0,game_==1?2:1);
    }
    void action(video::MenuAction a) {
        if(!menu_.visible() && renderer_ && !renderer_->probe()) {
            switch(a) {
                case video::MenuAction::Left: requestTexture(-1,game_);return;
                case video::MenuAction::Right: requestTexture(1,game_);return;
                case video::MenuAction::Up: requestTexture(-25,game_);return;
                case video::MenuAction::Down: requestTexture(25,game_);return;
                case video::MenuAction::Confirm: requestTexture(0,game_);return;
                default:break;
            }
        }
        if(menu_.dispatch(a)) {
            pacer_.setCap(menu_.settings().fpsCap);
            pacer_.reset();
            saveSettings(menu_.settings());
        }
    }
    void pollGamepad() {
        const auto devices=Gamepad::Gamepads;
        if(devices->Size==0){previousButtons_=0;return;}
        const auto reading=devices->GetAt(0)->GetCurrentReading();
        const unsigned current=static_cast<unsigned>(reading.Buttons);
        const unsigned pressed=current&~previousButtons_;
        previousButtons_=current;
        if(pressed&bits(GamepadButtons::Menu)){action(video::MenuAction::Menu);return;}
        if(pressed&bits(GamepadButtons::Y))resourceKey(ViewerAction::Probe);
        if(pressed&bits(GamepadButtons::X))resourceKey(ViewerAction::Mesh);
        if(pressed&(bits(GamepadButtons::LeftShoulder)|bits(GamepadButtons::RightShoulder)))resourceKey(ViewerAction::SwitchGame);
        if(pressed&bits(GamepadButtons::B))action(video::MenuAction::Back);
        if(pressed&bits(GamepadButtons::DPadUp))action(video::MenuAction::Up);
        if(pressed&bits(GamepadButtons::DPadDown))action(video::MenuAction::Down);
        if(pressed&bits(GamepadButtons::DPadLeft))action(video::MenuAction::Left);
        if(pressed&bits(GamepadButtons::DPadRight))action(video::MenuAction::Right);
        if(pressed&bits(GamepadButtons::A))action(video::MenuAction::Confirm);
    }
    void onKeyDown(CoreWindow^,KeyEventArgs^ e) {
        switch(e->VirtualKey) {
        case VirtualKey::Y: resourceKey(ViewerAction::Probe);break;
        case VirtualKey::X: resourceKey(ViewerAction::Mesh);break;
        case VirtualKey::Tab: resourceKey(ViewerAction::SwitchGame);break;
        case VirtualKey::F1: action(video::MenuAction::Menu);break;
        case VirtualKey::Escape: action(video::MenuAction::Back);break;
        case VirtualKey::Up: action(video::MenuAction::Up);break;
        case VirtualKey::Down: action(video::MenuAction::Down);break;
        case VirtualKey::Left: action(video::MenuAction::Left);break;
        case VirtualKey::Right: action(video::MenuAction::Right);break;
        case VirtualKey::Enter: action(video::MenuAction::Confirm);break;
        default: break;
        }
    }
    void onActivated(CoreApplicationView^,IActivatedEventArgs^) {
        CoreWindow::GetForCurrentThread()->Activate();
        if(renderer_)renderer_->recheckOutput();
    }
    void onClosed(CoreWindow^,CoreWindowEventArgs^) {closed_=true;}
    void onVisibility(CoreWindow^,VisibilityChangedEventArgs^ e) {
        visible_=e->Visible;
        if(visible_ && renderer_)renderer_->recheckOutput();
    }
    void onSizeChanged(CoreWindow^,WindowSizeChangedEventArgs^ e) {
        if(!renderer_)return;
        diagnostic("CoreWindow DIPs="+std::to_string(e->Size.Width)+"x"+std::to_string(e->Size.Height));
        renderer_->recheckOutput();
    }
    void onSuspending(Platform::Object^,SuspendingEventArgs^) {
        saveSettings(menu_.settings());
        if(renderer_)renderer_->trim();
    }
    void onResuming(Platform::Object^,Platform::Object^) {
        pacer_.reset();
        if(renderer_)renderer_->recheckOutput();
    }

    std::unique_ptr<xbox::GraphicsHost> renderer_;
    video::GraphicsMenu menu_;
    video::FramePacer pacer_;
    std::shared_ptr<saga::TextureLibrary> library_{std::make_shared<saga::TextureLibrary>()};
    std::future<saga::Preview> pending_;
    unsigned game_{1};
    unsigned previousButtons_{0};
    bool closed_{false};
    bool visible_{true};
    int lastRequestedWidth_{0},lastRequestedHeight_{0};
    uint32_t lastSceneWidth_{0},lastSceneHeight_{0};
    std::chrono::steady_clock::time_point lastMetricsAt_{};
};

ref class SagaViewSource sealed : IFrameworkViewSource {
public:
    virtual IFrameworkView^ CreateView() {return ref new SagaView();}
};

[Platform::MTAThread]
int main(Platform::Array<Platform::String^>^) {
    CoreApplication::Run(ref new SagaViewSource());
    return 0;
}
