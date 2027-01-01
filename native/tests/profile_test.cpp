// SPDX-License-Identifier: GPL-3.0-or-later
#include "profile.hpp"
#include "display.hpp"
#include "runtime_log.hpp"
#include <fstream>
#include <stdexcept>
namespace {
void check(bool valid){if(!valid)throw std::runtime_error("Local profile test failed");}
}
void test_profile(const std::filesystem::path& scratch){
    using namespace k1;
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
    b.load(path);check(b.value(Profile::Music)==6&&b.value(Profile::Resolution)==2);
    DisplayMode::safe_mode(b);
    DisplayMode::safe_mode(b);
    check(DisplayMode::from(b).conservative()&&b.value(Profile::Music)==6&&
          b.value(Profile::Challenge)==2&&b.movies.front().available&&b.value(Profile::FrameCounter));
    std::ofstream(path)<<"K1PROFILE1 3 5 7 4 9 9 1 0\n01a\n";
    b.load(path);check(b.value(Profile::Resolution)==0&&b.value(Profile::Challenge)==1);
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
