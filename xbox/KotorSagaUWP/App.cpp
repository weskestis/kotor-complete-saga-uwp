// SPDX-License-Identifier: GPL-3.0-or-later
// C++/CX Windows.Universal DirectX CoreWindow entry point (no Win32/desktop process).
#include "GraphicsHost.hpp"
#include "UsbFiles.hpp"
#include "StoryAudio.hpp"
#include "StoryMovie.hpp"
#include "../../src/StoryGame.hpp"
#include "../../src/RoomLoader.hpp"
#include <cmath>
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
    struct LoadedArea {
        saga::RoomLoad scene;
        std::shared_ptr<saga::StoryGame> story;
        std::shared_ptr<xbox::StoryMovie> film;
        xbox::StoryAudio::Bank audio;
    };
    LoadedArea openArea(const saga::GameFiles& files,unsigned game,int index,int direction,
                        const std::filesystem::path& state) {
        LoadedArea result;
        result.scene=saga::loadRoom(files,game,index,direction);
        if(game==1 && !direction) {
            result.story=saga::StoryGame::prepare(files,result.scene,state);
            if(result.story) {
                result.audio=xbox::StoryAudio::load(files);
                result.film=std::make_shared<xbox::StoryMovie>();
                if(!result.film->load(files))result.film.reset();
            }
        }
        return result;
    }
    LoadedArea openInternal(const std::filesystem::path& state,unsigned game,int index,int amount) {
        std::string report="Portal scan KOTOR"+std::to_string(game);
        std::string failure;
        LoadedArea explorer;
        bool haveExplorer=false;
        try {
            auto files=saga::portalGameFiles(state,game,&report);
            diagnostic(report+" indexed="+std::to_string(files.files.size()));
            auto area=openArea(files,game,index,amount,state);
            if(area.story || game!=1 || amount)return area;
            // An older room-only pack may still work while the new ZIP
            // is missing from the directory listing. Keep the explorer
            // available if the direct prologue lookup finds nothing.
            explorer=std::move(area);
            haveExplorer=true;
        } catch(const std::runtime_error& e) {
            if(game!=1 || amount)throw;
            failure=e.what();
            diagnostic(report+" native read: "+failure);
        }
        try {
            xbox::UsbApartment apartment;
            const auto direct=xbox::internalPrologueFiles();
            diagnostic("Direct internal lookup indexed="+std::to_string(direct.files.size()));
            if(!direct.files.empty()) {
                auto area=openArea(direct,1,0,0,state);
                if(area.story || !haveExplorer)return area;
            }
        } catch(const std::runtime_error& e) {
            diagnostic(std::string("Direct internal lookup: ")+e.what());
            if(!haveExplorer && failure.find(" bytes")==std::string::npos)throw;
        }
        if(haveExplorer)return explorer;
        throw std::runtime_error(failure);
    }
    enum class ViewerAction { Probe, Mesh, SwitchGame };
    float stick(double value) {
        const float v=static_cast<float>(value);
        const float magnitude=(std::max)(0.f,(std::abs(v)-.15f)/.85f);
        return std::copysign(magnitude,v);
    }
    unsigned bits(GamepadButtons button) {return static_cast<unsigned>(button);}
}

