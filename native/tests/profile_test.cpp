// SPDX-License-Identifier: GPL-3.0-or-later
#include "profile.hpp"
#include "display.hpp"
#include "runtime_log.hpp"
#include "frame_sample.hpp"
#include "movie_time.hpp"
#include <fstream>
#include <stdexcept>
namespace {
void check(bool valid){if(!valid)throw std::runtime_error("Local profile test failed");}
}
void test_profile(const std::filesystem::path& scratch){
    using namespace k1;
    // A decoder can still have pictures queued when the last audio sample
    // has already played. Also exercise silent files and audio catching up.
    check(movie_time(1.,1.,false,.05,.4)==1.4);
    check(movie_time(1.,1.,true,.05,.4)==1.);
    check(movie_time(1.,-1.,false,.5,.2)==1.5);
    check(movie_time(2.,1.,true,.05,.4)==2.);
    check(movie_time(2.,3.,false,.05,.4)==3.);
    check(movie_time(1.,-1.,false,.05,20.)==2.);
    FrameSample trace;
    check(!trace.rate()&&!trace.p95()&&!trace.worst());
    check(!trace.push(1)&&!trace.push(11)&&trace.count==1);
    check(!trace.push(10)&&trace.count==0);
    check(!trace.push(9000000000ll)&&trace.count==0);
    trace.interrupt();
    check(!trace.push(10)&&!trace.push(1500000010));
    check(!trace.push(3000000010)&&!trace.push(4500000010));
    check(trace.push(5100000010)&&trace.worst()==1500000&&trace.p95()==1500000);
    trace.interrupt();
    check(trace.finished&&trace.count==4&&trace.worst()==1500000);
    trace.reset();
    for(int i=0;i<768;++i)check(!trace.push(1+i*1000));
    check(trace.push(768001)&&trace.worst()==1);
    RuntimeLog log;
    log.begin(scratch,1,2,3,4);
    log.mark("Ready");
    log.begin(scratch,1,2,3,5);
    for(int i=0;i<1500;++i)log.mark("Check",i);
    {
        std::ifstream old(scratch/"K1Previous.txt"),current(scratch/"K1Startup.txt");
        std::string line;
        check(std::getline(old,line)&&line=="K1 Native x64 1.2.3.4");
        check(std::getline(old,line)&&line.find("Ready")!=std::string::npos);
        check(std::getline(current,line)&&line=="K1 Native x64 1.2.3.5");
        int count=0;
        while(std::getline(current,line))++count;
        check(count==1024);
    }
    log.begin(scratch/"missing-directory",1,2,3,6);
    log.mark("Unavailable");
    check(!std::filesystem::exists(scratch/"missing-directory"));
    Profile a;
    for(int i=0;i<30;++i){a.adjust(Profile::Speech,-1);a.adjust(Profile::Tilt,1);}
    check(!a.value(Profile::Speech)&&a.value(Profile::Tilt)==20);
    a.adjust(Profile::Invert,1);
    a.adjust(Profile::Challenge,1);
    a.movies.push_back({"01a","Title","",1,false});
    check(a.unlock("01A")&&!a.unlock("01a")&&!a.unlock("../01a"));
    auto path=scratch/"profile-test.txt";
    check(a.save(path)&&a.save(path));
    Profile b;
    b.movies.push_back({"01a","Title","",1,false});
    b.load(path);
    check(b.movies.front().available&&b.value(Profile::Invert)&&!b.value(Profile::Speech));
    check(b.value(Profile::Challenge)==2);
    b.defaults();
    check(b.value(Profile::Challenge)==1);
    check(!b.value(Profile::Invert)&&b.movies.front().available&&b.value(Profile::Speech)==10);
    std::ofstream(path)<<"K1PROFILE1 3 5 7 4 0 -1 2";
    b.load(path);check(b.value(Profile::Music)==10&&b.movies.front().available);
    std::ofstream(path)<<"K1PROFILE2 6 7 8 9 10 10 0 1 2\n01a\n";
    Profile v;
    v.movies.push_back({"01a","Title","",1,false});
    v.load(path);
    auto mode=DisplayMode::from(v);
    check(v.movies.front().available&&v.value(Profile::Challenge)==2&&mode.width==1920&&
          mode.height==1080&&mode.hz==60&&mode.interval==1&&!mode.counter&&mode.ui_dpi()==96);
    v.adjust(Profile::Resolution,1);
    check(DisplayMode::from(v).height==1440&&DisplayMode::from(v).ui_dpi()==128);
    v.adjust(Profile::Resolution,1);v.adjust(Profile::Resolution,1);
    v.adjust(Profile::VSync,-1);v.adjust(Profile::FrameLimit,1);v.adjust(Profile::FrameCounter,1);
    check(v.save(path));
    b.load(path);
    mode=DisplayMode::from(b);
    check(mode.width==3840&&mode.height==2160&&mode.ui_dpi()==192&&mode.hz==120&&
          !mode.interval&&mode.counter&&b.value(Profile::Music)==6);
    std::ofstream(path)<<"K1PROFILE3 1 2 3 4 10 10 0 1 1 3 0 1 0\n";
    b.load(path);check(b.value(Profile::Music)==6&&b.value(Profile::Resolution)==3);
    DisplayMode::safe_mode(b);
    DisplayMode::safe_mode(b);
    check(DisplayMode::from(b).conservative()&&b.value(Profile::Music)==6&&
          b.value(Profile::Challenge)==2&&b.movies.front().available&&b.value(Profile::FrameCounter));
    std::ofstream(path)<<"K1PROFILE1 3 5 7 4 9 9 1 0\n01a\n";
    b.load(path);check(DisplayMode::from(b).conservative()&&b.value(Profile::Challenge)==1);
    for(int old=0;old<3;++old){
        std::ofstream(path)<<"K1PROFILE3 1 2 3 4 10 10 0 1 1 "<<old<<" 1 0 1\n01\n02\n";
        Profile migrated;
        migrated.movies.push_back({"01","Clip","",0,false});
        migrated.load(path);
        auto m=DisplayMode::from(migrated);
        check(m.height==(old==0?1080u:old==1?1440u:2160u)&&m.hz==120&&!m.interval&&
              m.counter&&!m.classic&&m.safe_percent==100&&migrated.movies.front().available);
        migrated.adjust(Profile::AspectRatio,1);
        migrated.adjust(Profile::SafeArea,1);
        check(migrated.save(path));
        Profile again;
        again.movies=migrated.movies;again.movies.front().available=false;
        again.load(path);
        m=DisplayMode::from(again);
        check(m.classic&&m.safe_percent==95&&again.movies.front().available&&m.counter);
        again.defaults();
        check(again.movies.front().available&&!DisplayMode::from(again).classic&&
              DisplayMode::from(again).safe_percent==100);
    }
    Profile screen;
    screen.adjust(Profile::Resolution,-1);
    for(const unsigned height:{720u,1080u,1440u,2160u}){
        for(int ratio=0;ratio<2;++ratio){
            for(int margin=0;margin<3;++margin){
                auto d=DisplayMode::from(screen);
                check(d.height==height&&d.width*9==d.height*16&&d.classic==(ratio==1)&&
                      d.safe_percent==100u-5u*margin);
                // Exercise all 192 combinations, including a missed frame
                // and a long scene-load stall, with a synthetic clock.
                for(unsigned hz:{60u,120u})for(int sync:{0,1})for(int counter:{0,1}){
                    auto options=screen;
                    if(hz==120)options.adjust(Profile::FrameLimit,1);
                    if(!sync)options.adjust(Profile::VSync,-1);
                    if(counter)options.adjust(Profile::FrameCounter,1);
                    const auto mode=DisplayMode::from(options);
                    check(mode.hz==hz&&mode.interval==unsigned(sync)&&mode.counter==bool(counter)&&
                          mode.height==height&&mode.classic==d.classic&&mode.safe_percent==d.safe_percent);
                    trace.reset();
                    for(unsigned i=0;i<=hz*5;++i){
                        // One 4 ms late frame and recovery, with the first
                        // and last presentation still exactly 5 s apart.
                        const auto t=1+i*1000000000ll/hz+(i==10?4000000:0);
                        check(trace.push(t)==(i==hz*5));
                    }
                    check(!trace.push(6500000000ll)&&trace.rate()==hz&&trace.count==hz*5);
                    check(trace.p95()==(hz==60?16667u:8333u)&&trace.worst()==trace.p95()+4000);
                    char line[224]{};
                    trace.describe(line,mode,sync?hz:0,sync);
                    std::string report=line;
                    check(report.find(mode.classic?"4:3":"16:9")!=std::string::npos);
                    check(report.find(sync?"Hz":"refresh=unknown")!=std::string::npos);
                    check(report.find("appFPS="+std::to_string(hz))!=std::string::npos);
                    check(report.find("max=")!=std::string::npos);
                    FramePacer pacing;
                    FrameMeter rate;
                    const auto period=1000000000ll/hz;
                    auto now=1000000000ll;
                    for(unsigned i=0;i<3*hz;++i){
                        const auto next=pacing.schedule(now,mode.hz);
                        check(next>=now&&next<=now+period);
                        if(mode.counter)rate.sample(next);
                        now=next+(sync?period:period/3);
                    }
                    check(rate.rate==(counter?hz:0));
                    now+=3*period;
                    check(pacing.schedule(now,hz)==now);
                    now+=5000000000ll;
                    check(pacing.schedule(now,hz)==now&&pacing.schedule(now+1,hz)==now+period);
                }
                UiViewport ui(d);
                const auto close=[](float a,float b){return std::abs(a-b)<.001f;};
                check(close(d.ui_dpi()/96.f*1080,float(height))&&close(ui.x(960),960)&&close(ui.y(540),540));
                check(ui.x(0)>=ui.inset&&ui.y(0)>=0&&ui.x(1920)<=1920-ui.inset&&ui.y(1080)<=1080);
                check(close(ui.x(250)-ui.x(100),ui.y(250)-ui.y(100)));
                check(close(ui.x(1830)+ui.x(90),1920)&&close(ui.y(1015)+ui.y(65),1080));
                for(unsigned w:{640u,854u,1120u}){
                    auto r=ui.movie(w,480);
                    check(close(r.left+r.right,1920)&&close(r.top+r.bottom,1080)&&
                          r.left>=ui.inset-.001f&&r.top>=-.001f&&close((r.right-r.left)/(r.bottom-r.top),w/480.f));
                }
                float x=0,y=0;
                // The rotated preview stays in its column even on the
                // smallest UI. A low point must clear the panel baseline.
                const float shift=ui.x(1583)/960.f-1;
                check(ui.project(0,-.28f,1,ui.preview_fov(32),0,shift,x,y)&&close(x,1583)&&y<1015);
                check(ui.project(0,.23f,1,ui.preview_fov(32),0,shift,x,y)&&close(x,1583)&&y>135);
                check(ui.project(1,.5f,2,90,0,0,x,y)&&close(ui.x(x),1230)&&close(ui.y(y),405));
                check(ui.project(1,.5f,2,90,1.57079633f,.1f,x,y)&&close(ui.x(x),1191)&&close(ui.y(y),810));
                check(!ui.project(0,0,-1,60,0,0,x,y)&&!ui.project(20,0,1,75,0,0,x,y));
                screen.adjust(Profile::SafeArea,1);
            }
            screen.adjust(Profile::SafeArea,-1);screen.adjust(Profile::SafeArea,-1);
            screen.adjust(Profile::AspectRatio,1);
        }
        screen.adjust(Profile::Resolution,1);
    }
    for(auto hz:{60u,120u}){
        RefreshMeter refresh;
        refresh.sample(10000000,0xfffffff0u,10000000);
        check(!refresh.hz);
        refresh.sample(20000000,0xfffffff0u+hz,10000000);
        check(refresh.hz==hz);
        refresh.sample(20000000,50,10000000);
        check(!refresh.hz);
        refresh.sample(42000000,65,0);
        check(!refresh.hz);
        FramePacer pacer;
        FrameMeter meter;
        auto now=1000000000ll;
        for(unsigned i=0;i<hz*3;++i){
            const auto at=pacer.schedule(now,hz);
            check(at>=now&&at-now<=1000000000ll/hz);
            meter.sample(at);now=at+1000000;
        }
        check(meter.rate==hz);
        now+=5000000000ll;
        check(pacer.schedule(now,hz)==now);
        meter.sample(now);check(!meter.rate);
        check(pacer.schedule(now+1,hz==60?120:60)==now+1);
    }
}
void test_menu_pc(const std::filesystem::path& root){
    using namespace k1;
    Resources db(root);
    MediaIndex media(db);
    Profile profile;
    profile.catalog(db,media);
    check(profile.movies.size()>=50);
    check(media.movie("05_1")==media.movie("05_1c")&&media.movie("57")==media.movie("56b"));
    check(!media.movie("05_1").empty()&&!media.movie("57").empty());
    check(profile.unlock("05_1C")&&profile.unlock("56B")&&profile.unlock("01A"));
    check(db.has("mainmenu",2002)&&db.has("mainmenu",3008));
    check(!db.read("mainmenu",2002).empty()&&!db.read("mainmenu",3008).empty());
}
