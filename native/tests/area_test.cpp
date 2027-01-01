// SPDX-License-Identifier: GPL-3.0-or-later
// Optional data-driven regression. Each module starts in a fresh world.
// The fixture cannot substitute for travelling through a complete campaign.
#include "control.hpp"
#include "chargen.hpp"
#include "archive.hpp"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
namespace fs=std::filesystem;
namespace {
using namespace k1;
struct Results {
    std::uint64_t scripts=0,commands=0;
    unsigned passed=0,saved=0,unavailable=0;
};
void exercise(const Session& source,const Chargen& actor,const std::string& code,
              const fs::path& slot,Results& result){
    auto db=source.database;
    Session s;
    s.database=db;s.rules=source.rules;
    s.appearance=std::make_unique<Appearance>(*db);
    s.game=std::make_unique<Campaign>(db,load_module(db->root(),code,db.get()),
        actor.hero,s.rules.choices.at(actor.choice),"Tester",actor.appearance());
    auto& g=*s.game;
    g.code=code;
    actor.apply(*g.get(g.player));
    g.begin();
    s.refresh(true);
    Control pad(s);
    // The fixture exercises script and controller state only. Stop at a
    // film/transfer rather than running the next area with missing quests.
    g.interface_command=[&](const ncs::Call& cmd){pad.handle(cmd);return true;};
    g.flush_interface();
    for(int tick=0;tick<200;++tick){
        if(!g.transition.module.empty()||!g.movies.empty()||pad.panel==Panel::Dead)break;
        Buttons input;
        input.menu=pad.panel==Panel::Tutorial||pad.panel==Panel::Roster;
        input.a=g.talk.cursor.active&&!g.talk.paused&&pad.elapsed>.7;
        pad.step(input,.05f);
        const auto& eye=pad.camera.eye;
        if(!std::isfinite(eye.x+eye.y+eye.z+pad.camera.yaw+pad.camera.pitch))
            throw std::runtime_error("Invalid camera pose");
    }
    if(!g.faults.empty())throw std::runtime_error(g.faults.begin()->first);
    for(const auto& [name,count]:g.missing){
        // Some installed rockfall triggers reference an absent PC script.
        // Keep these visible in the test report. Animation and sound have
        // independent game-data checks in the inventory regression.
        std::cout<<code<<" missing resource "<<name<<" ("<<count<<")\n";
        ++result.unavailable;
    }
    if(g.can_save()){
        g.save(slot);
        auto loaded=Campaign::restore(db,slot);
        auto* hero=loaded->get(loaded->main_pc());
        if(!hero||!loaded->get(loaded->leader)||loaded->code!=code||
           loaded->entities.size()!=g.entities.size()||hero->inventory!=g.get(g.main_pc())->inventory||
           hero->credits!=g.get(g.main_pc())->credits)throw std::runtime_error("Save round trip");
        fs::remove(slot);
        ++result.saved;
    }
    result.scripts+=g.scripts_run;
    result.commands+=g.commands_run;
    ++result.passed;
}
}
void test_areas_pc(const fs::path& root,const fs::path& temp){
    auto source=k1::load_session(root);
    k1::Chargen actor(*source.database,source.rules);
    std::vector<std::string> modules;
    for(const auto& file:fs::directory_iterator(root/"modules")){
        auto code=k1::archive::lower(file.path().stem().string());
        if(k1::archive::lower(file.path().extension().string())==".rim"&&!code.ends_with("_s"))
            modules.push_back(code);
    }
    std::sort(modules.begin(),modules.end());
    if(modules.empty())throw std::runtime_error("No PC modules");
    Results totals;
    for(const auto& code:modules){
        try{exercise(source,actor,code,temp/"area-check.k1save",totals);}
        catch(const std::exception& e){throw std::runtime_error(code+" entry test failed: "+e.what());}
    }
    std::cout<<"Module entries "<<totals.passed<<", save checks "<<totals.saved<<", scripts "
             <<totals.scripts<<", commands "<<totals.commands<<", unavailable resources "
             <<totals.unavailable<<"\n";
}
