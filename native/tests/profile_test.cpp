// SPDX-License-Identifier: GPL-3.0-or-later
#include "profile.hpp"
#include <fstream>
#include <stdexcept>
namespace {
void check(bool valid){if(!valid)throw std::runtime_error("Local profile test failed");}
}
void test_profile(const std::filesystem::path& scratch){
    using namespace k1;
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