ref class SagaView sealed : IFrameworkView {
internal:
    SagaView():menu_(loadSettings()) {
        pacer_.setCap(menu_.settings().fpsCap);
        diagnostic("CP1G / 0.1.6.1: game host created");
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
            try {
                for(const auto* name:{"KOTOR1","KOTOR2"}) {
                    std::error_code ec;
                    std::filesystem::create_directories(configPath().parent_path()/name/"Rooms",ec);
                    if(ec)diagnostic(std::string("Cannot create Rooms folder for ")+name);
                }
            } catch(...) {diagnostic("Unable to prepare game folders");}
            if(!renderer_->walking())requestTexture(0,1);
            else {
                diagnostic("Meridian observation deck loaded");
                std::error_code ec;
                if(!menu_.settings().usb(1) && std::filesystem::is_regular_file(
                        configPath().parent_path()/"KOTOR1"/"KOTOR1_Prologue.zip",ec))requestRoom(1,0);
            }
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
        auto lastFrame=start;
        while(!closed_) {
            dispatcher->ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
            if(closed_)break;
            if(!visible_) {
                pacer_.reset();
                dispatcher->ProcessEvents(CoreProcessEventsOption::ProcessOneAndAllPending);
                lastFrame=std::chrono::steady_clock::now();
                continue;
            }
            finishTexture();
            finishRoom();
            const auto now=std::chrono::steady_clock::now();
            const auto dt=std::chrono::duration<float>(now-lastFrame).count();
            lastFrame=now;
            pollGamepad(dt>.2f?0.f:dt);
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
    void requestRoom(unsigned game,int amount) {
        if(roomJob_.valid() || !renderer_)return;
        if(game!=roomGame_ || amount==0 || roomIndex_>1000000 || roomIndex_<-1000000)roomIndex_=0;
        roomJobUsb_=menu_.settings().usb(game);
        roomGame_=game;
        roomIndex_+=amount;
        try {
            const auto root=configPath().parent_path();
            const int index=roomIndex_;
            const bool usb=roomJobUsb_;
            auto source=std::string(usb?"USB":"LocalState")+" / KOTOR"+std::to_string(game);
            renderer_->note("Reading "+source+" ...",90);
            diagnostic("Room source "+source);
            roomJob_=std::async(std::launch::async,[root,game,index,amount,usb] {
                if(!usb)return openInternal(root,game,index,amount);
                xbox::UsbApartment apartment;
                return openArea(xbox::usbGameFiles(game),game,index,amount,root);
            });
        } catch(...) {renderer_->note("Could not start the room loader. Press A to retry.");}
    }
    void finishRoom() {
        if(!roomJob_.valid() || roomJob_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        if(roomJobUsb_!=menu_.settings().usb(roomGame_)) {
            try {roomJob_.get();} catch(...) {}
            renderer_->note("Storage changed. Press A to load the selected source.");
            return;
        }
        const auto folder=std::string(roomJobUsb_?"USB / ":"Internal / ")+"KOTOR"+std::to_string(roomGame_);
        try {
            auto loaded=roomJob_.get();
            auto& data=loaded.scene;
            roomIndex_=static_cast<int>(data.index);
            auto title=folder+"    /    "+data.room.name+"    /    "+std::to_string(data.index+1)+
                       " of "+std::to_string(data.count);
            if(data.areaRooms>1)title+="    /    "+std::to_string(data.areaRooms)+" rooms";
            diagnostic("Opening "+title+" parts="+std::to_string(data.room.parts.size())+
                       " surfaces="+std::to_string(data.room.walk.size())+" textures="+
                       std::to_string(data.room.textures.size())+" "+data.warning);
            renderer_->setRoom(data.room,title);
            if(loaded.story) {
                story_=std::move(loaded.story);
                story_->enter(renderer_->walker());
                film_=std::move(loaded.film);
                renderer_->setMovie(film_);
                renderer_->storyFrame(story_->hud(),story_->actors());
                if(!audio_.start(std::move(loaded.audio)))diagnostic("Audio unavailable. Continuing with subtitles.");
                if(!film_)diagnostic("Movie pack unavailable. Continuing without movies.");
                diagnostic("Prologue active");
            } else if(data.warning.empty() && data.areaRooms>1)
                renderer_->note("Walk through open hatches. D-pad changes start. X resets. B returns to Meridian.",8);
            else renderer_->note(data.warning);
            diagnostic("Room active: "+title);
            pacer_.reset();
        } catch(const std::exception& e) {
            diagnostic(folder+" load failed: "+e.what());
            if(!renderer_->walking())returnToDeck();
            if(!roomJobUsb_ && roomGame_==1)
                renderer_->note(std::string("K1  0.1.6.1   /   ")+e.what(),22);
            else renderer_->note(folder+"    /    "+e.what(),12);
        } catch(...) {
            if(!renderer_->walking())returnToDeck();
            diagnostic("Room load failed");
            renderer_->note("Room unavailable. Check the game folder and press A.");
        }
    }
    void returnToDeck() {
        if(roomJob_.valid())return;
        try {
            audio_.stop();
            if(film_)film_->stop();
            film_.reset();
            story_.reset();
            renderer_->showDeck();
            roomIndex_=0;
        } catch(...) {diagnostic("Deck restore failed");}
    }
    void switchView() {
        if(!renderer_ || story_ || menu_.visible() || roomJob_.valid())return;
        renderer_->toggleView();
        if(!renderer_->walking() && !pending_.valid())requestTexture(0,roomGame_);
    }
    // A single worker owns the index and decodes at most one request at a
    // time. Only the UI thread touches the graphics device or the renderer.
    void requestTexture(int step,unsigned game) {
        if(!renderer_ || pending_.valid())return;
        renderer_->loading(game);
        const bool usb=menu_.settings().usb(game);
        if(game!=game_ || !textureIndexed_ || textureUsb_!=usb)step=0;
        textureUsb_=usb;
        textureIndexed_=false;
        game_=game;
        try {
            auto root=configPath().parent_path();
            if(!step)library_=std::make_shared<saga::TextureLibrary>();
            auto library=library_;
            pending_=std::async(std::launch::async,[root,game,step,library,usb]() {
                if(!usb)return step==0?library->scan(root,game):library->move(step);
                xbox::UsbApartment apartment;
                if(step)return library->move(step);
                return library->scan(xbox::usbGameFiles(game),game);
            });
        } catch(...) {
            renderer_->failed("Could not start the loader. Press A to retry.");
            diagnostic("Resource worker could not start");
        }
    }
    void finishTexture() {
        if(!pending_.valid() || pending_.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
        if(textureUsb_!=menu_.settings().usb(game_)) {
            try {pending_.get();} catch(...) {}
            if(!renderer_->walking() && !menu_.visible())requestTexture(0,game_);
            return;
        }
        try {
            auto preview=pending_.get();
            textureIndexed_=true;
            if(textureUsb_ && preview.calibration && preview.warning.empty())
                preview.warning="No USB textures. Add ERF, TGA or TPC files and press A.";
            std::ostringstream info;
            info<<(textureUsb_?"USB / ":"Internal / ")<<"KOTOR"<<preview.game<<" resources="<<preview.count<<" source="<<preview.source
                <<" name="<<preview.name<<" size="<<preview.image.width<<"x"<<preview.image.height
                <<" calibration="<<preview.calibration<<" warning="<<preview.warning;
            diagnostic(info.str());
            auto warning=renderer_->setPreview(std::move(preview));
            if(!warning.empty())diagnostic("Preview: "+warning);
        } catch(const std::exception& e) {
            diagnostic(std::string("Texture load failed: ")+e.what());
            renderer_->failed(e.what());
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
        const bool wasOpen=menu_.visible();
        const auto previous=menu_.settings();
        if(menu_.dispatch(a)) {
            if(previous.usb(roomGame_)!=menu_.settings().usb(roomGame_))roomIndex_=0;
            if(previous.kotor1Usb!=menu_.settings().kotor1Usb ||
               previous.kotor2Usb!=menu_.settings().kotor2Usb)storageChanged_=true;
            pacer_.setCap(menu_.settings().fpsCap);
            pacer_.reset();
            saveSettings(menu_.settings());
        }
        if(story_)pauseMedia(menu_.visible());
        if(wasOpen && !menu_.visible() && storageChanged_) {
            storageChanged_=false;
            if(renderer_->walking())
                renderer_->note("Storage saved. Press LB for KOTOR I or RB for KOTOR II.");
            else if(textureUsb_!=menu_.settings().usb(game_))requestTexture(0,game_);
        }
    }
    void pauseMedia(bool pause) {
        if(film_)film_->pause(pause);
        audio_.pause(pause || (film_ && film_->playing()));
    }
    void storyInput(float dt,const saga::StoryInput& input) {
        try {
            if(!renderer_->walking())throw std::runtime_error("Story view lost. Check diagnostics.");
            if(film_ && film_->playing()) {
                if(!input.use && !input.back)return;
                film_->stop();
            } else story_->tick(renderer_->walker(),dt,input);
            if(story_->quit()){returnToDeck();return;}
            const auto name=story_->takeMovie();
            if(!name.empty() && film_) {
                audio_.pause(true);
                if(!film_->start(name))diagnostic("Skipped unavailable movie "+name);
            }
            const auto& hud=story_->hud();
            if(hud.objective!=objective_){
                objective_=hud.objective;
                diagnostic("K1 objective "+objective_);
            }
            renderer_->storyFrame(hud,story_->actors());
            pauseMedia(false);
            audio_.update(story_->voice(),story_->combat(),story_->taris());
            audio_.effect(story_->takeEffect());
        }catch(const std::exception& e) {
            diagnostic(std::string("Story: ")+e.what());returnToDeck();
            renderer_->note("Could not continue. Check diagnostics.log and retry with LB.",12);
        }catch(...) {
            diagnostic("Story error");returnToDeck();
            renderer_->note("Could not continue. Press LB to reload the last checkpoint.",12);
        }
    }
    void pollGamepad(float dt) {
        const auto devices=Gamepad::Gamepads;
        if(devices->Size==0){previousButtons_=0;if(story_)pauseMedia(true);return;}
        const auto reading=devices->GetAt(0)->GetCurrentReading();
        const unsigned current=static_cast<unsigned>(reading.Buttons);
        const unsigned pressed=current&~previousButtons_;
        previousButtons_=current;
        if(pressed&bits(GamepadButtons::Menu)){action(video::MenuAction::Menu);return;}
        if(story_ && !menu_.visible()) {
            pauseMedia(false);
            const auto hit=[pressed](GamepadButtons b){return (pressed&bits(b))!=0;};
            saga::StoryInput pad;
            pad.x=stick(reading.LeftThumbstickX);pad.y=stick(reading.LeftThumbstickY);
            pad.lookX=stick(reading.RightThumbstickX);pad.lookY=stick(reading.RightThumbstickY);
            pad.sprint=reading.RightTrigger>.5;pad.guide=reading.LeftTrigger>.45;
            pad.use=hit(GamepadButtons::A);pad.back=hit(GamepadButtons::B);
            pad.heal=hit(GamepadButtons::X);pad.menu=hit(GamepadButtons::Y) || hit(GamepadButtons::View);
            pad.special=hit(GamepadButtons::RightShoulder);pad.cycle=hit(GamepadButtons::LeftShoulder);
            if(hit(GamepadButtons::DPadUp) || hit(GamepadButtons::DPadLeft))pad.change=-1;
            if(hit(GamepadButtons::DPadDown) || hit(GamepadButtons::DPadRight))pad.change=1;
            storyInput(dt,pad);
            return;
        }
        if(!menu_.visible() && (pressed&bits(GamepadButtons::View))){switchView();return;}
        if(!menu_.visible() && renderer_->walking()) {
            if(pressed&bits(GamepadButtons::Y))renderer_->toggleHelp();
            if(pressed&bits(GamepadButtons::B)){returnToDeck();return;}
            if(pressed&bits(GamepadButtons::X)){renderer_->restartWalk();return;}
            if(pressed&bits(GamepadButtons::LeftShoulder))requestRoom(1,0);
            else if(pressed&bits(GamepadButtons::RightShoulder))requestRoom(2,0);
            else if(pressed&bits(GamepadButtons::A))requestRoom(roomGame_,0);
            else if(pressed&bits(GamepadButtons::DPadLeft))requestRoom(roomGame_,-1);
            else if(pressed&bits(GamepadButtons::DPadRight))requestRoom(roomGame_,1);
            else if(pressed&bits(GamepadButtons::DPadUp))requestRoom(roomGame_,-25);
            else if(pressed&bits(GamepadButtons::DPadDown))requestRoom(roomGame_,25);
            renderer_->move(dt,stick(reading.LeftThumbstickX),stick(reading.LeftThumbstickY),
                            stick(reading.RightThumbstickX),stick(reading.RightThumbstickY),
                            reading.RightTrigger>.5);
            return;
        }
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
        if(!renderer_)return;
        if(story_ && !menu_.visible()) {
            saga::StoryInput p;
            switch(e->VirtualKey) {
            case VirtualKey::F1:action(video::MenuAction::Menu);return;
            case VirtualKey::Escape:p.back=true;break;
            case VirtualKey::Y:p.menu=true;break;
            case VirtualKey::X:p.heal=true;break;
            case VirtualKey::Enter:p.use=true;break;
            case VirtualKey::Up:p.change=-1;break;
            case VirtualKey::Down:p.change=1;break;
            case VirtualKey::W:p.y=1;break;
            case VirtualKey::S:p.y=-1;break;
            case VirtualKey::A:p.x=-1;break;
            case VirtualKey::D:p.x=1;break;
            case VirtualKey::Left:p.lookX=-1;break;
            case VirtualKey::Right:p.lookX=1;break;
            case VirtualKey::Space:p.guide=true;break;
            default:return;
            }
            storyInput(.07f,p);return;
        }
        if(e->VirtualKey==VirtualKey::F2){switchView();return;}
        if(renderer_->walking() && !menu_.visible()) {
            switch(e->VirtualKey) {
            case VirtualKey::F1:action(video::MenuAction::Menu);break;
            case VirtualKey::Escape:returnToDeck();break;
            case VirtualKey::Y:renderer_->toggleHelp();break;
            case VirtualKey::X:renderer_->restartWalk();break;
            case VirtualKey::Enter:requestRoom(roomGame_,0);break;
            case VirtualKey::Tab:requestRoom(roomGame_==1?2:1,0);break;
            case VirtualKey::PageUp:requestRoom(roomGame_,-1);break;
            case VirtualKey::PageDown:requestRoom(roomGame_,1);break;
            case VirtualKey::W:renderer_->move(.07f,0,1,0,0,false);break;
            case VirtualKey::S:renderer_->move(.07f,0,-1,0,0,false);break;
            case VirtualKey::A:renderer_->move(.07f,-1,0,0,0,false);break;
            case VirtualKey::D:renderer_->move(.07f,1,0,0,0,false);break;
            case VirtualKey::Left:renderer_->move(.05f,0,0,-1,0,false);break;
            case VirtualKey::Right:renderer_->move(.05f,0,0,1,0,false);break;
            case VirtualKey::Up:renderer_->move(.05f,0,0,0,1,false);break;
            case VirtualKey::Down:renderer_->move(.05f,0,0,0,-1,false);break;
            default:break;
            }
            return;
        }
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
        pauseMedia(!visible_ || menu_.visible());
        if(visible_ && renderer_)renderer_->recheckOutput();
    }
    void onSizeChanged(CoreWindow^,WindowSizeChangedEventArgs^ e) {
        if(!renderer_)return;
        diagnostic("CoreWindow DIPs="+std::to_string(e->Size.Width)+"x"+std::to_string(e->Size.Height));
        renderer_->recheckOutput();
    }
    void onSuspending(Platform::Object^,SuspendingEventArgs^) {
        saveSettings(menu_.settings());
        pauseMedia(true);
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
    std::future<LoadedArea> roomJob_;
    std::shared_ptr<saga::StoryGame> story_;
    std::shared_ptr<xbox::StoryMovie> film_;
    xbox::StoryAudio audio_;
    std::string objective_;
    bool roomJobUsb_{false},textureUsb_{false},textureIndexed_{false},storageChanged_{false};
    unsigned roomGame_{1};
    int roomIndex_{0};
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
