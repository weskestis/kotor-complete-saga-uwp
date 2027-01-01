// SPDX-License-Identifier: GPL-3.0-or-later
#include "upgrade.hpp"
#include "campaign.hpp"
#include <algorithm>
#include <stdexcept>

namespace {
void check(bool ok) {
    if(!ok)throw std::runtime_error("PC upgrade workbench mismatch");
}
}
void test_upgrade_pc(const std::filesystem::path& root) {
    using namespace k1;
    if(!std::filesystem::exists(root/"modules"/"danm13.rim"))return;
    auto db=std::make_shared<Resources>(root);
    auto rules=load_rules(*db);
    auto origin=rules.choices[2];
    auto actor=new_character(rules,origin.profession,rules.classes[origin.profession].recommended);
    Campaign g(db,load_module(root,"danm13",db.get()),actor,origin,"Test",93);
    auto pc=g.get(Campaign::player);
    pc->feats.push_back(43);
    UpgradeScreen bench;
    g.interface_command=[&](const ncs::Call& call){return bench.begin(g,call);};
    auto find=[&](const std::string& name){
        return std::find_if(bench.options.begin(),bench.options.end(),[&](const auto& s){return s.find(name)!=std::string::npos;});
    };
    auto choose=[&](const std::string& name){
        const auto pos=find(name);
        check(pos!=bench.options.end() && bench.choose(g,static_cast<std::size_t>(pos-bench.options.begin())));
    };
    auto rubat=g.add_item(pc->id,"g_w_sbrcrstl01");
    auto damind=g.add_item(pc->id,"g_w_sbrcrstl02");
    auto eralam=g.add_item(pc->id,"g_w_sbrcrstl03");
    auto green=g.add_item(pc->id,"g_w_sbrcrstl16");
    auto a=g.get(rubat)->name,b=g.get(damind)->name,c=g.get(eralam)->name;
    g.story.numbers["dan_path_state"]=1;
    g.run("k_pdan_saber16",pc->id);
    for(int n=0;n<20 && !bench.active();++n)g.tick(.1f);
    auto id=g.owned(pc->id,"g_w_lghtsbr01");
    check(bench.active() && id && bench.item()==id && g.faults.empty());
    check(find(db->text(42021))!=bench.options.end());
    g.equip(pc->id,id,16);
    auto before=g.gear.stats(g,*pc);
    check(before.main.base_item==8);
    choose(a);choose(b);
    check(find(c)==bench.options.end() && g.get(rubat) && g.get(damind));
    choose(g.get(green)->name);
    choose(db->text(42021));
    check(!bench.active() && g.get(id)->item.resref=="g_w_lghtsbr03");
    check(!g.get(rubat) && !g.get(damind) && !g.get(green));
    auto blue=g.owned(pc->id,"g_w_sbrcrstl14");
    check(blue && g.get(id)->equipped==16 && g.get(id)->item.upgrades==3);
    auto stats=g.gear.stats(g,*pc);
    check(stats.main.attack>before.main.attack && stats.main.flat>before.main.flat);
    ncs::Call call;
    call.name="ShowUpgradeScreen";
    check(bench.begin(g,call));
    choose(g.get(id)->name);
    choose(a);
    bench.cancel(g);
    check(g.get(id)->item.upgrades==3 && !g.owned(pc->id,"g_w_sbrcrstl01"));
    choose(g.get(id)->name);
    choose(a);
    choose(db->text(42021));
    check(g.get(id)->item.upgrades==2 && g.owned(pc->id,"g_w_sbrcrstl01"));
    bench.cancel(g);
    auto blaster=g.add_item(pc->id,"g_w_blstrpstl010");
    auto scope=g.add_item(pc->id,"g_i_upgrade001");
    call.args={ncs::Value::obj(blaster)};
    check(bench.begin(g,call) && bench.item()==blaster);
    choose(g.get(scope)->name);
    choose(db->text(42021));
    check(!g.get(scope) && g.get(blaster)->item.upgrades==(1<<16));
    auto amulet=g.add_item(pc->id,"kas25_wookcrysta");
    check(amulet && g.get(amulet)->plot);
    auto crystal=g.get(amulet)->name;
    call.args={ncs::Value::obj(id)};
    check(bench.begin(g,call));
    choose(crystal);
    choose(db->text(42021));
    check(!g.get(amulet) && g.get(id)->item.upgrades==(2u|(1u<<23)));
    check(bench.begin(g,call));
    choose(crystal);
    choose(db->text(42021));
    auto returned=g.owned(pc->id,"kas25_wookcrysta");
    check(returned && g.get(returned)->plot && g.get(id)->item.upgrades==2);
    // Solari enforces the active property on ordinary blades. On Yavin
    // sabers the replacement template determines the crystal combination.
    auto solari=g.add_item(pc->id,"g_w_sbrcrstl19");
    auto heart=g.add_item(pc->id,"g1_w_sbrcrstl20");
    check(solari && heart && bench.begin(g,call));
    pc->alignment=40;
    choose(g.get(solari)->name);
    choose(db->text(42021));
    check(!g.get(id)->equipped && !g.gear.allowed(*pc,*g.get(id)));
    pc->alignment=60;
    check(g.gear.allowed(*pc,*g.get(id)) && bench.begin(g,call));
    choose(g.get(heart)->name);
    choose(db->text(42021));
    pc->alignment=40;
    check(g.get(id)->item.resref=="g1_w_lghtsbr01" && g.gear.allowed(*pc,*g.get(id)) &&
          g.get(id)->item.upgrades==(2u|(1u<<24)));
}
